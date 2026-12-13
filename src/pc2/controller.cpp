#include "controller.h"

#include <cstdio>

namespace pc2 {

Controller::Controller(Config cfg)
    : cfg_(cfg), hudVisible_(cfg.hudEnabled) {}

void Controller::setConfig(const Config& cfg) {
    cfg_        = cfg;
    hudVisible_ = cfg.hudEnabled;
    if (cfg_.activateMode != ActivateMode::Toggle) {
        toggleLatched_ = false;
    }
}

void Controller::shutdown(IGameApi& api, uint64_t nowMs) {
    ragdoll_.abortWithoutSnap(api, cfg_, nowMs);
    vehicle_.release(api, cfg_);
    lastInVehicle_       = false;
    hasPrevVehicleState_ = false;
    toggleLatched_       = false;
}

ReloadHandoff Controller::buildHandoff() const {
    ReloadHandoff h{};
    ragdoll_.fillHandoff(h);
    vehicle_.fillHandoff(h);
    return h;
}

void Controller::recoverHandoff(IGameApi& api, const ReloadHandoff& h) {
    ragdoll_.recoverHandoff(api, cfg_, h);
    vehicle_.recoverHandoff(api, cfg_, h);
}

void Controller::renderHud(IGameApi& api) const {
    if (!hudVisible_) return;

    char line[160] = {};
    if (vehicle_.isActive()) {
        const VehicleTelemetry vt = vehicle_.telemetry();
        std::snprintf(line, sizeof(line),
                      "PlayerControl 2.1 | Vehicle%s | spd=%.1f | bounds=%s",
                      vt.frozen ? " (FROZEN)" : "",
                      vt.observedSpeed,
                      vt.boundsFromGame ? "model" : "fallback");
    } else if (ragdoll_.isManaging()) {
        const RagdollTelemetry rt = ragdoll_.telemetry();
        if (rt.phase == RagdollPhase::Observing && rt.observedRagdoll) {
            std::snprintf(line, sizeof(line),
                          "PlayerControl 2.1 | Limp (N=cut) | ragdoll=yes | spd=%.1f",
                          rt.observedSpeed);
        } else {
            std::snprintf(line, sizeof(line),
                          "PlayerControl 2.1 | %s | ragdoll=%s | spd=%.1f | req=%u",
                          phaseName(rt.phase),
                          rt.observedRagdoll ? "yes" : "no",
                          rt.observedSpeed,
                          rt.submissionsThisHold);
        }
    } else {
        return;
    }

    api.drawHudRect(0.015f, 0.020f, 0.36f, 0.034f, 0x10141AD8u);
    api.drawHudText(line, 0.022f, 0.026f, 0.018f, 0xF2F5FAFFu, 0);
}

void Controller::tick(IGameApi& api, const InputState& in, uint64_t nowMs) {
    if (in.hudPressed) {
        hudVisible_ = !hudVisible_;
        if (cfg_.notifications) {
            api.notify(hudVisible_ ? "PlayerControl 2.1: HUD on" : "PlayerControl 2.1: HUD off");
        }
    }

    const EntityRef ped = api.playerPed();
    if (!ped.valid() || !api.entityExists(ped) || api.isEntityDead(ped)) {
        lastInVehicle_       = false;
        hasPrevVehicleState_ = false;
        toggleLatched_       = false;
        if (ragdoll_.isManaging()) ragdoll_.abortWithoutSnap(api, cfg_, nowMs);
        if (vehicle_.isActive())   vehicle_.release(api, cfg_);
        return;
    }

    // Seat check MUST NOT depend on cfg_.vehicleEnabled: a seated ped is NEVER ragdolled.
    // Query GET_VEHICLE_PED_IS_USING first (matching VISE vise-menu's proven path) and OR with
    // IS_PED_IN_ANY_VEHICLE so seat protection still holds during enter/exit transitions.
    const EntityRef veh = api.vehiclePedIsUsing(ped);
    const bool hasValidVeh = veh.valid() && api.entityExists(veh);
    const bool inVehicle   = hasValidVeh || api.isPedInAnyVehicle(ped);
    if (hasPrevVehicleState_ && (inVehicle != lastInVehicle_)) {
        // Clear toggle latch on enter/exit vehicle so toggling in a car never ragdolls you on foot (or vice versa).
        toggleLatched_ = false;
    }
    hasPrevVehicleState_ = true;
    lastInVehicle_       = inVehicle;

    InputState effective = in;
    if (cfg_.activateMode == ActivateMode::Toggle) {
        if (in.cutPressed) {
            toggleLatched_ = false;
        } else if (in.activatePressed) {
            toggleLatched_ = !toggleLatched_;
        }
        effective.activateHeld    = toggleLatched_;
        effective.activatePressed = in.activatePressed && toggleLatched_;
    } else {
        toggleLatched_ = false;
    }

    if (inVehicle) {
        if (ragdoll_.isManaging()) {
            ragdoll_.abortWithoutSnap(api, cfg_, nowMs);
        }
        if (cfg_.vehicleEnabled && hasValidVeh) {
            vehicle_.tick(api, cfg_, effective, veh, nowMs);
        } else {
            toggleLatched_ = false;
            if (vehicle_.isActive()) {
                vehicle_.release(api, cfg_);
            }
        }
    } else {
        if (vehicle_.isActive()) {
            vehicle_.release(api, cfg_);
        }
        ragdoll_.tick(api, cfg_, effective, ped, nowMs);
    }

    renderHud(api);
}

}  // namespace pc2
