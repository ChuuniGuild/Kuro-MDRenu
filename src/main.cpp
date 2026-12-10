#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <memory>
#include <string>

#include "../sdk/vise/vise.hpp"
#include "cf/config.h"
#include "cf/detour.h"
#include "cf/event_ring.h"
#include "cf/policy.h"
#include "cf/target_image.h"
#include "cf/types.h"
#include "cf/vise_bridge.h"
#include "coexistence.h"
#include "config.h"
#include "game_bridge.h"
#include "input.h"
#include "input_guard.h"
#include "integration.h"
#include "menu_model.h"
#include "overlay.h"
#include "pc2/input.h"
#include "pc2/vehicle_priority.h"
#include "pc2/vise_game_api.h"
#include "target_image.h"

#pragma intrinsic(_ReturnAddress)

namespace {

constexpr char kPluginName[]    = "Kuro MDRenu";
constexpr char kPluginVersion[] = "0.2.0";
constexpr char kPluginAuthor[]  = "Burgundy";

using HeadshotRegFn = void(__fastcall*)(const cf::EntityRef16*, uint8_t, uint8_t);

// Shared lock-free atomic state read inside CameraFix detours (no natives, no locks, no I/O).
struct CameraHookState {
    std::atomic<bool>      shuttingDown{false};
    std::atomic<uint32_t>  inFlight{0u};
    std::atomic<uintptr_t> imageBase{0u};
    std::atomic<void*>     origVehicleSetter{nullptr};
    std::atomic<void*>     origHeadshotRegister{nullptr};

    std::atomic<bool>    enabled{false};
    std::atomic<uint8_t> scope{static_cast<uint8_t>(cf::Scope::FreeRoam)};
    std::atomic<bool>    suppressVehicleCam{true};
    std::atomic<bool>    diagnostics{true};
    std::atomic<bool>    observeHeadshot{true};
    // Fail closed until the first successful script-tick cutscene query.
    std::atomic<uint8_t> cachedCutsceneState{static_cast<uint8_t>(cf::GuardState::Unknown)};
};

CameraHookState             g_cfHookState{};
cf::LockFreeEventRing<128u> g_cfEventRing{};

void syncCameraHookPolicy(const cf::Config& cfg, bool storyLock) noexcept {
    g_cfHookState.enabled.store(cfg.enabled, std::memory_order_release);
    g_cfHookState.scope.store(static_cast<uint8_t>(kuro::effectiveCameraScope(storyLock)), std::memory_order_release);
    g_cfHookState.suppressVehicleCam.store(cfg.suppressVehicleCam, std::memory_order_release);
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
}

// Optional transparent pass-through diagnostic observer on 0x143CDF8F0 (NEVER blocks).
void __fastcall detourHeadshotRegister(const cf::EntityRef16* pedRef,
                                       uint8_t arg2,
                                       uint8_t arg3) noexcept {
    CameraInFlightGuard guard{};
    void* rawOrig = g_cfHookState.origHeadshotRegister.load(std::memory_order_acquire);
    if (!rawOrig) return;
    auto orig = reinterpret_cast<HeadshotRegFn>(rawOrig);

    if (!g_cfHookState.shuttingDown.load(std::memory_order_acquire) &&
        g_cfHookState.diagnostics.load(std::memory_order_acquire) &&
        g_cfHookState.observeHeadshot.load(std::memory_order_acquire)) {
        const uintptr_t base = g_cfHookState.imageBase.load(std::memory_order_acquire);
        cf::EntityRef16 ped{};
        (void)cf::readEntityRefGuarded(pedRef, ped);

        cf::HookEvent ev{};
        ev.kind          = cf::HookEventKind::HeadshotRegister;
        ev.entityLo      = ped.lo;
        ev.entityHi      = ped.hi;
        ev.arg2          = arg2;
        ev.arg3          = arg3;
        ev.missionState  = cf::readMissionStateGuarded(base);
        ev.cutsceneState = cf::sanitizeGuardState(
            g_cfHookState.cachedCutsceneState.load(std::memory_order_acquire));
        ev.returnAddress = reinterpret_cast<uint64_t>(_ReturnAddress());
        ev.timestampMs   = GetTickCount64();
        (void)g_cfEventRing.tryPush(ev);
    }

    orig(pedRef, arg2, arg3);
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
    return slash == std::wstring::npos ? L"." : path.substr(0, slash);
}

bool queryFileWriteTime(const std::wstring& path, uint64_t& mtimeOut) noexcept {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return false;
    ULARGE_INTEGER uli{};
    uli.LowPart  = data.ftLastWriteTime.dwLowDateTime;
    uli.HighPart = data.ftLastWriteTime.dwHighDateTime;
    mtimeOut     = uli.QuadPart;
    return true;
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
          target(targetMatch),
          cfg(initialCfg),
          pcApi(raw),
          pcHost(initialCfg.playerControl, initialCfg.playerControlEnabled),
          cfBridge(raw, projectCameraTarget(targetMatch), &g_cfHookState.origVehicleSetter, &g_cfHookState.cachedCutsceneState),
          cfController(initialCfg.cameraFix) {}

    const vise_host_api_v1* rawHost = nullptr;
    vise::Host              host;
    vise_handle_t           tick{};
    bool                    standbyDuplicate = false;

    kuro::CoexistenceGuard  coexistence{};
    mm::TargetImageMatch    target{};
    kuro::KuroConfig        cfg{};
    kuro::KuroConfig        lastDiskCfg{};
    std::wstring            iniPath{};
    uint64_t                lastIniMtime     = 0u;
    uint64_t                lastWatchCheckMs = 0u;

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

    // Integrated CameraFix (gated by Story Lock; one-shot atomic near-relay detour)
    cf::ViseBridge          cfBridge;
    cf::CameraFixController cfController;
    cf::X64Detour           vehicleDetour{};
    cf::X64Detour           headshotDetour{};
    std::string             detourDetail        = "Not installed";
    std::string             detourFailureReason{};

    bool     probedLiveNatives     = false;
    bool     loggedOfflineStandby  = false;
    bool     cameraDetourAttempted = false;
    uint64_t lastRefresh           = 0u;
    uint64_t feedbackUntil         = 0u;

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
        return kuro::buildCameraFixView(
            coexistence.cameraFixEligible(),
            coexistence.cameraFixStandaloneConflict(),
            target.cameraDetourMatched,
            vehicleDetour.installed(),
            cfBridge.hasCinematicNatives(),
            cfController.config(),
            storyLock,
            storyBlocked,
            coexistence.cameraFixReason(),
            detourDetail,
            detourFailureReason);
    }

    bool toggleCameraFix(std::string& feedbackOut) override {
        if (!coexistence.cameraFixEligible()) {
            feedbackOut = coexistence.cameraFixReason().empty()
                ? "CameraFix disabled due to standalone conflict"
                : coexistence.cameraFixReason();
            return false;
        }
        if (!target.cameraDetourMatched) {
            feedbackOut = "CameraFix unavailable: detour anchors did not match";
            return false;
        }
        if (!vehicleDetour.installed()) {
            feedbackOut = !detourFailureReason.empty()
                ? ("CameraFix unavailable: vehicle detour failed (" + detourFailureReason + ")")
                : "CameraFix unavailable: atomic near-relay vehicle detour is not installed";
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
                   ? "CameraFix enabled (currently Blocked by Story Lock)"
                   : "CameraFix enabled (Active)")
            : "CameraFix disabled (Inactive; detour in pass-through)";
        return true;
    }

    bool toggleCameraFixSuppressVehicle(std::string& feedbackOut) override {
        cf::Config next        = cfController.config();
        next.suppressVehicleCam = !next.suppressVehicleCam;
        next.scope             = kuro::effectiveCameraScope(service->storyLock());
        cfController.setConfig(next, &cfBridge);
        syncCameraHookPolicy(next, service->storyLock());
        cfg.cameraFix.suppressVehicleCam = next.suppressVehicleCam;
        feedbackOut = next.suppressVehicleCam
            ? "CameraFix vehicle cinematic suppression ON"
            : "CameraFix vehicle cinematic suppression OFF";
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
            ? "CameraFix director exit backstop ON"
            : "CameraFix director exit backstop OFF";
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
            ? "CameraFix diagnostics ON"
            : "CameraFix diagnostics OFF";
        return true;
    }

    void onStoryLockChanged(bool storyLock) override {
        applyCameraPolicyToControllerAndHooks(storyLock);
    }

    bool reloadUnifiedConfig(std::string& feedbackOut) override {
        kuro::KuroConfig reloaded{};
        std::string err;
        if (!kuro::loadUnifiedConfigFile(iniPath, reloaded, &err)) {
            host.log(VISE_LOG_WARN, "Kuro MDRenu: config reload failed closed (" + err + "); keeping previous settings");
            feedbackOut = "Config reload failed (" + err + "); kept previous settings";
            return false;
        }
        (void)queryFileWriteTime(iniPath, lastIniMtime);

        const bool storyLock = service ? service->storyLock() : true;
        kuro::KuroConfig live = cfg;
        live.playerControlEnabled = pcHost.enabled();
        live.playerControl.vehicleEnabled = pcHost.config().vehicleEnabled;
        live.playerControl.releaseMode = pcHost.config().releaseMode;
        live.cameraFix = cfController.config();
        cfg = kuro::mergeUnifiedConfigReload(lastDiskCfg, reloaded, live);
        lastDiskCfg = reloaded;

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

        // CameraFix update (policy only — NEVER touches detours on reload, and NEVER enables without installed vehicle detour!)
        cf::Config nextCf = cfg.cameraFix;
        nextCf.enabled = kuro::isCameraFixAvailable(
                             coexistence.cameraFixEligible(),
                             coexistence.cameraFixStandaloneConflict(),
                             target.cameraDetourMatched,
                             vehicleDetour.installed()) &&
                         cfg.cameraFix.enabled;
        nextCf.scope    = kuro::effectiveCameraScope(storyLock);
        nextCf.hotkeyVk = 0;
        cfg.cameraFix.enabled = nextCf.enabled;
        cfController.setConfig(nextCf, &cfBridge);
        syncCameraHookPolicy(nextCf, storyLock);

        char stateBuf[320];
        std::snprintf(stateBuf, sizeof(stateBuf),
                      "Kuro MDRenu: reloaded KuroMDRenu.ini (PC=%s, CF=%s, vehicle type=%d base=%.2f vertical=%.2f, Story Lock=%s)",
                      pcHost.enabled() ? "ON" : "OFF", nextCf.enabled ? "ON" : "OFF",
                      cfg.playerControl.vehicleForceType, cfg.playerControl.vehicleBaseForce,
                      cfg.playerControl.vehicleVertForce, storyLock ? "ON" : "OFF");
        host.log(VISE_LOG_INFO, stateBuf);
        feedbackOut = stateBuf;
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
    const bool vehWasActive = rt.vehicleDetour.installed() || rt.vehicleDetour.hasAllocatedTrampoline();
    sum.hadInstalledDetour  = hsWasActive || vehWasActive;

    // Phase 2a: Restore original target bytes FIRST so zero new callers can enter relays/detours.
    bool hsRestored  = true;
    bool vehRestored = true;
    if (rt.headshotDetour.installed()) hsRestored = rt.headshotDetour.restoreTargetBytes();
    if (rt.vehicleDetour.installed())  vehRestored = rt.vehicleDetour.restoreTargetBytes();
    sum.allTargetsRestored = hsRestored && vehRestored;

    // Phase 2b: Drain in-flight callbacks AFTER target bytes are restored.
    if (sum.hadInstalledDetour || g_cfHookState.inFlight.load(std::memory_order_acquire) != 0u) {
        const bool drained    = cf::drainInFlight(g_cfHookState.inFlight, timeoutMs, 2u);
        sum.remainingInFlight = g_cfHookState.inFlight.load(std::memory_order_acquire);
        sum.drained           = drained && (sum.remainingInFlight == 0u);
    }

    // Phase 2c: ONLY if target bytes are restored AND inFlight == 0, null orig* and free trampolines.
    if (sum.allTargetsRestored && sum.drained) {
        bool hsFreed  = true;
        bool vehFreed = true;
        if (rt.headshotDetour.hasAllocatedTrampoline()) {
            hsFreed = rt.headshotDetour.releaseTrampoline(&g_cfHookState.origHeadshotRegister, &g_cfHookState.inFlight);
        }
        if (rt.vehicleDetour.hasAllocatedTrampoline()) {
            vehFreed = rt.vehicleDetour.releaseTrampoline(&g_cfHookState.origVehicleSetter, &g_cfHookState.inFlight);
        }
        sum.allTrampolinesFreed = hsFreed && vehFreed;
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

    if (vehOk) {
        rt.detourDetail = "Near-Relay 7B";
        rt.detourFailureReason.clear();
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "Kuro MDRenu [CameraFix]: vehicle detour installed (mode=%s, patchLen=%zu)",
                      cf::detourModeName(rt.vehicleDetour.mode()),
                      rt.vehicleDetour.patchLen());
        rt.host.log(VISE_LOG_INFO, buf);
    } else {
        rt.detourDetail        = "Failed closed";
        rt.detourFailureReason = vehErr.empty() ? "atomic near-relay patch unavailable" : vehErr;
        // Force integrated CameraFix OFF, skip optional headshot observer, and never run director actions.
        cf::Config disabledCf    = rt.cfController.config();
        disabledCf.enabled       = false;
        disabledCf.scope         = kuro::effectiveCameraScope(rt.service->storyLock());
        disabledCf.hotkeyVk      = 0;
        rt.cfg.cameraFix.enabled = false;
        rt.cfController.setConfig(disabledCf, &rt.cfBridge);
        syncCameraHookPolicy(disabledCf, rt.service->storyLock());
        rt.host.log(VISE_LOG_ERROR,
                    "Kuro MDRenu [CameraFix]: vehicle detour FAILED closed (" + rt.detourFailureReason +
                        "); CameraFix forced OFF and headshot observer skipped");
        return;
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

void refreshOverlay(Runtime& rt) {
    const kuro::FeatureView view = rt.service->snapshot();
    rt.model.rebuild(view);
    kuro::OverlaySnapshot snap;
    snap.open        = rt.model.open;
    snap.page        = rt.model.page;
    snap.selected    = rt.model.selected;
    snap.rows        = rt.model.rows;
    snap.feedback    = rt.model.feedback;
    snap.hotkeyLabel = hotkeyLabel(rt.cfg.hotkey);
    snap.status      = view.status;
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
                rt.pcApi.probeCapabilities();
                logPlayerCapabilities(rt.pcApi);
                rt.cfBridge.probeNatives();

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

                rt.host.log(VISE_LOG_INFO, "Kuro MDRenu v0.2.0: live VISE natives probed and submodules initialized");
            } else if (!rt.loggedOfflineStandby) {
                rt.loggedOfflineStandby = true;
                rt.host.log(VISE_LOG_INFO, "Kuro MDRenu v0.2.0: natives capability inactive (offline/standby mode; failing closed)");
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
        }
        if (rt.feedbackUntil && nowMs >= rt.feedbackUntil) {
            rt.model.feedback.clear();
            rt.feedbackUntil = 0u;
        }

        const bool openNow = rt.model.open;
        rt.inputGuard.update(openNow, rt.cfg.hotkey, nowMs, wasOpen && !openNow && menuIn.closeEsc);

        // Unified KuroMDRenu.ini auto-reload check (every 1000 ms; malformed reload fails closed).
        if ((nowMs - rt.lastWatchCheckMs) >= 1000u) {
            rt.lastWatchCheckMs = nowMs;
            uint64_t currentMtime = 0u;
            if (queryFileWriteTime(rt.iniPath, currentMtime) && currentMtime != rt.lastIniMtime) {
                rt.lastIniMtime = currentMtime;
                std::string reloadFb;
                (void)rt.reloadUnifiedConfig(reloadFb);
                if (!reloadFb.empty()) {
                    rt.model.setFeedback(std::move(reloadFb));
                    rt.feedbackUntil = nowMs + 4000u;
                }
            }
        }

        if (rt.probedLiveNatives) {
            // Core Kuro service: Focus (independent of Story Lock; keeps IS_SPECIAL_ABILITY_ENABLED)
            // + Criminal Profile locks (gated by Story Lock).
            rt.service->tick(static_cast<double>(nowMs) / 1000.0);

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

            // Integrated CameraFix (gated by Story Lock; requires installed vehicle detour).
            if (rt.coexistence.cameraFixEligible() && rt.vehicleDetour.installed()) {
                syncCameraHookPolicy(rt.cfController.config(), rt.service->storyLock());
                rt.cfController.tick(rt.cfBridge, g_cfEventRing, nowMs);
            }
        }

        if (action.type != kuro::ActionType::None || wasOpen != openNow || (nowMs - rt.lastRefresh) >= 250u) {
            rt.lastRefresh = nowMs;
            refreshOverlay(rt);
        }
    } catch (...) {
        // Never allow C++ exceptions to cross the VISE C ABI boundary.
    }
}

}  // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info) {
    try {
        vise::Host api(host);
        if (const vise_status_t status = api.check(); status != VISE_OK) return status;
        if (g_runtime) return VISE_ERR_ALREADY_REGISTERED;
        if (!host->unregister_tick || !api.has_capability("script_tick")) return VISE_ERR_NOT_SUPPORTED;
        if (const vise_status_t status = vise::fill_info(info, kPluginName, kPluginVersion, kPluginAuthor); status != VISE_OK) {
            return status;
        }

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

        // Split target identity check: 8 core anchors + 5 CameraFix detour anchors (13 total).
        const mm::TargetImageMatch target = mm::locateAmericasImage();

        auto rt = std::make_unique<Runtime>(host, target, cfg);
        rt->lastDiskCfg      = cfg;
        rt->iniPath          = ini;
        rt->lastWatchCheckMs = GetTickCount64();
        (void)queryFileWriteTime(ini, rt->lastIniMtime);

        if (!rt->coexistence.claimAtInit(ownerTag)) {
            api.log(VISE_LOG_WARN, "Kuro MDRenu: another copy already owns this process; standing by with zero hooks");
            rt->standbyDuplicate = true;
            g_runtime = std::move(rt);
            return VISE_OK;
        }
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

        // Lazy native bridge (does NOT probe natives during VISE_PLUGIN_ENTRY).
        rt->game    = kuro::makeViseGameBridge(host, target);
        rt->service = std::make_unique<kuro::FeatureService>(*rt->game, rt.get());
        rt->overlay.setBannerPath(dir + L"\\assets\\kuro-banner.png");
        rt->lastRefresh = GetTickCount64();

        if (const vise_status_t status = api.register_tick(&onScriptTick, rt.get(), &rt->tick); status != VISE_OK) {
            rt->coexistence.release();
            return status;
        }

        api.log(VISE_LOG_INFO, "Kuro MDRenu v0.2.0 loaded: " + hotkeyLabel(cfg.hotkey) +
                                   " opens menu | Story Lock ON | target=" + target.detail);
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

        if (active && vise_handle_valid(rt->tick)) {
            (void)vise::Host(active).unregister_tick(rt->tick);
            rt->tick = {};
        }

        rt->inputGuard.shutdown();
        rt->overlay.stop();

        // Two-phase CameraFix detour teardown: restore target bytes FIRST, drain, then free trampolines.
        const ShutdownSummary sum = teardownCameraDetoursSafely(*rt, 250u);

        // Clear and release vehicle priority slot before unloading so external input plugins resume immediately.
        rt->pcPriority.shutdown();

        // Publish PlayerControl reload handoff if owned (VISE disallows invoke_native during shutdown).
        if (rt->coexistence.playerControlEligible()) {
            rt->coexistence.pcGuard().publishHandoff(rt->pcHost.controller().buildHandoff());
        }

        rt->coexistence.release();

        if (active) {
            if (sum.allTargetsRestored && sum.drained && sum.allTrampolinesFreed) {
                vise::Host(active).log(VISE_LOG_INFO, "Kuro MDRenu v0.2.0 unloaded cleanly");
            } else {
                char warnBuf[256];
                std::snprintf(
                    warnBuf, sizeof(warnBuf),
                    "Kuro MDRenu v0.2.0: shutdown detour drain incomplete (targetsRestored=%d, drained=%d, remainingInFlight=%u, trampolinesFreed=%d, modulePinned=%d); retained trampolines to prevent UAF",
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
