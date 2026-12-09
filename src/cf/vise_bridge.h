#pragma once

#include <atomic>
#include <cstdint>
#include <string_view>

#include "../../sdk/vise/vise.hpp"
#include "policy.h"
#include "target_image.h"

namespace cf {

using VehicleSetterFn = void(__fastcall*)(uint8_t);
using CutscenePredFn  = uint8_t(__fastcall*)();

struct ViseNativeCaps {
    bool isCinematicCamRendering  = false;
    bool triggerCinematicCamExit  = false;
    bool isCutscenePlaying        = false;
    bool forceCinematicVehicleCam = false;
};

// Safe SEH-guarded memory readers for verified 1.0.2.1 read-only diagnostics/guards.
// readMissionStateGuarded returns GuardState::Unknown on null base or SEH fault (never fails open).
GuardState        readMissionStateGuarded(uintptr_t imageBase) noexcept;
CamForceFlags     readCamForceFlagsGuarded(uintptr_t imageBase) noexcept;
TimeScaleSnapshot readTimeScaleGuarded(uintptr_t imageBase) noexcept;
bool              readEntityRefGuarded(const EntityRef16* ptr, EntityRef16& out) noexcept;

class ViseBridge final : public IGameBridge {
public:
    ViseBridge(const vise_host_api_v1* rawHost,
               const TargetImageMatch& target,
               std::atomic<void*>* origVehicleSetter,
               std::atomic<uint8_t>* cachedCutsceneState) noexcept;

    bool hasNatives() const noexcept { return host_.has_natives(); }
    void probeNatives() noexcept;
    const ViseNativeCaps& nativeCaps() const noexcept { return caps_; }

    // IGameBridge
    bool              isTargetMatched() const noexcept override { return target_.matched; }
    bool              isVehicleDetourInstalled() const noexcept override;
    bool              hasCinematicNatives() const noexcept override;
    GuardState        readMissionState() const noexcept override;
    GuardState        queryCutsceneState() override;
    CamForceFlags     readCamForceFlags() const noexcept override;
    TimeScaleSnapshot readTimeScale() const noexcept override;
    bool              isCinematicCamRendering() override;
    void              triggerCinematicCamExit() override;
    void              clearVehicleCamBitOnce() override;
    void              setCachedCutsceneState(GuardState state) noexcept override;
    void              log(std::string_view message) override;

private:
    bool resolveExact(const char* canonicalName, uint64_t expectedHash) const noexcept;

    vise::Host            host_;
    TargetImageMatch      target_;
    std::atomic<void*>*   origVehicleSetter_   = nullptr;
    std::atomic<uint8_t>* cachedCutsceneState_ = nullptr;
    ViseNativeCaps        caps_{};
};

}  // namespace cf
