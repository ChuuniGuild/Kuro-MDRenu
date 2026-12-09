#pragma once

#include <cstdint>
#include "../../sdk/vise/vise.hpp"
#include "game_api.h"

namespace pc2 {

// Concrete IGameApi backed by VISE v0.3.2 C ABI 1.1 (`vise_host_api_v1`).
// Uses byte-verified 1.0.2.1 native IDs, full 64-bit model hashes, and optional VISE::_SHOW_HINT notifications.
class ViseGameApi final : public IGameApi {
public:
    explicit ViseGameApi(const vise_host_api_v1* host);

    void probeCapabilities();
    bool hasNatives() const noexcept { return host_.has_natives(); }

    const NativeCaps& caps() const override { return caps_; }

    EntityRef playerPed() override;
    bool      entityExists(EntityRef e) override;
    bool      isEntityDead(EntityRef e) override;

    bool      isPedRagdoll(EntityRef ped) override;
    void      setPedCanRagdoll(EntityRef ped, bool allow) override;
    bool      requestRagdoll(EntityRef ped, const RagdollRequestParams& params) override;

    void      unblockPedGetup(EntityRef ped) override;
    void      blockPedGetupForTime(EntityRef ped, int32_t ms) override;
    bool      isRagdollTimerActive(EntityRef ped) override;

    Vec3      gameplayCamRot() override;
    float     entitySpeed(EntityRef e) override;
    Vec3      entitySpeedVector(EntityRef e, bool relative) override;
    bool      isEntityInAir(EntityRef e) override;
    float     entityHeightAboveGround(EntityRef e) override;

    void      setEntityVelocity(EntityRef e, const Vec3& vel) override;
    void      freezeEntityPosition(EntityRef e, bool freeze) override;
    void      activatePhysics(EntityRef e) override;
    uint32_t  getEntityProofs(EntityRef e) override;
    void      setEntityProofs(EntityRef e, int32_t mask, bool extraProof) override;

    void      applyForce(EntityRef e,
                         int32_t forceType,
                         const Vec3& force,
                         const Vec3& offset,
                         int32_t bone,
                         bool isDirRel,
                         bool ignoreUpVec,
                         bool isForceRel) override;

    bool        isPedInAnyVehicle(EntityRef ped) override;
    EntityRef   vehiclePedIsUsing(EntityRef ped) override;
    uint64_t    entityModel(EntityRef e) override;
    ModelBounds modelDimensions(uint64_t modelHash) override;

    void      drawHudRect(float x, float y, float w, float h, uint32_t rgba) override;
    void      drawHudText(const char* utf8, float x, float y, float size, uint32_t rgba, int align) override;
    void      notify(const char* utf8) override;
    void      log(const char* utf8) override;

private:
    bool resolveExact(const char* canonicalName, uint64_t expectedHash) const noexcept;

    vise::Host host_;
    NativeCaps caps_{};
    uint64_t   hintNativeHash_ = 0u;
};

}  // namespace pc2
