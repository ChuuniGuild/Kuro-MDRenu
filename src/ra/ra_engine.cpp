// ra_engine.cpp -- Upstream Kerosene v0.14.0 No Restricted Areas ported cleanly to VISE.
// Ported from ACDevkit/Kerosene src/restricted.cpp (MIT License, PR #290 by artinMirzay).
// Zero ViceHook.dll dependency; respects Kuro Story Lock; pins DLL if teardown cannot safely restore.
#include "ra_engine.h"
#include "ra_sites.h"

#include <windows.h>
#include <intrin.h>
#include <tlhelp32.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fstream>

#pragma intrinsic(_ReturnAddress)

namespace kuro::ra {

uint32_t joaatLower(const char* text) noexcept {
    if (!text) return 0u;
    uint32_t h = 0u;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(text); *p != 0u; ++p) {
        unsigned char c = *p;
        if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c + ('a' - 'A'));
        h += c;
        h += (h << 10u);
        h ^= (h >> 6u);
    }
    h += (h << 3u);
    h ^= (h >> 11u);
    h += (h << 15u);
    return h;
}

namespace {

// ---------------------------------------------------------------------------
// Global process-wide detour state (single RestrictedAreasEngine per process)
// ---------------------------------------------------------------------------

RaLogFn g_logger;

void raLog(const char* fmt, ...) noexcept {
    if (!g_logger || !fmt) return;
    char buf[512]{};
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    try {
        g_logger(buf);
    } catch (...) {
    }
}

void pinSelfModule() noexcept {
    HMODULE self = nullptr;
    (void)GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCWSTR>(&pinSelfModule),
        &self);
}

// Lifecycle state for the live Windows x64 detour backend:
//   0 = never installed, 1 = hooks in place, 2 = cleanly torn down (re-armable), -1 = unavailable/pinned
int         g_state          = 0;
std::string g_why{};
int         g_inPlace        = 0;
int         g_total          = 0;
uintptr_t   g_base           = 0u;
bool        g_baseVerified   = false;
uintptr_t   g_configuredBase            = 0u;
uint32_t    g_configuredMappedImageSize = 0u;
bool        g_configuredAllowExpanded   = false;
bool        g_unhooked                  = false;

volatile long      g_gunLive    = 0;
volatile long      g_hurtLive   = 0;
volatile long      g_carLive    = 0;
volatile long      g_spareLive  = 1;
volatile long      g_inside     = 0;
volatile long long g_lifts      = 0;
volatile long long g_youPed     = 0;
volatile long long g_youTgt     = 0;
volatile long      g_youId      = -1;
volatile float     g_youPos[3]  = {};
volatile long long g_shotAt     = 0;
volatile long long g_shotAtWhen = 0;

volatile long long g_blockKept   = 0;
volatile long long g_blockLifted = 0;
long long          g_keptLogged   = 0;
long long          g_liftedLogged = 0;

struct InsideGuard {
    InsideGuard() noexcept { _InterlockedIncrement(&g_inside); }
    ~InsideGuard() noexcept { _InterlockedDecrement(&g_inside); }
    InsideGuard(const InsideGuard&) = delete;
    InsideGuard& operator=(const InsideGuard&) = delete;
};

// ---- POD-only SEH-guarded memory & direct game calls ----
bool peek(uintptr_t a, void* out, std::size_t n) noexcept {
    if (a < 0x10000u || !out || n == 0u) return false;
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(a), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

template <class T>
bool rd(uintptr_t a, T* v) noexcept {
    return peek(a, v, sizeof(T));
}

bool put8(uintptr_t a, uint8_t v) noexcept {
    if (a < 0x10000u) return false;
    __try {
        *reinterpret_cast<volatile uint8_t*>(a) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool put32(uintptr_t a, uint32_t v) noexcept {
    if (a < 0x10000u) return false;
    __try {
        *reinterpret_cast<volatile uint32_t*>(a) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uint64_t callId(uintptr_t base, uint32_t rva, uint32_t id, bool* ok) noexcept {
    *ok = false;
    if (base == 0u) return 0u;
    uint64_t r = 0u;
    __try {
        r = reinterpret_cast<uint64_t(__fastcall*)(uint32_t)>(base + rva)(id);
        *ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return r;
}

uint64_t callPtr(uintptr_t base, uint32_t rva, uintptr_t a, bool* ok) noexcept {
    *ok = false;
    if (base == 0u) return 0u;
    uint64_t r = 0u;
    __try {
        r = reinterpret_cast<uint64_t(__fastcall*)(uintptr_t)>(base + rva)(a);
        *ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return r;
}

uint64_t call3(uintptr_t base, uint32_t rva, uint64_t a, uint64_t b, uint64_t c, bool* ok) noexcept {
    *ok = false;
    if (base == 0u) return 0u;
    uint64_t r = 0u;
    __try {
        r = reinterpret_cast<uint64_t(__fastcall*)(uint64_t, uint64_t, uint64_t)>(base + rva)(a, b, c);
        *ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return r;
}

uint32_t callInputId(uintptr_t base, uintptr_t map, uint32_t hash, bool* ok) noexcept {
    *ok = false;
    if (base == 0u) return 0u;
    uint32_t out = 0u;
    __try {
        reinterpret_cast<void(__fastcall*)(uintptr_t, uint32_t*, uint32_t)>(base + kRvaIdOfHash)(map, &out, hash);
        *ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return out & 0xFFFFFFu;
}

bool readable(uintptr_t a, std::size_t n) noexcept {
    if (a < 0x10000u || n == 0u || a + n < a) return false;
    MEMORY_BASIC_INFORMATION mi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(a), &mi, sizeof(mi)) || mi.State != MEM_COMMIT ||
        (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) {
        return false;
    }
    return a + n <= reinterpret_cast<uintptr_t>(mi.BaseAddress) + mi.RegionSize;
}

bool bytesAre(uintptr_t a, const uint8_t* b, std::size_t n) noexcept {
    uint8_t now[24]{};
    return n <= sizeof(now) && readable(a, n) && peek(a, now, n) && std::memcmp(now, b, n) == 0;
}

bool verifyHostImageBase(uintptr_t& baseOut, std::string* whyOut, uintptr_t overrideBase = 0u) noexcept {
    baseOut = 0u;
    // Prefer the resolved pinned Americas 1.0.2.1 target image base from mm::TargetImageMatch so
    // compatibility/translation-layer hosts do not mistakenly inspect their wrapper exe.
    const uintptr_t cand = (overrideBase != 0u)
        ? overrideBase
        : (g_configuredBase != 0u ? g_configuredBase : reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    uint32_t pe = 0u, stamp = 0u, imgSize = 0u;
    if (cand == 0u || !rd(cand + 0x3Cu, &pe) || pe < 0x40u || pe > 0x1000u ||
        !rd(cand + pe + 8u, &stamp) || !rd(cand + pe + 0x50u, &imgSize)) {
        if (whyOut) *whyOut = "game image header unreadable";
        return false;
    }
    constexpr uint32_t kMaxExpandedRaImageSize = 0x20000000u;
    const bool matchesConfiguredExpanded =
        g_configuredAllowExpanded &&
        cand == g_configuredBase &&
        g_configuredMappedImageSize > kExpectedImageSize &&
        g_configuredMappedImageSize <= kMaxExpandedRaImageSize &&
        imgSize == g_configuredMappedImageSize;
    if (stamp != kExpectedPeTimestamp ||
        (imgSize != kExpectedImageSize && !matchesConfiguredExpanded)) {
        if (whyOut) *whyOut = "only supported on Americas 1.0.2.1";
        return false;
    }
    baseOut = cand;
    return true;
}

// ---- Who is who ----
bool isYouPed(uintptr_t p) noexcept {
    return p != 0u && g_youPed != 0 && p == static_cast<uintptr_t>(g_youPed);
}

bool isYouId(uint64_t id) noexcept {
    return g_youId != -1 && static_cast<uint32_t>(id) == static_cast<uint32_t>(g_youId);
}

bool youThis(uint64_t self) noexcept {
    uintptr_t p = 0u;
    return self != 0u && rd(static_cast<uintptr_t>(self) + 8u, &p) && isYouPed(p);
}

bool nearYou(uintptr_t pos) noexcept {
    float q[3]{};
    if (pos == 0u || !peek(pos, q, sizeof(q))) return false;
    const float dx = q[0] - g_youPos[0];
    const float dy = q[1] - g_youPos[1];
    const float dz = q[2] - g_youPos[2];
    return dx * dx + dy * dy + dz * dz <= 900.0f;
}

bool isPed(uint64_t e) noexcept {
    uint8_t t = 0u;
    return e != 0u && rd(static_cast<uintptr_t>(e) + kOffEntityType, &t) && t == 3u;
}

bool spared(uint64_t ped) noexcept {
    if (g_spareLive == 0) return false;
    bool ok = false;
    if ((callPtr(g_base, kRvaIsProtagonist, static_cast<uintptr_t>(ped), &ok) & 0xFFu) != 0u && ok) {
        return true;
    }
    if (g_youId == -1) return false;
    const uintptr_t grp = static_cast<uintptr_t>(
        callId(g_base, kRvaPlayerGroupComp, static_cast<uint32_t>(g_youId), &ok));
    uintptr_t mgr = 0u;
    uint32_t gid = 0u;
    if (!ok || grp == 0u || !rd(grp + 8u, &mgr) || mgr == 0u || !rd(grp + 0x680u, &gid)) return false;
    return (call3(g_base, kRvaIsPedInGroup, mgr, gid, ped, &ok) & 0xFFu) != 0u && ok;
}

bool target(uint64_t e, bool alive) noexcept {
    if (!isPed(e) || isYouPed(static_cast<uintptr_t>(e))) return false;
    if (alive) {
        uint32_t id = 0u;
        bool ok = false;
        if (!rd(static_cast<uintptr_t>(e) + kOffEntityId, &id)) return false;
        if ((callId(g_base, kRvaIsDeadOrDying, id, &ok) & 0xFFu) != 0u && ok) return false;
    }
    return !spared(e);
}

void aimedAt(uint64_t e) noexcept {
    g_shotAt     = static_cast<long long>(e);
    g_shotAtWhen = static_cast<long long>(GetTickCount64());
}

void lifted() noexcept { _InterlockedIncrement64(&g_lifts); }

void noteReason(volatile long long* m, uint32_t r) noexcept {
    if (r < 64u && ((*m & (1ll << r)) == 0)) {
        _InterlockedOr64(m, 1ll << r);
    }
}

// ---- Detour slots & runtime table ----
using HookFn = uint64_t(__fastcall*)(uint64_t, uint64_t, uint64_t, uint64_t);
using Fn5    = uint64_t(__fastcall*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
using Fn6    = uint64_t(__fastcall*)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);

struct DetourRt {
    uint32_t    rva      = 0u;
    uint8_t     headLen  = 0u;
    uint8_t     checkLen = 0u;
    uint8_t     head[20]{};
    HookFn      hook     = nullptr;
    const char* name     = "";
    HookFn      tramp    = nullptr;
    uint8_t*    slot     = nullptr;
    uint8_t     want[8]{};
    uint8_t     orig[8]{};
    bool        ready    = false;
    bool        on       = false;
};

struct FriendSiteRt {
    uint32_t rva         = 0u;
    uint8_t  oldBytes[5]{};
    bool     targetFirst = false;
    bool     ready       = false;
    bool     on          = false;
    uint8_t  want[5]{};
};

DetourRt     g_d[dCount]{};
FriendSiteRt g_sites[kFriendSiteCount]{};
uint8_t*     g_friendSlot = nullptr;
uint8_t*     g_stub       = nullptr;
int          g_slots      = 0;

#define RA_TRAMP(i) g_d[i].tramp

bool areaLive(uint64_t bit) noexcept {
    return isCarTheftAreaBit(static_cast<uint32_t>(bit)) ? (g_carLive != 0) : (g_gunLive != 0);
}

// ---- Input map table ----
struct InputMap {
    volatile long long map   = 0;
    volatile long      ready = 0;  // 1 = ids known, 2 = failed
    uint32_t           id[kKeepInputCount]{};
};
InputMap g_maps[8]{};

int mapSlot(uint64_t map) noexcept {
    for (int i = 0; i < 8; ++i) {
        const long long m = g_maps[i].map;
        if (m == static_cast<long long>(map)) return i;
        if (m == 0) {
            const long long was = _InterlockedCompareExchange64(&g_maps[i].map, static_cast<long long>(map), 0);
            if (was == 0 || was == static_cast<long long>(map)) return i;
        }
    }
    return -1;
}

bool keepInput(uint64_t map, uint64_t idp) noexcept {
    uint32_t id = 0u;
    if ((g_gunLive == 0 && g_hurtLive == 0) || map == 0u || idp == 0u || !peek(static_cast<uintptr_t>(idp), &id, 3u)) {
        return false;
    }
    id &= 0xFFFFFFu;
    const int mi = mapSlot(map);
    if (id == 0u || mi < 0 || g_maps[mi].ready != 1) return false;
    for (std::size_t n = 0u; n < kKeepInputCount; ++n) {
        if (g_maps[mi].id[n] != id) continue;
        if (g_gunLive == 0 && std::strncmp(kKeepInputNames[n], "INPUT_MELEE_", 12u) != 0) return false;
        lifted();
        return true;
    }
    return false;
}

// ---- 35 Detour hook bodies ----
uint64_t __fastcall checkBitHook(uint64_t pos, uint64_t id, uint64_t bit, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dCheckBit)(pos, id, bit, d);
    if (areaLive(bit) && (r & 0xFFu) != 0u && isYouId(id)) { lifted(); r &= ~0xFFull; }
    return r;
}

uint64_t __fastcall checkMaskHook(uint64_t pos, uint64_t id, uint64_t mask, uint64_t item) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dCheckMask)(pos, id, mask, item);
    if (g_gunLive != 0 && (r & 0xFFu) != 0u && isYouId(id)) { lifted(); r &= ~0xFFull; }
    return r;
}

uint64_t __fastcall spatialHook(uint64_t pos, uint64_t bit, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dSpatial)(pos, bit, c, d);
    if (areaLive(bit) && (r & 0xFFu) != 0u && nearYou(static_cast<uintptr_t>(pos))) { lifted(); r &= ~0xFFull; }
    return r;
}

uint64_t __fastcall vehBitHook(uint64_t entity, uint64_t bit, uint64_t ped, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dVehBit)(entity, bit, ped, d);
    if (g_carLive != 0 && (r & 0xFFu) != 0u && isYouPed(static_cast<uintptr_t>(ped))) { lifted(); r &= ~0xFFull; }
    return r;
}

uint64_t __fastcall targetLocksHook(uint64_t self, uint64_t a, uint64_t b, uint64_t d) noexcept {
    InsideGuard in;
    const bool lift = g_gunLive != 0 && self != 0u && g_youTgt != 0 && self == static_cast<uint64_t>(g_youTgt);
    if (lift) (void)put8(static_cast<uintptr_t>(self) + 0x15F0u, 1u);
    const uint64_t r = RA_TRAMP(dTargetLocks)(self, a, b, d);
    uint8_t f[4]{};
    if (lift && peek(static_cast<uintptr_t>(self) + 0x15F0u, f, 4u) && (f[0] | f[1] | f[2] | f[3]) != 0u) {
        for (uintptr_t i = 0u; i < 4u; ++i) (void)put8(static_cast<uintptr_t>(self) + 0x15F0u + i, 0u);
        lifted();
    }
    return r;
}

uint64_t __fastcall noCombatHook(uint64_t attacker, uint64_t tgt, uint64_t pos, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dNoCombat)(attacker, tgt, pos, d);
    if (g_gunLive != 0 && (r & 0xFFu) != 0u && isYouPed(static_cast<uintptr_t>(attacker))) { lifted(); r &= ~0xFFull; }
    return r;
}

uint64_t __fastcall accumHook(uint64_t ctx, uint64_t b, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    const uint64_t r = RA_TRAMP(dAccum)(ctx, b, c, d);
    uintptr_t m = 0u;
    uint32_t w[3]{};
    if (g_gunLive != 0 && ctx != 0u && rd(static_cast<uintptr_t>(ctx) + 0x10u, &m) && m != 0u &&
        peek(m, w, sizeof(w)) && (w[0] | w[1] | w[2]) != 0u) {
        for (uintptr_t i = 0u; i < 3u; ++i) (void)put32(m + 4u * i, 0u);
        lifted();
    }
    return r;
}

uint64_t __fastcall safetyTargetHook(uint64_t tgt, uint64_t b, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dSafetyTarget)(tgt, b, c, d);
    if (g_gunLive != 0 && r != 0u && youThis(tgt) && !(isPed(r) && (g_hurtLive == 0 || spared(r)))) {
        lifted();
        r = 0u;
    }
    return r;
}

uint64_t __fastcall targetingBlockedHook(uint64_t ped, uint64_t slot, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dTargetingBlocked)(ped, slot, c, d);
    if (g_gunLive != 0 && (r & 0xFFu) != 0u && isYouPed(static_cast<uintptr_t>(ped))) {
        if (const uintptr_t t = static_cast<uintptr_t>(g_youTgt); t != 0u) {
            (void)put8(t + 0x15F0u, 0u);
            (void)put8(t + 0x15F2u, 0u);
            (void)put8(t + 0x15F3u, 0u);
        }
        lifted();
        r &= ~0xFFull;
    }
    return r;
}

uint64_t __fastcall canFireHook(uint64_t ctx, uint64_t kase, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dCanFire)(ctx, kase, c, d);
    uintptr_t shooter = 0u;
    const uint32_t k = static_cast<uint32_t>(kase);
    const bool allowLift = (k >= 4u && k <= 7u) ? (g_hurtLive != 0) : ((k == 0x0Du || k == 0x19u) && g_gunLive != 0);
    if ((r & 0xFFu) != 0u && allowLift && ctx != 0u && rd(static_cast<uintptr_t>(ctx), &shooter) && isYouPed(shooter)) {
        lifted();
        r &= ~0xFFull;
    }
    return r;
}

uint64_t __fastcall disableFiringHook(uint64_t player, uint64_t disable, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    if (g_gunLive != 0 && (disable & 0xFFu) != 0u) {
        lifted();
        return 0u;
    }
    return RA_TRAMP(dDisableFiring)(player, disable, c, d);
}

uint64_t __fastcall inputDisableHook(uint64_t map, uint64_t idp, uint64_t flag, uint64_t d) noexcept {
    InsideGuard in;
    return keepInput(map, idp) ? 0u : RA_TRAMP(dInputDisable)(map, idp, flag, d);
}

uint64_t __fastcall inputRelatedHook(uint64_t map, uint64_t idp, uint64_t flag, uint64_t d) noexcept {
    InsideGuard in;
    return keepInput(map, idp) ? 0u : RA_TRAMP(dInputRelated)(map, idp, flag, d);
}

uint64_t __fastcall defensiveHook(uint64_t ped, uint64_t flags, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dDefensive)(ped, flags, c, d);
    if (g_gunLive != 0 && (r & 0xFFu) != 0u && isYouPed(static_cast<uintptr_t>(ped))) { lifted(); r &= ~0xFFull; }
    return r;
}

uint64_t holdBack(DetourId which, uint64_t self, uint64_t b, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(which)(self, b, c, d);
    if (g_gunLive != 0 && (r & 0xFFu) != 0u && youThis(self)) { lifted(); r &= ~0xFFull; }
    return r;
}

uint64_t __fastcall holdF610Hook(uint64_t s, uint64_t b, uint64_t c, uint64_t d) noexcept {
    return holdBack(dHoldF610, s, b, c, d);
}
uint64_t __fastcall holdEA20Hook(uint64_t s, uint64_t b, uint64_t c, uint64_t d) noexcept {
    return holdBack(dHoldEA20, s, b, c, d);
}
uint64_t __fastcall holdFB720Hook(uint64_t s, uint64_t b, uint64_t c, uint64_t d) noexcept {
    return holdBack(dHoldFB720, s, b, c, d);
}

uint64_t __fastcall reticleHook(uint64_t hud, uint64_t ped, uint64_t weapon, uint64_t out) noexcept {
    InsideGuard in;
    const uint64_t r = RA_TRAMP(dReticle)(hud, ped, weapon, out);
    uint8_t x = 0u;
    if (g_gunLive != 0 && out != 0u && isYouPed(static_cast<uintptr_t>(ped)) &&
        rd(static_cast<uintptr_t>(out), &x) && x != 0u && put8(static_cast<uintptr_t>(out), 0u)) {
        lifted();
    }
    return r;
}

uint64_t __fastcall lockOnFriendlyHook(uint64_t t, uint64_t b, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dLockOnFriendly)(t, b, c, d);
    if (g_hurtLive != 0 && (r & 0xFFu) == 0u && g_youPed != 0 && target(t, false)) {
        lifted();
        r = (r & ~0xFFull) | 1u;
    }
    return r;
}

uint64_t __fastcall gunTaskFriendlyHook(uint64_t task, uint64_t ped, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dGunTaskFriendly)(task, ped, c, d);
    if (g_hurtLive != 0 && (r & 0xFFu) != 0u && isYouPed(static_cast<uintptr_t>(ped))) {
        lifted();
        r &= ~0xFFull;
    }
    return r;
}

uint64_t __fastcall canFireFriendlyHook(uint64_t ped, uint64_t b, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dCanFireFriendly)(ped, b, c, d);
    if (g_hurtLive != 0 && (r & 0xFFu) == 0u && isYouPed(static_cast<uintptr_t>(ped))) {
        lifted();
        r = (r & ~0xFFull) | 1u;
    }
    return r;
}

uint64_t __fastcall useCodeHook(uint64_t ped, uint64_t b, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dUseCode)(ped, b, c, d);
    const uint32_t code = static_cast<uint32_t>(r);
    if (g_gunLive != 0 && code != 1u &&
        (code == 0x19u || code == 0x1Au || code == 0x1Fu || code == 0x21u || code == 0x23u) &&
        isYouPed(static_cast<uintptr_t>(ped))) {
        lifted();
        r = (r & ~0xFFFFFFFFull) | 1u;
    }
    return r;
}

uint64_t __fastcall cannotFireAtPedHook(uint64_t player, uint64_t t, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dCannotFireAtPed)(player, t, c, d);
    if (g_hurtLive != 0 && (r & 0xFFu) != 0u && isYouPed(static_cast<uintptr_t>(player)) && target(t, false)) {
        aimedAt(t);
        lifted();
        r &= ~0xFFull;
    }
    return r;
}

uint64_t __fastcall zoneCombatHook(uint64_t player, uint64_t t, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dZoneCombat)(player, t, c, d);
    if (g_gunLive != 0 && static_cast<uint32_t>(r) != 0u && isYouPed(static_cast<uintptr_t>(player))) {
        lifted();
        r &= ~0xFFFFFFFFull;
    }
    return r;
}

uint64_t __fastcall fireAtTargetHook(uint64_t player, uint64_t t, uint64_t flags, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dFireAtTarget)(player, t, flags, d);
    const uint32_t why = static_cast<uint32_t>(r);
    if (g_hurtLive != 0 &&
        (why == 5u || why == 6u || why == 7u || why == 0x18u || why == 0x29u || why == 0x2Au) &&
        isYouPed(static_cast<uintptr_t>(player)) && target(t, false)) {
        aimedAt(t);
        lifted();
        r &= ~0xFFFFFFFFull;
    }
    return r;
}

uint64_t __fastcall attackTargetHook(uint64_t player, uint64_t t, uint64_t a3, uint64_t a4, uint64_t a5) noexcept {
    InsideGuard in;
    uint64_t r = reinterpret_cast<Fn5>(RA_TRAMP(dAttackTarget))(player, t, a3, a4, a5);
    const uint32_t why = static_cast<uint32_t>(r);
    if (g_hurtLive != 0 && why >= 0x19u && why <= 0x1Cu &&
        isYouPed(static_cast<uintptr_t>(player)) && target(t, false)) {
        aimedAt(t);
        lifted();
        r &= ~0xFFFFFFFFull;
    }
    return r;
}

uint64_t __fastcall fireAtEntityHook(uint64_t attacker, uint64_t wi, uint64_t t, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dFireAtEntity)(attacker, wi, t, d);
    if (g_hurtLive != 0 && isYouPed(static_cast<uintptr_t>(attacker)) && target(t, false)) {
        aimedAt(t);
        if ((r & 0xFFu) == 0u) {
            lifted();
            r = (r & ~0xFFull) | 1u;
        }
    }
    return r;
}

uint64_t __fastcall blockReasonHook(uint64_t ped, uint64_t b, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dBlockReason)(ped, b, c, d);
    const uint32_t why = static_cast<uint32_t>(r);
    if (g_gunLive == 0 || why == 0u || !isYouPed(static_cast<uintptr_t>(ped))) return r;
    if (isLiftedOuterBlockReason(why)) {
        noteReason(&g_blockLifted, why);
        lifted();
        return r & ~0xFFFFFFFFull;
    }
    noteReason(&g_blockKept, why);
    return r;
}

uint64_t __fastcall blockInnerHook(uint64_t ped, uint64_t flags, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dBlockInner)(ped, flags, c, d);
    uint32_t why = static_cast<uint32_t>(r);
    if (g_gunLive == 0 || why == 0u || !isYouPed(static_cast<uintptr_t>(ped))) return r;
    if (why == 0x0Au && flags != 0u) {
        uint32_t f = 0u;
        if (rd(static_cast<uintptr_t>(flags), &f)) {
            f |= 1u;
            r = RA_TRAMP(dBlockInner)(ped, reinterpret_cast<uint64_t>(&f), c, d);
            why = static_cast<uint32_t>(r);
            noteReason(&g_blockLifted, 0x0Au);
            if (why == 0u) {
                lifted();
                return r;
            }
        }
    }
    if (isLiftedInnerBlockReason(why)) {
        noteReason(&g_blockLifted, why);
        lifted();
        return r & ~0xFFFFFFFFull;
    }
    noteReason(&g_blockKept, why);
    return r;
}

uint64_t __fastcall ignoreBulletHitHook(uint64_t t, uint64_t attacker, uint64_t type, uint64_t out) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dIgnoreBulletHit)(t, attacker, type, out);
    uint8_t skip = 0u;
    if (out != 0u) (void)rd(static_cast<uintptr_t>(out), &skip);
    if (g_hurtLive != 0 && isYouPed(static_cast<uintptr_t>(attacker)) && target(t, false)) {
        aimedAt(t);
        if ((r & 0xFFu) != 0u || skip != 0u) {
            if (skip != 0u) (void)put8(static_cast<uintptr_t>(out), 0u);
            lifted();
            r &= ~0xFFull;
        }
    }
    return r;
}

uint64_t __fastcall bulletCollideHook(uint64_t e, uint64_t b, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dBulletCollide)(e, b, c, d);
    if (g_hurtLive != 0 && (r & 0xFFu) == 0u && target(e, false)) {
        lifted();
        r = (r & ~0xFFull) | 1u;
    }
    return r;
}

uint64_t __fastcall isImmuneHook(uint64_t e, uint64_t ev, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dIsImmune)(e, ev, c, d);
    if (g_hurtLive != 0 && (r & 0xFFu) != 0u && target(e, true)) {
        lifted();
        r &= ~0xFFull;
    }
    return r;
}

uint64_t __fastcall canBeDamagedHook(uint64_t e, uint64_t b, uint64_t c, uint64_t d) noexcept {
    InsideGuard in;
    uint64_t r = RA_TRAMP(dCanBeDamaged)(e, b, c, d);
    if (g_hurtLive != 0 && (r & 0xFFu) == 0u && target(e, true)) {
        lifted();
        r = (r & ~0xFFull) | 1u;
    }
    return r;
}

uint64_t __fastcall takeDamageHook(uint64_t e, uint64_t attacker, uint64_t id,
                                   uint64_t a4, uint64_t a5, uint64_t a6) noexcept {
    InsideGuard in;
    uint64_t r = reinterpret_cast<Fn6>(RA_TRAMP(dTakeDamage))(e, attacker, id, a4, a5, a6);
    if (g_hurtLive != 0 && (r & 0xFFu) == 0u &&
        (attacker == 0u || isYouPed(static_cast<uintptr_t>(attacker))) && target(e, true)) {
        lifted();
        r = (r & ~0xFFull) | 1u;
    }
    return r;
}

uint64_t __fastcall reserveLockHook(uint64_t e, uint64_t reserve, uint64_t locked, uint64_t d) noexcept {
    InsideGuard in;
    if (g_hurtLive != 0 && (locked & 0xFFu) != 0u && target(e, true)) {
        lifted();
        return 0u;
    }
    return RA_TRAMP(dReserveLock)(e, reserve, locked, d);
}

uint64_t __fastcall friendHook(uint64_t a, uint64_t b, uint64_t a3,
                               uint64_t a4, uint64_t a5, uint64_t a6) noexcept {
    InsideGuard in;
    const uintptr_t ret = reinterpret_cast<uintptr_t>(_ReturnAddress());
    uint64_t r = reinterpret_cast<Fn6>(g_base + kRvaIsFriendly)(a, b, a3, a4, a5, a6);
    if (g_hurtLive == 0 || (r & 0xFFu) == 0u) return r;
    for (const FriendSiteRt& s : g_sites) {
        if (g_base + s.rva + 5u != ret) continue;
        const uint64_t me   = s.targetFirst ? b : a;
        const uint64_t them = s.targetFirst ? a : b;
        if (isYouPed(static_cast<uintptr_t>(me)) && target(them, false)) {
            lifted();
            r &= ~0xFFull;
        }
        break;
    }
    return r;
}

HookFn hookForDetour(DetourId id) noexcept {
    switch (id) {
    case dCheckBit:         return &checkBitHook;
    case dCheckMask:        return &checkMaskHook;
    case dSpatial:          return &spatialHook;
    case dVehBit:           return &vehBitHook;
    case dTargetLocks:      return &targetLocksHook;
    case dNoCombat:         return &noCombatHook;
    case dAccum:            return &accumHook;
    case dSafetyTarget:     return &safetyTargetHook;
    case dTargetingBlocked: return &targetingBlockedHook;
    case dCanFire:          return &canFireHook;
    case dDisableFiring:    return &disableFiringHook;
    case dInputDisable:     return &inputDisableHook;
    case dInputRelated:     return &inputRelatedHook;
    case dDefensive:        return &defensiveHook;
    case dHoldF610:         return &holdF610Hook;
    case dHoldEA20:         return &holdEA20Hook;
    case dHoldFB720:        return &holdFB720Hook;
    case dReticle:          return &reticleHook;
    case dLockOnFriendly:   return &lockOnFriendlyHook;
    case dGunTaskFriendly:  return &gunTaskFriendlyHook;
    case dCanFireFriendly:  return &canFireFriendlyHook;
    case dUseCode:          return &useCodeHook;
    case dCannotFireAtPed:  return &cannotFireAtPedHook;
    case dZoneCombat:       return &zoneCombatHook;
    case dFireAtTarget:     return &fireAtTargetHook;
    case dAttackTarget:     return reinterpret_cast<HookFn>(&attackTargetHook);
    case dFireAtEntity:     return &fireAtEntityHook;
    case dBlockReason:      return &blockReasonHook;
    case dBlockInner:       return &blockInnerHook;
    case dIgnoreBulletHit:  return &ignoreBulletHitHook;
    case dBulletCollide:    return &bulletCollideHook;
    case dIsImmune:         return &isImmuneHook;
    case dCanBeDamaged:     return &canBeDamagedHook;
    case dTakeDamage:       return reinterpret_cast<HookFn>(&takeDamageHook);
    case dReserveLock:      return &reserveLockHook;
    case dCount:            break;
    }
    return nullptr;
}

uint8_t* allocStubPage(uintptr_t base) noexcept {
    uint32_t pe = 0u, size = 0u;
    if (!rd(base + 0x3Cu, &pe) || !rd(base + pe + 0x50u, &size)) return nullptr;
    constexpr uintptr_t step     = 0x10000u;
    constexpr uintptr_t reach    = 0x70000000u;
    constexpr uintptr_t maxUser  = 0x00007FFFFFFE0000ull;
    const uintptr_t after = (base + size + step - 1u) & ~(step - 1u);
    const uintptr_t hiLim = (base <= maxUser - reach) ? (base + reach) : maxUser;
    for (uintptr_t p = after; p >= after && p < hiLim; p += step) {
        if (void* m = VirtualAlloc(reinterpret_cast<void*>(p), 0x1000u,
                                   MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE)) {
            return static_cast<uint8_t*>(m);
        }
    }
    const uintptr_t startLo = (base & ~(step - 1u));
    if (startLo > step) {
        for (uintptr_t p = startLo - step; p > step && p + reach > base + size; p -= step) {
            if (void* m = VirtualAlloc(reinterpret_cast<void*>(p), 0x1000u,
                                       MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE)) {
                return static_cast<uint8_t*>(m);
            }
        }
    }
    return nullptr;
}

bool inJumpRange(uintptr_t from, const void* to) noexcept {
    const int64_t rel = static_cast<int64_t>(reinterpret_cast<uintptr_t>(to)) - static_cast<int64_t>(from + 5u);
    return rel >= -0x80000000LL && rel <= 0x7FFFFFFFLL;
}

uint8_t* newSlot(uint64_t to) noexcept {
    if (!g_stub || g_slots >= 64) return nullptr;
    uint8_t* s = g_stub + static_cast<std::size_t>(g_slots) * 0x40u;
    ++g_slots;
    const uint8_t jmp[8] = {0xFFu, 0x25u, 0x02u, 0x00u, 0x00u, 0x00u, 0xCCu, 0xCCu};
    std::memcpy(s, jmp, 8u);
    std::memcpy(s + 8u, &to, 8u);
    return s;
}

void pointSlot(uint8_t* s, uint64_t to) noexcept {
    if (!s) return;
    _InterlockedExchange64(reinterpret_cast<volatile long long*>(s + 8u), static_cast<long long>(to));
}

int heldWrite(bool install) noexcept {
    static HANDLE th[1024]{};
    static char   held[1024]{};
    int count = 0;
    const DWORD pid = GetCurrentProcessId();
    const DWORD me  = GetCurrentThreadId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0u);
    if (snap == INVALID_HANDLE_VALUE) return -1;
    THREADENTRY32 te{};
    te.dwSize = sizeof(te);
    if (Thread32First(snap, &te)) {
        do {
            if (te.th32OwnerProcessID == pid && te.th32ThreadID != me && count < 1024) {
                if (HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, te.th32ThreadID)) {
                    th[count++] = h;
                }
            }
        } while (Thread32Next(snap, &te));
    }
    CloseHandle(snap);

    for (int i = 0; i < count; ++i) {
        held[i] = (SuspendThread(th[i]) != static_cast<DWORD>(-1)) ? 1 : 0;
    }

    int result = 0;
    for (int i = 0; i < count && result == 0; ++i) {
        if (!held[i]) continue;
        CONTEXT c{};
        c.ContextFlags = CONTEXT_CONTROL;
        if (!GetThreadContext(th[i], &c)) continue;
        for (const DetourRt& d : g_d) {
            if (d.ready && d.on != install && c.Rip >= g_base + d.rva && c.Rip < g_base + d.rva + 8u) {
                result = -2;
                break;
            }
        }
        for (const FriendSiteRt& s : g_sites) {
            if (s.ready && s.on != install && c.Rip >= g_base + s.rva && c.Rip < g_base + s.rva + 5u) {
                result = -2;
                break;
            }
        }
    }

    if (result == 0) {
        auto writeBytes = [](uintptr_t at, const uint8_t* b, std::size_t n) noexcept {
            DWORD oldProt = 0u, tmp = 0u;
            if (!VirtualProtect(reinterpret_cast<void*>(at), n, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
            std::memcpy(reinterpret_cast<void*>(at), b, n);
            (void)VirtualProtect(reinterpret_cast<void*>(at), n, oldProt, &tmp);
            (void)FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(at), n);
            return true;
        };
        for (DetourRt& d : g_d) {
            if (d.ready && d.on != install) {
                if (writeBytes(g_base + d.rva, install ? d.want : d.orig, 8u)) {
                    d.on = install;
                } else {
                    result = -3;
                }
            }
        }
        for (FriendSiteRt& s : g_sites) {
            if (s.ready && s.on != install) {
                if (writeBytes(g_base + s.rva, install ? s.want : s.oldBytes, 5u)) {
                    s.on = install;
                } else {
                    result = -3;
                }
            }
        }
    }

    for (int i = 0; i < count; ++i) {
        if (held[i]) (void)ResumeThread(th[i]);
        CloseHandle(th[i]);
    }
    return result != 0 ? result : count;
}

RaTeardownResult teardownWindowsHooks(bool processExit) noexcept {
    _InterlockedExchange(&g_gunLive, 0);
    _InterlockedExchange(&g_hurtLive, 0);
    _InterlockedExchange(&g_carLive, 0);

    if (g_state != 1 || g_unhooked) {
        return {true, g_inPlace == 0};
    }

    for (DetourRt& d : g_d) {
        if (d.slot && d.tramp) {
            pointSlot(d.slot, reinterpret_cast<uint64_t>(d.tramp));
        }
    }
    if (g_friendSlot) {
        pointSlot(g_friendSlot, static_cast<uint64_t>(g_base + kRvaIsFriendly));
    }

    if (processExit) {
        g_unhooked = true;
        return {true, true};
    }

    Sleep(20u);
    for (int i = 0; i < 250 && g_inside > 0; ++i) {
        Sleep(2u);
    }
    const bool drained = (g_inside == 0);

    int r = -2;
    for (int tries = 0; tries < 20 && r == -2; ++tries) {
        r = heldWrite(false);
    }

    g_inPlace = 0;
    for (const DetourRt& d : g_d) g_inPlace += d.on ? 1 : 0;
    for (const FriendSiteRt& s : g_sites) g_inPlace += s.on ? 1 : 0;

    const bool restored = (r >= 0 && g_inPlace == 0);
    g_unhooked = true;
    if (drained && restored) {
        g_state = 2;  // Cleanly dormant; safe to re-arm if user toggles ON again
        raLog("restricted areas: cleanly unhooked all %d checks (dormant)", g_total);
    } else {
        g_state = -1;  // Incomplete restore or live caller still inside; fail closed
    }
    return {drained, restored};
}

bool rearmWindowsHooks() noexcept {
    if (g_state == 1) return true;
    if (g_state != 2 || !g_stub) return false;

    for (DetourRt& d : g_d) {
        if (!d.ready) continue;
        if (!bytesAre(g_base + d.rva, d.orig, 8u)) {
            g_why = "game bytes changed while dormant at " + std::string(d.name);
            g_state = -1;
            raLog("restricted areas: re-arm refused (%s)", g_why.c_str());
            return false;
        }
        if (d.slot && d.hook) {
            pointSlot(d.slot, reinterpret_cast<uint64_t>(d.hook));
        }
    }
    for (FriendSiteRt& s : g_sites) {
        if (!s.ready) continue;
        if (!bytesAre(g_base + s.rva, s.oldBytes, 5u)) {
            g_why = "friendly call-site bytes changed while dormant";
            g_state = -1;
            raLog("restricted areas: re-arm refused (%s)", g_why.c_str());
            return false;
        }
    }
    if (g_friendSlot) {
        pointSlot(g_friendSlot, reinterpret_cast<uint64_t>(&friendHook));
    }
    (void)FlushInstructionCache(GetCurrentProcess(), g_stub, 0x1000u);

    int r = -2;
    for (int tries = 0; tries < 20 && r == -2; ++tries) {
        r = heldWrite(true);
    }

    g_inPlace = 0;
    for (const DetourRt& d : g_d) g_inPlace += d.on ? 1 : 0;
    for (const FriendSiteRt& s : g_sites) g_inPlace += s.on ? 1 : 0;

    if (r < 0 || g_inPlace == 0) {
        if (r == -1) g_why = "could not enumerate game threads";
        else if (r == -2) g_why = "game thread remained in patched prologue";
        else if (r < 0) g_why = "could not change game code protection";
        else g_why = "could not re-apply hooks";
        if (g_inPlace > 0) {
            g_state = 1;
            g_unhooked = false;
            const RaTeardownResult rb = teardownWindowsHooks(false);
            if (!rb.drained || !rb.restored) {
                pinSelfModule();
            }
        }
        g_state = -1;
        raLog("restricted areas: re-arm failed (%s)", g_why.c_str());
        return false;
    }

    g_state = 1;
    g_unhooked = false;
    raLog("restricted areas: re-armed %d/%d checks (threadsHeld=%d)", g_inPlace, g_total, r);
    return true;
}

bool installHooks() {
    if (g_state == 1) return true;
    if (g_state == 2) return rearmWindowsHooks();
    if (g_state < 0) return false;
    g_state = -1;
    g_why.clear();

    g_baseVerified = false;
    if (!verifyHostImageBase(g_base, &g_why)) {
        raLog("restricted areas: unavailable (%s)", g_why.c_str());
        return false;
    }
    g_baseVerified = true;

    for (const CalledSig& s : kCalledSigs) {
        if (!bytesAre(g_base + s.rva, s.bytes, sizeof(s.bytes))) {
            g_why = "game bytes mismatch at " + std::string(s.name);
            raLog("restricted areas: unavailable: %s (0x%08X)", g_why.c_str(), s.rva);
            return false;
        }
    }

    g_stub = allocStubPage(g_base);
    g_slots = 0;
    g_friendSlot = nullptr;
    if (!g_stub) {
        g_why = "no executable stub page within 2 GB";
        raLog("restricted areas: unavailable (%s)", g_why.c_str());
        return false;
    }

    g_total = static_cast<int>(kTotalCheckCount);
    int skippedCount = 0;

    for (std::size_t i = 0u; i < dCount; ++i) {
        const DetourSpec& spec = kDetourSpecs[i];
        DetourRt& d = g_d[i];
        d = DetourRt{};
        d.rva      = spec.rva;
        d.headLen  = spec.headLen;
        d.checkLen = spec.checkLen;
        std::memcpy(d.head, spec.head, spec.checkLen);
        d.hook     = hookForDetour(spec.id);
        d.name     = spec.name;

        const uintptr_t entry = g_base + d.rva;
        if ((entry & 7u) != 0u || d.headLen < 5u || d.headLen > d.checkLen ||
            !d.hook || !bytesAre(entry, d.head, d.checkLen)) {
            ++skippedCount;
            continue;
        }
        d.slot = newSlot(reinterpret_cast<uint64_t>(d.hook));
        if (!d.slot || !inJumpRange(entry, d.slot)) {
            ++skippedCount;
            continue;
        }
        uint8_t* t = d.slot + 0x18u;
        const uint8_t jmpAbs[6] = {0xFFu, 0x25u, 0x00u, 0x00u, 0x00u, 0x00u};
        const uint64_t back = static_cast<uint64_t>(entry + d.headLen);
        std::memcpy(t, d.head, d.headLen);
        std::memcpy(t + d.headLen, jmpAbs, 6u);
        std::memcpy(t + d.headLen + 6u, &back, 8u);
        d.tramp = reinterpret_cast<HookFn>(t);

        (void)peek(entry, d.orig, 8u);
        std::memcpy(d.want, d.orig, 8u);
        d.want[0] = 0xE9u;
        const int32_t rel = static_cast<int32_t>(
            static_cast<int64_t>(reinterpret_cast<uintptr_t>(d.slot)) - static_cast<int64_t>(entry + 5u));
        std::memcpy(d.want + 1u, &rel, 4u);
        d.ready = true;
    }

    for (std::size_t i = 0u; i < kFriendSiteCount; ++i) {
        const FriendSiteSpec& spec = kFriendSiteSpecs[i];
        FriendSiteRt& s = g_sites[i];
        s = FriendSiteRt{};
        s.rva         = spec.rva;
        s.targetFirst = spec.targetFirst;
        std::memcpy(s.oldBytes, spec.oldBytes, 5u);

        const uintptr_t at = g_base + s.rva;
        int32_t rel = 0;
        std::memcpy(&rel, s.oldBytes + 1u, 4u);
        if (!bytesAre(at, s.oldBytes, 5u) ||
            static_cast<int64_t>(at + 5u) + static_cast<int64_t>(rel) != static_cast<int64_t>(g_base + kRvaIsFriendly)) {
            ++skippedCount;
            continue;
        }
        if (!g_friendSlot) g_friendSlot = newSlot(reinterpret_cast<uint64_t>(&friendHook));
        if (!g_friendSlot || !inJumpRange(at, g_friendSlot)) {
            ++skippedCount;
            continue;
        }
        std::memcpy(s.want, s.oldBytes, 5u);
        const int32_t nrel = static_cast<int32_t>(
            static_cast<int64_t>(reinterpret_cast<uintptr_t>(g_friendSlot)) - static_cast<int64_t>(at + 5u));
        std::memcpy(s.want + 1u, &nrel, 4u);
        s.ready = true;
    }

    (void)FlushInstructionCache(GetCurrentProcess(), g_stub, 0x1000u);

    int r = -2;
    for (int tries = 0; tries < 20 && r == -2; ++tries) {
        r = heldWrite(true);
    }

    g_inPlace = 0;
    for (const DetourRt& d : g_d) g_inPlace += d.on ? 1 : 0;
    for (const FriendSiteRt& s : g_sites) g_inPlace += s.on ? 1 : 0;

    if (r < 0 || g_inPlace == 0) {
        if (r == -1) g_why = "could not enumerate game threads";
        else if (r == -2) g_why = "game thread remained in patched prologue";
        else if (r < 0) g_why = "could not change game code protection";
        else g_why = "game bytes did not match 1.0.2.1 (mod conflict?)";
        if (g_inPlace > 0) {
            g_state = 1;
            g_unhooked = false;
            const RaTeardownResult rb = teardownWindowsHooks(false);
            if (!rb.drained || !rb.restored) {
                pinSelfModule();
            }
        }
        g_state = -1;
        raLog("restricted areas: install failed (%s)", g_why.c_str());
        return false;
    }

    g_state = 1;
    g_unhooked = false;
    raLog("restricted areas: %d/%d checks hooked (skipped=%d, threadsHeld=%d)",
          g_inPlace, g_total, skippedCount, r);
    return true;
}

class WindowsRaHookBackend final : public IRaHookBackend {
public:
    bool installOrRearm(int& inPlaceOut, int& totalOut, std::string& whyOut) override {
        const bool ok = installHooks();
        inPlaceOut = g_inPlace;
        totalOut   = g_total > 0 ? g_total : static_cast<int>(kTotalCheckCount);
        whyOut     = g_why;
        return ok;
    }

    RaTeardownResult teardown(bool processExit) override {
        return teardownWindowsHooks(processExit);
    }

    void pinModule() noexcept override {
        pinSelfModule();
    }

    int installedCount() const noexcept override {
        return g_inPlace;
    }
};

WindowsRaHookBackend& defaultWindowsBackend() noexcept {
    static WindowsRaHookBackend backend;
    return backend;
}

// ---- Per-frame maintenance (script tick) ----
uint64_t g_nextLookMs       = 0u;
uint64_t g_nextMuteMs       = 0u;
uint64_t g_nextNearbyScanMs = 0u;

struct UnlockedRec { uint32_t id = 0u; uint64_t whenMs = 0u; };
UnlockedRec g_unlocked[64]{};
int g_unlockLogs = 0;

struct GuardedPed {
    uintptr_t  ped       = 0u;
    uint32_t   id        = 0u;
    bool       muted     = false;
    RaHandle16 handle{};
    uint64_t   mutedAtMs = 0u;
};
GuardedPed g_guarded[32]{};
int g_guardedNext = 0;
int g_muteLogs    = 0;
int g_cutLogs     = 0;

void rememberGuarded(uintptr_t ped, uint32_t id) noexcept {
    for (const GuardedPed& g : g_guarded) {
        if (g.ped == ped && g.id == id) return;
    }
    g_guarded[g_guardedNext] = GuardedPed{ped, id, false, {}, 0u};
    g_guardedNext = (g_guardedNext + 1) % 32;
}

void unmuteAll(IRestrictedNatives* natives) noexcept {
    for (GuardedPed& g : g_guarded) {
        if (natives && g.muted && g.handle.valid() &&
            natives->doesEntityExist(g.handle) && !natives->isPedDeadOrDying(g.handle)) {
            (void)natives->stopPedSpeaking(g.handle, false);
        }
        g = GuardedPed{};
    }
}

void lookPlayer(uint64_t nowMs, IRestrictedNatives* natives) noexcept {
    if (nowMs >= g_nextLookMs) {
        g_nextLookMs = nowMs + 500u;
        uintptr_t ped = 0u, tgt = 0u;
        uint32_t id = 0u;
        bool ok = false;
        if (rd(g_base + kRvaPlayerPed, &ped) && ped != 0u && rd(ped + kOffEntityId, &id)) {
            g_youPed = static_cast<long long>(ped);
            g_youId  = static_cast<long>(id);
            const uintptr_t pi = static_cast<uintptr_t>(callId(g_base, kRvaGetPlayerInfo, id, &ok));
            if (ok && pi != 0u && rd(pi + 0x10B0u, &tgt)) {
                g_youTgt = static_cast<long long>(tgt);
            }
        }
    }
    if (natives) {
        RaHandle16 me{};
        RaVec3 pos{};
        if (natives->getPlayerPed(me) && natives->getEntityCoords(me, pos)) {
            g_youPos[0] = pos.x;
            g_youPos[1] = pos.y;
            g_youPos[2] = pos.z;
        }
    }
}

void resolveInputMaps() noexcept {
    for (InputMap& m : g_maps) {
        if (m.map == 0 || m.ready != 0) continue;
        bool ok = true;
        for (std::size_t n = 0u; n < kKeepInputCount && ok; ++n) {
            m.id[n] = callInputId(g_base, static_cast<uintptr_t>(m.map), joaatLower(kKeepInputNames[n]), &ok);
        }
        if (!ok) {
            std::memset(m.id, 0, sizeof(m.id));
            _InterlockedExchange(&m.ready, 2);
            raLog("restricted areas: control map input IDs could not be resolved");
            continue;
        }
        _InterlockedExchange(&m.ready, 1);
    }
}

void clearStoredFlags() noexcept {
    if (g_youId == -1) return;
    const uint32_t id = static_cast<uint32_t>(g_youId);
    bool ok = false;
    const uintptr_t pi = static_cast<uintptr_t>(callId(g_base, kRvaGetPlayerInfo, id, &ok));
    if (ok && pi != 0u) {
        uintptr_t tgt = 0u;
        uint8_t f = 0u;
        if (rd(pi + 0x10A8u, &tgt) && tgt != 0u && rd(tgt + 0xCB3u, &f) && (f & 0xA0u) != 0u) {
            (void)put8(tgt + 0xCB3u, static_cast<uint8_t>(f & ~0xA0u));
        }
        if (rd(pi + 0x100Au, &f) && (f & 0x40u) != 0u) {
            (void)put8(pi + 0x100Au, static_cast<uint8_t>(f & ~0x40u));
        }
    }
    const uintptr_t sz = static_cast<uintptr_t>(callId(g_base, kRvaGetSafezone, id, &ok));
    uint8_t gate = 1u, ban = 0u;
    uintptr_t sub = 0u;
    if (ok && sz != 0u && rd(sz + 0xD7u, &gate) && gate == 0u &&
        rd(sz + 0xB0u, &sub) && sub != 0u && rd(sub + 0x7Eu, &ban) && ban != 0u) {
        (void)put8(sub + 0x7Eu, 0u);
    }
}

void deepUnlockPed(uintptr_t ped, uint32_t id, uintptr_t hc, uintptr_t hd) noexcept {
    const uint64_t now = GetTickCount64();
    UnlockedRec* slot = nullptr;
    for (UnlockedRec& u : g_unlocked) {
        if (u.id == id) { slot = &u; break; }
    }
    if (slot && now >= slot->whenMs && now - slot->whenMs < 2000u) return;
    if (!slot) {
        slot = &g_unlocked[0];
        for (UnlockedRec& u : g_unlocked) {
            if (u.whenMs < slot->whenMs) slot = &u;
        }
    }
    slot->id     = id;
    slot->whenMs = now;

    bool ok = false;
    int32_t before = 0, after = 0;
    (void)rd(hd + 0xB4u, &before);
    (void)call3(g_base, kRvaCompanionLocks, hd, hc, 0u, &ok);
    uint8_t canDie = 1u;
    if (rd(hd + 0x124u, &canDie) && canDie == 0u) (void)put8(hd + 0x124u, 1u);
    (void)call3(g_base, kRvaSetPedConfigFlag, ped, 0x1CFu, 0u, &ok);
    uintptr_t owner = 0u;
    if (rd(hd + 0xD20u, &owner) && owner != 0u) {
        (void)callPtr(g_base, kRvaUnlockReserves, hd, &ok);
    }
    (void)rd(hd + 0xB4u, &after);
    if (g_unlockLogs < 20) {
        ++g_unlockLogs;
        raLog("restricted areas: ped health locks undone (id %08X, reserve %d -> %d)", id, before, after);
    }
}

void targetUnlockPass() noexcept {
    const uint64_t t = static_cast<uint64_t>(g_shotAt);
    const uint64_t now = GetTickCount64();
    const uint64_t when = static_cast<uint64_t>(g_shotAtWhen);
    if (t == 0u || now < when || now - when > 5000u || !target(t, true)) return;

    uint32_t id = 0u;
    bool ok = false;
    if (!rd(static_cast<uintptr_t>(t) + kOffEntityId, &id)) return;

    bool guarded = false;
    const uintptr_t pc = static_cast<uintptr_t>(callId(g_base, kRvaProofsComp, id, &ok));
    uint32_t f10 = 0u, f14 = 0u, f18 = 0u;
    if (ok && pc != 0u && rd(pc + 0x10u, &f10) && rd(pc + 0x14u, &f14) && rd(pc + 0x18u, &f18)) {
        guarded = (((f10 | f14) & 0xF3Fu) != 0u) || f18 == 1u || f18 == 2u;
        if ((f10 & 0xF3Fu) != 0u) (void)put32(pc + 0x10u, f10 & ~0xF3Fu);
        if ((f14 & 0xF3Fu) != 0u) (void)put32(pc + 0x14u, f14 & ~0xF3Fu);
        if (f18 == 1u || f18 == 2u) (void)put32(pc + 0x18u, 0u);
    }

    const uintptr_t pf = static_cast<uintptr_t>(callId(g_base, kRvaPedFlagsComp, id, &ok));
    if (ok && pf != 0u) {
        uint8_t f[4]{};
        if (rd(pf + 0x4Au, &f[0]) && rd(pf + 0xD6u, &f[1]) && rd(pf + 0x6Au, &f[2]) && rd(pf + 0xF6u, &f[3])) {
            guarded = guarded || (((f[0] | f[1]) & 2u) != 0u) || (((f[2] | f[3]) & 4u) != 0u);
        }
        uint8_t b = 0u;
        if (rd(pf + 0x4Au, &b) && (b & 2u) != 0u) (void)put8(pf + 0x4Au, static_cast<uint8_t>(b & ~2u));
        if (rd(pf + 0xD6u, &b) && (b & 2u) != 0u) (void)put8(pf + 0xD6u, static_cast<uint8_t>(b & ~2u));
        if (rd(pf + 0x6Au, &b) && (b & 4u) != 0u) (void)put8(pf + 0x6Au, static_cast<uint8_t>(b & ~4u));
        if (rd(pf + 0xF6u, &b) && (b & 4u) != 0u) (void)put8(pf + 0xF6u, static_cast<uint8_t>(b & ~4u));
    }

    const uintptr_t hc = static_cast<uintptr_t>(callId(g_base, kRvaHealthComp, id, &ok));
    uint32_t hc14 = 0u;
    uint8_t hc17 = 0u, h89 = 0u, h124 = 1u;
    uintptr_t hd = 0u;
    int32_t hb4 = 6;
    if (!ok || hc == 0u || !rd(hc + 0x14u, &hc14) || !rd(hc + 0x17u, &hc17) || !rd(hc + 0x20u, &hd)) {
        if (guarded) rememberGuarded(static_cast<uintptr_t>(t), id);
        return;
    }
    const bool hdOk = hd != 0u && rd(hd + 0x89u, &h89) && rd(hd + 0x124u, &h124) && rd(hd + 0xB4u, &hb4);
    guarded = guarded || (hc17 & 2u) != 0u || (hc14 & 0x2000000u) != 0u ||
              (hdOk && (h89 != 0u || h124 == 0u || hb4 < 6));
    if (guarded) rememberGuarded(static_cast<uintptr_t>(t), id);
    if (hdOk && ((hc14 & 0x2000000u) != 0u || h124 == 0u || hb4 < 6)) {
        deepUnlockPed(static_cast<uintptr_t>(t), id, hc, hd);
    }
    if ((hc17 & 2u) != 0u) (void)put8(hc + 0x17u, static_cast<uint8_t>(hc17 & ~2u));
    if ((hc14 & 0x2000000u) != 0u) (void)put32(hc + 0x14u, hc14 & ~0x2000000u);
    if (hdOk && h89 != 0u) (void)put8(hd + 0x89u, 0u);
    if (hdOk && h124 == 0u) (void)put8(hd + 0x124u, 1u);
}

uintptr_t resolvePedHandle(const RaHandle16& h, uint32_t* idOut) noexcept {
    if (!h.valid()) return 0u;
    alignas(16) uint64_t raw[2] = {h.lo, h.hi};
    bool ok = false;
    const uintptr_t ptr = static_cast<uintptr_t>(
        callPtr(g_base, kRvaResolvePed, reinterpret_cast<uintptr_t>(raw), &ok));
    return ok && ptr != 0u && rd(ptr + kOffEntityId, idOut) ? ptr : 0u;
}

void matchHandles(const RaHandle16* list, std::size_t n) noexcept {
    for (std::size_t i = 0u; i < n; ++i) {
        uint32_t id = 0u;
        const uintptr_t ptr = resolvePedHandle(list[i], &id);
        if (ptr == 0u) continue;
        for (GuardedPed& g : g_guarded) {
            if (g.ped == ptr && g.id == id && !g.handle.valid()) {
                g.handle = list[i];
                break;
            }
        }
    }
}

void muteHurtPass(uint64_t nowMs, IRestrictedNatives* natives) {
    if (!natives || nowMs < g_nextMuteMs) return;
    g_nextMuteMs = nowMs + 100u;

    bool missing = false;
    for (GuardedPed& g : g_guarded) {
        uint32_t id = 0u;
        if (g.ped != 0u && g.handle.valid() && (resolvePedHandle(g.handle, &id) != g.ped || id != g.id)) {
            if (g.muted) {
                g = GuardedPed{};
                continue;
            }
            g.handle = {};
        }
        missing = missing || (g.ped != 0u && !g.handle.valid());
    }

    if (missing) {
        RaHandle16 me{};
        int32_t pidx = 0;
        if (natives->getPlayerPed(me)) {
            (void)natives->getPlayerIndex(pidx);
            RaHandle16 targets[3]{};
            std::size_t tc = 0u;
            RaHandle16 aim{};
            if (natives->getFreeAimingEntity(pidx, aim) && aim.valid()) targets[tc++] = aim;
            RaHandle16 lock{};
            if (natives->getPlayerTargetEntity(pidx, lock) && lock.valid()) targets[tc++] = lock;
            RaHandle16 melee{};
            if (natives->getMeleeTargetForPed(me, melee) && melee.valid()) targets[tc++] = melee;
            if (tc > 0u) matchHandles(targets, tc);

            missing = false;
            for (const GuardedPed& g : g_guarded) missing = missing || (g.ped != 0u && !g.handle.valid());
            const uint64_t tickNow = GetTickCount64();
            const uint64_t shotWhen = static_cast<uint64_t>(g_shotAtWhen);
            if (missing && nowMs >= g_nextNearbyScanMs && tickNow >= shotWhen && tickNow - shotWhen < 10000u) {
                g_nextNearbyScanMs = nowMs + 1000u;
                std::vector<RaHandle16> nearby;
                natives->getNearbyPeds(me, 60.0f, 128, nearby);
                if (!nearby.empty()) matchHandles(nearby.data(), nearby.size());
            }
        }
    }

    for (GuardedPed& g : g_guarded) {
        if (g.ped == 0u || !g.handle.valid()) continue;
        const RaHandle16 p = g.handle;
        if (g.muted) {
            if (g_cutLogs < 20 && natives->isAnySpeechPlaying(p)) {
                ++g_cutLogs;
                const uint32_t ctx = natives->getPlayingSpeechContext(p);
                raLog("restricted areas: muted ped spoke %.1fs after mute (id %08X, ctx %08X): cut",
                      static_cast<double>(nowMs >= g.mutedAtMs ? (nowMs - g.mutedAtMs) : 0u) / 1000.0,
                      g.id, ctx);
            }
            (void)natives->stopCurrentPlayingSpeech(p);
            continue;
        }
        int32_t hp = 0, maxHp = 0;
        const bool dead = natives->isPedDeadOrDying(p);
        const bool hurt = !dead && natives->getEntityHealth(p, hp) && natives->getEntityMaxHealth(p, maxHp) &&
                          hp < maxHp;
        if (!dead && !hurt) continue;
        (void)natives->stopPedSpeaking(p, true);
        const bool speaking = natives->isAnySpeechPlaying(p);
        const uint32_t ctx  = speaking ? natives->getPlayingSpeechContext(p) : 0u;
        (void)natives->stopCurrentPlayingSpeech(p);
        g.muted     = true;
        g.mutedAtMs = nowMs;
        if (g_muteLogs < 20) {
            ++g_muteLogs;
            raLog("restricted areas: hurt/dead guarded ped muted (id %08X, speaking=%d, ctx=%08X)",
                  g.id, speaking ? 1 : 0, ctx);
        }
    }
}

void logNewBlockReasons() noexcept {
    for (int pass = 0; pass < 2; ++pass) {
        const long long seen = pass ? g_blockKept : g_blockLifted;
        long long& logged = pass ? g_keptLogged : g_liftedLogged;
        if (seen == logged) continue;
        for (int b = 0; b < 64; ++b) {
            if (((seen & (1ll << b)) != 0) && ((logged & (1ll << b)) == 0)) {
                raLog(pass ? "restricted areas: weapon block reason 0x%02X left to game"
                           : "restricted areas: weapon block reason 0x%02X lifted",
                      b);
            }
        }
        logged = seen;
    }
}

void syncLiveFlags(const RaConfig& cfg,
                   bool hooksInstalled,
                   bool storyBlocked,
                   IRestrictedNatives* natives,
                   bool allowNativeCalls,
                   bool& pendingLocalUnmute) noexcept {
    const RaEffectiveFlags eff = computeEffectiveFlags(cfg, hooksInstalled, storyBlocked);
    g_spareLive = eff.spareLive ? 1 : 0;
    _InterlockedExchange(&g_gunLive, eff.gunLive ? 1 : 0);
    _InterlockedExchange(&g_carLive, eff.carLive ? 1 : 0);
    const long wantHurt = eff.hurtLive ? 1 : 0;
    const long prevHurt = _InterlockedExchange(&g_hurtLive, wantHurt);
    const bool hasMuted = [&]() noexcept {
        for (const GuardedPed& g : g_guarded) {
            if (g.muted && g.handle.valid()) return true;
        }
        return false;
    }();
    if ((prevHurt != 0 || hasMuted) && wantHurt == 0) {
        if (allowNativeCalls && natives) {
            unmuteAll(natives);
            pendingLocalUnmute = false;
        } else if (hasMuted) {
            pendingLocalUnmute = true;
        }
    }
}

constexpr uint32_t kRaHandoffMagic   = 0x4B524131u;  // "KRA1"
constexpr uint32_t kRaHandoffVersion = 1u;
constexpr uint32_t kMaxRaHandoffPeds = 32u;

struct RaHandoffDiskBlob {
    uint32_t   magic;
    uint32_t   version;
    DWORD      pid;
    uint32_t   count;
    RaHandle16 handles[kMaxRaHandoffPeds];
};

std::wstring buildRaHandoffPath(const std::wstring& scopeName) {
    wchar_t tmpDir[MAX_PATH]{};
    const DWORD n = GetTempPathW(MAX_PATH, tmpDir);
    const std::wstring base = (n > 0u && n < MAX_PATH) ? std::wstring(tmpDir, n) : std::wstring(L".\\");
    const std::wstring suffix = scopeName.empty()
        ? (L"PID_" + std::to_wstring(GetCurrentProcessId()))
        : scopeName;
    return base + L"KuroMDRenu_ra_unmute_handoff_" + suffix + L".bin";
}

// ---------------------------------------------------------------------------
// VISE native bridge implementation (zero ViceHook.dll dependency)
// ---------------------------------------------------------------------------

struct NearbyArrayCopy {
    bool       ok    = false;
    uint32_t   count = 0u;
    RaHandle16 items[128]{};
};

void readManagedPedArrayPod(uintptr_t arrPtr, NearbyArrayCopy& out) noexcept {
    out = {};
    if (arrPtr < 0x10000u) return;
    __try {
        const auto* q = reinterpret_cast<const uint64_t*>(arrPtr);
        const uint64_t count = q[2];
        if (count > 512u) return;
        const uint32_t n = static_cast<uint32_t>(std::min<uint64_t>(count, 128u));
        for (uint32_t i = 0u; i < n; ++i) {
            out.items[i] = {q[5u + i * 2u], q[6u + i * 2u]};
        }
        out.count = n;
        out.ok    = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = {};
    }
}

class ViseRestrictedNatives final : public IRestrictedNatives {
public:
    explicit ViseRestrictedNatives(const vise_host_api_v1* rawHost) noexcept : host_(rawHost) {}

    void ensureProbed() noexcept override {
        if (probed_ || !host_.has_natives()) return;
        probed_ = true;
        caps_.playerPedId        = resolveExact("PLAYER::PLAYER_PED_ID", kNatPlayerPedId);
        caps_.playerIndex        = resolveExact("PLAYER::GET_PLAYER_INDEX", kNatGetPlayerIndex);
        caps_.doesExist          = resolveExact("ENTITY::DOES_ENTITY_EXIST", kNatDoesEntityExist);
        caps_.getCoords          = resolveExact("ENTITY::GET_ENTITY_COORDS", kNatGetEntityCoords);
        caps_.isAPed             = resolveExact("ENTITY::IS_ENTITY_A_PED", kNatIsEntityAPed);
        caps_.getHealth          = resolveExact("ENTITY::GET_ENTITY_HEALTH", kNatGetEntityHealth);
        caps_.getMaxHealth       = resolveExact("ENTITY::GET_ENTITY_MAX_HEALTH", kNatGetEntityMaxHealth);
        caps_.freeAim            = resolveExact("PLAYER::GET_ENTITY_PLAYER_IS_FREE_AIMING_AT", kNatGetFreeAimingEntity);
        caps_.targetEnt          = resolveExact("PLAYER::GET_PLAYER_TARGET_ENTITY", kNatGetPlayerTargetEntity);
        caps_.meleeTarget        = resolveExact("PED::GET_MELEE_TARGET_FOR_PED", kNatGetMeleeTargetForPed);
        caps_.deadOrDying        = resolveExact("PED::IS_PED_DEAD_OR_DYING", kNatIsPedDeadOrDying);
        caps_.isPlayer           = resolveExact("PED::IS_PED_A_PLAYER", kNatIsPedAPlayer);
        caps_.nearbyPeds         = resolveExact("PED::GET_PED_NEARBY_PEDS", kNatGetPedNearbyPeds);
        caps_.stopSpeaking       = resolveExact("AUDIO::STOP_PED_SPEAKING", kNatStopPedSpeaking);
        caps_.stopCurrentSpeech  = resolveExact("AUDIO::STOP_CURRENT_PLAYING_SPEECH", kNatStopCurrentPlayingSpeech);
        caps_.anySpeechPlaying   = resolveExact("AUDIO::IS_ANY_SPEECH_PLAYING", kNatIsAnySpeechPlaying);
        caps_.speechContext      = resolveExact("AUDIO::_GET_PLAYING_SPEECH_CONTEXT", kNatGetPlayingSpeechContext);
    }

    bool getPlayerPed(RaHandle16& pedOut) override {
        pedOut = {};
        if (!caps_.playerPedId) return false;
        vise::NativeCall c;
        if (host_.invoke_native(kNatPlayerPedId, c) != VISE_OK) return false;
        const auto h = c.return_handle(0u);
        pedOut = {h.lo, h.hi};
        return pedOut.valid();
    }

    bool getPlayerIndex(int32_t& idxOut) override {
        idxOut = 0;
        if (!caps_.playerIndex) return false;
        vise::NativeCall c;
        if (host_.invoke_native(kNatGetPlayerIndex, c) != VISE_OK) return false;
        idxOut = c.return_i32(0u);
        return true;
    }

    bool doesEntityExist(const RaHandle16& ent) override {
        if (!caps_.doesExist || !ent.valid()) return false;
        vise::NativeCall c;
        c.push_handle({ent.lo, ent.hi});
        if (host_.invoke_native(kNatDoesEntityExist, c) != VISE_OK) return false;
        return (c.return_u64(0u) & 0xFFull) != 0u;
    }

    bool getEntityCoords(const RaHandle16& ent, RaVec3& posOut) override {
        posOut = {};
        if (!caps_.getCoords || !ent.valid()) return false;
        vise::NativeCall c;
        c.push_handle({ent.lo, ent.hi});
        c.push_bool(false);
        if (host_.invoke_native(kNatGetEntityCoords, c) != VISE_OK) return false;
        const auto v = c.return_vec3(0u);
        posOut = {v.x, v.y, v.z};
        return std::isfinite(posOut.x) && std::isfinite(posOut.y) && std::isfinite(posOut.z);
    }

    bool isEntityAPed(const RaHandle16& ent) override {
        if (!caps_.isAPed || !ent.valid()) return false;
        vise::NativeCall c;
        c.push_handle({ent.lo, ent.hi});
        if (host_.invoke_native(kNatIsEntityAPed, c) != VISE_OK) return false;
        return (c.return_u64(0u) & 0xFFull) != 0u;
    }

    bool isPedAPlayer(const RaHandle16& ped) override {
        if (!caps_.isPlayer || !ped.valid()) return false;
        vise::NativeCall c;
        c.push_handle({ped.lo, ped.hi});
        if (host_.invoke_native(kNatIsPedAPlayer, c) != VISE_OK) return false;
        return (c.return_u64(0u) & 0xFFull) != 0u;
    }

    bool isPedDeadOrDying(const RaHandle16& ped) override {
        if (!caps_.deadOrDying || !ped.valid()) return false;
        vise::NativeCall c;
        c.push_handle({ped.lo, ped.hi});
        c.push_bool(true);
        if (host_.invoke_native(kNatIsPedDeadOrDying, c) != VISE_OK) return false;
        return (c.return_u64(0u) & 0xFFull) != 0u;
    }

    bool getEntityHealth(const RaHandle16& ent, int32_t& hpOut) override {
        hpOut = 0;
        if (!caps_.getHealth || !ent.valid()) return false;
        vise::NativeCall c;
        c.push_handle({ent.lo, ent.hi});
        if (host_.invoke_native(kNatGetEntityHealth, c) != VISE_OK) return false;
        hpOut = c.return_i32(0u);
        return true;
    }

    bool getEntityMaxHealth(const RaHandle16& ent, int32_t& maxHpOut) override {
        maxHpOut = 0;
        if (!caps_.getMaxHealth || !ent.valid()) return false;
        vise::NativeCall c;
        c.push_handle({ent.lo, ent.hi});
        c.push_bool(false);
        if (host_.invoke_native(kNatGetEntityMaxHealth, c) != VISE_OK) return false;
        maxHpOut = c.return_i32(0u);
        return true;
    }

    bool getFreeAimingEntity(int32_t playerIdx, RaHandle16& entOut) override {
        entOut = {};
        if (!caps_.freeAim) return false;
        alignas(16) uint64_t outBuf[2]{};
        vise::NativeCall c;
        c.push_i32(playerIdx);
        c.push_u64(reinterpret_cast<uint64_t>(outBuf));
        if (host_.invoke_native(kNatGetFreeAimingEntity, c) != VISE_OK) return false;
        if ((c.return_u64(0u) & 0xFFull) == 0u) return false;
        entOut = {outBuf[0], outBuf[1]};
        return entOut.valid();
    }

    bool getPlayerTargetEntity(int32_t playerIdx, RaHandle16& entOut) override {
        entOut = {};
        if (!caps_.targetEnt) return false;
        alignas(16) uint64_t outBuf[2]{};
        vise::NativeCall c;
        c.push_i32(playerIdx);
        c.push_u64(reinterpret_cast<uint64_t>(outBuf));
        if (host_.invoke_native(kNatGetPlayerTargetEntity, c) != VISE_OK) return false;
        if ((c.return_u64(0u) & 0xFFull) == 0u) return false;
        entOut = {outBuf[0], outBuf[1]};
        return entOut.valid();
    }

    bool getMeleeTargetForPed(const RaHandle16& ped, RaHandle16& targetOut) override {
        targetOut = {};
        if (!caps_.meleeTarget || !ped.valid()) return false;
        vise::NativeCall c;
        c.push_handle({ped.lo, ped.hi});
        if (host_.invoke_native(kNatGetMeleeTargetForPed, c) != VISE_OK) return false;
        const auto h = c.return_handle(0u);
        targetOut = {h.lo, h.hi};
        return targetOut.valid();
    }

    void getNearbyPeds(const RaHandle16& self, float radius, int maxCount, std::vector<RaHandle16>& out) override {
        out.clear();
        if (!caps_.nearbyPeds || !self.valid() || maxCount <= 0) return;
        RaVec3 selfPos{};
        const bool haveSelfPos = getEntityCoords(self, selfPos);
        alignas(16) uint64_t buf[8]{};
        vise::NativeCall c;
        c.push_handle({self.lo, self.hi});
        c.push_u64(reinterpret_cast<uint64_t>(buf));
        c.push_i32(-1);
        if (host_.invoke_native(kNatGetPedNearbyPeds, c) != VISE_OK || buf[0] == 0u) return;

        NearbyArrayCopy copy{};
        readManagedPedArrayPod(static_cast<uintptr_t>(buf[0]), copy);
        if (!copy.ok) return;

        const float maxSq = radius * radius;
        for (uint32_t i = 0u; i < copy.count && static_cast<int>(out.size()) < maxCount; ++i) {
            const RaHandle16& h = copy.items[i];
            if (!h.valid() || h == self) continue;
            if (!doesEntityExist(h) || !isEntityAPed(h) || isPedAPlayer(h)) continue;
            if (haveSelfPos) {
                RaVec3 p{};
                if (getEntityCoords(h, p)) {
                    const float dx = p.x - selfPos.x;
                    const float dy = p.y - selfPos.y;
                    const float dz = p.z - selfPos.z;
                    if (dx * dx + dy * dy + dz * dz > maxSq) continue;
                }
            }
            out.push_back(h);
        }
    }

    bool stopPedSpeaking(const RaHandle16& ped, bool shaking) override {
        if (!caps_.stopSpeaking || !ped.valid()) return false;
        vise::NativeCall c;
        c.push_handle({ped.lo, ped.hi});
        c.push_bool(shaking);
        return host_.invoke_native(kNatStopPedSpeaking, c) == VISE_OK;
    }

    bool stopCurrentPlayingSpeech(const RaHandle16& ped) override {
        if (!caps_.stopCurrentSpeech || !ped.valid()) return false;
        vise::NativeCall c;
        c.push_handle({ped.lo, ped.hi});
        c.push_i32(0);
        return host_.invoke_native(kNatStopCurrentPlayingSpeech, c) == VISE_OK;
    }

    bool isAnySpeechPlaying(const RaHandle16& ped) override {
        if (!caps_.anySpeechPlaying || !ped.valid()) return false;
        vise::NativeCall c;
        c.push_handle({ped.lo, ped.hi});
        if (host_.invoke_native(kNatIsAnySpeechPlaying, c) != VISE_OK) return false;
        return (c.return_u64(0u) & 0xFFull) != 0u;
    }

    uint32_t getPlayingSpeechContext(const RaHandle16& ped) override {
        if (!caps_.speechContext || !ped.valid()) return 0u;
        vise::NativeCall c;
        c.push_handle({ped.lo, ped.hi});
        if (host_.invoke_native(kNatGetPlayingSpeechContext, c) != VISE_OK) return 0u;
        return static_cast<uint32_t>(c.return_u64(0u) & 0xFFFFFFFFull);
    }

private:
    bool resolveExact(const char* name, uint64_t expectedHash) const noexcept {
        uint64_t id = 0u;
        return host_.resolve_native_name(name, &id) == VISE_OK && id == expectedHash;
    }

    vise::Host host_;
    bool       probed_ = false;
    struct Caps {
        bool playerPedId       = false;
        bool playerIndex       = false;
        bool doesExist         = false;
        bool getCoords         = false;
        bool isAPed            = false;
        bool getHealth         = false;
        bool getMaxHealth      = false;
        bool freeAim           = false;
        bool targetEnt         = false;
        bool meleeTarget       = false;
        bool deadOrDying       = false;
        bool isPlayer          = false;
        bool nearbyPeds        = false;
        bool stopSpeaking      = false;
        bool stopCurrentSpeech = false;
        bool anySpeechPlaying  = false;
        bool speechContext     = false;
    } caps_{};
};

}  // namespace

std::unique_ptr<IRestrictedNatives> makeViseRestrictedNatives(const vise_host_api_v1* rawHost) {
    return std::make_unique<ViseRestrictedNatives>(rawHost);
}

bool publishRaReloadUnmuteHandoff(const RaReloadUnmuteHandoff& handoff,
                                  const std::wstring& scopeName) noexcept {
    try {
        const std::wstring path = buildRaHandoffPath(scopeName);
        if (handoff.empty()) {
            (void)DeleteFileW(path.c_str());
            return true;
        }
        RaHandoffDiskBlob blob{};
        blob.magic   = kRaHandoffMagic;
        blob.version = kRaHandoffVersion;
        blob.pid     = GetCurrentProcessId();
        uint32_t count = 0u;
        for (const RaHandle16& h : handoff.mutedPeds) {
            if (!h.valid()) continue;
            if (count >= kMaxRaHandoffPeds) break;
            blob.handles[count++] = h;
        }
        if (count == 0u) {
            (void)DeleteFileW(path.c_str());
            return true;
        }
        blob.count = count;

        const std::wstring tmpPath = path + L".tmp";
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(reinterpret_cast<const char*>(&blob), static_cast<std::streamsize>(sizeof(blob)));
        out.flush();
        if (!out.good()) {
            out.close();
            (void)DeleteFileW(tmpPath.c_str());
            return false;
        }
        out.close();
        if (!MoveFileExW(tmpPath.c_str(), path.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            (void)DeleteFileW(tmpPath.c_str());
            return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool takePendingRaReloadUnmuteHandoff(RaReloadUnmuteHandoff& out,
                                      const std::wstring& scopeName) noexcept {
    out.mutedPeds.clear();
    try {
        const std::wstring path = buildRaHandoffPath(scopeName);
        RaHandoffDiskBlob blob{};
        bool readOk = false;
        {
            std::ifstream in(path, std::ios::binary);
            if (in) {
                in.read(reinterpret_cast<char*>(&blob), static_cast<std::streamsize>(sizeof(blob)));
                readOk = in.good() || (in.gcount() == static_cast<std::streamsize>(sizeof(blob)));
            }
        }
        (void)DeleteFileW(path.c_str());
        if (!readOk ||
            blob.magic != kRaHandoffMagic ||
            blob.version != kRaHandoffVersion ||
            blob.pid != GetCurrentProcessId() ||
            blob.count == 0u ||
            blob.count > kMaxRaHandoffPeds) {
            return false;
        }
        out.mutedPeds.reserve(blob.count);
        for (uint32_t i = 0u; i < blob.count; ++i) {
            if (blob.handles[i].valid()) {
                out.mutedPeds.push_back(blob.handles[i]);
            }
        }
        return !out.mutedPeds.empty();
    } catch (...) {
        out.mutedPeds.clear();
        return false;
    }
}

IRaHookBackend& RestrictedAreasEngine::activeBackend() noexcept {
    return backend_ ? *backend_ : defaultWindowsBackend();
}

const IRaHookBackend& RestrictedAreasEngine::activeBackend() const noexcept {
    return backend_ ? *backend_ : defaultWindowsBackend();
}

void RestrictedAreasEngine::recordMutedPedForTest(uintptr_t ped, uint32_t id, const RaHandle16& handle) noexcept {
    rememberGuarded(ped, id);
    for (GuardedPed& g : g_guarded) {
        if (g.ped == ped && g.id == id) {
            g.handle    = handle;
            g.muted     = true;
            g.mutedAtMs = GetTickCount64();
            break;
        }
    }
}

std::size_t RestrictedAreasEngine::trackedMutedPedCountForTest() const noexcept {
    std::size_t n = 0u;
    for (const GuardedPed& g : g_guarded) {
        if (g.muted && g.handle.valid()) ++n;
    }
    return n;
}

void RestrictedAreasEngine::teardownActiveHooks(bool processExit) noexcept {
    _InterlockedExchange(&g_gunLive, 0);
    _InterlockedExchange(&g_hurtLive, 0);
    _InterlockedExchange(&g_carLive, 0);

    if (!hooksInstalled_) {
        inPlace_ = activeBackend().installedCount();
        return;
    }

    const RaTeardownResult res = activeBackend().teardown(processExit);
    inPlace_ = activeBackend().installedCount();

    if (processExit) {
        hooksInstalled_ = false;
        return;
    }

    if (!res.drained || !res.restored || inPlace_ != 0) {
        // Never allow the host to unmap code or double-patch if any hook bytes or callers remain.
        activeBackend().pinModule();
        teardownPinned_ = true;
        unavailable_    = true;
        hooksInstalled_ = (inPlace_ > 0);
        why_            = "incomplete hook teardown; module pinned until restart";
        raLog("restricted areas: incomplete teardown (drained=%d, restored=%d, inPlace=%d); pinned module",
              res.drained ? 1 : 0, res.restored ? 1 : 0, inPlace_);
        return;
    }

    hooksInstalled_ = false;
    inPlace_        = 0;
}

void RestrictedAreasEngine::drainPendingUnmutesOnScriptThread() noexcept {
    if (!natives_) return;
    if (!handoffChecked_) {
        handoffChecked_ = true;
        natives_->ensureProbed();
        RaReloadUnmuteHandoff pending{};
        if (takePendingRaReloadUnmuteHandoff(pending, handoffScope_)) {
            int unmuted = 0;
            for (const RaHandle16& h : pending.mutedPeds) {
                if (h.valid() && natives_->doesEntityExist(h) && !natives_->isPedDeadOrDying(h)) {
                    (void)natives_->stopPedSpeaking(h, false);
                    ++unmuted;
                }
            }
            if (unmuted > 0) {
                raLog("restricted areas: released %d muted NPC(s) from hot-reload handoff", unmuted);
            }
        }
    }
    if (pendingLocalUnmute_) {
        natives_->ensureProbed();
        unmuteAll(natives_);
        pendingLocalUnmute_ = false;
    }
}

void RestrictedAreasEngine::setLogger(RaLogFn logger) {
    g_logger = std::move(logger);
}

void RestrictedAreasEngine::setNatives(IRestrictedNatives* natives) noexcept {
    natives_ = natives;
}

void RestrictedAreasEngine::setTargetImageBase(uintptr_t imageBase,
                                               uint32_t validatedMappedSize,
                                               bool allowExpandedMappedImage) noexcept {
    g_configuredBase            = imageBase;
    g_configuredMappedImageSize = validatedMappedSize;
    g_configuredAllowExpanded   = allowExpandedMappedImage;
}

void RestrictedAreasEngine::setConfig(const RaConfig& cfg, bool storyBlocked, bool allowNativeCalls) {
    cfg_            = cfg;
    lastStoryBlock_ = storyBlocked;
    syncLiveFlags(cfg_, hooksInstalled_, storyBlocked, natives_, allowNativeCalls, pendingLocalUnmute_);
    if (!cfg_.enabled && hooksInstalled_) {
        teardownActiveHooks(/*processExit=*/false);
    }
}

void RestrictedAreasEngine::tick(uint64_t nowMs, bool storyBlocked) {
    lastStoryBlock_ = storyBlocked;

    // Always drain any pending hot-reload or deferred OFF unmutes on the owning script thread,
    // even if this reloaded instance booted with No Restricted Areas OFF.
    drainPendingUnmutesOnScriptThread();

    if (!cfg_.enabled) {
        syncLiveFlags(cfg_, hooksInstalled_, storyBlocked, natives_, true, pendingLocalUnmute_);
        if (hooksInstalled_) {
            teardownActiveHooks(/*processExit=*/false);
        }
        return;
    }

    // Story Lock pauses lifting in pass-through (zero hook churn on mission/cutscene transitions).
    if (storyBlocked) {
        syncLiveFlags(cfg_, hooksInstalled_, true, natives_, true, pendingLocalUnmute_);
        return;
    }

    if (unavailable_ || teardownPinned_) {
        syncLiveFlags(cfg_, false, false, natives_, true, pendingLocalUnmute_);
        return;
    }

    if (natives_) natives_->ensureProbed();

    if (!hooksInstalled_) {
        int inPlace = 0;
        int total   = static_cast<int>(kTotalCheckCount);
        std::string why;
        if (!activeBackend().installOrRearm(inPlace, total, why)) {
            inPlace_        = activeBackend().installedCount();
            total_          = total;
            why_            = why.empty() ? "hook installation failed" : why;
            unavailable_    = true;
            hooksInstalled_ = (inPlace_ > 0);
            syncLiveFlags(cfg_, false, false, natives_, true, pendingLocalUnmute_);
            return;
        }
        hooksInstalled_ = true;
        inPlace_        = inPlace;
        total_          = total;
        why_.clear();
    }

    syncLiveFlags(cfg_, hooksInstalled_, false, natives_, true, pendingLocalUnmute_);
    if (!hooksInstalled_) return;

    // Only run raw game-memory passes when using the live Windows backend (g_state == 1).
    if (backend_ != nullptr) return;

    logNewBlockReasons();
    lookPlayer(nowMs, natives_);
    resolveInputMaps();
    if (cfg_.useWeapons) clearStoredFlags();
    if (cfg_.attackAnyone) {
        targetUnlockPass();
        muteHurtPass(nowMs, natives_);
    }
}

void RestrictedAreasEngine::shutdown(bool processExit) {
    _InterlockedExchange(&g_gunLive, 0);
    _InterlockedExchange(&g_hurtLive, 0);
    _InterlockedExchange(&g_carLive, 0);

    // VISE ABI forbids calling natives inside VISE_PLUGIN_SHUTDOWN. On hot-reload (!processExit),
    // hand off all currently muted guarded NPC handles via per-PID temp file so the reloaded
    // instance unmutes them on its first live script tick (even if it boots with RA OFF).
    if (!processExit) {
        RaReloadUnmuteHandoff handoff{};
        for (const GuardedPed& g : g_guarded) {
            if (g.muted && g.handle.valid()) {
                handoff.mutedPeds.push_back(g.handle);
            }
        }
        if (!publishRaReloadUnmuteHandoff(handoff, handoffScope_)) {
            raLog("restricted areas: warning: failed to publish hot-reload NPC unmute handoff (%zu ped(s))",
                  handoff.mutedPeds.size());
        }
    }
    for (GuardedPed& g : g_guarded) {
        g = GuardedPed{};
    }
    pendingLocalUnmute_ = false;

    teardownActiveHooks(processExit);
}

RaStatus RestrictedAreasEngine::status() const {
    RaStatus s{};
    s.enabled         = cfg_.enabled;
    s.installed       = hooksInstalled_;
    s.unavailable     = unavailable_;
    s.blockedByStory  = cfg_.enabled && lastStoryBlock_;
    s.active          = cfg_.enabled && hooksInstalled_ && !unavailable_ && !lastStoryBlock_;
    s.inPlace         = inPlace_;
    s.total           = total_ > 0 ? total_ : static_cast<int>(kTotalCheckCount);
    s.lifts           = static_cast<int64_t>(g_lifts);
    s.blockKeptMask   = static_cast<uint64_t>(g_blockKept);
    s.blockLiftedMask = static_cast<uint64_t>(g_blockLifted);
    s.why             = why_;

    if (s.unavailable) {
        s.summary = "Unavailable";
    } else if (!s.enabled) {
        s.summary = "OFF";
    } else if (s.blockedByStory) {
        s.summary = "Blocked (Story Lock)";
    } else if (s.installed) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "ON (%d/%d, %lld lifts)",
                      s.inPlace, s.total, static_cast<long long>(s.lifts));
        s.summary = buf;
    } else {
        s.summary = "ON (Arming)";
    }
    return s;
}

RaPlayerRestrictionSnapshot RestrictedAreasEngine::readPlayerRestrictionSnapshot(uintptr_t targetImageBase) noexcept {
    RaPlayerRestrictionSnapshot snap{};
    uintptr_t base = (targetImageBase != 0u) ? targetImageBase : (g_baseVerified ? g_base : 0u);
    if (!g_baseVerified || base == 0u || base != g_base) {
        if (!verifyHostImageBase(base, nullptr, base)) return snap;
        // Verify the two read-only helper functions before calling them.
        if (!bytesAre(base + kRvaGetPlayerInfo, kCalledSigs[0].bytes, 8u) ||
            !bytesAre(base + kRvaGetSafezone, kCalledSigs[1].bytes, 8u)) {
            return snap;
        }
    }

    uintptr_t ped = 0u;
    uint32_t id = 0u;
    if (!rd(base + kRvaPlayerPed, &ped) || ped == 0u || !rd(ped + kOffEntityId, &id)) {
        return snap;
    }
    snap.playerEntityId = id;

    bool ok = false;
    const uintptr_t pi = static_cast<uintptr_t>(callId(base, kRvaGetPlayerInfo, id, &ok));
    if (ok && pi != 0u) {
        (void)rd(pi + 0x100Au, &snap.piFiringByte);
        uintptr_t tgtA = 0u;
        if (rd(pi + 0x10A8u, &tgtA) && tgtA != 0u) {
            (void)rd(tgtA + 0xCB3u, &snap.defensiveByte);
        }
        uintptr_t tgtB = 0u;
        if (rd(pi + 0x10B0u, &tgtB) && tgtB != 0u) {
            (void)peek(tgtB + 0x15F0u, snap.tgtAreaLocks, 4u);
        }
        snap.valid = true;
    }

    const uintptr_t sz = static_cast<uintptr_t>(callId(base, kRvaGetSafezone, id, &ok));
    if (ok && sz != 0u) {
        (void)rd(sz + 0xD7u, &snap.safezoneGate);
        uintptr_t sub = 0u;
        if (snap.safezoneGate == 0u && rd(sz + 0xB0u, &sub) && sub != 0u) {
            (void)rd(sub + 0x7Eu, &snap.safezoneBan);
        }
    }
    return snap;
}

}  // namespace kuro::ra
