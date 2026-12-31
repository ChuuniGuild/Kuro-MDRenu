// ct_trace.cpp -- Combat Trace Finder V2 engine:
// 10 exact-arity Windows x64 forced-melee detours (C01..C10), host-managed via VISE ABI 1.6+
// register_hook/unregister_hook, 4096-slot lock-free ring, 250 ms lock-free transition
// throttle on hot read hooks, auto-grab on local-player melee triggers (C06 res=1, C02 ok=1,
// C04 a98 0x00->0x80, C10 strike_queue) labeled by weapon class (gun/melee/unarmed) and target
// type (ped/veh/obj/unk), single off-game-thread writer, and verified ordered teardown.
#include "ct_trace.h"

#include <windows.h>

#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <exception>
#include <intrin.h>
#include <mutex>
#include <new>
#include <span>
#include <string>

#include "../cf/target_image.h"
#include "../pt/pt_sha256.h"
#include "ct_ring.h"
#include "ct_rolling.h"
#include "ct_sites.h"

namespace ct {

const char* classifyWeaponClassTag(uint32_t weaponHash,
                                   uint32_t weaponGroup,
                                   bool isGun,
                                   bool isMeleeWeapon) noexcept {
    if (weaponHash == kWeaponHashUnarmed || weaponGroup == kWeaponGroupUnarmed) {
        return "unarmed";
    }
    if (isGun) {
        return "gun";
    }
    if (isMeleeWeapon || weaponGroup == kWeaponGroupMelee) {
        return "melee";
    }
    return "other";
}

const char* entityTargetTypeTag(uint8_t entityTypeByte) noexcept {
    switch (entityTypeByte) {
    case 3u: return "ped";
    case 2u: return "veh";
    case 4u: return "obj";
    default: return "unk";
    }
}

namespace {

constexpr int kSlotC01 = 0;  // 0x01 melee_decide         (2 args, void)
constexpr int kSlotC02 = 1;  // 0x02 melee_action_start   (7 args, u8)
constexpr int kSlotC03 = 2;  // 0x03 melee_bitset_set     (3 args, void)
constexpr int kSlotC04 = 3;  // 0x04 melee_task_reassert  (2 args, void)
constexpr int kSlotC05 = 4;  // 0x05 combat_gate          (2 args, u64)
constexpr int kSlotC06 = 5;  // 0x06 gun_melee_divert     (3 args, u64)
constexpr int kSlotC07 = 6;  // 0x07 weapon_melee_attempt (2 args, u64)
constexpr int kSlotC08 = 7;  // 0x08 melee_event1_decide  (2 args, void)
constexpr int kSlotC09 = 8;  // 0x09 vt2_task_ctor        (5 args, void*)
constexpr int kSlotC10 = 9;  // 0x0A strike_queue_start   (4 args, void)

static_assert(kCtSiteCount == 10u &&
              kCtSites[kSlotC01].id == 0x01u && kCtSites[kSlotC01].arity == 2u &&
              kCtSites[kSlotC02].id == 0x02u && kCtSites[kSlotC02].arity == 7u &&
              kCtSites[kSlotC03].id == 0x03u && kCtSites[kSlotC03].arity == 3u &&
              kCtSites[kSlotC04].id == 0x04u && kCtSites[kSlotC04].arity == 2u &&
              kCtSites[kSlotC05].id == 0x05u && kCtSites[kSlotC05].arity == 2u &&
              kCtSites[kSlotC06].id == 0x06u && kCtSites[kSlotC06].arity == 3u &&
              kCtSites[kSlotC07].id == 0x07u && kCtSites[kSlotC07].arity == 2u &&
              kCtSites[kSlotC08].id == 0x08u && kCtSites[kSlotC08].arity == 2u &&
              kCtSites[kSlotC09].id == 0x09u && kCtSites[kSlotC09].arity == 5u &&
              kCtSites[kSlotC10].id == 0x0Au && kCtSites[kSlotC10].arity == 4u,
              "kCtSites layout must match exact-arity stubs C01..C10");

struct HookSlotState {
    alignas(8) void*      rawOrig   = nullptr;
    vise_handle_t         handle    = {0u, 0u};
    bool                  installed = false;
    std::atomic<uint32_t> inFlight{0u};
    std::atomic<uint64_t> hits{0u};
};

// ---------------------------------------------------------------------------
// Global module state (single CombatTrace per process).
CtEventRing<4096>            g_ring{};
AtomicTransitionThrottle<64> g_throttle{};
HookSlotState                g_slot[kCtSiteCount]{};
IHookBackend*                g_backend = nullptr;
std::atomic<bool>            g_active{false};
std::atomic<bool>            g_writerFaulted{false};
std::atomic<bool>            g_teardownFaulted{false};
std::atomic<bool>            g_shuttingDown{false};
std::atomic<bool>            g_hooksArmed{false};
std::atomic<bool>            g_autoGrabEnabled{true};
std::atomic<bool>            g_manualGrabRequested{false};
std::atomic<uint64_t>        g_manualReqMs{0u};
std::atomic<bool>            g_earlyFlushRequested{false};
std::atomic<uint64_t>        g_earlyFlushCutoffMs{UINT64_MAX};
std::atomic<bool>            g_testInjectWriterFault{false};
std::atomic<bool>            g_testPauseWriter{false};
std::atomic<bool>            g_windowCapturing{false};
std::atomic<bool>            g_windowCapturingAuto{false};
std::atomic<uint32_t>        g_windowRemSec{0u};
std::atomic<uint32_t>        g_windowSavedCount{0u};
std::atomic<uint32_t>        g_windowAutoSavedCount{0u};
std::atomic<uint32_t>        g_fileSeq{0u};
std::atomic<uint64_t>        g_snapCount{0u};
std::atomic<uint64_t>        g_throttledCount{0u};
HANDLE                       g_writer    = nullptr;
uint64_t                     g_qpcFreq   = 0u;
uint64_t                     g_startQpc  = 0u;
uintptr_t                    g_imageBase = 0u;
uint32_t                     g_sitesOk   = 0u;
uint32_t                     g_sitesTotal = 0u;
char                         g_shaHex[65] = {0};
std::wstring                 g_outDir;
std::mutex                   g_uiMutex;
std::string                  g_manualReason = "hotkey";
std::string                  g_lastSavedFile;
std::string                  g_lastError;
std::deque<std::string>      g_notifications;

const char* viseStatusName(vise_status_t st) noexcept {
    switch (st) {
    case VISE_OK:                     return "VISE_OK";
    case VISE_ERR_INVALID_ARG:        return "VISE_ERR_INVALID_ARG";
    case VISE_ERR_ABI_MISMATCH:       return "VISE_ERR_ABI_MISMATCH";
    case VISE_ERR_NOT_SUPPORTED:      return "VISE_ERR_NOT_SUPPORTED";
    case VISE_ERR_ALREADY_REGISTERED: return "VISE_ERR_ALREADY_REGISTERED";
    case VISE_ERR_OUT_OF_MEMORY:      return "VISE_ERR_OUT_OF_MEMORY";
    case VISE_ERR_NOT_FOUND:          return "VISE_ERR_NOT_FOUND";
    case VISE_ERR_UNAVAILABLE:        return "VISE_ERR_UNAVAILABLE";
    case VISE_ERR_INTERNAL:           return "VISE_ERR_INTERNAL";
    default:                          return "VISE_ERR_UNKNOWN";
    }
}

void pushNotification(std::string msg) {
    if (msg.empty()) return;
    std::lock_guard<std::mutex> lk(g_uiMutex);
    if (g_notifications.size() >= 16u) g_notifications.pop_front();
    g_notifications.push_back(std::move(msg));
}

uint64_t qpc() noexcept {
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return static_cast<uint64_t>(c.QuadPart);
}

uint64_t qpcToElapsedMs(uint64_t nowQpc, uint64_t startRef) noexcept {
    if (g_qpcFreq == 0u || nowQpc <= startRef) return 0u;
    return static_cast<uint64_t>(
        (static_cast<int64_t>(nowQpc) - static_cast<int64_t>(startRef)) * 1000LL /
        static_cast<int64_t>(g_qpcFreq));
}

template <typename T>
bool safeRead(uint64_t addr, T& out) noexcept {
    if (addr < 0x10000u) return false;
    __try {
        out = *reinterpret_cast<const volatile T*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uint64_t retRvaOf(uint64_t addr) noexcept {
    if (g_imageBase != 0u && addr >= g_imageBase) {
        return addr - static_cast<uint64_t>(g_imageBase);
    }
    return addr;
}

uint32_t readVptrRva(uint64_t objAddr) noexcept {
    uint64_t vptr = 0u;
    if (!safeRead<uint64_t>(objAddr, vptr) || vptr == 0u) return 0u;
    return static_cast<uint32_t>(retRvaOf(vptr) & 0xFFFFFFFFull);
}

uint32_t readPedIdxFromPtr(uint64_t pedAddr) noexcept {
    uint32_t idx = 0u;
    (void)safeRead<uint32_t>(pedAddr + 0x9Cu, idx);
    return idx;
}

uint32_t readPedIdxFromRef(void** pedRef) noexcept {
    uint64_t pedPtr = 0u;
    if (!safeRead<uint64_t>(reinterpret_cast<uint64_t>(pedRef), pedPtr)) return 0u;
    return readPedIdxFromPtr(pedPtr);
}

void pushEvent(const CtEvent& ev) noexcept {
    CtEvent e = ev;
    e.tsc = qpc();
    (void)g_ring.tryPush(e);
}

template <typename FnPtr>
FnPtr loadOrig(HookSlotState& s) noexcept {
    void* const p = std::atomic_ref<void*>(s.rawOrig).load(std::memory_order_acquire);
    return reinterpret_cast<FnPtr>(p);
}

struct InFlightGuard {
    std::atomic<uint32_t>& counter;
    explicit InFlightGuard(std::atomic<uint32_t>& c) noexcept : counter(c) {
        counter.fetch_add(1u, std::memory_order_acq_rel);
    }
    ~InFlightGuard() noexcept {
        counter.fetch_sub(1u, std::memory_order_acq_rel);
    }
    InFlightGuard(const InFlightGuard&) = delete;
    InFlightGuard& operator=(const InFlightGuard&) = delete;
};

// ---------------------------------------------------------------------------
// Exact-arity Windows x64 C++ detour stubs (C01..C10).
// STANDING RULE: NEVER declare more parameters than the hooked game function!
// Zero allocations, zero invoke_native, SEH-guarded pointer reads only.

// C01 melee_decide (0x0463B5B0): void(void* task, void* ped)
static void stubC01(void* task, void* ped) noexcept {
    void* const ra = _ReturnAddress();
    HookSlotState& s = g_slot[kSlotC01];
    const InFlightGuard guard(s.inFlight);
    s.hits.fetch_add(1u, std::memory_order_relaxed);

    const uint64_t taskAddr = reinterpret_cast<uint64_t>(task);
    const uint64_t pedAddr  = reinterpret_cast<uint64_t>(ped);
    const uint32_t pedIdx   = readPedIdxFromPtr(pedAddr);
    const uint32_t vptrRva  = readVptrRva(taskAddr);
    uint32_t taskState = 0u;
    uint32_t taskFlags = 0u;
    uint32_t tgtHandle = 0u;
    (void)safeRead<uint32_t>(taskAddr + 0x18u, taskState);
    (void)safeRead<uint32_t>(taskAddr + 0x130u, taskFlags);
    (void)safeRead<uint32_t>(taskAddr + 0x1A0u, tgtHandle);

    if (const auto orig = loadOrig<FnMeleeDecide>(s)) {
        orig(task, ped);
    }

    CtEvent ev{};
    ev.kind    = CtEvt::MeleeDecide;
    ev.siteId  = 0x01u;
    ev.aux32   = pedIdx;
    ev.retAddr = reinterpret_cast<uint64_t>(ra);
    ev.p0      = taskAddr;
    ev.p1      = pedAddr;
    ev.f0      = taskState;
    ev.f1      = taskFlags;
    ev.f2      = (static_cast<uint64_t>(vptrRva) << 32u) | static_cast<uint64_t>(tgtHandle);
    pushEvent(ev);
}

// C02 melee_action_start (0x037B57C0):
// uint8_t(void* ped, void* ctx, uint32_t actionId, void* extraPtr, uint32_t arg5, uint8_t arg6, uint8_t arg7)
static uint8_t stubC02(void* ped, void* ctx, uint32_t actionId, void* extraPtr,
                       uint32_t arg5, uint8_t arg6, uint8_t arg7) noexcept {
    void* const ra = _ReturnAddress();
    HookSlotState& s = g_slot[kSlotC02];
    const InFlightGuard guard(s.inFlight);
    s.hits.fetch_add(1u, std::memory_order_relaxed);

    const uint64_t pedAddr = reinterpret_cast<uint64_t>(ped);
    const uint64_t ctxAddr = reinterpret_cast<uint64_t>(ctx);
    const uint32_t pedIdx  = readPedIdxFromPtr(pedAddr);
    uint32_t tgtHandle = 0u;
    uint8_t  ctxB0     = 0u;
    (void)safeRead<uint32_t>(ctxAddr + 0x60u, tgtHandle);
    (void)safeRead<uint8_t>(ctxAddr + 0xB0u, ctxB0);

    uint8_t ret = 0u;
    if (const auto orig = loadOrig<FnMeleeActionStart>(s)) {
        ret = orig(ped, ctx, actionId, extraPtr, arg5, arg6, arg7);
    }

    CtEvent ev{};
    ev.kind    = CtEvt::MeleeActionStart;
    ev.siteId  = 0x02u;
    ev.flags   = ret;
    ev.aux8    = static_cast<uint8_t>(((arg6 & 0x0Fu) << 4u) | (arg7 & 0x0Fu));
    ev.aux32   = actionId;
    ev.retAddr = reinterpret_cast<uint64_t>(ra);
    ev.p0      = pedAddr;
    ev.p1      = ctxAddr;
    ev.f0      = (static_cast<uint64_t>(pedIdx) << 32u) | static_cast<uint64_t>(arg5);
    ev.f1      = reinterpret_cast<uint64_t>(extraPtr);
    ev.f2      = (static_cast<uint64_t>(tgtHandle) << 8u) | static_cast<uint64_t>(ctxB0);
    pushEvent(ev);
    return ret;
}

// C03 melee_bitset_set (0x01B2D7B0): void(void* ped, uint32_t flagId, uint32_t value)
static void stubC03(void* ped, uint32_t flagId, uint32_t value) noexcept {
    void* const ra = _ReturnAddress();
    HookSlotState& s = g_slot[kSlotC03];
    const InFlightGuard guard(s.inFlight);
    s.hits.fetch_add(1u, std::memory_order_relaxed);

    const uint64_t pedAddr = reinterpret_cast<uint64_t>(ped);
    const uint32_t pedIdx  = readPedIdxFromPtr(pedAddr);

    if (const auto orig = loadOrig<FnMeleeBitsetSet>(s)) {
        orig(ped, flagId, value);
    }

    CtEvent ev{};
    ev.kind    = CtEvt::MeleeBitsetSet;
    ev.siteId  = 0x03u;
    ev.flags   = static_cast<uint8_t>(value != 0u ? 1u : 0u);
    ev.aux32   = flagId;
    ev.retAddr = reinterpret_cast<uint64_t>(ra);
    ev.p0      = pedAddr;
    ev.f0      = pedIdx;
    ev.f1      = value;
    pushEvent(ev);
}

// C04 melee_task_reassert (0x04644C60): void(void* task, void* ped)
static void stubC04(void* task, void* ped) noexcept {
    void* const ra = _ReturnAddress();
    HookSlotState& s = g_slot[kSlotC04];
    const InFlightGuard guard(s.inFlight);
    s.hits.fetch_add(1u, std::memory_order_relaxed);

    const uint64_t taskAddr = reinterpret_cast<uint64_t>(task);
    const uint64_t pedAddr  = reinterpret_cast<uint64_t>(ped);
    const uint32_t pedIdx   = readPedIdxFromPtr(pedAddr);
    const uint32_t vptrRva  = readVptrRva(taskAddr);
    uint8_t bBefore = 0u;
    uint8_t bAfter  = 0u;
    (void)safeRead<uint8_t>(taskAddr + 0xA98u, bBefore);

    if (const auto orig = loadOrig<FnMeleeTaskReassert>(s)) {
        orig(task, ped);
    }

    (void)safeRead<uint8_t>(taskAddr + 0xA98u, bAfter);

    uint64_t tgtPtr  = 0u;
    uint8_t  tgtType = 0u;
    uint64_t engPtr  = 0u;
    uint32_t engId   = 0u;
    (void)safeRead<uint64_t>(taskAddr + 0x5F0u, tgtPtr);
    if (tgtPtr != 0u) {
        (void)safeRead<uint8_t>(tgtPtr + 0x30u, tgtType);
    }
    if (safeRead<uint64_t>(taskAddr + 0x128u, engPtr) && engPtr != 0u) {
        (void)safeRead<uint32_t>(engPtr + 0xB0u, engId);
    }

    const bool changed = (bBefore != bAfter);
    const uint64_t key = (reinterpret_cast<uint64_t>(ra) ^ (taskAddr >> 4u)) ^ 0xC040000000000000ull;
    const uint64_t sig = (static_cast<uint64_t>(pedIdx) << 24u) |
                         (static_cast<uint64_t>(tgtType) << 16u) |
                         (static_cast<uint64_t>(bBefore) << 8u) |
                         static_cast<uint64_t>(bAfter);
    if (!changed && !g_throttle.shouldEmit(key, sig, GetTickCount64(), 250u)) {
        g_throttledCount.fetch_add(1u, std::memory_order_relaxed);
        return;
    }

    CtEvent ev{};
    ev.kind    = CtEvt::MeleeTaskReassert;
    ev.siteId  = 0x04u;
    ev.flags   = changed ? 1u : 0u;
    ev.aux8    = tgtType;
    ev.aux32   = pedIdx;
    ev.retAddr = reinterpret_cast<uint64_t>(ra);
    ev.p0      = taskAddr;
    ev.p1      = tgtPtr;
    ev.f0      = (static_cast<uint64_t>(bBefore) << 8u) | static_cast<uint64_t>(bAfter);
    ev.f1      = engId;
    ev.f2      = vptrRva;
    pushEvent(ev);
}

// C05 combat_gate (0x036AF790): uint64_t(void* task, void** pedRef)
static uint64_t stubC05(void* task, void** pedRef) noexcept {
    void* const ra = _ReturnAddress();
    HookSlotState& s = g_slot[kSlotC05];
    const InFlightGuard guard(s.inFlight);
    s.hits.fetch_add(1u, std::memory_order_relaxed);

    const uint64_t taskAddr = reinterpret_cast<uint64_t>(task);
    const uint32_t pedIdx   = readPedIdxFromRef(pedRef);
    const uint32_t vptrRva  = readVptrRva(taskAddr);
    uint32_t tgtHandle = 0u;
    uint32_t taskFlags = 0u;
    (void)safeRead<uint32_t>(taskAddr + 0x9E0u, tgtHandle);
    (void)safeRead<uint32_t>(taskAddr + 0x130u, taskFlags);

    uint64_t ret = 0u;
    if (const auto orig = loadOrig<FnCombatGate>(s)) {
        ret = orig(task, pedRef);
    }

    const uint32_t res32 = static_cast<uint32_t>(ret & 0xFFFFFFFFull);
    const uint64_t key = (taskAddr >> 4u) ^ 0xC050000000000000ull;
    const uint64_t sig = (static_cast<uint64_t>(pedIdx) << 32u) ^
                         (static_cast<uint64_t>(res32) << 12u) ^
                         static_cast<uint64_t>(tgtHandle);
    if (!g_throttle.shouldEmit(key, sig, GetTickCount64(), 250u)) {
        g_throttledCount.fetch_add(1u, std::memory_order_relaxed);
        return ret;
    }

    CtEvent ev{};
    ev.kind    = CtEvt::CombatGate;
    ev.siteId  = 0x05u;
    ev.aux32   = pedIdx;
    ev.retAddr = reinterpret_cast<uint64_t>(ra);
    ev.p0      = taskAddr;
    ev.f0      = res32;
    ev.f1      = taskFlags;
    ev.f2      = (static_cast<uint64_t>(vptrRva) << 32u) | static_cast<uint64_t>(tgtHandle);
    pushEvent(ev);
    return ret;
}

// C06 gun_melee_divert (0x036B0490): uint64_t(void* task, void** pedRef, void* attackCtxRef)
static uint64_t stubC06(void* task, void** pedRef, void* attackCtxRef) noexcept {
    void* const ra = _ReturnAddress();
    HookSlotState& s = g_slot[kSlotC06];
    const InFlightGuard guard(s.inFlight);
    s.hits.fetch_add(1u, std::memory_order_relaxed);

    const uint64_t taskAddr = reinterpret_cast<uint64_t>(task);
    const uint32_t pedIdx   = readPedIdxFromRef(pedRef);
    const uint32_t vptrRva  = readVptrRva(taskAddr);
    uint32_t tgtHandle = 0u;
    uint32_t taskFlags = 0u;
    uint8_t  ctxB0     = 0u;
    (void)safeRead<uint32_t>(taskAddr + 0x9E0u, tgtHandle);
    (void)safeRead<uint32_t>(taskAddr + 0x130u, taskFlags);
    (void)safeRead<uint8_t>(taskAddr + 0xA30u, ctxB0);

    uint64_t ret = 0u;
    if (const auto orig = loadOrig<FnGunMeleeDivert>(s)) {
        ret = orig(task, pedRef, attackCtxRef);
    }

    const uint32_t res32 = static_cast<uint32_t>(ret & 0xFFFFFFFFull);
    CtEvent ev{};
    ev.kind    = CtEvt::GunMeleeDivert;
    ev.siteId  = 0x06u;
    ev.flags   = static_cast<uint8_t>(res32 == 1u ? 1u : 0u);
    ev.aux8    = ctxB0;
    ev.aux32   = pedIdx;
    ev.retAddr = reinterpret_cast<uint64_t>(ra);
    ev.p0      = taskAddr;
    ev.p1      = reinterpret_cast<uint64_t>(attackCtxRef);
    ev.f0      = res32;
    ev.f1      = taskFlags;
    ev.f2      = (static_cast<uint64_t>(vptrRva) << 32u) | static_cast<uint64_t>(tgtHandle);
    pushEvent(ev);
    return ret;
}

// C07 weapon_melee_attempt (0x036AF080): uint64_t(void* task, void** pedRef)
static uint64_t stubC07(void* task, void** pedRef) noexcept {
    void* const ra = _ReturnAddress();
    HookSlotState& s = g_slot[kSlotC07];
    const InFlightGuard guard(s.inFlight);
    s.hits.fetch_add(1u, std::memory_order_relaxed);

    const uint64_t taskAddr = reinterpret_cast<uint64_t>(task);
    const uint32_t pedIdx   = readPedIdxFromRef(pedRef);
    const uint32_t vptrRva  = readVptrRva(taskAddr);
    uint32_t taskFlags = 0u;
    (void)safeRead<uint32_t>(taskAddr + 0x130u, taskFlags);

    uint64_t ret = 0u;
    if (const auto orig = loadOrig<FnWeaponMeleeAttempt>(s)) {
        ret = orig(task, pedRef);
    }

    const uint32_t res32 = static_cast<uint32_t>(ret & 0xFFFFFFFFull);
    CtEvent ev{};
    ev.kind    = CtEvt::WeaponMeleeAttempt;
    ev.siteId  = 0x07u;
    ev.flags   = static_cast<uint8_t>(res32 == 1u ? 1u : 0u);
    ev.aux32   = pedIdx;
    ev.retAddr = reinterpret_cast<uint64_t>(ra);
    ev.p0      = taskAddr;
    ev.f0      = res32;
    ev.f1      = taskFlags;
    ev.f2      = vptrRva;
    pushEvent(ev);
    return ret;
}

// C08 melee_event1_decide (0x04639FB0): void(void* task, void* ped)
static void stubC08(void* task, void* ped) noexcept {
    void* const ra = _ReturnAddress();
    HookSlotState& s = g_slot[kSlotC08];
    const InFlightGuard guard(s.inFlight);
    s.hits.fetch_add(1u, std::memory_order_relaxed);

    const uint64_t taskAddr = reinterpret_cast<uint64_t>(task);
    const uint64_t pedAddr  = reinterpret_cast<uint64_t>(ped);
    const uint32_t pedIdx   = readPedIdxFromPtr(pedAddr);
    const uint32_t vptrRva  = readVptrRva(taskAddr);
    uint32_t taskState = 0u;
    uint32_t taskFlags = 0u;
    uint32_t tgtHandle = 0u;
    (void)safeRead<uint32_t>(taskAddr + 0x18u, taskState);
    (void)safeRead<uint32_t>(taskAddr + 0x130u, taskFlags);
    (void)safeRead<uint32_t>(taskAddr + 0x1A0u, tgtHandle);

    if (const auto orig = loadOrig<FnMeleeEvent1Decide>(s)) {
        orig(task, ped);
    }

    CtEvent ev{};
    ev.kind    = CtEvt::MeleeEvent1Decide;
    ev.siteId  = 0x08u;
    ev.aux32   = pedIdx;
    ev.retAddr = reinterpret_cast<uint64_t>(ra);
    ev.p0      = taskAddr;
    ev.p1      = pedAddr;
    ev.f0      = taskState;
    ev.f1      = taskFlags;
    ev.f2      = (static_cast<uint64_t>(vptrRva) << 32u) | static_cast<uint64_t>(tgtHandle);
    pushEvent(ev);
}

// C09 vt2_task_ctor (0x04640B70): void*(void* newTask, void* parentOrSrc, void* ctx, uint8_t flag, uint32_t arg5)
static void* stubC09(void* newTask, void* parentOrSrc, void* ctx, uint8_t flag, uint32_t arg5) noexcept {
    void* const ra = _ReturnAddress();
    HookSlotState& s = g_slot[kSlotC09];
    const InFlightGuard guard(s.inFlight);
    s.hits.fetch_add(1u, std::memory_order_relaxed);

    void* ret = nullptr;
    if (const auto orig = loadOrig<FnVt2TaskCtor>(s)) {
        ret = orig(newTask, parentOrSrc, ctx, flag, arg5);
    }

    const uint64_t taskAddr = reinterpret_cast<uint64_t>(ret ? ret : newTask);
    uint64_t ownerPed = 0u;
    uint32_t pedIdx   = 0u;
    uint64_t taskCtx  = 0u;
    if (safeRead<uint64_t>(taskAddr + 0x10u, ownerPed) && ownerPed != 0u) {
        pedIdx = readPedIdxFromPtr(ownerPed);
    }
    (void)safeRead<uint64_t>(taskAddr + 0x128u, taskCtx);

    CtEvent ev{};
    ev.kind    = CtEvt::Vt2TaskCtor;
    ev.siteId  = 0x09u;
    ev.aux8    = flag;
    ev.aux32   = pedIdx;
    ev.retAddr = reinterpret_cast<uint64_t>(ra);
    ev.p0      = taskAddr;
    ev.p1      = taskCtx != 0u ? taskCtx : reinterpret_cast<uint64_t>(ctx);
    ev.f0      = reinterpret_cast<uint64_t>(parentOrSrc);
    ev.f1      = arg5;
    ev.f2      = readVptrRva(taskAddr);
    pushEvent(ev);
    return ret;
}

// C10 strike_queue_start (0x04646DD0): void(void* task, void* pedRef, void* cands, uint32_t moveId)
static void stubC10(void* task, void* pedRef, void* cands, uint32_t moveId) noexcept {
    void* const ra = _ReturnAddress();
    HookSlotState& s = g_slot[kSlotC10];
    const InFlightGuard guard(s.inFlight);
    s.hits.fetch_add(1u, std::memory_order_relaxed);

    const uint64_t taskAddr = reinterpret_cast<uint64_t>(task);
    uint32_t pedIdx = 0u;
    uint64_t ownerPed = 0u;
    if (safeRead<uint64_t>(taskAddr + 0x10u, ownerPed) && ownerPed != 0u) {
        pedIdx = readPedIdxFromPtr(ownerPed);
    }
    if (pedIdx == 0u && pedRef != nullptr) {
        pedIdx = readPedIdxFromPtr(reinterpret_cast<uint64_t>(pedRef));
    }

    uint64_t tgtPtr  = 0u;
    uint8_t  tgtType = 0u;
    uint8_t  a98     = 0u;
    (void)safeRead<uint64_t>(taskAddr + 0x5F0u, tgtPtr);
    if (tgtPtr != 0u) {
        (void)safeRead<uint8_t>(tgtPtr + 0x30u, tgtType);
    }

    if (const auto orig = loadOrig<FnStrikeQueueStart>(s)) {
        orig(task, pedRef, cands, moveId);
    }

    (void)safeRead<uint8_t>(taskAddr + 0xA98u, a98);

    CtEvent ev{};
    ev.kind    = CtEvt::StrikeQueueStart;
    ev.siteId  = 0x0Au;
    ev.flags   = a98;
    ev.aux8    = tgtType;
    ev.aux32   = pedIdx;
    ev.retAddr = reinterpret_cast<uint64_t>(ra);
    ev.p0      = taskAddr;
    ev.p1      = tgtPtr;
    ev.f0      = moveId;
    ev.f1      = reinterpret_cast<uint64_t>(cands);
    ev.f2      = readVptrRva(taskAddr);
    pushEvent(ev);
}

void* stubPtrForSlot(int slot) noexcept {
    switch (slot) {
    case kSlotC01: return reinterpret_cast<void*>(&stubC01);
    case kSlotC02: return reinterpret_cast<void*>(&stubC02);
    case kSlotC03: return reinterpret_cast<void*>(&stubC03);
    case kSlotC04: return reinterpret_cast<void*>(&stubC04);
    case kSlotC05: return reinterpret_cast<void*>(&stubC05);
    case kSlotC06: return reinterpret_cast<void*>(&stubC06);
    case kSlotC07: return reinterpret_cast<void*>(&stubC07);
    case kSlotC08: return reinterpret_cast<void*>(&stubC08);
    case kSlotC09: return reinterpret_cast<void*>(&stubC09);
    case kSlotC10: return reinterpret_cast<void*>(&stubC10);
    default:       return nullptr;
    }
}

std::string formatEventLine(const CtEvent& ev, uint64_t elapsedMs) {
    char buf[384];
    const uint64_t rva = retRvaOf(ev.retAddr);
    switch (ev.kind) {
    case CtEvt::MeleeDecide: {
        const uint32_t vptrRva = static_cast<uint32_t>(ev.f2 >> 32u);
        const uint32_t tgtHdl  = static_cast<uint32_t>(ev.f2 & 0xFFFFFFFFull);
        std::snprintf(buf, sizeof(buf),
                      "t=%llu | C01 MELEE_DECIDE ret=0x%08llX pedIdx=0x%X task=0x%llX vptr=0x%08X state=0x%llX flags=0x%llX tgtHdl=0x%X",
                      static_cast<unsigned long long>(elapsedMs),
                      static_cast<unsigned long long>(rva),
                      ev.aux32,
                      static_cast<unsigned long long>(ev.p0),
                      vptrRva,
                      static_cast<unsigned long long>(ev.f0),
                      static_cast<unsigned long long>(ev.f1),
                      tgtHdl);
        break;
    }
    case CtEvt::MeleeActionStart: {
        const uint32_t pedIdx  = static_cast<uint32_t>(ev.f0 >> 32u);
        const uint32_t arg5    = static_cast<uint32_t>(ev.f0 & 0xFFFFFFFFu);
        const uint8_t  arg6    = static_cast<uint8_t>((ev.aux8 >> 4u) & 0x0Fu);
        const uint8_t  arg7    = static_cast<uint8_t>(ev.aux8 & 0x0Fu);
        const uint32_t tgtHdl  = static_cast<uint32_t>((ev.f2 >> 8u) & 0xFFFFFFFFull);
        const uint8_t  ctxB0   = static_cast<uint8_t>(ev.f2 & 0xFFu);
        std::snprintf(buf, sizeof(buf),
                      "t=%llu | C02 MELEE_START ret=0x%08llX pedIdx=0x%X action=%u arg5=0x%X a6=%u a7=%u extra=0x%llX tgtHdl=0x%X ctxB0=0x%02X -> ok=%u",
                      static_cast<unsigned long long>(elapsedMs),
                      static_cast<unsigned long long>(rva),
                      pedIdx, ev.aux32, arg5,
                      static_cast<unsigned>(arg6), static_cast<unsigned>(arg7),
                      static_cast<unsigned long long>(ev.f1),
                      tgtHdl,
                      static_cast<unsigned>(ctxB0),
                      static_cast<unsigned>(ev.flags));
        break;
    }
    case CtEvt::MeleeBitsetSet:
        std::snprintf(buf, sizeof(buf),
                      "t=%llu | C03 MELEE_BITSET ret=0x%08llX pedIdx=0x%llX flag=%u val=%llu",
                      static_cast<unsigned long long>(elapsedMs),
                      static_cast<unsigned long long>(rva),
                      static_cast<unsigned long long>(ev.f0),
                      ev.aux32,
                      static_cast<unsigned long long>(ev.f1));
        break;
    case CtEvt::MeleeTaskReassert: {
        const uint8_t bBefore = static_cast<uint8_t>((ev.f0 >> 8u) & 0xFFu);
        const uint8_t bAfter  = static_cast<uint8_t>(ev.f0 & 0xFFu);
        std::snprintf(buf, sizeof(buf),
                      "t=%llu | C04 MELEE_TASK ret=0x%08llX pedIdx=0x%X task=0x%llX vptr=0x%08llX a98=0x%02X->0x%02X chg=%u tgt=0x%llX tgtType=%u(%s) engId=0x%llX",
                      static_cast<unsigned long long>(elapsedMs),
                      static_cast<unsigned long long>(rva),
                      ev.aux32,
                      static_cast<unsigned long long>(ev.p0),
                      static_cast<unsigned long long>(ev.f2),
                      static_cast<unsigned>(bBefore),
                      static_cast<unsigned>(bAfter),
                      static_cast<unsigned>(ev.flags),
                      static_cast<unsigned long long>(ev.p1),
                      static_cast<unsigned>(ev.aux8),
                      entityTargetTypeTag(ev.aux8),
                      static_cast<unsigned long long>(ev.f1));
        break;
    }
    case CtEvt::CombatGate: {
        const uint32_t vptrRva = static_cast<uint32_t>(ev.f2 >> 32u);
        const uint32_t tgtHdl  = static_cast<uint32_t>(ev.f2 & 0xFFFFFFFFull);
        std::snprintf(buf, sizeof(buf),
                      "t=%llu | C05 COMBAT_GATE ret=0x%08llX pedIdx=0x%X task=0x%llX vptr=0x%08X tgtHdl=0x%X flags=0x%llX -> res=0x%llX",
                      static_cast<unsigned long long>(elapsedMs),
                      static_cast<unsigned long long>(rva),
                      ev.aux32,
                      static_cast<unsigned long long>(ev.p0),
                      vptrRva,
                      tgtHdl,
                      static_cast<unsigned long long>(ev.f1),
                      static_cast<unsigned long long>(ev.f0));
        break;
    }
    case CtEvt::GunMeleeDivert: {
        const uint32_t vptrRva = static_cast<uint32_t>(ev.f2 >> 32u);
        const uint32_t tgtHdl  = static_cast<uint32_t>(ev.f2 & 0xFFFFFFFFull);
        std::snprintf(buf, sizeof(buf),
                      "t=%llu | C06 GUN_DIVERT ret=0x%08llX pedIdx=0x%X task=0x%llX vptr=0x%08X tgtHdl=0x%X ctxB0=0x%02X flags=0x%llX -> res=0x%llX",
                      static_cast<unsigned long long>(elapsedMs),
                      static_cast<unsigned long long>(rva),
                      ev.aux32,
                      static_cast<unsigned long long>(ev.p0),
                      vptrRva,
                      tgtHdl,
                      static_cast<unsigned>(ev.aux8),
                      static_cast<unsigned long long>(ev.f1),
                      static_cast<unsigned long long>(ev.f0));
        break;
    }
    case CtEvt::WeaponMeleeAttempt:
        std::snprintf(buf, sizeof(buf),
                      "t=%llu | C07 WPN_MELEE_TRY ret=0x%08llX pedIdx=0x%X task=0x%llX vptr=0x%08llX flags=0x%llX -> res=0x%llX",
                      static_cast<unsigned long long>(elapsedMs),
                      static_cast<unsigned long long>(rva),
                      ev.aux32,
                      static_cast<unsigned long long>(ev.p0),
                      static_cast<unsigned long long>(ev.f2),
                      static_cast<unsigned long long>(ev.f1),
                      static_cast<unsigned long long>(ev.f0));
        break;
    case CtEvt::MeleeEvent1Decide: {
        const uint32_t vptrRva = static_cast<uint32_t>(ev.f2 >> 32u);
        const uint32_t tgtHdl  = static_cast<uint32_t>(ev.f2 & 0xFFFFFFFFull);
        std::snprintf(buf, sizeof(buf),
                      "t=%llu | C08 MELEE_EV1 ret=0x%08llX pedIdx=0x%X task=0x%llX vptr=0x%08X state=0x%llX flags=0x%llX tgtHdl=0x%X",
                      static_cast<unsigned long long>(elapsedMs),
                      static_cast<unsigned long long>(rva),
                      ev.aux32,
                      static_cast<unsigned long long>(ev.p0),
                      vptrRva,
                      static_cast<unsigned long long>(ev.f0),
                      static_cast<unsigned long long>(ev.f1),
                      tgtHdl);
        break;
    }
    case CtEvt::Vt2TaskCtor:
        std::snprintf(buf, sizeof(buf),
                      "t=%llu | C09 VT2_CTOR ret=0x%08llX pedIdx=0x%X task=0x%llX vptr=0x%08llX ctx=0x%llX flag=%u arg5=0x%llX",
                      static_cast<unsigned long long>(elapsedMs),
                      static_cast<unsigned long long>(rva),
                      ev.aux32,
                      static_cast<unsigned long long>(ev.p0),
                      static_cast<unsigned long long>(ev.f2),
                      static_cast<unsigned long long>(ev.p1),
                      static_cast<unsigned>(ev.aux8),
                      static_cast<unsigned long long>(ev.f1));
        break;
    case CtEvt::StrikeQueueStart:
        std::snprintf(buf, sizeof(buf),
                      "t=%llu | C10 STRIKE_QUEUE ret=0x%08llX pedIdx=0x%X task=0x%llX moveId=0x%llX a98=0x%02X tgt=0x%llX tgtType=%u(%s)",
                      static_cast<unsigned long long>(elapsedMs),
                      static_cast<unsigned long long>(rva),
                      ev.aux32,
                      static_cast<unsigned long long>(ev.p0),
                      static_cast<unsigned long long>(ev.f0),
                      static_cast<unsigned>(ev.flags),
                      static_cast<unsigned long long>(ev.p1),
                      static_cast<unsigned>(ev.aux8),
                      entityTargetTypeTag(ev.aux8));
        break;
    case CtEvt::ScriptSnap: {
        const uint32_t pedIdx        = static_cast<uint32_t>(ev.f1 >> 32u);
        const uint32_t raLifts       = static_cast<uint32_t>(ev.f1 & 0xFFFFFFFFull);
        const uint32_t weapHash      = static_cast<uint32_t>(ev.f0 & 0xFFFFFFFFull);
        const uint32_t weapGrp       = static_cast<uint32_t>(ev.f2 & 0xFFFFFFFFull);
        const int32_t  interior      = static_cast<int32_t>(ev.aux32);
        const bool isGun             = (ev.flags & 0x01u) != 0u;
        const bool freeAiming        = (ev.flags & 0x02u) != 0u;
        const bool meleeCombat       = (ev.flags & 0x04u) != 0u;
        const bool wselDis0          = (ev.flags & 0x08u) != 0u;
        const bool wselDis1          = (ev.flags & 0x10u) != 0u;
        const bool wselQueried       = (ev.flags & 0x20u) != 0u;
        const bool storyBlocked      = (ev.flags & 0x40u) != 0u;
        const bool meleeTargetValid  = (ev.flags & 0x80u) != 0u;
        const uint8_t piFiring       = static_cast<uint8_t>(ev.p1 & 0xFFu);
        const uint8_t defByte        = static_cast<uint8_t>((ev.p1 >> 8u) & 0xFFu);
        const uint8_t tgtLocks       = static_cast<uint8_t>((ev.p1 >> 16u) & 0x0Fu);
        const bool szBan             = ((ev.p1 >> 20u) & 1u) != 0u;
        const bool restValid         = ((ev.p1 >> 21u) & 1u) != 0u;
        const bool raActive          = ((ev.p1 >> 22u) & 1u) != 0u;
        const bool isUnarmed         = ((ev.p1 >> 23u) & 1u) != 0u;
        const bool isMeleeWpn        = ((ev.p1 >> 24u) & 1u) != 0u;
        const char* clsTag           = classifyWeaponClassTag(weapHash, weapGrp, isGun, isMeleeWpn);
        if (restValid || raActive) {
            std::snprintf(buf, sizeof(buf),
                          "t=%llu | SNAP pedIdx=0x%X cls=%s weap=0x%08X grp=0x%08X unarmed=%u gun=%u meleeWpn=%u aim=%u melee=%u meleeTgt=%u int=%d actCat=0x%02X wsel0=%c wsel1=%c story=%u piFire=0x%02X def=0x%02X tgtLock=0x%X szBan=%u ra=%u raLifts=%u",
                          static_cast<unsigned long long>(elapsedMs),
                          pedIdx, clsTag, weapHash, weapGrp,
                          isUnarmed ? 1u : 0u,
                          isGun ? 1u : 0u,
                          isMeleeWpn ? 1u : 0u,
                          freeAiming ? 1u : 0u,
                          meleeCombat ? 1u : 0u,
                          meleeTargetValid ? 1u : 0u,
                          interior,
                          static_cast<unsigned>(ev.aux8),
                          wselQueried ? (wselDis0 ? '1' : '0') : '-',
                          wselQueried ? (wselDis1 ? '1' : '0') : '-',
                          storyBlocked ? 1u : 0u,
                          static_cast<unsigned>(piFiring),
                          static_cast<unsigned>(defByte),
                          static_cast<unsigned>(tgtLocks),
                          szBan ? 1u : 0u,
                          raActive ? 1u : 0u,
                          raLifts);
        } else {
            std::snprintf(buf, sizeof(buf),
                          "t=%llu | SNAP pedIdx=0x%X cls=%s weap=0x%08X grp=0x%08X unarmed=%u gun=%u meleeWpn=%u aim=%u melee=%u meleeTgt=%u int=%d actCat=0x%02X wsel0=%c wsel1=%c story=%u",
                          static_cast<unsigned long long>(elapsedMs),
                          pedIdx, clsTag, weapHash, weapGrp,
                          isUnarmed ? 1u : 0u,
                          isGun ? 1u : 0u,
                          isMeleeWpn ? 1u : 0u,
                          freeAiming ? 1u : 0u,
                          meleeCombat ? 1u : 0u,
                          meleeTargetValid ? 1u : 0u,
                          interior,
                          static_cast<unsigned>(ev.aux8),
                          wselQueried ? (wselDis0 ? '1' : '0') : '-',
                          wselQueried ? (wselDis1 ? '1' : '0') : '-',
                          storyBlocked ? 1u : 0u);
        }
        break;
    }
    case CtEvt::None:
    default:
        return {};
    }
    return std::string(buf);
}

bool ensureDir(const std::wstring& dir) {
    if (dir.empty()) return false;
    const DWORD attrs = GetFileAttributesW(dir.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0u) return true;
    return CreateDirectoryW(dir.c_str(), nullptr) != 0 || GetLastError() == ERROR_ALREADY_EXISTS;
}

bool writeTextAtomic(const std::wstring& finalPath, const std::string& content) {
    const std::wstring tmpPath = finalPath + L".tmp";
    HANDLE h = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0u;
    const BOOL ok = content.empty() ||
                    (WriteFile(h, content.data(), static_cast<DWORD>(content.size()), &written, nullptr) != 0 &&
                     written == static_cast<DWORD>(content.size()));
    if (ok) (void)FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) {
        (void)DeleteFileW(tmpPath.c_str());
        return false;
    }
    if (MoveFileExW(tmpPath.c_str(), finalPath.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0) {
        return true;
    }
    (void)DeleteFileW(tmpPath.c_str());
    return false;
}

CombatDiagCounters collectDiagCounters() noexcept {
    CombatDiagCounters d{};
    for (uint8_t i = 0u; i < kCtSiteCount; ++i) {
        d.siteHits[i] = g_slot[i].hits.load(std::memory_order_relaxed);
    }
    d.snapCount      = g_snapCount.load(std::memory_order_relaxed);
    d.throttledCount = g_throttledCount.load(std::memory_order_relaxed);
    return d;
}

void saveWindowReport(const CombatWindowReport& rep) {
    std::wstring outDir;
    {
        std::lock_guard<std::mutex> lk(g_uiMutex);
        outDir = g_outDir;
    }
    if (outDir.empty()) return;

    SYSTEMTIME st{};
    GetLocalTime(&st);
    const uint32_t seq = g_fileSeq.fetch_add(1u, std::memory_order_relaxed) + 1u;
    char fname[160];
    if (rep.isAuto) {
        const char* tag = rep.fileTag.empty() ? "unk" : rep.fileTag.c_str();
        std::snprintf(fname, sizeof(fname), "KuroCombatAuto_%04u%02u%02u_%02u%02u%02u_%03u_%04u_%s.txt",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                      st.wMilliseconds, seq, tag);
    } else {
        std::snprintf(fname, sizeof(fname), "KuroCombatTrace_%04u%02u%02u_%02u%02u%02u_%03u_%04u.txt",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                      st.wMilliseconds, seq);
    }
    std::wstring fullPath = outDir;
    if (!fullPath.empty() && fullPath.back() != L'\\') fullPath.push_back(L'\\');
    fullPath.append(fname, fname + std::strlen(fname));

    const std::string body = formatCombatWindowReport(
        rep, g_shaHex, static_cast<uint64_t>(g_imageBase),
        g_sitesOk, g_sitesTotal, g_ring.droppedCount(), collectDiagCounters());

    if (writeTextAtomic(fullPath, body)) {
        g_windowSavedCount.fetch_add(1u, std::memory_order_relaxed);
        if (rep.isAuto) {
            g_windowAutoSavedCount.fetch_add(1u, std::memory_order_relaxed);
        }
        {
            std::lock_guard<std::mutex> lk(g_uiMutex);
            g_lastSavedFile = fname;
        }
        char note[224];
        std::snprintf(note, sizeof(note), "Saved %s (%zu pre + %zu post%s)",
                      fname, rep.preEvents.size(), rep.postEvents.size(),
                      rep.forcedEarly ? ", early flush" : "");
        pushNotification(note);
    } else {
        pushNotification(std::string("Failed to write ") + fname);
    }
}

struct LivePlayerContext {
    uint32_t pedIdx      = 0u;
    uint32_t weaponHash  = 0u;
    uint32_t weaponGroup = 0u;
    bool     isGun       = false;
    bool     isMeleeWpn  = false;
    bool     freeAiming  = false;
    uint8_t  lastTgtType = 0u;
    uint64_t lastTgtMs   = 0u;
};

struct AutoTriggerDecision {
    bool        shouldTrigger = false;
    const char* reason        = "";
    uint8_t     tgtType       = 0u;
};

AutoTriggerDecision inspectAutoTrigger(const CtEvent& ev,
                                       const LivePlayerContext& ctx,
                                       uint64_t elapsedMs) noexcept {
    AutoTriggerDecision out{};
    if (ctx.pedIdx == 0u) return out;

    const auto recentTgt = [&]() noexcept -> uint8_t {
        if (ctx.lastTgtType != 0u && elapsedMs >= ctx.lastTgtMs && (elapsedMs - ctx.lastTgtMs) <= 2000u) {
            return ctx.lastTgtType;
        }
        return 0u;
    };

    switch (ev.kind) {
    case CtEvt::GunMeleeDivert:
        if (ev.aux32 == ctx.pedIdx && ev.flags != 0u) {
            out.shouldTrigger = true;
            out.reason        = "auto_c06_divert";
            out.tgtType       = recentTgt();
        }
        break;
    case CtEvt::MeleeActionStart: {
        const uint32_t evPedIdx = static_cast<uint32_t>(ev.f0 >> 32u);
        if (evPedIdx == ctx.pedIdx && ev.flags != 0u) {
            out.shouldTrigger = true;
            out.reason        = "auto_c02_start";
            out.tgtType       = recentTgt();
        }
        break;
    }
    case CtEvt::MeleeTaskReassert: {
        const uint8_t bBefore = static_cast<uint8_t>((ev.f0 >> 8u) & 0xFFu);
        const uint8_t bAfter  = static_cast<uint8_t>(ev.f0 & 0xFFu);
        if (ev.aux32 == ctx.pedIdx && isC04StrikeTriggerTransition(bBefore, bAfter)) {
            out.shouldTrigger = true;
            out.reason        = "auto_c04_strike";
            out.tgtType       = ev.aux8 != 0u ? ev.aux8 : recentTgt();
        }
        break;
    }
    case CtEvt::StrikeQueueStart:
        if (ev.aux32 == ctx.pedIdx) {
            out.shouldTrigger = true;
            out.reason        = "auto_c10_queue";
            out.tgtType       = ev.aux8 != 0u ? ev.aux8 : recentTgt();
        }
        break;
    default:
        break;
    }
    return out;
}

std::string buildContextLine(const LivePlayerContext& ctx, uint8_t tgtType) {
    const char* cls = classifyWeaponClassTag(ctx.weaponHash, ctx.weaponGroup, ctx.isGun, ctx.isMeleeWpn);
    char buf[192];
    std::snprintf(buf, sizeof(buf),
                  "wpnClass=%s weap=0x%08X grp=0x%08X aim=%u tgtType=%u(%s)",
                  cls, ctx.weaponHash, ctx.weaponGroup,
                  ctx.freeAiming ? 1u : 0u,
                  static_cast<unsigned>(tgtType),
                  entityTargetTypeTag(tgtType));
    return std::string(buf);
}

void recordWriterFault(const char* detail) noexcept {
    g_writerFaulted.store(true, std::memory_order_release);
    g_hooksArmed.store(false, std::memory_order_release);
    g_windowCapturing.store(false, std::memory_order_release);
    g_windowCapturingAuto.store(false, std::memory_order_release);
    g_windowRemSec.store(0u, std::memory_order_relaxed);
    try {
        std::string msg = "writer thread faulted: ";
        msg += (detail && detail[0] != '\0') ? detail : "unknown exception";
        {
            std::lock_guard<std::mutex> lk(g_uiMutex);
            g_lastError = msg;
        }
        pushNotification("Combat Trace V2 writer faulted (paused; see log/status)");
    } catch (...) {
        // Never allow secondary allocation failure to escape a fault handler.
    }
}

DWORD WINAPI writerThread(LPVOID) {
    try {
        CombatRollingWindow window;
        std::deque<std::string> tailLines;
        LivePlayerContext playerCtx{};
        uint64_t lastTailFlushMs = 0u;
        uint64_t lastAutoEndMs   = 0u;
        bool haveAutoEnd         = false;
        bool tailDirty           = false;

        std::wstring tailPath;
        {
            std::lock_guard<std::mutex> lk(g_uiMutex);
            tailPath = g_outDir;
        }
        if (!tailPath.empty()) {
            if (tailPath.back() != L'\\') tailPath.push_back(L'\\');
            tailPath += L"KuroCombatTail.txt";
        }

        auto flushTail = [&](uint64_t nowMs) {
            if (tailPath.empty()) return;
            const std::string snap = formatCombatTailSnapshot(
                tailLines, g_shaHex, static_cast<uint64_t>(g_imageBase),
                g_sitesOk, g_sitesTotal, nowMs, g_ring.droppedCount(), collectDiagCounters());
            (void)writeTextAtomic(tailPath, snap);
            lastTailFlushMs = nowMs;
            tailDirty = false;
        };

        auto finishCapture = [&](uint64_t pollNowMs, bool forceFlush, uint64_t cutoffMs) {
            CombatWindowReport rep;
            if (window.pollReady(pollNowMs, rep, forceFlush, cutoffMs)) {
                if (rep.isAuto) {
                    lastAutoEndMs = rep.actualEndMs;
                    haveAutoEnd   = true;
                }
                g_windowCapturing.store(false, std::memory_order_release);
                g_windowCapturingAuto.store(false, std::memory_order_release);
                g_windowRemSec.store(0u, std::memory_order_relaxed);
                saveWindowReport(rep);
            }
        };

        auto startPendingManual = [&]() {
            if (window.capturing()) return;
            if (!g_manualGrabRequested.exchange(false, std::memory_order_acq_rel)) return;
            const uint64_t reqMs = g_manualReqMs.load(std::memory_order_acquire);
            std::string reason;
            {
                std::lock_guard<std::mutex> lk(g_uiMutex);
                reason = g_manualReason;
            }
            const std::string ctxLine = buildContextLine(playerCtx, playerCtx.lastTgtType);
            if (window.triggerManual(reqMs, std::move(reason), ctxLine)) {
                g_windowCapturing.store(true, std::memory_order_release);
                g_windowCapturingAuto.store(false, std::memory_order_release);
                g_windowRemSec.store(window.remainingSec(reqMs), std::memory_order_relaxed);
                pushNotification("Capturing Combat V2 trace (-10s..+15s; press again to flush early)...");
            }
        };

        for (;;) {
            if (g_testInjectWriterFault.exchange(false, std::memory_order_acq_rel)) {
                throw std::bad_alloc();
            }
            while (g_testPauseWriter.load(std::memory_order_acquire) &&
                   !g_shuttingDown.load(std::memory_order_acquire)) {
                Sleep(5u);
            }

            const bool shuttingDown = g_shuttingDown.load(std::memory_order_acquire);
            bool didWork = false;
            CtEvent ev{};
            while (g_ring.tryPop(ev)) {
                didWork = true;
                const uint64_t elapsedMs = qpcToElapsedMs(ev.tsc, g_startQpc);

                // Honor early-flush cutoff or planned deadline BEFORE ingesting later events.
                if (window.capturing()) {
                    if (g_earlyFlushRequested.load(std::memory_order_acquire)) {
                        const uint64_t cutoffMs = g_earlyFlushCutoffMs.load(std::memory_order_acquire);
                        if (elapsedMs > cutoffMs) {
                            g_earlyFlushRequested.store(false, std::memory_order_release);
                            finishCapture(cutoffMs, /*forceFlush=*/true, cutoffMs);
                        }
                    }
                    if (window.capturing() && elapsedMs > window.deadlineMs()) {
                        finishCapture(window.deadlineMs(), /*forceFlush=*/false, window.deadlineMs());
                    }
                }

                // Give a pending manual grab strict priority over queued auto-triggers once the
                // event stream reaches the manual request timestamp.
                if (!window.capturing() && g_manualGrabRequested.load(std::memory_order_acquire)) {
                    const uint64_t reqMs = g_manualReqMs.load(std::memory_order_acquire);
                    if (elapsedMs > reqMs) {
                        startPendingManual();
                    }
                }

                if (ev.kind == CtEvt::ScriptSnap) {
                    const uint32_t snapPed = static_cast<uint32_t>(ev.f1 >> 32u);
                    if (snapPed != 0u) playerCtx.pedIdx = snapPed;
                    playerCtx.weaponHash  = static_cast<uint32_t>(ev.f0 & 0xFFFFFFFFull);
                    playerCtx.weaponGroup = static_cast<uint32_t>(ev.f2 & 0xFFFFFFFFull);
                    playerCtx.isGun       = (ev.flags & 0x01u) != 0u;
                    playerCtx.freeAiming  = (ev.flags & 0x02u) != 0u;
                    playerCtx.isMeleeWpn  = ((ev.p1 >> 24u) & 1u) != 0u;
                } else if ((ev.kind == CtEvt::MeleeTaskReassert || ev.kind == CtEvt::StrikeQueueStart) &&
                           ev.aux32 == playerCtx.pedIdx && ev.aux8 != 0u) {
                    playerCtx.lastTgtType = ev.aux8;
                    playerCtx.lastTgtMs   = elapsedMs;
                }

                std::string line = formatEventLine(ev, elapsedMs);
                if (line.empty()) continue;

                if (tailLines.size() >= kCombatTailMaxLines) tailLines.pop_front();
                tailLines.push_back(line);
                tailDirty = true;

                window.pushEvent(elapsedMs, std::move(line));

                if (!shuttingDown &&
                    g_autoGrabEnabled.load(std::memory_order_acquire) &&
                    !window.capturing() &&
                    !g_manualGrabRequested.load(std::memory_order_acquire)) {
                    const bool cooldownOk = !haveAutoEnd || (elapsedMs >= lastAutoEndMs + kCombatAutoCooldownMs);
                    if (cooldownOk) {
                        const AutoTriggerDecision trig = inspectAutoTrigger(ev, playerCtx, elapsedMs);
                        if (trig.shouldTrigger) {
                            const char* cls = classifyWeaponClassTag(playerCtx.weaponHash, playerCtx.weaponGroup,
                                                                     playerCtx.isGun, playerCtx.isMeleeWpn);
                            const char* tgt = entityTargetTypeTag(trig.tgtType);
                            std::string tag = std::string(cls) + "_" + tgt;
                            std::string ctxLine = buildContextLine(playerCtx, trig.tgtType);
                            if (window.triggerAuto(elapsedMs, trig.reason, tag, std::move(ctxLine))) {
                                g_windowCapturing.store(true, std::memory_order_release);
                                g_windowCapturingAuto.store(true, std::memory_order_release);
                                g_windowRemSec.store(window.remainingSec(elapsedMs), std::memory_order_relaxed);
                                char note[160];
                                std::snprintf(note, sizeof(note), "Combat V2 auto-grab: %s vs %s (-5s..+5s)...",
                                              cls, tgt);
                                pushNotification(note);
                            }
                        }
                    }
                }
            }

            // If all queued events were <= manualReqMs (or ring was empty), start manual capture now.
            startPendingManual();

            const uint64_t nowMs = qpcToElapsedMs(qpc(), g_startQpc);
            const bool forceEarly = g_earlyFlushRequested.exchange(false, std::memory_order_acq_rel);
            const uint64_t earlyCutoffMs = forceEarly
                ? g_earlyFlushCutoffMs.load(std::memory_order_acquire)
                : UINT64_MAX;
            if (window.capturing()) {
                g_windowRemSec.store(window.remainingSec(nowMs), std::memory_order_relaxed);
                finishCapture(nowMs, forceEarly || shuttingDown,
                              shuttingDown ? nowMs : earlyCutoffMs);
            } else {
                g_windowCapturing.store(false, std::memory_order_release);
                g_windowCapturingAuto.store(false, std::memory_order_release);
                g_windowRemSec.store(0u, std::memory_order_relaxed);
            }

            if (shuttingDown) break;
            if (tailDirty && nowMs >= lastTailFlushMs + kCombatTailFlushIntervalMs) {
                flushTail(nowMs);
            }
            if (!didWork) Sleep(10u);
        }

        const uint64_t finalMs = qpcToElapsedMs(qpc(), g_startQpc);
        if (tailDirty || (!tailLines.empty() && lastTailFlushMs == 0u)) {
            flushTail(finalMs);
        }
        return 0u;
    } catch (const std::exception& ex) {
        recordWriterFault(ex.what());
        return 1u;
    } catch (...) {
        recordWriterFault("unknown exception");
        return 1u;
    }
}

uint32_t drainInFlight(uint32_t timeoutMs) noexcept {
    const uint64_t deadline = GetTickCount64() + timeoutMs;
    for (;;) {
        uint32_t active = 0u;
        for (uint8_t i = 0u; i < kCtSiteCount; ++i) {
            active += g_slot[i].inFlight.load(std::memory_order_acquire);
        }
        if (active == 0u || GetTickCount64() >= deadline) return active;
        Sleep(1u);
    }
}

uint32_t unregisterAllInstalledHooksWithRetry(IHookBackend* backend,
                                              uint32_t maxAttempts = 5u) noexcept {
    uint32_t remaining = 0u;
    for (uint32_t attempt = 0u; attempt < maxAttempts; ++attempt) {
        remaining = 0u;
        uint32_t retryable = 0u;
        for (int i = static_cast<int>(kCtSiteCount) - 1; i >= 0; --i) {
            HookSlotState& s = g_slot[i];
            if (!s.installed) continue;
            if (!backend) {
                ++remaining;
                continue;
            }
            const vise_status_t st = backend->unregisterHook(s.handle);
            if (st == VISE_OK || st == VISE_ERR_NOT_FOUND) {
                s.installed = false;
                s.handle    = {0u, 0u};
            } else {
                ++remaining;
                if (st == VISE_ERR_UNAVAILABLE) ++retryable;
            }
        }
        if (remaining == 0u || retryable == 0u) break;
        (void)drainInFlight(20u);
        if (attempt + 1u < maxAttempts) Sleep(10u);
    }
    return remaining;
}

struct RollbackOutcome {
    uint32_t unregisterFailures = 0u;
    uint32_t remainingInFlight  = 0u;
    [[nodiscard]] bool clean() const noexcept {
        return unregisterFailures == 0u && remainingInFlight == 0u;
    }
};

RollbackOutcome rollbackInstalledHooks(IHookBackend* backend) noexcept {
    RollbackOutcome out{};
    out.unregisterFailures = unregisterAllInstalledHooksWithRetry(backend);
    out.remainingInFlight  = drainInFlight(500u);
    if (out.clean()) {
        for (uint8_t i = 0u; i < kCtSiteCount; ++i) {
            std::atomic_ref<void*>(g_slot[i].rawOrig).store(nullptr, std::memory_order_release);
        }
    }
    return out;
}

}  // namespace

bool matchesCombatTraceTargetPe(const mm::TargetImageMatch& target) noexcept {
    return mm::isValidatedTargetImage(target);
}

TraceBootstrapResult bootstrapCombatTrace(const std::wstring& moduleDir,
                                          const mm::TargetImageMatch& target,
                                          IHookBackend& backend,
                                          const CombatTraceOptions& opts) {
    TraceBootstrapResult res{};
    if (!opts.enabled) {
        return res;  // 100% dormant when opt-in is disabled
    }
    res.attempted = true;

    if (g_teardownFaulted.load(std::memory_order_acquire)) {
        res.error = "previous CombatTrace teardown was incomplete; restart required";
        return res;
    }

    bool expected = false;
    if (!g_active.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        res.ok         = true;
        res.hooksArmed = g_hooksArmed.load(std::memory_order_acquire);
        res.sitesOk    = g_sitesOk;
        res.sitesTotal = g_sitesTotal;
        return res;
    }

    g_ring.reset();
    g_throttle.reset();
    g_writerFaulted.store(false, std::memory_order_release);
    g_shuttingDown.store(false, std::memory_order_release);
    g_hooksArmed.store(false, std::memory_order_release);
    g_autoGrabEnabled.store(opts.autoGrab, std::memory_order_release);
    g_manualGrabRequested.store(false, std::memory_order_release);
    g_manualReqMs.store(0u, std::memory_order_release);
    g_earlyFlushRequested.store(false, std::memory_order_release);
    g_earlyFlushCutoffMs.store(UINT64_MAX, std::memory_order_release);
    g_testInjectWriterFault.store(false, std::memory_order_release);
    g_testPauseWriter.store(false, std::memory_order_release);
    g_windowCapturing.store(false, std::memory_order_release);
    g_windowCapturingAuto.store(false, std::memory_order_release);
    g_windowRemSec.store(0u, std::memory_order_relaxed);
    g_windowSavedCount.store(0u, std::memory_order_relaxed);
    g_windowAutoSavedCount.store(0u, std::memory_order_relaxed);
    g_snapCount.store(0u, std::memory_order_relaxed);
    g_throttledCount.store(0u, std::memory_order_relaxed);
    g_sitesOk    = 0u;
    g_sitesTotal = 0u;
    for (uint8_t i = 0u; i < kCtSiteCount; ++i) {
        g_slot[i].installed = false;
        g_slot[i].handle    = {0u, 0u};
        g_slot[i].inFlight.store(0u, std::memory_order_relaxed);
        g_slot[i].hits.store(0u, std::memory_order_relaxed);
        std::atomic_ref<void*>(g_slot[i].rawOrig).store(nullptr, std::memory_order_release);
    }
    {
        std::lock_guard<std::mutex> lk(g_uiMutex);
        g_lastSavedFile.clear();
        g_lastError.clear();
        g_notifications.clear();
        g_outDir.clear();
    }

    auto failBoot = [&](std::string msg, bool doRollback = false) -> TraceBootstrapResult {
        bool incomplete = false;
        if (doRollback) {
            const RollbackOutcome rb = rollbackInstalledHooks(&backend);
            if (!rb.clean()) {
                incomplete = true;
                g_teardownFaulted.store(true, std::memory_order_release);
                char rbBuf[128];
                std::snprintf(rbBuf, sizeof(rbBuf),
                              " [rollback incomplete: unregFail=%u, inFlight=%u]",
                              rb.unregisterFailures, rb.remainingInFlight);
                msg += rbBuf;
            }
        }
        {
            std::lock_guard<std::mutex> lk(g_uiMutex);
            g_lastError = msg;
        }
        res.error              = std::move(msg);
        res.rollbackIncomplete = incomplete;
        g_sitesOk    = 0u;
        g_sitesTotal = 0u;
        g_hooksArmed.store(false, std::memory_order_release);
        if (!incomplete) {
            g_backend = nullptr;
            g_active.store(false, std::memory_order_release);
        }
        return res;
    };

    if (!backend.hasHooks()) {
        return failBoot("VISE host lacks 'hooks' capability (requires VISE 0.5.2+ / ABI 1.6+)");
    }

    if (!matchesCombatTraceTargetPe(target)) {
        return failBoot("target PE identity or core gate not matched");
    }
    g_imageBase = target.imageBase;

    {
        std::strcpy(g_shaHex, "unavailable");
        wchar_t exePath[MAX_PATH + 8] = {};
        DWORD n = GetModuleFileNameW(reinterpret_cast<HMODULE>(target.imageBase), exePath, MAX_PATH);
        if (n == 0u) n = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        if (n > 0u) {
            HANDLE h = CreateFileW(exePath, GENERIC_READ,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                   nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h != INVALID_HANDLE_VALUE) {
                pt::Sha256 sh;
                sh.init();
                uint8_t buf[1u << 16u];
                DWORD got = 0u;
                while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got) sh.update(buf, got);
                CloseHandle(h);
                uint8_t dig[pt::kSha256DigestSize];
                sh.finish(dig);
                pt::sha256Hex(dig, g_shaHex);
            }
        }
    }

    // Verify all 10 20-byte mapped anchors up front (all-or-nothing).
    for (uint8_t i = 0u; i < kCtSiteCount; ++i) {
        const CtSite& site = kCtSites[i];
        const std::span<const uint8_t> expectedBytes(site.bytes, 20u);
        if (!cf::verifyMappedAnchor(target.imageBase, target.sizeOfImage, site.rva, expectedBytes)) {
            return failBoot(std::string("site anchor mismatch at ") + site.code + " " + site.name + " (fail closed)");
        }
    }

    LARGE_INTEGER freq{};
    (void)QueryPerformanceFrequency(&freq);
    g_qpcFreq  = static_cast<uint64_t>(freq.QuadPart);
    g_startQpc = qpc();

    const std::wstring outDir = opts.outDir.empty() ? moduleDir : opts.outDir;
    if (!ensureDir(outDir)) {
        return failBoot("output dir not creatable");
    }
    {
        std::lock_guard<std::mutex> lk(g_uiMutex);
        g_outDir = outDir;
    }

    // Register all 10 host-managed VISE hooks all-or-nothing.
    g_backend = &backend;
    for (uint8_t i = 0u; i < kCtSiteCount; ++i) {
        const CtSite& site = kCtSites[i];
        ++g_sitesTotal;
        void* const stub = stubPtrForSlot(static_cast<int>(i));
        if (!stub) {
            return failBoot(std::string("no stub for site ") + site.code, /*doRollback=*/true);
        }
        HookSlotState& s = g_slot[i];
        vise_hook_desc_v1 desc{};
        desc.size         = sizeof(desc);
        desc.flags        = 0u;
        desc.target_rva   = site.rva;
        desc.detour       = stub;
        desc.original     = &s.rawOrig;
        desc.expected     = site.bytes;
        desc.expected_len = 20u;
        desc.reserved     = 0u;

        vise_handle_t handle{0u, 0u};
        const vise_status_t st = backend.registerHook(desc, &handle);
        if (st != VISE_OK || handle.id == 0u ||
            std::atomic_ref<void*>(s.rawOrig).load(std::memory_order_acquire) == nullptr) {
            if (st == VISE_OK && handle.id != 0u) {
                s.handle    = handle;
                s.installed = true;
            }
            return failBoot(std::string("register_hook ") + site.code + " " + site.name +
                            " failed: " + viseStatusName(st), /*doRollback=*/true);
        }
        s.handle    = handle;
        s.installed = true;
        ++g_sitesOk;
    }

    g_writer = CreateThread(nullptr, 0u, &writerThread, nullptr, 0u, nullptr);
    if (!g_writer) {
        return failBoot("writer thread start failed", /*doRollback=*/true);
    }

    g_hooksArmed.store(true, std::memory_order_release);

    res.ok         = true;
    res.hooksArmed = true;
    res.sitesOk    = g_sitesOk;
    res.sitesTotal = g_sitesTotal;
    return res;
}

bool isCombatTraceActive() noexcept {
    return g_active.load(std::memory_order_acquire) &&
           g_hooksArmed.load(std::memory_order_acquire) &&
           !g_shuttingDown.load(std::memory_order_acquire) &&
           !g_writerFaulted.load(std::memory_order_acquire);
}

void setCombatTraceAutoGrab(bool enabled) noexcept {
    g_autoGrabEnabled.store(enabled, std::memory_order_release);
}

bool isCombatTraceAutoGrabEnabled() noexcept {
    return g_autoGrabEnabled.load(std::memory_order_acquire);
}

void pushCombatScriptSnapshot(const CombatScriptSnapshot& snap) noexcept {
    if (!isCombatTraceActive()) return;
    g_snapCount.fetch_add(1u, std::memory_order_relaxed);

    CtEvent ev{};
    ev.kind   = CtEvt::ScriptSnap;
    ev.siteId = 0x14u;
    ev.flags  = static_cast<uint8_t>((snap.isGun ? 0x01u : 0u) |
                                     (snap.freeAiming ? 0x02u : 0u) |
                                     (snap.meleeCombat ? 0x04u : 0u) |
                                     (snap.wselDis0 ? 0x08u : 0u) |
                                     (snap.wselDis1 ? 0x10u : 0u) |
                                     (snap.wselQueried ? 0x20u : 0u) |
                                     (snap.storyBlocked ? 0x40u : 0u) |
                                     (snap.meleeTargetValid ? 0x80u : 0u));
    ev.aux8   = snap.actionCatByte;
    ev.aux32  = static_cast<uint32_t>(snap.interiorId);
    ev.p0     = snap.pedLo;
    const bool isUnarmed = (snap.weaponHash == kWeaponHashUnarmed) || (snap.weaponGroup == kWeaponGroupUnarmed);
    ev.p1     = static_cast<uint64_t>(snap.piFiringByte) |
                (static_cast<uint64_t>(snap.defensiveByte) << 8u) |
                (static_cast<uint64_t>(snap.tgtAreaLockMask & 0x0Fu) << 16u) |
                (snap.safezoneBan ? (1ull << 20u) : 0ull) |
                (snap.restrictionValid ? (1ull << 21u) : 0ull) |
                (snap.raActive ? (1ull << 22u) : 0ull) |
                (isUnarmed ? (1ull << 23u) : 0ull) |
                (snap.isMeleeWeapon ? (1ull << 24u) : 0ull);
    ev.f0     = snap.weaponHash;
    ev.f1     = (static_cast<uint64_t>(snap.pedIdx) << 32u) | static_cast<uint64_t>(snap.raLifts);
    ev.f2     = snap.weaponGroup;
    pushEvent(ev);
}

ManualGrabAction requestCombatTraceManualGrabOrFlush(const char* reason) noexcept {
    if (!isCombatTraceActive()) {
        return ManualGrabAction::Unavailable;
    }
    const uint64_t reqMs = qpcToElapsedMs(qpc(), g_startQpc);
    if (g_windowCapturing.load(std::memory_order_acquire) ||
        g_manualGrabRequested.load(std::memory_order_acquire)) {
        g_earlyFlushCutoffMs.store(reqMs, std::memory_order_release);
        g_earlyFlushRequested.store(true, std::memory_order_release);
        return ManualGrabAction::FlushedEarly;
    }
    try {
        std::lock_guard<std::mutex> lk(g_uiMutex);
        g_manualReason = (reason && reason[0] != '\0') ? reason : "hotkey";
    } catch (...) {
    }
    g_manualReqMs.store(reqMs, std::memory_order_release);
    g_manualGrabRequested.store(true, std::memory_order_release);
    return ManualGrabAction::Started;
}

CombatTraceStatus queryCombatTraceStatus() {
    CombatTraceStatus st{};
    st.active          = g_active.load(std::memory_order_acquire);
    st.hooksArmed      = g_hooksArmed.load(std::memory_order_acquire);
    st.autoGrab        = g_autoGrabEnabled.load(std::memory_order_acquire);
    st.writerFaulted   = g_writerFaulted.load(std::memory_order_acquire);
    st.teardownFaulted = g_teardownFaulted.load(std::memory_order_acquire);
    st.capturing       = g_windowCapturing.load(std::memory_order_relaxed);
    st.capturingAuto   = g_windowCapturingAuto.load(std::memory_order_relaxed);
    st.remainingSec    = g_windowRemSec.load(std::memory_order_relaxed);
    st.sitesOk         = g_sitesOk;
    st.sitesTotal      = g_sitesTotal;
    st.totalSaved      = g_windowSavedCount.load(std::memory_order_relaxed);
    st.autoSaved       = g_windowAutoSavedCount.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(g_uiMutex);
        st.lastSavedFile = g_lastSavedFile;
        st.lastError     = g_lastError;
    }
    return st;
}

bool takeCombatTraceNotification(std::string& messageOut) {
    std::lock_guard<std::mutex> lk(g_uiMutex);
    if (g_notifications.empty()) {
        messageOut.clear();
        return false;
    }
    messageOut = std::move(g_notifications.front());
    g_notifications.pop_front();
    return true;
}

ShutdownReport shutdownCombatTrace() {
    ShutdownReport rep{};
    if (!g_active.load(std::memory_order_acquire)) return rep;
    rep.attempted = true;

    rep.unregisterFailures = unregisterAllInstalledHooksWithRetry(g_backend);
    rep.allUnregistered    = (rep.unregisterFailures == 0u);

    rep.remainingInFlight = drainInFlight(500u);
    rep.drained           = (rep.remainingInFlight == 0u);

    g_shuttingDown.store(true, std::memory_order_release);
    if (g_writer) {
        const DWORD waitRes = WaitForSingleObject(g_writer, 5000u);
        rep.writerJoined    = (waitRes == WAIT_OBJECT_0);
        if (rep.writerJoined) {
            (void)CloseHandle(g_writer);
            g_writer = nullptr;
        }
    }

    rep.writerFaulted = g_writerFaulted.load(std::memory_order_acquire);

    if (!rep.allUnregistered || !rep.drained || !rep.writerJoined) {
        g_teardownFaulted.store(true, std::memory_order_release);
        g_hooksArmed.store(false, std::memory_order_release);
        char errBuf[192];
        std::snprintf(errBuf, sizeof(errBuf),
                      "incomplete teardown (unregFail=%u, inFlight=%u, writerJoined=%u, writerFaulted=%u)",
                      rep.unregisterFailures, rep.remainingInFlight,
                      rep.writerJoined ? 1u : 0u, rep.writerFaulted ? 1u : 0u);
        rep.error = errBuf;
        {
            std::lock_guard<std::mutex> lk(g_uiMutex);
            g_lastError = rep.error;
        }
        return rep;
    }
    if (rep.writerFaulted) {
        std::lock_guard<std::mutex> lk(g_uiMutex);
        rep.error = g_lastError.empty() ? std::string("writer thread faulted") : g_lastError;
    }

    for (uint8_t i = 0u; i < kCtSiteCount; ++i) {
        std::atomic_ref<void*>(g_slot[i].rawOrig).store(nullptr, std::memory_order_release);
    }
    g_backend    = nullptr;
    g_sitesOk    = 0u;
    g_sitesTotal = 0u;
    g_hooksArmed.store(false, std::memory_order_release);
    g_writerFaulted.store(false, std::memory_order_release);
    g_teardownFaulted.store(false, std::memory_order_release);
    g_testPauseWriter.store(false, std::memory_order_release);
    g_testInjectWriterFault.store(false, std::memory_order_release);
    g_windowCapturing.store(false, std::memory_order_relaxed);
    g_windowCapturingAuto.store(false, std::memory_order_relaxed);
    g_windowRemSec.store(0u, std::memory_order_relaxed);
    g_active.store(false, std::memory_order_release);
    return rep;
}

namespace testing {

void* getStubPtr(uint8_t slotIndex) noexcept {
    return stubPtrForSlot(static_cast<int>(slotIndex));
}

bool bindSyntheticOriginals(FnMeleeDecide origC01,
                            FnMeleeActionStart origC02,
                            FnMeleeBitsetSet origC03,
                            FnMeleeTaskReassert origC04,
                            FnCombatGate origC05,
                            FnGunMeleeDivert origC06,
                            FnWeaponMeleeAttempt origC07,
                            FnMeleeEvent1Decide origC08,
                            FnVt2TaskCtor origC09,
                            FnStrikeQueueStart origC10) noexcept {
    if (g_active.load(std::memory_order_acquire)) return false;
    g_ring.reset();
    g_throttle.reset();
    g_snapCount.store(0u, std::memory_order_relaxed);
    g_throttledCount.store(0u, std::memory_order_relaxed);
    for (uint8_t i = 0u; i < kCtSiteCount; ++i) {
        g_slot[i].hits.store(0u, std::memory_order_relaxed);
    }
    std::atomic_ref<void*>(g_slot[kSlotC01].rawOrig).store(reinterpret_cast<void*>(origC01), std::memory_order_release);
    std::atomic_ref<void*>(g_slot[kSlotC02].rawOrig).store(reinterpret_cast<void*>(origC02), std::memory_order_release);
    std::atomic_ref<void*>(g_slot[kSlotC03].rawOrig).store(reinterpret_cast<void*>(origC03), std::memory_order_release);
    std::atomic_ref<void*>(g_slot[kSlotC04].rawOrig).store(reinterpret_cast<void*>(origC04), std::memory_order_release);
    std::atomic_ref<void*>(g_slot[kSlotC05].rawOrig).store(reinterpret_cast<void*>(origC05), std::memory_order_release);
    std::atomic_ref<void*>(g_slot[kSlotC06].rawOrig).store(reinterpret_cast<void*>(origC06), std::memory_order_release);
    std::atomic_ref<void*>(g_slot[kSlotC07].rawOrig).store(reinterpret_cast<void*>(origC07), std::memory_order_release);
    std::atomic_ref<void*>(g_slot[kSlotC08].rawOrig).store(reinterpret_cast<void*>(origC08), std::memory_order_release);
    std::atomic_ref<void*>(g_slot[kSlotC09].rawOrig).store(reinterpret_cast<void*>(origC09), std::memory_order_release);
    std::atomic_ref<void*>(g_slot[kSlotC10].rawOrig).store(reinterpret_cast<void*>(origC10), std::memory_order_release);
    return true;
}

void unbindSyntheticOriginals() noexcept {
    if (g_active.load(std::memory_order_acquire)) return;
    for (uint8_t i = 0u; i < kCtSiteCount; ++i) {
        std::atomic_ref<void*>(g_slot[i].rawOrig).store(nullptr, std::memory_order_release);
    }
    g_ring.reset();
    g_throttle.reset();
}

bool popCapturedEventForTest(CtEvent& out) noexcept {
    return g_ring.tryPop(out);
}

void setWriterFaultInjectionForTest(bool enabled) noexcept {
    g_testInjectWriterFault.store(enabled, std::memory_order_release);
}

void setWriterPauseForTest(bool paused) noexcept {
    g_testPauseWriter.store(paused, std::memory_order_release);
}

}  // namespace testing

}  // namespace ct
