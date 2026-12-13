#include "vise_game_api.h"

#include <array>
#include <cmath>
#include <cstring>
#include <string_view>
#include <windows.h>
#include <cstdio>

namespace pc2 {

namespace {

// Verified Americas / Sun VIulcan 1.0.2.1 (Helios 4.2 build 1794606036) native IDs (R98/R99 byte-traced & VISE natives.1.0.2.1.json-checked).
// NOTE: 0x27306B56B7FA2D4E is deliberately NOT used; on this build it is VI_GET_ENTITY_BONE_POSITION_PACKED.
constexpr uint64_t kNatPlayerPedId          = 0x6471F11FF69D8A77ull;  // 0 -> Entity (2 cells)
constexpr uint64_t kNatDoesEntityExist      = 0xD1F0E9882BD42914ull;  // 2 -> bool
constexpr uint64_t kNatIsEntityDead         = 0x18AFB44582A4E077ull;  // 2 -> bool
constexpr uint64_t kNatIsPedRagdoll         = 0xA7E3A4AAB81B1688ull;  // 2 -> bool
constexpr uint64_t kNatSetPedCanRagdoll     = 0xA95AB1D54ED7C88Full;  // 3 -> void
constexpr uint64_t kNatRequestRagdollForPed = 0x54B629567F80CD9Aull;  // 3 -> bool
constexpr uint64_t kNatUnblockPedGetup      = 0x6D7347397E589D74ull;  // 2 -> void
constexpr uint64_t kNatBlockPedGetupForTime = 0xC3085EDD7CED87A3ull;  // 3 -> void
constexpr uint64_t kNatIsRagdollTimerActive = 0x65E43BCA5614451Full;  // 2 -> bool
constexpr uint64_t kNatGetGameplayCamRot    = 0xA7D6A859FDAD2D4Aull;  // 1 -> Vec3 (radians)
constexpr uint64_t kNatGetEntitySpeed       = 0x5ACC207E04945AEFull;  // 2 -> float
constexpr uint64_t kNatGetEntitySpeedVector = 0x95BE623A0D24F67Eull;  // 3 -> Vec3 (entity + bool)
constexpr uint64_t kNatSetEntityVelocity    = 0x91692E90E3664484ull;  // 4 -> void
constexpr uint64_t kNatFreezeEntityPosition = 0x294E68AB82610485ull;  // 3 -> void
constexpr uint64_t kNatGetEntityProofs      = 0x05EF7715930F2528ull;  // 2 -> uint32
constexpr uint64_t kNatSetEntityProofs      = 0x9076F4470511F663ull;  // 4 -> void
constexpr uint64_t kNatApplyForceToEntity   = 0xCCC0F63B0EA170A2ull;  // 13 -> void
constexpr uint64_t kNatIsPedInAnyVehicle    = 0xE2DA35F466854298ull;  // 5 -> bool
constexpr uint64_t kNatGetVehiclePedIsUsing = 0xE5D157829F6B52FEull;  // 3 -> Entity (2 cells)
constexpr uint64_t kNatGetEntityModel       = 0x6DEF2C9A2589560Cull;  // 2 -> uint64 (MM3-64 model hash)
constexpr uint64_t kNatGetModelDimensions   = 0x2FAB58182347222Aull;  // 3 -> void (u64 model, ptr min, ptr max)
constexpr uint64_t kNatIsEntityInAir        = 0xB68DFF497791C813ull;  // 2 -> bool
constexpr uint64_t kNatGetEntityHeightAbove = 0x5F709C16F2C4A451ull;  // 3 -> float
constexpr uint64_t kNatActivatePhysics      = 0x0F1DF8CF8EFCEE52ull;  // 2 -> void (PHYSICS::ACTIVATE_PHYSICS)

struct alignas(16) AlignedVec4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;
};

static_assert(sizeof(AlignedVec4) == 16, "AlignedVec4 must be 16 bytes");
static_assert(alignof(AlignedVec4) == 16, "AlignedVec4 must be 16-byte aligned");

inline void pushEntity(vise::NativeCall& call, EntityRef e) noexcept {
    call.push_handle({e.a, e.b});
}

inline void pushVec3(vise::NativeCall& call, const Vec3& v) noexcept {
    call.push_vec3({v.x, v.y, v.z});
}

inline void pushPtr(vise::NativeCall& call, const void* p) noexcept {
    call.push_u64(reinterpret_cast<uint64_t>(p));
}

inline bool readBool(const vise::NativeCall& call) noexcept {
    return (call.return_u64(0u) & 0xFFull) != 0u;
}

inline EntityRef readEntity(const vise::NativeCall& call) noexcept {
    const vise::NativeHandle h = call.return_handle(0u);
    return {h.lo, h.hi};
}

inline Vec3 readVec3(const vise::NativeCall& call) noexcept {
    const vise::Vec3 v = call.return_vec3(0u);
    return {v.x, v.y, v.z};
}

// VISE::_SHOW_HINT rejects control characters (< 0x20 or 0x7F) and caps text at 255 bytes.
void sanitizeHintText(const char* src, std::array<char, 256>& dst) noexcept {
    dst.fill('\0');
    if (!src) return;
    std::size_t out = 0u;
    for (std::size_t i = 0u; src[i] != '\0' && out < 255u; ++i) {
        const unsigned char c = static_cast<unsigned char>(src[i]);
        if (c < 0x20u || c == 0x7Fu) {
            dst[out++] = ' ';
        } else {
            dst[out++] = static_cast<char>(c);
        }
    }
    dst[out] = '\0';
}

}  // namespace

ViseGameApi::ViseGameApi(const vise_host_api_v1* host)
    : host_(host) {}

bool ViseGameApi::resolveExact(const char* canonicalName, uint64_t expectedHash) const noexcept {
    if (!host_.has_natives()) return false;
    uint64_t resolved = 0u;
    const vise_status_t st = host_.resolve_native_name(canonicalName, &resolved);
    if (st == VISE_OK) {
        return resolved == expectedHash;
    }
    // If a newer VISE native map renames an underscore native while keeping the same 64-bit hash,
    // allow hash-addressed dispatch (invoke_native still safely returns VISE_ERR_NOT_FOUND if absent).
    return st == VISE_ERR_NOT_FOUND;
}

void ViseGameApi::probeCapabilities() {
    caps_           = {};
    hintNativeHash_ = 0u;
    if (!host_.has_natives()) return;

    caps_.playerPedId          = resolveExact("PLAYER::PLAYER_PED_ID", kNatPlayerPedId);
    caps_.doesEntityExist      = resolveExact("ENTITY::DOES_ENTITY_EXIST", kNatDoesEntityExist);
    caps_.isEntityDead         = resolveExact("ENTITY::IS_ENTITY_DEAD", kNatIsEntityDead);
    caps_.isPedRagdoll         = resolveExact("PED::IS_PED_RAGDOLL", kNatIsPedRagdoll);
    caps_.setPedCanRagdoll     = resolveExact("PED::SET_PED_CAN_RAGDOLL", kNatSetPedCanRagdoll);
    caps_.requestRagdollForPed = resolveExact("PED::_REQUEST_RAGDOLL_FOR_PED", kNatRequestRagdollForPed);
    caps_.unblockPedGetup      = resolveExact("PED::_UNBLOCK_PED_GETUP", kNatUnblockPedGetup);
    caps_.blockPedGetupForTime = resolveExact("PED::_BLOCK_PED_GETUP_FOR_TIME", kNatBlockPedGetupForTime);
    caps_.isRagdollTimerActive = resolveExact("PED::_IS_RAGDOLL_TIMER_ACTIVE_FOR_PED", kNatIsRagdollTimerActive);
    caps_.getGameplayCamRot    = resolveExact("CAMERA::GET_GAMEPLAY_CAM_ROT", kNatGetGameplayCamRot);
    caps_.getEntitySpeed       = resolveExact("ENTITY::GET_ENTITY_SPEED", kNatGetEntitySpeed);
    caps_.getEntitySpeedVector = resolveExact("ENTITY::GET_ENTITY_SPEED_VECTOR", kNatGetEntitySpeedVector);
    caps_.setEntityVelocity    = resolveExact("ENTITY::SET_ENTITY_VELOCITY", kNatSetEntityVelocity);
    caps_.freezeEntityPosition = resolveExact("ENTITY::FREEZE_ENTITY_POSITION", kNatFreezeEntityPosition);
    caps_.getEntityProofs      = resolveExact("ENTITY::GET_ENTITY_PROOFS", kNatGetEntityProofs);
    caps_.setEntityProofs      = resolveExact("ENTITY::SET_ENTITY_PROOFS", kNatSetEntityProofs);
    caps_.applyForceToEntity   = resolveExact("ENTITY::APPLY_FORCE_TO_ENTITY", kNatApplyForceToEntity);
    caps_.isPedInAnyVehicle    = resolveExact("PED::IS_PED_IN_ANY_VEHICLE", kNatIsPedInAnyVehicle);
    caps_.getVehiclePedIsUsing = resolveExact("PED::GET_VEHICLE_PED_IS_USING", kNatGetVehiclePedIsUsing);
    caps_.getEntityModel       = resolveExact("ENTITY::GET_ENTITY_MODEL", kNatGetEntityModel);
    caps_.getModelDimensions   = resolveExact("MISC::GET_MODEL_DIMENSIONS", kNatGetModelDimensions);
    caps_.isEntityInAir        = resolveExact("ENTITY::IS_ENTITY_IN_AIR", kNatIsEntityInAir);
    caps_.getEntityHeightAbove = resolveExact("ENTITY::GET_ENTITY_HEIGHT_ABOVE_GROUND", kNatGetEntityHeightAbove);
    caps_.activatePhysics      = resolveExact("PHYSICS::ACTIVATE_PHYSICS", kNatActivatePhysics);

    uint64_t hintHash = 0u;
    if (host_.resolve_native_name("VISE::_SHOW_HINT", &hintHash) == VISE_OK && hintHash != 0u) {
        hintNativeHash_    = hintHash;
        caps_.viseShowHint = true;
    }
}

EntityRef ViseGameApi::playerPed() {
    if (!caps_.playerPedId) return {};
    vise::NativeCall call;
    if (host_.invoke_native(kNatPlayerPedId, call) != VISE_OK) return {};
    return readEntity(call);
}

bool ViseGameApi::entityExists(EntityRef e) {
    if (!caps_.doesEntityExist || !e.valid()) return false;
    vise::NativeCall call;
    pushEntity(call, e);
    if (host_.invoke_native(kNatDoesEntityExist, call) != VISE_OK) return false;
    return readBool(call);
}

bool ViseGameApi::isEntityDead(EntityRef e) {
    if (!caps_.isEntityDead || !e.valid()) return false;
    vise::NativeCall call;
    pushEntity(call, e);
    if (host_.invoke_native(kNatIsEntityDead, call) != VISE_OK) return false;
    return readBool(call);
}

bool ViseGameApi::isPedRagdoll(EntityRef ped) {
    if (!caps_.isPedRagdoll || !ped.valid()) return false;
    vise::NativeCall call;
    pushEntity(call, ped);
    if (host_.invoke_native(kNatIsPedRagdoll, call) != VISE_OK) return false;
    return readBool(call);
}

void ViseGameApi::setPedCanRagdoll(EntityRef ped, bool allow) {
    if (!caps_.setPedCanRagdoll || !ped.valid()) return;
    vise::NativeCall call;
    pushEntity(call, ped);
    call.push_bool(allow);
    (void)host_.invoke_native(kNatSetPedCanRagdoll, call);
}

bool ViseGameApi::requestRagdoll(EntityRef ped, const RagdollRequestParams& params) {
    if (!caps_.requestRagdollForPed || !ped.valid()) return false;
    // Stack-local 16-byte-aligned buffer guarantees strict alignment for the synchronous native call.
    alignas(16) RagdollRequestParams alignedParams = params;
    vise::NativeCall call;
    pushEntity(call, ped);
    pushPtr(call, &alignedParams);
    if (host_.invoke_native(kNatRequestRagdollForPed, call) != VISE_OK) return false;
    return readBool(call);
}

void ViseGameApi::unblockPedGetup(EntityRef ped) {
    if (!caps_.unblockPedGetup || !ped.valid()) return;
    vise::NativeCall call;
    pushEntity(call, ped);
    (void)host_.invoke_native(kNatUnblockPedGetup, call);
}

void ViseGameApi::blockPedGetupForTime(EntityRef ped, int32_t ms) {
    if (!caps_.blockPedGetupForTime || !ped.valid()) return;
    vise::NativeCall call;
    pushEntity(call, ped);
    call.push_i32(ms);
    (void)host_.invoke_native(kNatBlockPedGetupForTime, call);
}

bool ViseGameApi::isRagdollTimerActive(EntityRef ped) {
    if (!caps_.isRagdollTimerActive || !ped.valid()) return false;
    vise::NativeCall call;
    pushEntity(call, ped);
    if (host_.invoke_native(kNatIsRagdollTimerActive, call) != VISE_OK) return false;
    return readBool(call);
}

Vec3 ViseGameApi::gameplayCamRot() {
    if (!caps_.getGameplayCamRot) return {};
    vise::NativeCall call;
    call.push_i32(2);
    if (host_.invoke_native(kNatGetGameplayCamRot, call) != VISE_OK) return {};
    return readVec3(call);
}

float ViseGameApi::entitySpeed(EntityRef e) {
    if (!e.valid()) return 0.0f;
    if (caps_.getEntitySpeed) {
        vise::NativeCall call;
        pushEntity(call, e);
        if (host_.invoke_native(kNatGetEntitySpeed, call) != VISE_OK) return 0.0f;
        return call.return_f32(0u);
    }
    if (caps_.getEntitySpeedVector) {
        return entitySpeedVector(e, false).length();
    }
    return 0.0f;
}

Vec3 ViseGameApi::entitySpeedVector(EntityRef e, bool relative) {
    if (!caps_.getEntitySpeedVector || !e.valid()) return {};
    vise::NativeCall call;
    pushEntity(call, e);
    call.push_bool(relative);
    if (host_.invoke_native(kNatGetEntitySpeedVector, call) != VISE_OK) return {};
    return readVec3(call);
}

bool ViseGameApi::isEntityInAir(EntityRef e) {
    if (!caps_.isEntityInAir || !e.valid()) return false;
    vise::NativeCall call;
    pushEntity(call, e);
    if (host_.invoke_native(kNatIsEntityInAir, call) != VISE_OK) return false;
    return readBool(call);
}

float ViseGameApi::entityHeightAboveGround(EntityRef e) {
    if (!caps_.getEntityHeightAbove || !e.valid()) return 0.0f;
    vise::NativeCall call;
    pushEntity(call, e);
    call.push_bool(false);
    if (host_.invoke_native(kNatGetEntityHeightAbove, call) != VISE_OK) return 0.0f;
    return call.return_f32(0u);
}

void ViseGameApi::setEntityVelocity(EntityRef e, const Vec3& vel) {
    if (!caps_.setEntityVelocity || !e.valid()) return;
    vise::NativeCall call;
    pushEntity(call, e);
    pushVec3(call, vel);
    (void)host_.invoke_native(kNatSetEntityVelocity, call);
}

void ViseGameApi::freezeEntityPosition(EntityRef e, bool freeze) {
    if (!caps_.freezeEntityPosition || !e.valid()) return;
    vise::NativeCall call;
    pushEntity(call, e);
    call.push_bool(freeze);
    (void)host_.invoke_native(kNatFreezeEntityPosition, call);
}

void ViseGameApi::activatePhysics(EntityRef e) {
    if (!caps_.activatePhysics || !e.valid()) return;
    vise::NativeCall call;
    pushEntity(call, e);
    (void)host_.invoke_native(kNatActivatePhysics, call);
}

uint32_t ViseGameApi::getEntityProofs(EntityRef e) {
    if (!caps_.getEntityProofs || !e.valid()) return 0u;
    vise::NativeCall call;
    pushEntity(call, e);
    if (host_.invoke_native(kNatGetEntityProofs, call) != VISE_OK) return 0u;
    return static_cast<uint32_t>(call.return_u64(0u));
}

void ViseGameApi::setEntityProofs(EntityRef e, int32_t mask, bool extraProof) {
    if (!caps_.setEntityProofs || !e.valid()) return;
    vise::NativeCall call;
    pushEntity(call, e);
    call.push_i32(mask);
    call.push_bool(extraProof);
    (void)host_.invoke_native(kNatSetEntityProofs, call);
}

void ViseGameApi::applyForce(EntityRef e,
                             int32_t forceType,
                             const Vec3& force,
                             const Vec3& offset,
                             int32_t bone,
                             bool isDirRel,
                             bool ignoreUpVec,
                             bool isForceRel) {
    if (!caps_.applyForceToEntity || !e.valid()) return;
    // 13 VM cells verified against handler 0x143C36D50 (verified 1.0.2.1 trace):
    // entity(2), forceType(1), force(2), offset(2), bone(1), isDirRel(1), ignoreUp(1), isForceRel(1), p12(1), p13(1).
    vise::NativeCall call;
    pushEntity(call, e);
    call.push_i32(forceType);
    pushVec3(call, force);
    pushVec3(call, offset);
    call.push_i32(bone);
    call.push_bool(isDirRel);
    call.push_bool(ignoreUpVec);
    call.push_bool(isForceRel);
    call.push_bool(false);
    call.push_bool(true);
    const vise_status_t status = host_.invoke_native(kNatApplyForceToEntity, call);
    if (status != VISE_OK) {
        static uint64_t lastFailureLog = 0;
        const uint64_t now = GetTickCount64();
        if (now - lastFailureLog >= 1000u) {
            lastFailureLog = now;
            char buf[160];
            std::snprintf(buf, sizeof(buf), "PlayerControl 2.1: APPLY_FORCE failed status=%d type=%d", static_cast<int>(status), forceType);
            log(buf);
        }
    }
}

bool ViseGameApi::isPedInAnyVehicle(EntityRef ped) {
    if (!caps_.isPedInAnyVehicle || !ped.valid()) return false;
    // 5 VM cells verified: entity(2), b0(1), b1(1), b2(1).
    vise::NativeCall call;
    pushEntity(call, ped);
    call.push_bool(false);
    call.push_bool(false);
    call.push_bool(false);
    if (host_.invoke_native(kNatIsPedInAnyVehicle, call) != VISE_OK) return false;
    return readBool(call);
}

EntityRef ViseGameApi::vehiclePedIsUsing(EntityRef ped) {
    if (!caps_.getVehiclePedIsUsing || !ped.valid()) return {};
    // 3 VM cells in, 2 out: entity(2), bool(1) -> Entity.
    vise::NativeCall call;
    pushEntity(call, ped);
    call.push_bool(false);
    if (host_.invoke_native(kNatGetVehiclePedIsUsing, call) != VISE_OK) return {};
    return readEntity(call);
}

uint64_t ViseGameApi::entityModel(EntityRef e) {
    if (!caps_.getEntityModel || !e.valid()) return 0u;
    vise::NativeCall call;
    pushEntity(call, e);
    if (host_.invoke_native(kNatGetEntityModel, call) != VISE_OK) return 0u;
    return call.return_u64(0u);
}

ModelBounds ViseGameApi::modelDimensions(uint64_t modelHash) {
    ModelBounds bounds{};
    if (!caps_.getModelDimensions || modelHash == 0u) return bounds;
    // Zero buffers first: missing model leaves buffers untouched (0x1420A1740, verified 1.0.2.1 trace).
    alignas(16) AlignedVec4 minOut{};
    alignas(16) AlignedVec4 maxOut{};
    vise::NativeCall call;
    call.push_u64(modelHash);
    pushPtr(call, &minOut);
    pushPtr(call, &maxOut);
    if (host_.invoke_native(kNatGetModelDimensions, call) != VISE_OK) return bounds;

    const float dx = maxOut.x - minOut.x;
    const float dy = maxOut.y - minOut.y;
    const float dz = maxOut.z - minOut.z;
    if (dx > 0.05f && dy > 0.05f && dz > 0.05f &&
        std::isfinite(dx) && std::isfinite(dy) && std::isfinite(dz)) {
        bounds.min   = {minOut.x, minOut.y, minOut.z};
        bounds.max   = {maxOut.x, maxOut.y, maxOut.z};
        bounds.valid = true;
    }
    return bounds;
}

void ViseGameApi::drawHudRect(float, float, float, float, uint32_t) {
    // VISE C ABI 1.1 does not expose a cross-DLL 2D drawRect primitive.
}

void ViseGameApi::drawHudText(const char*, float, float, float, uint32_t, int) {
    // VISE C ABI 1.1 does not expose a cross-DLL 2D drawText primitive.
}

void ViseGameApi::notify(const char* utf8) {
    if (!utf8 || utf8[0] == '\0') return;
    host_.log(VISE_LOG_INFO, std::string_view(utf8));

    if (!caps_.viseShowHint || hintNativeHash_ == 0u) return;

    static constexpr char kTitle[] = "PlayerControl 2.1";
    std::array<char, 256> body{};
    sanitizeHintText(utf8, body);

    // VISE::_SHOW_HINT(title_ptr, body_ptr, seconds_f32, f34, f38, f3c, f40) -> i32
    vise::NativeCall call;
    pushPtr(call, kTitle);
    pushPtr(call, body.data());
    call.push_f32(3.0f);
    call.push_u32(0u);
    call.push_u32(0u);
    call.push_u32(0u);
    call.push_u32(0u);
    (void)host_.invoke_native(hintNativeHash_, call);
}

void ViseGameApi::log(const char* utf8) {
    if (!utf8) return;
    host_.log(VISE_LOG_INFO, std::string_view(utf8));
}

}  // namespace pc2
