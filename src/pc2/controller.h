#pragma once

#include <cstdint>
#include "config.h"
#include "game_api.h"
#include "input.h"
#include "loader_guard.h"
#include "ragdoll_session.h"
#include "vehicle_controller.h"

namespace pc2 {

// Top-level PlayerControl 2.1 coordinator.
// Routes Mouse3 cleanly between the on-foot ragdoll session (gen-4 underlying behavior, gen-5 controls)
// and the in-vehicle physics object controller, enforces unconditional seat protection (a seated ped
// is NEVER ragdolled even if vehicle control is disabled), and supports same-process reload handoff.
class Controller {
public:
    explicit Controller(Config cfg = {});

    void setConfig(const Config& cfg);
    const Config& config() const { return cfg_; }

    void tick(IGameApi& api, const InputState& in, uint64_t nowMs);
    void shutdown(IGameApi& api, uint64_t nowMs);

    ReloadHandoff buildHandoff() const;
    void          recoverHandoff(IGameApi& api, const ReloadHandoff& h);

    const RagdollSession&    ragdoll() const { return ragdoll_; }
    const VehicleController& vehicle() const { return vehicle_; }
    bool                     hudVisible() const { return hudVisible_; }
    bool                     lastInVehicle() const noexcept { return lastInVehicle_; }
    bool                     isToggleLatched() const noexcept { return toggleLatched_; }
    void                     resetToggle() noexcept { toggleLatched_ = false; }

private:
    void renderHud(IGameApi& api) const;

    Config            cfg_{};
    bool              hudVisible_          = true;
    bool              lastInVehicle_       = false;
    bool              hasPrevVehicleState_ = false;
    bool              toggleLatched_       = false;
    RagdollSession    ragdoll_{};
    VehicleController vehicle_{};
};

}  // namespace pc2
