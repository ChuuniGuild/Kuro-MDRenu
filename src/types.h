#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace mm {

inline constexpr const char* kPluginName    = "Kuro MDRenu";
inline constexpr const char* kPluginVersion = "0.2.0";
inline constexpr const char* kPluginAuthor  = "Burgundy";
inline constexpr const char* kBanner        = "Kuro MDRenu 0.2.0 (VISE)";

// Target binary identity: Americas / Sun VIulcan 1.0.2.1 (Helios 4.2)
inline constexpr const char* kExpectedExeSha256 =
    "e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993";
inline constexpr uint32_t kExpectedPeImageSize = 184995840u;  // 0x0B06D000
inline constexpr uint32_t kExpectedCoffStamp   = 0x6AF783D4u;
inline constexpr uint64_t kPreferredImageBase  = 0x140000000ull;

// Byte-verified 1.0.2.1 RVAs (VA - 0x140000000)
// Core tier read-only globals:
inline constexpr uint32_t kRvaTempManagerPtr    = 0x0A94B7A8u;  // StoryCharacterManager* global
inline constexpr uint32_t kRvaActivePlayerPed   = 0x0AB56E38u;  // Active CPed* (0x140BF0840 & PLAYER_PED_ID)
inline constexpr uint32_t kRvaPedPoolPtr        = 0x0ABB6918u;  // Ped pool descriptor (0x1451CCAF0)
inline constexpr uint32_t kRvaMissionFlagByte   = 0x09E40E38u;  // uint8_t mission flag

// Core tier code anchors (8 anchors):
inline constexpr uint32_t kRvaTempResolver      = 0x01B36C20u;  // Read-only SwissTable lookup(key)
inline constexpr uint32_t kRvaGetValueImpl      = 0x04516290u;  // _GET_STORY_CHARACTER_TEMPERAMENT_VALUE impl
inline constexpr uint32_t kRvaSetValueImpl      = 0x0450FB70u;  // _SET_STORY_CHARACTER_TEMPERAMENT_VALUE impl
inline constexpr uint32_t kRvaActivePedRecord   = 0x00BF0840u;  // Active CPed* -> record lookup wrapper
inline constexpr uint32_t kRvaFindRecByPed      = 0x051CCAF0u;  // SwissTable scan matching CPed* via pedPool
inline constexpr uint32_t kRvaFindRecByPedPool  = 0x051CCB77u;  // pedPool load inside 0x1451CCAF0
inline constexpr uint32_t kRvaMissionFlagSetter = 0x03E95DE0u;  // SET_MISSION_FLAG impl (shared with CameraFix)
inline constexpr uint32_t kRvaCutscenePredicate = 0x01D7B350u;  // bool __fastcall() cutscene predicate (shared)

// CameraFix detour tier code anchors (5 additional anchors; 13 unique anchors total):
inline constexpr uint32_t kRvaVehicleCamSetter  = 0x03CE3340u;  // void __fastcall(bool) vehicle cinematic setter
inline constexpr uint32_t kRvaCamMgrGetter      = 0x04E761D0u;  // mov rax, [rip+...]; ret
inline constexpr uint32_t kRvaHeadshotRegister  = 0x03CDF8F0u;  // optional pass-through observer only
inline constexpr uint32_t kRvaVehicleNativeHash = 0x03CD092Du;  // movabs rcx, 0x3D071693B6654C41
inline constexpr uint32_t kRvaTimeScaleImpl     = 0x03E957B0u;  // anchor only (NEVER hooked!)

// Byte-verified SwissTable & StoryCharacterRecord layout (proven from 0x141B36C20 & 0x1451CCAF0)
inline constexpr uint32_t kMgrOffConfigObj      = 0x140u;
inline constexpr uint32_t kMgrOffBucketCount    = 0x148u;
inline constexpr uint32_t kMgrOffBucketsPtr     = 0x150u;
inline constexpr uint32_t kBucketHeaderSize     = 0x10u;
inline constexpr uint32_t kSlotsPerBucket       = 16u;
inline constexpr uint32_t kSlotStride           = 0x170u;
inline constexpr uint32_t kBucketStride         = 0x1710u;
inline constexpr uint32_t kEntryOffKey          = 0x00u;
inline constexpr uint32_t kEntryOffObject       = 0x08u;
inline constexpr uint32_t kObjOffPedHandle      = 0x00u;
inline constexpr uint32_t kObjOffScoreFloat     = 0x144u;
inline constexpr uint32_t kObjOffCondition      = 0x148u;
inline constexpr uint32_t kMaxSafeBucketCount   = 4096u;

// Ped pool descriptor layout (proven from 0x1451CCB84..0x1451CCBC9)
inline constexpr uint32_t kPedPoolOffEntries    = 0x00u;
inline constexpr uint32_t kPedPoolOffStride     = 0x08u;
inline constexpr uint32_t kPedPoolOffFlags      = 0x28u;
inline constexpr uint32_t kPedPoolOffReqMask    = 0x30u;
inline constexpr uint32_t kPedHandleEmpty       = 0x1FFFFu;
inline constexpr uint32_t kPedHandleIndexMask   = 0x1FFFFu;
inline constexpr uint32_t kPedHandleGenMask     = 0xFFFE0000u;
inline constexpr uint32_t kPedFlagGenMask       = 0x07FE0000u;

// Verified VISE 1.0.2.1 native hashes (core subset)
inline constexpr uint64_t kNatGetTempValue      = 0xDBC5FD94E329B1B7ull;
inline constexpr uint64_t kNatSetTempValue      = 0x4FA3A918D3A62600ull;
inline constexpr uint64_t kNatGetTempLevel      = 0x6FD083FFCF8D1155ull;
inline constexpr uint64_t kNatGetTempCondition  = 0x8E7E5529D775CC9Full;
inline constexpr uint64_t kNatIsTempLow         = 0x4C95611645602345ull;
inline constexpr uint64_t kNatIsTempMedium      = 0x6CCA5195C8F61FA8ull;
inline constexpr uint64_t kNatIsTempHigh        = 0x80DAB6C990766F75ull;
inline constexpr uint64_t kNatIsCutscenePlaying = 0x5729033625EDA6F2ull;

// Exact byte-verified 1.0.2.1 core anchors (8) from the target executable (SHA-256 e95020b2...a08993)
inline constexpr std::array<uint8_t, 24> kBytesTempResolver = {
    0x56u, 0x57u, 0x48u, 0x8Bu, 0x15u, 0x7Fu, 0x4Bu, 0xE1u,
    0x08u, 0x8Bu, 0x82u, 0x48u, 0x01u, 0x00u, 0x00u, 0x48u,
    0x85u, 0xC0u, 0x0Fu, 0x84u, 0xB5u, 0x00u, 0x00u, 0x00u
};

inline constexpr std::array<uint8_t, 24> kBytesGetValueImpl = {
    0x48u, 0x83u, 0xECu, 0x28u, 0xE8u, 0x87u, 0x09u, 0x62u,
    0xFDu, 0x48u, 0x85u, 0xC0u, 0x74u, 0x0Du, 0xC5u, 0xFAu,
    0x10u, 0x80u, 0x44u, 0x01u, 0x00u, 0x00u, 0x48u, 0x83u
};

inline constexpr std::array<uint8_t, 24> kBytesSetValueImpl = {
    0x48u, 0x83u, 0xECu, 0x38u, 0xC5u, 0xF8u, 0x29u, 0x74u,
    0x24u, 0x20u, 0xC5u, 0xF8u, 0x28u, 0xF1u, 0xE8u, 0x9Du,
    0x70u, 0x62u, 0xFDu, 0x48u, 0x85u, 0xC0u, 0x74u, 0x08u
};

inline constexpr std::array<uint8_t, 12> kBytesActivePedRecord = {
    0x48u, 0x8Bu, 0x0Du, 0xF1u, 0x65u, 0xF6u, 0x09u, 0xE9u,
    0xA4u, 0xC2u, 0x5Du, 0x04u
};

inline constexpr std::array<uint8_t, 20> kBytesFindRecByPed = {
    0x41u, 0x56u, 0x56u, 0x57u, 0x55u, 0x53u, 0x48u, 0x8Bu,
    0x15u, 0xABu, 0xECu, 0x77u, 0x05u, 0x8Bu, 0x82u, 0x48u,
    0x01u, 0x00u, 0x00u, 0x48u
};

inline constexpr std::array<uint8_t, 15> kBytesFindRecByPedPool = {
    0x4Cu, 0x8Bu, 0x1Du, 0x9Au, 0x9Du, 0x9Eu, 0x05u, 0x49u,
    0x83u, 0xC1u, 0x10u, 0x31u, 0xC0u, 0x8Bu, 0x5Cu
};

inline constexpr std::array<uint8_t, 15> kBytesMissionSetter = {
    0x38u, 0x0Du, 0x52u, 0xB0u, 0xFAu, 0x05u, 0x74u, 0x06u,
    0x88u, 0x0Du, 0x4Au, 0xB0u, 0xFAu, 0x05u, 0xC3u
};

inline constexpr std::array<uint8_t, 14> kBytesCutscenePred = {
    0x56u, 0x48u, 0x83u, 0xECu, 0x30u, 0xE8u, 0x26u, 0x00u,
    0x00u, 0x00u, 0x84u, 0xC0u, 0x74u, 0x1Du
};

// Exact byte-verified 1.0.2.1 CameraFix detour tier anchors (5 additional; 13 unique total)
inline constexpr std::array<uint8_t, 38> kBytesVehicleSetter = {
    0x53u, 0x48u, 0x83u, 0xECu, 0x20u, 0x89u, 0xCBu, 0xE8u,
    0x84u, 0x2Eu, 0x19u, 0x01u, 0x8Au, 0x88u, 0xF7u, 0x03u,
    0x00u, 0x00u, 0xC0u, 0xE3u, 0x05u, 0x80u, 0xE1u, 0xDFu,
    0x08u, 0xD9u, 0x88u, 0x88u, 0xF7u, 0x03u, 0x00u, 0x00u,
    0x48u, 0x83u, 0xC4u, 0x20u, 0x5Bu, 0xC3u
};

inline constexpr std::array<uint8_t, 8> kBytesCamMgrGetter = {
    0x48u, 0x8Bu, 0x05u, 0xA1u, 0xB2u, 0xA4u, 0x04u, 0xC3u
};

inline constexpr std::array<uint8_t, 15> kBytesHeadshotReg = {
    0x56u, 0x57u, 0x55u, 0x53u, 0x48u, 0x83u, 0xECu, 0x38u,
    0x48u, 0x8Bu, 0x01u, 0x48u, 0x8Bu, 0x49u, 0x08u
};

inline constexpr std::array<uint8_t, 10> kBytesVehNativeHash = {
    0x48u, 0xB9u, 0x41u, 0x4Cu, 0x65u, 0xB6u, 0x93u, 0x16u, 0x07u, 0x3Du
};

inline constexpr std::array<uint8_t, 16> kBytesTimeScaleImpl = {
    0x48u, 0x83u, 0xECu, 0x18u, 0xC5u, 0xF8u, 0x29u, 0x34u,
    0x24u, 0x80u, 0x3Du, 0xB8u, 0x2Au, 0xA6u, 0x05u, 0x00u
};

enum class Scope : uint8_t {
    Off      = 0,
    FreeRoam = 1,
    Always   = 2,
};

enum class GuardState : uint8_t {
    Inactive = 0,
    Active   = 1,
    Unknown  = 2,
};

inline constexpr const char* guardStateName(GuardState g) noexcept {
    switch (g) {
    case GuardState::Inactive: return "inactive";
    case GuardState::Active:   return "active";
    case GuardState::Unknown:  return "unknown";
    default:                   return "unknown";
    }
}

}  // namespace mm
