#pragma once

#include <cmath>
#include <cstdint>

namespace pc2 {

struct EntityRef {
    uint64_t a = 0;
    uint64_t b = 0;

    bool valid() const { return a != 0 || b != 0; }
    bool operator==(const EntityRef& o) const { return a == o.a && b == o.b; }
    bool operator!=(const EntityRef& o) const { return !(*this == o); }
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec3 operator-() const { return {-x, -y, -z}; }

    float lengthSq() const { return x * x + y * y + z * z; }
    float length() const { return std::sqrt(lengthSq()); }
};

inline Vec3 normalizeSafe(const Vec3& v) {
    const float len = v.length();
    if (len <= 1e-6f) return {0.0f, 0.0f, 0.0f};
    const float inv = 1.0f / len;
    return {v.x * inv, v.y * inv, v.z * inv};
}

struct CameraBasis {
    Vec3 forward{};
    Vec3 right{};
};

// Americas / Helios 4.2 convention (verified via Kerosene & R98/R99 traces):
// GET_GAMEPLAY_CAM_ROT(2) returns Euler angles in radians; Z is yaw.
// Forward = (-sin(yaw), cos(yaw), 0), Right = (cos(yaw), sin(yaw), 0).
inline CameraBasis horizontalBasisFromYaw(float yawRadians) {
    const float s = std::sin(yawRadians);
    const float c = std::cos(yawRadians);
    CameraBasis b;
    b.forward = {-s, c, 0.0f};
    b.right   = {c, s, 0.0f};
    return b;
}

inline float degreesToRadians(float deg) {
    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    return deg * kDegToRad;
}

// Byte-verified Americas request class selectors (leaf 0x144BE4600, R98/R99).
enum class RagdollClass : uint32_t {
    Fallback = 0x1D381118u,  // 0xD0 payload, slot-3 apply, holds limp
    Switch   = 0xE7A8CDF1u,  // 0x1A0 payload, slot-9 apply, ~0.5s field collapse
};

// Byte-verified 16-byte-aligned 0x80-byte parameter block for _REQUEST_RAGDOLL_FOR_PED (0x54B629567F80CD9A).
// Keep zero-initialized and write only named fields; a/b negatives clamp to -1 at leaf 0x144BE46FB.
struct alignas(16) RagdollRequestParams {
    uint32_t selector = 0;      // +0x00
    int32_t  paramA   = -1;     // +0x04
    int32_t  paramB   = -1;     // +0x08
    int32_t  paramC   = 0;      // +0x0C
    uint8_t  reserved[0x70]{};  // +0x10..+0x7F zeroed
};

static_assert(sizeof(RagdollRequestParams) == 0x80, "RagdollRequestParams must be 0x80 bytes");
static_assert(alignof(RagdollRequestParams) == 16, "RagdollRequestParams must be 16-byte aligned");

// Byte-verified collision/impact-only proof mask for SET_ENTITY_PROOFS (0x9076F4470511F663, verified 1.0.2.1 trace).
// Mask bit 3 (0x08) maps to raw proof bit 2 in both setter and getter (legacy collisionProof).
constexpr int32_t kProofMaskCollisionOnly = 0x08;

// Convert GET_ENTITY_PROOFS (0x05EF7715930F2528) mask into equivalent SET_ENTITY_PROOFS mask.
// Byte-verified bijection across all 8 mapped raw bits {0,1,2,3,6,8,9,11} (verified 1.0.2.1 trace):
//   GET: 0<-raw0, 1<-raw1, 2<-raw6, 3<-raw2, 4<-raw3, 5<-raw8, 6<-raw9, 7<-raw11
//   SET: 0->raw9, 1->raw8, 2->raw3, 3->raw2, 4->raw6, 5->raw1, 6->raw11, 7->raw0
inline int32_t getProofsToSetMask(uint32_t getMask) {
    int32_t setMask = 0;
    if (getMask & (1u << 6)) setMask |= (1 << 0);  // raw 9
    if (getMask & (1u << 5)) setMask |= (1 << 1);  // raw 8
    if (getMask & (1u << 4)) setMask |= (1 << 2);  // raw 3
    if (getMask & (1u << 3)) setMask |= (1 << 3);  // raw 2 (collision)
    if (getMask & (1u << 2)) setMask |= (1 << 4);  // raw 6
    if (getMask & (1u << 1)) setMask |= (1 << 5);  // raw 1
    if (getMask & (1u << 7)) setMask |= (1 << 6);  // raw 11
    if (getMask & (1u << 0)) setMask |= (1 << 7);  // raw 0
    return setMask;
}

}  // namespace pc2
