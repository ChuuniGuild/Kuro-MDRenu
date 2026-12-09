#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace cf {

enum class DetourMode : uint8_t {
    None            = 0,
    NearRelayAtomic = 1,  // 5..8 byte E9 rel32 -> nearby relay page, atomic 8B write when aligned
    AbsTrampoline   = 2,  // 14+ byte FF 25 abs jmp with instruction-length-safe E8/E9 relocation
};

inline constexpr const char* detourModeName(DetourMode m) noexcept {
    switch (m) {
    case DetourMode::None:            return "none";
    case DetourMode::NearRelayAtomic: return "near_relay_atomic";
    case DetourMode::AbsTrampoline:   return "abs_trampoline_reloc";
    default:                          return "unknown";
    }
}

struct RelocateResult {
    bool        ok          = false;
    std::size_t outBytes    = 0u;
    std::size_t relocCount  = 0u;
    std::string error{};
};

// Pure x64 instruction-length-safe prologue relocator (unit-testable offline).
// Relocates [src, src + patchLen) from originalVa into dst, rewriting E8/E9 rel32
// into position-independent absolute sequences and failing closed on unhandled
// RIP-relative ModRM, short branches, or boundary mismatches.
RelocateResult relocateX64Prologue(const uint8_t* src,
                                   std::size_t patchLen,
                                   uint64_t originalVa,
                                   uint8_t* dst,
                                   std::size_t dstCapacity) noexcept;

struct DetourTeardownResult {
    bool     wasInstalled      = false;
    bool     targetRestored    = false;
    bool     drained           = false;
    bool     trampolineFreed   = false;
    uint32_t remainingInFlight = 0u;
};

// Waits up to timeoutMs for inFlight to reach 0, followed by a brief settle check
// so any thread that already entered a relay/detour prologue before target restoration
// has time to increment and decrement inFlight. Returns true iff inFlight == 0 after settle.
bool drainInFlight(const std::atomic<uint32_t>& inFlight,
                   uint32_t timeoutMs,
                   uint32_t settleMs = 2u) noexcept;

class X64Detour {
public:
    static constexpr std::size_t kMaxPatchLen = 32u;

    X64Detour() = default;
    // Destructor restores original target bytes if still installed, but NEVER calls
    // VirtualFree on trampoline memory without an explicit post-drain releaseTrampoline().
    ~X64Detour() noexcept;

    X64Detour(const X64Detour&) = delete;
    X64Detour& operator=(const X64Detour&) = delete;

    // Installs detour after verifying exact expected bytes at target (SEH-guarded).
    // Attempts near-relay atomic 8-byte patch first (using nearPatchLen bytes) unless
    // forceAbsFallback is true, then falls back to instruction-relocating abs trampoline
    // (using absPatchLen bytes) unless nearRelayOnly is true. When nearRelayOnly is true,
    // requires 8-byte alignment and <=8-byte atomic near-relay install; fails closed otherwise.
    bool install(void* target,
                 void* detourFn,
                 std::span<const uint8_t> expectedBytes,
                 std::size_t nearPatchLen,
                 std::size_t absPatchLen,
                 std::atomic<void*>* outTrampoline,
                 std::string* outError = nullptr,
                 bool forceAbsFallback = false,
                 bool nearRelayOnly = false) noexcept;

    // Phase 1 of shutdown: restore original target bytes FIRST so no new callers can
    // enter the detour or relay. Keeps trampoline memory and outTrampoline intact.
    bool restoreTargetBytes() noexcept;

    // Phase 2 of shutdown: ONLY after target bytes are restored AND inFlightGuard (if
    // provided) is 0, nulls outTrampoline and frees executable trampoline memory.
    // Returns false and leaves trampoline + outTrampoline untouched if unsafe.
    bool releaseTrampoline(std::atomic<void*>* outTrampoline = nullptr,
                           const std::atomic<uint32_t>* inFlightGuard = nullptr) noexcept;

    // Intentionally detaches executable trampoline memory without freeing it and without
    // nulling outTrampoline (used when drain cannot complete so live callers do not UAF).
    void retainTrampolineForSafety() noexcept;

    // Full ordered shutdown for a single detour:
    //   1. shuttingDown = true
    //   2. restoreTargetBytes() FIRST (eliminates new-entry race)
    //   3. drainInFlight(inFlight, timeoutMs, settleMs)
    //   4. ONLY if targetRestored && inFlight == 0: releaseTrampoline(outTrampoline, &inFlight)
    DetourTeardownResult uninstallSafe(std::atomic<bool>& shuttingDown,
                                       const std::atomic<uint32_t>& inFlight,
                                       std::atomic<void*>* outTrampoline,
                                       uint32_t timeoutMs,
                                       uint32_t settleMs = 2u) noexcept;

    bool        installed() const noexcept { return installed_; }
    bool        targetRestored() const noexcept { return targetRestored_; }
    bool        hasAllocatedTrampoline() const noexcept { return allocBase_ != nullptr; }
    DetourMode  mode() const noexcept { return mode_; }
    void*       trampoline() const noexcept { return trampoline_; }
    std::size_t patchLen() const noexcept { return patchLen_; }

private:
    void*       target_         = nullptr;
    void*       allocBase_      = nullptr;
    void*       trampoline_     = nullptr;
    std::size_t patchLen_       = 0u;
    DetourMode  mode_           = DetourMode::None;
    bool        installed_      = false;
    bool        targetRestored_ = false;
    bool        atomic8Used_    = false;
    uint64_t    origWord8_      = 0u;
    std::array<uint8_t, kMaxPatchLen> originalBytes_{};
};

}  // namespace cf
