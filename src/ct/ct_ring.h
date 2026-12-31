// ct_ring.h -- bounded lock-free MPSC ring and lock-free transition throttle for
// Combat Trace Finder V2 events.
// Same Vyukov sequence-slot algorithm and drop-newest overflow policy as pt::PtEventRing
// so detours never allocate, block, or overwrite unread slots.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace ct {

enum class CtEvt : uint8_t {
    None               = 0,
    MeleeDecide        = 1,   // C01: melee_decide (0x0463B5B0)
    MeleeActionStart   = 2,   // C02: melee_action_start (0x037B57C0)
    MeleeBitsetSet     = 3,   // C03: melee_bitset_set (0x01B2D7B0)
    MeleeTaskReassert  = 4,   // C04: melee_task_reassert (0x04644C60)
    CombatGate         = 5,   // C05: combat_gate (0x036AF790)
    GunMeleeDivert     = 6,   // C06: gun_melee_divert (0x036B0490)
    WeaponMeleeAttempt = 7,   // C07: weapon_melee_attempt (0x036AF080)
    MeleeEvent1Decide  = 8,   // C08: melee_event1_decide (0x04639FB0)
    Vt2TaskCtor        = 9,   // C09: vt2_task_ctor (0x04640B70)
    StrikeQueueStart   = 10,  // C10: strike_queue_start (0x04646DD0)
    ScriptSnap         = 20,  // Script-tick read-only state snapshot (4 Hz while armed)
};

// Fixed-size POD pushed from game threads inside detours or script tick; never allocates.
struct CtEvent {
    CtEvt    kind    = CtEvt::None;
    uint8_t  siteId  = 0u;
    uint8_t  flags   = 0u;  // site-specific compact flags (e.g. ok, chg, tgtType, storyBlocked)
    uint8_t  aux8    = 0u;  // small extra (e.g. a6/a7 packed, tgtType, actionCatByte, flag)
    uint32_t aux32   = 0u;  // pedIdx / actionId / flagId / interiorId
    uint64_t retAddr = 0u;  // _ReturnAddress() of caller (0 for ScriptSnap)
    uint64_t p0      = 0u;  // primary pointer / pedLo / task
    uint64_t p1      = 0u;  // secondary pointer / ctx / target
    uint64_t f0      = 0u;  // semantic field 0 (packed ids / state / res / weaponHash)
    uint64_t f1      = 0u;  // semantic field 1 (flags / extraPtr / a98 / moveId / pedIdx+raLifts)
    uint64_t f2      = 0u;  // semantic field 2 (vptrRva / tgtHandle+ctxB0 / weaponGroup / engId)
    uint64_t tsc     = 0u;  // QueryPerformanceCounter stamp
};

template <std::size_t Capacity = 4096u>
class CtEventRing {
    static_assert(Capacity >= 2u && ((Capacity & (Capacity - 1u)) == 0u),
                  "CtEventRing Capacity must be a power of two >= 2");

public:
    static constexpr std::size_t kCapacity = Capacity;
    static constexpr std::size_t kMask = Capacity - 1u;

    CtEventRing() noexcept { reset(); }

    void reset() noexcept {
        for (std::size_t i = 0u; i < Capacity; ++i) {
            slots_[i].seq.store(i, std::memory_order_relaxed);
            slots_[i].event = CtEvent{};
        }
        writePos_.store(0u, std::memory_order_relaxed);
        readPos_.store(0u, std::memory_order_relaxed);
        dropped_.store(0u, std::memory_order_relaxed);
    }

    bool tryPush(const CtEvent& ev) noexcept {
        uint64_t pos = writePos_.load(std::memory_order_relaxed);
        for (;;) {
            Slot& slot = slots_[static_cast<std::size_t>(pos & kMask)];
            const uint64_t seq = slot.seq.load(std::memory_order_acquire);
            const int64_t diff = static_cast<int64_t>(seq) - static_cast<int64_t>(pos);
            if (diff == 0) {
                if (writePos_.compare_exchange_weak(pos, pos + 1u,
                                                    std::memory_order_relaxed,
                                                    std::memory_order_relaxed)) {
                    slot.event = ev;
                    slot.seq.store(pos + 1u, std::memory_order_release);
                    return true;
                }
            } else if (diff < 0) {
                dropped_.fetch_add(1u, std::memory_order_relaxed);
                return false;
            } else {
                pos = writePos_.load(std::memory_order_relaxed);
            }
        }
    }

    bool tryPop(CtEvent& out) noexcept {
        const uint64_t pos = readPos_.load(std::memory_order_relaxed);
        Slot& slot = slots_[static_cast<std::size_t>(pos & kMask)];
        const uint64_t seq = slot.seq.load(std::memory_order_acquire);
        const int64_t diff = static_cast<int64_t>(seq) - static_cast<int64_t>(pos + 1u);
        if (diff < 0) return false;
        out = slot.event;
        readPos_.store(pos + 1u, std::memory_order_relaxed);
        slot.seq.store(pos + Capacity, std::memory_order_release);
        return true;
    }

    uint64_t droppedCount() const noexcept { return dropped_.load(std::memory_order_relaxed); }

private:
    struct Slot {
        std::atomic<uint64_t> seq{0u};
        CtEvent               event{};
    };

    std::array<Slot, Capacity> slots_{};
    std::atomic<uint64_t>      writePos_{0u};
    std::atomic<uint64_t>      readPos_{0u};
    std::atomic<uint64_t>      dropped_{0u};
};

// Lock-free direct-mapped transition + time-window throttle for hot read-only hooks
// (C04 melee_task_reassert, C05 combat_gate).
template <std::size_t Buckets = 64u>
class AtomicTransitionThrottle {
    static_assert(Buckets >= 2u && ((Buckets & (Buckets - 1u)) == 0u),
                  "Buckets must be a power of two >= 2");

public:
    static constexpr std::size_t kMask = Buckets - 1u;

    void reset() noexcept {
        for (auto& s : slots_) s.store(0u, std::memory_order_relaxed);
    }

    bool shouldEmit(uint64_t key, uint64_t stateSig, uint64_t nowMs, uint64_t bucketMs = 250u) noexcept {
        const uint64_t kh = mix64(key);
        const std::size_t idx = static_cast<std::size_t>(kh & kMask);
        const uint64_t timeBucket = (bucketMs > 0u) ? (nowMs / bucketMs) : nowMs;
        const uint64_t stateHash = mix64(kh ^ (stateSig * 0x9E3779B97F4A7C15ull));
        uint64_t stamp = (stateHash & 0xFFFFFFFFFFF00000ull) | (timeBucket & 0x00000000000FFFFFull);
        if (stamp == 0u) stamp = 1u;
        return slots_[idx].exchange(stamp, std::memory_order_acq_rel) != stamp;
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

}  // namespace ct
