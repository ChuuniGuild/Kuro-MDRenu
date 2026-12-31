#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>

#include "../sdk/vise/vise.hpp"
#include "camera_diag.h"
#include "cf/config.h"
#include "cf/detour.h"
#include "cf/event_ring.h"
#include "cf/policy.h"
#include "cf/target_image.h"
#include "cf/types.h"
#include "cf/vise_bridge.h"
#include "coexistence.h"
#include "config.h"
#include "dnd/phone_dnd.h"
#include "dnd/vise_phone_dnd_ops.h"
#include "game_bridge.h"
#include "input.h"
#include "input_guard.h"
#include "integration.h"
#include "menu_model.h"
#include "overlay.h"
#include "paynspray_diag.h"
#include "pc2/input.h"
#include "pc2/vehicle_priority.h"
#include "pc2/vise_game_api.h"
#include "pt/pt_trace.h"
#include "ct/ct_trace.h"
#include "ra/ra_engine.h"
#include "ra/ra_sites.h"
#include "saved_vehicles/saved_vehicles.h"
#include "target_image.h"
#include "unlocks.h"
#include "vehicle_diag.h"
#include "vehicle_reg.h"
#include "vehicle_reg_pns.h"
#include "vehicle_reg_pns_dev.h"

#pragma intrinsic(_ReturnAddress)

namespace {

constexpr char kPluginName[]    = "Kuro MDRenu";
constexpr char kPluginVersion[] = "0.2.4";
constexpr char kPluginAuthor[]  = "Chuuni";

using HeadshotRegFn        = void(__fastcall*)(const cf::EntityRef16*, uint8_t, uint8_t);
using UnlockIsUnlockedFn   = uint8_t(__fastcall*)(uint32_t unlockId);
using ForceCinRenderFn     = void(__fastcall*)(uint8_t renderFlag, uint8_t extraFlag);
using AudioSlowmoModeFn    = void(__fastcall*)(uint32_t modeHash);
using PlayBehaviourByIdFn  = uint64_t(__fastcall*)(void* camMgr, uint32_t behaviourId, float blend, uint32_t mode, uint32_t arg5);
using PushBehaviourStackFn = uint64_t(__fastcall*)(void* camMgr, const void* behaviourRes, float blend, uint32_t mode, uint32_t arg5);
using PnsInvAddOpInitFn   = void*(__fastcall*)(void* op, uint32_t itemHash, int64_t quantity, const void* parentGuid16,
                                               uint32_t slotHash, uint8_t flagA, uint32_t reason, const void* invalidGuid16,
                                               uint64_t zero8, uint8_t flagB);
using PnsInvRemoveWorkFn  = void(__fastcall*)(void* ctx, uint32_t* outTxId, void* itemNode, uint32_t filterId, uint32_t reason);
using PnsTreeAddEntryFn   = uint64_t(__fastcall*)(void* outOpRec, const void* srcDesc, void* defOrArg3, void* txCtx);
using PnsTreeAddRecurseFn = uint64_t(__fastcall*)(const void* childDesc58, const void* parentGuid16, uint32_t arg3,
                                                  uint32_t reason, const void* optDef, void* txCtx);
using PnsTreeAddValidateFn = uint8_t(__fastcall*)(const void* opRec, const void* optDef, void* txCtx);

bool readU32Safe(uintptr_t addr, uint32_t& out) noexcept {
    if (addr == 0u) return false;
    __try {
        out = *reinterpret_cast<const uint32_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool readGuidSafe(const void* ptr, uint64_t& loOut, uint64_t& hiOut) noexcept {
    loOut = 0u;
    hiOut = 0u;
    if (!ptr) return false;
    __try {
        const auto* p = reinterpret_cast<const uint64_t*>(ptr);
        loOut = p[0];
        hiOut = p[1];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        loOut = 0u;
        hiOut = 0u;
        return false;
    }
}

void readInvNodeSummarySafe(const void* nodePtr, uint32_t& itemHashOut, uint32_t& slotHashOut) noexcept {
    itemHashOut = 0u;
    slotHashOut = 0u;
    if (!nodePtr) return;
    __try {
        const auto* b = reinterpret_cast<const uint8_t*>(nodePtr);
        slotHashOut = *reinterpret_cast<const uint32_t*>(b + 0x40u);
        const uintptr_t infoPtr = *reinterpret_cast<const uintptr_t*>(b + 0x38u);
        if (infoPtr != 0u) {
            itemHashOut = *reinterpret_cast<const uint32_t*>(infoPtr + 0x08u);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        itemHashOut = 0u;
        slotHashOut = 0u;
    }
}

void readTreeOpRecSafe(const void* opRec,
                       uint32_t& itemKeyOut,
                       uint32_t& slotHashOut,
                       uint32_t& reasonOut,
                       uint64_t& qtyOut,
                       uint64_t& parentLoOut,
                       uint64_t& parentHiOut) noexcept {
    itemKeyOut  = 0u;
    slotHashOut = 0u;
    reasonOut   = 0u;
    qtyOut      = 0u;
    parentLoOut = 0u;
    parentHiOut = 0u;
    if (!opRec) return;
    __try {
        const auto* b = reinterpret_cast<const uint8_t*>(opRec);
        parentLoOut = *reinterpret_cast<const uint64_t*>(b + 0x10u);
        parentHiOut = *reinterpret_cast<const uint64_t*>(b + 0x18u);
        qtyOut      = *reinterpret_cast<const uint64_t*>(b + 0x20u);
        reasonOut   = *reinterpret_cast<const uint32_t*>(b + 0x34u);
        itemKeyOut  = *reinterpret_cast<const uint32_t*>(b + 0x38u);
        slotHashOut = *reinterpret_cast<const uint32_t*>(b + 0x3Cu);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        itemKeyOut  = 0u;
        slotHashOut = 0u;
        reasonOut   = 0u;
        qtyOut      = 0u;
        parentLoOut = 0u;
        parentHiOut = 0u;
    }
}

void readTreeChildDesc58Safe(const void* desc58,
                             uint32_t& itemKeyOut,
                             uint32_t& slotOrFlagsOut,
                             uint64_t& qtyOut,
                             uint32_t& childCountOut) noexcept {
    itemKeyOut     = 0u;
    slotOrFlagsOut = 0u;
    qtyOut         = 0u;
    childCountOut  = 0u;
    if (!desc58) return;
    __try {
        const auto* b = reinterpret_cast<const uint8_t*>(desc58);
        itemKeyOut     = *reinterpret_cast<const uint32_t*>(b + 0x00u);
        slotOrFlagsOut = *reinterpret_cast<const uint32_t*>(b + 0x04u);
        qtyOut         = *reinterpret_cast<const uint64_t*>(b + 0x08u);
        childCountOut  = *reinterpret_cast<const uint32_t*>(b + 0x4Cu);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        itemKeyOut     = 0u;
        slotOrFlagsOut = 0u;
        qtyOut         = 0u;
        childCountOut  = 0u;
    }
}

bool readBytesSafe(uintptr_t addr, void* dst, std::size_t len) noexcept {
    if (addr < 0x10000ull || !dst || len == 0u) return false;
    __try {
        std::memcpy(dst, reinterpret_cast<const void*>(addr), len);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool readDefSample96Safe(const void* optDef,
                         uint32_t itemKey,
                         uint32_t slotHash,
                         kuro::PaynSprayDefSample& out) noexcept {
    out = {};
    if (!optDef) return false;
    if (!readBytesSafe(reinterpret_cast<uintptr_t>(optDef), out.defBytes.data(), kuro::kPaynSprayDefSampleBytes)) {
        out = {};
        return false;
    }
    out.itemKey  = itemKey;
    out.slotHash = slotHash;
    out.defPtr   = reinterpret_cast<uintptr_t>(optDef);
    out.valid    = true;

    uintptr_t bodyPtr = 0u;
    std::memcpy(&bodyPtr, out.defBytes.data(), sizeof(bodyPtr));
    out.bodyPtr = bodyPtr;
    if (readBytesSafe(bodyPtr, out.bodyBytes.data(), kuro::kPaynSprayDefSampleBytes)) {
        out.bodyValid = true;
    }
    return true;
}

// Opt-in DevMode-only surgical read-only observer state for Pay 'n' Spray vehicle tree-add capture (zero startup hooks,
// zero VISE native tracer overhead, 65k ring, installed once on first DevMode arm with zero live Start/Stop churn).
struct PaynSprayHookState {
    std::atomic<bool>        shuttingDown{false};
    std::atomic<bool>        recording{false};
    std::atomic<uint32_t>    inFlight{0u};
    std::atomic<uint32_t>    recordingInFlight{0u};
    std::atomic<uintptr_t>   imageBase{0u};
    std::atomic<void*>       origInvAddOpInit{nullptr};
    std::atomic<void*>       origInvRemoveWork{nullptr};
    std::atomic<void*>       origTreeAddEntry{nullptr};
    std::atomic<void*>       origTreeAddRecurse{nullptr};
    std::atomic<void*>       origTreeAddValidate{nullptr};
    std::atomic<bool>        defSampleClaimed{false};
    std::atomic<bool>        defSampleReady{false};
    kuro::PaynSprayDefSample defSample{};
};

PaynSprayHookState               g_pnsHookState{};
kuro::PaynSprayEventRing<65536u> g_pnsEventRing{};

struct PnsInFlightGuard {
    PnsInFlightGuard() noexcept {
        g_pnsHookState.inFlight.fetch_add(1u, std::memory_order_acq_rel);
    }
    ~PnsInFlightGuard() noexcept {
        g_pnsHookState.inFlight.fetch_sub(1u, std::memory_order_acq_rel);
    }
};

// Dekker-ordered recording scope so Stop/Start can drain active ring/defSample writers without unhooking.
struct PnsRecordingScope {
    bool active = false;
    PnsRecordingScope() noexcept {
        if (!g_pnsHookState.shuttingDown.load(std::memory_order_acquire) &&
            g_pnsHookState.recording.load(std::memory_order_acquire)) {
            g_pnsHookState.recordingInFlight.fetch_add(1u, std::memory_order_seq_cst);
            if (!g_pnsHookState.shuttingDown.load(std::memory_order_seq_cst) &&
                g_pnsHookState.recording.load(std::memory_order_seq_cst)) {
                active = true;
            } else {
                g_pnsHookState.recordingInFlight.fetch_sub(1u, std::memory_order_acq_rel);
            }
        }
    }
    ~PnsRecordingScope() noexcept {
        if (active) {
            g_pnsHookState.recordingInFlight.fetch_sub(1u, std::memory_order_acq_rel);
        }
    }
};

uint32_t pnsCallerRva(void* retAddr) noexcept {
    const uintptr_t base = g_pnsHookState.imageBase.load(std::memory_order_acquire);
    const uintptr_t addr = reinterpret_cast<uintptr_t>(retAddr);
    if (base != 0u && addr >= base && (addr - base) < 0x20000000ull) {
        return static_cast<uint32_t>(addr - base);
    }
    return 0u;
}

void* __fastcall detourPnsInvAddOpInit(void* op,
                                       uint32_t itemHash,
                                       int64_t quantity,
                                       const void* parentGuid16,
                                       uint32_t slotHash,
                                       uint8_t flagA,
                                       uint32_t reason,
                                       const void* invalidGuid16,
                                       uint64_t zero8,
                                       uint8_t flagB) noexcept {
    PnsInFlightGuard guard{};
    void* rawOrig = g_pnsHookState.origInvAddOpInit.load(std::memory_order_acquire);
    if (!rawOrig) return op;
    {
        PnsRecordingScope recScope{};
        if (recScope.active) {
            kuro::PaynSprayEvent ev{};
            ev.timestampMs = GetTickCount64();
            ev.kind        = kuro::PaynSprayEventKind::InvAddOpInit;
            ev.callerRva   = pnsCallerRva(_ReturnAddress());
            ev.itemHash    = itemHash;
            ev.slotHash    = slotHash;
            ev.reason      = reason;
            ev.quantity    = static_cast<uint64_t>(quantity);
            (void)readGuidSafe(parentGuid16, ev.guidLo, ev.guidHi);
            g_pnsEventRing.push(ev);
        }
    }
    return reinterpret_cast<PnsInvAddOpInitFn>(rawOrig)(
        op, itemHash, quantity, parentGuid16, slotHash, flagA, reason, invalidGuid16, zero8, flagB);
}

void __fastcall detourPnsInvRemoveWork(void* ctx, uint32_t* outTxId, void* itemNode, uint32_t filterId, uint32_t reason) noexcept {
    PnsInFlightGuard guard{};
    void* rawOrig = g_pnsHookState.origInvRemoveWork.load(std::memory_order_acquire);
    if (!rawOrig) return;
    PnsRecordingScope recScope{};
    uint32_t itemHash = 0u;
    uint32_t slotHash = 0u;
    if (recScope.active) {
        readInvNodeSummarySafe(itemNode, itemHash, slotHash);
    }
    reinterpret_cast<PnsInvRemoveWorkFn>(rawOrig)(ctx, outTxId, itemNode, filterId, reason);
    if (recScope.active) {
        kuro::PaynSprayEvent ev{};
        ev.timestampMs = GetTickCount64();
        ev.kind        = kuro::PaynSprayEventKind::InvRemoveWorker;
        ev.callerRva   = pnsCallerRva(_ReturnAddress());
        ev.itemHash    = itemHash;
        ev.slotHash    = slotHash;
        ev.reason      = reason;
        ev.entityId    = filterId;
        ev.objPtr      = reinterpret_cast<uintptr_t>(itemNode);
        uint32_t txId  = 0xFFFFFFFFu;
        (void)readU32Safe(reinterpret_cast<uintptr_t>(outTxId), txId);
        ev.txIdOrFilter = txId;
        g_pnsEventRing.push(ev);
    }
}

uint64_t __fastcall detourPnsTreeAddEntry(void* outOpRec, const void* srcDesc, void* defOrArg3, void* txCtx) noexcept {
    PnsInFlightGuard guard{};
    void* rawOrig = g_pnsHookState.origTreeAddEntry.load(std::memory_order_acquire);
    if (!rawOrig) return 0u;
    PnsRecordingScope recScope{};
    uint32_t txErrBefore = 0u;
    if (recScope.active && txCtx) {
        (void)readU32Safe(reinterpret_cast<uintptr_t>(txCtx) + 0x04u, txErrBefore);
    }
    const uint64_t ret = reinterpret_cast<PnsTreeAddEntryFn>(rawOrig)(outOpRec, srcDesc, defOrArg3, txCtx);
    if (recScope.active) {
        uint32_t txErrAfter = 0u;
        if (txCtx) {
            (void)readU32Safe(reinterpret_cast<uintptr_t>(txCtx) + 0x04u, txErrAfter);
        }
        kuro::PaynSprayEvent ev{};
        ev.timestampMs = GetTickCount64();
        ev.kind        = kuro::PaynSprayEventKind::TreeAddEntry;
        ev.callerRva   = pnsCallerRva(_ReturnAddress());
        ev.objPtr      = reinterpret_cast<uintptr_t>(defOrArg3);
        ev.flagsBefore = txErrBefore;
        ev.flagsAfter  = txErrAfter;
        readTreeOpRecSafe(outOpRec, ev.itemHash, ev.slotHash, ev.reason, ev.quantity, ev.guidLo, ev.guidHi);
        g_pnsEventRing.push(ev);
    }
    return ret;
}

uint64_t __fastcall detourPnsTreeAddRecurse(const void* childDesc58,
                                            const void* parentGuid16,
                                            uint32_t arg3,
                                            uint32_t reason,
                                            const void* optDef,
                                            void* txCtx) noexcept {
    PnsInFlightGuard guard{};
    void* rawOrig = g_pnsHookState.origTreeAddRecurse.load(std::memory_order_acquire);
    if (!rawOrig) return 0u;
    PnsRecordingScope recScope{};
    uint32_t txErrBefore = 0u;
    if (recScope.active && txCtx) {
        (void)readU32Safe(reinterpret_cast<uintptr_t>(txCtx) + 0x04u, txErrBefore);
    }
    const uint64_t ret = reinterpret_cast<PnsTreeAddRecurseFn>(rawOrig)(
        childDesc58, parentGuid16, arg3, reason, optDef, txCtx);
    if (recScope.active) {
        uint32_t txErrAfter = 0u;
        if (txCtx) {
            (void)readU32Safe(reinterpret_cast<uintptr_t>(txCtx) + 0x04u, txErrAfter);
        }
        kuro::PaynSprayEvent ev{};
        ev.timestampMs  = GetTickCount64();
        ev.kind         = kuro::PaynSprayEventKind::TreeAddRecurse;
        ev.callerRva    = pnsCallerRva(_ReturnAddress());
        ev.reason       = reason;
        ev.txIdOrFilter = arg3;
        ev.objPtr       = reinterpret_cast<uintptr_t>(optDef);
        ev.flagsBefore  = txErrBefore;
        ev.flagsAfter   = txErrAfter;
        readTreeChildDesc58Safe(childDesc58, ev.itemHash, ev.slotHash, ev.quantity, ev.entityId);
        (void)readGuidSafe(parentGuid16, ev.guidLo, ev.guidHi);
        g_pnsEventRing.push(ev);
    }
    return ret;
}

uint8_t __fastcall detourPnsTreeAddValidate(const void* opRec, const void* optDef, void* txCtx) noexcept {
    PnsInFlightGuard guard{};
    void* rawOrig = g_pnsHookState.origTreeAddValidate.load(std::memory_order_acquire);
    if (!rawOrig) return 0u;
    PnsRecordingScope recScope{};
    const uint8_t ok = reinterpret_cast<PnsTreeAddValidateFn>(rawOrig)(opRec, optDef, txCtx);
    if (recScope.active) {
        uint32_t txErr = 0u;
        if (txCtx) {
            (void)readU32Safe(reinterpret_cast<uintptr_t>(txCtx) + 0x04u, txErr);
        }
        kuro::PaynSprayEvent ev{};
        ev.timestampMs  = GetTickCount64();
        ev.kind         = kuro::PaynSprayEventKind::TreeAddValidate;
        ev.callerRva    = pnsCallerRva(_ReturnAddress());
        ev.txIdOrFilter = ok;
        ev.objPtr       = reinterpret_cast<uintptr_t>(optDef);
        ev.flagsBefore  = txErr;
        readTreeOpRecSafe(opRec, ev.itemHash, ev.slotHash, ev.reason, ev.quantity, ev.guidLo, ev.guidHi);
        g_pnsEventRing.push(ev);

        // One-shot capture of the loaded 96B optDef + [optDef] body on the first vehicle-storage-slot validation.
        if (optDef != nullptr && kuro::isVehicleStorageSlotHash(ev.slotHash) &&
            !g_pnsHookState.defSampleClaimed.exchange(true, std::memory_order_acq_rel)) {
            if (readDefSample96Safe(optDef, ev.itemHash, ev.slotHash, g_pnsHookState.defSample)) {
                g_pnsHookState.defSampleReady.store(true, std::memory_order_release);
            } else {
                g_pnsHookState.defSampleClaimed.store(false, std::memory_order_release);
            }
        }
    }
    return ok;
}

// Opt-in DevMode-only read-only observer state for rolling camera trace (OFF when DevMode=false; zero startup hooks).
struct CameraTraceHookState {
    std::atomic<bool>      devModeActive{false};
    std::atomic<bool>      shuttingDown{false};
    std::atomic<bool>      recording{false};
    std::atomic<uint32_t>  inFlight{0u};
    std::atomic<uintptr_t> imageBase{0u};
    std::atomic<void*>     origForceCinRender{nullptr};
    std::atomic<void*>     origAudioSlowmoAct{nullptr};
    std::atomic<void*>     origAudioSlowmoDeact{nullptr};
    std::atomic<void*>     origPlayBehaviourById{nullptr};
    std::atomic<void*>     origPushBehaviourStack{nullptr};
};

CameraTraceHookState          g_camTraceState{};
kuro::CameraCallRing<512u>    g_camCallRing{};
kuro::CameraCallLog<128u>     g_recentCamCalls{};

struct CamTraceInFlightGuard {
    CamTraceInFlightGuard() noexcept {
        g_camTraceState.inFlight.fetch_add(1u, std::memory_order_acq_rel);
    }
    ~CamTraceInFlightGuard() noexcept {
        g_camTraceState.inFlight.fetch_sub(1u, std::memory_order_acq_rel);
    }
};

// Opt-in read-only observer state for UNLOCK_IS_UNLOCKED (0x01500390).
// OFF by default (zero detour installed until user clicks "Record Unlock Polls").
struct UnlockPollHookState {
    std::atomic<bool>     shuttingDown{false};
    std::atomic<bool>     recording{false};
    std::atomic<uint32_t> inFlight{0u};
    std::atomic<void*>    origUnlockIsUnlocked{nullptr};
};

UnlockPollHookState           g_pollHookState{};
kuro::UnlockPollTable<1024u>  g_pollTable{};

struct PollInFlightGuard {
    PollInFlightGuard() noexcept {
        g_pollHookState.inFlight.fetch_add(1u, std::memory_order_acq_rel);
    }
    ~PollInFlightGuard() noexcept {
        g_pollHookState.inFlight.fetch_sub(1u, std::memory_order_acq_rel);
    }
};

// Strictly read-only transparent pass-through observer on 0x141500390: uint8_t __fastcall(uint32_t id).
uint8_t __fastcall detourUnlockIsUnlocked(uint32_t unlockId) noexcept {
    PollInFlightGuard guard{};
    void* rawOrig = g_pollHookState.origUnlockIsUnlocked.load(std::memory_order_acquire);
    if (!rawOrig) return 0u;
    const auto orig = reinterpret_cast<UnlockIsUnlockedFn>(rawOrig);
    const uint8_t result = orig(unlockId);
    if (!g_pollHookState.shuttingDown.load(std::memory_order_acquire) &&
        g_pollHookState.recording.load(std::memory_order_acquire)) {
        g_pollTable.record(unlockId, result != 0u);
    }
    return result;
}

// Shared lock-free atomic state read inside CameraFix detours (no natives, no locks, no I/O).
struct CameraHookState {
    std::atomic<bool>      shuttingDown{false};
    std::atomic<uint32_t>  inFlight{0u};
    std::atomic<uintptr_t> imageBase{0u};
    std::atomic<void*>     origVehicleSetter{nullptr};
    std::atomic<void*>     origContextUpdate{nullptr};
    std::atomic<void*>     origHeadshotRegister{nullptr};

    std::atomic<bool>    enabled{false};
    std::atomic<uint8_t> scope{static_cast<uint8_t>(cf::Scope::FreeRoam)};
    std::atomic<bool>    suppressVehicleCam{true};
    std::atomic<bool>    suppressCombatCam{true};
    std::atomic<bool>    diagnostics{true};
    std::atomic<bool>    observeHeadshot{true};
    std::atomic<uint64_t> jumpStory{0};
    // Fail closed until the first successful script-tick cutscene query.
    std::atomic<uint8_t> cachedCutsceneState{static_cast<uint8_t>(cf::GuardState::Unknown)};
};

CameraHookState             g_cfHookState{};
cf::LockFreeEventRing<128u> g_cfEventRing{};

void syncCameraHookPolicy(const cf::Config& cfg, bool storyLock) noexcept {
    // Invalidate the prior sample before changing policy (including mid-frame toggles).
    g_cfHookState.jumpStory.store(0, std::memory_order_release);
    g_cfHookState.enabled.store(cfg.enabled, std::memory_order_release);
    g_cfHookState.scope.store(static_cast<uint8_t>(kuro::effectiveCameraScope(storyLock)), std::memory_order_release);
    g_cfHookState.suppressVehicleCam.store(cfg.suppressVehicleCam, std::memory_order_release);
    g_cfHookState.suppressCombatCam.store(cfg.suppressCombatCam, std::memory_order_release);
    g_cfHookState.diagnostics.store(cfg.diagnostics, std::memory_order_release);
    g_cfHookState.observeHeadshot.store(cfg.observeHeadshotRegister, std::memory_order_release);
}

struct CameraInFlightGuard {
    CameraInFlightGuard() noexcept {
        g_cfHookState.inFlight.fetch_add(1u, std::memory_order_acq_rel);
    }
    ~CameraInFlightGuard() noexcept {
        g_cfHookState.inFlight.fetch_sub(1u, std::memory_order_acq_rel);
    }
};

// Detour for vehicle cinematic cam setter (0x143CE3340): void __fastcall(bool in ECX).
// Pass-through when disabled, Story-Lock-blocked, or shutting down.
// When suppressing true, ALWAYS calls original(false) to clear bit 5.
void __fastcall detourVehicleCamSetter(uint8_t incomingByte) noexcept {
    CameraInFlightGuard guard{};
    void* rawOrig = g_cfHookState.origVehicleSetter.load(std::memory_order_acquire);
    if (!rawOrig) return;
    auto orig = reinterpret_cast<cf::VehicleSetterFn>(rawOrig);

    if (g_cfHookState.shuttingDown.load(std::memory_order_acquire)) {
        orig(incomingByte);
        return;
    }

    const uintptr_t base = g_cfHookState.imageBase.load(std::memory_order_acquire);
    cf::Config snap{};
    snap.enabled            = g_cfHookState.enabled.load(std::memory_order_acquire);
    snap.scope              = static_cast<cf::Scope>(g_cfHookState.scope.load(std::memory_order_acquire));
    snap.suppressVehicleCam = g_cfHookState.suppressVehicleCam.load(std::memory_order_acquire);
    snap.diagnostics        = g_cfHookState.diagnostics.load(std::memory_order_acquire);

    const bool incoming                 = (incomingByte != 0u);
    const cf::GuardState mission        = cf::readMissionStateGuarded(base);
    const cf::GuardState cutscene       = cf::sanitizeGuardState(
        g_cfHookState.cachedCutsceneState.load(std::memory_order_acquire));
    const cf::CamForceFlags beforeFlags = cf::readCamForceFlagsGuarded(base);

    const cf::VehicleHookResult res = cf::evaluateVehicleHook(snap, incoming, mission, cutscene);
    orig(res.forwardBool ? 1u : 0u);

    if (snap.diagnostics) {
        cf::HookEvent ev{};
        ev.kind          = cf::HookEventKind::VehicleSetter;
        ev.action        = res.action;
        ev.incomingBool  = incoming ? 1u : 0u;
        ev.forwardedBool = res.forwardBool ? 1u : 0u;
        ev.priorVehBit   = beforeFlags.vehicleBit() ? 1u : 0u;
        ev.missionState  = mission;
        ev.cutsceneState = cutscene;
        ev.returnAddress = reinterpret_cast<uint64_t>(_ReturnAddress());
        ev.timestampMs   = GetTickCount64();
        (void)g_cfEventRing.tryPush(ev);
    }

    if (g_camTraceState.devModeActive.load(std::memory_order_acquire)) {
        kuro::CameraCallRecord rec{};
        rec.kind          = kuro::CameraCallKind::VehicleSetter;
        rec.arg0          = incoming ? 1u : 0u;
        rec.forwarded     = res.forwardBool ? 1u : 0u;
        rec.missionState  = mission;
        rec.cutsceneState = cutscene;
        rec.flagsValid    = beforeFlags.valid ? 1u : 0u;
        rec.byte3F6       = beforeFlags.byte3F6;
        rec.byte3F7       = beforeFlags.byte3F7;
        rec.byte3F9       = beforeFlags.byte3F9;
        rec.returnAddress = reinterpret_cast<uint64_t>(_ReturnAddress());
        rec.timestampMs   = GetTickCount64();
        g_recentCamCalls.record(rec);
        if (g_camTraceState.recording.load(std::memory_order_acquire)) {
            g_camCallRing.record(rec);
        }
    }
}

cf::GuardState readCameraSwapGuarded(uintptr_t base) noexcept {
    if (!base) return cf::GuardState::Unknown;
    __try {
        return *reinterpret_cast<const volatile uint8_t*>(base + mm::kRvaCharSwapFlagByte)
            ? cf::GuardState::Active : cf::GuardState::Inactive;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return cf::GuardState::Unknown;
    }
}

// Primary CameraFix v0.2 detour on SM3 ContextUpdate (0x145069930):
//   void __fastcall(void* ctx, uint32_t forceFlag, uint8_t allowStop)
// Calls original first so child walk, timers, and falling-edge stop (provider->vtbl+8) run
// naturally. When CameraFix is active, not Story-Lock-blocked, no script force bits are set,
// and [[ctx]] matches an enabled target hash (vehicle, combat or guarded jump candidate) on a
// rising/suppressed tick (preBit0 == 0 && postBit0 == 1), clears [ctx+0x34] bit 0 so SM3
// never selects ctx into [camMgr+0x298] and SM4 never starts CamActivate or slot-0 slow-mo.
void __fastcall detourCamContextUpdate(void* ctx, uint32_t forceFlag, uint8_t allowStop) noexcept {
    CameraInFlightGuard guard{};
    void* rawOrig = g_cfHookState.origContextUpdate.load(std::memory_order_acquire);
    if (!rawOrig) return;
    auto orig = reinterpret_cast<cf::CamContextUpdateFn>(rawOrig);

    if (g_cfHookState.shuttingDown.load(std::memory_order_acquire)) {
        orig(ctx, forceFlag, allowStop);
        return;
    }

    uint8_t preFlags = 0u;
    const bool preOk = cf::readCamContextFlagsGuarded(ctx, preFlags);
    orig(ctx, forceFlag, allowStop);

    if (!preOk || g_cfHookState.shuttingDown.load(std::memory_order_acquire)) return;
    const bool enabled = g_cfHookState.enabled.load(std::memory_order_acquire);
    const bool dev = g_camTraceState.devModeActive.load(std::memory_order_acquire);
    if (!enabled && !dev) return;

    uint8_t postFlags = 0u;
    if (!cf::readCamContextFlagsGuarded(ctx, postFlags) ||
        !((postFlags | (dev ? preFlags : 0u)) & cf::kCamCtxFlagActiveBit0)) return;

    uint32_t behavHash = 0u;
    if (!cf::readCamContextHashGuarded(ctx, behavHash)) return;
    const auto target = cf::classifyContext(behavHash);
    if (!cf::inspectContext(target, enabled, dev, preFlags, postFlags)) return;

    const bool isJump = target == cf::ContextTarget::JumpCandidate;
    const uint64_t retAddr = reinterpret_cast<uint64_t>(_ReturnAddress());
    // imageBase is published only after the core and camera anchors match.
    const uintptr_t base = g_cfHookState.imageBase.load(std::memory_order_acquire);
    const auto storyWord = isJump ? g_cfHookState.jumpStory.load(std::memory_order_acquire) : 0u;
    cf::Config snap{};
    snap.enabled            = isJump ? g_cfHookState.enabled.load(std::memory_order_acquire) : enabled;
    snap.scope              = static_cast<cf::Scope>(g_cfHookState.scope.load(std::memory_order_acquire));
    snap.suppressVehicleCam = g_cfHookState.suppressVehicleCam.load(std::memory_order_acquire);
    snap.suppressCombatCam  = g_cfHookState.suppressCombatCam.load(std::memory_order_acquire);
    snap.diagnostics        = g_cfHookState.diagnostics.load(std::memory_order_acquire);

    const cf::GuardState mission       = cf::readMissionStateGuarded(base);
    const cf::GuardState cutscene      = cf::sanitizeGuardState(
        g_cfHookState.cachedCutsceneState.load(std::memory_order_acquire));
    const cf::CamForceFlags camFlags   = cf::readCamForceFlagsGuarded(base);

    cf::JumpGuards jump{};
    if (isJump) {
        jump = {base, retAddr, forceFlag, readCameraSwapGuarded(base),
                cf::unpackJumpStory(storyWord, GetTickCount64())};
        // A concurrent policy update invalidates this sample. Never retry in the hook.
        if (storyWord != g_cfHookState.jumpStory.load(std::memory_order_acquire))
            jump.story = {};
    }
    auto res = cf::evaluateContextGate(
        snap, behavHash, true, preFlags, postFlags, mission, cutscene, camFlags, jump);

    bool cleared = false;
    if (res.clearBit0) {
        cleared = cf::clearCamContextActiveBitGuarded(ctx);
        if (isJump && !cleared) res.action = cf::ContextGateAction::JumpClearFailed;
    }

    const bool interesting = cleared || (dev && isJump) ||
                             res.action == cf::ContextGateAction::PassThroughForce ||
                             res.action == cf::ContextGateAction::PassThroughInFlight ||
                             res.action == cf::ContextGateAction::PassThroughDisabled;
    if (!interesting) return;

    const uint64_t nowMs   = GetTickCount64();

    if (snap.diagnostics) {
        cf::HookEvent ev{};
        ev.kind          = cf::HookEventKind::ContextGate;
        ev.contextAction = res.action;
        ev.behavHash     = behavHash;
        ev.preFlags      = preFlags;
        ev.postFlags     = postFlags;
        ev.missionState  = mission;
        ev.cutsceneState = cutscene;
        ev.returnAddress = retAddr;
        ev.timestampMs   = nowMs;
        (void)g_cfEventRing.tryPush(ev);
    }

    if (dev) {
        kuro::CameraCallRecord rec{};
        rec.kind          = kuro::CameraCallKind::CamContextUpdate;
        rec.forceFlag     = forceFlag;
        rec.allowStop     = allowStop;
        rec.swap          = jump.swap;
        rec.jumpStory     = jump.story;
        rec.arg0          = preFlags;
        rec.arg1          = postFlags;
        rec.forwarded     = cleared ? 1u : 0u;
        rec.argU32        = behavHash;
        rec.argU32_2      = static_cast<uint32_t>(res.action);
        rec.missionState  = mission;
        rec.cutsceneState = cutscene;
        rec.flagsValid    = camFlags.valid ? 1u : 0u;
        rec.byte3F6       = camFlags.byte3F6;
        rec.byte3F7       = camFlags.byte3F7;
        rec.byte3F9       = camFlags.byte3F9;
        rec.returnAddress = retAddr;
        rec.timestampMs   = nowMs;
        g_recentCamCalls.record(rec);
        if (g_camTraceState.recording.load(std::memory_order_acquire)) {
            g_camCallRing.record(rec);
        }
    }
}

// Optional transparent pass-through diagnostic observer on 0x143CDF8F0 (NEVER blocks).
void __fastcall detourHeadshotRegister(const cf::EntityRef16* pedRef,
                                       uint8_t arg2,
                                       uint8_t arg3) noexcept {
    CameraInFlightGuard guard{};
    void* rawOrig = g_cfHookState.origHeadshotRegister.load(std::memory_order_acquire);
    if (!rawOrig) return;
    auto orig = reinterpret_cast<HeadshotRegFn>(rawOrig);

    const bool devOn   = g_camTraceState.devModeActive.load(std::memory_order_acquire);
    const bool traceOn = devOn && g_camTraceState.recording.load(std::memory_order_acquire);
    const bool diagOn  = g_cfHookState.diagnostics.load(std::memory_order_acquire) &&
                         g_cfHookState.observeHeadshot.load(std::memory_order_acquire);
    if (!g_cfHookState.shuttingDown.load(std::memory_order_acquire) && (diagOn || traceOn)) {
        const uintptr_t base = g_cfHookState.imageBase.load(std::memory_order_acquire);
        cf::EntityRef16 ped{};
        (void)cf::readEntityRefGuarded(pedRef, ped);
        const cf::GuardState mission  = cf::readMissionStateGuarded(base);
        const cf::GuardState cutscene = cf::sanitizeGuardState(
            g_cfHookState.cachedCutsceneState.load(std::memory_order_acquire));
        const uint64_t retAddr = reinterpret_cast<uint64_t>(_ReturnAddress());
        const uint64_t nowMs   = GetTickCount64();

        if (diagOn) {
            cf::HookEvent ev{};
            ev.kind          = cf::HookEventKind::HeadshotRegister;
            ev.entityLo      = ped.lo;
            ev.entityHi      = ped.hi;
            ev.arg2          = arg2;
            ev.arg3          = arg3;
            ev.missionState  = mission;
            ev.cutsceneState = cutscene;
            ev.returnAddress = retAddr;
            ev.timestampMs   = nowMs;
            (void)g_cfEventRing.tryPush(ev);
        }

        if (devOn) {
            const cf::CamForceFlags beforeFlags = cf::readCamForceFlagsGuarded(base);
            kuro::CameraCallRecord rec{};
            rec.kind          = kuro::CameraCallKind::HeadshotRegister;
            rec.arg0          = arg2;
            rec.arg1          = arg3;
            rec.entityLo      = ped.lo;
            rec.entityHi      = ped.hi;
            rec.missionState  = mission;
            rec.cutsceneState = cutscene;
            rec.flagsValid    = beforeFlags.valid ? 1u : 0u;
            rec.byte3F6       = beforeFlags.byte3F6;
            rec.byte3F7       = beforeFlags.byte3F7;
            rec.byte3F9       = beforeFlags.byte3F9;
            rec.returnAddress = retAddr;
            rec.timestampMs   = nowMs;
            g_recentCamCalls.record(rec);
            if (traceOn) {
                g_camCallRing.record(rec);
            }
        }
    }

    orig(pedRef, arg2, arg3);
}

// Opt-in DevMode read-only pass-through observer on _FORCE_CINEMATIC_CAM_RENDERING impl (0x03CE3370).
void __fastcall detourForceCinRender(uint8_t renderFlag, uint8_t extraFlag) noexcept {
    CamTraceInFlightGuard guard{};
    void* rawOrig = g_camTraceState.origForceCinRender.load(std::memory_order_acquire);
    if (!rawOrig) return;
    const auto orig = reinterpret_cast<ForceCinRenderFn>(rawOrig);

    if (!g_camTraceState.shuttingDown.load(std::memory_order_acquire) &&
        g_camTraceState.recording.load(std::memory_order_acquire)) {
        const uintptr_t base = g_camTraceState.imageBase.load(std::memory_order_acquire);
        const cf::CamForceFlags beforeFlags = cf::readCamForceFlagsGuarded(base);
        kuro::CameraCallRecord rec{};
        rec.kind          = kuro::CameraCallKind::ForceCinRender;
        rec.arg0          = renderFlag ? 1u : 0u;
        rec.arg1          = extraFlag ? 1u : 0u;
        rec.missionState  = cf::readMissionStateGuarded(base);
        rec.cutsceneState = cf::sanitizeGuardState(
            g_cfHookState.cachedCutsceneState.load(std::memory_order_acquire));
        rec.flagsValid    = beforeFlags.valid ? 1u : 0u;
        rec.byte3F6       = beforeFlags.byte3F6;
        rec.byte3F7       = beforeFlags.byte3F7;
        rec.byte3F9       = beforeFlags.byte3F9;
        rec.returnAddress = reinterpret_cast<uint64_t>(_ReturnAddress());
        rec.timestampMs   = GetTickCount64();
        g_camCallRing.record(rec);
    }

    orig(renderFlag, extraFlag);
}

// Opt-in DevMode read-only pass-through observer on ACTIVATE_AUDIO_SLOWMO_MODE impl (0x04C10C20).
void __fastcall detourAudioSlowmoAct(uint32_t modeHash) noexcept {
    CamTraceInFlightGuard guard{};
    void* rawOrig = g_camTraceState.origAudioSlowmoAct.load(std::memory_order_acquire);
    if (!rawOrig) return;
    const auto orig = reinterpret_cast<AudioSlowmoModeFn>(rawOrig);

    if (!g_camTraceState.shuttingDown.load(std::memory_order_acquire) &&
        g_camTraceState.recording.load(std::memory_order_acquire)) {
        const uintptr_t base = g_camTraceState.imageBase.load(std::memory_order_acquire);
        const cf::CamForceFlags beforeFlags = cf::readCamForceFlagsGuarded(base);
        kuro::CameraCallRecord rec{};
        rec.kind          = kuro::CameraCallKind::AudioSlowmoAct;
        rec.argU32        = modeHash;
        rec.missionState  = cf::readMissionStateGuarded(base);
        rec.cutsceneState = cf::sanitizeGuardState(
            g_cfHookState.cachedCutsceneState.load(std::memory_order_acquire));
        rec.flagsValid    = beforeFlags.valid ? 1u : 0u;
        rec.byte3F6       = beforeFlags.byte3F6;
        rec.byte3F7       = beforeFlags.byte3F7;
        rec.byte3F9       = beforeFlags.byte3F9;
        rec.returnAddress = reinterpret_cast<uint64_t>(_ReturnAddress());
        rec.timestampMs   = GetTickCount64();
        g_camCallRing.record(rec);
    }

    orig(modeHash);
}

// Opt-in DevMode read-only pass-through observer on DEACTIVATE_AUDIO_SLOWMO_MODE impl (0x04C0C450).
void __fastcall detourAudioSlowmoDeact(uint32_t modeHash) noexcept {
    CamTraceInFlightGuard guard{};
    void* rawOrig = g_camTraceState.origAudioSlowmoDeact.load(std::memory_order_acquire);
    if (!rawOrig) return;
    const auto orig = reinterpret_cast<AudioSlowmoModeFn>(rawOrig);

    if (!g_camTraceState.shuttingDown.load(std::memory_order_acquire) &&
        g_camTraceState.recording.load(std::memory_order_acquire)) {
        const uintptr_t base = g_camTraceState.imageBase.load(std::memory_order_acquire);
        const cf::CamForceFlags beforeFlags = cf::readCamForceFlagsGuarded(base);
        kuro::CameraCallRecord rec{};
        rec.kind          = kuro::CameraCallKind::AudioSlowmoDeact;
        rec.argU32        = modeHash;
        rec.missionState  = cf::readMissionStateGuarded(base);
        rec.cutsceneState = cf::sanitizeGuardState(
            g_cfHookState.cachedCutsceneState.load(std::memory_order_acquire));
        rec.flagsValid    = beforeFlags.valid ? 1u : 0u;
        rec.byte3F6       = beforeFlags.byte3F6;
        rec.byte3F7       = beforeFlags.byte3F7;
        rec.byte3F9       = beforeFlags.byte3F9;
        rec.returnAddress = reinterpret_cast<uint64_t>(_ReturnAddress());
        rec.timestampMs   = GetTickCount64();
        g_camCallRing.record(rec);
    }

    orig(modeHash);
}

// Opt-in DevMode read-only pass-through observer on PlayBehaviourById (0x04166C40).
uint64_t __fastcall detourPlayBehaviourById(void* camMgr,
                                            uint32_t behaviourId,
                                            float blend,
                                            uint32_t mode,
                                            uint32_t arg5) noexcept {
    CamTraceInFlightGuard guard{};
    void* rawOrig = g_camTraceState.origPlayBehaviourById.load(std::memory_order_acquire);
    if (!rawOrig) return 0u;
    const auto orig = reinterpret_cast<PlayBehaviourByIdFn>(rawOrig);

    if (!g_camTraceState.shuttingDown.load(std::memory_order_acquire) &&
        g_camTraceState.recording.load(std::memory_order_acquire)) {
        const uintptr_t base = g_camTraceState.imageBase.load(std::memory_order_acquire);
        const cf::CamForceFlags beforeFlags = cf::readCamForceFlagsGuarded(base);
        uint32_t depth = 0u;
        if (camMgr) {
            (void)readU32Safe(reinterpret_cast<uintptr_t>(camMgr) + mm::kCamMgrOffStackDepth, depth);
        }
        kuro::CameraCallRecord rec{};
        rec.kind          = kuro::CameraCallKind::PlayBehaviourById;
        rec.camMgrPtr     = reinterpret_cast<uint64_t>(camMgr);
        rec.argU32        = behaviourId;
        rec.argFloat      = blend;
        rec.argU32_2      = mode;
        rec.argU32_3      = arg5;
        rec.stackDepth    = depth;
        rec.missionState  = cf::readMissionStateGuarded(base);
        rec.cutsceneState = cf::sanitizeGuardState(
            g_cfHookState.cachedCutsceneState.load(std::memory_order_acquire));
        rec.flagsValid    = beforeFlags.valid ? 1u : 0u;
        rec.byte3F6       = beforeFlags.byte3F6;
        rec.byte3F7       = beforeFlags.byte3F7;
        rec.byte3F9       = beforeFlags.byte3F9;
        rec.returnAddress = reinterpret_cast<uint64_t>(_ReturnAddress());
        rec.timestampMs   = GetTickCount64();
        g_camCallRing.record(rec);
        g_recentCamCalls.record(rec);
    }

    return orig(camMgr, behaviourId, blend, mode, arg5);
}

// Opt-in DevMode read-only pass-through observer on PushBehaviourStack (0x05761F60).
uint64_t __fastcall detourPushBehaviourStack(void* camMgr,
                                             const void* behaviourRes,
                                             float blend,
                                             uint32_t mode,
                                             uint32_t arg5) noexcept {
    CamTraceInFlightGuard guard{};
    void* rawOrig = g_camTraceState.origPushBehaviourStack.load(std::memory_order_acquire);
    if (!rawOrig) return 0u;
    const auto orig = reinterpret_cast<PushBehaviourStackFn>(rawOrig);

    if (!g_camTraceState.shuttingDown.load(std::memory_order_acquire) &&
        g_camTraceState.recording.load(std::memory_order_acquire)) {
        const uintptr_t base = g_camTraceState.imageBase.load(std::memory_order_acquire);
        const cf::CamForceFlags beforeFlags = cf::readCamForceFlagsGuarded(base);
        uint32_t behavId = 0u;
        if (behaviourRes) {
            (void)readU32Safe(reinterpret_cast<uintptr_t>(behaviourRes) + 0x08u, behavId);
        }
        uint32_t depth = 0u;
        if (camMgr) {
            (void)readU32Safe(reinterpret_cast<uintptr_t>(camMgr) + mm::kCamMgrOffStackDepth, depth);
        }
        kuro::CameraCallRecord rec{};
        rec.kind          = kuro::CameraCallKind::PushBehaviourStack;
        rec.camMgrPtr     = reinterpret_cast<uint64_t>(camMgr);
        rec.behavResPtr   = reinterpret_cast<uint64_t>(behaviourRes);
        rec.argU32        = behavId;
        rec.argFloat      = blend;
        rec.argU32_2      = mode;
        rec.argU32_3      = arg5;
        rec.stackDepth    = depth;
        rec.missionState  = cf::readMissionStateGuarded(base);
        rec.cutsceneState = cf::sanitizeGuardState(
            g_cfHookState.cachedCutsceneState.load(std::memory_order_acquire));
        rec.flagsValid    = beforeFlags.valid ? 1u : 0u;
        rec.byte3F6       = beforeFlags.byte3F6;
        rec.byte3F7       = beforeFlags.byte3F7;
        rec.byte3F9       = beforeFlags.byte3F9;
        rec.returnAddress = reinterpret_cast<uint64_t>(_ReturnAddress());
        rec.timestampMs   = GetTickCount64();
        g_camCallRing.record(rec);
        g_recentCamCalls.record(rec);
    }

    return orig(camMgr, behaviourRes, blend, mode, arg5);
}

HMODULE selfModule() noexcept {
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&selfModule),
            &module)) {
        return nullptr;
    }
    return module;
}

bool pinSelfModule() noexcept {
    HMODULE mod = nullptr;
    return GetModuleHandleExW(
               GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
               reinterpret_cast<LPCWSTR>(&selfModule),
               &mod) != FALSE;
}

std::wstring moduleDirectory(HMODULE module) {
    wchar_t buffer[MAX_PATH * 4]{};
    const DWORD length = GetModuleFileNameW(module, buffer, static_cast<DWORD>(std::size(buffer)));
    if (!length) return L".";
    std::wstring path(buffer, length);
    const auto slash = path.find_last_of(L"\\/");
    std::wstring dir = slash == std::wstring::npos ? L"." : path.substr(0, slash);
    return kuro::resolvePluginDirectory(std::move(dir));
}

std::string hotkeyLabel(int vk) {
    if (vk >= VK_F1 && vk <= VK_F24) return "F" + std::to_string(vk - VK_F1 + 1);
    if (vk >= 'A' && vk <= 'Z') return std::string(1, static_cast<char>(vk));
    if (vk >= '0' && vk <= '9') return std::string(1, static_cast<char>(vk));
    switch (vk) {
    case VK_INSERT: return "Insert";
    case VK_HOME: return "Home";
    case VK_END: return "End";
    case VK_PRIOR: return "PageUp";
    case VK_NEXT: return "PageDown";
    case VK_PAUSE: return "Pause";
    case VK_SCROLL: return "ScrollLock";
    default: return "0x" + std::to_string(vk);
    }
}

void logPlayerCapabilities(pc2::ViseGameApi& api) {
    const auto& c = api.caps();
    char buf[320];
    std::snprintf(buf, sizeof(buf),
                  "Kuro MDRenu [PlayerControl]: caps [ped=%d exists=%d dead=%d ragdoll=%d req=%d speed=%d gProof=%d sProof=%d force=%d veh=%d using=%d dims=%d phys=%d hint=%d]",
                  c.playerPedId ? 1 : 0, c.doesEntityExist ? 1 : 0, c.isEntityDead ? 1 : 0,
                  c.isPedRagdoll ? 1 : 0, c.requestRagdollForPed ? 1 : 0, c.getEntitySpeed ? 1 : 0,
                  c.getEntityProofs ? 1 : 0, c.setEntityProofs ? 1 : 0, c.applyForceToEntity ? 1 : 0,
                  c.isPedInAnyVehicle ? 1 : 0, c.getVehiclePedIsUsing ? 1 : 0,
                  c.getModelDimensions ? 1 : 0, c.activatePhysics ? 1 : 0, c.viseShowHint ? 1 : 0);
    api.log(buf);
}

cf::TargetImageMatch projectCameraTarget(const mm::TargetImageMatch& split) noexcept {
    cf::TargetImageMatch out{};
    out.matched       = split.cameraDetourMatched;
    out.imageBase     = split.cameraDetourMatched ? split.imageBase : 0u;
    out.sizeOfImage   = split.sizeOfImage;
    out.coffTimeStamp = split.coffStamp;
    out.detail        = split.cameraDetail;
    return out;
}

struct Runtime final : kuro::IIntegratedSubmodules {
    Runtime(const vise_host_api_v1* raw,
            const mm::TargetImageMatch& targetMatch,
            const kuro::KuroConfig& initialCfg)
        : rawHost(raw),
          host(raw),
          ptHookBackend(vise::Host(raw)),
          ctHookBackend(vise::Host(raw)),
          phoneDndOps(vise::Host(raw)),
          target(targetMatch),
          cfg(initialCfg),
          pcApi(raw),
          pcHost(initialCfg.playerControl, initialCfg.playerControlEnabled),
          cfBridge(raw, projectCameraTarget(targetMatch), &g_cfHookState.origVehicleSetter, &g_cfHookState.cachedCutsceneState),
          cfController(initialCfg.cameraFix),
          unlockBackend(targetMatch),
          vehDiag(raw),
          vehRegPns(raw),
          vehRegPnsDev(raw),
          raNatives(kuro::ra::makeViseRestrictedNatives(raw)),
          savedVehOps(kuro::saved_veh::makeLiveSavedVehicleOps(raw, targetMatch)),
          savedVehCtrl(std::make_unique<kuro::saved_veh::SavedVehicleController>(savedVehStore, *savedVehOps)) {
        // Disabled (redundant with VISE): uncomment to restore No Restricted Areas wiring.
        // raEngine.setNatives(raNatives.get());
        // raEngine.setTargetImageBase(targetMatch.imageBase, targetMatch.sizeOfImage, targetMatch.expandedMappedImage);
        // raEngine.setLogger([this](const char* msg) {
        //     if (msg && msg[0] != '\0') host.log(VISE_LOG_INFO, std::string("Kuro MDRenu [RA]: ") + msg);
        // });
        // raEngine.setConfig(initialCfg.restrictedAreas, /*storyBlocked=*/true, /*allowNativeCalls=*/false);
    }

    const vise_host_api_v1* rawHost = nullptr;
    vise::Host                   host;
    pt::ViseHookBackend          ptHookBackend;
    ct::ViseHookBackend          ctHookBackend;
    kuro::dnd::VisePhoneDndOps   phoneDndOps;
    kuro::dnd::PhoneDndController phoneDndCtrl{};
    vise_handle_t                tick{};
    bool                    standbyDuplicate = false;
    bool                    ptBootstrapAttempted = false;
    bool                    ctBootstrapAttempted = false;
    bool                    ctSnapNativesProbed  = false;
    uint64_t                ctLastSnapMs         = 0u;
    uint64_t                ctNatGetCurWeapon    = 0u;
    uint64_t                ctNatIsWeaponAGun    = 0u;
    uint64_t                ctNatIsWeaponMelee   = 0u;
    uint64_t                ctNatGetWeaponGroup  = 0u;
    uint64_t                ctNatIsWselDisabled  = 0u;
    uint64_t                ctNatIsFreeAiming    = 0u;
    uint64_t                ctNatIsMeleeCombat   = 0u;
    uint64_t                ctNatGetMeleeTarget  = 0u;
    uint64_t                ctNatGetInterior     = 0u;
    uint64_t                ctNatGetPlayerIndex  = 0u;

    kuro::CoexistenceGuard  coexistence{};
    mm::TargetImageMatch    target{};
    kuro::KuroConfig        cfg{};
    kuro::KuroConfig        lastDiskCfg{};
    std::wstring            pluginDir{};
    std::wstring            iniPath{};
    // 1 Hz KuroMDRenu.ini watcher; Kuro's own saves are announced to it so they never look like an external edit.
    kuro::UnifiedConfigWatcher iniWatcher{};
    uint64_t                    persistRetryAtMs = 0u;  // saves are paused until this tick after a failed save

    mm::MenuInputPoller     input{};
    mm::MenuInputGuard      inputGuard{};
    kuro::MenuModel         model{};
    std::unique_ptr<kuro::IGameBridge>   game;
    std::unique_ptr<kuro::FeatureService> service;
    kuro::Overlay           overlay{};

    // Integrated PlayerControl (independent of Story Lock)
    pc2::ViseGameApi               pcApi;
    pc2::InputPoller               pcInput{};
    kuro::PlayerControlHost        pcHost;
    pc2::VehiclePriorityPublisher  pcPriority{};

    // Integrated CameraFix (gated by Story Lock; one-shot atomic near-relay detours)
    cf::ViseBridge          cfBridge;
    cf::CameraFixController cfController;
    cf::X64Detour           vehicleDetour{};
    cf::X64Detour           contextDetour{};
    cf::X64Detour           headshotDetour{};
    std::string             detourDetail        = "Not installed";
    std::string             detourFailureReason{};

    bool cameraDetoursReady() const noexcept {
        return contextDetour.installed() && vehicleDetour.installed();
    }

    // 1.0.2.1 g_unlock_mgr + CInventory backend (gated by Story Lock on writes)
    kuro::GameUnlockBackend    unlockBackend;
    kuro::VehicleDiagCapture                vehDiag;
    kuro::GamePnsRegController              vehRegPns;
    kuro::pns_dev::GamePnsDevRegController  vehRegPnsDev;
    std::unique_ptr<kuro::ra::IRestrictedNatives>         raNatives;
    kuro::ra::RestrictedAreasEngine                       raEngine{};
    kuro::saved_veh::SavedVehicleStore                    savedVehStore{};
    std::unique_ptr<kuro::saved_veh::ISavedVehicleOps>    savedVehOps;
    std::unique_ptr<kuro::saved_veh::SavedVehicleController> savedVehCtrl;
    std::vector<kuro::EntityHandle16>       gamePnsTouchedVehs{};
    std::vector<kuro::EntityHandle16>       gamePnsDevTouchedVehs{};
    cf::X64Detour            unlockPollDetour{};
    bool                    pollRecordingActive = false;
    uint64_t                pollStartMs         = 0u;
    uint64_t                pollStopAtMs        = 0u;

    // DevMode-only rolling -10s..+10s read-only camera call + state observer (zero hooks when DevMode=false)
    cf::X64Detour                           forceCinRenderDetour{};
    cf::X64Detour                           audioSlowmoActDetour{};
    cf::X64Detour                           audioSlowmoDeactDetour{};
    cf::X64Detour                           playBehaviourDetour{};
    cf::X64Detour                           pushBehaviourDetour{};
    bool                                    camDiagObserversArmed = false;
    kuro::CameraRollingCapture              camRolling{};
    kuro::CameraTraceHookStatus             camTraceHooks{};

    // DevMode-only surgical read-only Pay 'n' Spray observer (5 ultra-cold mutation hooks, 65k ring, VISE native tracer OFF;
    // installed once on first DevMode arm with zero Start/Stop hook churn; full two-phase teardown on DevMode OFF / shutdown).
    cf::X64Detour             pnsAddOpDetour{};
    cf::X64Detour             pnsRemoveWorkDetour{};
    cf::X64Detour             pnsTreeAddEntryDetour{};
    cf::X64Detour             pnsTreeAddRecurseDetour{};
    cf::X64Detour             pnsTreeAddValDetour{};
    bool                      pnsHooksArmed       = false;
    bool                      pnsObsActive        = false;
    uint64_t                  pnsObsStartMs       = 0u;
    uint32_t                  pnsHooksInstalled   = 0u;
    bool                      pnsHasBeforeSnap    = false;
    kuro::VehicleInfoSnapshot pnsBeforeSnap{};

    bool hasAnyPnsTrampoline() const noexcept {
        return pnsAddOpDetour.installed()          || pnsAddOpDetour.hasAllocatedTrampoline() ||
               pnsRemoveWorkDetour.installed()     || pnsRemoveWorkDetour.hasAllocatedTrampoline() ||
               pnsTreeAddEntryDetour.installed()   || pnsTreeAddEntryDetour.hasAllocatedTrampoline() ||
               pnsTreeAddRecurseDetour.installed() || pnsTreeAddRecurseDetour.hasAllocatedTrampoline() ||
               pnsTreeAddValDetour.installed()     || pnsTreeAddValDetour.hasAllocatedTrampoline();
    }

    // Async follow-up state for 2-phase Bank Account seeding (per-item tx tracking)
    bool                    bankSeedPending     = false;
    kuro::BankSeedTracker   bankSeedTracker{};
    uint64_t                bankSeedDeadlineMs  = 0u;
    uint64_t                bankSeedNextPollMs  = 0u;

    bool     probedLiveNatives     = false;
    bool     loggedOfflineStandby  = false;
    bool     cameraDetourAttempted = false;
    uint64_t    lastRefresh           = 0u;
    uint64_t    menuOpenedAtMs        = 0u;
    uint32_t    hitCounter            = 480u;
    uint64_t    feedbackUntil         = 0u;
    std::string toastText{};
    uint64_t    toastUntil            = 0u;

    void showToast(std::string text, uint64_t nowMs, uint64_t durationMs = 1800u) {
        toastText  = std::move(text);
        toastUntil = nowMs + durationMs;
    }

    void applyCameraPolicyToControllerAndHooks(bool storyLock) {
        cf::Config next = cfController.config();
        next.scope      = kuro::effectiveCameraScope(storyLock);
        next.hotkeyVk   = 0;
        cfController.setConfig(next, &cfBridge);
        syncCameraHookPolicy(next, storyLock);
    }

    void syncVehiclePriority(uint64_t nowMs) noexcept {
        pcPriority.publish(pcHost.computeVehiclePriority(
            model.open,
            coexistence.playerControlEligible(),
            probedLiveNatives && pcApi.hasNatives(),
            nowMs));
    }

    // IIntegratedSubmodules
    kuro::PlayerControlView queryPlayerControlView() override {
        return pcHost.buildView(
            coexistence.playerControlEligible(),
            coexistence.playerControlStandaloneConflict(),
            probedLiveNatives && pcApi.hasNatives(),
            model.open,
            coexistence.playerControlReason());
    }

    bool togglePlayerControl(std::string& feedbackOut) override {
        if (!coexistence.playerControlEligible()) {
            feedbackOut = coexistence.playerControlReason().empty()
                ? "PlayerControl disabled due to standalone conflict"
                : coexistence.playerControlReason();
            return false;
        }
        if (!probedLiveNatives || !pcApi.hasNatives()) {
            feedbackOut = "PlayerControl unavailable: waiting for live VISE natives";
            return false;
        }
        const bool next = !pcHost.enabled();
        pcHost.setEnabled(next);
        cfg.playerControlEnabled = next;
        const uint64_t nowMs = GetTickCount64();
        if (!next) {
            pcHost.shutdown(pcApi, nowMs);
            pcInput.reset();
            feedbackOut = "PlayerControl disabled (active sessions released cleanly)";
        } else {
            feedbackOut = "PlayerControl enabled (Mouse3 hold; independent of Story Lock)";
        }
        syncVehiclePriority(nowMs);
        return true;
    }

    bool togglePlayerControlVehicle(std::string& feedbackOut) override {
        if (!coexistence.playerControlEligible()) {
            feedbackOut = "PlayerControl disabled due to standalone conflict";
            return false;
        }
        pc2::Config next    = pcHost.config();
        next.vehicleEnabled = !next.vehicleEnabled;
        pcHost.setConfig(next);
        cfg.playerControl.vehicleEnabled = next.vehicleEnabled;
        syncVehiclePriority(GetTickCount64());
        feedbackOut = next.vehicleEnabled
            ? "PlayerControl vehicle control ON"
            : "PlayerControl vehicle control OFF (seat protection still active)";
        return true;
    }

    bool togglePlayerControlActivateMode(std::string& feedbackOut) override {
        if (!coexistence.playerControlEligible()) {
            feedbackOut = "PlayerControl disabled due to standalone conflict";
            return false;
        }
        pc2::Config next = pcHost.config();
        next.activateMode = (next.activateMode == pc2::ActivateMode::Hold)
            ? pc2::ActivateMode::Toggle
            : pc2::ActivateMode::Hold;
        pcHost.setConfig(next);
        cfg.playerControl.activateMode = next.activateMode;
        syncVehiclePriority(GetTickCount64());
        feedbackOut = (next.activateMode == pc2::ActivateMode::Toggle)
            ? "PlayerControl activate mode: Toggle (press Mouse3 to latch ON/OFF)"
            : "PlayerControl activate mode: Hold (default; hold Mouse3)";
        return true;
    }

    bool togglePlayerControlReleaseMode(std::string& feedbackOut) override {
        if (!coexistence.playerControlEligible()) {
            feedbackOut = "PlayerControl disabled due to standalone conflict";
            return false;
        }
        pc2::Config next = pcHost.config();
        next.releaseMode = (next.releaseMode == pc2::ReleaseMode::Natural)
            ? pc2::ReleaseMode::BlendAfterSettle
            : pc2::ReleaseMode::Natural;
        pcHost.setConfig(next);
        cfg.playerControl.releaseMode = next.releaseMode;
        feedbackOut = (next.releaseMode == pc2::ReleaseMode::Natural)
            ? "PlayerControl release mode: Natural (no auto-snap; N to cut)"
            : "PlayerControl release mode: Blend after settle";
        return true;
    }

    kuro::CameraFixView queryCameraFixView(bool storyLock, bool storyBlocked) override {
        kuro::CameraFixView v = kuro::buildCameraFixView(
            coexistence.cameraFixEligible(),
            coexistence.cameraFixStandaloneConflict(),
            target.cameraDetourMatched,
            cameraDetoursReady(),
            cfBridge.hasCinematicNatives(),
            cfController.config(),
            storyLock,
            storyBlocked,
            coexistence.cameraFixReason(),
            detourDetail,
            detourFailureReason);
        v.cameraTraceEnabled   = cfg.devMode && cfg.cameraTraceEnabled;
        v.cameraDiagReady      = target.cameraDiagMatched;
        v.cameraTraceRecording = camRolling.capturing();
        v.cameraAutoGrab       = cfg.cameraAutoGrab;
        v.cameraRollingArmed   = cfg.devMode && cfg.cameraTraceEnabled && camDiagObserversArmed;
        v.cameraDumpKeyLabel   = (cfg.cameraDumpKey > 0) ? hotkeyLabel(cfg.cameraDumpKey) : "";
        if (camRolling.capturing()) {
            v.cameraTraceRemainingSec = camRolling.remainingSec(GetTickCount64());
        }
        return v;
    }

    bool queryDevMode() const noexcept override {
        return cfg.devMode;
    }
    bool queryCameraTraceEnabled() const noexcept override {
        return cfg.devMode && cfg.cameraTraceEnabled;
    }
    bool queryPaynSprayTraceEnabled() const noexcept override {
        return cfg.devMode && cfg.paynSprayTraceEnabled;
    }
    bool queryPhoneTraceEnabled() const noexcept override {
        return cfg.devMode && cfg.phoneTraceEnabled;
    }
    bool queryCombatTraceEnabled() const noexcept override {
        return cfg.devMode && cfg.combatTraceEnabled;
    }
    bool queryUnlockTraceEnabled() const noexcept override {
        return cfg.devMode && cfg.unlockTraceEnabled;
    }
    bool queryVehicleDiagEnabled() const noexcept override {
        return cfg.devMode && cfg.vehicleDiagEnabled;
    }

    kuro::CameraDiagSnapshot captureCameraDiagSnapshot(uint64_t nowMs) {
        kuro::CameraDiagSnapshot snap{};
        snap.timestampMs             = nowMs;
        snap.devMode                 = cfg.devMode;
        snap.storyLock               = service ? service->storyLock() : true;
        snap.storyBlocked            = service ? service->isStoryBlocked() : true;
        snap.cameraFixEligible       = coexistence.cameraFixEligible();
        snap.cameraAnchorsMatched    = target.cameraDetourMatched;
        snap.cameraDiagMatched       = target.cameraDiagMatched;
        snap.vehicleDetourInstalled  = vehicleDetour.installed();
        snap.contextDetourInstalled  = contextDetour.installed();
        snap.headshotDetourInstalled = headshotDetour.installed();
        snap.detourDetail            = detourDetail;
        snap.detourFailureReason     = detourFailureReason;

        snap.cfConfig             = cfController.config();
        snap.cfStats              = cfController.stats();
        snap.exitAttemptsInShot   = cfController.exitAttemptsInShot();
        snap.wasRendering         = cfController.wasRendering();
        snap.wasVehSuppressActive = cfController.wasVehicleSuppressActive();

        snap.nativeCaps    = cfBridge.nativeCaps();
        snap.queries       = cfBridge.queryExtendedCameraState();
        snap.cutsceneState = cfBridge.queryCutsceneState();
        snap.mem           = kuro::captureCameraMemoryDiag(target.coreMatched ? target.imageBase : 0u);
        return snap;
    }

    bool dumpCameraSnapshot(std::string& feedbackOut) override {
        const uint64_t nowMs = GetTickCount64();
        if (!cfg.devMode || !cfg.cameraTraceEnabled) {
            feedbackOut = "Enable DevMode = true and cameraTraceEnabled = true under [General] in KuroMDRenu.ini";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [CamDiag]: refused state dump - " + feedbackOut);
            showToast("Cam dump refused (INI disabled)", nowMs, 2400u);
            return false;
        }
        auto snap = captureCameraDiagSnapshot(nowMs);
        snap.contextCensus = kuro::captureCameraContextCensus(snap);
        uint32_t ignoredDropped = 0u;
        const std::vector<kuro::CameraCallRecord> recent = g_recentCamCalls.snapshot(ignoredDropped);

        SYSTEMTIME st{};
        GetLocalTime(&st);
        wchar_t fname[96]{};
        std::swprintf(fname, std::size(fname),
                      L"KuroCameraState_%04u%02u%02u_%02u%02u%02u.txt",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        const std::wstring outPath = pluginDir + L"\\" + fname;
        std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
        if (!out) {
            feedbackOut = "Camera state dump failed (could not open file next to INI)";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [CamDiag]: " + feedbackOut);
            showToast("Cam dump failed (file open)", nowMs, 2400u);
            return false;
        }
        const std::string body = kuro::formatCameraStateReport(snap, recent);
        out.write(body.data(), static_cast<std::streamsize>(body.size()));
        const bool writeOk = out.good();
        out.close();
        if (!writeOk) {
            feedbackOut = "Camera state dump failed (write error next to INI)";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [CamDiag]: " + feedbackOut);
            showToast("Cam dump failed (write error)", nowMs, 2400u);
            return false;
        }

        char narrowName[96]{};
        std::snprintf(narrowName, sizeof(narrowName),
                      "KuroCameraState_%04u%02u%02u_%02u%02u%02u.txt",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        feedbackOut = std::string("Saved camera state (") + narrowName + ")";
        host.log(VISE_LOG_INFO, "Kuro MDRenu [CamDiag]: " + feedbackOut);
        showToast("Camera state dumped", nowMs, 2000u);
        return true;
    }

    bool hasAnyCamDiagTrampoline() const noexcept {
        return forceCinRenderDetour.installed() || forceCinRenderDetour.hasAllocatedTrampoline() ||
               audioSlowmoActDetour.installed() || audioSlowmoActDetour.hasAllocatedTrampoline() ||
               audioSlowmoDeactDetour.installed() || audioSlowmoDeactDetour.hasAllocatedTrampoline() ||
               playBehaviourDetour.installed() || playBehaviourDetour.hasAllocatedTrampoline() ||
               pushBehaviourDetour.installed() || pushBehaviourDetour.hasAllocatedTrampoline();
    }

    void armDevCameraObservers() {
        if (!cfg.devMode || !cfg.cameraTraceEnabled || camDiagObserversArmed) return;
        g_camTraceState.devModeActive.store(true, std::memory_order_release);
        if (hasAnyCamDiagTrampoline()) {
            host.log(VISE_LOG_WARN, "Kuro MDRenu [CamDiag]: previous observer trampoline retained; running poll-only rolling ring");
            camDiagObserversArmed = true;
            return;
        }

        g_camCallRing.clear();
        camTraceHooks = {};
        camTraceHooks.vehicleSetterObserved = vehicleDetour.installed();
        camTraceHooks.headshotObserved      = headshotDetour.installed();

        g_camTraceState.shuttingDown.store(false, std::memory_order_release);
        g_camTraceState.origForceCinRender.store(nullptr, std::memory_order_release);
        g_camTraceState.origAudioSlowmoAct.store(nullptr, std::memory_order_release);
        g_camTraceState.origAudioSlowmoDeact.store(nullptr, std::memory_order_release);
        g_camTraceState.origPlayBehaviourById.store(nullptr, std::memory_order_release);
        g_camTraceState.origPushBehaviourStack.store(nullptr, std::memory_order_release);

        if (target.cameraDiagMatched) {
            camTraceHooks.playBehaviourByIdHooked = playBehaviourDetour.install(
                reinterpret_cast<void*>(target.cameraDiagVa(mm::kRvaPlayBehaviourById)),
                reinterpret_cast<void*>(&detourPlayBehaviourById),
                mm::kBytesPlayBehaviourById,
                mm::kPlayBehaviourByIdNearPatchLen,
                mm::kPlayBehaviourByIdNearPatchLen,
                &g_camTraceState.origPlayBehaviourById,
                &camTraceHooks.playBehaviourByIdErr,
                /*forceAbsFallback=*/false,
                /*nearRelayOnly=*/true);

            camTraceHooks.pushBehaviourStackHooked = pushBehaviourDetour.install(
                reinterpret_cast<void*>(target.cameraDiagVa(mm::kRvaPushBehaviourStack)),
                reinterpret_cast<void*>(&detourPushBehaviourStack),
                mm::kBytesPushBehaviourStack,
                mm::kPushBehaviourNearPatchLen,
                mm::kPushBehaviourNearPatchLen,
                &g_camTraceState.origPushBehaviourStack,
                &camTraceHooks.pushBehaviourStackErr,
                /*forceAbsFallback=*/false,
                /*nearRelayOnly=*/true);

            camTraceHooks.forceCinRenderHooked = forceCinRenderDetour.install(
                reinterpret_cast<void*>(target.cameraDiagVa(mm::kRvaForceCinRenderImpl)),
                reinterpret_cast<void*>(&detourForceCinRender),
                mm::kBytesForceCinRenderImpl,
                mm::kForceCinRenderNearPatchLen,
                mm::kForceCinRenderNearPatchLen,
                &g_camTraceState.origForceCinRender,
                &camTraceHooks.forceCinRenderErr,
                /*forceAbsFallback=*/false,
                /*nearRelayOnly=*/true);

            camTraceHooks.audioSlowmoActHooked = audioSlowmoActDetour.install(
                reinterpret_cast<void*>(target.cameraDiagVa(mm::kRvaAudioSlowmoActImpl)),
                reinterpret_cast<void*>(&detourAudioSlowmoAct),
                mm::kBytesAudioSlowmoActImpl,
                mm::kAudioSlowmoNearPatchLen,
                mm::kAudioSlowmoNearPatchLen,
                &g_camTraceState.origAudioSlowmoAct,
                &camTraceHooks.audioSlowmoActErr,
                /*forceAbsFallback=*/false,
                /*nearRelayOnly=*/true);

            camTraceHooks.audioSlowmoDeactHooked = audioSlowmoDeactDetour.install(
                reinterpret_cast<void*>(target.cameraDiagVa(mm::kRvaAudioSlowmoDeactImpl)),
                reinterpret_cast<void*>(&detourAudioSlowmoDeact),
                mm::kBytesAudioSlowmoDeactImpl,
                mm::kAudioSlowmoNearPatchLen,
                mm::kAudioSlowmoNearPatchLen,
                &g_camTraceState.origAudioSlowmoDeact,
                &camTraceHooks.audioSlowmoDeactErr,
                /*forceAbsFallback=*/false,
                /*nearRelayOnly=*/true);
        }

        camDiagObserversArmed = true;
        g_camTraceState.recording.store(true, std::memory_order_release);

        char armBuf[256];
        std::snprintf(
            armBuf, sizeof(armBuf),
            "Kuro MDRenu [CamDiag]: rolling -10s..+10s observer armed (autoGrab=%s, playBehav=%d, pushBehav=%d, forceCin=%d, audioAct=%d, audioDeact=%d)",
            cfg.cameraAutoGrab ? "ON" : "OFF",
            camTraceHooks.playBehaviourByIdHooked ? 1 : 0,
            camTraceHooks.pushBehaviourStackHooked ? 1 : 0,
            camTraceHooks.forceCinRenderHooked ? 1 : 0,
            camTraceHooks.audioSlowmoActHooked ? 1 : 0,
            camTraceHooks.audioSlowmoDeactHooked ? 1 : 0);
        host.log(VISE_LOG_INFO, armBuf);
    }

    void disarmDevCameraObservers() {
        g_camTraceState.recording.store(false, std::memory_order_release);
        g_camTraceState.shuttingDown.store(true, std::memory_order_release);
        g_camTraceState.devModeActive.store(cfg.devMode && cfg.cameraTraceEnabled, std::memory_order_release);
        camDiagObserversArmed = false;
        camRolling.reset();

        const bool anyActive = hasAnyCamDiagTrampoline();
        bool allRestored = true;
        if (playBehaviourDetour.installed())    allRestored = playBehaviourDetour.restoreTargetBytes() && allRestored;
        if (pushBehaviourDetour.installed())    allRestored = pushBehaviourDetour.restoreTargetBytes() && allRestored;
        if (forceCinRenderDetour.installed())   allRestored = forceCinRenderDetour.restoreTargetBytes() && allRestored;
        if (audioSlowmoActDetour.installed())   allRestored = audioSlowmoActDetour.restoreTargetBytes() && allRestored;
        if (audioSlowmoDeactDetour.installed()) allRestored = audioSlowmoDeactDetour.restoreTargetBytes() && allRestored;

        bool drained = true;
        if (anyActive || g_camTraceState.inFlight.load(std::memory_order_acquire) != 0u) {
            drained = cf::drainInFlight(g_camTraceState.inFlight, 250u, 2u) &&
                      (g_camTraceState.inFlight.load(std::memory_order_acquire) == 0u);
        }

        bool allFreed = true;
        if (allRestored && drained) {
            if (playBehaviourDetour.hasAllocatedTrampoline()) {
                allFreed = playBehaviourDetour.releaseTrampoline(&g_camTraceState.origPlayBehaviourById, &g_camTraceState.inFlight) && allFreed;
            }
            if (pushBehaviourDetour.hasAllocatedTrampoline()) {
                allFreed = pushBehaviourDetour.releaseTrampoline(&g_camTraceState.origPushBehaviourStack, &g_camTraceState.inFlight) && allFreed;
            }
            if (forceCinRenderDetour.hasAllocatedTrampoline()) {
                allFreed = forceCinRenderDetour.releaseTrampoline(&g_camTraceState.origForceCinRender, &g_camTraceState.inFlight) && allFreed;
            }
            if (audioSlowmoActDetour.hasAllocatedTrampoline()) {
                allFreed = audioSlowmoActDetour.releaseTrampoline(&g_camTraceState.origAudioSlowmoAct, &g_camTraceState.inFlight) && allFreed;
            }
            if (audioSlowmoDeactDetour.hasAllocatedTrampoline()) {
                allFreed = audioSlowmoDeactDetour.releaseTrampoline(&g_camTraceState.origAudioSlowmoDeact, &g_camTraceState.inFlight) && allFreed;
            }
        } else {
            allFreed = false;
        }

        if (anyActive && (!allRestored || !drained || !allFreed)) {
            playBehaviourDetour.retainTrampolineForSafety();
            pushBehaviourDetour.retainTrampolineForSafety();
            forceCinRenderDetour.retainTrampolineForSafety();
            audioSlowmoActDetour.retainTrampolineForSafety();
            audioSlowmoDeactDetour.retainTrampolineForSafety();
            (void)pinSelfModule();
            host.log(VISE_LOG_WARN, "Kuro MDRenu [CamDiag]: observer teardown drain incomplete; retained trampolines safely");
        } else {
            g_camTraceState.shuttingDown.store(false, std::memory_order_release);
        }
        camTraceHooks = {};
    }

    bool writeRollingCameraReport(const kuro::CameraRollingReportBundle& bundle, std::string& feedbackOut) {
        camTraceHooks.vehicleSetterObserved = vehicleDetour.installed();
        camTraceHooks.headshotObserved      = headshotDetour.installed();

        uint64_t totalRingCalls = 0u;
        const std::vector<kuro::CameraCallRecord> calls =
            g_camCallRing.snapshotWindow(bundle.windowStartMs, bundle.windowEndMs, totalRingCalls);

        SYSTEMTIME st{};
        GetLocalTime(&st);
        const wchar_t* prefixW = bundle.isAuto ? L"KuroCameraAuto" : L"KuroCameraTrace";
        const char*    prefixA = bundle.isAuto ? "KuroCameraAuto" : "KuroCameraTrace";
        wchar_t fname[96]{};
        std::swprintf(fname, std::size(fname),
                      L"%ls_%04u%02u%02u_%02u%02u%02u.txt",
                      prefixW, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        const std::wstring outPath = pluginDir + L"\\" + fname;
        std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
        if (!out) {
            feedbackOut = std::string("Camera trace finished, but failed to write ") + prefixA + "_*.txt";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [CamDiag]: " + feedbackOut);
            return false;
        }

        const std::string body = kuro::formatCameraRollingReport(bundle, calls, totalRingCalls, camTraceHooks);
        out.write(body.data(), static_cast<std::streamsize>(body.size()));
        out.close();

        char narrowName[96]{};
        std::snprintf(narrowName, sizeof(narrowName),
                      "%s_%04u%02u%02u_%02u%02u%02u.txt",
                      prefixA, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        feedbackOut = std::string("Saved ") + (bundle.isAuto ? "auto " : "") + "camera trace (" + narrowName + ")";
        host.log(VISE_LOG_INFO, "Kuro MDRenu [CamDiag]: " + feedbackOut + " [" + bundle.triggerReason + "]");
        showToast(bundle.isAuto ? "Camera auto-trace saved" : "Camera trace saved", GetTickCount64(), 2200u);
        return true;
    }

    bool toggleCameraAutoGrab(std::string& feedbackOut) override {
        if (!cfg.devMode || !cfg.cameraTraceEnabled) {
            feedbackOut = "Enable DevMode = true and cameraTraceEnabled = true under [General] in KuroMDRenu.ini";
            return false;
        }
        cfg.cameraAutoGrab = !cfg.cameraAutoGrab;
        if (cfg.cameraAutoGrab && probedLiveNatives) {
            armDevCameraObservers();
        }
        const std::string keyNote = (cfg.cameraDumpKey > 0)
            ? (hotkeyLabel(cfg.cameraDumpKey) + " key / menu")
            : std::string("menu");
        feedbackOut = cfg.cameraAutoGrab
            ? "Camera Auto-Grab ON (-10s..+10s armed; auto-writes KuroCameraAuto_*.txt on trigger)"
            : ("Camera Auto-Grab OFF (manual " + keyNote + " capture still keeps -10s pre-roll)");
        host.log(VISE_LOG_INFO, "Kuro MDRenu [CamDiag]: " + feedbackOut);
        return true;
    }

    bool toggleCameraTraceRecord(std::string& feedbackOut) override {
        const uint64_t nowMs = GetTickCount64();
        if (!cfg.devMode || !cfg.cameraTraceEnabled) {
            feedbackOut = "Enable DevMode = true and cameraTraceEnabled = true under [General] in KuroMDRenu.ini";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [CamDiag]: refused trace grab - " + feedbackOut);
            showToast("Cam trace refused (INI disabled)", nowMs, 2400u);
            return false;
        }
        if (camRolling.capturing()) {
            kuro::CameraRollingReportBundle bundle{};
            const kuro::CameraDiagSnapshot endSnap = captureCameraDiagSnapshot(nowMs);
            if (camRolling.forceFinishNow(endSnap, bundle)) {
                return writeRollingCameraReport(bundle, feedbackOut);
            }
            feedbackOut = "No active camera capture to finish";
            return false;
        }

        if (probedLiveNatives) {
            armDevCameraObservers();
        }
        const kuro::CameraDiagSnapshot snap = captureCameraDiagSnapshot(nowMs);
        (void)camRolling.triggerManual(snap);
        feedbackOut = "Capturing -10s..+10s camera trace (pre-roll frozen; collecting +10s post-roll)";
        host.log(VISE_LOG_INFO, "Kuro MDRenu [CamDiag]: " + feedbackOut);
        showToast("Camera trace (-10s..+10s)", nowMs, 2000u);
        return true;
    }

    bool toggleCameraFix(std::string& feedbackOut) override {
        if (!coexistence.cameraFixEligible()) {
            feedbackOut = coexistence.cameraFixReason().empty()
                ? "No Forced Cam disabled due to standalone conflict"
                : coexistence.cameraFixReason();
            return false;
        }
        if (!target.cameraDetourMatched) {
            feedbackOut = "No Forced Cam unavailable: detour anchors did not match";
            return false;
        }
        if (!cameraDetoursReady()) {
            feedbackOut = !detourFailureReason.empty()
                ? ("No Forced Cam unavailable: detour install failed (" + detourFailureReason + ")")
                : "No Forced Cam unavailable: atomic near-relay No Forced Cam detours are not installed";
            return false;
        }
        cf::Config next = cfController.config();
        next.enabled    = !next.enabled;
        next.scope      = kuro::effectiveCameraScope(service->storyLock());
        next.hotkeyVk   = 0;
        cfController.setConfig(next, &cfBridge);
        syncCameraHookPolicy(next, service->storyLock());
        cfg.cameraFix.enabled = next.enabled;
        feedbackOut = next.enabled
            ? (service->isStoryBlocked()
                   ? "No Forced Cam enabled (currently Blocked by Story Lock)"
                   : "No Forced Cam enabled (Active)")
            : "No Forced Cam disabled (Inactive; detour in pass-through)";
        return true;
    }

    bool toggleCameraFixSuppressVehicle(std::string& feedbackOut) override {
        cf::Config next         = cfController.config();
        next.suppressVehicleCam = !next.suppressVehicleCam;
        next.scope              = kuro::effectiveCameraScope(service->storyLock());
        cfController.setConfig(next, &cfBridge);
        syncCameraHookPolicy(next, service->storyLock());
        cfg.cameraFix.suppressVehicleCam = next.suppressVehicleCam;
        feedbackOut = next.suppressVehicleCam
            ? "No Forced Cam vehicle slow-mo block ON"
            : "No Forced Cam vehicle slow-mo block OFF";
        return true;
    }

    bool toggleCameraFixSuppressCombat(std::string& feedbackOut) override {
        cf::Config next        = cfController.config();
        next.suppressCombatCam = !next.suppressCombatCam;
        next.scope             = kuro::effectiveCameraScope(service->storyLock());
        cfController.setConfig(next, &cfBridge);
        syncCameraHookPolicy(next, service->storyLock());
        cfg.cameraFix.suppressCombatCam = next.suppressCombatCam;
        feedbackOut = next.suppressCombatCam
            ? "No Forced Cam combat killcam block ON"
            : "No Forced Cam combat killcam block OFF";
        return true;
    }

    bool toggleCameraFixExitCinematics(std::string& feedbackOut) override {
        cf::Config next          = cfController.config();
        next.exitActiveCinematics = !next.exitActiveCinematics;
        next.scope               = kuro::effectiveCameraScope(service->storyLock());
        cfController.setConfig(next, &cfBridge);
        syncCameraHookPolicy(next, service->storyLock());
        cfg.cameraFix.exitActiveCinematics = next.exitActiveCinematics;
        feedbackOut = next.exitActiveCinematics
            ? "No Forced Cam director exit backstop ON"
            : "No Forced Cam director exit backstop OFF";
        return true;
    }

    bool toggleCameraFixDiagnostics(std::string& feedbackOut) override {
        cf::Config next = cfController.config();
        next.diagnostics = !next.diagnostics;
        next.scope       = kuro::effectiveCameraScope(service->storyLock());
        cfController.setConfig(next, &cfBridge);
        syncCameraHookPolicy(next, service->storyLock());
        cfg.cameraFix.diagnostics = next.diagnostics;
        feedbackOut = next.diagnostics
            ? "No Forced Cam diagnostics ON"
            : "No Forced Cam diagnostics OFF";
        return true;
    }

    void onStoryLockChanged(bool storyLock) override {
        applyCameraPolicyToControllerAndHooks(storyLock);
    }

    void readServiceSettings(kuro::KuroConfig& live) const {
        if (!service) return;
        live.unlimitedFocus = service->unlimitedFocus();
        live.jasonLock = service->characterLock(0);
        live.luciaLock = service->characterLock(1);
    }

    void seedServiceSettings() {
        if (!service) return;
        service->setUnlimitedFocus(cfg.unlimitedFocus);
        // Disabled (redundant with VISE): uncomment to restore Criminal Profile locks.
        // service->setCharacterLock(0, cfg.jasonLock);
        // service->setCharacterLock(1, cfg.luciaLock);
    }

    // IIntegratedSubmodules: a persisted menu toggle changed, so write that one setting to KuroMDRenu.ini.
    bool persistMenuSetting(kuro::PersistedSetting setting) override {
        const uint64_t nowMs = GetTickCount64();
        if (nowMs < persistRetryAtMs) return false;  // the last save just failed: no disk attempt on every toggle

        // An INI edit the 1 Hz watcher has not applied yet is applied first. This save gives the file a new
        // write time, which would otherwise hide that edit, and the toggled line is written on top of the file.
        if (iniWatcher.pending(iniPath)) {
            std::string reloadFb;
            (void)reloadUnifiedConfig(reloadFb);
        }

        // Only the menu toggles come from the live session. DevMode, hotkeys, tuning, and workshopIds are
        // read from the file itself and are only ever written when the file has to be created.
        kuro::KuroConfig live = cfg;
        readServiceSettings(live);
        live = kuro::configForSave(lastDiskCfg, live);
        kuro::UnifiedConfigSave save{};
        std::string err;
        if (!kuro::saveUnifiedConfigSetting(iniPath, setting, live, &save, &err)) {
            persistRetryAtMs = nowMs + 5000u;
            host.log(VISE_LOG_WARN, "Kuro MDRenu: " + std::string(kuro::persistedSettingIniName(setting)) +
                                        " applies to this session only; KuroMDRenu.ini was not saved (" + err + ")");
            return false;
        }
        persistRetryAtMs = 0u;
        // Adopt what is on disk (and its identity) so the watcher does not hot-reload our own write.
        lastDiskCfg = save.onDisk;
        iniWatcher.accept(save);
        host.log(VISE_LOG_INFO, "Kuro MDRenu: saved " + std::string(kuro::persistedSettingIniName(setting)) +
                                    " to KuroMDRenu.ini");
        return true;
    }

    bool reloadUnifiedConfig(std::string& feedbackOut) override {
        kuro::KuroConfig reloaded{};
        std::string err;
        if (!kuro::loadUnifiedConfigFile(iniPath, reloaded, &err)) {
            host.log(VISE_LOG_WARN, "Kuro MDRenu: config reload failed closed (" + err + "); keeping previous settings");
            feedbackOut = "Config reload failed (" + err + "); kept previous settings";
            return false;
        }
        iniWatcher.observe(iniPath);

        const bool storyLock = service ? service->storyLock() : true;
        kuro::KuroConfig live = cfg;
        live.playerControlEnabled = pcHost.enabled();
        live.playerControl.vehicleEnabled = pcHost.config().vehicleEnabled;
        live.playerControl.activateMode = pcHost.config().activateMode;
        live.playerControl.releaseMode = pcHost.config().releaseMode;
        readServiceSettings(live);
        live.cameraFix = cfController.config();
        cfg = kuro::mergeUnifiedConfigReload(lastDiskCfg, reloaded, live);
        lastDiskCfg = reloaded;
        seedServiceSettings();

        // PlayerControl update (respect coexistence and release cleanly if disabled)
        pcHost.setConfig(cfg.playerControl);
        const bool nextPcEnabled = coexistence.playerControlEligible() && cfg.playerControlEnabled;
        if (!nextPcEnabled && pcHost.enabled()) {
            pcHost.shutdown(pcApi, GetTickCount64());
            pcInput.reset();
        }
        pcHost.setEnabled(nextPcEnabled);
        cfg.playerControlEnabled = nextPcEnabled;
        syncVehiclePriority(GetTickCount64());

        // CameraFix update (policy only — NEVER touches detours on reload, and NEVER enables without installed detours!)
        cf::Config nextCf = cfg.cameraFix;
        nextCf.enabled = kuro::isCameraFixAvailable(
                             coexistence.cameraFixEligible(),
                             coexistence.cameraFixStandaloneConflict(),
                             target.cameraDetourMatched,
                             cameraDetoursReady()) &&
                         cfg.cameraFix.enabled;
        nextCf.scope    = kuro::effectiveCameraScope(storyLock);
        nextCf.hotkeyVk = 0;
        cfg.cameraFix.enabled = nextCf.enabled;
        cfController.setConfig(nextCf, &cfBridge);
        syncCameraHookPolicy(nextCf, storyLock);
        // Disabled (redundant with VISE): uncomment to restore No Restricted Areas reload sync.
        // raEngine.setConfig(cfg.restrictedAreas, service ? service->isStoryBlocked() : true, /*allowNativeCalls=*/true);

        // Sync per-trace DevMode observer lifecycles on reload: each trace stays 100% dormant
        // (zero hooks, zero sampling, zero threads) whenever DevMode = false OR its individual
        // INI enable flag is false.
        const bool wantCamTrace = cfg.devMode && cfg.cameraTraceEnabled;
        const bool wantPnsTrace = cfg.devMode && cfg.paynSprayTraceEnabled;
        const bool wantUnlTrace = cfg.devMode && cfg.unlockTraceEnabled;
        g_camTraceState.devModeActive.store(wantCamTrace, std::memory_order_release);
        if (!wantUnlTrace && pollRecordingActive) {
            std::string ignoredFb;
            (void)stopUnlockPollCapture(/*writeReport=*/false, ignoredFb);
        }
        if (!wantPnsTrace && (pnsObsActive || pnsHooksArmed || hasAnyPnsTrampoline())) {
            std::string ignoredFb;
            (void)stopPaynSprayObserver(/*writeReport=*/false, /*teardownHooks=*/true, ignoredFb);
        }
        if (!wantCamTrace) {
            if (camDiagObserversArmed || camRolling.capturing() || hasAnyCamDiagTrampoline()) {
                disarmDevCameraObservers();
            }
        } else if (probedLiveNatives && !camDiagObserversArmed) {
            armDevCameraObservers();
        }
        if (!cfg.devMode && model.page == kuro::Page::CyberpunkWip) {
            model.page     = kuro::Page::Home;
            model.selected = 0;
        }

        // PhoneTrace V3 never installs hooks on INI reload (arming from dormant always requires a
        // restart), and turning EITHER DevMode OFF or phoneTraceEnabled OFF tears down any active
        // session completely (unregisters hooks, drains in-flight callbacks, stops/joins the writer
        // thread, and closes passive logging) so disabled traces always run with zero hooks or threads.
        // Live Do Not Disturb uses official goal-context natives (zero hooks) so phoneDnd applies live.
        {
            const pt::PhoneTraceStatus ptSt = pt::queryPhoneTraceStatus();
            const pt::PhoneTraceReloadAction ptAction = pt::planPhoneTraceReload(
                ptSt.active, ptSt.traceHooksArmed, ptSt.dndHookArmed,
                ptSt.windowEnabled && !ptSt.windowPaused,
                cfg.devMode, cfg.phoneTraceEnabled, /*wantDnd=*/false);
            pt::setPhoneTraceAutoGrab(cfg.phoneAutoGrab);
            pt::updatePhoneDndContext(false, true, false, 0u, 0u);
            switch (ptAction) {
            case pt::PhoneTraceReloadAction::ShutdownToDormant: {
                const pt::ShutdownReport ptTd = pt::shutdownPhoneTrace();
                if (ptTd.attempted && (!ptTd.allUnregistered || !ptTd.drained || !ptTd.writerJoined)) {
                    host.log(VISE_LOG_WARN,
                             "Kuro MDRenu [PhoneTrace]: reload teardown incomplete - " + ptTd.error);
                    if (!ptTd.allUnregistered || !ptTd.drained) {
                        (void)pinSelfModule();
                    }
                } else if (ptTd.attempted) {
                    host.log(VISE_LOG_INFO,
                             "Kuro MDRenu [PhoneTrace]: disabled on reload -> torn down cleanly (0 hooks, writer stopped, passive log closed; restart required to re-arm)");
                }
                break;
            }
            case pt::PhoneTraceReloadAction::RestartRequired:
                host.log(VISE_LOG_WARN,
                         "Kuro MDRenu [PhoneTrace]: phoneTraceEnabled changed on reload - restart required to arm hooks");
                break;
            case pt::PhoneTraceReloadAction::PauseWindowKeepHooks:
                pt::setPhoneTraceWindowPaused(true);
                host.log(VISE_LOG_INFO,
                         "Kuro MDRenu [PhoneTrace]: paused rolling window capture (armed hooks stay fixed while DevMode stays ON)");
                break;
            case pt::PhoneTraceReloadAction::ResumeWindowOnActive:
                pt::setPhoneTraceWindowPaused(false);
                host.log(VISE_LOG_INFO,
                         "Kuro MDRenu [PhoneTrace]: resumed rolling window capture on armed V3 session");
                break;
            case pt::PhoneTraceReloadAction::NoChange:
            case pt::PhoneTraceReloadAction::StayDormant:
                break;
            }
        }

        // Combat + Weapon-Restriction Trace Finder: never installs hooks on INI reload (restart
        // required to arm from dormant), and turning EITHER DevMode OFF or combatTraceEnabled OFF
        // tears down completely so dormant mode always runs with zero hooks, zero writer thread,
        // and zero file I/O.
        {
            const ct::CombatTraceStatus ctSt = ct::queryCombatTraceStatus();
            const ct::CombatTraceReloadAction ctAction = ct::planCombatTraceReload(
                ctSt.active, ctSt.hooksArmed, cfg.devMode, cfg.combatTraceEnabled);
            switch (ctAction) {
            case ct::CombatTraceReloadAction::ShutdownToDormant: {
                const ct::ShutdownReport ctTd = ct::shutdownCombatTrace();
                if (ctTd.attempted && (!ctTd.allUnregistered || !ctTd.drained || !ctTd.writerJoined)) {
                    host.log(VISE_LOG_WARN,
                             "Kuro MDRenu [CombatTrace]: reload teardown incomplete - " + ctTd.error);
                    (void)pinSelfModule();
                } else if (ctTd.attempted) {
                    host.log(VISE_LOG_INFO,
                             "Kuro MDRenu [CombatTrace]: disabled on reload -> torn down cleanly (0 hooks, writer stopped, tail closed; restart required to re-arm)");
                }
                break;
            }
            case ct::CombatTraceReloadAction::RestartRequired:
                host.log(VISE_LOG_WARN,
                         "Kuro MDRenu [CombatTrace]: combatTraceEnabled enabled on reload - restart required to arm hooks");
                break;
            case ct::CombatTraceReloadAction::NoChange:
                ct::setCombatTraceAutoGrab(cfg.combatAutoGrab);
                break;
            case ct::CombatTraceReloadAction::StayDormant:
                break;
            }
        }

        char stateBuf[352];
        std::snprintf(stateBuf, sizeof(stateBuf),
                      "Kuro MDRenu: reloaded KuroMDRenu.ini (PC=%s, CF=%s, vehicle type=%d base=%.2f vertical=%.2f, Story Lock=%s, DevMode=%s)",
                      pcHost.enabled() ? "ON" : "OFF", nextCf.enabled ? "ON" : "OFF",
                      cfg.playerControl.vehicleForceType, cfg.playerControl.vehicleBaseForce,
                      cfg.playerControl.vehicleVertForce, storyLock ? "ON" : "OFF",
                      cfg.devMode ? "ON" : "OFF");
        host.log(VISE_LOG_INFO, stateBuf);
        feedbackOut = stateBuf;
        return true;
    }

    kuro::ToolsUnlocksView queryToolsUnlocksView(bool hotwireAvail) override {
        kuro::ToolsUnlocksView v{};
        v.hotwireAvailable   = hotwireAvail;
        v.hotwireKeyLabel    = (cfg.hotwireKey > 0) ? hotkeyLabel(cfg.hotwireKey) : "";
        v.unlockEngineDetail   = target.unlockDetail;
        v.unlockPollReady      = target.unlockPollMatched;
        v.unlockPollHostHooked = target.unlockPollHookedByHost;
        v.unlockPollDetail     = target.unlockPollDetail;
        const kuro::UnlockStatusSummary s = unlockBackend.queryStatus(cfg.unlocks);
        v.unlockEngineReady   = s.engineReady;
        v.unlockTableLoaded   = s.tableLoaded;
        v.workshopsConfigured = s.configured;
        v.workshopsUnlocked   = s.unlockedCount;

        const kuro::BankAccountStatus bs = unlockBackend.queryBankStatus();
        v.bankInventoryLoaded = bs.inventoryLoaded;
        v.bankReady           = bs.ready();
        v.bankSeeding         = bankSeedPending;
        v.bankBalance         = bs.bankBalance;

        v.pollRecording = pollRecordingActive;
        if (pollRecordingActive) {
            const uint64_t nowMs = GetTickCount64();
            v.pollRemainingSec = (pollStopAtMs > nowMs)
                ? static_cast<uint32_t>((pollStopAtMs - nowMs + 999u) / 1000u)
                : 0u;
        }
        const bool anyVmFaulted = vehRegPns.isVmFaultLatched() || vehRegPnsDev.isVmFaultLatched();
        v.vehicleRegPnsReady      = target.coreMatched && target.vehicleDiagMatched &&
                                    target.vehicleRegMatched && target.scriptVmMatched &&
                                    probedLiveNatives && host.has_natives();
        v.vehicleRegPnsBusy       = vehRegPns.isBusy();
        v.vehicleRegPnsFaulted    = anyVmFaulted;
        v.vehicleRegPnsDevReady   = target.coreMatched && target.vehicleDiagMatched &&
                                    target.vehicleRegMatched && target.scriptVmMatched &&
                                    probedLiveNatives && host.has_natives();
        v.vehicleRegPnsDevBusy    = vehRegPnsDev.isBusy();
        v.vehicleRegPnsDevFaulted = anyVmFaulted;

        v.viseTracerAvailable   = false;  // Intentionally disabled by live-capture discipline (zero-lag mode)
        v.unlockTraceEnabled    = cfg.devMode && cfg.unlockTraceEnabled;
        v.vehicleDiagEnabled    = cfg.devMode && cfg.vehicleDiagEnabled;
        v.paynSprayTraceEnabled = cfg.devMode && cfg.paynSprayTraceEnabled;
        v.paynSprayObsReady     = target.unlockMatched && target.paynSprayObsMatched;
        v.paynSprayObsKeyLabel = (cfg.paynSprayObsKey > 0) ? hotkeyLabel(cfg.paynSprayObsKey) : "";
        v.paynSprayObsActive   = pnsObsActive;
        if (pnsObsActive) {
            const uint64_t nowMs = GetTickCount64();
            v.paynSprayObsElapsedS = (nowMs >= pnsObsStartMs)
                ? static_cast<uint32_t>((nowMs - pnsObsStartMs) / 1000u)
                : 0u;
            v.paynSprayObsEvents = static_cast<uint32_t>(g_pnsEventRing.totalCount());
        }
        {
            const pt::PhoneTraceStatus ptSt = pt::queryPhoneTraceStatus();
            const kuro::dnd::PhoneDndStatus dndSt = phoneDndCtrl.status();
            v.phoneTraceOptIn      = cfg.devMode && cfg.phoneTraceEnabled;
            v.phoneTraceActive     = ptSt.active && ptSt.traceHooksArmed && ptSt.windowEnabled && !ptSt.windowPaused;
            v.phoneDndArmed        = probedLiveNatives && phoneDndOps.isAvailable();
            v.phoneDndActive       = (dndSt.state == kuro::dnd::PhoneDndState::Active);
            v.phoneDndPending      = (dndSt.state == kuro::dnd::PhoneDndState::PendingDeactivate);
            v.phoneDndFaulted      = dndSt.faulted;
            v.phoneTraceCapturing  = ptSt.capturing;
            v.phoneTraceAutoGrab   = cfg.phoneAutoGrab;
            v.phoneDndEnabled      = cfg.phoneDnd && v.phoneDndArmed;
            v.phoneTraceRemSec     = ptSt.remainingSec;
            v.phoneTraceSitesOk    = ptSt.sitesOk;
            v.phoneTraceSitesTotal = ptSt.sitesTotal;
            v.phoneTraceSavedCount = ptSt.totalSaved;
            v.phoneDndBlockedCount = dndSt.activations;
            v.phoneTraceKeyLabel   = (cfg.phoneTraceKey > 0) ? hotkeyLabel(cfg.phoneTraceKey) : "";
            v.phoneTraceError      = ptSt.lastError;
            v.phoneDndError        = dndSt.lastError;

            const ct::CombatTraceStatus ctSt = ct::queryCombatTraceStatus();
            v.combatTraceOptIn      = cfg.devMode && cfg.combatTraceEnabled;
            v.combatTraceActive     = ctSt.active && ctSt.hooksArmed && !ctSt.teardownFaulted;
            v.combatTraceAutoGrab   = ctSt.autoGrab;
            v.combatTraceCapturing  = ctSt.capturing;
            v.combatTraceRemSec     = ctSt.remainingSec;
            v.combatTraceSitesOk    = ctSt.sitesOk;
            v.combatTraceSitesTotal = ctSt.sitesTotal;
            v.combatTraceSavedCount = ctSt.totalSaved;
            v.combatTraceAutoSaved  = ctSt.autoSaved;
            v.combatTraceKeyLabel   = (cfg.combatTraceKey > 0) ? hotkeyLabel(cfg.combatTraceKey) : "";
            v.combatTraceError      = ctSt.lastError;
        }
        return v;
    }

    kuro::RestrictedAreasView queryRestrictedAreasView(bool storyBlocked) override {
        const kuro::ra::RaStatus st = raEngine.status();
        kuro::RestrictedAreasView v{};
        v.enabled              = cfg.restrictedAreas.enabled;
        v.useWeapons           = cfg.restrictedAreas.useWeapons;
        v.attackAnyone         = cfg.restrictedAreas.attackAnyone;
        v.spareStoryCharacters = cfg.restrictedAreas.spareStoryCharacters;
        v.stealCars            = cfg.restrictedAreas.stealCars;
        v.installed            = st.installed;
        v.unavailable          = st.unavailable;
        v.active               = st.active && !storyBlocked;
        v.blockedByStory       = cfg.restrictedAreas.enabled && storyBlocked;
        v.inPlace              = st.inPlace;
        v.total                = st.total;
        v.lifts                = st.lifts;
        v.status               = v.blockedByStory ? "Blocked (Story Lock)" : st.summary;
        v.why                  = st.why;
        return v;
    }

    bool toggleRestrictedAreas(std::string& feedbackOut) override {
        const kuro::ra::RaStatus cur = raEngine.status();
        if (cur.unavailable) {
            feedbackOut = "Restricted Areas unavailable: " + cur.why;
            return false;
        }
        cfg.restrictedAreas.enabled = !cfg.restrictedAreas.enabled;
        const bool storyBlk = service ? service->isStoryBlocked() : true;
        raEngine.setConfig(cfg.restrictedAreas, storyBlk, /*allowNativeCalls=*/true);
        if (cfg.restrictedAreas.enabled && !storyBlk) {
            raEngine.tick(GetTickCount64(), false);
            const kuro::ra::RaStatus after = raEngine.status();
            if (after.unavailable) {
                cfg.restrictedAreas.enabled = false;
                raEngine.setConfig(cfg.restrictedAreas, storyBlk, /*allowNativeCalls=*/true);
                feedbackOut = "No Restricted Areas unavailable: " + after.why;
                host.log(VISE_LOG_WARN, "Kuro MDRenu [RA]: " + feedbackOut);
                return false;
            }
            feedbackOut = "No Restricted Areas ON (" + std::to_string(after.inPlace) + "/" +
                          std::to_string(after.total) + " checks lifted)";
        } else if (cfg.restrictedAreas.enabled) {
            feedbackOut = "No Restricted Areas ON (paused while Story Lock is active)";
        } else {
            const kuro::ra::RaStatus afterOff = raEngine.status();
            if (afterOff.unavailable) {
                feedbackOut = "No Restricted Areas OFF (" + afterOff.why + ")";
                host.log(VISE_LOG_WARN, "Kuro MDRenu [RA]: " + feedbackOut);
            } else {
                feedbackOut = "No Restricted Areas OFF (hooks removed)";
            }
        }
        host.log(VISE_LOG_INFO, "Kuro MDRenu [RA]: " + feedbackOut);
        return true;
    }

    bool toggleRestrictedUseWeapons(std::string& feedbackOut) override {
        cfg.restrictedAreas.useWeapons = !cfg.restrictedAreas.useWeapons;
        raEngine.setConfig(cfg.restrictedAreas, service ? service->isStoryBlocked() : true, /*allowNativeCalls=*/true);
        feedbackOut = cfg.restrictedAreas.useWeapons ? "Restricted Areas: Use Weapons ON" : "Restricted Areas: Use Weapons OFF";
        return true;
    }

    bool toggleRestrictedAttackAnyone(std::string& feedbackOut) override {
        cfg.restrictedAreas.attackAnyone = !cfg.restrictedAreas.attackAnyone;
        raEngine.setConfig(cfg.restrictedAreas, service ? service->isStoryBlocked() : true, /*allowNativeCalls=*/true);
        feedbackOut = cfg.restrictedAreas.attackAnyone ? "Restricted Areas: Attack Anyone ON" : "Restricted Areas: Attack Anyone OFF";
        return true;
    }

    bool toggleRestrictedSpareStory(std::string& feedbackOut) override {
        cfg.restrictedAreas.spareStoryCharacters = !cfg.restrictedAreas.spareStoryCharacters;
        raEngine.setConfig(cfg.restrictedAreas, service ? service->isStoryBlocked() : true, /*allowNativeCalls=*/true);
        feedbackOut = cfg.restrictedAreas.spareStoryCharacters
            ? "Restricted Areas: Spare Story Characters ON"
            : "Restricted Areas: Spare Story Characters OFF";
        return true;
    }

    bool toggleRestrictedStealCars(std::string& feedbackOut) override {
        cfg.restrictedAreas.stealCars = !cfg.restrictedAreas.stealCars;
        raEngine.setConfig(cfg.restrictedAreas, service ? service->isStoryBlocked() : true, /*allowNativeCalls=*/true);
        feedbackOut = cfg.restrictedAreas.stealCars ? "Restricted Areas: Steal Cars ON" : "Restricted Areas: Steal Cars OFF";
        return true;
    }

    kuro::SavedVehiclesView querySavedVehiclesView() override {
        kuro::SavedVehiclesView v{};
        v.loaded       = savedVehStore.isLoaded();
        v.writable     = savedVehStore.isWritable();
        v.slotCapacity = savedVehStore.slotCount();
        v.errorDetail  = savedVehStore.lastError();
        if (savedVehCtrl) {
            v.captureReady       = probedLiveNatives && host.has_natives() && savedVehCtrl->canCapture();
            v.spawnReady         = probedLiveNatives && host.has_natives() && savedVehCtrl->canSpawn();
            v.vmodsSupported     = savedVehCtrl->vmodsSupported();
            v.plateTextSupported = savedVehCtrl->plateTextSupported();
            v.spawnBusy          = savedVehCtrl->isBusy();
            v.inVehicle          = v.captureReady && savedVehCtrl->isPlayerInVehicle();
            if (v.inVehicle) {
                (void)savedVehCtrl->currentVehicleModelHash(v.currentVehicleModelHash);
            }
        }
        v.entries.reserve(savedVehStore.entries().size());
        for (const auto& e : savedVehStore.entries()) {
            kuro::SavedVehicleSummary s{};
            s.slotIndex  = e.slotIndex;
            s.name       = e.name;
            s.modelLabel = e.modelName.empty() ? kuro::saved_veh::formatModelHash64(e.modelHash) : e.modelName;
            s.plateText  = e.plateText;
            s.modelHash  = e.modelHash;
            s.slotCount  = static_cast<uint32_t>(e.slots.size());
            s.partCount  = static_cast<uint32_t>(e.parts.size());
            s.kitHash    = e.kit;
            v.entries.push_back(std::move(s));
        }
        return v;
    }

    bool beginSaveVehicleCapture(std::string& suggestedNameOut, std::string& feedbackOut) override {
        if (!savedVehCtrl) {
            suggestedNameOut.clear();
            feedbackOut = "Saved Vehicles unavailable";
            return false;
        }
        const bool ok = savedVehCtrl->beginCaptureForNamePrompt(suggestedNameOut, feedbackOut);
        host.log(ok ? VISE_LOG_INFO : VISE_LOG_WARN, "Kuro MDRenu [SavedVeh]: " + feedbackOut);
        if (!ok) showToast(feedbackOut, GetTickCount64(), 2600u);
        return ok;
    }

    bool commitSaveVehicleCapture(const std::string& chosenName,
                                  std::string& savedNameOut,
                                  std::string& feedbackOut) override {
        if (!savedVehCtrl) {
            savedNameOut.clear();
            feedbackOut = "Saved Vehicles unavailable";
            return false;
        }
        const bool ok = savedVehCtrl->commitPendingCaptureWithName(chosenName, savedNameOut, feedbackOut);
        host.log(ok ? VISE_LOG_INFO : VISE_LOG_WARN, "Kuro MDRenu [SavedVeh]: " + feedbackOut);
        showToast(feedbackOut, GetTickCount64(), 2600u);
        return ok;
    }

    void cancelSaveVehicleCapture() override {
        if (savedVehCtrl) savedVehCtrl->cancelPendingCapture();
    }

    bool renameSavedVehicle(const std::string& oldName,
                            const std::string& newName,
                            std::string& finalNameOut,
                            std::string& feedbackOut) override {
        if (!savedVehCtrl) {
            finalNameOut.clear();
            feedbackOut = "Saved Vehicles unavailable";
            return false;
        }
        const bool ok = savedVehCtrl->renameSavedVehicle(oldName, newName, finalNameOut, feedbackOut);
        host.log(ok ? VISE_LOG_INFO : VISE_LOG_WARN, "Kuro MDRenu [SavedVeh]: " + feedbackOut);
        showToast(feedbackOut, GetTickCount64(), 2600u);
        return ok;
    }

    bool saveCurrentVehicle(std::string& savedNameOut, std::string& feedbackOut) override {
        if (!savedVehCtrl) {
            feedbackOut = "Saved Vehicles unavailable";
            return false;
        }
        const bool ok = savedVehCtrl->saveCurrentVehicleAutoNamed(savedNameOut, feedbackOut);
        host.log(ok ? VISE_LOG_INFO : VISE_LOG_WARN, "Kuro MDRenu [SavedVeh]: " + feedbackOut);
        showToast(feedbackOut, GetTickCount64(), 2600u);
        return ok;
    }

    bool spawnSavedVehicle(const std::string& name, bool storyBlocked, std::string& feedbackOut) override {
        if (!savedVehCtrl) {
            feedbackOut = "Saved Vehicles unavailable";
            return false;
        }
        const uint64_t nowMs = GetTickCount64();
        const bool ok = savedVehCtrl->startSpawn(name, storyBlocked, nowMs, feedbackOut);
        host.log(ok ? VISE_LOG_INFO : VISE_LOG_WARN, "Kuro MDRenu [SavedVeh]: " + feedbackOut);
        showToast(feedbackOut, nowMs, 2600u);
        return ok;
    }

    bool applySavedVehicleToCurrent(const std::string& name, bool storyBlocked, std::string& feedbackOut) override {
        if (!savedVehCtrl) {
            feedbackOut = "Saved Vehicles unavailable";
            return false;
        }
        const uint64_t nowMs = GetTickCount64();
        const bool ok = savedVehCtrl->startApplyToCurrent(name, storyBlocked, nowMs, feedbackOut);
        host.log(ok ? VISE_LOG_INFO : VISE_LOG_WARN, "Kuro MDRenu [SavedVeh]: " + feedbackOut);
        showToast(feedbackOut, nowMs, 2600u);
        return ok;
    }

    bool overwriteSavedVehicle(const std::string& name, std::string& feedbackOut) override {
        if (!savedVehCtrl) {
            feedbackOut = "Saved Vehicles unavailable";
            return false;
        }
        const bool ok = savedVehCtrl->overwriteSavedVehicle(name, feedbackOut);
        host.log(ok ? VISE_LOG_INFO : VISE_LOG_WARN, "Kuro MDRenu [SavedVeh]: " + feedbackOut);
        showToast(feedbackOut, GetTickCount64(), 2600u);
        return ok;
    }

    bool deleteSavedVehicle(const std::string& name, std::string& feedbackOut) override {
        if (!savedVehCtrl) {
            feedbackOut = "Saved Vehicles unavailable";
            return false;
        }
        const bool ok = savedVehCtrl->deleteSavedVehicle(name, feedbackOut);
        host.log(ok ? VISE_LOG_INFO : VISE_LOG_WARN, "Kuro MDRenu [SavedVeh]: " + feedbackOut);
        showToast(feedbackOut, GetTickCount64(), 2600u);
        return ok;
    }

    bool addMoreSavedVehicleSlots(std::string& feedbackOut) override {
        if (!savedVehCtrl) {
            feedbackOut = "Saved Vehicles unavailable";
            return false;
        }
        const bool ok = savedVehCtrl->addMoreSlots(feedbackOut);
        host.log(ok ? VISE_LOG_INFO : VISE_LOG_WARN, "Kuro MDRenu [SavedVeh]: " + feedbackOut);
        showToast(feedbackOut, GetTickCount64(), 2600u);
        return ok;
    }

    bool unlockBankAccount(std::string& feedbackOut) override {
        bankSeedTracker.reset();
        const kuro::BankUnlockReport rep = unlockBackend.unlockBankAccountStep(cfg.unlocks.markPersist, bankSeedTracker);
        feedbackOut = rep.detail;
        host.log(rep.ok ? VISE_LOG_INFO : VISE_LOG_WARN, "Kuro MDRenu [Bank]: " + rep.detail);
        const uint64_t nowMs = GetTickCount64();
        if (rep.ok && rep.pendingFollowUp) {
            bankSeedPending    = true;
            bankSeedDeadlineMs = nowMs + 4000u;
            bankSeedNextPollMs = nowMs + 150u;
            showToast("Seeding bank account...", nowMs, 2000u);
        } else {
            bankSeedPending = false;
            bankSeedTracker.reset();
            if (rep.ok) {
                showToast(rep.alreadyReady ? "Bank already active" : "Bank account unlocked", nowMs, 2200u);
            }
        }
        return rep.ok;
    }

    bool stopUnlockPollCapture(bool writeReport, std::string& feedbackOut) {
        const uint64_t nowMs = GetTickCount64();
        const uint64_t durationMs = (nowMs >= pollStartMs) ? (nowMs - pollStartMs) : 0u;
        g_pollHookState.recording.store(false, std::memory_order_release);
        pollRecordingActive = false;
        pollStopAtMs        = 0u;

        // Safe ordered teardown: restore original 6B target bytes FIRST, drain, then free trampoline.
        const cf::DetourTeardownResult td = unlockPollDetour.uninstallSafe(
            g_pollHookState.shuttingDown,
            g_pollHookState.inFlight,
            &g_pollHookState.origUnlockIsUnlocked,
            250u,
            2u);
        if (td.wasInstalled && (!td.targetRestored || !td.drained || !td.trampolineFreed)) {
            unlockPollDetour.retainTrampolineForSafety();
            (void)pinSelfModule();
            host.log(VISE_LOG_WARN, "Kuro MDRenu [Poll]: teardown drain incomplete; retained trampoline safely");
        } else {
            g_pollHookState.shuttingDown.store(false, std::memory_order_release);
        }

        if (!writeReport) return true;

        uint32_t overflowCount = 0u;
        std::vector<kuro::UnlockPollEntry> entries = g_pollTable.snapshot(overflowCount);
        for (auto& e : entries) {
            uint8_t flags = 0u;
            if (unlockBackend.lookupUnlockFlags(e.id, flags)) {
                e.mgrFlags    = flags;
                e.hasMgrFlags = true;
            }
        }

        SYSTEMTIME st{};
        GetLocalTime(&st);
        wchar_t fname[96]{};
        std::swprintf(fname, std::size(fname),
                      L"KuroUnlockPolls_%04u%02u%02u_%02u%02u%02u.txt",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        const std::wstring outPath = pluginDir + L"\\" + fname;
        std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
        if (!out) {
            feedbackOut = "Poll capture stopped, but failed to write KuroUnlockPolls_*.txt";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [Poll]: " + feedbackOut);
            return false;
        }
        const std::string body = kuro::formatUnlockPollReport(std::move(entries), overflowCount, durationMs);
        out.write(body.data(), static_cast<std::streamsize>(body.size()));
        out.close();

        char narrowName[96]{};
        std::snprintf(narrowName, sizeof(narrowName),
                      "KuroUnlockPolls_%04u%02u%02u_%02u%02u%02u.txt",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        feedbackOut = std::string("Saved unlock polls (") + narrowName + ")";
        host.log(VISE_LOG_INFO, "Kuro MDRenu [Poll]: " + feedbackOut);
        showToast("Unlock polls saved", nowMs, 2200u);
        return true;
    }

    bool toggleUnlockPollRecord(std::string& feedbackOut) override {
        const uint64_t nowMs = GetTickCount64();
        if (!cfg.devMode || !cfg.unlockTraceEnabled) {
            feedbackOut = "Enable DevMode = true and unlockTraceEnabled = true under [General] in KuroMDRenu.ini";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [Poll]: refused - " + feedbackOut);
            showToast("Unlock polls refused (INI disabled)", nowMs, 2400u);
            return false;
        }
        if (pollRecordingActive) {
            return stopUnlockPollCapture(/*writeReport=*/true, feedbackOut);
        }
        if (!target.unlockPollMatched) {
            feedbackOut = target.unlockPollHookedByHost
                ? "Poll observer refused: 0x01500390 is occupied by a host/VISE hook (core unlocks unaffected)"
                : ("Unlock poll observer unavailable: " + target.unlockPollDetail);
            host.log(VISE_LOG_WARN, "Kuro MDRenu [Poll]: " + feedbackOut);
            showToast(target.unlockPollHookedByHost ? "Unlock poll site occupied by VISE" : "Unlock poll observer unavailable",
                      nowMs, 2600u);
            return false;
        }
        if (unlockPollDetour.installed() || unlockPollDetour.hasAllocatedTrampoline()) {
            feedbackOut = "Previous poll observer trampoline still retained; restart game to record again";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [Poll]: " + feedbackOut);
            showToast("Restart required for unlock polls", nowMs, 2400u);
            return false;
        }
        const uintptr_t pollTargetVa = target.unlockPollVa(mm::kRvaUnlockIsUnlocked);
        {
            std::array<uint8_t, 16> liveEntry{};
            if (!readBytesSafe(pollTargetVa, liveEntry.data(), liveEntry.size())) {
                feedbackOut = "Poll observer failed closed: 0x01500390 unreadable";
                host.log(VISE_LOG_WARN, "Kuro MDRenu [Poll]: " + feedbackOut);
                showToast("Unlock poll observer failed", nowMs, 2400u);
                return false;
            }
            if (mm::isEntryJumpBytes(liveEntry)) {
                feedbackOut = "Poll observer refused: 0x01500390 is occupied by a host/VISE hook (core unlocks unaffected)";
                host.log(VISE_LOG_WARN, "Kuro MDRenu [Poll]: " + feedbackOut);
                showToast("Unlock poll site occupied by VISE", nowMs, 2600u);
                return false;
            }
        }
        g_pollTable.clear();
        g_pollHookState.shuttingDown.store(false, std::memory_order_release);
        g_pollHookState.origUnlockIsUnlocked.store(nullptr, std::memory_order_release);

        std::string err;
        const bool ok = unlockPollDetour.install(
            reinterpret_cast<void*>(pollTargetVa),
            reinterpret_cast<void*>(&detourUnlockIsUnlocked),
            mm::kBytesUnlockIsUnlocked,
            mm::kUnlockIsUnlockedNearPatchLen,
            mm::kUnlockIsUnlockedNearPatchLen,
            &g_pollHookState.origUnlockIsUnlocked,
            &err,
            /*forceAbsFallback=*/false,
            /*nearRelayOnly=*/true);
        if (!ok) {
            feedbackOut = "Poll observer failed closed (" + (err.empty() ? std::string("near-relay unavailable") : err) + ")";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [Poll]: " + feedbackOut);
            showToast("Unlock poll observer failed", nowMs, 2400u);
            return false;
        }

        pollStartMs         = nowMs;
        pollStopAtMs        = nowMs + 15000u;
        pollRecordingActive = true;
        g_pollHookState.recording.store(true, std::memory_order_release);
        feedbackOut = "Recording UNLOCK_IS_UNLOCKED polls for 15s (open map / approach workshop)";
        host.log(VISE_LOG_INFO, "Kuro MDRenu [Poll]: " + feedbackOut);
        showToast("Recording polls (15s)", nowMs, 2000u);
        return true;
    }

    bool unlockWorkshops(std::string& feedbackOut) override {
        const kuro::UnlockApplyReport rep = unlockBackend.applyUnlocks(cfg.unlocks);
        feedbackOut = rep.detail;
        host.log(rep.ok ? VISE_LOG_INFO : VISE_LOG_WARN, "Kuro MDRenu [Unlocks]: " + rep.detail);
        if (rep.ok) {
            showToast("Workshops unlocked", GetTickCount64(), 2200u);
        }
        return rep.ok;
    }

    bool dumpUnlockSnapshot(std::string& feedbackOut) override {
        if (!cfg.devMode || !cfg.unlockTraceEnabled) {
            feedbackOut = "Enable DevMode = true and unlockTraceEnabled = true under [General] in KuroMDRenu.ini";
            return false;
        }
        std::vector<kuro::UnlockSnapshotEntry> entries;
        uint32_t bucketCap = 0u;
        uint32_t entryCnt  = 0u;
        uint8_t  mgrState  = 0u;
        std::string detail;
        if (!unlockBackend.captureSnapshot(entries, bucketCap, entryCnt, mgrState, detail)) {
            feedbackOut = "Snapshot failed: " + detail;
            host.log(VISE_LOG_WARN, "Kuro MDRenu [Unlocks]: " + feedbackOut);
            return false;
        }
        SYSTEMTIME st{};
        GetLocalTime(&st);
        wchar_t fname[96]{};
        std::swprintf(fname, std::size(fname),
                      L"KuroUnlockSnapshot_%04u%02u%02u_%02u%02u%02u.txt",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        const std::wstring outPath = pluginDir + L"\\" + fname;
        std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
        if (!out) {
            feedbackOut = "Snapshot write failed (could not open file next to INI)";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [Unlocks]: " + feedbackOut);
            return false;
        }
        const std::string body = kuro::formatUnlockSnapshot(entries, bucketCap, entryCnt, mgrState);
        out.write(body.data(), static_cast<std::streamsize>(body.size()));
        out.close();

        char narrowName[96]{};
        std::snprintf(narrowName, sizeof(narrowName),
                      "KuroUnlockSnapshot_%04u%02u%02u_%02u%02u%02u.txt",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);

        // Also dump the read-only local player inventory tree alongside the unlock snapshot.
        std::vector<kuro::InventorySnapshotNode> invNodes;
        std::string invDetail;
        std::string invSummary = " | inv: skipped";
        if (unlockBackend.captureInventorySnapshot(invNodes, invDetail)) {
            wchar_t invFname[96]{};
            std::swprintf(invFname, std::size(invFname),
                          L"KuroInventorySnapshot_%04u%02u%02u_%02u%02u%02u.txt",
                          st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
            const std::wstring invOutPath = pluginDir + L"\\" + invFname;
            std::ofstream invOut(invOutPath, std::ios::binary | std::ios::trunc);
            if (invOut) {
                const std::string invBody = kuro::formatInventorySnapshot(invNodes);
                invOut.write(invBody.data(), static_cast<std::streamsize>(invBody.size()));
                invOut.close();
                invSummary = " + " + std::to_string(invNodes.size()) + " inv items";
            }
        } else if (!invDetail.empty()) {
            invSummary = " | inv: " + invDetail;
        }

        // Also capture read-only Bank pathset + Shop/Service diagnostics alongside the snapshots.
        std::string diagBody;
        std::string diagDetail;
        std::string diagSummary;
        if (unlockBackend.captureRuntimeDiagnostics(diagBody, diagDetail) && !diagBody.empty()) {
            wchar_t diagFname[96]{};
            std::swprintf(diagFname, std::size(diagFname),
                          L"KuroDiagnostics_%04u%02u%02u_%02u%02u%02u.txt",
                          st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
            const std::wstring diagOutPath = pluginDir + L"\\" + diagFname;
            std::ofstream diagOut(diagOutPath, std::ios::binary | std::ios::trunc);
            if (diagOut) {
                diagOut.write(diagBody.data(), static_cast<std::streamsize>(diagBody.size()));
                diagOut.close();
                diagSummary = " + diag";
            }
        }

        feedbackOut = "Saved " + std::to_string(entries.size()) + " unlocks" + invSummary + diagSummary + " (" + narrowName + ")";
        host.log(VISE_LOG_INFO, "Kuro MDRenu [Unlocks]: " + feedbackOut);
        showToast("Snapshots saved", GetTickCount64(), 2000u);
        return true;
    }

    kuro::VehicleInfoSnapshot captureVehicleDiagSnapNow() {
        kuro::StoryState story{};
        if (game) {
            (void)game->readStory(story);
        }
        std::vector<kuro::InventorySnapshotNode> invNodes;
        bool invTruncated = false;
        std::string invDetail;
        const bool invLoaded = unlockBackend.captureInventorySnapshotEx(invNodes, invTruncated, invDetail);
        const bool storyLock = service ? service->storyLock() : true;
        return vehDiag.capture(target, storyLock, story, invNodes, invLoaded, invTruncated);
    }

    static bool handleInList(const std::vector<kuro::EntityHandle16>& list,
                             const kuro::EntityHandle16& h) noexcept {
        if (!h.valid()) return false;
        for (const auto& e : list) {
            if (e.lo == h.lo && e.hi == h.hi) return true;
        }
        return false;
    }

    static void recordHandleOnce(std::vector<kuro::EntityHandle16>& list,
                                 const kuro::EntityHandle16& h) {
        if (!h.valid() || handleInList(list, h)) return;
        list.push_back(h);
    }

    void finalizeGamePnsRegReport(bool ok, const std::string& rawFb, uint64_t nowMs, std::string& feedbackOut) {
        if (kuro::shouldWriteGamePnsRegReport(cfg.devMode, vehRegPns.session().hasBeforeSnap)) {
            if (!vehRegPns.session().hasAfterSnap) {
                vehRegPns.attachAfterSnapshot(captureVehicleDiagSnapNow());
            }
            std::string filename;
            if (kuro::writeGamePnsRegFile(std::filesystem::path(pluginDir), cfg.devMode, vehRegPns.session(), filename)) {
                feedbackOut = rawFb + " (" + filename + ")";
            } else {
                feedbackOut = rawFb + " (report write failed)";
            }
        } else {
            feedbackOut = rawFb;
        }
        host.log(ok ? VISE_LOG_INFO : VISE_LOG_WARN, "Kuro MDRenu [RegisterCar]: " + feedbackOut);
        showToast(ok ? "Car registered" : kuro::shortRegRefusalToast(rawFb, true),
                  nowMs, ok ? 2400u : 5000u);
    }

    void finalizeGamePnsDevRegReport(bool ok, const std::string& rawFb, uint64_t nowMs, std::string& feedbackOut) {
        if (kuro::shouldWriteGamePnsRegReport(cfg.devMode, vehRegPnsDev.session().hasBeforeSnap)) {
            if (!vehRegPnsDev.session().hasAfterSnap) {
                vehRegPnsDev.attachAfterSnapshot(captureVehicleDiagSnapNow());
            }
            std::string filename;
            if (kuro::pns_dev::writeDevRegFile(std::filesystem::path(pluginDir), cfg.devMode, vehRegPnsDev.session(), filename)) {
                feedbackOut = rawFb + " (" + filename + ")";
            } else {
                feedbackOut = rawFb + " (report write failed)";
            }
        } else {
            feedbackOut = rawFb;
        }
        host.log(ok ? VISE_LOG_INFO : VISE_LOG_WARN, "Kuro MDRenu [RegisterHighEndCar]: " + feedbackOut);
        showToast(ok ? "High-end car registered" : kuro::shortRegRefusalToast(rawFb, true),
                  nowMs, ok ? 2400u : 5000u);
    }

    bool dumpVehicleInfo(std::string& feedbackOut) override {
        if (!cfg.devMode || !cfg.vehicleDiagEnabled) {
            feedbackOut = "Enable DevMode = true and vehicleDiagEnabled = true under [General] in KuroMDRenu.ini";
            return false;
        }
        const kuro::VehicleInfoSnapshot snap = captureVehicleDiagSnapNow();
        std::string filename;
        if (!kuro::writeVehicleInfoFile(std::filesystem::path(pluginDir), snap, filename)) {
            feedbackOut = "Vehicle dump failed (could not write file next to INI)";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [VehicleDiag]: " + feedbackOut);
            return false;
        }

        char summary[256]{};
        if (snap.targetVeh.valid()) {
            std::snprintf(summary, sizeof(summary),
                          "Saved %s (src=%s owned=%s stolen=%s stored=%u invVeh=%zu)",
                          filename.c_str(),
                          snap.targetSource.c_str(),
                          snap.structs.hasCVeh ? (snap.structs.ownedByPlayer() ? "1" : "0") : "?",
                          snap.hasIsStolen ? (snap.isStolen ? "1" : "0") : "?",
                          snap.storedRegistryCount,
                          snap.vehicleStorageNodes.size());
        } else {
            std::snprintf(summary, sizeof(summary),
                          "Saved %s (no vehicle nearby; stored=%u invVeh=%zu)",
                          filename.c_str(),
                          snap.storedRegistryCount,
                          snap.vehicleStorageNodes.size());
        }
        feedbackOut = summary;
        host.log(VISE_LOG_INFO, "Kuro MDRenu [VehicleDiag]: " + feedbackOut);
        showToast("Vehicle info saved", GetTickCount64(), 2000u);
        return true;
    }

    bool registerCurrentVehiclePns(std::string& feedbackOut) override {
        const uint64_t nowMs = GetTickCount64();
        if (service && service->isStoryBlocked()) {
            feedbackOut = "Story Lock blocked Register Current Car: mission/cutscene active or state unknown";
            showToast(kuro::shortRegRefusalToast(feedbackOut, true), nowMs, 5000u);
            return false;
        }
        if (vehRegPns.isVmFaultLatched() || vehRegPnsDev.isVmFaultLatched()) {
            feedbackOut = "Script VM path is latched OFF after a prior fault — do NOT save; restart game";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [RegisterCar]: " + feedbackOut);
            showToast(kuro::shortRegRefusalToast(feedbackOut, true), nowMs, 5000u);
            return false;
        }
        if (vehRegPns.isBusy() || vehRegPnsDev.isBusy()) {
            feedbackOut = "Vehicle registration already in progress";
            showToast(kuro::shortRegRefusalToast(feedbackOut, true), nowMs, 5000u);
            return false;
        }
        const kuro::VehicleInfoSnapshot beforeSnap = captureVehicleDiagSnapNow();
        const bool touchedByOther = handleInList(gamePnsDevTouchedVehs, beforeSnap.currentVeh);
        std::string rawFb;
        const bool accepted = vehRegPns.beginRegistration(
            target, beforeSnap, nullptr, vehRegPnsDev.isBusy(), touchedByOther, nowMs, rawFb);
        const auto& sess = vehRegPns.session();
        if (vehRegPns.isBusy() || sess.vmCallAttempted || sess.trackerRemoveCalled ||
            sess.trackerDecorCleared || sess.hotwireCleared) {
            recordHandleOnce(gamePnsTouchedVehs, beforeSnap.currentVeh);
        }
        if (!vehRegPns.isBusy()) {
            finalizeGamePnsRegReport(accepted, rawFb, nowMs, feedbackOut);
            return accepted;
        }
        feedbackOut = rawFb;
        host.log(VISE_LOG_INFO, "Kuro MDRenu [RegisterCar]: " + feedbackOut);
        showToast("Registering car...", nowMs, 2000u);
        return true;
    }

    bool registerCurrentVehiclePnsDev(std::string& feedbackOut) override {
        const uint64_t nowMs = GetTickCount64();
        if (service && service->isStoryBlocked()) {
            feedbackOut = "Story Lock blocked Register High-End Car: mission/cutscene active or state unknown";
            showToast(kuro::shortRegRefusalToast(feedbackOut, true), nowMs, 5000u);
            return false;
        }
        if (vehRegPns.isVmFaultLatched() || vehRegPnsDev.isVmFaultLatched()) {
            feedbackOut = "Script VM path is latched OFF after a prior fault — do NOT save; restart game";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [RegisterHighEndCar]: " + feedbackOut);
            showToast(kuro::shortRegRefusalToast(feedbackOut, true), nowMs, 5000u);
            return false;
        }
        if (vehRegPns.isBusy() || vehRegPnsDev.isBusy()) {
            feedbackOut = "Vehicle registration already in progress";
            showToast(kuro::shortRegRefusalToast(feedbackOut, true), nowMs, 5000u);
            return false;
        }
        const kuro::VehicleInfoSnapshot beforeSnap = captureVehicleDiagSnapNow();
        const bool touchedByOther = handleInList(gamePnsTouchedVehs, beforeSnap.currentVeh);
        std::string rawFb;
        const bool accepted = vehRegPnsDev.beginRegistration(
            target, beforeSnap, nullptr, vehRegPns.isBusy(), touchedByOther, nowMs, rawFb);
        const auto& sess = vehRegPnsDev.session();
        if (vehRegPnsDev.isBusy() || sess.vmCallAttempted || sess.trackerRemoveCalled ||
            sess.trackerDecorCleared || sess.hotwireCleared) {
            recordHandleOnce(gamePnsDevTouchedVehs, beforeSnap.currentVeh);
        }
        if (!vehRegPnsDev.isBusy()) {
            finalizeGamePnsDevRegReport(accepted, rawFb, nowMs, feedbackOut);
            return accepted;
        }
        feedbackOut = rawFb;
        host.log(VISE_LOG_INFO, "Kuro MDRenu [RegisterHighEndCar]: " + feedbackOut);
        showToast("Registering high-end car...", nowMs, 2000u);
        return true;
    }

    void teardownPnsHooks() noexcept {
        g_pnsHookState.shuttingDown.store(true, std::memory_order_release);

        // Two-phase detour teardown: restore target bytes FIRST, drain inFlight, free trampolines only if clean.
        const bool anyActive = hasAnyPnsTrampoline();
        bool allRestored = true;
        if (pnsAddOpDetour.installed())          allRestored = pnsAddOpDetour.restoreTargetBytes() && allRestored;
        if (pnsRemoveWorkDetour.installed())     allRestored = pnsRemoveWorkDetour.restoreTargetBytes() && allRestored;
        if (pnsTreeAddEntryDetour.installed())   allRestored = pnsTreeAddEntryDetour.restoreTargetBytes() && allRestored;
        if (pnsTreeAddRecurseDetour.installed()) allRestored = pnsTreeAddRecurseDetour.restoreTargetBytes() && allRestored;
        if (pnsTreeAddValDetour.installed())     allRestored = pnsTreeAddValDetour.restoreTargetBytes() && allRestored;

        bool drained = true;
        if (anyActive || g_pnsHookState.inFlight.load(std::memory_order_acquire) != 0u) {
            drained = cf::drainInFlight(g_pnsHookState.inFlight, 250u, 2u) &&
                      (g_pnsHookState.inFlight.load(std::memory_order_acquire) == 0u);
        }

        bool allFreed = true;
        if (allRestored && drained) {
            if (pnsAddOpDetour.hasAllocatedTrampoline()) {
                allFreed = pnsAddOpDetour.releaseTrampoline(&g_pnsHookState.origInvAddOpInit, &g_pnsHookState.inFlight) && allFreed;
            }
            if (pnsRemoveWorkDetour.hasAllocatedTrampoline()) {
                allFreed = pnsRemoveWorkDetour.releaseTrampoline(&g_pnsHookState.origInvRemoveWork, &g_pnsHookState.inFlight) && allFreed;
            }
            if (pnsTreeAddEntryDetour.hasAllocatedTrampoline()) {
                allFreed = pnsTreeAddEntryDetour.releaseTrampoline(&g_pnsHookState.origTreeAddEntry, &g_pnsHookState.inFlight) && allFreed;
            }
            if (pnsTreeAddRecurseDetour.hasAllocatedTrampoline()) {
                allFreed = pnsTreeAddRecurseDetour.releaseTrampoline(&g_pnsHookState.origTreeAddRecurse, &g_pnsHookState.inFlight) && allFreed;
            }
            if (pnsTreeAddValDetour.hasAllocatedTrampoline()) {
                allFreed = pnsTreeAddValDetour.releaseTrampoline(&g_pnsHookState.origTreeAddValidate, &g_pnsHookState.inFlight) && allFreed;
            }
        } else {
            allFreed = false;
        }

        if (anyActive && (!allRestored || !drained || !allFreed)) {
            pnsAddOpDetour.retainTrampolineForSafety();
            pnsRemoveWorkDetour.retainTrampolineForSafety();
            pnsTreeAddEntryDetour.retainTrampolineForSafety();
            pnsTreeAddRecurseDetour.retainTrampolineForSafety();
            pnsTreeAddValDetour.retainTrampolineForSafety();
            (void)pinSelfModule();
            host.log(VISE_LOG_WARN, "Kuro MDRenu [PaynSprayObs]: observer teardown drain incomplete; retained trampolines safely");
        } else {
            g_pnsHookState.shuttingDown.store(false, std::memory_order_release);
        }
        pnsHooksArmed     = false;
        pnsHooksInstalled = 0u;
    }

    bool stopPaynSprayObserver(bool writeReport, bool teardownHooks, std::string& feedbackOut) {
        const uint64_t nowMs = GetTickCount64();
        g_pnsHookState.recording.store(false, std::memory_order_seq_cst);
        const bool recDrained = cf::drainInFlight(g_pnsHookState.recordingInFlight, 150u, 1u) &&
                                (g_pnsHookState.recordingInFlight.load(std::memory_order_acquire) == 0u);
        if (!recDrained) {
            host.log(VISE_LOG_WARN,
                     "Kuro MDRenu [PaynSprayObs]: recordingInFlight did not drain within 150ms; marking capture incomplete");
        }

        const bool wasActive     = pnsObsActive;
        const uint64_t startedMs = pnsObsStartMs;
        const uint32_t hooksCnt  = pnsHooksInstalled;
        const bool hadBefore     = pnsHasBeforeSnap;
        const kuro::VehicleInfoSnapshot beforeCopy = pnsBeforeSnap;

        pnsObsActive     = false;
        pnsHasBeforeSnap = false;

        if (teardownHooks) {
            teardownPnsHooks();
        }

        if (!writeReport || !wasActive) {
            return true;
        }

        kuro::PaynSprayCaptureReport rep{};
        rep.startedAtMs         = startedMs;
        rep.stoppedAtMs         = nowMs;
        rep.hostAbiMajor        = rawHost ? rawHost->abi_major : 1u;
        rep.hostAbiMinor        = rawHost ? rawHost->abi_minor : 1u;
        rep.hooksInstalled      = hooksCnt;
        rep.hooksTotal          = 5u;
        rep.viseTracerAvailable = false;
        rep.drainIncomplete     = !recDrained;
        rep.events              = g_pnsEventRing.snapshot(rep.droppedEvents);
        if (g_pnsHookState.defSampleReady.load(std::memory_order_acquire)) {
            rep.defSample = g_pnsHookState.defSample;
        }
        rep.hasBeforeSnap       = hadBefore;
        rep.beforeSnap          = beforeCopy;
        rep.hasAfterSnap        = true;
        rep.afterSnap           = captureVehicleDiagSnapNow();

        std::string txtName;
        if (!kuro::writePaynSprayReportFile(std::filesystem::path(pluginDir), rep, txtName)) {
            feedbackOut = "Pay 'n' Spray observer stopped, but failed to write KuroPaynSprayTrace_*.txt";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [PaynSprayObs]: " + feedbackOut);
            return false;
        }

        char msg[256]{};
        std::snprintf(msg, sizeof(msg),
                      "Saved %s (%zu ev, %llu drop, defSample=%u%s)",
                      txtName.c_str(),
                      rep.events.size(),
                      static_cast<unsigned long long>(rep.droppedEvents),
                      rep.defSample.valid ? 1u : 0u,
                      rep.drainIncomplete ? ", INCOMPLETE DRAIN" : "");
        feedbackOut = msg;
        host.log(rep.drainIncomplete ? VISE_LOG_WARN : VISE_LOG_INFO, "Kuro MDRenu [PaynSprayObs]: " + feedbackOut);
        showToast(rep.drainIncomplete ? "Pay 'n' Spray trace saved (incomplete)" : "Pay 'n' Spray trace saved", nowMs, 2400u);
        return true;
    }

    bool togglePaynSprayObserver(std::string& feedbackOut) override {
        if (!cfg.devMode || !cfg.paynSprayTraceEnabled) {
            feedbackOut = "Enable DevMode = true and paynSprayTraceEnabled = true under [General] in KuroMDRenu.ini";
            return false;
        }
        if (pnsObsActive) {
            return stopPaynSprayObserver(/*writeReport=*/true, /*teardownHooks=*/false, feedbackOut);
        }

        // Install the 5 ultra-cold mutation hooks ONCE on first arm; Start/Stop only flips atomic recording (zero churn).
        if (!pnsHooksArmed) {
            if (hasAnyPnsTrampoline()) {
                feedbackOut = "Previous Pay 'n' Spray observer trampolines retained; restart game to record again";
                return false;
            }
            g_pnsHookState.shuttingDown.store(false, std::memory_order_release);
            g_pnsHookState.recording.store(false, std::memory_order_release);
            g_pnsHookState.imageBase.store(target.coreMatched ? target.imageBase : 0u, std::memory_order_release);
            g_pnsHookState.origInvAddOpInit.store(nullptr, std::memory_order_release);
            g_pnsHookState.origInvRemoveWork.store(nullptr, std::memory_order_release);
            g_pnsHookState.origTreeAddEntry.store(nullptr, std::memory_order_release);
            g_pnsHookState.origTreeAddRecurse.store(nullptr, std::memory_order_release);
            g_pnsHookState.origTreeAddValidate.store(nullptr, std::memory_order_release);

            pnsHooksInstalled = 0u;
            std::string firstErr;
            if (target.unlockMatched && target.paynSprayObsMatched) {
                std::string err;
                if (pnsTreeAddEntryDetour.install(
                        reinterpret_cast<void*>(target.paynSprayObsVa(mm::kRvaTreeAddEntry)),
                        reinterpret_cast<void*>(&detourPnsTreeAddEntry),
                        mm::kBytesTreeAddEntry,
                        mm::kTreeAddEntryNearPatchLen,
                        mm::kTreeAddEntryNearPatchLen,
                        &g_pnsHookState.origTreeAddEntry, &err, false, true)) {
                    ++pnsHooksInstalled;
                } else if (firstErr.empty()) {
                    firstErr = "TreeAddEntry: " + err;
                }
                if (pnsTreeAddRecurseDetour.install(
                        reinterpret_cast<void*>(target.paynSprayObsVa(mm::kRvaTreeAddRecurse)),
                        reinterpret_cast<void*>(&detourPnsTreeAddRecurse),
                        mm::kBytesTreeAddRecurse,
                        mm::kTreeAddRecurseNearPatchLen,
                        mm::kTreeAddRecurseNearPatchLen,
                        &g_pnsHookState.origTreeAddRecurse, &err, false, true)) {
                    ++pnsHooksInstalled;
                } else if (firstErr.empty()) {
                    firstErr = "TreeAddRecurse: " + err;
                }
                if (pnsTreeAddValDetour.install(
                        reinterpret_cast<void*>(target.paynSprayObsVa(mm::kRvaTreeAddValidate)),
                        reinterpret_cast<void*>(&detourPnsTreeAddValidate),
                        mm::kBytesTreeAddValidate,
                        mm::kTreeAddValNearPatchLen,
                        mm::kTreeAddValNearPatchLen,
                        &g_pnsHookState.origTreeAddValidate, &err, false, true)) {
                    ++pnsHooksInstalled;
                } else if (firstErr.empty()) {
                    firstErr = "TreeAddValidate: " + err;
                }
                if (pnsRemoveWorkDetour.install(
                        reinterpret_cast<void*>(target.paynSprayObsVa(mm::kRvaInvRemoveWorker)),
                        reinterpret_cast<void*>(&detourPnsInvRemoveWork),
                        mm::kBytesInvRemoveWorker,
                        mm::kInvRemoveWorkNearPatchLen,
                        mm::kInvRemoveWorkNearPatchLen,
                        &g_pnsHookState.origInvRemoveWork, &err, false, true)) {
                    ++pnsHooksInstalled;
                } else if (firstErr.empty()) {
                    firstErr = "InvRemoveWorker: " + err;
                }
                if (pnsAddOpDetour.install(
                        reinterpret_cast<void*>(target.unlockVa(mm::kRvaInvAddItemOpInit)),
                        reinterpret_cast<void*>(&detourPnsInvAddOpInit),
                        mm::kBytesInvAddItemOpInit,
                        mm::kInvAddOpInitNearPatchLen,
                        mm::kInvAddOpInitNearPatchLen,
                        &g_pnsHookState.origInvAddOpInit, &err, false, true)) {
                    ++pnsHooksInstalled;
                } else if (firstErr.empty()) {
                    firstErr = "InvAddOpInit: " + err;
                }
            } else {
                firstErr = "1.0.2.1 anchors mismatched";
            }

            // Fail closed on any partial hook installation: roll back all hooks so we never produce misleading absence claims.
            if (pnsHooksInstalled != 5u) {
                const uint32_t installedBeforeRollback = pnsHooksInstalled;
                if (installedBeforeRollback > 0u || hasAnyPnsTrampoline()) {
                    teardownPnsHooks();
                } else {
                    pnsHooksArmed     = false;
                    pnsHooksInstalled = 0u;
                }
                char failBuf[256]{};
                std::snprintf(failBuf, sizeof(failBuf),
                              "Pay 'n' Spray observer failed closed (%u/5 surgical hooks installed; rolled back: %s)",
                              installedBeforeRollback,
                              firstErr.empty() ? "unknown error" : firstErr.c_str());
                feedbackOut = failBuf;
                host.log(VISE_LOG_WARN, "Kuro MDRenu [PaynSprayObs]: " + feedbackOut);
                showToast("Pay 'n' Spray obs failed closed", GetTickCount64(), 2600u);
                return false;
            }
            pnsHooksArmed = true;
        }

        // Reset ring and 1-shot vehicle def sample only once zero recording callbacks remain in flight.
        if (!cf::drainInFlight(g_pnsHookState.recordingInFlight, 50u, 1u) ||
            g_pnsHookState.recordingInFlight.load(std::memory_order_acquire) != 0u) {
            feedbackOut = "Pay 'n' Spray observer busy draining previous capture; try again";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [PaynSprayObs]: " + feedbackOut);
            showToast("Pay 'n' Spray obs busy", GetTickCount64(), 2200u);
            return false;
        }
        g_pnsEventRing.clear();
        g_pnsHookState.defSampleReady.store(false, std::memory_order_release);
        g_pnsHookState.defSample = {};
        g_pnsHookState.defSampleClaimed.store(false, std::memory_order_release);

        pnsBeforeSnap    = captureVehicleDiagSnapNow();
        pnsHasBeforeSnap = true;
        pnsObsStartMs    = GetTickCount64();
        pnsObsActive     = true;
        g_pnsHookState.recording.store(true, std::memory_order_seq_cst);

        const std::string keyLbl = (cfg.paynSprayObsKey > 0) ? hotkeyLabel(cfg.paynSprayObsKey) : "menu";
        char msg[240]{};
        std::snprintf(msg, sizeof(msg),
                      "Pay 'n' Spray observer ON (%u/5 surgical hooks, 65k ring, tracer OFF); press %s to Stop & Dump",
                      pnsHooksInstalled,
                      keyLbl.c_str());
        feedbackOut = msg;
        host.log(VISE_LOG_INFO, "Kuro MDRenu [PaynSprayObs]: " + feedbackOut);
        showToast("Pay 'n' Spray obs ON (" + keyLbl + " stop)", pnsObsStartMs, 2400u);
        return true;
    }

    bool triggerPhoneTraceGrab(std::string& feedbackOut) override {
        const uint64_t nowMs = GetTickCount64();
        if (!cfg.devMode || !cfg.phoneTraceEnabled) {
            feedbackOut = "Enable DevMode = true and phoneTraceEnabled = true under [General] in KuroMDRenu.ini and restart";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [PhoneTrace]: grab refused (INI disabled)");
            showToast("Phone trace disabled in INI", nowMs, 2400u);
            return false;
        }
        const pt::PhoneTraceStatus st = pt::queryPhoneTraceStatus();
        if (!st.active || !st.traceHooksArmed || !st.windowEnabled || st.windowPaused) {
            if (!st.lastError.empty()) {
                feedbackOut = "Phone Trace V3 failed closed: " + st.lastError;
            } else {
                feedbackOut = "Phone Trace V3 dormant (set phoneTraceEnabled = true under [General] and restart)";
            }
            host.log(VISE_LOG_WARN, "Kuro MDRenu [PhoneTrace]: grab refused - " + feedbackOut +
                                        " [active=" + std::to_string(st.active ? 1 : 0) +
                                        " hooks=" + std::to_string(st.traceHooksArmed ? 1 : 0) +
                                        " key=" + (cfg.phoneTraceKey > 0 ? hotkeyLabel(cfg.phoneTraceKey) : std::string("NONE")) + "]");
            showToast(!st.lastError.empty() ? "Phone trace failed closed (check log)" : "Phone trace dormant (restart)", nowMs, 2600u);
            return false;
        }
        const bool wasCapturing = st.capturing;
        if (!pt::requestPhoneTraceManualGrab("hotkey")) {
            feedbackOut = "Phone Trace request ignored (module paused or inactive)";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [PhoneTrace]: " + feedbackOut);
            showToast("Phone trace grab ignored", nowMs, 2200u);
            return false;
        }
        feedbackOut = wasCapturing
            ? "Phone Trace already capturing: added manual timestamp marker"
            : "Phone Trace grabbing (-10s pre-roll + 15s post-roll -> KuroPhoneTrace_*.txt)";
        host.log(VISE_LOG_INFO, "Kuro MDRenu [PhoneTrace]: " + feedbackOut);
        return true;
    }

    bool togglePhoneAutoGrab(std::string& feedbackOut) override {
        if (!cfg.devMode || !cfg.phoneTraceEnabled) {
            feedbackOut = "Enable DevMode = true and phoneTraceEnabled = true under [General] in KuroMDRenu.ini and restart";
            return false;
        }
        cfg.phoneAutoGrab = !cfg.phoneAutoGrab;
        pt::setPhoneTraceAutoGrab(cfg.phoneAutoGrab);
        feedbackOut = cfg.phoneAutoGrab
            ? "Phone Auto-Grab ON (-10s..+15s KuroPhoneAuto_*.txt on player ring or DnD block)"
            : "Phone Auto-Grab OFF (manual hotkey / menu grabs still active)";
        host.log(VISE_LOG_INFO, "Kuro MDRenu [PhoneTrace]: " + feedbackOut);
        return true;
    }

    void probeCombatSnapshotNatives() {
        if (ctSnapNativesProbed || !probedLiveNatives || !host.has_natives()) return;
        ctSnapNativesProbed = true;
        auto resolveExact = [&](const char* name, uint64_t expectedHash) -> uint64_t {
            uint64_t actual = 0u;
            const vise_status_t st = host.resolve_native_name(name, &actual);
            if (st == VISE_ERR_NOT_FOUND || (st == VISE_OK && actual == expectedHash)) return expectedHash;
            return 0u;
        };
        ctNatGetCurWeapon   = resolveExact("WEAPON::GET_CURRENT_PED_WEAPON", mm::kNatGetCurrentPedWeapon);
        ctNatIsWeaponAGun   = resolveExact("WEAPON::IS_WEAPON_A_GUN", mm::kNatIsWeaponAGun);
        ctNatIsWeaponMelee  = resolveExact("WEAPON::IS_WEAPON_MELEE_WEAPON", mm::kNatIsWeaponMeleeWeapon);
        ctNatGetWeaponGroup = resolveExact("WEAPON::GET_WEAPONTYPE_GROUP", mm::kNatGetWeaponTypeGroup);
        ctNatIsWselDisabled = resolveExact("WEAPON::_IS_WEAPON_SELECTION_DISABLED_FOR_PED", mm::kNatIsWeaponSelectionDis);
        ctNatIsFreeAiming   = resolveExact("PLAYER::IS_PLAYER_FREE_AIMING", mm::kNatIsPlayerFreeAiming);
        ctNatIsMeleeCombat  = resolveExact("PED::IS_PED_IN_MELEE_COMBAT", mm::kNatIsPedInMeleeCombat);
        ctNatGetMeleeTarget = resolveExact("PED::GET_MELEE_TARGET_FOR_PED", kuro::ra::kNatGetMeleeTargetForPed);
        ctNatGetInterior    = resolveExact("INTERIOR::GET_INTERIOR_FROM_ENTITY", mm::kNatGetInteriorFromEntity);
        ctNatGetPlayerIndex = resolveExact("PLAYER::GET_PLAYER_INDEX", 0x26A8372BB81C7A4Full);
    }

    static bool safeReadU8(uintptr_t addr, uint8_t& out) noexcept {
        if (addr == 0u) return false;
        __try {
            out = *reinterpret_cast<const volatile uint8_t*>(addr);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    static bool safeReadU32(uintptr_t addr, uint32_t& out) noexcept {
        if (addr == 0u) return false;
        __try {
            out = *reinterpret_cast<const volatile uint32_t*>(addr);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    static bool safeReadPtr(uintptr_t addr, uintptr_t& out) noexcept {
        if (addr == 0u) return false;
        __try {
            out = *reinterpret_cast<const volatile uintptr_t*>(addr);
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    void pushCombatScriptSnap(bool includeWselQuery) {
        if (!cfg.devMode || !ct::isCombatTraceActive()) return;
        probeCombatSnapshotNatives();

        ct::CombatScriptSnapshot snap{};
        snap.storyBlocked = service ? service->isStoryBlocked() : true;
        if (target.coreMatched && target.imageBase != 0u) {
            (void)safeReadU8(target.imageBase + mm::kRvaActionCategoriesByte, snap.actionCatByte);
            uintptr_t activePed = 0u;
            if (safeReadPtr(target.imageBase + mm::kRvaActivePlayerPed, activePed) && activePed != 0u) {
                (void)safeReadU32(activePed + 0x9Cu, snap.pedIdx);
            }
        }
        const pc2::EntityRef ped = pcApi.playerPed();
        if (ped.valid()) {
            snap.pedLo = ped.a;
            if (ctNatGetCurWeapon != 0u) {
                uint64_t outWeaponSlot = 0u;
                vise::NativeCall call;
                call.push_u64(ped.a);
                call.push_u64(ped.b);
                call.push_u64(reinterpret_cast<uint64_t>(&outWeaponSlot));
                call.push_u32(0u);
                call.push_u32(0u);
                if (host.invoke_native(ctNatGetCurWeapon, call) == VISE_OK) {
                    snap.weaponHash = static_cast<uint32_t>(outWeaponSlot & 0xFFFFFFFFu);
                    if (snap.weaponHash != 0u) {
                        if (ctNatIsWeaponAGun != 0u) {
                            vise::NativeCall gcall;
                            gcall.push_u32(snap.weaponHash);
                            if (host.invoke_native(ctNatIsWeaponAGun, gcall) == VISE_OK) {
                                snap.isGun = (gcall.return_u64(0u) & 0xFFull) != 0u;
                            }
                        }
                        if (ctNatIsWeaponMelee != 0u) {
                            vise::NativeCall mcall;
                            mcall.push_u32(snap.weaponHash);
                            if (host.invoke_native(ctNatIsWeaponMelee, mcall) == VISE_OK) {
                                snap.isMeleeWeapon = (mcall.return_u64(0u) & 0xFFull) != 0u;
                            }
                        }
                        if (ctNatGetWeaponGroup != 0u) {
                            vise::NativeCall grcall;
                            grcall.push_u32(snap.weaponHash);
                            if (host.invoke_native(ctNatGetWeaponGroup, grcall) == VISE_OK) {
                                snap.weaponGroup = static_cast<uint32_t>(grcall.return_u64(0u) & 0xFFFFFFFFu);
                            }
                        }
                    }
                }
            }
            if (ctNatIsFreeAiming != 0u && ctNatGetPlayerIndex != 0u) {
                vise::NativeCall pIdxCall;
                if (host.invoke_native(ctNatGetPlayerIndex, pIdxCall) == VISE_OK) {
                    const uint32_t pIdx = static_cast<uint32_t>(pIdxCall.return_u64(0u) & 0xFFFFFFFFu);
                    vise::NativeCall aimCall;
                    aimCall.push_u32(pIdx);
                    if (host.invoke_native(ctNatIsFreeAiming, aimCall) == VISE_OK) {
                        snap.freeAiming = (aimCall.return_u64(0u) & 0xFFull) != 0u;
                    }
                }
            }
            if (ctNatIsMeleeCombat != 0u) {
                vise::NativeCall mcall;
                mcall.push_u64(ped.a);
                mcall.push_u64(ped.b);
                if (host.invoke_native(ctNatIsMeleeCombat, mcall) == VISE_OK) {
                    snap.meleeCombat = (mcall.return_u64(0u) & 0xFFull) != 0u;
                }
            }
            if (ctNatGetMeleeTarget != 0u) {
                vise::NativeCall mtcall;
                mtcall.push_u64(ped.a);
                mtcall.push_u64(ped.b);
                if (host.invoke_native(ctNatGetMeleeTarget, mtcall) == VISE_OK) {
                    const auto mh = mtcall.return_handle(0u);
                    snap.meleeTargetValid = (mh.lo != 0u || mh.hi != 0u);
                }
            }
            if (ctNatGetInterior != 0u) {
                vise::NativeCall icall;
                icall.push_u64(ped.a);
                icall.push_u64(ped.b);
                if (host.invoke_native(ctNatGetInterior, icall) == VISE_OK) {
                    snap.interiorId = static_cast<int32_t>(icall.return_u64(0u) & 0xFFFFFFFFu);
                }
            }
            if (includeWselQuery && ctNatIsWselDisabled != 0u) {
                bool got0 = false;
                bool got1 = false;
                for (uint32_t mode = 0u; mode <= 1u; ++mode) {
                    vise::NativeCall wcall;
                    wcall.push_u64(ped.a);
                    wcall.push_u64(ped.b);
                    wcall.push_u32(mode);
                    if (host.invoke_native(ctNatIsWselDisabled, wcall) == VISE_OK) {
                        const bool dis = (wcall.return_u64(0u) & 0xFFull) != 0u;
                        if (mode == 0u) { snap.wselDis0 = dis; got0 = true; }
                        else            { snap.wselDis1 = dis; got1 = true; }
                    }
                }
                snap.wselQueried = (got0 && got1);
            }
        }
        // Kerosene 0.14 read-only player restriction snapshot + No Restricted Areas status (zero extra hooks).
        {
            const kuro::ra::RaPlayerRestrictionSnapshot rSnap =
                kuro::ra::RestrictedAreasEngine::readPlayerRestrictionSnapshot(target.imageBase);
            if (rSnap.valid) {
                snap.restrictionValid = true;
                snap.piFiringByte     = rSnap.piFiringByte;
                snap.defensiveByte    = rSnap.defensiveByte;
                uint8_t lockMask      = 0u;
                for (int i = 0; i < 4; ++i) {
                    if (rSnap.tgtAreaLocks[i] != 0u) lockMask |= static_cast<uint8_t>(1u << i);
                }
                snap.tgtAreaLockMask  = lockMask;
                snap.safezoneBan      = (rSnap.safezoneGate == 0u && rSnap.safezoneBan != 0u);
            }
            const kuro::ra::RaStatus raSt = raEngine.status();
            snap.raActive = raSt.active;
            snap.raLifts  = static_cast<uint32_t>(raSt.lifts & 0xFFFFFFFFll);
        }
        ct::pushCombatScriptSnapshot(snap);
    }

    bool triggerCombatTraceGrab(std::string& feedbackOut) override {
        const uint64_t nowMs = GetTickCount64();
        if (!cfg.devMode || !cfg.combatTraceEnabled) {
            feedbackOut = "Enable DevMode = true and combatTraceEnabled = true under [General] in KuroMDRenu.ini and restart";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [CombatTrace]: grab refused (INI disabled)");
            showToast("Combat trace disabled in INI", nowMs, 2400u);
            return false;
        }
        const ct::CombatTraceStatus st = ct::queryCombatTraceStatus();
        if (!st.active || !st.hooksArmed || st.teardownFaulted) {
            if (!st.lastError.empty()) {
                feedbackOut = "Combat/Weapon Trace failed closed: " + st.lastError;
            } else {
                feedbackOut = "Combat/Weapon Trace dormant (set combatTraceEnabled = true under [General] and restart)";
            }
            host.log(VISE_LOG_WARN, "Kuro MDRenu [CombatTrace]: grab refused - " + feedbackOut +
                                        " [active=" + std::to_string(st.active ? 1 : 0) +
                                        " hooks=" + std::to_string(st.hooksArmed ? 1 : 0) +
                                        " key=" + (cfg.combatTraceKey > 0 ? hotkeyLabel(cfg.combatTraceKey) : std::string("NONE")) + "]");
            showToast(!st.lastError.empty() ? "Combat trace failed closed (check log)" : "Combat trace dormant (restart)", nowMs, 2600u);
            return false;
        }
        pushCombatScriptSnap(/*includeWselQuery=*/true);
        const ct::ManualGrabAction act = ct::requestCombatTraceManualGrabOrFlush("hotkey");
        if (act == ct::ManualGrabAction::Unavailable) {
            feedbackOut = "Combat Trace V2 request ignored (paused or inactive)";
            host.log(VISE_LOG_WARN, "Kuro MDRenu [CombatTrace]: " + feedbackOut);
            showToast("Combat trace grab ignored", nowMs, 2200u);
            return false;
        }
        if (act == ct::ManualGrabAction::FlushedEarly) {
            feedbackOut = st.capturingAuto
                ? "Combat Trace V2: flushing active auto-capture early -> KuroCombatAuto_*.txt"
                : "Combat Trace V2: flushing capture early -> KuroCombatTrace_*.txt";
        } else {
            feedbackOut = "Combat Trace V2 grabbing (-10s pre-roll + 15s post-roll; press again to flush early)";
        }
        host.log(VISE_LOG_INFO, "Kuro MDRenu [CombatTrace]: " + feedbackOut);
        return true;
    }

    bool toggleCombatAutoGrab(std::string& feedbackOut) override {
        if (!cfg.devMode || !cfg.combatTraceEnabled) {
            feedbackOut = "Enable DevMode = true and combatTraceEnabled = true under [General] in KuroMDRenu.ini and restart";
            return false;
        }
        const ct::CombatTraceStatus st = ct::queryCombatTraceStatus();
        if (!st.active || !st.hooksArmed || st.teardownFaulted) {
            feedbackOut = !st.lastError.empty()
                ? ("Combat Trace V2 unavailable: " + st.lastError)
                : "Combat Trace V2 dormant (set combatTraceEnabled = true under [General] and restart)";
            return false;
        }
        cfg.combatAutoGrab = !cfg.combatAutoGrab;
        ct::setCombatTraceAutoGrab(cfg.combatAutoGrab);
        const std::string keyLbl = (cfg.combatTraceKey > 0) ? hotkeyLabel(cfg.combatTraceKey) : "menu";
        feedbackOut = cfg.combatAutoGrab
            ? "Combat Auto-Grab ON (-5s..+5s on forced-melee triggers -> KuroCombatAuto_*.txt)"
            : ("Combat Auto-Grab OFF (manual " + keyLbl + " grab remains armed)");
        host.log(VISE_LOG_INFO, "Kuro MDRenu [CombatTrace]: " + feedbackOut);
        return true;
    }

    bool togglePhoneDnd(std::string& feedbackOut) override {
        if (!probedLiveNatives || !phoneDndOps.isAvailable()) {
            feedbackOut = "Do Not Disturb unavailable: waiting for live VISE goal-context natives";
            return false;
        }
        cfg.phoneDnd = !cfg.phoneDnd;
        phoneDndCtrl.clearBackoff();
        const pc2::EntityRef plPed = pcApi.playerPed();
        const bool inWorld = plPed.valid() && pcApi.entityExists(plPed);
        const bool storyBlk = service ? service->isStoryBlocked() : true;
        std::string dndLog;
        phoneDndCtrl.tick(phoneDndOps, {cfg.phoneDnd, storyBlk, inWorld}, &dndLog);
        if (!dndLog.empty()) {
            host.log(VISE_LOG_INFO, "Kuro MDRenu [DnD]: " + dndLog);
        }
        const kuro::dnd::PhoneDndStatus dndSt = phoneDndCtrl.status();
        if (cfg.phoneDnd) {
            if (storyBlk) {
                feedbackOut = "Do Not Disturb ON (paused while Story Lock is active)";
            } else if (dndSt.faulted) {
                feedbackOut = "Do Not Disturb failed: " + dndSt.lastError;
            } else if (dndSt.state == kuro::dnd::PhoneDndState::Active) {
                feedbackOut = "Do Not Disturb ON (incoming calls suppressed via goal context 0x61C1B6BF)";
            } else {
                feedbackOut = "Do Not Disturb ON (pending live gameplay script tick)";
            }
        } else {
            feedbackOut = (dndSt.state == kuro::dnd::PhoneDndState::PendingDeactivate)
                ? "Do Not Disturb OFF (disengaging on owning script thread)"
                : "Do Not Disturb OFF (incoming calls resumed)";
        }
        host.log(VISE_LOG_INFO, "Kuro MDRenu [DnD]: " + feedbackOut);
        return true;
    }
};

std::unique_ptr<Runtime> g_runtime;

struct ShutdownSummary {
    bool     hadInstalledDetour  = false;
    bool     allTargetsRestored  = true;
    bool     drained             = true;
    bool     allTrampolinesFreed = true;
    bool     modulePinned        = false;
    uint32_t remainingInFlight   = 0u;
};

ShutdownSummary teardownCameraDetoursSafely(Runtime& rt, uint32_t timeoutMs) noexcept {
    ShutdownSummary sum{};

    // Phase 1: Switch detours to pass-through immediately.
    g_cfHookState.shuttingDown.store(true, std::memory_order_release);

    const bool hsWasActive  = rt.headshotDetour.installed() || rt.headshotDetour.hasAllocatedTrampoline();
    const bool ctxWasActive = rt.contextDetour.installed() || rt.contextDetour.hasAllocatedTrampoline();
    const bool vehWasActive = rt.vehicleDetour.installed() || rt.vehicleDetour.hasAllocatedTrampoline();
    sum.hadInstalledDetour  = hsWasActive || ctxWasActive || vehWasActive;

    // Phase 2a: Restore original target bytes FIRST so zero new callers can enter relays/detours.
    bool hsRestored  = true;
    bool ctxRestored = true;
    bool vehRestored = true;
    if (rt.headshotDetour.installed()) hsRestored  = rt.headshotDetour.restoreTargetBytes();
    if (rt.contextDetour.installed())  ctxRestored = rt.contextDetour.restoreTargetBytes();
    if (rt.vehicleDetour.installed())  vehRestored = rt.vehicleDetour.restoreTargetBytes();
    sum.allTargetsRestored = hsRestored && ctxRestored && vehRestored;

    // Phase 2b: Drain in-flight callbacks AFTER target bytes are restored.
    if (sum.hadInstalledDetour || g_cfHookState.inFlight.load(std::memory_order_acquire) != 0u) {
        const bool drained    = cf::drainInFlight(g_cfHookState.inFlight, timeoutMs, 2u);
        sum.remainingInFlight = g_cfHookState.inFlight.load(std::memory_order_acquire);
        sum.drained           = drained && (sum.remainingInFlight == 0u);
    }

    // Phase 2c: ONLY if target bytes are restored AND inFlight == 0, null orig* and free trampolines.
    if (sum.allTargetsRestored && sum.drained) {
        bool hsFreed  = true;
        bool ctxFreed = true;
        bool vehFreed = true;
        if (rt.headshotDetour.hasAllocatedTrampoline()) {
            hsFreed = rt.headshotDetour.releaseTrampoline(&g_cfHookState.origHeadshotRegister, &g_cfHookState.inFlight);
        }
        if (rt.contextDetour.hasAllocatedTrampoline()) {
            ctxFreed = rt.contextDetour.releaseTrampoline(&g_cfHookState.origContextUpdate, &g_cfHookState.inFlight);
        }
        if (rt.vehicleDetour.hasAllocatedTrampoline()) {
            vehFreed = rt.vehicleDetour.releaseTrampoline(&g_cfHookState.origVehicleSetter, &g_cfHookState.inFlight);
        }
        sum.allTrampolinesFreed = hsFreed && ctxFreed && vehFreed;
        if (!sum.allTrampolinesFreed) {
            sum.remainingInFlight = g_cfHookState.inFlight.load(std::memory_order_acquire);
            sum.drained           = false;
        }
    } else {
        sum.allTrampolinesFreed = false;
    }

    // Safety fallback: never UAF a live caller — retain trampoline & pin module if teardown is incomplete.
    if (!sum.allTargetsRestored || !sum.drained || !sum.allTrampolinesFreed) {
        rt.headshotDetour.retainTrampolineForSafety();
        rt.contextDetour.retainTrampolineForSafety();
        rt.vehicleDetour.retainTrampolineForSafety();
        sum.modulePinned = pinSelfModule();
    } else {
        g_cfHookState.imageBase.store(0u, std::memory_order_release);
    }
    return sum;
}

void installCameraDetoursOnce(Runtime& rt) {
    if (rt.cameraDetourAttempted) return;
    rt.cameraDetourAttempted = true;

    if (!rt.coexistence.cameraFixEligible()) {
        rt.detourDetail = "Skipped (standalone conflict)";
        rt.host.log(VISE_LOG_WARN, "Kuro MDRenu [CameraFix]: skipping detour install — " + rt.coexistence.cameraFixReason());
        return;
    }
    if (!rt.target.cameraDetourMatched) {
        rt.detourDetail = "Skipped (anchor mismatch)";
        rt.host.log(VISE_LOG_WARN, "Kuro MDRenu [CameraFix]: skipping detour install — " + rt.target.cameraDetail);
        return;
    }

    // Strict live-tick safety: <=8-byte atomic near-relay patch ONLY (nearRelayOnly = true); fail closed otherwise.
    auto failClosedCameraFix = [&](const std::string& reason) {
        rt.detourDetail        = "Failed closed";
        rt.detourFailureReason = reason.empty() ? "atomic near-relay patch unavailable" : reason;
        cf::Config disabledCf    = rt.cfController.config();
        disabledCf.enabled       = false;
        disabledCf.scope         = kuro::effectiveCameraScope(rt.service->storyLock());
        disabledCf.hotkeyVk      = 0;
        rt.cfg.cameraFix.enabled = false;
        rt.cfController.setConfig(disabledCf, &rt.cfBridge);
        syncCameraHookPolicy(disabledCf, rt.service->storyLock());
        rt.host.log(VISE_LOG_ERROR,
                    "Kuro MDRenu [CameraFix]: detour FAILED closed (" + rt.detourFailureReason +
                        "); CameraFix forced OFF and headshot observer skipped");
    };

    std::string vehErr;
    const bool vehOk = rt.vehicleDetour.install(
        reinterpret_cast<void*>(rt.target.cameraVa(mm::kRvaVehicleCamSetter)),
        reinterpret_cast<void*>(&detourVehicleCamSetter),
        cf::kBytesVehicleSetter,
        cf::kVehicleSetterNearPatchLen,
        cf::kVehicleSetterAbsPatchLen,
        &g_cfHookState.origVehicleSetter,
        &vehErr,
        /*forceAbsFallback=*/false,
        /*nearRelayOnly=*/true);

    if (!vehOk) {
        failClosedCameraFix("vehicle setter: " + vehErr);
        return;
    }

    std::string ctxErr;
    const bool ctxOk = rt.contextDetour.install(
        reinterpret_cast<void*>(rt.target.cameraVa(mm::kRvaCamContextUpdate)),
        reinterpret_cast<void*>(&detourCamContextUpdate),
        cf::kBytesCamContextUpdate,
        cf::kCamContextUpdateNearPatchLen,
        cf::kCamContextUpdateAbsPatchLen,
        &g_cfHookState.origContextUpdate,
        &ctxErr,
        /*forceAbsFallback=*/false,
        /*nearRelayOnly=*/true);

    if (!ctxOk) {
        // Roll back vehicle detour cleanly so CameraFix never stays half-installed.
        const bool restored = rt.vehicleDetour.restoreTargetBytes();
        const bool drained  = cf::drainInFlight(g_cfHookState.inFlight, 50u, 1u);
        if (restored && drained && g_cfHookState.inFlight.load(std::memory_order_acquire) == 0u) {
            (void)rt.vehicleDetour.releaseTrampoline(&g_cfHookState.origVehicleSetter, &g_cfHookState.inFlight);
        } else {
            rt.vehicleDetour.retainTrampolineForSafety();
        }
        failClosedCameraFix("context gate (0x05069930): " + ctxErr);
        return;
    }

    rt.detourDetail = "Near-Relay 8B+7B";
    rt.detourFailureReason.clear();
    {
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "Kuro MDRenu [CameraFix]: detours installed (contextGate=%s/%zuB, vehicleSetter=%s/%zuB)",
                      cf::detourModeName(rt.contextDetour.mode()),
                      rt.contextDetour.patchLen(),
                      cf::detourModeName(rt.vehicleDetour.mode()),
                      rt.vehicleDetour.patchLen());
        rt.host.log(VISE_LOG_INFO, buf);
    }

    if (rt.cfg.cameraFix.observeHeadshotRegister) {
        std::string hsErr;
        const bool hsOk = rt.headshotDetour.install(
            reinterpret_cast<void*>(rt.target.cameraVa(mm::kRvaHeadshotRegister)),
            reinterpret_cast<void*>(&detourHeadshotRegister),
            cf::kBytesHeadshotReg,
            cf::kHeadshotRegNearPatchLen,
            cf::kHeadshotRegAbsPatchLen,
            &g_cfHookState.origHeadshotRegister,
            &hsErr,
            /*forceAbsFallback=*/false,
            /*nearRelayOnly=*/true);
        if (hsOk) {
            rt.host.log(VISE_LOG_INFO, "Kuro MDRenu [CameraFix]: headshot observer installed (8B atomic near-relay; observe-only)");
        } else {
            rt.host.log(VISE_LOG_WARN, "Kuro MDRenu [CameraFix]: headshot observer skipped (" + hsErr + ")");
        }
    }
}

void refreshOverlay(Runtime& rt, uint64_t nowMs) {
    const kuro::FeatureView view = rt.service->snapshot();
    rt.model.rebuild(view);
    kuro::OverlaySnapshot snap;
    snap.open         = rt.model.open;
    snap.devMode      = view.devMode;
    snap.storyLock    = view.storyLock;
    snap.storyBlocked = view.storyBlocked;
    snap.focusActive  = view.focusAvailable && view.focusEnabled;
    snap.page         = rt.model.page;
    snap.selected     = rt.model.selected;
    const uint64_t openElapsed = (rt.model.open && nowMs >= rt.menuOpenedAtMs) ? (nowMs - rt.menuOpenedAtMs) : 0u;
    snap.emoteIndex   = kuro::computeBannerEmoteIndex(openElapsed, static_cast<uint32_t>(rt.model.page));
    snap.hitCounter   = rt.hitCounter;
    snap.rows         = rt.model.rows;
    snap.feedback     = rt.model.feedback;
    snap.hotkeyLabel  = hotkeyLabel(rt.cfg.hotkey);
    snap.status       = view.status;
    snap.toast        = rt.toastText;
    rt.overlay.update(snap);
}

void VISE_CALL onScriptTick(void* user, double) {
    auto& rt = *static_cast<Runtime*>(user);
    if (rt.standbyDuplicate) return;

    try {
        const uint64_t nowMs = GetTickCount64();

        // First-tick standalone module presence check (catches standalone ASIs loaded after Kuro).
        if (!rt.coexistence.firstTickChecked()) {
            const bool hadPc = rt.coexistence.playerControlEligible();
            const bool hadCf = rt.coexistence.cameraFixEligible();
            rt.coexistence.checkFirstTickModules();
            if (hadPc && !rt.coexistence.playerControlEligible()) {
                rt.pcHost.setEnabled(false);
                rt.pcPriority.clear();
                rt.host.log(VISE_LOG_WARN, "Kuro MDRenu: " + rt.coexistence.playerControlReason());
            }
            if (hadCf && !rt.coexistence.cameraFixEligible()) {
                cf::Config disabledCf = rt.cfController.config();
                disabledCf.enabled    = false;
                rt.cfController.setConfig(disabledCf, &rt.cfBridge);
                syncCameraHookPolicy(disabledCf, rt.service->storyLock());
                rt.host.log(VISE_LOG_WARN, "Kuro MDRenu: " + rt.coexistence.cameraFixReason());
            }
        }

        // Lazy native probe on the first live script tick where natives capability is true.
        if (!rt.probedLiveNatives) {
            if (rt.host.has_natives()) {
                rt.probedLiveNatives    = true;
                rt.loggedOfflineStandby = false;
                (void)rt.game->ensureProbed();
                if (rt.savedVehCtrl) rt.savedVehCtrl->ensureProbed();
                const bool dndNativesOk = rt.phoneDndOps.ensureProbed();
                rt.host.log(VISE_LOG_INFO,
                            std::string("Kuro MDRenu [DnD]: goal-context v3 natives ") +
                                (dndNativesOk ? "ready (zero hooks)" : "unavailable (failing closed)"));
                {
                    kuro::dnd::PhoneDndReloadHandoff dndHandoff{};
                    if (kuro::dnd::takePendingDndReloadHandoff(dndHandoff)) {
                        std::string adoptLog;
                        if (rt.phoneDndCtrl.adoptHandoff(dndHandoff, &adoptLog) && !adoptLog.empty()) {
                            rt.host.log(VISE_LOG_INFO, "Kuro MDRenu [DnD]: " + adoptLog);
                        }
                    }
                }
                rt.inputGuard.probeActions(rt.host);
                rt.pcApi.probeCapabilities();
                logPlayerCapabilities(rt.pcApi);
                rt.cfBridge.probeNatives();
                {
                    const auto& c = rt.cfBridge.nativeCaps();
                    char cfCapBuf[256];
                    std::snprintf(
                        cfCapBuf, sizeof(cfCapBuf),
                        "Kuro MDRenu [CameraFix]: natives probed [isCinRender=%d triggerExit=%d isCutscene=%d forceVeh=%d idleCin=%d gameplay=%d hint=%d vehRender=%d gpFov=%d finalFov=%d]",
                        c.isCinematicCamRendering ? 1 : 0,
                        c.triggerCinematicCamExit ? 1 : 0,
                        c.isCutscenePlaying ? 1 : 0,
                        c.forceCinematicVehicleCam ? 1 : 0,
                        c.isCinematicIdleCamRendering ? 1 : 0,
                        c.isGameplayCamRendering ? 1 : 0,
                        c.isGameplayHintActive ? 1 : 0,
                        c.isVehicleCamRendering ? 1 : 0,
                        c.getGameplayCamFov ? 1 : 0,
                        c.getFinalRenderedCamFov ? 1 : 0);
                    rt.host.log(VISE_LOG_INFO, cfCapBuf);
                }

                // Recover any leftover PlayerControl reload handoff once live natives are ready.
                if (rt.coexistence.playerControlEligible()) {
                    pc2::ReloadHandoff handoff{};
                    if (rt.coexistence.pcGuard().takePendingHandoff(handoff)) {
                        rt.pcHost.controller().recoverHandoff(rt.pcApi, handoff);
                    }
                }

                // One-shot CameraFix detour install strictly AFTER live probe + coexistence checks.
                installCameraDetoursOnce(rt);
                rt.applyCameraPolicyToControllerAndHooks(rt.service->storyLock());

                // Keep pre-roll ready for manual camera grabs ONLY when both DevMode and cameraTraceEnabled are ON.
                if (rt.cfg.devMode && rt.cfg.cameraTraceEnabled) {
                    rt.armDevCameraObservers();
                }

                // One-shot PhoneTrace V3 host-managed hook registration (never in VISE_PLUGIN_ENTRY,
                // never on INI reload, and completely skipped unless BOTH DevMode = true AND
                // phoneTraceEnabled = true so a leftover KuroMDRenu-PhoneTrace.ini cannot arm hooks
                // or start a writer thread when phoneTraceEnabled = false; Do Not Disturb uses
                // official goal-context natives with zero binary hooks).
                if (!rt.ptBootstrapAttempted) {
                    rt.ptBootstrapAttempted = true;
                    if (rt.cfg.devMode && rt.cfg.phoneTraceEnabled) {
                        pt::PhoneTraceOptions ptOpts{};
                        ptOpts.enableTraceHooks   = true;
                        ptOpts.enableDndHookOnly  = false;
                        ptOpts.enableWindowedGrab = true;
                        ptOpts.allowPassiveIni    = true;
                        ptOpts.autoGrab           = rt.cfg.phoneAutoGrab;
                        ptOpts.windowOutDir       = rt.pluginDir;
                        pt::updatePhoneDndContext(false, true, false, 0u, 0u);
                        const pt::TraceBootstrapResult ptBoot =
                            pt::bootstrapPhoneTrace(rt.pluginDir, rt.target, rt.ptHookBackend, ptOpts);
                        if (ptBoot.attempted && !ptBoot.ok) {
                            rt.host.log(VISE_LOG_WARN, "Kuro MDRenu [PhoneTrace]: failed closed - " + ptBoot.error);
                        } else if (ptBoot.attempted) {
                            rt.host.log(VISE_LOG_INFO,
                                        "Kuro MDRenu [PhoneTrace]: V3 active (" +
                                            std::to_string(ptBoot.sitesOk) + "/" +
                                            std::to_string(ptBoot.sitesTotal) +
                                            " sites, 3 host-managed VISE hooks: H01/H06/H13, observe-only)");
                        }
                    }
                }

                // One-shot Combat + Weapon-Restriction Trace Finder host-managed hook registration
                // (never in VISE_PLUGIN_ENTRY, never on INI reload, completely skipped unless BOTH
                // DevMode = true AND combatTraceEnabled = true).
                if (!rt.ctBootstrapAttempted) {
                    rt.ctBootstrapAttempted = true;
                    if (rt.cfg.devMode && rt.cfg.combatTraceEnabled) {
                        ct::CombatTraceOptions ctOpts{};
                        ctOpts.enabled  = true;
                        ctOpts.autoGrab = rt.cfg.combatAutoGrab;
                        ctOpts.outDir   = rt.pluginDir;
                        const ct::TraceBootstrapResult ctBoot =
                            ct::bootstrapCombatTrace(rt.pluginDir, rt.target, rt.ctHookBackend, ctOpts);
                        if (ctBoot.attempted && !ctBoot.ok) {
                            rt.host.log(VISE_LOG_WARN, "Kuro MDRenu [CombatTrace]: failed closed - " + ctBoot.error);
                            if (ctBoot.rollbackIncomplete) {
                                (void)pinSelfModule();
                            }
                        } else if (ctBoot.attempted) {
                            rt.host.log(VISE_LOG_INFO,
                                        "Kuro MDRenu [CombatTrace]: active (" +
                                            std::to_string(ctBoot.sitesOk) + "/" +
                                            std::to_string(ctBoot.sitesTotal) +
                                            " sites, 10 host-managed VISE hooks: C01..C10, read-only)");
                        }
                    }
                }

                rt.host.log(VISE_LOG_INFO, "Kuro MDRenu v0.2.4: live VISE natives probed and submodules initialized");
            } else if (!rt.loggedOfflineStandby) {
                rt.loggedOfflineStandby = true;
                rt.host.log(VISE_LOG_INFO, "Kuro MDRenu v0.2.4: natives capability inactive (offline/standby mode; failing closed)");
            }
        }

        // Menu input & navigation
        const bool wasOpen           = rt.model.open;
        const mm::MenuInput menuIn   = rt.input.poll(rt.cfg.hotkey, wasOpen);
        const kuro::MenuAction action = rt.model.handle({
            menuIn.toggleOpen, menuIn.closeEsc, menuIn.navUp, menuIn.navDown,
            menuIn.navLeft, menuIn.navRight, menuIn.confirm});

        if (action.type == kuro::ActionType::OpenPage) {
            rt.model.page     = static_cast<kuro::Page>(action.page);
            rt.model.selected = 0;
            rt.model.profileKnown.fill(false);
        } else if (action.type != kuro::ActionType::None) {
            rt.service->apply(action, rt.model);
            rt.feedbackUntil = nowMs + 4000u;
            ++rt.hitCounter;
        }
        if (rt.feedbackUntil && nowMs >= rt.feedbackUntil) {
            rt.model.feedback.clear();
            rt.feedbackUntil = 0u;
        }
        bool toastChanged = false;
        if (rt.toastUntil && nowMs >= rt.toastUntil) {
            rt.toastText.clear();
            rt.toastUntil = 0u;
            toastChanged = true;
        }

        const bool openNow = rt.model.open;
        if (!wasOpen && openNow) {
            rt.menuOpenedAtMs = nowMs;
            ++rt.hitCounter;
        } else if (wasOpen && !openNow && rt.savedVehCtrl && rt.savedVehCtrl->hasPendingCapture()) {
            rt.savedVehCtrl->cancelPendingCapture();
        }
        rt.inputGuard.update(openNow, rt.cfg.hotkey, nowMs, wasOpen && !openNow && menuIn.closeEsc);

        // Unified KuroMDRenu.ini auto-reload check (every 1000 ms; malformed reload fails closed).
        if (rt.iniWatcher.poll(rt.iniPath, nowMs)) {
            std::string reloadFb;
            (void)rt.reloadUnifiedConfig(reloadFb);
            if (!reloadFb.empty()) {
                rt.model.setFeedback(std::move(reloadFb));
                rt.feedbackUntil = nowMs + 4000u;
            }
        }

        if (rt.probedLiveNatives) {
            // Direct vehicle hotwire bypass hotkey (default 'L'; foreground gameplay only while menu is closed).
            if (rt.cfg.hotwireKey > 0 && rt.input.pollActionKey(rt.cfg.hotwireKey, openNow)) {
                bool inVehicle = false;
                if (rt.game->bypassVehicleHotwire(inVehicle)) {
                    rt.host.log(VISE_LOG_INFO, "Kuro MDRenu [Hotwire]: vehicle unlocked & hotwire bypassed via hotkey " +
                                                   hotkeyLabel(rt.cfg.hotwireKey));
                    rt.showToast("Vehicle hotwired", nowMs, 1800u);
                    toastChanged = true;
                }
            }

            // DevMode + cameraTraceEnabled camera state dump + manual -10s..+10s trace hotkey (default NONE).
            if (rt.cfg.devMode && rt.cfg.cameraTraceEnabled && rt.cfg.cameraDumpKey > 0 &&
                rt.input.pollCameraDumpKey(rt.cfg.cameraDumpKey, openNow)) {
                if (!rt.camRolling.capturing()) {
                    std::string dumpFb;
                    std::string traceFb;
                    const bool dumped  = rt.dumpCameraSnapshot(dumpFb);
                    const bool tracing = rt.toggleCameraTraceRecord(traceFb);
                    if (dumped && tracing) {
                        rt.model.setFeedback(dumpFb + " | " + traceFb);
                        rt.showToast("Camera dump + -10s..+10s trace", nowMs, 2200u);
                    } else if (!traceFb.empty()) {
                        rt.model.setFeedback(traceFb);
                    } else if (!dumpFb.empty()) {
                        rt.model.setFeedback(dumpFb);
                    }
                    rt.feedbackUntil = nowMs + 4000u;
                    toastChanged     = true;
                } else {
                    std::string stopFb;
                    (void)rt.toggleCameraTraceRecord(stopFb);
                    if (!stopFb.empty()) {
                        rt.model.setFeedback(std::move(stopFb));
                        rt.feedbackUntil = nowMs + 4000u;
                    }
                    toastChanged = true;
                }
            }

            // DevMode + paynSprayTraceEnabled surgical Pay 'n' Spray observer start/stop hotkey (default NONE; menu closed).
            if (rt.cfg.devMode && rt.cfg.paynSprayTraceEnabled && rt.cfg.paynSprayObsKey > 0 &&
                rt.input.pollPaynSprayObsKey(rt.cfg.paynSprayObsKey, openNow)) {
                std::string pnsFb;
                (void)rt.togglePaynSprayObserver(pnsFb);
                if (!pnsFb.empty()) {
                    rt.model.setFeedback(std::move(pnsFb));
                    rt.feedbackUntil = nowMs + 5000u;
                }
                toastChanged = true;
            }

            // DevMode + phoneTraceEnabled Phone Trace -10s..+15s rolling window grab hotkey (default NONE; menu closed).
            if (rt.cfg.devMode && rt.cfg.phoneTraceEnabled && rt.cfg.phoneTraceKey > 0 &&
                rt.input.pollPhoneTraceKey(rt.cfg.phoneTraceKey, openNow)) {
                std::string ptFb;
                (void)rt.triggerPhoneTraceGrab(ptFb);
                if (!ptFb.empty()) {
                    rt.model.setFeedback(std::move(ptFb));
                    rt.feedbackUntil = nowMs + 5000u;
                }
                toastChanged = true;
            }

            // DevMode + combatTraceEnabled Combat + Weapon-Restriction Trace -10s..+15s grab/early-flush hotkey (default O; menu closed).
            if (rt.cfg.devMode && rt.cfg.combatTraceEnabled && rt.cfg.combatTraceKey > 0 &&
                rt.input.pollCombatTraceKey(rt.cfg.combatTraceKey, openNow)) {
                std::string ctFb;
                (void)rt.triggerCombatTraceGrab(ctFb);
                if (!ctFb.empty()) {
                    rt.model.setFeedback(std::move(ctFb));
                    rt.feedbackUntil = nowMs + 5000u;
                }
                toastChanged = true;
            }

            // 4 Hz read-only script-tick context snapshot for Combat/Weapon Trace (zero-cost when dormant).
            if (rt.cfg.devMode && rt.cfg.combatTraceEnabled && ct::isCombatTraceActive() && nowMs >= rt.ctLastSnapMs + 250u) {
                rt.ctLastSnapMs = nowMs;
                rt.pushCombatScriptSnap(/*includeWselQuery=*/false);
            }

            // Drain any asynchronous PhoneTrace / CombatTrace rolling-window notifications (DevMode only).
            if (rt.cfg.devMode) {
                std::string ptNote;
                while (pt::takePhoneTraceNotification(ptNote)) {
                    rt.host.log(VISE_LOG_INFO, "Kuro MDRenu [PhoneTrace]: " + ptNote);
                    rt.model.setFeedback(ptNote);
                    rt.feedbackUntil = nowMs + 5000u;
                    rt.showToast(ptNote, nowMs, 2800u);
                    toastChanged = true;
                }
                std::string ctNote;
                while (ct::takeCombatTraceNotification(ctNote)) {
                    rt.host.log(VISE_LOG_INFO, "Kuro MDRenu [CombatTrace]: " + ctNote);
                    rt.model.setFeedback(ctNote);
                    rt.feedbackUntil = nowMs + 5000u;
                    rt.showToast(ctNote, nowMs, 2800u);
                    toastChanged = true;
                }
            }

            // Core Kuro service: Focus (independent of Story Lock; keeps IS_SPECIAL_ABILITY_ENABLED)
            // + Criminal Profile locks (gated by Story Lock).
            // A load can leave temperament records readable after the player disappears.
            const bool locked = rt.service->characterLock(0) || rt.service->characterLock(1);
            rt.service->tick(static_cast<double>(nowMs) / 1000.0,
                             !locked || rt.pcApi.entityExists(rt.pcApi.playerPed()));

            // Tick live Do Not Disturb: pure official MISC goal-context suppression on
            // incoming-call child 0x61C1B6BF (zero hooks; auto-disengages on Story Lock / save reload).
            // Also keep PhoneTrace's read-only player/story context fresh (dndEnabled=false keeps H06
            // strictly observational while allowing player=1 tagging and Phone Auto-Grab on incoming rings).
            {
                const pc2::EntityRef plPed = rt.pcApi.playerPed();
                const bool inWorld = plPed.valid() && rt.pcApi.entityExists(plPed);
                const bool storyBlockedNow = rt.service->isStoryBlocked();
                if (rt.cfg.devMode && rt.cfg.phoneTraceEnabled && rt.ptBootstrapAttempted) {
                    pt::updatePhoneDndContext(/*dndEnabled=*/false, storyBlockedNow, inWorld,
                                              plPed.a, plPed.b, nowMs);
                }
                std::string dndLog;
                rt.phoneDndCtrl.tick(rt.phoneDndOps,
                                     {rt.cfg.phoneDnd, storyBlockedNow, inWorld},
                                     &dndLog);
                if (!dndLog.empty()) {
                    rt.host.log(VISE_LOG_INFO, "Kuro MDRenu [DnD]: " + dndLog);
                }
            }

            // Integrated PlayerControl (independent of Story Lock; menu-open feeds all-false input).
            pc2::InputState pcIn{};
            if (openNow) {
                rt.pcInput.reset();
            } else if (rt.coexistence.playerControlEligible() && rt.pcHost.enabled()) {
                pcIn = rt.pcInput.poll(rt.pcHost.config());
            }
            rt.pcHost.tick(rt.pcApi, pcIn, openNow, rt.coexistence.playerControlEligible(), true, nowMs);
            rt.syncVehiclePriority(nowMs);
            if (rt.coexistence.playerControlEligible()) {
                rt.coexistence.pcGuard().publishHandoff(rt.pcHost.controller().buildHandoff());
            }

            // Integrated CameraFix (gated by Story Lock; requires installed context + vehicle detours).
            if (rt.coexistence.cameraFixEligible() && rt.cameraDetoursReady()) {
                syncCameraHookPolicy(rt.cfController.config(), rt.service->storyLock());
                rt.cfController.tick(rt.cfBridge, g_cfEventRing, nowMs);
                const auto& camera = rt.cfController.config();
                if ((camera.enabled && camera.suppressVehicleCam) ||
                    (rt.cfg.devMode && rt.cfg.cameraTraceEnabled)) {
                    const auto cutscene = cf::sanitizeGuardState(
                        g_cfHookState.cachedCutsceneState.load(std::memory_order_acquire));
                    const auto ped = rt.pcApi.playerPed();
                    const bool inVehicle = ped.valid() && rt.pcApi.entityExists(ped) &&
                                           rt.pcApi.isPedInAnyVehicle(ped);
                    const auto story = cf::packJumpStory(nowMs, cutscene, rt.service->isStoryBlocked(), inVehicle);
                    g_cfHookState.jumpStory.store(story, std::memory_order_release);
                }
            }

            // Async 2-phase Bank Account seeding follow-up (per-item retry tracking; never duplicates accepted txs).
            if (rt.bankSeedPending && nowMs >= rt.bankSeedNextPollMs) {
                rt.bankSeedNextPollMs = nowMs + 150u;
                if (rt.service->isStoryBlocked()) {
                    rt.bankSeedPending = false;
                    rt.bankSeedTracker.reset();
                } else {
                    const kuro::BankUnlockReport follow = rt.unlockBackend.unlockBankAccountStep(
                        rt.cfg.unlocks.markPersist, rt.bankSeedTracker);
                    if (follow.ok && !follow.pendingFollowUp) {
                        rt.bankSeedPending = false;
                        rt.bankSeedTracker.reset();
                        rt.model.setFeedback(follow.detail);
                        rt.feedbackUntil = nowMs + 4000u;
                        rt.host.log(VISE_LOG_INFO, "Kuro MDRenu [Bank]: " + follow.detail);
                        rt.showToast("Bank account unlocked", nowMs, 2200u);
                        toastChanged = true;
                    } else if (nowMs >= rt.bankSeedDeadlineMs) {
                        rt.bankSeedPending = false;
                        rt.bankSeedTracker.reset();
                        const kuro::BankAccountStatus bs = rt.unlockBackend.queryBankStatus();
                        char endBuf[192];
                        std::snprintf(endBuf, sizeof(endBuf),
                                      "Bank seed timeout (accounts=%u, cashNodes=%u, balance=$%lld)",
                                      bs.accountsPresent, bs.cashNodesPresent, static_cast<long long>(bs.bankBalance));
                        rt.model.setFeedback(endBuf);
                        rt.feedbackUntil = nowMs + 4000u;
                        rt.host.log(VISE_LOG_WARN, std::string("Kuro MDRenu [Bank]: ") + endBuf);
                        rt.showToast(bs.ready() ? "Bank account unlocked" : "Bank seed timed out", nowMs, 2200u);
                        toastChanged = true;
                    }
                }
            }

            // Disabled (redundant with VISE): uncomment to restore No Restricted Areas tick.
            // rt.raEngine.tick(nowMs, rt.service->isStoryBlocked());

            // Saved Vehicles async spawn/appearance state machine (separate from registration).
            if (rt.savedVehCtrl && rt.savedVehCtrl->isBusy()) {
                bool svOk = false;
                std::string svFb;
                if (rt.savedVehCtrl->tick(nowMs, rt.service->isStoryBlocked(), svOk, svFb)) {
                    rt.host.log(svOk ? VISE_LOG_INFO : VISE_LOG_WARN, "Kuro MDRenu [SavedVeh]: " + svFb);
                    rt.model.setFeedback(svFb);
                    rt.feedbackUntil = nowMs + 5000u;
                    rt.showToast(svFb, nowMs, 3000u);
                    toastChanged = true;
                }
            }

            // Promoted live Game PnS script-VM registration follow-up poll.
            if (!rt.vehRegPnsDev.isBusy() && rt.vehRegPns.isBusy()) {
                bool pnsRegOk = false;
                std::string pnsRegFb;
                if (rt.vehRegPns.tickFollowUp(rt.target, nowMs, rt.service->isStoryBlocked(), pnsRegOk, pnsRegFb)) {
                    std::string finalFb;
                    rt.finalizeGamePnsRegReport(pnsRegOk, pnsRegFb, nowMs, finalFb);
                    rt.model.setFeedback(std::move(finalFb));
                    rt.feedbackUntil = nowMs + 5000u;
                    toastChanged     = true;
                }
            }

            // High-end registration follow-up poll.
            if (!rt.vehRegPns.isBusy() && rt.vehRegPnsDev.isBusy()) {
                bool pnsDevOk = false;
                std::string pnsDevFb;
                if (rt.vehRegPnsDev.tickFollowUp(rt.target, nowMs, rt.service->isStoryBlocked(), pnsDevOk, pnsDevFb)) {
                    std::string finalFb;
                    rt.finalizeGamePnsDevRegReport(pnsDevOk, pnsDevFb, nowMs, finalFb);
                    rt.model.setFeedback(std::move(finalFb));
                    rt.feedbackUntil = nowMs + 5000u;
                    toastChanged     = true;
                }
            }

            // Opt-in 15s read-only UNLOCK_IS_UNLOCKED poll capture auto-stop.
            if (rt.pollRecordingActive && nowMs >= rt.pollStopAtMs) {
                std::string pollFb;
                (void)rt.stopUnlockPollCapture(/*writeReport=*/true, pollFb);
                if (!pollFb.empty()) {
                    rt.model.setFeedback(std::move(pollFb));
                    rt.feedbackUntil = nowMs + 4000u;
                }
                toastChanged = true;
            }

            // DevMode read-only Pay 'n' Spray observer 180s safety auto-stop.
            if (rt.pnsObsActive && nowMs >= rt.pnsObsStartMs &&
                (nowMs - rt.pnsObsStartMs) >= kuro::kPaynSprayObserverMaxDurationMs) {
                std::string pnsFb;
                (void)rt.stopPaynSprayObserver(/*writeReport=*/true, /*teardownHooks=*/false, pnsFb);
                if (!pnsFb.empty()) {
                    rt.model.setFeedback(std::move(pnsFb));
                    rt.feedbackUntil = nowMs + 5000u;
                }
                toastChanged = true;
            }

            // DevMode + cameraTraceEnabled rolling -10s..+10s camera pre-roll & auto-grab sampler (zero overhead when disabled).
            if (rt.cfg.devMode && rt.cfg.cameraTraceEnabled) {
                if (!rt.camDiagObserversArmed) {
                    rt.armDevCameraObservers();
                }
                const kuro::CameraDiagSnapshot curSnap = rt.captureCameraDiagSnapshot(nowMs);
                const kuro::CameraRollingEvent ev = rt.camRolling.pushTick(curSnap, rt.cfg.cameraAutoGrab);
                if (ev == kuro::CameraRollingEvent::AutoTriggered) {
                    rt.host.log(VISE_LOG_INFO, "Kuro MDRenu [CamDiag]: auto-grab triggered (" + rt.camRolling.triggerReason() + ")");
                    rt.showToast("Auto-capturing camera (+10s)", nowMs, 2200u);
                    toastChanged = true;
                } else if (ev == kuro::CameraRollingEvent::ReadyToFlush) {
                    kuro::CameraRollingReportBundle bundle{};
                    if (rt.camRolling.takeReadyReport(bundle)) {
                        std::string traceFb;
                        (void)rt.writeRollingCameraReport(bundle, traceFb);
                        if (!traceFb.empty()) {
                            rt.model.setFeedback(std::move(traceFb));
                            rt.feedbackUntil = nowMs + 4000u;
                        }
                        toastChanged = true;
                    }
                }
            }
        }

        if (action.type != kuro::ActionType::None || wasOpen != openNow || toastChanged || (nowMs - rt.lastRefresh) >= 250u) {
            rt.lastRefresh = nowMs;
            refreshOverlay(rt, nowMs);
        }
    } catch (...) {
        // Never allow C++ exceptions to cross the VISE C ABI boundary.
    }
}

}  // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info) {
    try {
        if (!host || !info) return VISE_ERR_INVALID_ARG;
        constexpr uint32_t kMinHostApiV1_1Size =
            static_cast<uint32_t>(offsetof(vise_host_api_v1, resolve_native_name) + sizeof(host->resolve_native_name));
        if (host->abi_major != VISE_ABI_MAJOR || host->abi_minor < 1u || host->size < kMinHostApiV1_1Size) {
            return VISE_ERR_ABI_MISMATCH;
        }
        vise::Host api(host);
        if (g_runtime) return VISE_ERR_ALREADY_REGISTERED;
        if (!host->unregister_tick || !api.has_capability("script_tick")) return VISE_ERR_NOT_SUPPORTED;
        if (const vise_status_t status = vise::fill_info(info, kPluginName, kPluginVersion, kPluginAuthor); status != VISE_OK) {
            return status;
        }
        info->abi_minor = (host->abi_minor < static_cast<uint16_t>(VISE_ABI_MINOR))
                              ? host->abi_minor
                              : static_cast<uint16_t>(VISE_ABI_MINOR);

        const HMODULE module = selfModule();
        if (!module) return VISE_ERR_INTERNAL;
        const uint64_t ownerTag = reinterpret_cast<uint64_t>(module);
        const std::wstring dir  = moduleDirectory(module);
        const std::wstring ini  = dir + L"\\KuroMDRenu.ini";

        // Load unified INI (falls back to safe defaults with both integrated features OFF if missing/malformed).
        kuro::KuroConfig cfg{};
        std::string iniErr;
        const bool loadedIni = kuro::loadUnifiedConfigFile(ini, cfg, &iniErr);
        if (!loadedIni && iniErr != "INI file not found") {
            api.log(VISE_LOG_WARN, "Kuro MDRenu: KuroMDRenu.ini malformed at boot (" + iniErr + "); using safe defaults");
            cfg = kuro::KuroConfig{};
        }

        // Split target identity check: prefers VISE host->target_image() (supporting liquor worm Native
        // expanded mapped PE images), falling back to guarded VirtualQuery scan with HUSTLER2 .pcdata check.
        const mm::TargetImageMatch target = mm::locateAmericasImage(host);

        auto rt = std::make_unique<Runtime>(host, target, cfg);
        rt->lastDiskCfg = cfg;
        rt->pluginDir   = dir;
        rt->iniPath     = ini;
        rt->iniWatcher.observe(ini);

        if (!rt->coexistence.claimAtInit(ownerTag)) {
            api.log(VISE_LOG_WARN, "Kuro MDRenu: another copy already owns this process; standing by with zero hooks");
            rt->standbyDuplicate = true;
            g_runtime = std::move(rt);
            return VISE_OK;
        }

        // PhoneTrace V3 never installs detours inside VISE_PLUGIN_ENTRY (arms once on first
        // eligible live script tick only when explicitly opted in via phoneTraceEnabled or
        // KuroMDRenu-PhoneTrace.ini). Do Not Disturb v3 uses official goal-context natives (zero hooks).
        (void)rt->pcPriority.init();

        if (!rt->coexistence.playerControlEligible()) {
            rt->pcHost.setEnabled(false);
            api.log(VISE_LOG_WARN, "Kuro MDRenu: " + rt->coexistence.playerControlReason());
        }
        if (!rt->coexistence.cameraFixEligible()) {
            cf::Config disabledCf = rt->cfController.config();
            disabledCf.enabled    = false;
            rt->cfController.setConfig(disabledCf, nullptr);
            api.log(VISE_LOG_WARN, "Kuro MDRenu: " + rt->coexistence.cameraFixReason());
        }
        if (!target.cameraDetourMatched) {
            cf::Config disabledCf = rt->cfController.config();
            disabledCf.enabled    = false;
            rt->cfController.setConfig(disabledCf, nullptr);
        }

        // Reset shared CameraFix detour state; detours install ONCE on first eligible live script tick.
        g_cfEventRing.reset();
        g_cfHookState.shuttingDown.store(false, std::memory_order_release);
        g_cfHookState.origVehicleSetter.store(nullptr, std::memory_order_release);
        g_cfHookState.origHeadshotRegister.store(nullptr, std::memory_order_release);
        g_cfHookState.cachedCutsceneState.store(static_cast<uint8_t>(cf::GuardState::Unknown), std::memory_order_release);
        g_cfHookState.imageBase.store(target.cameraDetourMatched ? target.imageBase : 0u, std::memory_order_release);
        syncCameraHookPolicy(rt->cfController.config(), /*storyLock=*/true);

        // Reset opt-in DevMode camera trace observer state (zero hooks installed at boot).
        g_camCallRing.clear();
        g_recentCamCalls.clear();
        g_camTraceState.devModeActive.store(cfg.devMode && cfg.cameraTraceEnabled, std::memory_order_release);
        g_camTraceState.shuttingDown.store(false, std::memory_order_release);
        g_camTraceState.recording.store(false, std::memory_order_release);
        g_camTraceState.origForceCinRender.store(nullptr, std::memory_order_release);
        g_camTraceState.origAudioSlowmoAct.store(nullptr, std::memory_order_release);
        g_camTraceState.origAudioSlowmoDeact.store(nullptr, std::memory_order_release);
        g_camTraceState.origPlayBehaviourById.store(nullptr, std::memory_order_release);
        g_camTraceState.origPushBehaviourStack.store(nullptr, std::memory_order_release);
        g_camTraceState.imageBase.store(target.coreMatched ? target.imageBase : 0u, std::memory_order_release);

        // Reset opt-in DevMode Pay 'n' Spray observer state (zero hooks installed at boot).
        g_pnsEventRing.clear();
        g_pnsHookState.shuttingDown.store(false, std::memory_order_release);
        g_pnsHookState.recording.store(false, std::memory_order_release);
        g_pnsHookState.origInvAddOpInit.store(nullptr, std::memory_order_release);
        g_pnsHookState.origInvRemoveWork.store(nullptr, std::memory_order_release);
        g_pnsHookState.origTreeAddEntry.store(nullptr, std::memory_order_release);
        g_pnsHookState.origTreeAddRecurse.store(nullptr, std::memory_order_release);
        g_pnsHookState.origTreeAddValidate.store(nullptr, std::memory_order_release);
        g_pnsHookState.defSampleClaimed.store(false, std::memory_order_release);
        g_pnsHookState.defSampleReady.store(false, std::memory_order_release);
        g_pnsHookState.defSample = {};
        g_pnsHookState.imageBase.store(target.coreMatched ? target.imageBase : 0u, std::memory_order_release);

        // Lazy native bridge (does NOT probe natives during VISE_PLUGIN_ENTRY).
        rt->game    = kuro::makeViseGameBridge(host, target);
        rt->service = std::make_unique<kuro::FeatureService>(*rt->game, rt.get());
        rt->seedServiceSettings();
        {
            std::string svLoadErr;
            if (!rt->savedVehStore.loadFromPluginDir(std::filesystem::path(dir), svLoadErr)) {
                api.log(VISE_LOG_WARN, "Kuro MDRenu [SavedVeh]: " + svLoadErr);
            } else {
                api.log(VISE_LOG_INFO,
                        "Kuro MDRenu [SavedVeh]: loaded " + std::to_string(rt->savedVehStore.entries().size()) +
                            " saved vehicles (" + target.plateCompatDetail + ")");
            }
        }
        rt->overlay.setBannerPath(dir + L"\\assets\\kuro-banner.png");
        rt->lastRefresh = GetTickCount64();

        if (const vise_status_t status = api.register_tick(&onScriptTick, rt.get(), &rt->tick); status != VISE_OK) {
            rt->coexistence.release();
            return status;
        }

        char targetMeta[256]{};
        std::snprintf(targetMeta, sizeof(targetMeta),
                      "src=%s base=0x%llX mappedSize=0x%X hostSize=0x%X origSize=0x%X expanded=%d itemDbHostHook=%d unlockPoll=%d(hostHook=%d)",
                      target.verificationSource.empty() ? "none" : target.verificationSource.c_str(),
                      static_cast<unsigned long long>(target.imageBase),
                      target.sizeOfImage,
                      target.hostReportedImageSize,
                      target.originalImageSize,
                      target.expandedMappedImage ? 1 : 0,
                      target.itemDbHookedByHost ? 1 : 0,
                      target.unlockPollMatched ? 1 : 0,
                      target.unlockPollHookedByHost ? 1 : 0);

        api.log(VISE_LOG_INFO, "Kuro MDRenu v0.2.4 loaded (VISE ABI " +
                                   std::to_string(info->abi_major) + "." + std::to_string(info->abi_minor) + "): " +
                                   hotkeyLabel(cfg.hotkey) +
                                   " opens menu | hotwire=" + (cfg.hotwireKey > 0 ? hotkeyLabel(cfg.hotwireKey) : std::string("OFF")) +
                                   " | DevMode=" + (cfg.devMode ? std::string("ON") : std::string("OFF")) +
                                   " | Story Lock ON | " + targetMeta +
                                   " | target=" + target.detail + " | unlocks=" + target.unlockDetail +
                                   " | unlockPoll=" + target.unlockPollDetail +
                                   " | camDiag=" + target.cameraDiagDetail + " | vehReg=" + target.vehicleRegDetail +
                                   " | pnsObs=" + target.paynSprayObsDetail + " | scriptVm=" + target.scriptVmDetail);
        if (cfg.devMode) {
            api.log(VISE_LOG_WARN,
                    "Kuro MDRenu: DevMode is ON (combatTrace=" + std::string(cfg.combatTraceEnabled ? "ON" : "OFF") +
                        "[" + (cfg.combatTraceKey > 0 ? hotkeyLabel(cfg.combatTraceKey) : std::string("NONE")) + "]" +
                        ", cameraTrace=" + std::string(cfg.cameraTraceEnabled ? "ON" : "OFF") +
                        ", paynSprayTrace=" + std::string(cfg.paynSprayTraceEnabled ? "ON" : "OFF") +
                        ", phoneTrace=" + std::string(cfg.phoneTraceEnabled ? "ON" : "OFF") +
                        ", unlockTrace=" + std::string(cfg.unlockTraceEnabled ? "ON" : "OFF") +
                        ", vehicleDiag=" + std::string(cfg.vehicleDiagEnabled ? "ON" : "OFF") +
                        ") -- Don't report issues with this on unless told to do so.");
        }
        if (target.coreMatched && !target.cameraDetourMatched) {
            api.log(VISE_LOG_WARN, "Kuro MDRenu: " + target.cameraDetail);
        }

        g_runtime = std::move(rt);
        return VISE_OK;
    } catch (...) {
        return VISE_ERR_INTERNAL;
    }
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host) {
    try {
        if (!g_runtime) return;
        auto rt = std::move(g_runtime);
        const vise_host_api_v1* active = host ? host : rt->rawHost;

        // Combat + Weapon-Restriction Trace teardown while rt->ctHookBackend is still alive.
        {
            const ct::ShutdownReport ctTd = ct::shutdownCombatTrace();
            if (ctTd.attempted && (!ctTd.allUnregistered || !ctTd.drained || !ctTd.writerJoined)) {
                if (active) {
                    vise::Host(active).log(VISE_LOG_WARN, "Kuro MDRenu [CombatTrace]: " + ctTd.error);
                }
                (void)pinSelfModule();
            }
        }

        // PhoneTrace V3 teardown first while rt->ptHookBackend is still alive.
        {
            const pt::ShutdownReport ptTd = pt::shutdownPhoneTrace();
            if (ptTd.attempted && (!ptTd.allUnregistered || !ptTd.drained || !ptTd.writerJoined)) {
                if (active) {
                    vise::Host(active).log(VISE_LOG_WARN, "Kuro MDRenu [PhoneTrace]: " + ptTd.error);
                }
                if (!ptTd.allUnregistered || !ptTd.drained) {
                    (void)pinSelfModule();
                }
            }
        }

        if (active && vise_handle_valid(rt->tick)) {
            (void)vise::Host(active).unregister_tick(rt->tick);
            rt->tick = {};
        }

        rt->inputGuard.shutdown();
        rt->overlay.stop();

        // Tear down optional read-only unlock poll and DevMode camera trace observers if active before unloading.
        if (rt->savedVehCtrl && rt->savedVehCtrl->isBusy()) {
            rt->savedVehCtrl->cancel("Plugin unloading", true);
        }
        if (rt->vehRegPns.isBusy()) {
            rt->vehRegPns.cancel("Plugin unloading");
        }
        if (rt->vehRegPnsDev.isBusy()) {
            rt->vehRegPnsDev.cancel("Plugin unloading");
            if (kuro::shouldWriteGamePnsRegReport(rt->cfg.devMode, rt->vehRegPnsDev.session().hasBeforeSnap)) {
                std::string devFile;
                if (!kuro::pns_dev::writeDevRegFile(std::filesystem::path(rt->pluginDir), rt->cfg.devMode, rt->vehRegPnsDev.session(), devFile))
                    rt->host.log(VISE_LOG_WARN, "High-End cancellation report write failed");
            }
        }
        if (rt->pollRecordingActive || rt->unlockPollDetour.installed() || rt->unlockPollDetour.hasAllocatedTrampoline()) {
            std::string ignoredFb;
            (void)rt->stopUnlockPollCapture(/*writeReport=*/false, ignoredFb);
        }
        if (rt->pnsObsActive || rt->pnsHooksArmed || rt->hasAnyPnsTrampoline()) {
            std::string ignoredFb;
            (void)rt->stopPaynSprayObserver(/*writeReport=*/false, /*teardownHooks=*/true, ignoredFb);
        }
        if (rt->camDiagObserversArmed || rt->camRolling.capturing() || rt->hasAnyCamDiagTrampoline()) {
            rt->disarmDevCameraObservers();
        }

        // Upstream Kerosene v0.14.0 No Restricted Areas teardown (zero VISE native calls; pins DLL on incomplete restore).
        rt->raEngine.shutdown(/*processExit=*/false);

        // Two-phase CameraFix detour teardown: restore target bytes FIRST, drain, then free trampolines.
        const ShutdownSummary sum = teardownCameraDetoursSafely(*rt, 250u);

        // Clear and release vehicle priority slot before unloading so external input plugins resume immediately.
        rt->pcPriority.shutdown();

        // Publish PlayerControl and Goal-Context DnD reload handoffs if owned
        // (VISE disallows invoke_native during shutdown; hot-reload adopts or disarms
        // on the first live script tick, while full game exit runs 0x02A20F00 session cleanup).
        if (rt->coexistence.playerControlEligible()) {
            rt->coexistence.pcGuard().publishHandoff(rt->pcHost.controller().buildHandoff());
        }
        if (rt->coexistence.isKuroOwner()) {
            const kuro::dnd::PhoneDndReloadHandoff dndHandoff = rt->phoneDndCtrl.buildHandoff();
            const bool handoffPublished = kuro::dnd::publishDndReloadHandoff(dndHandoff);
            if (!dndHandoff.empty() && active) {
                char dndWarn[320];
                if (handoffPublished) {
                    std::snprintf(
                        dndWarn, sizeof(dndWarn),
                        "Kuro MDRenu [DnD]: unloading while ctx=0x%08X is active on tid=%u (VISE forbids invoke_native during shutdown; published reload handoff)",
                        dndHandoff.engagedHash, dndHandoff.ownerThreadId);
                } else {
                    std::snprintf(
                        dndWarn, sizeof(dndWarn),
                        "Kuro MDRenu [DnD]: unloading while ctx=0x%08X is active on tid=%u (VISE forbids invoke_native during shutdown; FAILED to publish reload handoff - reloaded generation will not inherit ownership)",
                        dndHandoff.engagedHash, dndHandoff.ownerThreadId);
                }
                vise::Host(active).log(VISE_LOG_WARN, dndWarn);
            }
        }

        rt->coexistence.release();

        if (active) {
            if (sum.allTargetsRestored && sum.drained && sum.allTrampolinesFreed) {
                vise::Host(active).log(VISE_LOG_INFO, "Kuro MDRenu v0.2.4 unloaded cleanly");
            } else {
                char warnBuf[256];
                std::snprintf(
                    warnBuf, sizeof(warnBuf),
                    "Kuro MDRenu v0.2.4: shutdown detour drain incomplete (targetsRestored=%d, drained=%d, remainingInFlight=%u, trampolinesFreed=%d, modulePinned=%d); retained trampolines to prevent UAF",
                    sum.allTargetsRestored ? 1 : 0,
                    sum.drained ? 1 : 0,
                    sum.remainingInFlight,
                    sum.allTrampolinesFreed ? 1 : 0,
                    sum.modulePinned ? 1 : 0);
                vise::Host(active).log(VISE_LOG_WARN, warnBuf);
            }
        }
    } catch (...) {
    }
}
