// pt_trace.cpp -- PhoneTrace V3 engine: minimal 3-hook exact-arity Windows x64 detours
// (H01 state_setter, H06 nat_create_handler, H13 call_outcome_applier), host-managed via
// VISE ABI 1.6+ register_hook/unregister_hook, lock-free ring, coherent seqlock DnD snapshot,
// single writer thread with crash-surviving rolling tail flush, and verified teardown.
#include "pt_trace.h"

#include <windows.h>

#include <atomic>
#include <bit>
#include <cstdio>
#include <cstring>
#include <deque>
#include <intrin.h>
#include <mutex>
#include <span>
#include <string>

#include "../cf/target_image.h"
#include "pt_config.h"
#include "pt_ring.h"
#include "pt_rolling.h"
#include "pt_sha256.h"
#include "pt_sites.h"

namespace pt {

namespace {

constexpr int kSlotH01 = 0;  // id 0x01 state_setter
constexpr int kSlotH06 = 1;  // id 0x06 nat_create_handler
constexpr int kSlotH13 = 2;  // id 0x0D call_outcome_applier

static_assert(kPtSiteCount == 3u &&
              kPtSites[kSlotH01].id == 0x01u && kPtSites[kSlotH01].arity == 4u &&
              kPtSites[kSlotH06].id == 0x06u && kPtSites[kSlotH06].arity == 6u &&
              kPtSites[kSlotH13].id == 0x0Du && kPtSites[kSlotH13].arity == 4u,
              "kPtSites slot layout must match V3 exact-arity stubs H01/H06/H13");

constexpr uint8_t kCreateFlagIsPlayer      = 0x02u;
constexpr uint8_t kCreateFlagVetoed        = 0x04u;
constexpr uint8_t kCreateFlagPlayerUnknown = 0x08u;

struct HookSlotState {
    // Passed directly as desc.original to VISE register_hook so VISE populates it BEFORE
    // activating the hook while threads are suspended. Accessed through std::atomic_ref.
    alignas(8) void*      rawOrig   = nullptr;
    vise_handle_t         handle    = {0u, 0u};
    bool                  installed = false;
    std::atomic<uint32_t> inFlight{0u};
};

// ---------------------------------------------------------------------------
// Global module state (single PhoneTrace per process).
PtEventRing<1024>       g_ring{};
AtomicDndContext        g_dndCtx{};
AtomicDndRingLatch      g_dndLatch{};
// Single-writer DnD eligibility epoch state (updated only on script tick / dormant transitions).
// Any disable, Story Lock block, unknown player, or player EntityRef change advances g_dndEpoch
// so an in-flight H06 veto that observed an older epoch can never resurrect a stale latch.
uint64_t                g_dndEpoch        = 1u;
bool                    g_prevDndEligible = false;
uint64_t                g_prevDndPedLo    = 0u;
uint64_t                g_prevDndPedHi    = 0u;
HookSlotState           g_slot[kPtSiteCount]{};
IHookBackend*           g_backend = nullptr;
std::atomic<bool>       g_active{false};
std::atomic<bool>       g_teardownFaulted{false};
std::atomic<bool>       g_shuttingDown{false};
std::atomic<bool>       g_traceHooksArmed{false};
std::atomic<bool>       g_dndHookArmed{false};
std::atomic<uint64_t>   g_h01Hits{0u};
std::atomic<uint64_t>   g_h06Hits{0u};
std::atomic<uint64_t>   g_h13Hits{0u};
std::atomic<uint64_t>   g_dndBlockedCount{0u};
HANDLE                  g_logFile = INVALID_HANDLE_VALUE;
HANDLE                  g_writer  = nullptr;
std::atomic<uint64_t>   g_lines{0u};
uint64_t                g_qpcFreq    = 0u;
uint64_t                g_startQpc   = 0u;
uintptr_t               g_imageBase  = 0u;
uint32_t                g_sitesOk    = 0u;
uint32_t                g_sitesTotal = 0u;
char                    g_shaHex[65] = {0};
std::wstring            g_logDir;
std::wstring            g_windowOutDir;
std::atomic<bool>       g_passiveLogEnabled{false};
std::atomic<bool>       g_windowModeEnabled{false};
std::atomic<bool>       g_windowPaused{false};
std::atomic<bool>       g_autoGrabEnabled{true};
std::atomic<bool>       g_manualGrabRequested{false};
std::atomic<bool>       g_windowCapturing{false};
std::atomic<uint32_t>   g_windowRemSec{0u};
std::atomic<uint32_t>   g_windowSavedCount{0u};
std::mutex              g_uiMutex;
std::string             g_manualReason = "hotkey";
std::string             g_lastSavedFile;
std::string             g_lastError;
std::deque<std::string> g_notifications;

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

uint64_t qpcToElapsedMs(uint64_t nowQpc, uint64_t startRef) noexcept {
    if (g_qpcFreq == 0u || nowQpc <= startRef) return 0u;
    return static_cast<uint64_t>(
        (static_cast<int64_t>(nowQpc) - static_cast<int64_t>(startRef)) * 1000LL /
        static_cast<int64_t>(g_qpcFreq));
}

template <typename T>
bool safeRead(uint64_t addr, T& out) noexcept {
    if (addr == 0u) return false;
    __try {
        out = *reinterpret_cast<const volatile T*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uint64_t qpc() noexcept {
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return static_cast<uint64_t>(c.QuadPart);
}

void pushEvent(const PTEvent& ev) noexcept {
    PTEvent e = ev;
    e.tsc = qpc();
    (void)g_ring.tryPush(e);
}

template <typename FnPtr>
FnPtr loadOrig(HookSlotState& s) noexcept {
    void* const p = std::atomic_ref<void*>(s.rawOrig).load(std::memory_order_acquire);
    return reinterpret_cast<FnPtr>(p);
}

// ---------------------------------------------------------------------------
// Exact-arity Windows x64 C++ detour stubs.
// STANDING RULE: NEVER declare more parameters than the hooked game function!
// Over-declaring parameters lets MSVC /O2 reuse non-existent incoming stack-arg
// slots ([entry_rsp+0x28..]) for locals and overwrite caller saved registers.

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

// H01 state_setter (0x011C4BF0): 4 register args (rcx, edx, r8d, r9d), returns live AL/RAX.
static uint64_t stubSet(void* task, int32_t newState, uint32_t argBool, uint32_t durMs) noexcept {
    void* const ra = _ReturnAddress();
    HookSlotState& s = g_slot[kSlotH01];
    const InFlightGuard guard(s.inFlight);
    g_h01Hits.fetch_add(1u, std::memory_order_relaxed);

    uint32_t oldState = 0u;
    uint32_t dlAfter  = 0u;
    uint8_t  flags1   = 0u;
    const uint64_t t  = reinterpret_cast<uint64_t>(task);
    (void)safeRead<uint32_t>(t + 0x290u, oldState);

    uint64_t ret = 0u;
    if (const auto orig = loadOrig<FnStateSetter>(s)) {
        ret = orig(task, newState, argBool, durMs);
    }

    (void)safeRead<uint32_t>(t + 0x2D4u, dlAfter);
    (void)safeRead<uint8_t>(t + 0x2D1u, flags1);

    PTEvent ev{};
    ev.kind   = PtEvt::Set;
    ev.siteId = 0x01u;
    ev.flags  = 1u;
    ev.a0     = reinterpret_cast<uint64_t>(ra);
    ev.task   = t;
    ev.a1     = static_cast<uint64_t>(static_cast<uint32_t>(newState));
    ev.a2     = static_cast<uint64_t>(argBool);
    ev.a3     = static_cast<uint64_t>(durMs);
    ev.f1     = oldState;
    ev.f2     = dlAfter;
    ev.f3     = flags1;
    pushEvent(ev);
    return ret;
}

// H06 nat_create_handler (0x04C22140): 6 exact args:
// rcx=const EntityRef16*, edx=state, xmm2=dur(float), r9b=flag1, [rsp+0x28]=model, [rsp+0x30]=flag2; returns void.
static void stubCreate(const void* pedRef16, int32_t state, float dur,
                       uint8_t flag1, uint64_t model, uint8_t flag2) noexcept {
    void* const ra = _ReturnAddress();
    HookSlotState& s = g_slot[kSlotH06];
    const InFlightGuard guard(s.inFlight);
    g_h06Hits.fetch_add(1u, std::memory_order_relaxed);

    uint64_t pedLo = 0u;
    uint64_t pedHi = 0u;
    if (pedRef16 != nullptr) {
        const uint64_t addr = reinterpret_cast<uint64_t>(pedRef16);
        (void)safeRead<uint64_t>(addr + 0x00u, pedLo);
        (void)safeRead<uint64_t>(addr + 0x08u, pedHi);
    }

    const uint64_t nowMs = GetTickCount64();
    const DndContextSnapshot   dnd   = g_dndCtx.loadCoherent();
    const DndRingLatchSnapshot latch = g_dndLatch.loadCoherent();
    const bool isPlayer = dnd.playerPedKnown && (pedLo == dnd.playerPedLo) && (pedHi == dnd.playerPedHi);
    const DndVetoReason vetoReason = evaluatePhoneDndVeto(dnd, latch, nowMs, pedLo, pedHi, state);
    const bool vetoed = (vetoReason != DndVetoReason::None);

    if (!vetoed) {
        if (const auto orig = loadOrig<FnCreatePhone>(s)) {
            orig(pedRef16, state, dur, flag1, model, flag2);
        }
    } else {
        if (vetoReason == DndVetoReason::Ring15) {
            // Bounded nonblocking arm tagged with the exact epoch we evaluated against:
            // if a concurrent disable/StoryLock/player-swap already advanced ctx.epoch, this
            // stale epoch cannot match any subsequent evaluation; if contested, fail-open.
            (void)g_dndLatch.tryArm(pedLo, pedHi, nowMs + kDndRingLatchMs, dnd.epoch);
        }
        g_dndBlockedCount.fetch_add(1u, std::memory_order_relaxed);
    }

    PTEvent ev{};
    ev.kind   = PtEvt::Create;
    ev.siteId = 0x06u;
    ev.flags  = static_cast<uint8_t>(1u |
                (isPlayer ? kCreateFlagIsPlayer : 0u) |
                (vetoed ? kCreateFlagVetoed : 0u) |
                (!dnd.playerPedKnown ? kCreateFlagPlayerUnknown : 0u));
    ev.aux    = static_cast<uint32_t>(state);
    ev.a0     = reinterpret_cast<uint64_t>(ra);
    ev.task   = pedLo;
    ev.a1     = pedHi;
    ev.a2     = model;
    ev.a3     = static_cast<uint64_t>(std::bit_cast<uint32_t>(dur));
    ev.f1     = static_cast<uint64_t>(flag1 & 1u);
    ev.f2     = static_cast<uint64_t>(flag2 & 1u);
    ev.f3     = dnd.storyBlocked ? 1u : 0u;
    pushEvent(ev);

    if (vetoed) {
        PTEvent bev{};
        bev.kind   = PtEvt::DndBlock;
        bev.siteId = 0x06u;
        bev.flags  = 1u;
        bev.aux    = static_cast<uint32_t>(state);
        bev.a0     = reinterpret_cast<uint64_t>(ra);
        bev.task   = pedLo;
        bev.a1     = pedHi;
        bev.f1     = g_dndBlockedCount.load(std::memory_order_relaxed);
        bev.f2     = static_cast<uint64_t>(vetoReason);
        pushEvent(bev);
    }
}

// H13 call_outcome_applier (0x014A04D0): 4 register args (rcx, rdx, r8d, r9b), returns live AL/RAX.
static uint64_t stubOutcome(void* task, const void* evtPtr, uint32_t code, uint8_t doAnswer) noexcept {
    void* const ra = _ReturnAddress();
    HookSlotState& s = g_slot[kSlotH13];
    const InFlightGuard guard(s.inFlight);
    g_h13Hits.fetch_add(1u, std::memory_order_relaxed);

    uint32_t evtId = 0u;
    uint32_t fBits = 0u;
    if (evtPtr != nullptr) {
        const uint64_t ep = reinterpret_cast<uint64_t>(evtPtr);
        (void)safeRead<uint32_t>(ep + 0x00u, evtId);
        (void)safeRead<uint32_t>(ep + 0x04u, fBits);
    }

    uint64_t ret = 0u;
    if (const auto orig = loadOrig<FnCallOutcome>(s)) {
        ret = orig(task, evtPtr, code, doAnswer);
    }

    PTEvent ev{};
    ev.kind   = PtEvt::Outcome;
    ev.siteId = 0x0Du;
    ev.flags  = 1u;
    ev.a0     = reinterpret_cast<uint64_t>(ra);
    ev.task   = reinterpret_cast<uint64_t>(task);
    ev.a1     = reinterpret_cast<uint64_t>(evtPtr);
    ev.a2     = static_cast<uint64_t>(code);
    ev.a3     = static_cast<uint64_t>(doAnswer & 1u);
    ev.f1     = evtId;
    ev.f2     = fBits;
    pushEvent(ev);
    return ret;
}

void* stubPtrForSlot(int slotIdx) noexcept {
    switch (slotIdx) {
    case kSlotH01: return reinterpret_cast<void*>(&stubSet);
    case kSlotH06: return reinterpret_cast<void*>(&stubCreate);
    case kSlotH13: return reinterpret_cast<void*>(&stubOutcome);
    default:       return nullptr;
    }
}

// ---------------------------------------------------------------------------
// Writer thread: passive log, rolling -10s..+15s window reports, and crash-surviving tail.

std::string formatEvent(const PTEvent& e, uint64_t elapsedMs) noexcept {
    char buf[640];
    switch (e.kind) {
    case PtEvt::Meta:
        std::snprintf(buf, sizeof(buf), "PHN|META|v=3|sha256=%s|sites=%u/%u|hooks=vise|t=%llu",
                      g_shaHex, g_sitesOk, g_sitesTotal, static_cast<unsigned long long>(elapsedMs));
        break;
    case PtEvt::Create: {
        const float dur = std::bit_cast<float>(static_cast<uint32_t>(e.a3));
        const unsigned isPlayer = ((e.flags & kCreateFlagIsPlayer) != 0u) ? 1u : 0u;
        const unsigned vetoed   = ((e.flags & kCreateFlagVetoed) != 0u) ? 1u : 0u;
        std::snprintf(
            buf, sizeof(buf),
            "PHN|CREATE|ped=%016llx:%016llx|player=%u|state=%d|dur=%.2f|f1=%u|f2=%u|model=%016llx|storyBlk=%u|vetoed=%u|ra=%016llx|t=%llu",
            static_cast<unsigned long long>(e.task), static_cast<unsigned long long>(e.a1), isPlayer,
            static_cast<int>(e.aux), static_cast<double>(dur),
            static_cast<unsigned>(e.f1), static_cast<unsigned>(e.f2),
            static_cast<unsigned long long>(e.a2), static_cast<unsigned>(e.f3), vetoed,
            static_cast<unsigned long long>(e.a0), static_cast<unsigned long long>(elapsedMs));
        break;
    }
    case PtEvt::Set:
        std::snprintf(
            buf, sizeof(buf),
            "PHN|SET|ra=%016llx|task=%016llx|old=%u|new=%d|argbool=%llu|durms=%llu|dl_after=%u|flags1=%02x|t=%llu",
            static_cast<unsigned long long>(e.a0), static_cast<unsigned long long>(e.task),
            static_cast<unsigned>(e.f1), static_cast<int>(static_cast<uint32_t>(e.a1)),
            static_cast<unsigned long long>(e.a2), static_cast<unsigned long long>(e.a3),
            static_cast<unsigned>(e.f2), static_cast<unsigned>(e.f3),
            static_cast<unsigned long long>(elapsedMs));
        break;
    case PtEvt::Outcome: {
        const float fval = std::bit_cast<float>(static_cast<uint32_t>(e.f2));
        std::snprintf(
            buf, sizeof(buf),
            "PHN|OUTCOME|ra=%016llx|task=%016llx|evt_id=%u|f=%.2f|code=%d|answer=%u|t=%llu",
            static_cast<unsigned long long>(e.a0), static_cast<unsigned long long>(e.task),
            static_cast<unsigned>(e.f1), static_cast<double>(fval),
            static_cast<int>(static_cast<uint32_t>(e.a2)), static_cast<unsigned>(e.a3),
            static_cast<unsigned long long>(elapsedMs));
        break;
    }
    case PtEvt::DndBlock:
        std::snprintf(
            buf, sizeof(buf),
            "PHN|DND_BLOCK|ra=%016llx|ped=%016llx:%016llx|state=%d|reason=%s|blockedTotal=%llu|t=%llu",
            static_cast<unsigned long long>(e.a0), static_cast<unsigned long long>(e.task),
            static_cast<unsigned long long>(e.a1), static_cast<int>(e.aux),
            dndVetoReasonName(static_cast<DndVetoReason>(e.f2)),
            static_cast<unsigned long long>(e.f1), static_cast<unsigned long long>(elapsedMs));
        break;
    default:
        buf[0] = '\0';
        break;
    }
    return std::string(buf);
}

bool writeLine(const std::string& line, bool flush) noexcept {
    if (g_logFile == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0u;
    const BOOL ok = WriteFile(g_logFile, line.data(), static_cast<DWORD>(line.size()), &wrote, nullptr);
    if (!ok || wrote != line.size()) return false;
    if (flush) (void)FlushFileBuffers(g_logFile);
    return true;
}

bool ensureDir(const std::wstring& dir) noexcept {
    if (dir.empty()) return false;
    const DWORD attr = GetFileAttributesW(dir.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) return true;
    return CreateDirectoryW(dir.c_str(), nullptr) != 0;
}

PhoneWindowDiagCounters readDiagCounters() noexcept {
    PhoneWindowDiagCounters d{};
    d.h01Hits    = g_h01Hits.load(std::memory_order_relaxed);
    d.h06Hits    = g_h06Hits.load(std::memory_order_relaxed);
    d.h13Hits    = g_h13Hits.load(std::memory_order_relaxed);
    d.dndBlocked = g_dndBlockedCount.load(std::memory_order_relaxed);
    return d;
}

void writeTailSnapshotToDisk(const std::deque<std::string>& tailLines, uint64_t elapsedMs) {
    std::wstring outDirCopy;
    {
        std::lock_guard<std::mutex> lk(g_uiMutex);
        outDirCopy = !g_windowOutDir.empty() ? g_windowOutDir : g_logDir;
    }
    if (outDirCopy.empty() || !ensureDir(outDirCopy)) return;

    std::wstring base = outDirCopy;
    if (!base.empty() && base.back() != L'\\' && base.back() != L'/') base.push_back(L'\\');
    const std::wstring finalPath = base + L"KuroPhoneTail.txt";
    const std::wstring tmpPath   = base + L"KuroPhoneTail.txt.tmp";

    const std::string body = formatPhoneTailSnapshot(
        tailLines, g_shaHex, g_sitesOk, g_sitesTotal, elapsedMs, g_ring.droppedCount(), readDiagCounters());

    HANDLE h = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wrote = 0u;
    const BOOL ok = WriteFile(h, body.data(), static_cast<DWORD>(body.size()), &wrote, nullptr);
    if (ok) (void)FlushFileBuffers(h);
    (void)CloseHandle(h);
    if (ok && wrote == body.size()) {
        (void)MoveFileExW(tmpPath.c_str(), finalPath.c_str(),
                          MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    } else {
        (void)DeleteFileW(tmpPath.c_str());
    }
}

void writeWindowReportToDisk(const PhoneWindowReport& rep, uint64_t ringDropped) {
    std::wstring outDirCopy;
    {
        std::lock_guard<std::mutex> lk(g_uiMutex);
        outDirCopy = g_windowOutDir;
    }
    if (outDirCopy.empty() || !ensureDir(outDirCopy)) {
        pushNotification("Phone trace save failed: output folder unavailable");
        return;
    }
    SYSTEMTIME st{};
    GetLocalTime(&st);
    const char* prefix = rep.isAuto ? "KuroPhoneAuto" : "KuroPhoneTrace";
    char nameUtf8[128]{};
    std::snprintf(nameUtf8, sizeof(nameUtf8), "%s_%04u%02u%02u_%02u%02u%02u_%03u.txt",
                  prefix, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    std::wstring path = outDirCopy;
    if (!path.empty() && path.back() != L'\\' && path.back() != L'/') path.push_back(L'\\');
    path.append(nameUtf8, nameUtf8 + std::strlen(nameUtf8));

    const std::string body = formatPhoneWindowReport(rep, g_shaHex, g_sitesOk, g_sitesTotal,
                                                     ringDropped, readDiagCounters());
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        pushNotification(std::string("Phone trace save failed: ") + nameUtf8);
        return;
    }
    DWORD wrote = 0u;
    const BOOL ok = WriteFile(h, body.data(), static_cast<DWORD>(body.size()), &wrote, nullptr);
    if (ok) (void)FlushFileBuffers(h);
    (void)CloseHandle(h);
    if (!ok || wrote != body.size()) {
        pushNotification(std::string("Phone trace write error: ") + nameUtf8);
        return;
    }
    g_windowSavedCount.fetch_add(1u, std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(g_uiMutex);
        g_lastSavedFile = nameUtf8;
    }
    pushNotification(std::string("Saved ") + nameUtf8);
}

DWORD WINAPI writerThread(LPVOID) noexcept {
    const bool passiveLog = g_passiveLogEnabled.load(std::memory_order_acquire);

    if (passiveLog) {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        wchar_t fname[96]{};
        swprintf(fname, 96u, L"\\phone_trace_%04u%02u%02u_%02u%02u%02u.log",
                 st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
        std::wstring path = g_logDir;
        if (!path.empty() && path.back() == L'\\') path.pop_back();
        path += fname;
        g_logFile = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        char line[192];
        std::snprintf(line, sizeof(line), "PHN|META|v=3|sha256=%s|sites=%u/%u|hooks=vise|t=0",
                      g_shaHex, g_sitesOk, g_sitesTotal);
        std::string s = line;
        s.push_back('\n');
        (void)writeLine(s, true);
    }

    PhoneRollingWindow      rolling;
    std::deque<std::string> tailLines;
    bool                    tailDirty       = false;
    uint64_t                lastTailFlushMs = 0u;
    const uint64_t          startRef        = g_startQpc;

    auto processEvent = [&](const PTEvent& e) {
        const uint64_t elapsed = qpcToElapsedMs(e.tsc, startRef);
        std::string line = formatEvent(e, elapsed);
        if (line.empty()) return;

        if (tailLines.size() >= kPhoneTailMaxLines) tailLines.pop_front();
        tailLines.push_back(line);
        tailDirty = true;

        if (passiveLog) {
            std::string withNl = line;
            withNl.push_back('\n');
            (void)writeLine(withNl, (e.flags & 1u) != 0u);
            g_lines.fetch_add(1u, std::memory_order_relaxed);
        }
        if (e.kind == PtEvt::DndBlock) {
            pushNotification("DnD blocked phone call (state=" + std::to_string(static_cast<int>(e.aux)) + ")");
        }
        const bool windowActive =
            g_windowModeEnabled.load(std::memory_order_acquire) &&
            !g_windowPaused.load(std::memory_order_acquire);
        if (windowActive) {
            std::string autoReason;
            const char* extendReason = phoneSessionExtendReason(e);
            const bool autoStarted = rolling.pushEvent(
                elapsed,
                std::move(line),
                classifyPhoneAutoTrigger(e),
                g_autoGrabEnabled.load(std::memory_order_relaxed),
                &autoReason,
                extendReason != nullptr,
                extendReason);
            if (autoStarted) {
                pushNotification("Phone auto-grab (" + autoReason + ") +15s...");
            }
        }
    };

    for (;;) {
        bool hadWork = false;
        const uint64_t nowElapsed = qpcToElapsedMs(qpc(), startRef);
        const bool windowActive =
            g_windowModeEnabled.load(std::memory_order_acquire) &&
            !g_windowPaused.load(std::memory_order_acquire);

        if (!windowActive) {
            if (rolling.capturing() || rolling.preBufferSize() > 0u) {
                rolling.reset();
            }
            (void)g_manualGrabRequested.exchange(false, std::memory_order_acq_rel);
            g_windowCapturing.store(false, std::memory_order_relaxed);
            g_windowRemSec.store(0u, std::memory_order_relaxed);
        } else if (g_manualGrabRequested.exchange(false, std::memory_order_acq_rel)) {
            std::string reason;
            {
                std::lock_guard<std::mutex> lk(g_uiMutex);
                reason = g_manualReason;
            }
            const bool started = rolling.triggerManual(nowElapsed, reason);
            pushNotification(started ? "Phone trace grabbing (-10s..+15s)..."
                                     : "Phone trace mark added (capture active)");
            hadWork = true;
        }

        PTEvent e{};
        while (g_ring.tryPop(e)) {
            processEvent(e);
            hadWork = true;
        }

        const uint64_t afterElapsed = qpcToElapsedMs(qpc(), startRef);
        if (tailDirty && (afterElapsed >= lastTailFlushMs + kPhoneTailFlushIntervalMs)) {
            writeTailSnapshotToDisk(tailLines, afterElapsed);
            tailDirty       = false;
            lastTailFlushMs = afterElapsed;
            hadWork         = true;
        }

        if (g_windowModeEnabled.load(std::memory_order_acquire) &&
            !g_windowPaused.load(std::memory_order_acquire)) {
            PhoneWindowReport readyRep{};
            if (rolling.pollReady(afterElapsed, readyRep, /*forceFlush=*/false)) {
                writeWindowReportToDisk(readyRep, g_ring.droppedCount());
                hadWork = true;
            }
            g_windowCapturing.store(rolling.capturing(), std::memory_order_relaxed);
            g_windowRemSec.store(rolling.remainingSec(afterElapsed), std::memory_order_relaxed);
        }

        if (g_shuttingDown.load(std::memory_order_acquire)) break;
        if (!hadWork) Sleep(2u);
    }

    // Final drain + flush active rolling window + final tail snapshot + passive footer.
    for (;;) {
        PTEvent e{};
        if (!g_ring.tryPop(e)) break;
        processEvent(e);
    }
    const uint64_t endElapsed = qpcToElapsedMs(qpc(), startRef);
    if (tailDirty && !tailLines.empty()) {
        writeTailSnapshotToDisk(tailLines, endElapsed);
    }
    if (g_windowModeEnabled.load(std::memory_order_acquire)) {
        PhoneWindowReport readyRep{};
        if (rolling.pollReady(endElapsed, readyRep, /*forceFlush=*/true)) {
            writeWindowReportToDisk(readyRep, g_ring.droppedCount());
        }
        g_windowCapturing.store(false, std::memory_order_relaxed);
        g_windowRemSec.store(0u, std::memory_order_relaxed);
    }
    if (passiveLog) {
        char foot[160];
        std::snprintf(foot, sizeof(foot), "PHN|FOOT|lines=%llu|droppedEvents=%llu|drainIncomplete=0",
                      static_cast<unsigned long long>(g_lines.load()),
                      static_cast<unsigned long long>(g_ring.takeDroppedCount()));
        std::string f = foot;
        f.push_back('\n');
        (void)writeLine(f, true);
    }
    if (g_logFile != INVALID_HANDLE_VALUE) {
        (void)FlushFileBuffers(g_logFile);
        (void)CloseHandle(g_logFile);
        g_logFile = INVALID_HANDLE_VALUE;
    }
    return 0u;
}

uint32_t unregisterAllInstalledHooks(IHookBackend* backend) noexcept {
    uint32_t failures = 0u;
    for (uint8_t i = 0u; i < kPtSiteCount; ++i) {
        HookSlotState& s = g_slot[i];
        if (!s.installed) continue;
        if (!backend) {
            ++failures;
            continue;
        }
        const vise_status_t st = backend->unregisterHook(s.handle);
        if (st == VISE_OK) {
            s.installed = false;
            s.handle    = {0u, 0u};
        } else {
            ++failures;
        }
    }
    return failures;
}

uint32_t drainInFlight(uint32_t timeoutMs) noexcept {
    const uint64_t deadline = GetTickCount64() + timeoutMs;
    for (;;) {
        uint32_t active = 0u;
        for (uint8_t i = 0u; i < kPtSiteCount; ++i) {
            active += g_slot[i].inFlight.load(std::memory_order_acquire);
        }
        if (active == 0u) return 0u;
        if (GetTickCount64() >= deadline) return active;
        Sleep(1u);
    }
}

}  // namespace

const char* dndVetoReasonName(DndVetoReason reason) noexcept {
    switch (reason) {
    case DndVetoReason::Ring15:             return "ring15";
    case DndVetoReason::CompanionPoseLatch: return "pose_latch";
    default:                                return "none";
    }
}

bool isPhoneCallState(int32_t state) noexcept {
    return state == 15 || state == 4 || state == 6 || state == 21;
}

bool isPhoneCompanionPoseState(int32_t state) noexcept {
    return state == 4 || state == 6 || state == 21;
}

DndVetoReason evaluatePhoneDndVeto(const DndContextSnapshot& ctx,
                                   const DndRingLatchSnapshot& latch,
                                   uint64_t nowMs,
                                   uint64_t targetPedLo,
                                   uint64_t targetPedHi,
                                   int32_t state) noexcept {
    // Fail-open on disabled DnD, active/unknown Story Lock, unknown player, zero epoch, or stale tick snapshot.
    if (!ctx.dndEnabled || ctx.storyBlocked || !ctx.playerPedKnown || ctx.epoch == 0u) {
        return DndVetoReason::None;
    }
    if (ctx.sampleMs == 0u || nowMs < ctx.sampleMs || (nowMs - ctx.sampleMs) > kDndContextFreshMs) {
        return DndVetoReason::None;
    }
    if (targetPedLo != ctx.playerPedLo || targetPedHi != ctx.playerPedHi) return DndVetoReason::None;

    if (state == 15) return DndVetoReason::Ring15;

    // Companion answer/forced-pickup poses (4/6/21) are ONLY vetoed inside a live per-player,
    // exact-epoch post-ring-veto latch so player-initiated calls and normal phone/app use pass
    // untouched and a veto racing a disable/StoryLock/player-swap cannot resurrect an old latch.
    if (isPhoneCompanionPoseState(state) &&
        latch.epoch == ctx.epoch &&
        latch.untilMs != 0u && nowMs <= latch.untilMs &&
        latch.playerPedLo == targetPedLo && latch.playerPedHi == targetPedHi) {
        return DndVetoReason::CompanionPoseLatch;
    }
    return DndVetoReason::None;
}

bool shouldVetoPhoneCreate(bool dndEnabled,
                           bool storyBlocked,
                           bool playerPedKnown,
                           uint64_t playerPedLo,
                           uint64_t playerPedHi,
                           uint64_t targetPedLo,
                           uint64_t targetPedHi,
                           int32_t state) noexcept {
    DndContextSnapshot ctx{};
    ctx.dndEnabled     = dndEnabled;
    ctx.storyBlocked   = storyBlocked;
    ctx.playerPedKnown = playerPedKnown;
    ctx.playerPedLo    = playerPedLo;
    ctx.playerPedHi    = playerPedHi;
    ctx.sampleMs       = 1000u;
    ctx.epoch          = 1u;
    const DndRingLatchSnapshot noLatch{};
    return evaluatePhoneDndVeto(ctx, noLatch, 1000u, targetPedLo, targetPedHi, state) !=
           DndVetoReason::None;
}

bool matchesPhoneTraceTargetPe(const mm::TargetImageMatch& target) noexcept {
    return target.coreMatched &&
           target.imageBase != 0u &&
           target.coffStamp == mm::kExpectedCoffStamp &&
           target.sizeOfImage == mm::kExpectedPeImageSize;
}

TraceBootstrapResult bootstrapPhoneTrace(const std::wstring& moduleDir,
                                         const mm::TargetImageMatch& target,
                                         IHookBackend& backend,
                                         const PhoneTraceOptions& opts) {
    TraceBootstrapResult res{};
    if (g_teardownFaulted.load(std::memory_order_acquire)) {
        res.attempted = true;
        res.error     = "previous teardown left hooks pinned; restart required";
        return res;
    }
    if (g_active.exchange(true, std::memory_order_acq_rel)) {
        res.attempted = true;
        res.error     = "already active";
        return res;
    }

    // 1. Explicit opt-in activation gate.
    // DevMode alone NEVER arms PhoneTrace hooks, and when allowPassiveIni is false
    // (DevMode = false in the main plugin) KuroMDRenu-PhoneTrace.ini is not even read.
    const Config cfg        = opts.allowPassiveIni ? loadConfigFile(moduleDir) : Config{};
    const bool   wantPassive = opts.allowPassiveIni && cfg.enabled;
    const bool   wantTrace   = wantPassive || opts.enableTraceHooks;
    const bool   wantDndOnly = !wantTrace && opts.enableDndHookOnly;
    const bool   wantWindow  = wantTrace && opts.enableWindowedGrab;

    if (!wantTrace && !wantDndOnly) {
        g_active.store(false, std::memory_order_release);
        res.attempted = false;
        return res;
    }
    res.attempted = true;

    // Reset per-session state cleanly before verification.
    g_shuttingDown.store(false, std::memory_order_release);
    g_traceHooksArmed.store(false, std::memory_order_release);
    g_dndHookArmed.store(false, std::memory_order_release);
    g_ring.reset();
    g_dndCtx.reset();
    g_dndLatch.resetDormant();
    ++g_dndEpoch;
    if (g_dndEpoch == 0u) g_dndEpoch = 1u;
    g_prevDndEligible = false;
    g_prevDndPedLo    = 0u;
    g_prevDndPedHi    = 0u;
    g_h01Hits.store(0u, std::memory_order_relaxed);
    g_h06Hits.store(0u, std::memory_order_relaxed);
    g_h13Hits.store(0u, std::memory_order_relaxed);
    g_dndBlockedCount.store(0u, std::memory_order_relaxed);
    g_lines.store(0u, std::memory_order_relaxed);
    g_sitesOk    = 0u;
    g_sitesTotal = 0u;
    g_windowCapturing.store(false, std::memory_order_relaxed);
    g_windowRemSec.store(0u, std::memory_order_relaxed);
    g_windowSavedCount.store(0u, std::memory_order_relaxed);
    g_manualGrabRequested.store(false, std::memory_order_relaxed);
    g_windowPaused.store(false, std::memory_order_release);
    g_passiveLogEnabled.store(wantPassive, std::memory_order_release);
    g_windowModeEnabled.store(wantWindow, std::memory_order_release);
    g_autoGrabEnabled.store(opts.autoGrab, std::memory_order_release);
    for (uint8_t i = 0u; i < kPtSiteCount; ++i) {
        g_slot[i].installed = false;
        g_slot[i].handle    = {0u, 0u};
        g_slot[i].inFlight.store(0u, std::memory_order_relaxed);
        std::atomic_ref<void*>(g_slot[i].rawOrig).store(nullptr, std::memory_order_release);
    }
    {
        std::lock_guard<std::mutex> lk(g_uiMutex);
        g_lastSavedFile.clear();
        g_lastError.clear();
        g_notifications.clear();
        g_windowOutDir.clear();
    }

    auto failBoot = [&](std::string msg) -> TraceBootstrapResult {
        {
            std::lock_guard<std::mutex> lk(g_uiMutex);
            g_lastError = msg;
        }
        res.error = std::move(msg);
        g_backend = nullptr;
        g_active.store(false, std::memory_order_release);
        return res;
    };

    // 2. Host capability gate: PhoneTrace V3 uses host-managed VISE register_hook ONLY.
    if (!backend.hasHooks()) {
        return failBoot("VISE host lacks 'hooks' capability (requires VISE 0.5.2+ / ABI 1.6+)");
    }

    // 3. Target PE identity gate (independent of host wrapper EXE SHA-256).
    if (!matchesPhoneTraceTargetPe(target)) {
        return failBoot("target PE identity or core gate not matched");
    }
    g_imageBase = target.imageBase;

    // 3b. Informational backing-file SHA-256 for PHN|META provenance only.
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
                Sha256 sh;
                sh.init();
                uint8_t buf[1u << 16u];
                DWORD got = 0u;
                while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got) sh.update(buf, got);
                CloseHandle(h);
                uint8_t dig[kSha256DigestSize];
                sh.finish(dig);
                sha256Hex(dig, g_shaHex);
            }
        }
    }

    // 4. Verify in-memory 20-byte anchors for every requested site up front (all-or-nothing).
    auto siteRequested = [&](const PtSite& site) noexcept -> bool {
        return wantTrace || site.requiredForDndOnly;
    };
    for (uint8_t i = 0u; i < kPtSiteCount; ++i) {
        const PtSite& site = kPtSites[i];
        if (!siteRequested(site)) continue;
        const std::span<const uint8_t> expected(site.bytes, 20u);
        if (!cf::verifyMappedAnchor(target.imageBase, target.sizeOfImage, site.rva, expected)) {
            return failBoot(std::string("site anchor mismatch at ") + site.name + " (fail closed)");
        }
    }

    // 5. Clock + output directories.
    LARGE_INTEGER freq{};
    (void)QueryPerformanceFrequency(&freq);
    g_qpcFreq  = static_cast<uint64_t>(freq.QuadPart);
    g_startQpc = qpc();
    if (wantPassive) {
        if (cfg.logDir.empty()) {
            g_logDir = moduleDir;
        } else {
            g_logDir.assign(cfg.logDir.begin(), cfg.logDir.end());
        }
        if (!ensureDir(g_logDir)) {
            return failBoot("log dir not creatable");
        }
    } else {
        g_logDir = opts.windowOutDir.empty() ? moduleDir : opts.windowOutDir;
    }
    if (wantWindow || wantDndOnly) {
        const std::wstring outDir = opts.windowOutDir.empty() ? moduleDir : opts.windowOutDir;
        if (!ensureDir(outDir)) {
            return failBoot("window output dir not creatable");
        }
        std::lock_guard<std::mutex> lk(g_uiMutex);
        g_windowOutDir = outDir;
    }

    // 6. Register host-managed VISE hooks all-or-nothing.
    g_backend = &backend;
    for (uint8_t i = 0u; i < kPtSiteCount; ++i) {
        const PtSite& site = kPtSites[i];
        if (!siteRequested(site)) continue;
        ++g_sitesTotal;
        void* const stub = stubPtrForSlot(static_cast<int>(i));
        if (!stub) {
            (void)unregisterAllInstalledHooks(&backend);
            return failBoot(std::string("no stub for site ") + site.name);
        }
        HookSlotState& s = g_slot[i];
        vise_hook_desc_v1 desc{};
        desc.size         = sizeof(desc);
        desc.flags        = 0u;
        desc.target_rva   = site.rva;
        desc.detour       = stub;
        desc.original     = &s.rawOrig;  // written by VISE before hook goes live
        desc.expected     = site.bytes;
        desc.expected_len = 20u;
        desc.reserved     = 0u;

        vise_handle_t handle{0u, 0u};
        const vise_status_t st = backend.registerHook(desc, &handle);
        if (st != VISE_OK || handle.id == 0u ||
            std::atomic_ref<void*>(s.rawOrig).load(std::memory_order_acquire) == nullptr) {
            if (st == VISE_OK && handle.id != 0u) {
                (void)backend.unregisterHook(handle);
            }
            const uint32_t rbFail = unregisterAllInstalledHooks(&backend);
            if (rbFail > 0u) g_teardownFaulted.store(true, std::memory_order_release);
            return failBoot(std::string("register_hook ") + site.name + " failed: " + viseStatusName(st));
        }
        s.handle    = handle;
        s.installed = true;
        ++g_sitesOk;
    }

    // 7. Start single off-game-thread writer.
    g_writer = CreateThread(nullptr, 0u, &writerThread, nullptr, 0u, nullptr);
    if (!g_writer) {
        const uint32_t rbFail = unregisterAllInstalledHooks(&backend);
        if (rbFail > 0u) g_teardownFaulted.store(true, std::memory_order_release);
        g_sitesOk    = 0u;
        g_sitesTotal = 0u;
        return failBoot("writer thread start failed");
    }

    g_traceHooksArmed.store(wantTrace, std::memory_order_release);
    g_dndHookArmed.store(true, std::memory_order_release);  // H06 is armed in both trace and DnD-only modes

    res.ok              = true;
    res.traceHooksArmed = wantTrace;
    res.dndHookArmed    = true;
    res.sitesOk         = g_sitesOk;
    res.sitesTotal      = g_sitesTotal;
    return res;
}

bool requestPhoneTraceManualGrab(const char* reason) noexcept {
    if (!g_active.load(std::memory_order_acquire) ||
        !g_traceHooksArmed.load(std::memory_order_acquire) ||
        !g_windowModeEnabled.load(std::memory_order_acquire) ||
        g_windowPaused.load(std::memory_order_acquire)) {
        return false;
    }
    {
        std::lock_guard<std::mutex> lk(g_uiMutex);
        g_manualReason = (reason && reason[0] != '\0') ? reason : "hotkey";
    }
    g_manualGrabRequested.store(true, std::memory_order_release);
    return true;
}

void setPhoneTraceAutoGrab(bool enabled) noexcept {
    g_autoGrabEnabled.store(enabled, std::memory_order_release);
}

void setPhoneTraceWindowPaused(bool paused) noexcept {
    g_windowPaused.store(paused, std::memory_order_release);
}

void updatePhoneDndContext(bool dndEnabled,
                           bool storyBlocked,
                           bool playerPedKnown,
                           uint64_t playerPedLo,
                           uint64_t playerPedHi,
                           uint64_t sampleMs) noexcept {
    const uint64_t ts       = (sampleMs != 0u) ? sampleMs : GetTickCount64();
    const bool     eligible = dndEnabled && !storyBlocked && playerPedKnown;
    const bool     pedChanged =
        eligible && g_prevDndEligible &&
        (playerPedLo != g_prevDndPedLo || playerPedHi != g_prevDndPedHi);
    if (!eligible || !g_prevDndEligible || pedChanged) {
        ++g_dndEpoch;
        if (g_dndEpoch == 0u) g_dndEpoch = 1u;
    }
    g_prevDndEligible = eligible;
    g_prevDndPedLo    = eligible ? playerPedLo : 0u;
    g_prevDndPedHi    = eligible ? playerPedHi : 0u;

    DndContextSnapshot snap{};
    snap.dndEnabled     = dndEnabled;
    snap.storyBlocked   = storyBlocked;
    snap.playerPedKnown = playerPedKnown;
    snap.playerPedLo    = playerPedLo;
    snap.playerPedHi    = playerPedHi;
    snap.sampleMs       = ts;
    snap.epoch          = eligible ? g_dndEpoch : 0u;
    g_dndCtx.store(snap);
}

PhoneTraceStatus queryPhoneTraceStatus() {
    PhoneTraceStatus st{};
    st.active          = g_active.load(std::memory_order_acquire);
    st.traceHooksArmed = g_traceHooksArmed.load(std::memory_order_acquire);
    st.dndHookArmed    = g_dndHookArmed.load(std::memory_order_acquire);
    st.passiveEnabled  = g_passiveLogEnabled.load(std::memory_order_acquire);
    st.windowEnabled   = g_windowModeEnabled.load(std::memory_order_acquire);
    st.windowPaused    = g_windowPaused.load(std::memory_order_acquire);
    st.autoGrab        = g_autoGrabEnabled.load(std::memory_order_relaxed);
    st.capturing       = g_windowCapturing.load(std::memory_order_relaxed);
    st.dndEnabled      = g_dndCtx.dndEnabledRelaxed();
    st.remainingSec    = g_windowRemSec.load(std::memory_order_relaxed);
    st.sitesOk         = g_sitesOk;
    st.sitesTotal      = g_sitesTotal;
    st.totalSaved      = g_windowSavedCount.load(std::memory_order_relaxed);
    st.dndBlockedCount = g_dndBlockedCount.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(g_uiMutex);
        st.lastSavedFile = g_lastSavedFile;
        st.lastError     = g_lastError;
    }
    return st;
}

bool takePhoneTraceNotification(std::string& messageOut) {
    std::lock_guard<std::mutex> lk(g_uiMutex);
    if (g_notifications.empty()) {
        messageOut.clear();
        return false;
    }
    messageOut = std::move(g_notifications.front());
    g_notifications.pop_front();
    return true;
}

ShutdownReport shutdownPhoneTrace() {
    ShutdownReport rep{};
    if (!g_active.load(std::memory_order_acquire)) return rep;
    rep.attempted = true;

    g_dndCtx.reset();
    ++g_dndEpoch;
    if (g_dndEpoch == 0u) g_dndEpoch = 1u;
    g_prevDndEligible = false;
    g_prevDndPedLo    = 0u;
    g_prevDndPedHi    = 0u;

    // 1. Unregister all host-managed VISE hooks first so no new callbacks can enter.
    rep.unregisterFailures = unregisterAllInstalledHooks(g_backend);
    rep.allUnregistered    = (rep.unregisterFailures == 0u);

    // 2. Drain all in-flight callbacks (each InFlightGuard stays held through pushEvent()).
    rep.remainingInFlight = drainInFlight(500u);
    rep.drained           = (rep.remainingInFlight == 0u);

    // 3. Only AFTER hooks are unregistered and in-flight callbacks drained, signal writer stop
    //    and join so final events pushed by draining callbacks are guaranteed to flush cleanly.
    g_shuttingDown.store(true, std::memory_order_release);
    if (g_writer) {
        const DWORD waitRes = WaitForSingleObject(g_writer, 5000u);
        rep.writerJoined    = (waitRes == WAIT_OBJECT_0);
        if (rep.writerJoined) {
            (void)CloseHandle(g_writer);
            g_writer = nullptr;
        }
    }

    if (!rep.allUnregistered || !rep.drained || !rep.writerJoined) {
        g_teardownFaulted.store(true, std::memory_order_release);
        char errBuf[192];
        std::snprintf(errBuf, sizeof(errBuf),
                      "incomplete teardown (unregFail=%u, inFlight=%u, writerJoined=%u)",
                      rep.unregisterFailures, rep.remainingInFlight, rep.writerJoined ? 1u : 0u);
        rep.error = errBuf;
        {
            std::lock_guard<std::mutex> lk(g_uiMutex);
            g_lastError = rep.error;
        }
        // Keep rawOrig pointers intact so any residual in-flight call can still complete safely.
        g_windowPaused.store(true, std::memory_order_release);
        g_windowModeEnabled.store(false, std::memory_order_release);
        return rep;
    }

    for (uint8_t i = 0u; i < kPtSiteCount; ++i) {
        std::atomic_ref<void*>(g_slot[i].rawOrig).store(nullptr, std::memory_order_release);
    }
    g_dndLatch.resetDormant();
    g_backend    = nullptr;
    g_sitesOk    = 0u;
    g_sitesTotal = 0u;
    g_traceHooksArmed.store(false, std::memory_order_release);
    g_dndHookArmed.store(false, std::memory_order_release);
    g_passiveLogEnabled.store(false, std::memory_order_release);
    g_windowModeEnabled.store(false, std::memory_order_release);
    g_windowPaused.store(false, std::memory_order_release);
    g_windowCapturing.store(false, std::memory_order_relaxed);
    g_windowRemSec.store(0u, std::memory_order_relaxed);
    g_active.store(false, std::memory_order_release);
    return rep;
}

namespace testing {

void* getStubH01Ptr() noexcept { return reinterpret_cast<void*>(&stubSet); }
void* getStubH06Ptr() noexcept { return reinterpret_cast<void*>(&stubCreate); }
void* getStubH13Ptr() noexcept { return reinterpret_cast<void*>(&stubOutcome); }

bool bindSyntheticOriginals(FnStateSetter origH01,
                            FnCreatePhone origH06,
                            FnCallOutcome origH13) noexcept {
    if (g_active.load(std::memory_order_acquire)) return false;
    g_ring.reset();
    g_dndCtx.reset();
    g_dndLatch.resetDormant();
    ++g_dndEpoch;
    if (g_dndEpoch == 0u) g_dndEpoch = 1u;
    g_prevDndEligible = false;
    g_prevDndPedLo    = 0u;
    g_prevDndPedHi    = 0u;
    g_h01Hits.store(0u, std::memory_order_relaxed);
    g_h06Hits.store(0u, std::memory_order_relaxed);
    g_h13Hits.store(0u, std::memory_order_relaxed);
    g_dndBlockedCount.store(0u, std::memory_order_relaxed);
    std::atomic_ref<void*>(g_slot[kSlotH01].rawOrig).store(reinterpret_cast<void*>(origH01), std::memory_order_release);
    std::atomic_ref<void*>(g_slot[kSlotH06].rawOrig).store(reinterpret_cast<void*>(origH06), std::memory_order_release);
    std::atomic_ref<void*>(g_slot[kSlotH13].rawOrig).store(reinterpret_cast<void*>(origH13), std::memory_order_release);
    return true;
}

void unbindSyntheticOriginals() noexcept {
    if (g_active.load(std::memory_order_acquire)) return;
    g_dndCtx.reset();
    g_dndLatch.resetDormant();
    ++g_dndEpoch;
    if (g_dndEpoch == 0u) g_dndEpoch = 1u;
    g_prevDndEligible = false;
    g_prevDndPedLo    = 0u;
    g_prevDndPedHi    = 0u;
    for (uint8_t i = 0u; i < kPtSiteCount; ++i) {
        std::atomic_ref<void*>(g_slot[i].rawOrig).store(nullptr, std::memory_order_release);
    }
    g_ring.reset();
}

bool popCapturedEventForTest(PTEvent& out) noexcept {
    return g_ring.tryPop(out);
}

}  // namespace testing

}  // namespace pt
