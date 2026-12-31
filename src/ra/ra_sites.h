// ra_sites.h -- Upstream Kerosene v0.14.0 No Restricted Areas verified 1.0.2.1 site table.
// Ported from ACDevkit/Kerosene src/restricted.cpp (MIT License, PR #290 by artinMirzay).
// Every RVA, prologue length, and byte signature verified against pinned Americas 1.0.2.1
// executable (PE timestamp 1794606036 / 0x6AF783D4, SizeOfImage 0x0B06D000).
// Zero collisions with Kuro's 61 anchors, 9 CombatTrace hooks, 3 PhoneTrace hooks, or VISE 0.9.1.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace kuro::ra {

inline constexpr uint32_t kExpectedPeTimestamp = 1794606036u;  // 0x6AF783D4
inline constexpr uint32_t kExpectedImageSize   = 0x0B06D000u;

// Verified 1.0.2.1 game RVAs & offsets called/read by No Restricted Areas:
inline constexpr uint32_t kRvaPlayerPed        = 0x0AB56E38u;  // CPed* of local player
inline constexpr uint32_t kOffEntityType       = 0x30u;        // CEntity: u8 type (3 = ped)
inline constexpr uint32_t kOffEntityId         = 0x9Cu;        // CEntity: u32 entity ECS id
inline constexpr uint32_t kRvaGetPlayerInfo    = 0x04DA6540u;  // fn(u32 id) -> CPlayerInfo*
inline constexpr uint32_t kRvaGetSafezone      = 0x05069EB0u;  // fn(u32 id) -> safe-zone state
inline constexpr uint32_t kRvaIdOfHash         = 0x00B1B050u;  // fn(control map, u32* out, u32 hash)
inline constexpr uint32_t kRvaIsFriendly       = 0x04FE0120u;  // fn(a, b, ...) -> u8
inline constexpr uint32_t kRvaIsDeadOrDying    = 0x04E23920u;  // fn(u32 id) -> u8
inline constexpr uint32_t kRvaHealthComp       = 0x05049640u;  // fn(u32 id) -> health component
inline constexpr uint32_t kRvaProofsComp       = 0x003DDB40u;  // fn(u32 id) -> damage proofs component
inline constexpr uint32_t kRvaPedFlagsComp     = 0x04EF6280u;  // fn(u32 id) -> ped flags component
inline constexpr uint32_t kRvaCompanionLocks   = 0x04BBC750u;  // fn(health data, health comp, u8 on)
inline constexpr uint32_t kRvaSetPedConfigFlag = 0x01267370u;  // fn(CPed*, u32 flag, u8 on)
inline constexpr uint32_t kRvaUnlockReserves   = 0x0597FFA0u;  // fn(health data)
inline constexpr uint32_t kRvaIsProtagonist    = 0x00E8D610u;  // fn(CEntity*) -> u8 (Jason/Lucia)
inline constexpr uint32_t kRvaPlayerGroupComp  = 0x05226DC0u;  // fn(u32 id) -> group component
inline constexpr uint32_t kRvaIsPedInGroup     = 0x039A4D80u;  // fn(manager, group id, CPed*) -> u8
inline constexpr uint32_t kRvaResolvePed       = 0x0526E340u;  // fn(const 16B handle*) -> CPed*

struct CalledSig {
    const char* name;
    uint32_t    rva;
    uint8_t     bytes[8];
};

inline constexpr std::size_t kCalledSigCount = 15u;
inline constexpr std::array<CalledSig, kCalledSigCount> kCalledSigs = {{
    {"GetPlayerInfo",    kRvaGetPlayerInfo,    {0x89, 0xC8, 0x25, 0x00, 0x00, 0x3E, 0x00, 0x3D}},
    {"GetSafezone",      kRvaGetSafezone,      {0x48, 0x83, 0xEC, 0x28, 0xE8, 0x87, 0xC6, 0xD3}},
    {"IdOfHash",         kRvaIdOfHash,         {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC}},
    {"IsFriendly",       kRvaIsFriendly,       {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54}},
    {"IsDeadOrDying",    kRvaIsDeadOrDying,    {0x48, 0x83, 0xEC, 0x28, 0xE8, 0x17, 0x00, 0x00}},
    {"HealthComp",       kRvaHealthComp,       {0xB8, 0x11, 0x05, 0x00, 0x00, 0x48, 0x8D, 0x15}},
    {"ProofsComp",       kRvaProofsComp,       {0xB8, 0x11, 0x05, 0x00, 0x00, 0x48, 0x8D, 0x15}},
    {"PedFlagsComp",     kRvaPedFlagsComp,     {0x89, 0xC8, 0x25, 0x00, 0x00, 0x3E, 0x00, 0x3D}},
    {"CompanionLocks",   kRvaCompanionLocks,   {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x44}},
    {"SetPedConfigFlag", kRvaSetPedConfigFlag, {0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28}},
    {"UnlockReserves",   kRvaUnlockReserves,   {0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xCE}},
    {"IsProtagonist",    kRvaIsProtagonist,    {0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x85, 0xC9}},
    {"PlayerGroupComp",  kRvaPlayerGroupComp,  {0x89, 0xC8, 0x25, 0x00, 0x00, 0x3E, 0x00, 0x3D}},
    {"IsPedInGroup",     kRvaIsPedInGroup,     {0x56, 0x48, 0x83, 0xEC, 0x20, 0x4D, 0x85, 0xC0}},
    {"ResolvePed",       kRvaResolvePed,       {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x86, 0x8F}},
}};

enum DetourId : std::size_t {
    // Area checks (7)
    dCheckBit = 0,
    dCheckMask,
    dSpatial,
    dVehBit,
    dTargetLocks,
    dNoCombat,
    dAccum,
    // Gun / weapon / input / friendly checks (22)
    dSafetyTarget,
    dTargetingBlocked,
    dCanFire,
    dDisableFiring,
    dInputDisable,
    dInputRelated,
    dDefensive,
    dHoldF610,
    dHoldEA20,
    dHoldFB720,
    dReticle,
    dLockOnFriendly,
    dGunTaskFriendly,
    dCanFireFriendly,
    dUseCode,
    dCannotFireAtPed,
    dZoneCombat,
    dFireAtTarget,
    dAttackTarget,
    dFireAtEntity,
    dBlockReason,
    dBlockInner,
    // Bullet hit / damage / reserve lock checks (6)
    dIgnoreBulletHit,
    dBulletCollide,
    dIsImmune,
    dCanBeDamaged,
    dTakeDamage,
    dReserveLock,
    dCount
};

struct DetourSpec {
    DetourId    id;
    uint32_t    rva;
    uint8_t     headLen;
    uint8_t     checkLen;
    uint8_t     head[20];
    const char* name;
};

inline constexpr std::array<DetourSpec, dCount> kDetourSpecs = {{
    {dCheckBit, 0x04F68BD0u, 6u, 6u,
     {0x56, 0x57, 0x48, 0x83, 0xEC, 0x58}, "area bit at a position"},
    {dCheckMask, 0x005778D0u, 5u, 12u,
     {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0xB8, 0x02, 0x00, 0x00}, "area mask at a position"},
    {dSpatial, 0x05289370u, 8u, 13u,
     {0x48, 0x83, 0xEC, 0x38, 0xC5, 0xF8, 0x28, 0x01, 0x48, 0x8D, 0x4C, 0x24, 0x20}, "area bit at a place"},
    {dVehBit, 0x00D66390u, 10u, 10u,
     {0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x90, 0x02, 0x00, 0x00}, "vehicle area bit"},
    {dTargetLocks, 0x0103CD40u, 6u, 19u,
     {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x18, 0x02, 0x00, 0x00},
     "targeting area locks"},
    {dNoCombat, 0x00FB9530u, 7u, 7u,
     {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30}, "target in a no-combat zone"},
    {dAccum, 0x040F3260u, 6u, 9u,
     {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCE}, "area-lock build"},
    {dSafetyTarget, 0x0103B570u, 6u, 9u,
     {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCE}, "weapon safety target"},
    {dTargetingBlocked, 0x00D1BB00u, 6u, 14u,
     {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x20}, "is targeting blocked"},
    {dCanFire, 0x003497A0u, 7u, 14u,
     {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x60, 0x01, 0x00, 0x00}, "can fire weapon"},
    {dDisableFiring, 0x04512980u, 5u, 7u,
     {0x53, 0x48, 0x83, 0xEC, 0x20, 0x89, 0xD3}, "disable player firing"},
    {dInputDisable, 0x0198C8A0u, 5u, 9u,
     {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x28}, "input disable"},
    {dInputRelated, 0x00E77590u, 5u, 9u,
     {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x28}, "input disable, related"},
    {dDefensive, 0x0089F650u, 6u, 6u,
     {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28}, "defensive"},
    {dHoldF610, 0x0089F610u, 5u, 5u,
     {0x53, 0x48, 0x83, 0xEC, 0x20}, "hold back (gun task)"},
    {dHoldEA20, 0x0089EA20u, 7u, 7u,
     {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20}, "hold back (targeting)"},
    {dHoldFB720, 0x040FB720u, 7u, 7u,
     {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20}, "hold back (weapon raise)"},
    {dReticle, 0x027F23C0u, 6u, 19u,
     {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x58, 0x04, 0x00, 0x00},
     "crosshair"},
    {dLockOnFriendly, 0x02813110u, 6u, 6u,
     {0x56, 0x57, 0x48, 0x83, 0xEC, 0x38}, "lock-on friendly filter"},
    {dGunTaskFriendly, 0x036F9A80u, 5u, 9u,
     {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x38}, "gun task friendly"},
    {dCanFireFriendly, 0x00D1B470u, 5u, 10u,
     {0x56, 0x48, 0x83, 0xEC, 0x40, 0xC5, 0xF8, 0x28, 0x41, 0x70}, "can fire, friendly"},
    {dUseCode, 0x017B34A0u, 6u, 14u,
     {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x50}, "weapon use code"},
    {dCannotFireAtPed, 0x027FE400u, 5u, 10u,
     {0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x30}, "cannot fire at ped"},
    {dZoneCombat, 0x008EC540u, 5u, 13u,
     {0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x80, 0x00, 0x00, 0x00}, "zone combat block"},
    {dFireAtTarget, 0x037B5720u, 6u, 9u,
     {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xD6}, "can fire at target"},
    {dAttackTarget, 0x0379E6E0u, 5u, 13u,
     {0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x49, 0x89, 0xD6}, "can attack target"},
    {dFireAtEntity, 0x00D1C240u, 6u, 19u,
     {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x98, 0x00, 0x00, 0x00},
     "can fire at entity"},
    {dBlockReason, 0x00632380u, 6u, 12u,
     {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x8B, 0xB9, 0x9C, 0x00, 0x00, 0x00}, "weapon block reason"},
    {dBlockInner, 0x0379E800u, 8u, 11u,
     {0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x38, 0x48, 0x85, 0xC9}, "weapon block reason, inner"},
    {dIgnoreBulletHit, 0x01F86400u, 6u, 16u,
     {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x38},
     "should ignore bullet hit"},
    {dBulletCollide, 0x01BA2310u, 5u, 8u,
     {0x56, 0x48, 0x83, 0xEC, 0x20, 0x40, 0xB6, 0x01}, "can bullet collide"},
    {dIsImmune, 0x04626D50u, 6u, 14u,
     {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x40}, "is entity immune"},
    {dCanBeDamaged, 0x0195AC80u, 6u, 9u,
     {0x56, 0x57, 0x48, 0x83, 0xEC, 0x38, 0x48, 0x89, 0xCE}, "can be damaged"},
    {dTakeDamage, 0x00540B00u, 5u, 12u,
     {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x38}, "can entity take damage"},
    {dReserveLock, 0x04BE0ED0u, 7u, 7u,
     {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x50}, "health reserve lock"},
}};

struct FriendSiteSpec {
    uint32_t rva;
    uint8_t  oldBytes[5];
    bool     targetFirst;  // true: (target, viewer, ...), false: (player, target, ...)
    const char* name;
};

inline constexpr std::size_t kFriendSiteCount = 12u;
inline constexpr std::array<FriendSiteSpec, kFriendSiteCount> kFriendSiteSpecs = {{
    {0x004E952Au, {0xE8, 0xF1, 0x6B, 0xAF, 0x04}, false, "aim at friendly hold"},
    {0x01240FF1u, {0xE8, 0x2A, 0xF1, 0xD9, 0x03}, false, "gun aim task"},
    {0x0351F331u, {0xE8, 0xEA, 0x0D, 0xAC, 0x01}, false, "aim assist target"},
    {0x00DD5E68u, {0xE8, 0xB3, 0xA2, 0x20, 0x04}, false, "crosshair target"},
    {0x043FFD80u, {0xE8, 0x9B, 0x03, 0xBE, 0x00}, false, "aiming-at-friendly pose"},
    {0x036EDCF4u, {0xE8, 0x27, 0x24, 0x8F, 0x01}, false, "gun action"},
    {0x0103D139u, {0xE8, 0xE2, 0x2F, 0xFA, 0x03}, false, "targeting locks 1"},
    {0x0103D32Fu, {0xE8, 0xEC, 0x2D, 0xFA, 0x03}, false, "targeting locks 2"},
    {0x028054E0u, {0xE8, 0x3B, 0xAC, 0x7D, 0x02}, false, "vehicle lock-on"},
    {0x02528432u, {0xE8, 0xE9, 0x7C, 0xAB, 0x02}, false, "bullet aim assist"},
    {0x016B23B3u, {0xE8, 0x68, 0xDD, 0x92, 0x03}, true,  "lock-on threat grade"},
    {0x04FE0838u, {0xE8, 0xE3, 0xF8, 0xFF, 0xFF}, false, "melee targeting"},
}};

inline constexpr std::size_t kTotalCheckCount = dCount + kFriendSiteCount;  // 47 checks

// 58 combat / weapon / movement / throwing inputs kept enabled while Use Weapons (or Attack Anyone for melee) is live.
inline constexpr std::size_t kKeepInputCount = 58u;
inline constexpr std::array<const char*, kKeepInputCount> kKeepInputNames = {{
    "INPUT_ATTACK", "INPUT_AIM", "INPUT_TOGGLE_HOLSTER", "INPUT_VEH_TOGGLE_HOLSTER", "INPUT_OPEN_WHEEL_MENU",
    "INPUT_RELOAD", "INPUT_DETONATE", "INPUT_WEAPON_SPECIAL", "INPUT_WEAPON_SPECIAL_TWO", "INPUT_VEH_AIM",
    "INPUT_VEH_ATTACK", "INPUT_VEH_PASSENGER_AIM", "INPUT_VEH_PASSENGER_ATTACK", "INPUT_VEH_SELECT_NEXT_WEAPON",
    "INPUT_VEH_SELECT_PREV_WEAPON", "INPUT_MELEE_ATTACK_LIGHT", "INPUT_MELEE_ATTACK_HEAVY", "INPUT_MELEE_BLOCK",
    "INPUT_QUICK_EQUIP_ITEM", "INPUT_SPRINT", "INPUT_JUMP", "INPUT_DUCK", "INPUT_COVER", "INPUT_DIVE",
    "INPUT_ACCURATE_AIM", "INPUT_MELEE_ATTACK", "INPUT_MELEE_GRAPPLE", "INPUT_MELEE_GRAPPLE_ATTACK", "INPUT_NEXT_WEAPON",
    "INPUT_PREV_WEAPON", "INPUT_SELECT_NEXT_WEAPON", "INPUT_SELECT_PREV_WEAPON", "INPUT_SELECT_ITEM_WHEEL",
    "INPUT_SELECT_NEXT_WHEEL", "INPUT_SELECT_QUICKSELECT_THROWN", "INPUT_SELECT_QUICKSELECT_SIDEARMS_LEFT",
    "INPUT_SELECT_QUICKSELECT_SIDEARMS_RIGHT", "INPUT_SELECT_QUICKSELECT_PRIMARY_LONGARM",
    "INPUT_SELECT_QUICKSELECT_SECONDARY_LONGARM", "INPUT_SELECT_QUICKSELECT_MELEE_NO_UNARMED",
    "INPUT_SELECT_QUICKSELECT_UNARMED", "INPUT_SELECT_QUICKSELECT_DUALWIELD", "INPUT_SELECT_WEAPON_UNARMED",
    "INPUT_SELECT_WEAPON_MELEE", "INPUT_SELECT_WEAPON_HANDGUN", "INPUT_SELECT_WEAPON_SHOTGUN", "INPUT_SELECT_WEAPON_SMG",
    "INPUT_SELECT_WEAPON_AUTO_RIFLE", "INPUT_SELECT_WEAPON_SNIPER", "INPUT_SELECT_WEAPON_HEAVY",
    "INPUT_SELECT_WEAPON_SPECIAL", "INPUT_PICKUP_CARRIABLE", "INPUT_PICKUP_CARRIABLE2", "INPUT_INTERACT_HIT_CARRIABLE",
    "INPUT_THROW", "INPUT_THROW_GRENADE", "INPUT_ATTACK2", "INPUT_MELEE_COUNTER",
}};

// Verified VISE 1.0.2.1 native hashes used by No Restricted Areas (zero ViceHook.dll dependency):
inline constexpr uint64_t kNatPlayerPedId                = 0x6471F11FF69D8A77ull;
inline constexpr uint64_t kNatGetPlayerIndex             = 0x26A8372BB81C7A4Full;
inline constexpr uint64_t kNatDoesEntityExist            = 0xD1F0E9882BD42914ull;
inline constexpr uint64_t kNatGetEntityCoords            = 0x6C660BB25792A0F9ull;
inline constexpr uint64_t kNatIsEntityAPed               = 0xD225B15A307E896Eull;
inline constexpr uint64_t kNatGetEntityHealth            = 0x158C3F087DC97878ull;
inline constexpr uint64_t kNatGetEntityMaxHealth         = 0x92E8F3C3EA28A89Full;
inline constexpr uint64_t kNatGetFreeAimingEntity        = 0xF47CF152597E83EEull;
inline constexpr uint64_t kNatGetPlayerTargetEntity      = 0x6637598F5199C222ull;
inline constexpr uint64_t kNatGetMeleeTargetForPed       = 0xED6802C6E75C1611ull;
inline constexpr uint64_t kNatIsPedDeadOrDying           = 0x7736AFC7CCE82124ull;
inline constexpr uint64_t kNatIsPedAPlayer               = 0x73934974EDACB3CBull;
inline constexpr uint64_t kNatGetPedNearbyPeds           = 0x8173B594DC070A03ull;
inline constexpr uint64_t kNatStopPedSpeaking            = 0xAADF1C2C629B28BFull;
inline constexpr uint64_t kNatStopCurrentPlayingSpeech   = 0x907E26F2862D0F19ull;
inline constexpr uint64_t kNatIsAnySpeechPlaying         = 0xA05C61368D6F8DCAull;
inline constexpr uint64_t kNatGetPlayingSpeechContext    = 0x56C92433B5671DD7ull;

}  // namespace kuro::ra
