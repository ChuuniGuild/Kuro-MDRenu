#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace cf {

inline constexpr const char* kPluginName    = "CameraFix";
inline constexpr const char* kPluginVersion = "0.2.0";
inline constexpr const char* kPluginAuthor  = "Chuuni";
inline constexpr const char* kBanner        = "CameraFix 0.2.0 (VISE)";

// Target binary identity: Americas / Sun VIulcan 1.0.2.1 (Helios 4.2)
inline constexpr const char* kExpectedExeSha256 =
    "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993";
inline constexpr uint32_t kExpectedPeImageSize  = 184995840u;  // 0x0B06D000
inline constexpr uint32_t kExpectedCoffStamp    = 0x6AF783D4u;
inline constexpr uint64_t kPreferredImageBase   = 0x140000000ull;

// Verified RVAs (VA - 0x140000000) for build 1.0.2.1
inline constexpr uint32_t kRvaVehicleCamSetter   = 0x03CE3340u;  // void __fastcall(bool)
inline constexpr uint32_t kRvaVehicleNative      = 0x03CD08F0u;  // _FORCE_CINEMATIC_VEHICLE_CAM handler
inline constexpr uint32_t kRvaVehicleNativeCall  = 0x03CD0917u;  // call site inside native handler
inline constexpr uint32_t kRvaVehicleNativeHash  = 0x03CD092Du;  // movabs rcx, 0x3D071693B6654C41
inline constexpr uint32_t kRvaCamMgrGetter       = 0x04E761D0u;  // mov rax, [rip+...]; ret
inline constexpr uint32_t kRvaCamMgrSingletonPtr = 0x098C1478u;  // CameraManager* global
inline constexpr uint32_t kRvaMissionFlagSetter  = 0x03E95DE0u;  // SET_MISSION_FLAG impl
inline constexpr uint32_t kRvaMissionFlagByte    = 0x09E40E38u;  // uint8_t mission flag
inline constexpr uint32_t kRvaCutscenePredicate  = 0x01D7B350u;  // bool __fastcall()
inline constexpr uint32_t kRvaEffectiveTimeScale = 0x06DF5B80u;  // float (diagnostic read only)
inline constexpr uint32_t kRvaRequestedTimeScale = 0x06DD88F4u;  // float (diagnostic read only)
inline constexpr uint32_t kRvaTimeScaleImpl      = 0x03E957B0u;  // anchor only (NEVER hooked!)
inline constexpr uint32_t kRvaHeadshotRegister   = 0x03CDF8F0u;  // optional pass-through observer only
inline constexpr uint32_t kRvaCamContextUpdate   = 0x05069930u;  // SM3 ContextUpdate(ctx, forceFlag, allowStop)

// Camera manager flag offsets & bitmasks
inline constexpr uint32_t kCamMgrOff3F6          = 0x3F6u;
inline constexpr uint32_t kCamMgrOff3F7          = 0x3F7u;
inline constexpr uint32_t kCamMgrOff3F9          = 0x3F9u;
inline constexpr uint8_t  kCamFlag3F6GenBit6     = 0x40u;  // [mgr + 0x3F6] bit 6
inline constexpr uint8_t  kCamFlag3F7GenBit0     = 0x01u;  // [mgr + 0x3F7] bit 0
inline constexpr uint8_t  kCamFlag3F7InVehicleB3 = 0x08u;  // [mgr + 0x3F7] bit 3 (provider flag gating SM2 exit, legacy name)
inline constexpr uint8_t  kCamFlag3F7VehBit5     = 0x20u;  // [mgr + 0x3F7] bit 5 (vehicle cinematic)
inline constexpr uint8_t  kCamFlag3F9GenBit1     = 0x02u;  // [mgr + 0x3F9] bit 1

// SM3/SM1 CameraBehaviourContext layout & verified class hashes (1.0.2.1)
inline constexpr uint32_t kCamCtxOffFlags        = 0x34u;
inline constexpr uint8_t  kCamCtxFlagActiveBit0  = 0x01u;  // SM3 accepts holder at 0x05069802 when bit 0 == 1
inline constexpr uint8_t  kCamCtxFlagPrevBit2    = 0x04u;  // previous-frame active bit (drives falling-edge stop)
inline constexpr uint8_t  kCamCtxFlagLatchedBit3 = 0x08u;  // debounce latch bit
inline constexpr uint32_t kCamBehavHashCombat    = 0xBAEE1CD8u;  // SM1 class 0 (+0x3F0/+0x3F3): combat killcam
inline constexpr uint32_t kCamBehavHashVehicle   = 0x8EDAEADBu;  // SM1 class 1 (+0x3F1/+0x3F4): vehicle slow-mo cinematic
inline constexpr uint32_t kCamBehavHashClass2    = 0xCE4830CBu;  // SM1 class 2 (+0x3F2/+0x3F5): third cinematic class

// Provisional identification from holder traces. Restrict to the verified SM3 selector.
inline constexpr uint32_t kCamBehavHashJumpCandidate = 0xC413746Fu;
inline constexpr uint32_t kContextSelectorReturnRva = 0x050697FFu;

enum class ContextTarget { Other, Vehicle, Combat, JumpCandidate };

constexpr ContextTarget classifyContext(uint32_t hash) noexcept {
    switch (hash) {
    case kCamBehavHashVehicle:       return ContextTarget::Vehicle;
    case kCamBehavHashCombat:        return ContextTarget::Combat;
    case kCamBehavHashJumpCandidate: return ContextTarget::JumpCandidate;
    default:                         return ContextTarget::Other;
    }
}

// VISE 1.0.2.1 verified native hashes
inline constexpr uint64_t kNatForceCinematicVehicleCam    = 0x3D071693B6654C41ull;  // CAMERA::_FORCE_CINEMATIC_VEHICLE_CAM (b->)
inline constexpr uint64_t kNatIsCinematicCamRendering     = 0xCE552407408387F8ull;  // CAMERA::IS_CINEMATIC_CAM_RENDERING (->b)
inline constexpr uint64_t kNatTriggerCinematicCamExit     = 0x2C3F3E766539A5C9ull;  // CAMERA::_TRIGGER_CINEMATIC_CAM_EXIT (->)
inline constexpr uint64_t kNatIsCutscenePlaying           = 0x5729033625EDA6F2ull;  // ANIMSCENE::_IS_CUTSCENE_PLAYING (->b)
inline constexpr uint64_t kNatIsCinematicIdleCamRendering = 0x7A1B32DF74B52D9Aull;  // CAMERA::IS_CINEMATIC_IDLE_CAM_RENDERING (->b)
inline constexpr uint64_t kNatIsGameplayCamRendering      = 0xB7CB1BED799F158Eull;  // CAMERA::IS_GAMEPLAY_CAM_RENDERING (->b)
inline constexpr uint64_t kNatIsGameplayHintActive        = 0xFDDC69CD2E8ECC64ull;  // CAMERA::IS_GAMEPLAY_HINT_ACTIVE (->b)
inline constexpr uint64_t kNatIsVehicleCamRendering       = 0x7989721DEFD1FBB7ull;  // CAMERA::_IS_VEHICLE_CAM_RENDERING (->b)
inline constexpr uint64_t kNatGetGameplayCamFov           = 0x311391AF095691A5ull;  // CAMERA::GET_GAMEPLAY_CAM_FOV (->f)
inline constexpr uint64_t kNatGetFinalRenderedCamFov      = 0xE1AF7095FB508868ull;  // CAMERA::GET_FINAL_RENDERED_CAM_FOV (->f)

// Exact byte-verified anchors from the Americas 1.0.2.1 target executable (SHA-256 e95020b2...a08993)
// VehicleSetter 0x143CE3340 (full 38-byte function):
//   +00 (1) 53                   push rbx
//   +01 (4) 48 83 EC 20          sub rsp, 0x20
//   +05 (2) 89 CB                mov ebx, ecx
//   +07 (5) E8 84 2E 19 01       call 0x144E761D0   (RIP-relative!)
//   +12 (6) 8A 88 F7 03 00 00    mov cl, [rax+0x3F7]
//   ...
inline constexpr std::array<uint8_t, 38> kBytesVehicleSetter = {
    0x53u, 0x48u, 0x83u, 0xECu, 0x20u, 0x89u, 0xCBu, 0xE8u,
    0x84u, 0x2Eu, 0x19u, 0x01u, 0x8Au, 0x88u, 0xF7u, 0x03u,
    0x00u, 0x00u, 0xC0u, 0xE3u, 0x05u, 0x80u, 0xE1u, 0xDFu,
    0x08u, 0xD9u, 0x88u, 0x88u, 0xF7u, 0x03u, 0x00u, 0x00u,
    0x48u, 0x83u, 0xC4u, 0x20u, 0x5Bu, 0xC3u
};

// Near-detour patch length: 7 bytes (push rbx; sub rsp, 0x20; mov ebx, ecx) — 0 RIP-relative instructions.
inline constexpr std::size_t kVehicleSetterNearPatchLen = 7u;
// Fallback absolute-detour patch length: 18 bytes (+00..+17, includes E8 rel32 at +07 relocated cleanly).
inline constexpr std::size_t kVehicleSetterAbsPatchLen  = 18u;

inline constexpr std::array<uint8_t, 8> kBytesCamMgrGetter = {
    0x48u, 0x8Bu, 0x05u, 0xA1u, 0xB2u, 0xA4u, 0x04u, 0xC3u
};

inline constexpr std::array<uint8_t, 15> kBytesMissionSetter = {
    0x38u, 0x0Du, 0x52u, 0xB0u, 0xFAu, 0x05u, 0x74u, 0x06u,
    0x88u, 0x0Du, 0x4Au, 0xB0u, 0xFAu, 0x05u, 0xC3u
};

inline constexpr std::array<uint8_t, 14> kBytesCutscenePred = {
    0x56u, 0x48u, 0x83u, 0xECu, 0x30u, 0xE8u, 0x26u, 0x00u,
    0x00u, 0x00u, 0x84u, 0xC0u, 0x74u, 0x1Du
};

// HeadshotRegister 0x143CDF8F0:
//   +00 (8) 56 57 55 53 48 83 EC 38  (push rsi/rdi/rbp/rbx; sub rsp, 0x38)
//   +08 (7) 48 8B 01 48 8B 49 08     (mov rax,[rcx]; mov rcx,[rcx+8])
inline constexpr std::array<uint8_t, 15> kBytesHeadshotReg = {
    0x56u, 0x57u, 0x55u, 0x53u, 0x48u, 0x83u, 0xECu, 0x38u,
    0x48u, 0x8Bu, 0x01u, 0x48u, 0x8Bu, 0x49u, 0x08u
};
inline constexpr std::size_t kHeadshotRegNearPatchLen = 8u;
inline constexpr std::size_t kHeadshotRegAbsPatchLen  = 15u;

inline constexpr std::array<uint8_t, 10> kBytesVehNativeHash = {
    0x48u, 0xB9u, 0x41u, 0x4Cu, 0x65u, 0xB6u, 0x93u, 0x16u, 0x07u, 0x3Du
};

inline constexpr std::array<uint8_t, 16> kBytesTimeScaleImpl = {
    0x48u, 0x83u, 0xECu, 0x18u, 0xC5u, 0xF8u, 0x29u, 0x34u,
    0x24u, 0x80u, 0x3Du, 0xB8u, 0x2Au, 0xA6u, 0x05u, 0x00u
};

// SM3 ContextUpdate 0x145069930:
//   +00 (8) 56 57 55 53 48 83 EC 28  (push rsi/rdi/rbp/rbx; sub rsp, 0x28 — 0 RIP-relative ops)
//   +08 (8) 48 89 CE 8A 49 34 89 D5  (mov rsi, rcx; mov cl, [rcx+0x34]; mov ebp, edx)
inline constexpr std::array<uint8_t, 16> kBytesCamContextUpdate = {
    0x56u, 0x57u, 0x55u, 0x53u, 0x48u, 0x83u, 0xECu, 0x28u,
    0x48u, 0x89u, 0xCEu, 0x8Au, 0x49u, 0x34u, 0x89u, 0xD5u
};
inline constexpr std::size_t kCamContextUpdateNearPatchLen = 8u;
inline constexpr std::size_t kCamContextUpdateAbsPatchLen  = 16u;

enum class Scope : uint8_t {
    Off      = 0,
    FreeRoam = 1,
    Always   = 2,
};

inline constexpr const char* scopeName(Scope s) noexcept {
    switch (s) {
    case Scope::Off:      return "off";
    case Scope::FreeRoam: return "free_roam";
    case Scope::Always:   return "always";
    default:              return "unknown";
    }
}

// Tri-state mission / cutscene guard state.
// Unknown (unreadable memory, failed query, or pre-first-tick cache) MUST fail closed
// (pass-through / no director exit) in Scope::FreeRoam.
enum class GuardState : uint8_t {
    Inactive = 0,  // Verified false (safe for free_roam)
    Active   = 1,  // Verified true (mission or cutscene active)
    Unknown  = 2,  // Unreadable / query failed / not yet queried (fails closed)
};

inline constexpr const char* guardStateName(GuardState s) noexcept {
    switch (s) {
    case GuardState::Inactive: return "inactive";
    case GuardState::Active:   return "active";
    case GuardState::Unknown:  return "unknown";
    default:                   return "unknown";
    }
}

inline constexpr GuardState sanitizeGuardState(uint8_t raw) noexcept {
    switch (static_cast<GuardState>(raw)) {
    case GuardState::Inactive: return GuardState::Inactive;
    case GuardState::Active:   return GuardState::Active;
    default:                   return GuardState::Unknown;
    }
}

struct EntityRef16 {
    uint64_t lo = 0u;
    uint64_t hi = 0u;
};

struct CamForceFlags {
    bool    valid         = false;
    uint8_t byte3F6       = 0u;
    uint8_t byte3F7       = 0u;
    uint8_t byte3F9       = 0u;

    bool vehicleBit() const noexcept {
        return valid && ((byte3F7 & kCamFlag3F7VehBit5) != 0u);
    }
    bool inVehicleBit() const noexcept {
        return valid && ((byte3F7 & kCamFlag3F7InVehicleB3) != 0u);
    }
    bool generalForceSet() const noexcept {
        return valid && (
            ((byte3F6 & kCamFlag3F6GenBit6) != 0u) ||
            ((byte3F7 & kCamFlag3F7GenBit0) != 0u) ||
            ((byte3F9 & kCamFlag3F9GenBit1) != 0u)
        );
    }
    bool anyScriptForceSet() const noexcept {
        return generalForceSet() || vehicleBit();
    }
};

struct TimeScaleSnapshot {
    bool  valid     = false;
    float requested = 1.0f;
    float effective = 1.0f;
};

}  // namespace cf
