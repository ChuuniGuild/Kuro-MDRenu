// ct_sites.h -- Combat Trace Finder V2 verified 1.0.2.1 hook site table.
// Byte provenance: pinned Americas 1.0.2.1 target image
// sha256 e95020b2fa4a721db3df59fdecf75621730ac559d8835252f6c3b658d5a08993.
// All 10 sites (C01..C10) are 16-byte aligned .pdata function entries with clean 5-7 byte
// prologues (zero RIP-relative instructions, zero branches in initial bytes), host-managed
// via VISE ABI 1.6+ register_hook (5-byte EntryHook), and zero collisions with Kuro's 61
// anchors, 62 Restricted Areas sites, 3 PhoneTrace sites, or VISE 0.9.1's 14 hook sites.
#pragma once

#include <cstdint>

namespace ct {

inline constexpr uint8_t kCtSiteCount = 10u;

enum class CtSiteGroup : uint8_t {
    Combat = 0,
};

struct CtSite {
    uint8_t     id;           // 1..10 = Combat V2 (C01..C10)
    CtSiteGroup group;
    const char* code;         // e.g. "C01".."C10"
    const char* name;
    uint32_t    rva;
    uint8_t     bytes[20];    // exact first 20 bytes verified on Americas 1.0.2.1
    uint8_t     arity;        // exact Windows x64 parameter count
    bool        returnsValue; // live AL/EAX/RAX return value must be preserved
    const char* note;
};

inline constexpr CtSite kCtSites[kCtSiteCount] = {
    // Core melee task + action starter (live-proven in V1)
    {
        0x01u, CtSiteGroup::Combat, "C01", "melee_decide", 0x0463B5B0u,
        { 0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53,
          0x48, 0x81, 0xEC, 0x10, 0x07, 0x00, 0x00, 0xC5, 0xF8, 0x29 },
        2u, false,
        "Melee task event-6 decide handler (task*, ped*); logs vptr, state, flags, target handle."
    },
    {
        0x02u, CtSiteGroup::Combat, "C02", "melee_action_start", 0x037B57C0u,
        { 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57,
          0x55, 0x53, 0x48, 0x83, 0xEC, 0x78, 0xC5, 0xF8, 0x29, 0x7C },
        7u, true,
        "Engine melee-action starter (ped*, ctx*, actionId, extraPtr, arg5, arg6, arg7) -> u8; auto-grab on ok=1."
    },
    {
        0x03u, CtSiteGroup::Combat, "C03", "melee_bitset_set", 0x01B2D7B0u,
        { 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x50, 0x48, 0x89, 0xCF,
          0x8B, 0x89, 0x9C, 0x00, 0x00, 0x00, 0x44, 0x89, 0xC3, 0x89 },
        3u, false,
        "Melee disable bitset setter (ped*, flagId, value) writing [meleeComp+0x610]."
    },
    {
        0x04u, CtSiteGroup::Combat, "C04", "melee_task_reassert", 0x04644C60u,
        { 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57,
          0x55, 0x53, 0x48, 0x81, 0xEC, 0xF8, 0x00, 0x00, 0x00, 0xC5 },
        2u, false,
        "Engagement strike selection (task*, ped*); logs [task+0xA98], target ptr/type, auto-grab on 0x00->0x80."
    },

    // V2 upstream fire-vs-melee decision chain (verified against pinned 1.0.2.1 target image)
    {
        0x05u, CtSiteGroup::Combat, "C05", "combat_gate", 0x036AF790u,
        { 0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81,
          0xEC, 0xB8, 0x0A, 0x00, 0x00, 0x48, 0x89, 0xD6, 0x48, 0x89 },
        2u, true,
        "Weapon/combat task decision gate vtable+0x1C0 (task*, pedRef**) -> u64 state; falls through to C06."
    },
    {
        0x06u, CtSiteGroup::Combat, "C06", "gun_melee_divert", 0x036B0490u,
        { 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x40, 0x48, 0x89, 0xCF,
          0x49, 0x8B, 0x08, 0x4C, 0x89, 0xC6, 0x48, 0x89, 0xD3, 0xE8 },
        3u, true,
        "Derived +0x528 firearm-melee divert (task*, pedRef**, attackCtxRef*) -> u64 (1 vs 0x11C); calls C02 arg5=0x135."
    },
    {
        0x07u, CtSiteGroup::Combat, "C07", "weapon_melee_attempt", 0x036AF080u,
        { 0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81,
          0xEC, 0xD8, 0x0A, 0x00, 0x00, 0x48, 0x89, 0xD6, 0x48, 0x89 },
        2u, true,
        "Weapon-aware melee attempt sibling (task*, pedRef**) -> u64; 0x13D family."
    },
    {
        0x08u, CtSiteGroup::Combat, "C08", "melee_event1_decide", 0x04639FB0u,
        { 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x40, 0x8B, 0x9A, 0x9C,
          0x00, 0x00, 0x00, 0x48, 0x89, 0xCE, 0x48, 0x89, 0xD7, 0x89 },
        2u, false,
        "Melee task event-1 phase-1 decide handler (task*, ped*); exact caller B (0x0463A0A4) of C02."
    },
    {
        0x09u, CtSiteGroup::Combat, "C09", "vt2_task_ctor", 0x04640B70u,
        { 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57,
          0x55, 0x53, 0x48, 0x83, 0xEC, 0x78, 0xC5, 0x78, 0x29, 0x4C },
        5u, true,
        "VT2 melee engagement task constructor (newTask*, src*, ctx*, flag, arg5) -> void*; logs caller RVA."
    },
    {
        0x0Au, CtSiteGroup::Combat, "C10", "strike_queue_start", 0x04646DD0u,
        { 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57,
          0x55, 0x53, 0x48, 0x83, 0xEC, 0x38, 0xF6, 0x81, 0x98, 0x0A },
        4u, false,
        "Strike-move queue starter (task*, pedRef*, cands*, moveId); logs moveId & target type, auto-grab trigger."
    },
};

}  // namespace ct
