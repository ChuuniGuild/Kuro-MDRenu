// pt_ring.h -- bounded lock-free MPSC ring for PhoneTrace V3 events.
// Same Vyukov sequence-slot algorithm and drop-newest overflow policy as the
// CameraFix module's cf::LockFreeEventRing (src/cf/event_ring.h); re-typed for
// the PhoneTrace event POD so hooks never allocate, block, or overwrite.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace pt {

enum class PtEvt : uint8_t {
    None     = 0,
    Meta     = 1,   // session metadata line: sha256 + sites ok/total
    Create   = 3,   // H06: nat_create_handler (0x04C22140)
    Set      = 4,   // H01: state_setter (0x011C4BF0)
    Outcome  = 17,  // H13: call_outcome_applier (0x014A04D0)
    DndBlock = 21,  // ASI-side marker when Do Not Disturb (v2) vetoes a player call create
};

// Fixed-size POD pushed from game threads inside detours; never allocate.
struct PTEvent {
    PtEvt    kind   = PtEvt::None;
    uint8_t  siteId = 0u;
    uint8_t  flags  = 0u;  // bit0: flush-after-write; bit1..3: Create flags
    uint32_t aux    = 0u;  // small extra (e.g. state value)
    uint64_t a0     = 0u;  // return address of hooked call site
    uint64_t a1     = 0u;
    uint64_t a2     = 0u;
    uint64_t a3     = 0u;
    uint64_t task   = 0u;  // task pointer or ped handle lo
    uint64_t f1     = 0u;  // semantic field 1
    uint64_t f2     = 0u;
    uint64_t f3     = 0u;
    uint64_t tsc    = 0u;  // QueryPerformanceCounter stamp
};

template <std::size_t Capacity = 1024u>
class PtEventRing {
    static_assert(Capacity >= 2u && ((Capacity & (Capacity - 1u)) == 0u),
                  "PtEventRing Capacity must be a power of two >= 2");

public:
    static constexpr std::size_t kCapacity = Capacity;
    static constexpr std::size_t kMask = Capacity - 1u;

    PtEventRing() noexcept { reset(); }

    void reset() noexcept {
        for (std::size_t i = 0u; i < Capacity; ++i) {
            slots_[i].seq.store(i, std::memory_order_relaxed);
            slots_[i].event = PTEvent{};
        }
        writePos_.store(0u, std::memory_order_relaxed);
        readPos_.store(0u, std::memory_order_relaxed);
        dropped_.store(0u, std::memory_order_relaxed);
    }

    // Lock-free, allocation-free, safe from multiple concurrent hook threads.
    // Drop-newest when full (counter incremented, no overwrite, no blocking).
    bool tryPush(const PTEvent& ev) noexcept {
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

    // Single-consumer pop (writer thread only).
    bool tryPop(PTEvent& out) noexcept {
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
    uint64_t takeDroppedCount() noexcept { return dropped_.exchange(0u, std::memory_order_acq_rel); }

private:
    struct Slot {
        std::atomic<uint64_t> seq{0u};
        PTEvent               event{};
    };

    std::array<Slot, Capacity> slots_{};
    std::atomic<uint64_t>      writePos_{0u};
    std::atomic<uint64_t>      readPos_{0u};
    std::atomic<uint64_t>      dropped_{0u};
};

}  // namespace pt
