#pragma once

#include <cstdint>
#include <string_view>

#include "config.h"
#include "event_ring.h"
#include "types.h"

namespace cf {

struct VehicleHookResult {
    bool              forwardBool = false;
    VehicleHookAction action      = VehicleHookAction::PassThrough;
};

struct ContextGateResult {
    bool              clearBit0 = false;
    ContextGateAction action    = ContextGateAction::PassThroughDisabled;
};

// Pure policy helpers (unit-tested independently of host/OS).
// In Scope::FreeRoam, suppression is permitted ONLY when both missionState and
// cutsceneState are verified GuardState::Inactive. Active or Unknown fails closed.
bool isSuppressionPermitted(const Config& cfg,
                            GuardState missionState,
                            GuardState cutsceneState) noexcept;

VehicleHookResult evaluateVehicleHook(const Config& cfg,
                                      bool incomingBool,
                                      GuardState missionState,
                                      GuardState cutsceneState) noexcept;

// One atomic word keeps the script-thread result and its sample time inseparable.
// Zero means unpublished. Expire after 100 ms even when the script thread stalls.
struct JumpStory {
    GuardState cutscene = GuardState::Unknown;
    bool blocked = true;
    bool fresh = false;
    bool inVehicle = false;
};

constexpr uint64_t packJumpStory(uint64_t ms, GuardState cutscene, bool blocked, bool inVehicle) noexcept {
    return (ms << 5) | (inVehicle ? 16u : 0u) | 8u | (blocked ? 4u : 0u) | static_cast<uint8_t>(cutscene);
}

constexpr JumpStory unpackJumpStory(uint64_t word, uint64_t now) noexcept {
    const uint64_t ms = word >> 5;
    if (!(word & 8u) || now < ms || now - ms > 100u) return {};
    return {sanitizeGuardState(static_cast<uint8_t>(word & 3u)), (word & 4u) != 0u, true, (word & 16u) != 0u};
}

struct JumpGuards {
    uintptr_t verifiedBase = 0;
    uintptr_t caller = 0;
    uint32_t forceFlag = 0;
    GuardState swap = GuardState::Unknown;
    JumpStory story{};
};

// DevMode also needs disabled and falling edges for the candidate.
constexpr bool inspectContext(ContextTarget target, bool enabled, bool devMode,
                              uint8_t pre, uint8_t post) noexcept {
    if (target == ContextTarget::Other) return false;
    if (target == ContextTarget::JumpCandidate && devMode && ((pre ^ post) & kCamCtxFlagActiveBit0))
        return true;
    return enabled && (post & kCamCtxFlagActiveBit0) != 0u;
}

// Evaluates whether SM3 ContextUpdate (0x05069930) should have [ctx+0x34] bit 0 cleared
// after the original call returns. Respects Story Lock, per-class toggles (vehicle 0x8EDAEADB
// and combat 0xBAEE1CD8), script force bits (fail-closed if unreadable), and mid-shot safety
// (never strands an already-active shot that began with preBit0==1 before CameraFix turned ON).
ContextGateResult evaluateContextGate(const Config& cfg,
                                      uint32_t behavHash,
                                      bool hashValid,
                                      uint8_t preFlags,
                                      uint8_t postFlags,
                                      GuardState missionState,
                                      GuardState cutsceneState,
                                      const CamForceFlags& camFlags,
                                      const JumpGuards& jump = {}) noexcept;

// Abstract game bridge implemented by ViseBridge in production and fakes in offline tests.
class IGameBridge {
public:
    virtual ~IGameBridge() = default;

    virtual bool              isTargetMatched() const noexcept = 0;
    virtual bool              isVehicleDetourInstalled() const noexcept = 0;
    virtual bool              hasCinematicNatives() const noexcept = 0;
    virtual GuardState        readMissionState() const noexcept = 0;
    virtual GuardState        queryCutsceneState() = 0;
    virtual CamForceFlags     readCamForceFlags() const noexcept = 0;
    virtual TimeScaleSnapshot readTimeScale() const noexcept = 0;
    virtual bool              isCinematicCamRendering() = 0;
    virtual void              triggerCinematicCamExit() = 0;
    virtual void              clearVehicleCamBitOnce() = 0;
    virtual void              setCachedCutsceneState(GuardState state) noexcept = 0;
    virtual void              log(std::string_view message) = 0;
};

struct ControllerStats {
    uint64_t clearBitCalls         = 0u;
    uint64_t exitCalls             = 0u;
    uint64_t exitGuardedByForce    = 0u;
    uint64_t exitGuardedByOnFoot   = 0u;
    uint64_t exitSuppressedByCap   = 0u;
    uint64_t timeScaleTransitions  = 0u;
    uint64_t loggedHookEvents      = 0u;
    uint64_t rateLimitedHookEvents = 0u;
};

class CameraFixController {
public:
    explicit CameraFixController(const Config& initial = {}) noexcept;

    const Config& config() const noexcept { return cfg_; }
    void          setConfig(const Config& next, IGameBridge* bridge = nullptr);
    void          toggleEnabled(IGameBridge& bridge);

    // Script-tick update. Never installs or removes detours!
    void tick(IGameBridge& bridge, LockFreeEventRing<128u>& ring, uint64_t nowMs);

    const ControllerStats& stats() const noexcept { return stats_; }
    uint32_t               exitAttemptsInShot() const noexcept { return exitAttemptsInShot_; }
    bool                   wasVehicleSuppressActive() const noexcept { return prevVehicleSuppressActive_; }
    bool                   wasRendering() const noexcept { return prevRendering_; }

private:
    void drainHookEvents(IGameBridge& bridge, LockFreeEventRing<128u>& ring, uint64_t nowMs);
    void pollTimeScaleDiagnostics(IGameBridge& bridge,
                                  GuardState missionState,
                                  GuardState cutsceneState,
                                  const CamForceFlags& flags,
                                  bool rendering);
    void runDirectorBackstop(IGameBridge& bridge,
                             const CamForceFlags& flags,
                             bool suppressionPermitted,
                             uint64_t nowMs,
                             bool& renderingOut);

    Config          cfg_{};
    ControllerStats stats_{};

    bool     prevVehicleSuppressActive_ = false;
    bool     prevRendering_             = false;
    bool     prevForceGuardBlocked_     = false;
    bool     prevOnFootGuardBlocked_    = false;
    bool     loggedAttemptCap_          = false;
    uint32_t exitAttemptsInShot_        = 0u;
    uint64_t lastExitAttemptMs_         = 0u;
    bool     hasAttemptedInShot_        = false;

    bool  hasTimeScaleBaseline_ = false;
    float lastReqTimeScale_     = 1.0f;
    float lastEffTimeScale_     = 1.0f;

    // Rate limiter for hook-event log emission (max kMaxLogsPerWindow per 1000 ms).
    static constexpr uint32_t kMaxLogsPerWindow  = 16u;
    static constexpr uint64_t kLogWindowMs       = 1000u;
    uint64_t                  logWindowStartMs_  = 0u;
    uint32_t                  logsInWindow_      = 0u;
    uint64_t                  suppressedInWindow_ = 0u;
};

}  // namespace cf
