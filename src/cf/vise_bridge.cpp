#include "vise_bridge.h"

#include <windows.h>

#include <cmath>

namespace cf {

GuardState readMissionStateGuarded(uintptr_t imageBase) noexcept {
    if (imageBase == 0u) return GuardState::Unknown;
    __try {
        const auto* ptr = reinterpret_cast<const volatile uint8_t*>(
            imageBase + static_cast<uintptr_t>(kRvaMissionFlagByte));
        return (*ptr) != 0u ? GuardState::Active : GuardState::Inactive;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GuardState::Unknown;
    }
}

CamForceFlags readCamForceFlagsGuarded(uintptr_t imageBase) noexcept {
    CamForceFlags out{};
    if (imageBase == 0u) return out;
    __try {
        const auto* mgrSlot = reinterpret_cast<const volatile uintptr_t*>(
            imageBase + static_cast<uintptr_t>(kRvaCamMgrSingletonPtr));
        const uintptr_t mgr = *mgrSlot;
        if (mgr == 0u) return out;

        const auto* bytes = reinterpret_cast<const volatile uint8_t*>(mgr);
        out.byte3F6 = bytes[kCamMgrOff3F6];
        out.byte3F7 = bytes[kCamMgrOff3F7];
        out.byte3F9 = bytes[kCamMgrOff3F9];
        out.valid   = true;
        return out;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return {};
    }
}

TimeScaleSnapshot readTimeScaleGuarded(uintptr_t imageBase) noexcept {
    TimeScaleSnapshot out{};
    if (imageBase == 0u) return out;
    __try {
        const auto* reqPtr = reinterpret_cast<const volatile float*>(
            imageBase + static_cast<uintptr_t>(kRvaRequestedTimeScale));
        const auto* effPtr = reinterpret_cast<const volatile float*>(
            imageBase + static_cast<uintptr_t>(kRvaEffectiveTimeScale));
        const float req = *reqPtr;
        const float eff = *effPtr;
        if (std::isfinite(req) && std::isfinite(eff)) {
            out.requested = req;
            out.effective = eff;
            out.valid     = true;
        }
        return out;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return {};
    }
}

bool readEntityRefGuarded(const EntityRef16* ptr, EntityRef16& out) noexcept {
    out = {};
    if (!ptr) return false;
    __try {
        out.lo = ptr->lo;
        out.hi = ptr->hi;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = {};
        return false;
    }
}

namespace {

GuardState callCutscenePredGuarded(uintptr_t fnAddr) noexcept {
    if (fnAddr == 0u) return GuardState::Unknown;
    __try {
        auto fn = reinterpret_cast<CutscenePredFn>(fnAddr);
        return fn() != 0u ? GuardState::Active : GuardState::Inactive;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GuardState::Unknown;
    }
}

void callVehicleSetterGuarded(void* fnAddr, uint8_t value) noexcept {
    if (!fnAddr) return;
    __try {
        auto fn = reinterpret_cast<VehicleSetterFn>(fnAddr);
        fn(value);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

}  // namespace

ViseBridge::ViseBridge(const vise_host_api_v1* rawHost,
                       const TargetImageMatch& target,
                       std::atomic<void*>* origVehicleSetter,
                       std::atomic<uint8_t>* cachedCutsceneState) noexcept
    : host_(rawHost),
      target_(target),
      origVehicleSetter_(origVehicleSetter),
      cachedCutsceneState_(cachedCutsceneState) {}

bool ViseBridge::resolveExact(const char* canonicalName, uint64_t expectedHash) const noexcept {
    if (!host_.has_natives()) return false;
    uint64_t resolved = 0u;
    const vise_status_t st = host_.resolve_native_name(canonicalName, &resolved);
    if (st == VISE_OK) {
        return resolved == expectedHash;
    }
    // Allow hash-addressed dispatch if native map renamed an underscore native while keeping hash.
    return st == VISE_ERR_NOT_FOUND;
}

void ViseBridge::probeNatives() noexcept {
    caps_ = {};
    if (!host_.has_natives()) return;

    caps_.isCinematicCamRendering =
        resolveExact("CAMERA::IS_CINEMATIC_CAM_RENDERING", kNatIsCinematicCamRendering);
    caps_.triggerCinematicCamExit =
        resolveExact("CAMERA::_TRIGGER_CINEMATIC_CAM_EXIT", kNatTriggerCinematicCamExit);
    caps_.isCutscenePlaying =
        resolveExact("ANIMSCENE::_IS_CUTSCENE_PLAYING", kNatIsCutscenePlaying);
    caps_.forceCinematicVehicleCam =
        resolveExact("CAMERA::_FORCE_CINEMATIC_VEHICLE_CAM", kNatForceCinematicVehicleCam);
}

bool ViseBridge::isVehicleDetourInstalled() const noexcept {
    return origVehicleSetter_ != nullptr &&
           origVehicleSetter_->load(std::memory_order_acquire) != nullptr;
}

bool ViseBridge::hasCinematicNatives() const noexcept {
    return host_.has_natives() && caps_.isCinematicCamRendering && caps_.triggerCinematicCamExit;
}

GuardState ViseBridge::readMissionState() const noexcept {
    return target_.matched ? readMissionStateGuarded(target_.imageBase) : GuardState::Unknown;
}

GuardState ViseBridge::queryCutsceneState() {
    if (host_.has_natives() && caps_.isCutscenePlaying) {
        vise::NativeCall call;
        if (host_.invoke_native(kNatIsCutscenePlaying, call) == VISE_OK) {
            return (call.return_u64(0u) & 0xFFull) != 0u
                ? GuardState::Active
                : GuardState::Inactive;
        }
        // Native query failed: fail closed rather than guessing Inactive.
        return GuardState::Unknown;
    }
    if (target_.matched) {
        return callCutscenePredGuarded(target_.va(kRvaCutscenePredicate));
    }
    return GuardState::Unknown;
}

CamForceFlags ViseBridge::readCamForceFlags() const noexcept {
    return target_.matched ? readCamForceFlagsGuarded(target_.imageBase) : CamForceFlags{};
}

TimeScaleSnapshot ViseBridge::readTimeScale() const noexcept {
    return target_.matched ? readTimeScaleGuarded(target_.imageBase) : TimeScaleSnapshot{};
}

bool ViseBridge::isCinematicCamRendering() {
    if (!host_.has_natives() || !caps_.isCinematicCamRendering) return false;
    vise::NativeCall call;
    if (host_.invoke_native(kNatIsCinematicCamRendering, call) != VISE_OK) return false;
    return (call.return_u64(0u) & 0xFFull) != 0u;
}

void ViseBridge::triggerCinematicCamExit() {
    if (!host_.has_natives() || !caps_.triggerCinematicCamExit) return;
    vise::NativeCall call;
    (void)host_.invoke_native(kNatTriggerCinematicCamExit, call);
}

void ViseBridge::clearVehicleCamBitOnce() {
    if (!origVehicleSetter_) return;
    void* orig = origVehicleSetter_->load(std::memory_order_acquire);
    if (!orig) return;
    callVehicleSetterGuarded(orig, 0u);
}

void ViseBridge::setCachedCutsceneState(GuardState state) noexcept {
    if (cachedCutsceneState_) {
        cachedCutsceneState_->store(static_cast<uint8_t>(state), std::memory_order_release);
    }
}

void ViseBridge::log(std::string_view message) {
    host_.log(VISE_LOG_INFO, message);
}

}  // namespace cf
