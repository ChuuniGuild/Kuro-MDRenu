// pt_rolling.h -- Pure -10s..+15s rolling pre-roll / post-roll window, atomic coherent DnD
// context snapshot, crash-surviving tail formatter, and no-rehook reload planner for PhoneTrace V3.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "pt_ring.h"

namespace pt {

// Lock-free, allocation-free, fixed-size direct-mapped per-key deduplication table.
template <std::size_t Buckets = 256u>
class AtomicKeyedDedupe {
    static_assert(Buckets >= 2u && ((Buckets & (Buckets - 1u)) == 0u),
                  "Buckets must be a power of two >= 2");

public:
    static constexpr std::size_t kMask = Buckets - 1u;

    void reset() noexcept {
        for (auto& s : slots_) s.store(0u, std::memory_order_relaxed);
    }

    bool shouldEmit(uint64_t key, uint64_t valHash) noexcept {
        const uint64_t kh = mix64(key);
        const std::size_t idx = static_cast<std::size_t>(kh & kMask);
        uint64_t sig = mix64(kh ^ (valHash * 0x9E3779B97F4A7C15ull));
        if (sig == 0u) sig = 1u;
        return slots_[idx].exchange(sig, std::memory_order_acq_rel) != sig;
    }

    static constexpr uint64_t mix64(uint64_t x) noexcept {
        x ^= x >> 30u;
        x *= 0xBF58476D1CE4E5B9ull;
        x ^= x >> 27u;
        x *= 0x94D049BB133111EBull;
        x ^= x >> 31u;
        return x;
    }

private:
    std::array<std::atomic<uint64_t>, Buckets> slots_{};
};

// Coherent single-writer / multi-reader lock-free DnD context snapshot.
// Uses a seqlock with bounded retries and fails closed (dndEnabled=false, storyBlocked=true,
// playerPedKnown=false, sampleMs=0) if a concurrent write is in flight, preventing torn reads
// across (dndEnabled, storyBlocked, playerPedKnown, playerPedLo, playerPedHi, sampleMs).
inline constexpr uint64_t kDndContextFreshMs = 500u;    // fail-open if tick snapshot is stale (>500 ms)
inline constexpr uint64_t kDndRingLatchMs    = 10000u;  // 10 s post-ring-veto companion pose latch (4/6/21)

struct DndContextSnapshot {
    bool     dndEnabled     = false;
    bool     storyBlocked   = true;
    bool     playerPedKnown = false;
    uint64_t playerPedLo    = 0u;
    uint64_t playerPedHi    = 0u;
    uint64_t sampleMs       = 0u;
    uint64_t epoch          = 0u;  // monotonic eligibility generation; changes on disable/StoryLock/player-swap
};

class AtomicDndContext {
public:
    void reset() noexcept {
        store(DndContextSnapshot{});
    }

    // Single-writer update (called from script tick or shutdown).
    void store(const DndContextSnapshot& snap) noexcept {
        const uint32_t s = seq_.load(std::memory_order_relaxed);
        seq_.store(s + 1u, std::memory_order_release);  // odd = write in progress
        std::atomic_thread_fence(std::memory_order_seq_cst);
        dndEnabled_.store(snap.dndEnabled, std::memory_order_relaxed);
        storyBlocked_.store(snap.storyBlocked, std::memory_order_relaxed);
        playerPedKnown_.store(snap.playerPedKnown, std::memory_order_relaxed);
        playerPedLo_.store(snap.playerPedLo, std::memory_order_relaxed);
        playerPedHi_.store(snap.playerPedHi, std::memory_order_relaxed);
        sampleMs_.store(snap.sampleMs, std::memory_order_relaxed);
        epoch_.store(snap.epoch, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        seq_.store(s + 2u, std::memory_order_release);  // even = coherent
    }

    // Lock-free reader (safe inside H06 detour on any game thread). Fails closed on contention.
    [[nodiscard]] DndContextSnapshot loadCoherent() const noexcept {
        for (int attempt = 0; attempt < 4; ++attempt) {
            const uint32_t s1 = seq_.load(std::memory_order_acquire);
            if ((s1 & 1u) != 0u) continue;
            DndContextSnapshot out{};
            out.dndEnabled     = dndEnabled_.load(std::memory_order_relaxed);
            out.storyBlocked   = storyBlocked_.load(std::memory_order_relaxed);
            out.playerPedKnown = playerPedKnown_.load(std::memory_order_relaxed);
            out.playerPedLo    = playerPedLo_.load(std::memory_order_relaxed);
            out.playerPedHi    = playerPedHi_.load(std::memory_order_relaxed);
            out.sampleMs       = sampleMs_.load(std::memory_order_relaxed);
            out.epoch          = epoch_.load(std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_acquire);
            const uint32_t s2 = seq_.load(std::memory_order_acquire);
            if (s1 == s2) return out;
        }
        return DndContextSnapshot{};  // fail-closed: dndEnabled=false, storyBlocked=true, playerPedKnown=false, sampleMs=0, epoch=0
    }

    [[nodiscard]] bool dndEnabledRelaxed() const noexcept {
        return dndEnabled_.load(std::memory_order_relaxed);
    }

private:
    std::atomic<uint32_t> seq_{0u};
    std::atomic<bool>     dndEnabled_{false};
    std::atomic<bool>     storyBlocked_{true};
    std::atomic<bool>     playerPedKnown_{false};
    std::atomic<uint64_t> playerPedLo_{0u};
    std::atomic<uint64_t> playerPedHi_{0u};
    std::atomic<uint64_t> sampleMs_{0u};
    std::atomic<uint64_t> epoch_{0u};
};

// Bounded nonblocking per-player, epoch-tagged post-ring-veto companion latch (DnD v2).
// Armed ONLY inside H06 when a primary player incoming ring (state=15) is vetoed, carrying the
// exact eligibility epoch from DndContextSnapshot. Context transitions (DnD OFF, Story Lock
// active, player swap, bootstrap, shutdown) advance ctx.epoch without touching this latch, so an
// in-flight H06 veto can never race a clear and resurrect a stale latch.
// Both readers and writers are strictly bounded (at most 4 attempts, zero unbounded spin): on
// writer contention tryArm() returns false (fail-open) and never blocks the hook thread.
struct DndRingLatchSnapshot {
    uint64_t playerPedLo = 0u;
    uint64_t playerPedHi = 0u;
    uint64_t untilMs     = 0u;
    uint64_t epoch       = 0u;
};

class AtomicDndRingLatch {
public:
    static constexpr int kMaxBoundedAttempts = 4;

    // Dormant reset (called only when H06 hooks are not active: bootstrap, shutdown, test setup).
    void resetDormant() noexcept {
        const uint32_t s = (seq_.load(std::memory_order_relaxed) + 2u) & ~1u;
        playerPedLo_.store(0u, std::memory_order_relaxed);
        playerPedHi_.store(0u, std::memory_order_relaxed);
        untilMs_.store(0u, std::memory_order_relaxed);
        epoch_.store(0u, std::memory_order_relaxed);
        seq_.store(s, std::memory_order_release);
    }

    // Strictly bounded nonblocking write (fail-open: returns false after kMaxBoundedAttempts
    // if another writer is concurrently mid-update; never spins unbounded in a detour).
    [[nodiscard]] bool tryArm(uint64_t pedLo, uint64_t pedHi,
                              uint64_t untilMs, uint64_t epoch) noexcept {
        for (int attempt = 0; attempt < kMaxBoundedAttempts; ++attempt) {
            uint32_t s = seq_.load(std::memory_order_acquire);
            if ((s & 1u) != 0u) continue;
            if (!seq_.compare_exchange_strong(s, s + 1u, std::memory_order_acq_rel, std::memory_order_acquire)) {
                continue;
            }
            std::atomic_thread_fence(std::memory_order_seq_cst);
            playerPedLo_.store(pedLo, std::memory_order_relaxed);
            playerPedHi_.store(pedHi, std::memory_order_relaxed);
            untilMs_.store(untilMs, std::memory_order_relaxed);
            epoch_.store(epoch, std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_release);
            seq_.store(s + 2u, std::memory_order_release);
            return true;
        }
        return false;
    }

    [[nodiscard]] DndRingLatchSnapshot loadCoherent() const noexcept {
        for (int attempt = 0; attempt < kMaxBoundedAttempts; ++attempt) {
            const uint32_t s1 = seq_.load(std::memory_order_acquire);
            if ((s1 & 1u) != 0u) continue;
            DndRingLatchSnapshot out{};
            out.playerPedLo = playerPedLo_.load(std::memory_order_relaxed);
            out.playerPedHi = playerPedHi_.load(std::memory_order_relaxed);
            out.untilMs     = untilMs_.load(std::memory_order_relaxed);
            out.epoch       = epoch_.load(std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_acquire);
            const uint32_t s2 = seq_.load(std::memory_order_acquire);
            if (s1 == s2) return out;
        }
        return DndRingLatchSnapshot{};  // fail-open (inactive latch)
    }

    // Deterministic offline unit-test hooks for verifying bounded nonblocking contention behavior.
    [[nodiscard]] bool acquireWriteLockForTest(uint32_t& savedSeqOut) noexcept {
        uint32_t s = seq_.load(std::memory_order_acquire);
        if ((s & 1u) != 0u) return false;
        if (!seq_.compare_exchange_strong(s, s + 1u, std::memory_order_acq_rel, std::memory_order_acquire)) {
            return false;
        }
        savedSeqOut = s;
        return true;
    }

    void releaseWriteLockForTest(uint32_t savedSeq) noexcept {
        seq_.store(savedSeq + 2u, std::memory_order_release);
    }

private:
    std::atomic<uint32_t> seq_{0u};
    std::atomic<uint64_t> playerPedLo_{0u};
    std::atomic<uint64_t> playerPedHi_{0u};
    std::atomic<uint64_t> untilMs_{0u};
    std::atomic<uint64_t> epoch_{0u};
};

inline constexpr uint64_t    kPhoneRollingPreRollMs       = 10000u;  // -10 s pre-roll
inline constexpr uint64_t    kPhoneRollingPostRollMs      = 15000u;  // +15 s post-roll
inline constexpr uint64_t    kPhoneRollingMaxSessionMs    = 45000u;  // hard cap when call events extend window
inline constexpr uint64_t    kPhoneRollingExtendMinDeltaMs = 250u;   // throttle identical PHN|EXTEND markers
inline constexpr uint64_t    kPhoneRollingAutoCooldownMs  = 2000u;   // cooldown for non-authoritative starts
inline constexpr std::size_t kPhoneRollingMaxPreEvents    = 16384u;
inline constexpr std::size_t kPhoneRollingMaxPostEvents   = 16384u;
inline constexpr std::size_t kPhoneTailMaxLines           = 200u;    // crash-surviving rolling tail depth
inline constexpr uint64_t    kPhoneTailFlushIntervalMs    = 250u;    // off-thread flush cadence

enum class PhoneAutoTriggerKind : uint8_t {
    None         = 0,
    IncomingRing = 1,  // PHN|SET new=15 (engine-ambient path)
    ForcedPickup = 2,  // PHN|SET old=15 new=9 (engine-ambient path)
    CreateRing   = 3,  // PHN|CREATE state=15 on exact known player (script-native ring)
    DndBlocked   = 4,  // PHN|DND_BLOCK (Do Not Disturb v2 vetoed a player call create)
};

[[nodiscard]] PhoneAutoTriggerKind classifyPhoneAutoTrigger(const PTEvent& ev) noexcept;
[[nodiscard]] const char* phoneSessionExtendReason(const PTEvent& ev) noexcept;
[[nodiscard]] bool isPhoneSessionExtendEvent(const PTEvent& ev) noexcept;
[[nodiscard]] const char* phoneAutoTriggerReason(PhoneAutoTriggerKind kind) noexcept;

struct PhoneWindowDiagCounters {
    uint64_t h01Hits    = 0u;
    uint64_t h06Hits    = 0u;
    uint64_t h13Hits    = 0u;
    uint64_t dndBlocked = 0u;
};

struct PhoneWindowEvent {
    uint64_t    elapsedMs = 0u;
    std::string line;
};

struct PhoneWindowReport {
    bool                          isAuto           = false;
    bool                          forcedEarly      = false;
    std::string                   triggerReason;
    uint64_t                      triggerMs        = 0u;
    uint64_t                      endMs            = 0u;
    uint64_t                      actualEndMs      = 0u;
    uint64_t                      preLinesPruned   = 0u;
    uint64_t                      postLinesDropped = 0u;
    uint32_t                      extensions       = 0u;
    std::vector<PhoneWindowEvent> preEvents;
    std::vector<PhoneWindowEvent> postEvents;
};

class PhoneRollingWindow {
public:
    void reset() noexcept;

    bool pushEvent(uint64_t elapsedMs,
                   std::string line,
                   PhoneAutoTriggerKind autoKind,
                   bool autoGrabEnabled,
                   std::string* startedReasonOut = nullptr,
                   bool extendActiveSession = false,
                   const char* extendReason = nullptr);

    bool triggerManual(uint64_t nowMs, std::string reason = "hotkey");

    bool pollReady(uint64_t nowMs, PhoneWindowReport& out, bool forceFlush = false);

    [[nodiscard]] bool capturing() const noexcept { return capturing_; }
    [[nodiscard]] bool activeIsAuto() const noexcept { return capturing_ && isAuto_; }
    [[nodiscard]] const std::string& triggerReason() const noexcept { return triggerReason_; }
    [[nodiscard]] uint32_t remainingSec(uint64_t nowMs) const noexcept;
    [[nodiscard]] std::size_t preBufferSize() const noexcept { return preRing_.size(); }

private:
    void prunePre(uint64_t nowMs) noexcept;
    void appendPre(uint64_t elapsedMs, const std::string& line);

    std::deque<PhoneWindowEvent>  preRing_;
    std::vector<PhoneWindowEvent> frozenPre_;
    std::vector<PhoneWindowEvent> postEvents_;
    bool                          capturing_                    = false;
    bool                          isAuto_                       = false;
    bool                          hasLastAutoFlush_             = false;
    std::string                   triggerReason_;
    uint64_t                      triggerMs_                    = 0u;
    uint64_t                      deadlineMs_                   = 0u;
    uint64_t                      lastExtendReportedDeadlineMs_ = 0u;
    std::string                   lastExtendReason_;
    uint64_t                      lastAutoFlushMs_              = 0u;
    uint64_t                      preOverflowPruned_            = 0u;
    uint64_t                      prePrunedForCapture_          = 0u;
    uint64_t                      postDropped_                  = 0u;
    uint32_t                      extensions_                   = 0u;
};

[[nodiscard]] std::string formatPhoneWindowReport(const PhoneWindowReport& rep,
                                                  const char* shaHex,
                                                  uint32_t sitesOk,
                                                  uint32_t sitesTotal,
                                                  uint64_t ringDropped,
                                                  const PhoneWindowDiagCounters& diag = {});

[[nodiscard]] std::string formatPhoneTailSnapshot(const std::deque<std::string>& lines,
                                                  const char* shaHex,
                                                  uint32_t sitesOk,
                                                  uint32_t sitesTotal,
                                                  uint64_t elapsedMs,
                                                  uint64_t ringDropped,
                                                  const PhoneWindowDiagCounters& diag = {});

// PhoneTrace V3 never installs hooks on INI reload (hooks arm once on first eligible live tick;
// re-arming from dormant always requires a restart). Turning DevMode OFF or disabling
// phoneTraceEnabled (when no DnD hook is requested) while a PhoneTrace V3 session is active
// triggers full host-managed teardown (unregister hooks, drain, join writer, close passive log)
// so disabled traces always guarantee zero hooks and zero background threads.
enum class PhoneTraceReloadAction : uint8_t {
    StayDormant           = 0,
    NoChange              = 1,
    RestartRequired       = 2,  // phoneTraceEnabled/phoneDnd needs a restart to arm hooks
    PauseWindowKeepHooks  = 3,  // DevMode still ON & DnD hook still wanted, rolling window paused
    ResumeWindowOnActive  = 4,  // DevMode still ON, rolling window resumed on armed trace session
    ShutdownToDormant     = 5,  // DevMode OFF or trace disabled while active: full teardown (0 hooks, 0 writer, 0 passive log)
};

[[nodiscard]] PhoneTraceReloadAction planPhoneTraceReload(bool active,
                                                          bool traceHooksArmed,
                                                          bool dndHookArmed,
                                                          bool windowEnabled,
                                                          bool nextDevMode,
                                                          bool nextPhoneTraceEnabled,
                                                          bool nextPhoneDnd) noexcept;

}  // namespace pt
