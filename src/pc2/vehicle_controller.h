#pragma once

#include <cstdint>
#include "config.h"
#include "game_api.h"
#include "input.h"
#include "loader_guard.h"

namespace pc2 {

struct VehicleTelemetry {
    bool  active         = false;
    bool  frozen         = false;
    bool  boundsFromGame = false;
    Vec3  halfExtents{};
    float observedSpeed  = 0.0f;
};

// Ground-up Mouse3 vehicle physics object controller.
// Treats the occupied vehicle as the controllable physics object while keeping the ped seated
// (never calls ragdoll natives in a vehicle). Uses real GET_MODEL_DIMENSIONS per-axis half-extents
// (via full 64-bit model hashes) for balanced zero-net-force spin couples, preserves foreign proofs
// via GET_ENTITY_PROOFS bijection, and guarantees unfreeze on release/exit/shutdown/reload handoff.
class VehicleController {
public:
    void tick(IGameApi& api, const Config& cfg, const InputState& in, EntityRef vehicle, uint64_t nowMs);
    void release(IGameApi& api, const Config& cfg);

    void fillHandoff(ReloadHandoff& out) const;
    void recoverHandoff(IGameApi& api, const Config& cfg, const ReloadHandoff& h);

    bool             isActive() const { return active_; }
    VehicleTelemetry telemetry() const;

private:
    Vec3 resolveHalfExtents(IGameApi& api, EntityRef vehicle, bool& fromGameOut);
    void applySpinCouple(IGameApi& api, const Config& cfg, EntityRef vehicle, const Vec3& force, const Vec3& armOffset);
    void setFrozen(IGameApi& api, EntityRef vehicle, bool freeze);
    void syncProof(IGameApi& api, const Config& cfg, EntityRef vehicle);
    void restoreProofIfOwned(IGameApi& api);

    bool      active_            = false;
    EntityRef vehicle_{};
    bool      frozen_            = false;
    EntityRef frozenVehicle_{};
    bool      proofOwned_        = false;
    EntityRef proofVehicle_{};
    int32_t   savedProofSetMask_ = 0;
    uint64_t  lastHopAtMs_       = 0;

    uint64_t  cachedModel_       = 0u;
    Vec3      cachedExtents_{0.9f, 2.0f, 0.7f};
    bool      cachedFromGame_    = false;
    float     lastSpeed_         = 0.0f;
};

}  // namespace pc2
