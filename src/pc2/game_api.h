#pragma once

#include <cstdint>
#include "types.h"

namespace pc2 {

struct NativeCaps {
    bool playerPedId            = false;
    bool doesEntityExist        = false;
    bool isEntityDead           = false;
    bool isPedRagdoll           = false;
    bool setPedCanRagdoll       = false;
    bool requestRagdollForPed   = false;
    bool unblockPedGetup        = false;
    bool blockPedGetupForTime   = false;
    bool isRagdollTimerActive   = false;
    bool getGameplayCamRot      = false;
    bool getEntitySpeed         = false;
    bool getEntitySpeedVector   = false;
    bool setEntityVelocity      = false;
    bool freezeEntityPosition   = false;
    bool getEntityProofs        = false;
    bool setEntityProofs        = false;
    bool applyForceToEntity     = false;
    bool isPedInAnyVehicle      = false;
    bool getVehiclePedIsUsing   = false;
    bool getEntityModel         = false;
    bool getModelDimensions     = false;
    bool isEntityInAir          = false;
    bool getEntityHeightAbove   = false;
    bool activatePhysics        = false;
    bool viseShowHint           = false;
};

struct ModelBounds {
    Vec3 min{};
    Vec3 max{};
    bool valid = false;

    Vec3 halfExtents() const {
        return {
            (max.x - min.x) * 0.5f,
            (max.y - min.y) * 0.5f,
            (max.z - min.z) * 0.5f,
        };
    }
};

// Pure abstract boundary between PlayerControl V2.1 core logic and the VISE / test runtime.
class IGameApi {
public:
    virtual ~IGameApi() = default;

    virtual const NativeCaps& caps() const = 0;

    virtual EntityRef playerPed() = 0;
    virtual bool      entityExists(EntityRef e) = 0;
    virtual bool      isEntityDead(EntityRef e) = 0;

    virtual bool      isPedRagdoll(EntityRef ped) = 0;
    virtual void      setPedCanRagdoll(EntityRef ped, bool allow) = 0;
    virtual bool      requestRagdoll(EntityRef ped, const RagdollRequestParams& params) = 0;

    virtual void      unblockPedGetup(EntityRef ped) = 0;
    virtual void      blockPedGetupForTime(EntityRef ped, int32_t ms) = 0;
    virtual bool      isRagdollTimerActive(EntityRef ped) = 0;

    virtual Vec3      gameplayCamRot() = 0;
    virtual float     entitySpeed(EntityRef e) = 0;
    virtual Vec3      entitySpeedVector(EntityRef e, bool relative) = 0;
    virtual bool      isEntityInAir(EntityRef e) = 0;
    virtual float     entityHeightAboveGround(EntityRef e) = 0;

    virtual void      setEntityVelocity(EntityRef e, const Vec3& vel) = 0;
    virtual void      freezeEntityPosition(EntityRef e, bool freeze) = 0;
    virtual void      activatePhysics(EntityRef e) = 0;
    virtual uint32_t  getEntityProofs(EntityRef e) = 0;
    virtual void      setEntityProofs(EntityRef e, int32_t mask, bool extraProof) = 0;

    virtual void      applyForce(EntityRef e,
                                 int32_t forceType,
                                 const Vec3& force,
                                 const Vec3& offset,
                                 int32_t bone,
                                 bool isDirRel,
                                 bool ignoreUpVec,
                                 bool isForceRel) = 0;

    virtual bool      isPedInAnyVehicle(EntityRef ped) = 0;
    virtual EntityRef vehiclePedIsUsing(EntityRef ped) = 0;
    virtual uint64_t  entityModel(EntityRef e) = 0;
    virtual ModelBounds modelDimensions(uint64_t modelHash) = 0;

    virtual void      drawHudRect(float x, float y, float w, float h, uint32_t rgba) = 0;
    virtual void      drawHudText(const char* utf8, float x, float y, float size, uint32_t rgba, int align) = 0;
    virtual void      notify(const char* utf8) = 0;
    virtual void      log(const char* utf8) = 0;
};

}  // namespace pc2
