// pt_trace.h -- PhoneTrace V3 + decoupled DevMode Do Not Disturb (v2) public API.
//
// Design (V3):
// - Minimal 3-hook semantic set (H01 state_setter 0x011C4BF0, H06 nat_create_handler 0x04C22140,
//   H13 call_outcome_applier 0x014A04D0). Zero mid-probes, zero per-frame/classifier hooks.
// - Exact-arity typed Windows x64 C++ detours (never generic Fn8).
// - Host-managed patching via VISE ABI 1.6+ register_hook/unregister_hook ("hooks" capability);
//   fails closed on older hosts (no custom live-thread memcpy fallback).
// - Explicit opt-in decoupled from DevMode: regular DevMode = true installs ZERO PhoneTrace hooks
//   unless phoneTraceEnabled = true, phoneDnd = true, or [phone_trace] enabled = 1 is explicitly set.
// - Arms ONCE on first eligible live script tick (never inside VISE_PLUGIN_ENTRY, never on INI reload).
// - Observe-only tracing is cleanly decoupled from the H06 DnD veto (coherent lock-free seqlock snapshot).
// - Crash-surviving rolling tail (KuroPhoneTail.txt, last 200 events, flushed off-thread every 250 ms).
#pragma once

#include <cstdint>
#include <string>

#include <vise.hpp>

#include "../target_image.h"  // mm::TargetImageMatch
#include "pt_rolling.h"

namespace pt {

// Abstract host-managed hook backend (implemented by ViseHookBackend over vise::Host,
// and faked cleanly in offline unit tests).
struct IHookBackend {
    virtual ~IHookBackend() = default;
    [[nodiscard]] virtual bool hasHooks() const noexcept = 0;
    virtual vise_status_t registerHook(const vise_hook_desc_v1& desc,
                                       vise_handle_t* outHandle) noexcept = 0;
    virtual vise_status_t unregisterHook(vise_handle_t handle) noexcept = 0;
};

class ViseHookBackend final : public IHookBackend {
public:
    explicit constexpr ViseHookBackend(vise::Host host = {}) noexcept : host_(host) {}

    [[nodiscard]] bool hasHooks() const noexcept override {
        return static_cast<bool>(host_) && host_.has_hooks();
    }

    vise_status_t registerHook(const vise_hook_desc_v1& desc,
                               vise_handle_t* outHandle) noexcept override {
        if (!host_) return VISE_ERR_NOT_SUPPORTED;
        return host_.register_hook(&desc, outHandle);
    }

    vise_status_t unregisterHook(vise_handle_t handle) noexcept override {
        if (!host_) return VISE_ERR_NOT_SUPPORTED;
        return host_.unregister_hook(handle);
    }

private:
    vise::Host host_{};
};

struct PhoneTraceOptions {
    bool         enableTraceHooks   = false;  // Explicit opt-in: arm 3-hook V3 trace set (H01, H06, H13)
    bool         enableDndHookOnly  = false;  // Explicit opt-in when trace is off: arm H06 only (1/1) for DnD
    bool         enableWindowedGrab = false;  // DevMode -10s..+15s rolling window grabber (requires trace hooks)
    bool         allowPassiveIni    = true;   // False when DevMode is OFF: never reads KuroMDRenu-PhoneTrace.ini
    bool         autoGrab           = true;   // Auto-trigger on player incoming ring / DnD block
    std::wstring windowOutDir;                // Empty -> moduleDir (next to KuroMDRenu.ini)
};

struct TraceBootstrapResult {
    bool        attempted       = false;  // false = all opt-ins disabled (stayed 100% dormant)
    bool        ok              = false;
    bool        traceHooksArmed = false;  // true when full 3-hook V3 set (H01, H06, H13) is armed
    bool        dndHookArmed    = false;  // true when H06 is armed (full trace or DnD-only 1/1)
    uint32_t    sitesOk         = 0u;
    uint32_t    sitesTotal      = 0u;
    std::string error;                    // non-empty when ok == false and attempted == true
};

struct PhoneTraceStatus {
    bool        active          = false;
    bool        traceHooksArmed = false;
    bool        dndHookArmed    = false;
    bool        passiveEnabled  = false;
    bool        windowEnabled   = false;
    bool        windowPaused    = false;
    bool        autoGrab        = false;
    bool        capturing       = false;
    bool        dndEnabled      = false;
    uint32_t    remainingSec    = 0u;
    uint32_t    sitesOk         = 0u;
    uint32_t    sitesTotal      = 0u;
    uint32_t    totalSaved      = 0u;
    uint64_t    dndBlockedCount = 0u;
    std::string lastSavedFile;
    std::string lastError;
};

struct ShutdownReport {
    bool        attempted          = false;
    bool        allUnregistered    = true;
    bool        drained            = true;
    bool        writerJoined       = true;
    uint32_t    unregisterFailures = 0u;
    uint32_t    remainingInFlight  = 0u;
    std::string error;
};

// Pure DnD v2 predicates (unit-tested offline):
// - Primary incoming ring: state 15 (vetoed when DnD is ON, Story Lock is clear, player ped is
//   known & exact 128-bit matched, and context snapshot is fresh within kDndContextFreshMs).
// - Companion forced-pickup poses: states 4/6/21 (vetoed ONLY inside an active kDndRingLatchMs
//   per-player post-ring-veto latch so player-initiated calls & normal phone/app use pass untouched).
enum class DndVetoReason : uint8_t {
    None               = 0,
    Ring15             = 1,
    CompanionPoseLatch = 2,
};

[[nodiscard]] const char* dndVetoReasonName(DndVetoReason reason) noexcept;
[[nodiscard]] bool isPhoneCallState(int32_t state) noexcept;
[[nodiscard]] bool isPhoneCompanionPoseState(int32_t state) noexcept;
[[nodiscard]] DndVetoReason evaluatePhoneDndVeto(const DndContextSnapshot& ctx,
                                                 const DndRingLatchSnapshot& latch,
                                                 uint64_t nowMs,
                                                 uint64_t targetPedLo,
                                                 uint64_t targetPedHi,
                                                 int32_t state) noexcept;
[[nodiscard]] bool shouldVetoPhoneCreate(bool dndEnabled,
                                         bool storyBlocked,
                                         bool playerPedKnown,
                                         uint64_t playerPedLo,
                                         uint64_t playerPedHi,
                                         uint64_t targetPedLo,
                                         uint64_t targetPedHi,
                                         int32_t state) noexcept;

// Returns true iff target carries the pinned 1.0.2.1 PE identity and core anchor match
// required for PhoneTrace (independent of the host wrapper executable's on-disk SHA-256).
[[nodiscard]] bool matchesPhoneTraceTargetPe(const mm::TargetImageMatch& target) noexcept;

// Verifies host "hooks" capability, mapped target PE identity, and requested V3 site anchors
// (20 exact bytes each in target.imageBase), then registers host-managed VISE hooks all-or-nothing
// and starts the writer thread (including crash-surviving KuroPhoneTail.txt flushing).
// `backend` must remain valid until shutdownPhoneTrace() completes.
TraceBootstrapResult bootstrapPhoneTrace(const std::wstring& moduleDir,
                                         const mm::TargetImageMatch& target,
                                         IHookBackend& backend,
                                         const PhoneTraceOptions& opts = {});

// Request a manual -10s..+15s rolling trace grab (safe from script thread; handled by writer thread).
bool requestPhoneTraceManualGrab(const char* reason = "hotkey") noexcept;

// Runtime DevMode controls (never install/remove hooks; only update atomic flags/snapshots).
void setPhoneTraceAutoGrab(bool enabled) noexcept;
void setPhoneTraceWindowPaused(bool paused) noexcept;
void updatePhoneDndContext(bool dndEnabled,
                           bool storyBlocked,
                           bool playerPedKnown,
                           uint64_t playerPedLo,
                           uint64_t playerPedHi,
                           uint64_t sampleMs = 0u) noexcept;

// Snapshot of current PhoneTrace + rolling-window + DnD state for DevMode UI.
PhoneTraceStatus queryPhoneTraceStatus();

// Pop one human-readable toast/log notification produced by the writer thread (e.g. saved filename).
bool takePhoneTraceNotification(std::string& messageOut);

// Verified ordered teardown: unregister all host-managed hooks (checking every status),
// drain in-flight callbacks, flush any active rolling window & tail snapshot, and join writer.
ShutdownReport shutdownPhoneTrace();

// Exact verified Windows x64 detour function signatures (used by VISE register_hook & ABI tests).
using FnStateSetter = uint64_t (*)(void* task, int32_t newState, uint32_t argBool, uint32_t durMs);
using FnCreatePhone = void (*)(const void* pedRef16, int32_t state, float dur,
                               uint8_t flag1, uint64_t model, uint8_t flag2);
using FnCallOutcome = uint64_t (*)(void* task, const void* evtPtr, uint32_t code, uint8_t doAnswer);

// Offline ABI stack/register-canary test accessors (safe only when PhoneTrace is dormant).
namespace testing {
void* getStubH01Ptr() noexcept;
void* getStubH06Ptr() noexcept;
void* getStubH13Ptr() noexcept;
bool  bindSyntheticOriginals(FnStateSetter origH01,
                             FnCreatePhone origH06,
                             FnCallOutcome origH13) noexcept;
void  unbindSyntheticOriginals() noexcept;
bool  popCapturedEventForTest(PTEvent& out) noexcept;
}  // namespace testing

}  // namespace pt
