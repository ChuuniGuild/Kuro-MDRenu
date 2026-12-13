#pragma once

#include <atomic>
#include <cstdint>
#include <string_view>

#include "../../sdk/vise/vise.hpp"
#include "policy.h"
#include "target_image.h"

namespace cf {

using VehicleSetterFn    = void(__fastcall*)(uint8_t);
using CutscenePredFn     = uint8_t(__fastcall*)();
using CamContextUpdateFn = void(__fastcall*)(void* ctx, uint32_t forceFlag, uint8_t allowStop);

struct ViseNativeCaps {
    bool isCinematicCamRendering     = false;
    bool triggerCinematicCamExit     = false;
    bool isCutscenePlaying           = false;
    bool forceCinematicVehicleCam    = false;
    bool isCinematicIdleCamRendering = false;
    bool isGameplayCamRendering      = false;
    bool isGameplayHintActive        = false;
    bool isVehicleCamRendering       = false;
    bool getGameplayCamFov           = false;
    bool getFinalRenderedCamFov      = false;
};

struct ExtendedCameraQuery {
    bool  hasCinRender    = false;
    bool  cinRender       = false;
    bool  hasCinIdle      = false;
    bool  cinIdle         = false;
    bool  hasGameplay     = false;
    bool  gameplay        = false;
    bool  hasHint         = false;
    bool  hint            = false;
    bool  hasVehRender    = false;
    bool  vehRender       = false;
    bool  hasGameplayFov  = false;
    float gameplayFov     = 0.0f;
    bool  hasFinalFov     = false;
    float finalFov        = 0.0f;
};

// Safe SEH-guarded memory readers for verified 1.0.2.1 read-only diagnostics/guards.
// readMissionStateGuarded returns GuardState::Unknown on null base or SEH fault (never fails open).
GuardState        readMissionStateGuarded(uintptr_t imageBase) noexcept;
CamForceFlags     readCamForceFlagsGuarded(uintptr_t imageBase) noexcept;
TimeScaleSnapshot readTimeScaleGuarded(uintptr_t imageBase) noexcept;
bool              readEntityRefGuarded(const EntityRef16* ptr, EntityRef16& out) noexcept;
bool              readCamContextFlagsGuarded(const void* ctx, uint8_t& flagsOut) noexcept;
bool              readCamContextHashGuarded(const void* ctx, uint32_t& hashOut) noexcept;
bool              clearCamContextActiveBitGuarded(void* ctx) noexcept;

class ViseBridge final : public IGameBridge {
public:
    ViseBridge(const vise_host_api_v1* rawHost,
               const TargetImageMatch& target,
               std::atomic<void*>* origVehicleSetter,
               std::atomic<uint8_t>* cachedCutsceneState) noexcept;

    bool hasNatives() const noexcept { return host_.has_natives(); }
    void probeNatives() noexcept;
    const ViseNativeCaps& nativeCaps() const noexcept { return caps_; }
    ExtendedCameraQuery queryExtendedCameraState();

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
