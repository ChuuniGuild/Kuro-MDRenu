#include "vehicle_controller.h"

#include <algorithm>
#include <cstdio>

namespace pc2 {

namespace {

constexpr Vec3 kFallbackHalfExtents{0.9f, 2.0f, 0.7f};

}  // namespace

VehicleTelemetry VehicleController::telemetry() const {
    VehicleTelemetry t{};
    t.active         = active_;
    t.frozen         = frozen_;
    t.boundsFromGame = cachedFromGame_;
    t.halfExtents    = cachedExtents_;
    t.observedSpeed  = lastSpeed_;
    return t;
}

void VehicleController::fillHandoff(ReloadHandoff& out) const {
    if (frozen_ && frozenVehicle_.valid()) {
        out.frozenVehicle = frozenVehicle_;
    }
    if (proofOwned_ && proofVehicle_.valid()) {
        out.vehProofEntity       = proofVehicle_;
        out.vehSavedProofSetMask = savedProofSetMask_;
        out.hasVehSavedProof     = true;
    }
}

void VehicleController::recoverHandoff(IGameApi& api, const Config& cfg, const ReloadHandoff& h) {
    if (h.frozenVehicle.valid() && api.entityExists(h.frozenVehicle)) {
        api.freezeEntityPosition(h.frozenVehicle, false);
        if (cfg.verboseLog) {
            api.log("PlayerControl 2.1: unfroze leftover vehicle from previous generation");
        }
    }
    if (h.hasVehSavedProof && h.vehProofEntity.valid() && api.entityExists(h.vehProofEntity)) {
        api.setEntityProofs(h.vehProofEntity, h.vehSavedProofSetMask, false);
        if (cfg.verboseLog) {
            api.log("PlayerControl 2.1: restored leftover vehicle proofs from previous generation");
        }
    }
}

Vec3 VehicleController::resolveHalfExtents(IGameApi& api, EntityRef vehicle, bool& fromGameOut) {
    const uint64_t model = api.entityModel(vehicle);
    if (model != 0u && model == cachedModel_) {
        fromGameOut = cachedFromGame_;
        return cachedExtents_;
    }

    cachedModel_    = model;
    cachedExtents_  = kFallbackHalfExtents;
    cachedFromGame_ = false;

    if (model != 0u) {
        const ModelBounds b = api.modelDimensions(model);
        if (b.valid) {
            const Vec3 h = b.halfExtents();
            cachedExtents_ = {
                std::clamp(h.x, 0.35f, 8.0f),
                std::clamp(h.y, 0.50f, 15.0f),
                std::clamp(h.z, 0.30f, 6.0f),
            };
            cachedFromGame_ = true;
        }
    }

    fromGameOut = cachedFromGame_;
    return cachedExtents_;
}

void VehicleController::setFrozen(IGameApi& api, EntityRef vehicle, bool freeze) {
    if (freeze) {
        if (frozen_ && frozenVehicle_ != vehicle) {
            if (frozenVehicle_.valid() && api.entityExists(frozenVehicle_)) {
                api.freezeEntityPosition(frozenVehicle_, false);
            }
            frozen_        = false;
            frozenVehicle_ = {};
        }
        if (vehicle.valid() && api.entityExists(vehicle)) {
            api.setEntityVelocity(vehicle, {0.0f, 0.0f, 0.0f});
            api.freezeEntityPosition(vehicle, true);
            frozen_        = true;
            frozenVehicle_ = vehicle;
        }
    } else {
        if (frozen_) {
            if (frozenVehicle_.valid() && api.entityExists(frozenVehicle_)) {
                api.freezeEntityPosition(frozenVehicle_, false);
            }
            frozen_        = false;
            frozenVehicle_ = {};
        }
    }
}

void VehicleController::syncProof(IGameApi& api, const Config& cfg, EntityRef vehicle) {
    if (!cfg.vehicleImpactProof) {
        restoreProofIfOwned(api);
        return;
    }
    if (!vehicle.valid() || !api.caps().getEntityProofs || !api.caps().setEntityProofs) {
        return;
    }
    if (proofOwned_ && proofVehicle_ == vehicle) {
        return;
    }
    if (proofOwned_ && proofVehicle_ != vehicle) {
        restoreProofIfOwned(api);
    }

    const uint32_t currentGetMask = api.getEntityProofs(vehicle);
    savedProofSetMask_            = getProofsToSetMask(currentGetMask);
    api.setEntityProofs(vehicle, savedProofSetMask_ | kProofMaskCollisionOnly, false);
    proofOwned_   = true;
    proofVehicle_ = vehicle;
}

void VehicleController::restoreProofIfOwned(IGameApi& api) {
    if (!proofOwned_) return;
    if (proofVehicle_.valid() && api.entityExists(proofVehicle_)) {
        api.setEntityProofs(proofVehicle_, savedProofSetMask_, false);
    }
    proofOwned_        = false;
    proofVehicle_      = {};
    savedProofSetMask_ = 0;
}

void VehicleController::release(IGameApi& api, const Config& cfg) {
    setFrozen(api, {}, false);
    restoreProofIfOwned(api);
    if (active_ && cfg.verboseLog) {
        api.log("PlayerControl 2.1: vehicle control released cleanly (momentum preserved)");
    }
    active_    = false;
    vehicle_   = {};
    lastSpeed_ = 0.0f;
}

void VehicleController::applySpinCouple(IGameApi& api, const Config& cfg, EntityRef vehicle,
                                        const Vec3& force, const Vec3& armOffset) {
    // Pure torque couple (+F at +r, -F at -r -> zero net linear force).
    // Byte-verified (0x143C36EF1 -> 0x144DC3790 + vaddps): offset is added in world space (no entity rotation),
    // and isForceRel=true (0x143C36F01 -> 0x144DD13D0) scales force by vehicle mass.
    api.applyForce(vehicle, cfg.vehicleForceType,  force,  armOffset, 0, false, false, true);
    api.applyForce(vehicle, cfg.vehicleForceType, -force, -armOffset, 0, false, false, true);
}

void VehicleController::tick(IGameApi& api, const Config& cfg, const InputState& in, EntityRef vehicle, uint64_t nowMs) {
    if (!cfg.vehicleImpactProof && proofOwned_) {
        restoreProofIfOwned(api);
    }

    if (!cfg.vehicleEnabled || !vehicle.valid() || !api.entityExists(vehicle) || api.isEntityDead(vehicle)) {
        if (active_ || frozen_ || proofOwned_) {
            release(api, cfg);
        }
        return;
    }

    if (!in.activateHeld) {
        if (active_ || frozen_ || proofOwned_) {
            release(api, cfg);
        }
        return;
    }

    if (active_ && vehicle_ != vehicle) {
        release(api, cfg);
    }

    bool fromGame = false;
    const Vec3 extents = resolveHalfExtents(api, vehicle, fromGame);
    lastSpeed_ = api.entitySpeed(vehicle);

    if (!active_) {
        active_  = true;
        vehicle_ = vehicle;
        api.activatePhysics(vehicle);
        if (cfg.verboseLog) {
            char buf[160];
            std::snprintf(buf, sizeof(buf),
                          "PlayerControl 2.1: vehicle control active (bounds=%s halfExtents=%.2f,%.2f,%.2f)",
                          fromGame ? "model" : "fallback", extents.x, extents.y, extents.z);
            api.log(buf);
        }
    }

    syncProof(api, cfg, vehicle);

    if (in.freezeHeld) {
        setFrozen(api, vehicle, true);
        return;
    }
    if (frozen_) {
        setFrozen(api, vehicle, false);
        api.activatePhysics(vehicle);
    }

    const Vec3 camRot = api.gameplayCamRot();
    const float yawRad = cfg.camRotDegrees ? degreesToRadians(camRot.z) : camRot.z;
    const CameraBasis basis = horizontalBasisFromYaw(yawRad);
    constexpr Vec3 kUp{0.0f, 0.0f, 1.0f};

    // Generation-5 stacked speed multipliers: Shift (x3), Ctrl (x10), Shift+Ctrl (x30), plus optional slow.
    float scale = 1.0f;
    if (in.fastHeld)  scale *= cfg.vehicleFastScale;
    if (in.turboHeld) scale *= cfg.vehicleTurboScale;
    if (in.slowHeld)  scale *= cfg.vehicleSlowScale;

    if (in.spinHeld) {
        // Per-axis lever arms derived directly from GET_MODEL_DIMENSIONS half-extents:
        // roll uses width (extents.x), pitch uses length (extents.y), yaw uses mean radius.
        const float rollArm  = std::max(0.35f, extents.x);
        const float pitchArm = std::max(0.50f, extents.y);
        const float yawArm   = std::max(0.50f, 0.5f * (extents.x + extents.y));
        const float mag      = cfg.vehicleBaseForce * cfg.vehicleSpinScale * scale;

        // A/D -> yaw around world Z
        const float yawInput = (in.rightHeld ? 1.0f : 0.0f) - (in.leftHeld ? 1.0f : 0.0f);
        if (yawInput != 0.0f) {
            applySpinCouple(api, cfg, vehicle, basis.forward * (mag * yawInput), basis.right * yawArm);
        }

        // W/S -> pitch forward/back relative to camera
        const float pitchInput = (in.forwardHeld ? 1.0f : 0.0f) - (in.backHeld ? 1.0f : 0.0f);
        if (pitchInput != 0.0f) {
            applySpinCouple(api, cfg, vehicle, kUp * (mag * pitchInput), -basis.forward * pitchArm);
        }

        // X/Z (up/down) -> roll relative to camera
        const float rollInput = (in.upHeld ? 1.0f : 0.0f) - (in.downHeld ? 1.0f : 0.0f);
        if (rollInput != 0.0f) {
            applySpinCouple(api, cfg, vehicle, kUp * (mag * rollInput), basis.right * rollArm);
        }
        return;
    }

    Vec3 wish{};
    if (in.forwardHeld) wish = wish + basis.forward;
    if (in.backHeld)    wish = wish - basis.forward;
    if (in.rightHeld)   wish = wish + basis.right;
    if (in.leftHeld)    wish = wish - basis.right;
    wish = normalizeSafe(wish);

    Vec3 force = wish * (cfg.vehicleBaseForce * scale);
    if (in.upHeld)   force.z += cfg.vehicleVertForce * scale;
    if (in.downHeld) force.z -= cfg.vehicleVertForce * scale;

    if (in.hopPressed && cfg.vehicleHopForce > 0.0f && (nowMs - lastHopAtMs_) >= cfg.vehicleHopCooldown) {
        force.z += cfg.vehicleHopForce;
        lastHopAtMs_ = nowMs;
    }

    if (force.lengthSq() > 1e-6f) {
        // isForceRel=true (0x143C36F01 -> 0x144DD13D0) scales force by vehicle mass; without it
        // a 35 N push on a ~2,000 kg car produces <0.02 m/s^2 and cannot overcome gravity/friction.
        api.applyForce(vehicle, cfg.vehicleForceType, force, {0.0f, 0.0f, 0.0f}, 0, false, false, true);
    }
}

}  // namespace pc2
