#pragma once

#include <cstdint>
#include <string>

#include "cf/config.h"
#include "cf/policy.h"
#include "menu_model.h"
#include "pc2/config.h"
#include "pc2/controller.h"
#include "pc2/game_api.h"
#include "pc2/input.h"
#include "pc2/vehicle_priority.h"

namespace kuro {

// Maps Kuro's central Story Lock boolean to CameraFix's policy scope.
// Story Lock ON  -> cf::Scope::FreeRoam (blocks mission/cutscene/unknown).
// Story Lock OFF -> cf::Scope::Always   (allows during mission/cutscene/unknown).
inline constexpr cf::Scope effectiveCameraScope(bool storyLock) noexcept {
    return storyLock ? cf::Scope::FreeRoam : cf::Scope::Always;
}

// CameraFix requires an installed vehicle detour in addition to eligibility and anchor match.
// Cinematic natives alone NEVER make CameraFix available or enableable.
inline constexpr bool isCameraFixAvailable(bool eligible,
                                           bool standaloneConflict,
                                           bool anchorsMatched,
                                           bool detourInstalled) noexcept {
    return eligible && !standaloneConflict && anchorsMatched && detourInstalled;
}

// Builds the UI view and status label (Inactive / Active / Blocked / Disabled (standalone) / Unavailable)
// for CameraFix under the unified Story Lock model.
CameraFixView buildCameraFixView(bool eligible,
                                 bool standaloneConflict,
                                 bool anchorsMatched,
                                 bool detourInstalled,
                                 bool hasCinematicNatives,
                                 const cf::Config& cfg,
                                 bool storyLock,
                                 bool storyBlocked,
                                 const std::string& conflictDetail,
                                 const std::string& detourDetail,
                                 const std::string& detourFailureReason = {});

// Integrated PlayerControl host coordinator (independent of Story Lock).
// Enforces:
//   - default ON
//   - menu-open feeds all-false pc2::InputState so active holds release safely without snapping
//   - disabling cleanly releases active vehicle freeze/proofs and ragdoll proofs without snapping
//   - dead F10 HUD and standalone F9 reload are retired
class PlayerControlHost {
public:
    explicit PlayerControlHost(const pc2::Config& initialCfg = {}, bool initialEnabled = false);

    bool enabled() const noexcept { return enabled_; }
    void setEnabled(bool enabled) noexcept { enabled_ = enabled; }

    void setConfig(const pc2::Config& cfg);
    const pc2::Config& config() const noexcept { return controller_.config(); }

    void tick(pc2::IGameApi& api,
              const pc2::InputState& rawInput,
              bool menuOpen,
              bool eligible,
              bool liveNatives,
              uint64_t nowMs);

    void shutdown(pc2::IGameApi& api, uint64_t nowMs);

    PlayerControlView buildView(bool eligible,
                                bool standaloneConflict,
                                bool liveNatives,
                                bool menuOpen,
                                const std::string& conflictDetail) const;

    pc2::VehiclePriorityState computeVehiclePriority(bool menuOpen,
                                                     bool eligible,
                                                     bool liveNatives,
                                                     uint64_t nowMs) const noexcept;

    pc2::Controller&       controller() noexcept { return controller_; }
    const pc2::Controller& controller() const noexcept { return controller_; }

private:
    static pc2::Config sanitizeConfig(pc2::Config cfg) noexcept;

    pc2::Controller controller_;
    bool enabled_    = false;
    bool wasActive_  = false;
};

}  // namespace kuro
