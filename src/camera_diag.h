#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "cf/config.h"
#include "cf/policy.h"
#include "cf/types.h"
#include "cf/vise_bridge.h"

namespace kuro {

inline constexpr uint32_t    kCamMgrDumpBaseOffset     = 0x3D0u;
inline constexpr std::size_t kCamMgrDumpSize           = 0x70u;  // 112 bytes: [camMgr + 0x3D0 .. +0x43F]
inline constexpr uint64_t    kCamRollingPreRollMs      = 10000u; // -10 s pre-roll
inline constexpr uint64_t    kCamRollingPostRollMs     = 10000u; // +10 s post-roll
inline constexpr uint64_t    kCamRollingMaxPostCapMs   = 20000u; // hard post-roll cap if shot stays active
inline constexpr uint64_t    kCamRollingAutoCooldownMs = 2000u;  // cooldown after an auto flush
inline constexpr std::size_t kCamRollingMaxPreTicks    = 640u;   // ~10 s at 60 Hz
inline constexpr std::size_t kCamRollingMaxPostTicks   = 1280u;  // ~20 s at 60 Hz

enum class CameraCallKind : uint8_t {
    None               = 0,
    VehicleSetter      = 1,  // 0x03CE3340 _FORCE_CINEMATIC_VEHICLE_CAM impl
    ForceCinRender     = 2,  // 0x03CE3370 _FORCE_CINEMATIC_CAM_RENDERING impl
    HeadshotRegister   = 3,  // 0x03CDF8F0 _REGISTER_HEADSHOT_EXECUTE_SLOWCAM_PED impl
    AudioSlowmoAct     = 4,  // 0x04C10C20 ACTIVATE_AUDIO_SLOWMO_MODE impl
    AudioSlowmoDeact   = 5,  // 0x04C0C450 DEACTIVATE_AUDIO_SLOWMO_MODE impl
    PlayBehaviourById  = 6,  // 0x04166C40 PlayBehaviourById(camMgr*, behavId, blend, mode, arg5)
    PushBehaviourStack = 7,  // 0x05761F60 PushBehaviourStack(camMgr*, behavRes*, blend, mode, arg5)
    CamContextUpdate   = 8,  // 0x05069930 SM3 ContextUpdate(ctx*, forceFlag, allowStop)
};

inline constexpr const char* cameraCallKindName(CameraCallKind kind) noexcept {
    switch (kind) {
    case CameraCallKind::VehicleSetter:      return "VehicleCamSetter(0x03CE3340)";
    case CameraCallKind::ForceCinRender:     return "ForceCinRender(0x03CE3370)";
    case CameraCallKind::HeadshotRegister:   return "HeadshotRegister(0x03CDF8F0)";
    case CameraCallKind::AudioSlowmoAct:     return "AudioSlowmoAct(0x04C10C20)";
    case CameraCallKind::AudioSlowmoDeact:   return "AudioSlowmoDeact(0x04C0C450)";
    case CameraCallKind::PlayBehaviourById:  return "PlayBehaviourById(0x04166C40)";
    case CameraCallKind::PushBehaviourStack: return "PushBehaviourStack(0x05761F60)";
    case CameraCallKind::CamContextUpdate:   return "CamContextUpdate(0x05069930)";
    default:                                 return "Unknown";
    }
}

const char* classifyBehaviourHash(uint32_t hash) noexcept;

struct CameraCallRecord {
    CameraCallKind kind          = CameraCallKind::None;
    uint8_t        arg0          = 0u;
    uint8_t        arg1          = 0u;
    uint8_t        forwarded     = 0u;
    cf::GuardState missionState  = cf::GuardState::Unknown;
    cf::GuardState cutsceneState = cf::GuardState::Unknown;
    uint8_t        byte3F6       = 0u;
    uint8_t        byte3F7       = 0u;
    uint8_t        byte3F9       = 0u;
    uint8_t        flagsValid    = 0u;
    uint8_t        allowStop     = 0u;
    cf::GuardState swap          = cf::GuardState::Unknown;
    cf::JumpStory  jumpStory{};
    uint32_t       forceFlag     = 0u;
    uint32_t       argU32        = 0u;  // modeHash / behaviourId
    uint32_t       argU32_2      = 0u;  // mode (r9d)
    uint32_t       argU32_3      = 0u;  // arg5 ([rsp+0x28])
    uint32_t       stackDepth    = 0u;  // [camMgr+0x244]
    float          argFloat      = 0.0f; // blend (xmm2)
    uint64_t       camMgrPtr     = 0u;
    uint64_t       behavResPtr   = 0u;
    uint64_t       entityLo      = 0u;
    uint64_t       entityHi      = 0u;
    uint64_t       returnAddress = 0u;
    uint64_t       timestampMs   = 0u;
    uint64_t       seqOrder      = 0u;
};

// Fixed-capacity lock-free MPSC call log (drop-newest when full).
template <std::size_t Capacity>
class CameraCallLog {
public:
    void clear() noexcept {
        writeIdx_.store(0u, std::memory_order_release);
        dropped_.store(0u, std::memory_order_release);
        for (auto& ready : ready_) {
            ready.store(0u, std::memory_order_relaxed);
        }
    }

    void record(const CameraCallRecord& rec) noexcept {
        const uint32_t idx = writeIdx_.fetch_add(1u, std::memory_order_acq_rel);
        if (idx >= Capacity) {
            dropped_.fetch_add(1u, std::memory_order_relaxed);
            return;
        }
        slots_[idx] = rec;
        ready_[idx].store(1u, std::memory_order_release);
    }

    std::vector<CameraCallRecord> snapshot(uint32_t& droppedOut) const {
        droppedOut = dropped_.load(std::memory_order_acquire);
        const uint32_t rawCount = writeIdx_.load(std::memory_order_acquire);
        const std::size_t limit = (rawCount < Capacity) ? static_cast<std::size_t>(rawCount) : Capacity;
        std::vector<CameraCallRecord> out;
        out.reserve(limit);
        for (std::size_t i = 0u; i < limit; ++i) {
            if (ready_[i].load(std::memory_order_acquire) != 0u) {
                out.push_back(slots_[i]);
            }
        }
        return out;
    }

private:
    std::array<CameraCallRecord, Capacity>     slots_{};
    std::array<std::atomic<uint8_t>, Capacity> ready_{};
    std::atomic<uint32_t>                      writeIdx_{0u};
    std::atomic<uint32_t>                      dropped_{0u};
};

// Lock-free rolling ring buffer for continuous DevMode observer detours (overwrites oldest, zero locks/allocs).
// Capacity must be a power of two.
template <std::size_t Capacity>
class CameraCallRing {
    static_assert((Capacity & (Capacity - 1u)) == 0u && Capacity > 0u, "Capacity must be a power of two");

public:
    void clear() noexcept {
        writeCursor_.store(0u, std::memory_order_release);
        for (auto& slot : slots_) {
            slot.seq.store(0u, std::memory_order_release);
        }
    }

    void record(const CameraCallRecord& rec) noexcept {
        const uint64_t ticket  = writeCursor_.fetch_add(1u, std::memory_order_acq_rel);
        Slot& slot             = slots_[static_cast<std::size_t>(ticket & (Capacity - 1u))];
        const uint64_t lap     = ticket / Capacity;
        const uint64_t oddVer  = (lap * 2u) + 1u;
        const uint64_t evenVer = (lap * 2u) + 2u;
        uint64_t expected      = slot.seq.load(std::memory_order_acquire);
        // Ticket-lap seqlock: drop on exact-slot concurrent write or stale older-lap arrival
        // so we never spin in a hook detour and never clobber a newer wraparound lap.
        if ((expected & 1u) != 0u || expected >= oddVer) {
            return;
        }
        if (!slot.seq.compare_exchange_strong(expected, oddVer,
                                              std::memory_order_acq_rel,
                                              std::memory_order_acquire)) {
            return;
        }
        slot.rec          = rec;
        slot.rec.seqOrder = ticket + 1u;
        slot.seq.store(evenVer, std::memory_order_release);  // even = stable
    }

    std::vector<CameraCallRecord> snapshotWindow(uint64_t minTsMs,
                                                 uint64_t maxTsMs,
                                                 uint64_t& totalRecordedOut) const {
        totalRecordedOut = writeCursor_.load(std::memory_order_acquire);
        std::vector<CameraCallRecord> out;
        out.reserve(Capacity);
        for (std::size_t i = 0u; i < Capacity; ++i) {
            const Slot& slot = slots_[i];
            const uint64_t s1 = slot.seq.load(std::memory_order_acquire);
            if (s1 == 0u || (s1 & 1u) != 0u) continue;
            const CameraCallRecord copy = slot.rec;
            std::atomic_thread_fence(std::memory_order_acquire);
            const uint64_t s2 = slot.seq.load(std::memory_order_acquire);
            if (s1 != s2) continue;
            if (copy.timestampMs >= minTsMs && copy.timestampMs <= maxTsMs) {
                out.push_back(copy);
            }
        }
        std::sort(out.begin(), out.end(), [](const CameraCallRecord& a, const CameraCallRecord& b) {
            if (a.timestampMs != b.timestampMs) return a.timestampMs < b.timestampMs;
            return a.seqOrder < b.seqOrder;
        });
        return out;
    }

private:
    struct Slot {
        std::atomic<uint64_t> seq{0u};
        CameraCallRecord      rec{};
    };

    std::array<Slot, Capacity> slots_{};
    std::atomic<uint64_t>      writeCursor_{0u};
};

// Read-only memory snapshot of Americas 1.0.2.1 camera, director, and time-scale globals.
struct CameraMemoryDiag {
    bool      baseValid          = false;
    uintptr_t imageBase          = 0u;

    cf::GuardState missionState  = cf::GuardState::Unknown;
    bool      hasCharSwapFlag    = false;
    uint8_t   charSwapFlagByte   = 0u;

    bool      hasCamMgrPtr       = false;
    uintptr_t camMgrPtr          = 0u;
    cf::CamForceFlags flags{};
    bool      hasCamMgrWindow    = false;
    std::array<uint8_t, kCamMgrDumpSize> camMgrWindow{};

    // Verified CameraManager runtime internals (+0x230..+0x2B0)
    bool      hasCamMgrInternals = false;
    uintptr_t activeCamObjPtr    = 0u;  // [camMgr+0x230]
    uint32_t  behavStackDepth    = 0u;  // [camMgr+0x244]
    uintptr_t curBehavPtr        = 0u;  // [camMgr+0x250]
    uint32_t  authState          = 0u;  // [camMgr+0x258] (3=gameplay, 1=cinematic)
    uintptr_t behavHolderPtr     = 0u;  // [camMgr+0x298]
    bool      hasActiveBehavHash = false;
    uint32_t  activeBehavHash    = 0u;  // [[camMgr+0x298]]
    uintptr_t prevCamObjPtr      = 0u;  // [camMgr+0x2B0]

    bool      hasDirectorVariant = false;
    uint8_t   directorVariant    = 0u;
    bool      hasDirectorPtr     = false;
    uintptr_t directorPtr        = 0u;
    bool      hasDirectorVtbl    = false;
    uintptr_t directorVtbl       = 0u;
    uint64_t  directorVtblRva    = 0u;

    cf::TimeScaleSnapshot timeScale{};
    bool      hasTimeScaleLock   = false;
    uint8_t   timeScaleLockByte  = 0u;
    bool      hasClampMode       = false;
    uint32_t  clampMode          = 0u;
    bool      hasClampFloats     = false;
    std::array<float, 6> clampFloats{};
    bool      hasEffectListHead  = false;
    uintptr_t effectListHead     = 0u;
};

struct CameraDiagSnapshot {
    uint64_t             timestampMs             = 0u;
    bool                 devMode                 = false;
    bool                 storyLock               = true;
    bool                 storyBlocked            = false;
    bool                 cameraFixEligible       = false;
    bool                 cameraAnchorsMatched    = false;
    bool                 cameraDiagMatched       = false;
    bool                 vehicleDetourInstalled  = false;
    bool                 contextDetourInstalled  = false;
    bool                 headshotDetourInstalled = false;
    std::string          detourDetail{};
    std::string          detourFailureReason{};

    cf::Config           cfConfig{};
    cf::ControllerStats  cfStats{};
    uint32_t             exitAttemptsInShot      = 0u;
    bool                 wasRendering            = false;
    bool                 wasVehSuppressActive    = false;

    cf::ViseNativeCaps      nativeCaps{};
    cf::ExtendedCameraQuery queries{};
    cf::GuardState          cutsceneState        = cf::GuardState::Unknown;
    CameraMemoryDiag        mem{};
    std::string             contextCensus{}; // Frozen only at dump, trigger and end.
};

struct CameraMgrByteDiff {
    uint32_t offset   = 0u;
    uint8_t  oldValue = 0u;
    uint8_t  newValue = 0u;
};

struct CameraStateTransition {
    uint64_t                       timestampMs = 0u;
    std::string                    summary{};
    std::vector<CameraMgrByteDiff> camMgrDiffs{};
};

struct CameraTraceHookStatus {
    bool vehicleSetterObserved     = false;
    bool headshotObserved          = false;
    bool forceCinRenderHooked      = false;
    bool audioSlowmoActHooked      = false;
    bool audioSlowmoDeactHooked    = false;
    bool playBehaviourByIdHooked   = false;
    bool pushBehaviourStackHooked  = false;
    std::string forceCinRenderErr{};
    std::string audioSlowmoActErr{};
    std::string audioSlowmoDeactErr{};
    std::string playBehaviourByIdErr{};
    std::string pushBehaviourStackErr{};
};

enum class CameraRollingEvent : uint8_t {
    None          = 0,
    AutoTriggered = 1,
    ReadyToFlush  = 2,
};

struct CameraRollingReportBundle {
    bool                               isAuto        = false;
    uint64_t                           triggerMs     = 0u;
    uint64_t                           windowStartMs = 0u;
    uint64_t                           windowEndMs   = 0u;
    std::string                        triggerReason{};
    CameraDiagSnapshot                 triggerSnap{};
    CameraDiagSnapshot                 endSnap{};
    std::size_t                        preTickCount  = 0u;
    std::size_t                        postTickCount = 0u;
    std::vector<CameraStateTransition> transitions{};
};

// Pure auto-trigger detector (unit-testable offline).
// Fires on rising edge of: +0x3F9 bit 7 (SM4 activation), +0x3F6 bit 0 (cinRender),
// any SM1 class flag (+0x3F0..+0x3F5), or clampFloats[0] < 0.999f. Skips active story cutscenes.
bool detectCameraAutoTrigger(const CameraDiagSnapshot* prev,
                             const CameraDiagSnapshot& cur,
                             std::string& reasonOut);

bool isCameraEventStillActive(const CameraDiagSnapshot& snap) noexcept;

// Pure -10s .. +10s rolling pre-roll + post-roll camera capture state machine.
class CameraRollingCapture {
public:
    void reset() {
        preRing_.clear();
        postTicks_.clear();
        hasLastSample_   = false;
        capturing_       = false;
        isAutoCapture_   = false;
        triggerMs_       = 0u;
        postDeadlineMs_  = 0u;
        cooldownUntilMs_ = 0u;
        triggerReason_.clear();
        triggerSnap_     = {};
        preFrozen_.clear();
    }

    bool capturing() const noexcept { return capturing_; }
    bool isAutoCapture() const noexcept { return isAutoCapture_; }
    uint64_t triggerMs() const noexcept { return triggerMs_; }
    const std::string& triggerReason() const noexcept { return triggerReason_; }
    std::size_t preRollCount() const noexcept { return preRing_.size(); }

    uint32_t remainingSec(uint64_t nowMs) const noexcept {
        if (!capturing_ || postDeadlineMs_ <= nowMs) return 0u;
        return static_cast<uint32_t>((postDeadlineMs_ - nowMs + 999u) / 1000u);
    }

    CameraRollingEvent pushTick(const CameraDiagSnapshot& snap, bool allowAutoTrigger);
    bool triggerManual(const CameraDiagSnapshot& snap);
    bool takeReadyReport(CameraRollingReportBundle& out);
    bool forceFinishNow(const CameraDiagSnapshot& endSnap, CameraRollingReportBundle& out);

private:
    void prunePreRing(uint64_t nowMs);
    void beginCapture(const CameraDiagSnapshot& snap, bool isAuto, std::string reason);
    CameraRollingReportBundle buildBundle(const CameraDiagSnapshot& endSnap);

    std::deque<CameraDiagSnapshot>  preRing_{};
    CameraDiagSnapshot              lastSample_{};
    bool                            hasLastSample_   = false;

    bool                            capturing_       = false;
    bool                            readyToFlush_    = false;
    bool                            isAutoCapture_   = false;
    uint64_t                        triggerMs_       = 0u;
    uint64_t                        postDeadlineMs_  = 0u;
    uint64_t                        cooldownUntilMs_ = 0u;
    std::string                     triggerReason_{};
    CameraDiagSnapshot              triggerSnap_{};
    std::vector<CameraDiagSnapshot> preFrozen_{};
    std::vector<CameraDiagSnapshot> postTicks_{};
};

// Pure SEH-guarded read-only memory reader (zero mutations, zero native calls).
inline constexpr uint32_t kMaxCameraContexts = 64u;
std::string captureCameraContextCensus(const CameraDiagSnapshot& snap);
CameraMemoryDiag captureCameraMemoryDiag(uintptr_t imageBase) noexcept;

// Pure state-diff comparator used by the camera trace sampler and offline tests.
bool diffCameraSnapshots(const CameraDiagSnapshot& prev,
                         const CameraDiagSnapshot& cur,
                         CameraStateTransition& out);

// Human-readable report formatters for KuroCameraState_*.txt, KuroCameraTrace_*.txt, and KuroCameraAuto_*.txt.
std::string formatCameraStateReport(const CameraDiagSnapshot& snap,
                                    const std::vector<CameraCallRecord>& recentCalls);

std::string formatCameraTraceReport(const CameraDiagSnapshot& startSnap,
                                    const CameraDiagSnapshot& endSnap,
                                    const std::vector<CameraCallRecord>& calls,
                                    uint32_t droppedCalls,
                                    const std::vector<CameraStateTransition>& transitions,
                                    uint64_t durationMs,
                                    const CameraTraceHookStatus& hooks);

std::string formatCameraRollingReport(const CameraRollingReportBundle& bundle,
                                      const std::vector<CameraCallRecord>& calls,
                                      uint64_t totalRingCallsRecorded,
                                      const CameraTraceHookStatus& hooks);

}  // namespace kuro
