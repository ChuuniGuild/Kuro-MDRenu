#include "camera_diag.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>

#include "types.h"

namespace kuro {
namespace {

bool readBytesGuarded(uintptr_t addr, void* dst, std::size_t len) noexcept {
    if (addr == 0u || !dst || len == 0u) return false;
    __try {
        std::memcpy(dst, reinterpret_cast<const void*>(addr), len);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

template <typename T>
bool readPodGuarded(uintptr_t addr, T& out) noexcept {
    return readBytesGuarded(addr, &out, sizeof(T));
}

const char* triBoolStr(bool has, bool val) noexcept {
    if (!has) return "N/A";
    return val ? "true" : "false";
}

std::string formatAddrOrRva(uint64_t addr, uintptr_t imageBase) {
    char buf[64]{};
    if (addr == 0u) {
        return "0x0";
    }
    if (imageBase != 0u && addr >= static_cast<uint64_t>(imageBase) &&
        addr < static_cast<uint64_t>(imageBase) + static_cast<uint64_t>(mm::kExpectedPeImageSize)) {
        const uint64_t rva = addr - static_cast<uint64_t>(imageBase);
        std::snprintf(buf, sizeof(buf), "0x%llX (base+0x%08llX)",
                      static_cast<unsigned long long>(addr),
                      static_cast<unsigned long long>(rva));
    } else {
        std::snprintf(buf, sizeof(buf), "0x%llX", static_cast<unsigned long long>(addr));
    }
    return buf;
}

std::string formatSignedDeltaMs(uint64_t tsMs, uint64_t originMs) {
    char buf[32]{};
    if (tsMs >= originMs) {
        std::snprintf(buf, sizeof(buf), "+%llums", static_cast<unsigned long long>(tsMs - originMs));
    } else {
        std::snprintf(buf, sizeof(buf), "-%llums", static_cast<unsigned long long>(originMs - tsMs));
    }
    return buf;
}

const char* classifyDirectorVtbl(uint64_t vtblRva, bool hasVtbl) noexcept {
    if (!hasVtbl) return "unknown";
    if (vtblRva == mm::kRvaDirectorVtblA) return "VariantA (0x065ADF90)";
    if (vtblRva == mm::kRvaDirectorVtblB) return "VariantB (0x065AE0B0)";
    return "Other";
}

uint8_t windowByteOrZero(const CameraMemoryDiag& m, uint32_t offset) noexcept {
    if (!m.hasCamMgrWindow || offset < kCamMgrDumpBaseOffset) return 0u;
    const std::size_t idx = static_cast<std::size_t>(offset - kCamMgrDumpBaseOffset);
    return (idx < m.camMgrWindow.size()) ? m.camMgrWindow[idx] : 0u;
}

bool anySm1ClassFlagSet(const CameraMemoryDiag& m) noexcept {
    if (!m.hasCamMgrWindow) return false;
    for (uint32_t off = 0x3F0u; off <= 0x3F5u; ++off) {
        if (windowByteOrZero(m, off) != 0u) return true;
    }
    return false;
}

void appendSnapshotSection(std::ostringstream& ss, const CameraDiagSnapshot& snap, const char* header) {
    ss << "=== " << header << " (t=" << snap.timestampMs << " ms) ===\n";
    ss << "DevMode=" << (snap.devMode ? "true" : "false")
       << " StoryLock=" << (snap.storyLock ? "ON" : "OFF")
       << " StoryBlocked=" << (snap.storyBlocked ? "true" : "false")
       << " EffectiveScope=" << cf::scopeName(snap.cfConfig.scope) << "\n";

    ss << "CameraFix: eligible=" << (snap.cameraFixEligible ? 1 : 0)
       << " camAnchors=" << (snap.cameraAnchorsMatched ? 1 : 0)
       << " camDiagAnchors=" << (snap.cameraDiagMatched ? 1 : 0)
       << " enabled=" << (snap.cfConfig.enabled ? 1 : 0)
       << " suppressVeh=" << (snap.cfConfig.suppressVehicleCam ? 1 : 0)
       << " suppressCombat=" << (snap.cfConfig.suppressCombatCam ? 1 : 0)
       << " exitCin=" << (snap.cfConfig.exitActiveCinematics ? 1 : 0)
       << " diag=" << (snap.cfConfig.diagnostics ? 1 : 0)
       << " obsHeadshot=" << (snap.cfConfig.observeHeadshotRegister ? 1 : 0) << "\n";

    ss << "Detours: ctxInstalled=" << (snap.contextDetourInstalled ? 1 : 0)
       << " vehInstalled=" << (snap.vehicleDetourInstalled ? 1 : 0)
       << " hsInstalled=" << (snap.headshotDetourInstalled ? 1 : 0)
       << " detail=\"" << snap.detourDetail << "\"";
    if (!snap.detourFailureReason.empty()) {
        ss << " failure=\"" << snap.detourFailureReason << "\"";
    }
    ss << "\n";

    ss << "ControllerStats: clearBit=" << snap.cfStats.clearBitCalls
       << " exitCalls=" << snap.cfStats.exitCalls
       << " exitGuardedByForce=" << snap.cfStats.exitGuardedByForce
       << " exitGuardedByOnFoot=" << snap.cfStats.exitGuardedByOnFoot
       << " exitSuppressedByCap=" << snap.cfStats.exitSuppressedByCap
       << " tsTransitions=" << snap.cfStats.timeScaleTransitions
       << " loggedHookEvents=" << snap.cfStats.loggedHookEvents
       << " rateLimited=" << snap.cfStats.rateLimitedHookEvents
       << " exitAttemptsInShot=" << snap.exitAttemptsInShot
       << " wasRendering=" << (snap.wasRendering ? 1 : 0)
       << " wasVehSuppress=" << (snap.wasVehSuppressActive ? 1 : 0) << "\n";

    const auto& nc = snap.nativeCaps;
    ss << "NativeCaps: isCinRender=" << (nc.isCinematicCamRendering ? 1 : 0)
       << " triggerExit=" << (nc.triggerCinematicCamExit ? 1 : 0)
       << " isCutscene=" << (nc.isCutscenePlaying ? 1 : 0)
       << " forceVeh=" << (nc.forceCinematicVehicleCam ? 1 : 0)
       << " isCinIdle=" << (nc.isCinematicIdleCamRendering ? 1 : 0)
       << " isGameplay=" << (nc.isGameplayCamRendering ? 1 : 0)
       << " isHint=" << (nc.isGameplayHintActive ? 1 : 0)
       << " isVehRender=" << (nc.isVehicleCamRendering ? 1 : 0)
       << " gpFov=" << (nc.getGameplayCamFov ? 1 : 0)
       << " finalFov=" << (nc.getFinalRenderedCamFov ? 1 : 0) << "\n";

    const auto& q = snap.queries;
    char fovBuf[96]{};
    std::snprintf(fovBuf, sizeof(fovBuf), "gameplayFov=%s(%.2f) finalFov=%s(%.2f)",
                  q.hasGameplayFov ? "ok" : "N/A", static_cast<double>(q.gameplayFov),
                  q.hasFinalFov ? "ok" : "N/A", static_cast<double>(q.finalFov));
    ss << "LiveCameraNatives: isCinRender=" << triBoolStr(q.hasCinRender, q.cinRender)
       << " isCinIdle=" << triBoolStr(q.hasCinIdle, q.cinIdle)
       << " isGameplay=" << triBoolStr(q.hasGameplay, q.gameplay)
       << " isHint=" << triBoolStr(q.hasHint, q.hint)
       << " isVehRender=" << triBoolStr(q.hasVehRender, q.vehRender)
       << " " << fovBuf << "\n";

    const auto& m = snap.mem;
    ss << "StoryGuards: mission=" << cf::guardStateName(m.missionState)
       << " cutscene=" << cf::guardStateName(snap.cutsceneState);
    if (m.hasCharSwapFlag) {
        char sb[40]{};
        std::snprintf(sb, sizeof(sb), " charSwapFlag(0x098F84A8)=0x%02X", static_cast<unsigned>(m.charSwapFlagByte));
        ss << sb;
    } else {
        ss << " charSwapFlag=N/A";
    }
    ss << "\n";

    char ptrBuf[192]{};
    std::snprintf(ptrBuf, sizeof(ptrBuf),
                  "CameraManager: base=0x%llX ptr=0x%llX flagsValid=%d 3F6=0x%02X(genB6=%d) 3F7=0x%02X(genB0=%d,vehB5=%d) 3F9=0x%02X(genB1=%d)",
                  static_cast<unsigned long long>(m.imageBase),
                  static_cast<unsigned long long>(m.camMgrPtr),
                  m.flags.valid ? 1 : 0,
                  static_cast<unsigned>(m.flags.byte3F6),
                  (m.flags.valid && (m.flags.byte3F6 & cf::kCamFlag3F6GenBit6) != 0u) ? 1 : 0,
                  static_cast<unsigned>(m.flags.byte3F7),
                  (m.flags.valid && (m.flags.byte3F7 & cf::kCamFlag3F7GenBit0) != 0u) ? 1 : 0,
                  m.flags.vehicleBit() ? 1 : 0,
                  static_cast<unsigned>(m.flags.byte3F9),
                  (m.flags.valid && (m.flags.byte3F9 & cf::kCamFlag3F9GenBit1) != 0u) ? 1 : 0);
    ss << ptrBuf << "\n";

    if (m.hasCamMgrInternals) {
        char intBuf[256]{};
        std::snprintf(intBuf, sizeof(intBuf),
                      "CameraManagerInternals: activeCam(+0x230)=0x%llX prevCam(+0x2B0)=0x%llX stackDepth(+0x244)=%u curBehav(+0x250)=0x%llX authState(+0x258)=%u holder(+0x298)=0x%llX behavHash=%s(0x%08X %s)",
                      static_cast<unsigned long long>(m.activeCamObjPtr),
                      static_cast<unsigned long long>(m.prevCamObjPtr),
                      m.behavStackDepth,
                      static_cast<unsigned long long>(m.curBehavPtr),
                      m.authState,
                      static_cast<unsigned long long>(m.behavHolderPtr),
                      m.hasActiveBehavHash ? "ok" : "N/A",
                      m.activeBehavHash,
                      m.hasActiveBehavHash ? classifyBehaviourHash(m.activeBehavHash) : "none");
        ss << intBuf << "\n";
    }

    char dirBuf[192]{};
    std::snprintf(dirBuf, sizeof(dirBuf),
                  "CinematicDirector: variantByte=%s(0x%02X) singletonPtr=0x%llX vtbl=0x%llX (rva=0x%08llX, %s)",
                  m.hasDirectorVariant ? "ok" : "N/A",
                  static_cast<unsigned>(m.directorVariant),
                  static_cast<unsigned long long>(m.directorPtr),
                  static_cast<unsigned long long>(m.directorVtbl),
                  static_cast<unsigned long long>(m.directorVtblRva),
                  classifyDirectorVtbl(m.directorVtblRva, m.hasDirectorVtbl));
    ss << dirBuf << "\n";

    char tsBuf[256]{};
    std::snprintf(tsBuf, sizeof(tsBuf),
                  "TimeScale(read-only): valid=%d req=%.4f eff=%.4f lockByte=%s(0x%02X) clampMode=%s(%u) effectListHead=%s(0x%llX)",
                  m.timeScale.valid ? 1 : 0,
                  static_cast<double>(m.timeScale.requested),
                  static_cast<double>(m.timeScale.effective),
                  m.hasTimeScaleLock ? "ok" : "N/A",
                  static_cast<unsigned>(m.timeScaleLockByte),
                  m.hasClampMode ? "ok" : "N/A",
                  m.clampMode,
                  m.hasEffectListHead ? "ok" : "N/A",
                  static_cast<unsigned long long>(m.effectListHead));
    ss << tsBuf << "\n";

    if (m.hasClampFloats) {
        char cfBuf[160]{};
        std::snprintf(cfBuf, sizeof(cfBuf),
                      "TimeScaleClampFloats(0x06DD88F0): [%.4f, %.4f, %.4f, %.4f, %.4f, %.4f]",
                      static_cast<double>(m.clampFloats[0]), static_cast<double>(m.clampFloats[1]),
                      static_cast<double>(m.clampFloats[2]), static_cast<double>(m.clampFloats[3]),
                      static_cast<double>(m.clampFloats[4]), static_cast<double>(m.clampFloats[5]));
        ss << cfBuf << "\n";
    }

    ss << snap.contextCensus;
    if (m.hasCamMgrWindow) {
        ss << "CameraManagerWindow [camMgr+0x3D0 .. +0x43F] (112 bytes):\n";
        for (std::size_t row = 0u; row < kCamMgrDumpSize; row += 16u) {
            char lineBuf[128]{};
            int pos = std::snprintf(lineBuf, sizeof(lineBuf), "  +0x%03X:",
                                    static_cast<unsigned>(kCamMgrDumpBaseOffset + row));
            for (std::size_t col = 0u; col < 16u && (row + col) < kCamMgrDumpSize; ++col) {
                pos += std::snprintf(lineBuf + pos, sizeof(lineBuf) - static_cast<std::size_t>(pos),
                                     " %02X", static_cast<unsigned>(m.camMgrWindow[row + col]));
            }
            ss << lineBuf << "\n";
        }
    } else {
        ss << "CameraManagerWindow: unavailable\n";
    }
}

void appendCallLine(std::ostringstream& ss,
                    const CameraCallRecord& c,
                    uint64_t originMs,
                    uintptr_t imageBase,
                    bool signedTimestamps) {
    if (signedTimestamps) {
        ss << "  " << formatSignedDeltaMs(c.timestampMs, originMs) << " " << cameraCallKindName(c.kind);
    } else {
        const uint64_t relMs = (c.timestampMs >= originMs) ? (c.timestampMs - originMs) : 0u;
        ss << "  +" << relMs << "ms " << cameraCallKindName(c.kind);
    }
    if (c.kind == CameraCallKind::VehicleSetter) {
        ss << " in=" << static_cast<unsigned>(c.arg0)
           << " fwd=" << static_cast<unsigned>(c.forwarded);
    } else if (c.kind == CameraCallKind::ForceCinRender) {
        ss << " render=" << static_cast<unsigned>(c.arg0)
           << " extra=" << static_cast<unsigned>(c.arg1);
    } else if (c.kind == CameraCallKind::HeadshotRegister) {
        char entBuf[64]{};
        std::snprintf(entBuf, sizeof(entBuf), " ped=0x%016llX:%016llX arg2=%u arg3=%u",
                      static_cast<unsigned long long>(c.entityLo),
                      static_cast<unsigned long long>(c.entityHi),
                      static_cast<unsigned>(c.arg0),
                      static_cast<unsigned>(c.arg1));
        ss << entBuf;
    } else if (c.kind == CameraCallKind::AudioSlowmoAct || c.kind == CameraCallKind::AudioSlowmoDeact) {
        char hBuf[32]{};
        std::snprintf(hBuf, sizeof(hBuf), " modeHash=0x%08X", c.argU32);
        ss << hBuf;
    } else if (c.kind == CameraCallKind::PlayBehaviourById) {
        char bBuf[160]{};
        std::snprintf(bBuf, sizeof(bBuf),
                      " camMgr=0x%llX behavId=0x%08X(%s) blend=%.3f mode=%u arg5=%u depth=%u",
                      static_cast<unsigned long long>(c.camMgrPtr),
                      c.argU32,
                      classifyBehaviourHash(c.argU32),
                      static_cast<double>(c.argFloat),
                      c.argU32_2,
                      c.argU32_3,
                      c.stackDepth);
        ss << bBuf;
    } else if (c.kind == CameraCallKind::PushBehaviourStack) {
        char bBuf[192]{};
        std::snprintf(bBuf, sizeof(bBuf),
                      " camMgr=0x%llX res=0x%llX behavId=0x%08X(%s) blend=%.3f mode=%u arg5=%u depth=%u",
                      static_cast<unsigned long long>(c.camMgrPtr),
                      static_cast<unsigned long long>(c.behavResPtr),
                      c.argU32,
                      classifyBehaviourHash(c.argU32),
                      static_cast<double>(c.argFloat),
                      c.argU32_2,
                      c.argU32_3,
                      c.stackDepth);
        ss << bBuf;
    } else if (c.kind == CameraCallKind::CamContextUpdate) {
        char bBuf[160]{};
        std::snprintf(bBuf, sizeof(bBuf),
                      " hash=0x%08X(%s) action=%s pre=0x%02X post=0x%02X cleared=%u",
                      c.argU32,
                      classifyBehaviourHash(c.argU32),
                      cf::contextGateActionName(static_cast<cf::ContextGateAction>(c.argU32_2)),
                      static_cast<unsigned>(c.arg0),
                      static_cast<unsigned>(c.arg1),
                      static_cast<unsigned>(c.forwarded));
        ss << bBuf;
        if (c.argU32 == cf::kCamBehavHashJumpCandidate) {
            ss << " forceFlag=" << c.forceFlag << " allowStop=" << static_cast<unsigned>(c.allowStop)
               << " swap=" << cf::guardStateName(c.swap)
               << " storyFresh=" << c.jumpStory.fresh << " storyBlocked=" << c.jumpStory.blocked
               << " sampledCutscene=" << cf::guardStateName(c.jumpStory.cutscene)
               << " inVehicle=" << c.jumpStory.inVehicle;
        }
    }
    ss << " ret=" << formatAddrOrRva(c.returnAddress, imageBase)
       << " mission=" << cf::guardStateName(c.missionState)
       << " cutscene=" << cf::guardStateName(c.cutsceneState);
    if (c.flagsValid) {
        char fBuf[64]{};
        std::snprintf(fBuf, sizeof(fBuf), " flags[3F6=%02X 3F7=%02X 3F9=%02X]",
                      static_cast<unsigned>(c.byte3F6),
                      static_cast<unsigned>(c.byte3F7),
                      static_cast<unsigned>(c.byte3F9));
        ss << fBuf;
    }
    ss << "\n";
}

void appendObserverSummary(std::ostringstream& ss,
                           const std::vector<CameraCallRecord>& calls,
                           const CameraTraceHookStatus& hooks) {
    ss << "observers: vehSetter=" << (hooks.vehicleSetterObserved ? "ON" : "OFF")
       << " headshotReg=" << (hooks.headshotObserved ? "ON" : "OFF")
       << " playBehav=" << (hooks.playBehaviourByIdHooked ? "ON" : "OFF")
       << " pushBehav=" << (hooks.pushBehaviourStackHooked ? "ON" : "OFF")
       << " forceCinRender=" << (hooks.forceCinRenderHooked ? "ON" : "OFF")
       << " audioSlowmoAct=" << (hooks.audioSlowmoActHooked ? "ON" : "OFF")
       << " audioSlowmoDeact=" << (hooks.audioSlowmoDeactHooked ? "ON" : "OFF") << "\n";
    if (!hooks.playBehaviourByIdErr.empty()) ss << "  playBehaviourByIdErr: " << hooks.playBehaviourByIdErr << "\n";
    if (!hooks.pushBehaviourStackErr.empty()) ss << "  pushBehaviourStackErr: " << hooks.pushBehaviourStackErr << "\n";
    if (!hooks.forceCinRenderErr.empty()) ss << "  forceCinRenderErr: " << hooks.forceCinRenderErr << "\n";
    if (!hooks.audioSlowmoActErr.empty()) ss << "  audioSlowmoActErr: " << hooks.audioSlowmoActErr << "\n";
    if (!hooks.audioSlowmoDeactErr.empty()) ss << "  audioSlowmoDeactErr: " << hooks.audioSlowmoDeactErr << "\n";

    uint32_t cntVeh = 0u, cntForce = 0u, cntHs = 0u, cntAct = 0u, cntDeact = 0u, cntPlay = 0u, cntPush = 0u, cntCtx = 0u;
    for (const auto& c : calls) {
        switch (c.kind) {
        case CameraCallKind::VehicleSetter:      ++cntVeh; break;
        case CameraCallKind::ForceCinRender:     ++cntForce; break;
        case CameraCallKind::HeadshotRegister:   ++cntHs; break;
        case CameraCallKind::AudioSlowmoAct:     ++cntAct; break;
        case CameraCallKind::AudioSlowmoDeact:   ++cntDeact; break;
        case CameraCallKind::PlayBehaviourById:  ++cntPlay; break;
        case CameraCallKind::PushBehaviourStack: ++cntPush; break;
        case CameraCallKind::CamContextUpdate:   ++cntCtx; break;
        default: break;
        }
    }
    ss << "call_counts: CamContextUpdate=" << cntCtx
       << " PlayBehaviourById=" << cntPlay
       << " PushBehaviourStack=" << cntPush
       << " VehicleCamSetter=" << cntVeh
       << " ForceCinRender=" << cntForce
       << " HeadshotRegister=" << cntHs
       << " AudioSlowmoAct=" << cntAct
       << " AudioSlowmoDeact=" << cntDeact << "\n";
}

}  // namespace

const char* classifyBehaviourHash(uint32_t hash) noexcept {
    if (hash == cf::kCamBehavHashJumpCandidate) return "jump_candidate";
    if (hash == mm::kCamBehavHashCombat)  return "combat";
    if (hash == mm::kCamBehavHashVehicle) return "vehicle";
    if (hash == mm::kCamBehavHashClass2)  return "class2";
    return "other";
}

bool isCameraEventStillActive(const CameraDiagSnapshot& snap) noexcept {
    if (snap.queries.hasCinRender && snap.queries.cinRender) return true;
    if (snap.mem.flags.valid && ((snap.mem.flags.byte3F6 & 0x01u) != 0u || (snap.mem.flags.byte3F9 & 0x80u) != 0u)) {
        return true;
    }
    if (anySm1ClassFlagSet(snap.mem)) return true;
    if (snap.mem.hasClampFloats && snap.mem.clampFloats[0] < 0.999f) return true;
    return false;
}

bool detectCameraAutoTrigger(const CameraDiagSnapshot* prev,
                             const CameraDiagSnapshot& cur,
                             std::string& reasonOut) {
    reasonOut.clear();
    // Skip active story cutscenes so story sequences do not flood disk with auto-captures.
    if (cur.cutsceneState == cf::GuardState::Active) {
        return false;
    }

    const bool curSm4   = cur.mem.flags.valid && ((cur.mem.flags.byte3F9 & 0x80u) != 0u);
    const bool prevSm4  = prev && prev->mem.flags.valid && ((prev->mem.flags.byte3F9 & 0x80u) != 0u);

    const bool curCin   = (cur.queries.hasCinRender && cur.queries.cinRender) ||
                          (cur.mem.flags.valid && ((cur.mem.flags.byte3F6 & 0x01u) != 0u));
    const bool prevCin  = prev && ((prev->queries.hasCinRender && prev->queries.cinRender) ||
                                   (prev->mem.flags.valid && ((prev->mem.flags.byte3F6 & 0x01u) != 0u)));

    const bool curCls   = anySm1ClassFlagSet(cur.mem);
    const bool prevCls  = prev && anySm1ClassFlagSet(prev->mem);

    const bool curSlot0  = cur.mem.hasClampFloats && cur.mem.clampFloats[0] < 0.999f;
    const bool prevSlot0 = prev && prev->mem.hasClampFloats && prev->mem.clampFloats[0] < 0.999f;

    const bool sm4Rise   = curSm4 && !prevSm4;
    const bool cinRise   = curCin && !prevCin;
    const bool clsRise   = curCls && !prevCls;
    const bool slot0Drop = curSlot0 && !prevSlot0;

    if (!sm4Rise && !cinRise && !clsRise && !slot0Drop) {
        return false;
    }

    std::ostringstream ss;
    ss << "AUTO:";
    if (sm4Rise) ss << " +0x3F9.b7(SM4)";
    if (cinRise) ss << " cinRender";
    if (clsRise) {
        ss << " SM1[";
        bool first = true;
        for (uint32_t off = 0x3F0u; off <= 0x3F5u; ++off) {
            if (windowByteOrZero(cur.mem, off) != 0u) {
                char b[16]{};
                std::snprintf(b, sizeof(b), "%s+0x%03X", first ? "" : ",", off);
                ss << b;
                first = false;
            }
        }
        ss << "]";
    }
    if (slot0Drop) {
        char b[32]{};
        std::snprintf(b, sizeof(b), " slot0=%.4f", static_cast<double>(cur.mem.clampFloats[0]));
        ss << b;
    }
    if (cur.mem.hasActiveBehavHash && cur.mem.activeBehavHash != 0u) {
        char b[48]{};
        std::snprintf(b, sizeof(b), " behav=0x%08X(%s)",
                      cur.mem.activeBehavHash, classifyBehaviourHash(cur.mem.activeBehavHash));
        ss << b;
    }
    reasonOut = ss.str();
    return true;
}

void CameraRollingCapture::prunePreRing(uint64_t nowMs) {
    while (!preRing_.empty()) {
        const bool tooOld = (nowMs > preRing_.front().timestampMs) &&
                            ((nowMs - preRing_.front().timestampMs) > kCamRollingPreRollMs);
        if (tooOld || preRing_.size() > kCamRollingMaxPreTicks) {
            preRing_.pop_front();
        } else {
            break;
        }
    }
}

void CameraRollingCapture::beginCapture(const CameraDiagSnapshot& snap, bool isAuto, std::string reason) {
    capturing_      = true;
    readyToFlush_   = false;
    isAutoCapture_  = isAuto;
    triggerMs_      = snap.timestampMs;
    postDeadlineMs_ = snap.timestampMs + kCamRollingPostRollMs;
    triggerReason_  = std::move(reason);
    triggerSnap_    = snap;
    triggerSnap_.contextCensus = captureCameraContextCensus(snap);

    prunePreRing(snap.timestampMs);
    preFrozen_.assign(preRing_.begin(), preRing_.end());
    postTicks_.clear();
    postTicks_.push_back(snap);
}

CameraRollingEvent CameraRollingCapture::pushTick(const CameraDiagSnapshot& snap, bool allowAutoTrigger) {
    if (capturing_) {
        if (postTicks_.size() < kCamRollingMaxPostTicks) {
            postTicks_.push_back(snap);
        }
        // Keep the pre-roll ring warm too so the next shot after this capture still has history.
        preRing_.push_back(snap);
        prunePreRing(snap.timestampMs);
        lastSample_    = snap;
        hasLastSample_ = true;

        // If the camera event is still active past +10s, extend up to the 20s hard cap.
        const uint64_t hardCapMs = triggerMs_ + kCamRollingMaxPostCapMs;
        if (isCameraEventStillActive(snap) && (snap.timestampMs + 2000u) > postDeadlineMs_ && postDeadlineMs_ < hardCapMs) {
            postDeadlineMs_ = std::min(snap.timestampMs + 2000u, hardCapMs);
        }

        if (snap.timestampMs >= postDeadlineMs_ || postTicks_.size() >= kCamRollingMaxPostTicks) {
            readyToFlush_ = true;
            return CameraRollingEvent::ReadyToFlush;
        }
        return CameraRollingEvent::None;
    }

    std::string reason;
    const bool inCooldown = snap.timestampMs < cooldownUntilMs_;
    const bool autoHit = allowAutoTrigger && !inCooldown &&
                         detectCameraAutoTrigger(hasLastSample_ ? &lastSample_ : nullptr, snap, reason);

    if (autoHit) {
        beginCapture(snap, /*isAuto=*/true, std::move(reason));
        lastSample_    = snap;
        hasLastSample_ = true;
        return CameraRollingEvent::AutoTriggered;
    }

    preRing_.push_back(snap);
    prunePreRing(snap.timestampMs);
    lastSample_    = snap;
    hasLastSample_ = true;
    return CameraRollingEvent::None;
}

bool CameraRollingCapture::triggerManual(const CameraDiagSnapshot& snap) {
    if (capturing_) return false;
    beginCapture(snap, /*isAuto=*/false, "MANUAL (O key / menu)");
    lastSample_    = snap;
    hasLastSample_ = true;
    return true;
}

CameraRollingReportBundle CameraRollingCapture::buildBundle(const CameraDiagSnapshot& endSnap) {
    CameraRollingReportBundle b{};
    b.isAuto        = isAutoCapture_;
    b.triggerMs     = triggerMs_;
    b.windowStartMs = (triggerMs_ > kCamRollingPreRollMs) ? (triggerMs_ - kCamRollingPreRollMs) : 0u;
    if (!preFrozen_.empty() && preFrozen_.front().timestampMs < b.windowStartMs) {
        b.windowStartMs = preFrozen_.front().timestampMs;
    }
    b.windowEndMs   = endSnap.timestampMs;
    b.triggerReason = triggerReason_;
    b.triggerSnap   = triggerSnap_;
    b.endSnap       = endSnap;
    b.endSnap.contextCensus = captureCameraContextCensus(endSnap);
    b.preTickCount  = preFrozen_.size();
    b.postTickCount = postTicks_.size();

    // Build unified chronological transition timeline across pre-roll -> trigger -> post-roll.
    const CameraDiagSnapshot* prev = nullptr;
    auto processSample = [&](const CameraDiagSnapshot& s, bool isTriggerTick) {
        if (!prev) {
            if (isTriggerTick) {
                CameraStateTransition tr{};
                tr.timestampMs = s.timestampMs;
                tr.summary     = "[TRIGGER] " + triggerReason_;
                b.transitions.push_back(std::move(tr));
            }
            prev = &s;
            return;
        }
        CameraStateTransition tr{};
        const bool changed = diffCameraSnapshots(*prev, s, tr);
        if (isTriggerTick) {
            tr.timestampMs = s.timestampMs;
            if (changed) {
                tr.summary = "[TRIGGER] " + triggerReason_ + " | " + tr.summary;
            } else {
                tr.summary = "[TRIGGER] " + triggerReason_;
            }
            b.transitions.push_back(std::move(tr));
            prev = &s;
        } else if (changed && b.transitions.size() < 512u) {
            b.transitions.push_back(std::move(tr));
            prev = &s;
        }
    };

    for (const auto& s : preFrozen_) {
        processSample(s, /*isTriggerTick=*/false);
    }
    for (std::size_t i = 0u; i < postTicks_.size(); ++i) {
        processSample(postTicks_[i], /*isTriggerTick=*/(i == 0u));
    }
    return b;
}

bool CameraRollingCapture::takeReadyReport(CameraRollingReportBundle& out) {
    if (!capturing_ || !readyToFlush_) return false;
    const CameraDiagSnapshot endSnap = postTicks_.empty() ? triggerSnap_ : postTicks_.back();
    out = buildBundle(endSnap);
    const uint64_t endMs = endSnap.timestampMs;
    capturing_       = false;
    readyToFlush_    = false;
    cooldownUntilMs_ = endMs + kCamRollingAutoCooldownMs;
    preFrozen_.clear();
    postTicks_.clear();
    return true;
}

bool CameraRollingCapture::forceFinishNow(const CameraDiagSnapshot& endSnap, CameraRollingReportBundle& out) {
    if (!capturing_) return false;
    if (postTicks_.empty() || postTicks_.back().timestampMs != endSnap.timestampMs) {
        postTicks_.push_back(endSnap);
    }
    out = buildBundle(endSnap);
    capturing_       = false;
    readyToFlush_    = false;
    cooldownUntilMs_ = endSnap.timestampMs + kCamRollingAutoCooldownMs;
    preFrozen_.clear();
    postTicks_.clear();
    return true;
}

// Script thread only. Freeze the report here so formatting never follows old game pointers.
// The rolling pre/post buffers do not need an array walk on every frame.
std::string captureCameraContextCensus(const CameraDiagSnapshot& snap) {
    if (!snap.devMode) return {};
    const auto& mem = snap.mem;
    const uintptr_t mgr = mem.camMgrPtr;
    if (!snap.cameraAnchorsMatched || !mem.baseValid || !mem.hasCamMgrPtr || !mgr)
        return "CameraContextCensus: unavailable\n";

    std::ostringstream ss;
    uintptr_t owner{}, provider{};
    uint8_t value{};
    const bool hasOwner = readPodGuarded(mgr + 0x2C0u, owner);
    const bool hasProvider = readPodGuarded(mgr + 0x2C8u, provider);
    const bool hasByte = hasProvider && provider && readPodGuarded(provider, value);
    auto field = [&](const char* label, bool valid, uintptr_t data) {
        ss << label;
        if (valid) ss << "0x" << std::hex << std::uppercase << data << std::dec;
        else ss << "N/A";
    };
    ss << "CameraManagerWindow";
    field(" mgr+0x2C0=", hasOwner, owner);
    field(" mgr+0x2C8=", hasProvider, provider);
    field(" *(mgr+0x2C8)=", hasByte, value);
    ss << "\nCameraContextCensus";
    uint32_t count{};
    uintptr_t array{};
    if (!readPodGuarded(mgr + 0x27Cu, count)) return ss.str() + ": count unavailable\n";
    ss << " count(+0x27C)=" << count;
    if (count > kMaxCameraContexts) return ss.str() + " exceeds limit, skipped\n";
    if (!readPodGuarded(mgr + 0x280u, array) || (count && !array))
        return ss.str() + " array(+0x280) unavailable\n";
    field(" array(+0x280)=", true, array);
    ss << '\n';
    for (uint32_t i = 0; i < count; ++i) {
        uintptr_t ctx{}, meta{};
        uint32_t key{}, m10{}, m14{}, m18{};
        uint8_t m26{}, flags{};
        ss << "  ctx[" << i << "] ";
        if (!readPodGuarded(array + i * sizeof(uintptr_t), ctx) || !ctx ||
            !readPodGuarded(ctx, meta) || !meta || !readPodGuarded(meta, key) ||
            !readPodGuarded(meta + 0x10u, m10) || !readPodGuarded(meta + 0x14u, m14) ||
            !readPodGuarded(meta + 0x18u, m18) || !readPodGuarded(meta + 0x26u, m26) ||
            !readPodGuarded(ctx + 0x34u, flags)) {
            ss << "unavailable\n";
            continue;
        }
        char row[192]{};
        std::snprintf(row, sizeof(row),
                      "key=0x%08X metadata+0x10=0x%08X +0x14=0x%08X +0x18=0x%08X +0x26=0x%02X bit0=%u ctx+0x34=0x%02X\n",
                      key, m10, m14, m18, static_cast<unsigned>(m26), m26 & 1u, static_cast<unsigned>(flags));
        ss << row;
    }
    return ss.str();
}

CameraMemoryDiag captureCameraMemoryDiag(uintptr_t imageBase) noexcept {
    CameraMemoryDiag out{};
    if (imageBase == 0u) return out;

    out.baseValid    = true;
    out.imageBase    = imageBase;
    out.missionState = cf::readMissionStateGuarded(imageBase);
    out.flags        = cf::readCamForceFlagsGuarded(imageBase);
    out.timeScale    = cf::readTimeScaleGuarded(imageBase);

    out.hasCharSwapFlag = readPodGuarded(imageBase + mm::kRvaCharSwapFlagByte, out.charSwapFlagByte);

    uintptr_t mgr = 0u;
    if (readPodGuarded(imageBase + cf::kRvaCamMgrSingletonPtr, mgr)) {
        out.hasCamMgrPtr = true;
        out.camMgrPtr    = mgr;
        if (mgr != 0u) {
            out.hasCamMgrWindow = readBytesGuarded(mgr + kCamMgrDumpBaseOffset,
                                                   out.camMgrWindow.data(),
                                                   out.camMgrWindow.size());
            const bool okActive = readPodGuarded(mgr + mm::kCamMgrOffActiveCamObj, out.activeCamObjPtr);
            const bool okDepth  = readPodGuarded(mgr + mm::kCamMgrOffStackDepth, out.behavStackDepth);
            const bool okCurBeh = readPodGuarded(mgr + mm::kCamMgrOffCurBehavPtr, out.curBehavPtr);
            const bool okAuth   = readPodGuarded(mgr + mm::kCamMgrOffAuthState, out.authState);
            const bool okHolder = readPodGuarded(mgr + mm::kCamMgrOffBehavHolder, out.behavHolderPtr);
            const bool okPrev   = readPodGuarded(mgr + mm::kCamMgrOffPrevCamObj, out.prevCamObjPtr);
            out.hasCamMgrInternals = okActive && okDepth && okCurBeh && okAuth && okHolder && okPrev;
            if (okHolder && out.behavHolderPtr != 0u) {
                uintptr_t innerObj = 0u;
                if (readPodGuarded(out.behavHolderPtr, innerObj) && innerObj != 0u) {
                    out.hasActiveBehavHash = readPodGuarded(innerObj, out.activeBehavHash);
                }
            }
        }
    }

    out.hasDirectorVariant = readPodGuarded(imageBase + mm::kRvaDirectorVariantByte, out.directorVariant);

    uintptr_t dirPtr = 0u;
    if (readPodGuarded(imageBase + mm::kRvaDirectorSingletonPtr, dirPtr)) {
        out.hasDirectorPtr = true;
        out.directorPtr    = dirPtr;
        if (dirPtr != 0u) {
            uintptr_t vtbl = 0u;
            if (readPodGuarded(dirPtr, vtbl)) {
                out.hasDirectorVtbl = true;
                out.directorVtbl    = vtbl;
                if (vtbl >= imageBase && vtbl < imageBase + mm::kExpectedPeImageSize) {
                    out.directorVtblRva = static_cast<uint64_t>(vtbl - imageBase);
                }
            }
        }
    }

    out.hasTimeScaleLock  = readPodGuarded(imageBase + mm::kRvaTimeScaleLockByte, out.timeScaleLockByte);
    out.hasClampMode      = readPodGuarded(imageBase + mm::kRvaTimeScaleClampMode, out.clampMode);
    out.hasClampFloats    = readBytesGuarded(imageBase + mm::kRvaTimeScaleClampFloats,
                                             out.clampFloats.data(),
                                             sizeof(out.clampFloats));
    out.hasEffectListHead = readPodGuarded(imageBase + mm::kRvaTimeScaleEffectHead, out.effectListHead);
    return out;
}

bool diffCameraSnapshots(const CameraDiagSnapshot& prev,
                         const CameraDiagSnapshot& cur,
                         CameraStateTransition& out) {
    out = {};
    out.timestampMs = cur.timestampMs;

    std::ostringstream ss;
    bool changed = false;

    auto appendFlagDiff = [&](const char* label, bool hasA, bool valA, bool hasB, bool valB) {
        if (hasA == hasB && (!hasA || valA == valB)) return;
        if (changed) ss << " | ";
        ss << label << ":" << triBoolStr(hasA, valA) << "->" << triBoolStr(hasB, valB);
        changed = true;
    };

    appendFlagDiff("cinRender", prev.queries.hasCinRender, prev.queries.cinRender,
                   cur.queries.hasCinRender, cur.queries.cinRender);
    appendFlagDiff("cinIdle", prev.queries.hasCinIdle, prev.queries.cinIdle,
                   cur.queries.hasCinIdle, cur.queries.cinIdle);
    appendFlagDiff("gameplayCam", prev.queries.hasGameplay, prev.queries.gameplay,
                   cur.queries.hasGameplay, cur.queries.gameplay);
    appendFlagDiff("hint", prev.queries.hasHint, prev.queries.hint,
                   cur.queries.hasHint, cur.queries.hint);
    appendFlagDiff("vehRender", prev.queries.hasVehRender, prev.queries.vehRender,
                   cur.queries.hasVehRender, cur.queries.vehRender);

    if (prev.queries.hasGameplayFov && cur.queries.hasGameplayFov &&
        std::fabs(cur.queries.gameplayFov - prev.queries.gameplayFov) > 0.25f) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "gpFov:%.2f->%.2f",
                      static_cast<double>(prev.queries.gameplayFov),
                      static_cast<double>(cur.queries.gameplayFov));
        if (changed) ss << " | ";
        ss << buf;
        changed = true;
    }

    if (prev.queries.hasFinalFov && cur.queries.hasFinalFov &&
        std::fabs(cur.queries.finalFov - prev.queries.finalFov) > 0.25f) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "finalFov:%.2f->%.2f",
                      static_cast<double>(prev.queries.finalFov),
                      static_cast<double>(cur.queries.finalFov));
        if (changed) ss << " | ";
        ss << buf;
        changed = true;
    }

    if (prev.mem.timeScale.valid != cur.mem.timeScale.valid ||
        (cur.mem.timeScale.valid &&
         (std::fabs(cur.mem.timeScale.requested - prev.mem.timeScale.requested) > 1e-4f ||
          std::fabs(cur.mem.timeScale.effective - prev.mem.timeScale.effective) > 1e-4f))) {
        char buf[96]{};
        std::snprintf(buf, sizeof(buf), "tsReq:%.4f->%.4f tsEff:%.4f->%.4f",
                      static_cast<double>(prev.mem.timeScale.requested),
                      static_cast<double>(cur.mem.timeScale.requested),
                      static_cast<double>(prev.mem.timeScale.effective),
                      static_cast<double>(cur.mem.timeScale.effective));
        if (changed) ss << " | ";
        ss << buf;
        changed = true;
    }

    if (prev.mem.hasClampFloats != cur.mem.hasClampFloats ||
        (cur.mem.hasClampFloats && std::fabs(cur.mem.clampFloats[0] - prev.mem.clampFloats[0]) > 1e-4f)) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "slot0:%.4f->%.4f",
                      static_cast<double>(prev.mem.clampFloats[0]),
                      static_cast<double>(cur.mem.clampFloats[0]));
        if (changed) ss << " | ";
        ss << buf;
        changed = true;
    }

    if (prev.mem.hasActiveBehavHash != cur.mem.hasActiveBehavHash ||
        (cur.mem.hasActiveBehavHash && prev.mem.activeBehavHash != cur.mem.activeBehavHash)) {
        char buf[96]{};
        std::snprintf(buf, sizeof(buf), "behav:0x%08X(%s)->0x%08X(%s)",
                      prev.mem.activeBehavHash, classifyBehaviourHash(prev.mem.activeBehavHash),
                      cur.mem.activeBehavHash, classifyBehaviourHash(cur.mem.activeBehavHash));
        if (changed) ss << " | ";
        ss << buf;
        changed = true;
    }

    if (prev.mem.hasCamMgrInternals && cur.mem.hasCamMgrInternals) {
        if (prev.mem.behavStackDepth != cur.mem.behavStackDepth) {
            char buf[48]{};
            std::snprintf(buf, sizeof(buf), "stackDepth:%u->%u",
                          prev.mem.behavStackDepth, cur.mem.behavStackDepth);
            if (changed) ss << " | ";
            ss << buf;
            changed = true;
        }
        if (prev.mem.authState != cur.mem.authState) {
            char buf[48]{};
            std::snprintf(buf, sizeof(buf), "authState:%u->%u",
                          prev.mem.authState, cur.mem.authState);
            if (changed) ss << " | ";
            ss << buf;
            changed = true;
        }
        if (prev.mem.activeCamObjPtr != cur.mem.activeCamObjPtr) {
            char buf[80]{};
            std::snprintf(buf, sizeof(buf), "activeCam:0x%llX->0x%llX",
                          static_cast<unsigned long long>(prev.mem.activeCamObjPtr),
                          static_cast<unsigned long long>(cur.mem.activeCamObjPtr));
            if (changed) ss << " | ";
            ss << buf;
            changed = true;
        }
    }

    if (prev.mem.hasTimeScaleLock != cur.mem.hasTimeScaleLock ||
        prev.mem.timeScaleLockByte != cur.mem.timeScaleLockByte) {
        char buf[48]{};
        std::snprintf(buf, sizeof(buf), "tsLock:0x%02X->0x%02X",
                      static_cast<unsigned>(prev.mem.timeScaleLockByte),
                      static_cast<unsigned>(cur.mem.timeScaleLockByte));
        if (changed) ss << " | ";
        ss << buf;
        changed = true;
    }

    if (prev.mem.hasEffectListHead != cur.mem.hasEffectListHead ||
        prev.mem.effectListHead != cur.mem.effectListHead) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "tsEffects:0x%llX->0x%llX",
                      static_cast<unsigned long long>(prev.mem.effectListHead),
                      static_cast<unsigned long long>(cur.mem.effectListHead));
        if (changed) ss << " | ";
        ss << buf;
        changed = true;
    }

    if (prev.mem.missionState != cur.mem.missionState) {
        if (changed) ss << " | ";
        ss << "mission:" << cf::guardStateName(prev.mem.missionState)
           << "->" << cf::guardStateName(cur.mem.missionState);
        changed = true;
    }

    if (prev.cutsceneState != cur.cutsceneState) {
        if (changed) ss << " | ";
        ss << "cutscene:" << cf::guardStateName(prev.cutsceneState)
           << "->" << cf::guardStateName(cur.cutsceneState);
        changed = true;
    }

    if (prev.mem.hasCharSwapFlag != cur.mem.hasCharSwapFlag ||
        prev.mem.charSwapFlagByte != cur.mem.charSwapFlagByte) {
        char buf[48]{};
        std::snprintf(buf, sizeof(buf), "charSwap:0x%02X->0x%02X",
                      static_cast<unsigned>(prev.mem.charSwapFlagByte),
                      static_cast<unsigned>(cur.mem.charSwapFlagByte));
        if (changed) ss << " | ";
        ss << buf;
        changed = true;
    }

    if (prev.mem.directorPtr != cur.mem.directorPtr || prev.mem.directorVtblRva != cur.mem.directorVtblRva) {
        char buf[80]{};
        std::snprintf(buf, sizeof(buf), "director:0x%llX(0x%08llX)->0x%llX(0x%08llX)",
                      static_cast<unsigned long long>(prev.mem.directorPtr),
                      static_cast<unsigned long long>(prev.mem.directorVtblRva),
                      static_cast<unsigned long long>(cur.mem.directorPtr),
                      static_cast<unsigned long long>(cur.mem.directorVtblRva));
        if (changed) ss << " | ";
        ss << buf;
        changed = true;
    }

    if (prev.mem.hasCamMgrWindow && cur.mem.hasCamMgrWindow) {
        for (std::size_t i = 0u; i < kCamMgrDumpSize; ++i) {
            if (prev.mem.camMgrWindow[i] != cur.mem.camMgrWindow[i]) {
                out.camMgrDiffs.push_back({
                    kCamMgrDumpBaseOffset + static_cast<uint32_t>(i),
                    prev.mem.camMgrWindow[i],
                    cur.mem.camMgrWindow[i]
                });
            }
        }
        if (!out.camMgrDiffs.empty()) {
            if (changed) ss << " | ";
            ss << "camMgrDiffs(" << out.camMgrDiffs.size() << "):";
            const std::size_t show = (out.camMgrDiffs.size() < 12u) ? out.camMgrDiffs.size() : 12u;
            for (std::size_t i = 0u; i < show; ++i) {
                char b[32]{};
                std::snprintf(b, sizeof(b), " +0x%03X:%02X->%02X",
                              out.camMgrDiffs[i].offset,
                              static_cast<unsigned>(out.camMgrDiffs[i].oldValue),
                              static_cast<unsigned>(out.camMgrDiffs[i].newValue));
                ss << b;
            }
            if (out.camMgrDiffs.size() > show) {
                ss << " ...";
            }
            changed = true;
        }
    } else if (prev.mem.flags.valid != cur.mem.flags.valid ||
               prev.mem.flags.byte3F6 != cur.mem.flags.byte3F6 ||
               prev.mem.flags.byte3F7 != cur.mem.flags.byte3F7 ||
               prev.mem.flags.byte3F9 != cur.mem.flags.byte3F9) {
        char buf[96]{};
        std::snprintf(buf, sizeof(buf), "flags[3F6:%02X->%02X 3F7:%02X->%02X 3F9:%02X->%02X]",
                      static_cast<unsigned>(prev.mem.flags.byte3F6), static_cast<unsigned>(cur.mem.flags.byte3F6),
                      static_cast<unsigned>(prev.mem.flags.byte3F7), static_cast<unsigned>(cur.mem.flags.byte3F7),
                      static_cast<unsigned>(prev.mem.flags.byte3F9), static_cast<unsigned>(cur.mem.flags.byte3F9));
        if (changed) ss << " | ";
        ss << buf;
        changed = true;
    }

    if (!changed) return false;
    out.summary = ss.str();
    return true;
}

std::string formatCameraStateReport(const CameraDiagSnapshot& snap,
                                    const std::vector<CameraCallRecord>& recentCalls) {
    std::ostringstream ss;
    ss << "# Kuro MDRenu Camera State Snapshot (DevMode read-only diagnostic)\n";
    ss << "# WARNING: Don't report issues with DevMode on unless told to do so.\n\n";
    appendSnapshotSection(ss, snap, "Instant Camera State");
    ss << "\n=== Recent Camera Hook Calls (" << recentCalls.size() << ") ===\n";
    if (recentCalls.empty()) {
        ss << "  (none recorded)\n";
    } else {
        const uint64_t baseMs = recentCalls.front().timestampMs;
        for (const auto& c : recentCalls) {
            appendCallLine(ss, c, baseMs, snap.mem.imageBase, /*signedTimestamps=*/false);
        }
    }
    return ss.str();
}

std::string formatCameraTraceReport(const CameraDiagSnapshot& startSnap,
                                    const CameraDiagSnapshot& endSnap,
                                    const std::vector<CameraCallRecord>& calls,
                                    uint32_t droppedCalls,
                                    const std::vector<CameraStateTransition>& transitions,
                                    uint64_t durationMs,
                                    const CameraTraceHookStatus& hooks) {
    std::ostringstream ss;
    ss << "# Kuro MDRenu Camera Call & State Trace (DevMode read-only observer)\n";
    ss << "# WARNING: Don't report issues with DevMode on unless told to do so.\n";
    ss << "duration_ms=" << durationMs
       << " captured_calls=" << calls.size()
       << " dropped_calls=" << droppedCalls
       << " state_transitions=" << transitions.size() << "\n";

    appendObserverSummary(ss, calls, hooks);
    ss << "\n";

    appendSnapshotSection(ss, startSnap, "Start Camera State");
    ss << "\n=== Observed Camera / Audio-SlowMo Function Calls (" << calls.size() << ") ===\n";
    if (calls.empty()) {
        ss << "  (no calls observed during trace window)\n";
    } else {
        for (const auto& c : calls) {
            appendCallLine(ss, c, startSnap.timestampMs, startSnap.mem.imageBase, /*signedTimestamps=*/false);
        }
    }

    ss << "\n=== Per-Tick State & CameraManager Window Transitions (" << transitions.size() << ") ===\n";
    if (transitions.empty()) {
        ss << "  (no state transitions observed during trace window)\n";
    } else {
        for (const auto& tr : transitions) {
            const uint64_t relMs = (tr.timestampMs >= startSnap.timestampMs)
                ? (tr.timestampMs - startSnap.timestampMs)
                : 0u;
            ss << "  +" << relMs << "ms " << tr.summary << "\n";
        }
    }

    ss << "\n";
    appendSnapshotSection(ss, endSnap, "End Camera State");
    return ss.str();
}

std::string formatCameraRollingReport(const CameraRollingReportBundle& bundle,
                                      const std::vector<CameraCallRecord>& calls,
                                      uint64_t totalRingCallsRecorded,
                                      const CameraTraceHookStatus& hooks) {
    const uint64_t preSpanMs  = (bundle.triggerMs >= bundle.windowStartMs) ? (bundle.triggerMs - bundle.windowStartMs) : 0u;
    const uint64_t postSpanMs = (bundle.windowEndMs >= bundle.triggerMs) ? (bundle.windowEndMs - bundle.triggerMs) : 0u;

    std::ostringstream ss;
    ss << "# Kuro MDRenu Rolling Camera Trace (-10s .. +10s DevMode read-only observer)\n";
    ss << "# WARNING: Don't report issues with DevMode on unless told to do so.\n";
    ss << "mode=" << (bundle.isAuto ? "AUTO" : "MANUAL")
       << " trigger_reason=\"" << bundle.triggerReason << "\""
       << " pre_roll_ms=" << preSpanMs
       << " post_roll_ms=" << postSpanMs
       << " pre_ticks=" << bundle.preTickCount
       << " post_ticks=" << bundle.postTickCount
       << " captured_calls=" << calls.size()
       << " ring_total_calls=" << totalRingCallsRecorded
       << " state_transitions=" << bundle.transitions.size() << "\n";

    appendObserverSummary(ss, calls, hooks);
    ss << "\n";

    appendSnapshotSection(ss, bundle.triggerSnap, "Trigger Camera State (T0)");

    ss << "\n=== Observed Camera Function Calls (-10s .. +10s relative to T0) (" << calls.size() << ") ===\n";
    if (calls.empty()) {
        ss << "  (no calls observed during rolling window)\n";
    } else {
        for (const auto& c : calls) {
            appendCallLine(ss, c, bundle.triggerMs, bundle.triggerSnap.mem.imageBase, /*signedTimestamps=*/true);
        }
    }

    ss << "\n=== Rolling State & CameraManager Transitions (-10s .. +10s relative to T0) ("
       << bundle.transitions.size() << ") ===\n";
    if (bundle.transitions.empty()) {
        ss << "  (no state transitions observed during rolling window)\n";
    } else {
        for (const auto& tr : bundle.transitions) {
            ss << "  " << formatSignedDeltaMs(tr.timestampMs, bundle.triggerMs) << " " << tr.summary << "\n";
        }
    }

    ss << "\n";
    appendSnapshotSection(ss, bundle.endSnap, "End Camera State");
    return ss.str();
}

}  // namespace kuro
