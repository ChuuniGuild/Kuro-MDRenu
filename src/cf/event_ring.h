#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "types.h"

namespace cf {

enum class HookEventKind : uint8_t {
    None             = 0,
    VehicleSetter    = 1,
    HeadshotRegister = 2,
};

enum class VehicleHookAction : uint8_t {
    PassThrough           = 0,
    ForcedFalseFromTrue   = 1,
    PassedFalseWhileBlock = 2,
};

inline constexpr const char* vehicleActionName(VehicleHookAction a) noexcept {
    switch (a) {
    case VehicleHookAction::PassThrough:           return "pass";
    case VehicleHookAction::ForcedFalseFromTrue:   return "forced_false";
    case VehicleHookAction::PassedFalseWhileBlock: return "pass_false_active";
    default:                                       return "unknown";
    }
}

// Fixed-size POD event passed lock-free from detours to script-tick logger.
struct HookEvent {
    HookEventKind     kind          = HookEventKind::None;
    VehicleHookAction action        = VehicleHookAction::PassThrough;
    uint8_t           incomingBool  = 0u;
    uint8_t           forwardedBool = 0u;
    uint8_t           priorVehBit   = 0u;
    GuardState        missionState  = GuardState::Unknown;
    GuardState        cutsceneState = GuardState::Unknown;
    uint8_t           arg2          = 0u;  // headshot arg2 bool
    uint8_t           arg3          = 0u;  // headshot arg3 bool
    uint64_t          returnAddress = 0u;
    uint64_t          entityLo      = 0u;
    uint64_t          entityHi      = 0u;
    uint64_t          timestampMs   = 0u;
};

// Bounded lock-free MPSC ring buffer (Vyukov sequence-slot algorithm).
//
// Overflow policy: DROP-NEWEST.
// When the ring is full, tryPush() does NOT overwrite unread events, does NOT
// allocate, and does NOT block; it increments the atomic droppedCount() counter
// and returns false. This guarantees bounded memory and safe execution inside
// detours called from any game thread.
template <std::size_t Capacity = 128u>
class LockFreeEventRing {
    static_assert(Capacity >= 2u && ((Capacity & (Capacity - 1u)) == 0u),
                  "LockFreeEventRing Capacity must be a power of two >= 2");

public:
    static constexpr std::size_t kCapacity = Capacity;
    static constexpr std::size_t kMask     = Capacity - 1u;

    LockFreeEventRing() noexcept {
        reset();
    }

    void reset() noexcept {
        for (std::size_t i = 0u; i < Capacity; ++i) {
            slots_[i].seq.store(i, std::memory_order_relaxed);
            slots_[i].event = {};
        }
        writePos_.store(0u, std::memory_order_relaxed);
        readPos_.store(0u, std::memory_order_relaxed);
        dropped_.store(0u, std::memory_order_relaxed);
    }

    // Lock-free, allocation-free, safe from multiple concurrent hook threads.
    // Returns false and increments droppedCount() when full (drop-newest policy).
    bool tryPush(const HookEvent& ev) noexcept {
        uint64_t pos = writePos_.load(std::memory_order_relaxed);
        for (;;) {
            Slot& slot = slots_[static_cast<std::size_t>(pos & kMask)];
            const uint64_t seq = slot.seq.load(std::memory_order_acquire);
            const int64_t diff = static_cast<int64_t>(seq) - static_cast<int64_t>(pos);
            if (diff == 0) {
                if (writePos_.compare_exchange_weak(
                        pos, pos + 1u, std::memory_order_relaxed, std::memory_order_relaxed)) {
                    slot.event = ev;
                    slot.seq.store(pos + 1u, std::memory_order_release);
                    return true;
                }
            } else if (diff < 0) {
                // Full: drop newest event cleanly.
                dropped_.fetch_add(1u, std::memory_order_relaxed);
                return false;
            } else {
                pos = writePos_.load(std::memory_order_relaxed);
            }
        }
    }

    // Single-consumer pop (called on script tick thread).
    bool tryPop(HookEvent& out) noexcept {
        const uint64_t pos = readPos_.load(std::memory_order_relaxed);
        Slot& slot = slots_[static_cast<std::size_t>(pos & kMask)];
        const uint64_t seq = slot.seq.load(std::memory_order_acquire);
        const int64_t diff = static_cast<int64_t>(seq) - static_cast<int64_t>(pos + 1u);
        if (diff < 0) {
            return false;
        }
        out = slot.event;
        readPos_.store(pos + 1u, std::memory_order_relaxed);
        slot.seq.store(pos + Capacity, std::memory_order_release);
        return true;
    }

    uint64_t droppedCount() const noexcept {
        return dropped_.load(std::memory_order_relaxed);
    }

    uint64_t takeDroppedCount() noexcept {
        return dropped_.exchange(0u, std::memory_order_acq_rel);
    }

private:
    struct Slot {
        std::atomic<uint64_t> seq{0u};
        HookEvent             event{};
    };

    std::array<Slot, Capacity> slots_{};
    std::atomic<uint64_t>      writePos_{0u};
    std::atomic<uint64_t>      readPos_{0u};
    std::atomic<uint64_t>      dropped_{0u};
};

}  // namespace cf
