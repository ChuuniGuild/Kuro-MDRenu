#pragma once

#include <string>
#include <unordered_map>
#include <vector>
#include "../src/pc2/game_api.h"

namespace pc2::test {

struct ForceCall {
    EntityRef entity{};
    int32_t   forceType = 0;
    Vec3      force{};
    Vec3      offset{};
    int32_t   bone = 0;
    bool      isDirRel = false;
    bool      ignoreUpVec = false;
    bool      isForceRel = false;
};

struct ProofCall {
    EntityRef entity{};
    int32_t   mask = 0;
    bool      extraProof = false;
};

struct CanRagdollCall {
    EntityRef ped{};
    bool      allow = false;
};

struct FreezeCall {
    EntityRef entity{};
    bool      freeze = false;
};

struct VelocityCall {
    EntityRef entity{};
    Vec3      vel{};
};

class FakeGameApi final : public IGameApi {
public:
    FakeGameApi() {
        caps_.playerPedId          = true;
        caps_.doesEntityExist      = true;
        caps_.isEntityDead         = true;
        caps_.isPedRagdoll         = true;
        caps_.setPedCanRagdoll     = true;
        caps_.requestRagdollForPed = true;
        caps_.unblockPedGetup      = true;
        caps_.blockPedGetupForTime = true;
        caps_.isRagdollTimerActive = true;
        caps_.getGameplayCamRot    = true;
        caps_.getEntitySpeed       = true;
        caps_.getEntitySpeedVector = true;
        caps_.setEntityVelocity    = true;
        caps_.freezeEntityPosition = true;
        caps_.getEntityProofs      = true;
        caps_.setEntityProofs      = true;
        caps_.applyForceToEntity   = true;
        caps_.isPedInAnyVehicle    = true;
        caps_.getVehiclePedIsUsing = true;
        caps_.getEntityModel       = true;
        caps_.getModelDimensions   = true;
        caps_.isEntityInAir        = true;
        caps_.getEntityHeightAbove = true;
        caps_.activatePhysics      = true;
        caps_.viseShowHint         = true;
    }

    // Controlled world state (uses a real 64-bit model hash to verify no 32-bit truncation)
    EntityRef ped{0x1001, 0x2001};
    EntityRef vehicle{0x3001, 0x4001};
    bool      pedExists          = true;
    bool      pedDead            = false;
    bool      pedRagdoll         = false;
    bool      pedInVehicle       = false;
    bool      vehicleUsingOnly   = false;
    bool      vehicleExists      = true;
    bool      vehicleDead        = false;
    bool      requestReturnValue = true;
    bool      ragdollTimerActive = false;
    bool      inAir              = false;
    float     heightAboveGround  = 0.0f;
    float     pedSpeed           = 0.0f;
    float     vehicleSpeed       = 0.0f;
    Vec3      camRot{};
    uint32_t  pedGetProofMask    = 0u;
    uint32_t  vehGetProofMask    = 0u;
    uint64_t  vehicleModelHash   = 0xABCD1234567890EFull;
    std::unordered_map<uint64_t, ModelBounds> modelBoundsMap;

    // Recorded calls
    std::vector<CanRagdollCall>        canRagdollCalls;
    std::vector<RagdollRequestParams>  requestCalls;
    std::vector<EntityRef>             unblockCalls;
    std::vector<int32_t>               blockGetupCalls;
    std::vector<ForceCall>             forceCalls;
    std::vector<ProofCall>             proofCalls;
    std::vector<FreezeCall>            freezeCalls;
    std::vector<EntityRef>             activatePhysicsCalls;
    std::vector<VelocityCall>          velocityCalls;
    std::vector<std::string>           hudTexts;
    std::vector<std::string>           notifications;
    std::vector<std::string>           logs;
    int                                hudRectCount = 0;

    void clearRecorded() {
        canRagdollCalls.clear();
        requestCalls.clear();
        unblockCalls.clear();
        blockGetupCalls.clear();
        forceCalls.clear();
        proofCalls.clear();
        freezeCalls.clear();
        activatePhysicsCalls.clear();
        velocityCalls.clear();
        hudTexts.clear();
        notifications.clear();
        logs.clear();
        hudRectCount = 0;
    }

    int countCanRagdoll(bool allowVal) const {
        int n = 0;
        for (const auto& c : canRagdollCalls) {
            if (c.allow == allowVal) ++n;
        }
        return n;
    }

    const NativeCaps& caps() const override { return caps_; }
    EntityRef playerPed() override { return ped; }
    bool entityExists(EntityRef e) override {
        if (e == ped) return pedExists;
        if (e == vehicle) return vehicleExists;
        return false;
    }
    bool isEntityDead(EntityRef e) override {
        if (e == ped) return pedDead;
        if (e == vehicle) return vehicleDead;
        return true;
    }
    bool isPedRagdoll(EntityRef p) override { return p == ped && pedRagdoll; }
    void setPedCanRagdoll(EntityRef p, bool allow) override { canRagdollCalls.push_back({p, allow}); }
    bool requestRagdoll(EntityRef, const RagdollRequestParams& params) override {
        requestCalls.push_back(params);
        return requestReturnValue;
    }
    void unblockPedGetup(EntityRef p) override { unblockCalls.push_back(p); }
    void blockPedGetupForTime(EntityRef, int32_t ms) override { blockGetupCalls.push_back(ms); }
    bool isRagdollTimerActive(EntityRef) override { return ragdollTimerActive; }
    Vec3 gameplayCamRot() override { return camRot; }
    float entitySpeed(EntityRef e) override {
        if (e == ped) return pedSpeed;
        if (e == vehicle) return vehicleSpeed;
        return 0.0f;
    }
    Vec3 entitySpeedVector(EntityRef e, bool) override { return {entitySpeed(e), 0.0f, 0.0f}; }
    bool isEntityInAir(EntityRef) override { return inAir; }
    float entityHeightAboveGround(EntityRef) override { return heightAboveGround; }
    void setEntityVelocity(EntityRef e, const Vec3& vel) override { velocityCalls.push_back({e, vel}); }
    void freezeEntityPosition(EntityRef e, bool freeze) override { freezeCalls.push_back({e, freeze}); }
    void activatePhysics(EntityRef e) override { activatePhysicsCalls.push_back(e); }
    uint32_t getEntityProofs(EntityRef e) override {
        if (e == ped) return pedGetProofMask;
        if (e == vehicle) return vehGetProofMask;
        return 0u;
    }
    void setEntityProofs(EntityRef e, int32_t mask, bool extraProof) override { proofCalls.push_back({e, mask, extraProof}); }
    void applyForce(EntityRef e, int32_t forceType, const Vec3& force, const Vec3& offset,
                    int32_t bone, bool isDirRel, bool ignoreUpVec, bool isForceRel) override {
        forceCalls.push_back({e, forceType, force, offset, bone, isDirRel, ignoreUpVec, isForceRel});
    }
    bool isPedInAnyVehicle(EntityRef) override { return pedInVehicle; }
    EntityRef vehiclePedIsUsing(EntityRef) override { return (pedInVehicle || vehicleUsingOnly) ? vehicle : EntityRef{}; }
    uint64_t entityModel(EntityRef e) override { return (e == vehicle) ? vehicleModelHash : 0u; }
    ModelBounds modelDimensions(uint64_t modelHash) override {
        auto it = modelBoundsMap.find(modelHash);
        return it == modelBoundsMap.end() ? ModelBounds{} : it->second;
    }
    void drawHudRect(float, float, float, float, uint32_t) override { ++hudRectCount; }
    void drawHudText(const char* utf8, float, float, float, uint32_t, int) override { hudTexts.emplace_back(utf8 ? utf8 : ""); }
    void notify(const char* utf8) override { notifications.emplace_back(utf8 ? utf8 : ""); }
    void log(const char* utf8) override { logs.emplace_back(utf8 ? utf8 : ""); }

private:
    NativeCaps caps_{};
};

}  // namespace pc2::test
