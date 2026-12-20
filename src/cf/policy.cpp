#include "policy.h"

#include <cmath>
#include <cstdio>

namespace cf {

bool isSuppressionPermitted(const Config& cfg,
                            GuardState missionState,
                            GuardState cutsceneState) noexcept {
    if (!cfg.enabled) return false;
    switch (cfg.scope) {
    case Scope::Off:
        return false;
    case Scope::Always:
        return true;
    case Scope::FreeRoam:
        return (missionState == GuardState::Inactive) &&
               (cutsceneState == GuardState::Inactive);
    default:
        return false;
    }
}

VehicleHookResult evaluateVehicleHook(const Config& cfg,
                                      bool incomingBool,
                                      GuardState missionState,
                                      GuardState cutsceneState) noexcept {
    if (!cfg.suppressVehicleCam || !isSuppressionPermitted(cfg, missionState, cutsceneState)) {
        return {incomingBool, VehicleHookAction::PassThrough};
    }

    // Critical A.1 rule: NEVER drop a true request by returning early.
    // Always call the original setter with false so an already-set bit 5 is cleared.
    if (incomingBool) {
        return {false, VehicleHookAction::ForcedFalseFromTrue};
    }
    return {false, VehicleHookAction::PassedFalseWhileBlock};
}

ContextGateResult evaluateContextGate(const Config& cfg,
                                      uint32_t behavHash,
                                      bool hashValid,
                                      uint8_t preFlags,
                                      uint8_t postFlags,
                                      GuardState missionState,
                                      GuardState cutsceneState,
                                      const CamForceFlags& camFlags,
                                      const JumpGuards& jump) noexcept {
    if (!isSuppressionPermitted(cfg, missionState, cutsceneState)) {
        return {false, ContextGateAction::PassThroughDisabled};
    }
    if (!hashValid) {
        return {false, ContextGateAction::PassThroughHash};
    }

    const auto target = classifyContext(behavHash);
    const bool isJump = target == ContextTarget::JumpCandidate;
    if (target == ContextTarget::Other ||
        !(target == ContextTarget::Combat ? cfg.suppressCombatCam : cfg.suppressVehicleCam)) {
        return {false, ContextGateAction::PassThroughHash};
    }

    if ((postFlags & kCamCtxFlagActiveBit0) == 0u) {
        return {false, ContextGateAction::PassThroughInactive};
    }

    // Fail closed if camera manager flags cannot be read or any script force bit is set.
    if (!camFlags.valid || camFlags.anyScriptForceSet()) {
        return {false, ContextGateAction::PassThroughForce};
    }

    // Mid-shot toggle-ON safety: if the shot was ALREADY active on entry (preBit0 == 1),
    // do not yank bit 0 without allowing its normal falling-edge stop (provider->vtbl+8).
    // Any shot starting while CameraFix is active enters with preBit0 == 0 and stays 0 on
    // every subsequent frame by induction, so CamActivate(START) never runs.
    if ((preFlags & kCamCtxFlagActiveBit0) != 0u) {
        return {false, ContextGateAction::PassThroughInFlight};
    }

    if (isJump) {
        // Always scope never relaxes these constraints for the provisional class.
        if (!jump.verifiedBase || jump.caller != jump.verifiedBase + kContextSelectorReturnRva ||
            jump.forceFlag || !jump.story.inVehicle || jump.swap != GuardState::Inactive ||
            !jump.story.fresh || jump.story.blocked || missionState != GuardState::Inactive ||
            cutsceneState != GuardState::Inactive || jump.story.cutscene != GuardState::Inactive) {
            return {false, ContextGateAction::PassThroughJumpGuard};
        }
        return {true, ContextGateAction::SuppressedJump};
    }
    return {true, target == ContextTarget::Vehicle ? ContextGateAction::SuppressedVehicle : ContextGateAction::SuppressedCombat};
}

CameraFixController::CameraFixController(const Config& initial) noexcept
    : cfg_(initial) {}

void CameraFixController::setConfig(const Config& next, IGameBridge* bridge) {
    const Config prev = cfg_;
    cfg_ = next;

    if (bridge && cfg_.diagnostics && (prev != next)) {
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "CameraFix: config updated (enabled=%s->%s, scope=%s->%s, veh=%d, combat=%d, exit=%d, diag=%d, retryMs=%u, maxExit=%u)",
                      prev.enabled ? "true" : "false",
                      next.enabled ? "true" : "false",
                      scopeName(prev.scope),
                      scopeName(next.scope),
                      next.suppressVehicleCam ? 1 : 0,
                      next.suppressCombatCam ? 1 : 0,
                      next.exitActiveCinematics ? 1 : 0,
                      next.diagnostics ? 1 : 0,
                      next.exitRetryMs,
                      next.maxExitAttempts);
        bridge->log(buf);
    }
}

void CameraFixController::toggleEnabled(IGameBridge& bridge) {
    const bool oldEnabled = cfg_.enabled;
    cfg_.enabled = !oldEnabled;

    const GuardState mission  = bridge.isTargetMatched() ? bridge.readMissionState() : GuardState::Unknown;
    const GuardState cutscene = bridge.queryCutsceneState();
    bridge.setCachedCutsceneState(cutscene);

    char buf[256];
    std::snprintf(buf, sizeof(buf),
                  "CameraFix: toggle enabled %s -> %s (scope=%s, mission=%s, cutscene=%s, effective=%s)",
                  oldEnabled ? "ON" : "OFF",
                  cfg_.enabled ? "ON" : "OFF",
                  scopeName(cfg_.scope),
                  guardStateName(mission),
                  guardStateName(cutscene),
                  isSuppressionPermitted(cfg_, mission, cutscene) ? "ACTIVE" : "PASSIVE");
    bridge.log(buf);
}

void CameraFixController::tick(IGameBridge& bridge, LockFreeEventRing<128u>& ring, uint64_t nowMs) {
    // Drain hook events first so diagnostics remain bounded even while passive.
    drainHookEvents(bridge, ring, nowMs);

    const bool targetOk       = bridge.isTargetMatched();
    const GuardState mission  = targetOk ? bridge.readMissionState() : GuardState::Unknown;
    const GuardState cutscene = bridge.queryCutsceneState();
    bridge.setCachedCutsceneState(cutscene);

    const bool permitted        = isSuppressionPermitted(cfg_, mission, cutscene);
    const bool vehSuppressNow   = permitted && cfg_.suppressVehicleCam;
    const CamForceFlags flags   = targetOk ? bridge.readCamForceFlags() : CamForceFlags{};

    // Transition from inactive -> active suppression: clear vehicle bit 5 once through original setter.
    if (vehSuppressNow && !prevVehicleSuppressActive_) {
        if (targetOk && bridge.isVehicleDetourInstalled()) {
            bridge.clearVehicleCamBitOnce();
            ++stats_.clearBitCalls;
            if (cfg_.diagnostics) {
                char buf[192];
                std::snprintf(buf, sizeof(buf),
                              "CameraFix: entered active suppression (scope=%s, priorVehBit=%d); cleared vehicle bit via original(false)",
                              scopeName(cfg_.scope),
                              flags.vehicleBit() ? 1 : 0);
                bridge.log(buf);
            }
        }
    }
    prevVehicleSuppressActive_ = vehSuppressNow;

    bool rendering = false;
    runDirectorBackstop(bridge, flags, permitted, nowMs, rendering);

    if (cfg_.diagnostics && targetOk) {
        pollTimeScaleDiagnostics(bridge, mission, cutscene, flags, rendering);
    }
}

void CameraFixController::runDirectorBackstop(IGameBridge& bridge,
                                              const CamForceFlags& flags,
                                              bool suppressionPermitted,
                                              uint64_t nowMs,
                                              bool& renderingOut) {
    renderingOut = false;

    if (!bridge.hasCinematicNatives()) {
        return;
    }

    const bool canRunExit = suppressionPermitted && cfg_.exitActiveCinematics;
    if (!canRunExit && !cfg_.diagnostics) {
        prevRendering_          = false;
        prevForceGuardBlocked_  = false;
        prevOnFootGuardBlocked_ = false;
        loggedAttemptCap_       = false;
        exitAttemptsInShot_     = 0u;
        hasAttemptedInShot_     = false;
        return;
    }

    const bool rendering = bridge.isCinematicCamRendering();
    renderingOut = rendering;

    if (rendering != prevRendering_) {
        if (cfg_.diagnostics) {
            char buf[224];
            std::snprintf(buf, sizeof(buf),
                          "CameraFix: director rendering %d -> %d (flagsValid=%d, 3F6=0x%02X, 3F7=0x%02X, 3F9=0x%02X, active=%d)",
                          prevRendering_ ? 1 : 0,
                          rendering ? 1 : 0,
                          flags.valid ? 1 : 0,
                          static_cast<unsigned>(flags.byte3F6),
                          static_cast<unsigned>(flags.byte3F7),
                          static_cast<unsigned>(flags.byte3F9),
                          canRunExit ? 1 : 0);
            bridge.log(buf);
        }
        prevRendering_ = rendering;
        if (!rendering) {
            exitAttemptsInShot_     = 0u;
            hasAttemptedInShot_     = false;
            prevForceGuardBlocked_  = false;
            prevOnFootGuardBlocked_ = false;
            loggedAttemptCap_       = false;
        }
    }

    if (!canRunExit || !rendering) {
        return;
    }

    // Brief rule: If any general/vehicle script force bit is set (or camera manager unreadable),
    // do NOT call _TRIGGER_CINEMATIC_CAM_EXIT.
    if (!flags.valid || flags.anyScriptForceSet()) {
        ++stats_.exitGuardedByForce;
        if (cfg_.diagnostics && !prevForceGuardBlocked_) {
            char buf[224];
            std::snprintf(buf, sizeof(buf),
                          "CameraFix: director exit guarded (flagsValid=%d, genForce=%d, vehBit=%d, 3F6=0x%02X, 3F7=0x%02X, 3F9=0x%02X)",
                          flags.valid ? 1 : 0,
                          flags.generalForceSet() ? 1 : 0,
                          flags.vehicleBit() ? 1 : 0,
                          static_cast<unsigned>(flags.byte3F6),
                          static_cast<unsigned>(flags.byte3F7),
                          static_cast<unsigned>(flags.byte3F9));
            bridge.log(buf);
        }
        prevForceGuardBlocked_ = true;
        return;
    }
    prevForceGuardBlocked_ = false;

    // SM2 at 0x144167FC4 checks provider bit 3 before consuming +0x3F7 bit 2.
    // Keep this guard independent of seat occupancy to avoid a stale exit request.
    if (!flags.inVehicleBit()) {
        ++stats_.exitGuardedByOnFoot;
        if (cfg_.diagnostics && !prevOnFootGuardBlocked_) {
            char buf[192];
            std::snprintf(buf, sizeof(buf),
                          "CameraFix: director exit skipped (3F7=0x%02X, provider bit 3 clear, SM2 ignores exit request)",
                          static_cast<unsigned>(flags.byte3F7));
            bridge.log(buf);
        }
        prevOnFootGuardBlocked_ = true;
        return;
    }
    prevOnFootGuardBlocked_ = false;

    // Bounded attempt count per rendering burst until rendering transitions false.
    if (exitAttemptsInShot_ >= cfg_.maxExitAttempts) {
        ++stats_.exitSuppressedByCap;
        if (cfg_.diagnostics && !loggedAttemptCap_) {
            char buf[160];
            std::snprintf(buf, sizeof(buf),
                          "CameraFix: director exit paused after %u attempts (waiting for rendering=false)",
                          exitAttemptsInShot_);
            bridge.log(buf);
            loggedAttemptCap_ = true;
        }
        return;
    }

    if (hasAttemptedInShot_ && (nowMs - lastExitAttemptMs_) < cfg_.exitRetryMs) {
        return;
    }

    bridge.triggerCinematicCamExit();
    ++exitAttemptsInShot_;
    ++stats_.exitCalls;
    lastExitAttemptMs_  = nowMs;
    hasAttemptedInShot_ = true;

    if (cfg_.diagnostics) {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "CameraFix: director called _TRIGGER_CINEMATIC_CAM_EXIT (attempt %u/%u)",
                      exitAttemptsInShot_,
                      cfg_.maxExitAttempts);
        bridge.log(buf);
    }
}

void CameraFixController::pollTimeScaleDiagnostics(IGameBridge& bridge,
                                                   GuardState missionState,
                                                   GuardState cutsceneState,
                                                   const CamForceFlags& flags,
                                                   bool rendering) {
    const TimeScaleSnapshot ts = bridge.readTimeScale();
    if (!ts.valid) return;

    if (!hasTimeScaleBaseline_) {
        hasTimeScaleBaseline_ = true;
        lastReqTimeScale_     = ts.requested;
        lastEffTimeScale_     = ts.effective;
        return;
    }

    const bool reqChanged = std::fabs(ts.requested - lastReqTimeScale_) > 1e-4f;
    const bool effChanged = std::fabs(ts.effective - lastEffTimeScale_) > 1e-4f;
    if (reqChanged || effChanged) {
        ++stats_.timeScaleTransitions;
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "CameraFix: timescale transition req %.4f->%.4f eff %.4f->%.4f (mission=%s, cutscene=%s, rendering=%d, vehBit=%d)",
                      static_cast<double>(lastReqTimeScale_),
                      static_cast<double>(ts.requested),
                      static_cast<double>(lastEffTimeScale_),
                      static_cast<double>(ts.effective),
                      guardStateName(missionState),
                      guardStateName(cutsceneState),
                      rendering ? 1 : 0,
                      flags.vehicleBit() ? 1 : 0);
        bridge.log(buf);
        lastReqTimeScale_ = ts.requested;
        lastEffTimeScale_ = ts.effective;
    }
}

void CameraFixController::drainHookEvents(IGameBridge& bridge,
                                          LockFreeEventRing<128u>& ring,
                                          uint64_t nowMs) {
    if (logWindowStartMs_ == 0u || (nowMs - logWindowStartMs_) >= kLogWindowMs) {
        if (cfg_.diagnostics && suppressedInWindow_ > 0u) {
            char buf[128];
            std::snprintf(buf, sizeof(buf),
                          "CameraFix: rate-limited %llu hook diagnostic event(s) in last window",
                          static_cast<unsigned long long>(suppressedInWindow_));
            bridge.log(buf);
        }
        logWindowStartMs_   = nowMs;
        logsInWindow_       = 0u;
        suppressedInWindow_ = 0u;
    }

    const uint64_t dropped = ring.takeDroppedCount();
    if (dropped > 0u && cfg_.diagnostics) {
        char buf[128];
        std::snprintf(buf, sizeof(buf),
                      "CameraFix: hook event ring dropped %llu newest event(s) (overflow)",
                      static_cast<unsigned long long>(dropped));
        bridge.log(buf);
    }

    HookEvent ev{};
    while (ring.tryPop(ev)) {
        if (!cfg_.diagnostics) continue;

        if (logsInWindow_ >= kMaxLogsPerWindow) {
            ++suppressedInWindow_;
            ++stats_.rateLimitedHookEvents;
            continue;
        }

        char buf[256];
        if (ev.kind == HookEventKind::VehicleSetter) {
            std::snprintf(buf, sizeof(buf),
                          "CameraFix: vehicleHook in=%u fwd=%u action=%s ret=0x%llX priorBit=%u mission=%s cutscene=%s",
                          static_cast<unsigned>(ev.incomingBool),
                          static_cast<unsigned>(ev.forwardedBool),
                          vehicleActionName(ev.action),
                          static_cast<unsigned long long>(ev.returnAddress),
                          static_cast<unsigned>(ev.priorVehBit),
                          guardStateName(ev.missionState),
                          guardStateName(ev.cutsceneState));
            bridge.log(buf);
            ++logsInWindow_;
            ++stats_.loggedHookEvents;
        } else if (ev.kind == HookEventKind::HeadshotRegister) {
            std::snprintf(buf, sizeof(buf),
                          "CameraFix: headshotReg(observe-only) ped=0x%016llX:%016llX arg2=%u arg3=%u ret=0x%llX mission=%s cutscene=%s",
                          static_cast<unsigned long long>(ev.entityLo),
                          static_cast<unsigned long long>(ev.entityHi),
                          static_cast<unsigned>(ev.arg2),
                          static_cast<unsigned>(ev.arg3),
                          static_cast<unsigned long long>(ev.returnAddress),
                          guardStateName(ev.missionState),
                          guardStateName(ev.cutsceneState));
            bridge.log(buf);
            ++logsInWindow_;
            ++stats_.loggedHookEvents;
        } else if (ev.kind == HookEventKind::ContextGate) {
            std::snprintf(buf, sizeof(buf),
                          "CameraFix: contextGate hash=0x%08X action=%s pre=0x%02X post=0x%02X ret=0x%llX mission=%s cutscene=%s",
                          ev.behavHash,
                          contextGateActionName(ev.contextAction),
                          static_cast<unsigned>(ev.preFlags),
                          static_cast<unsigned>(ev.postFlags),
                          static_cast<unsigned long long>(ev.returnAddress),
                          guardStateName(ev.missionState),
                          guardStateName(ev.cutsceneState));
            bridge.log(buf);
            ++logsInWindow_;
            ++stats_.loggedHookEvents;
        }
    }
}

}  // namespace cf
