#pragma once

#include <cstdint>
#include "config.h"
#include "game_api.h"
#include "input.h"
#include "loader_guard.h"

namespace pc2 {

enum class RagdollPhase {
    Idle,        // Not controlling ped ragdoll
    Pending,     // One task submitted; awaiting IS_PED_RAGDOLL == true (latched on quick tap)
    Active,      // Ragdoll confirmed live & Mouse3 held; applying camera-relative physics forces
    Settling,    // Mouse3 released; forces stopped; waiting for speed <= settleSpeed
    Observing,   // Body settled; observing IS_PED_RAGDOLL without claiming an engine get-up clip
    WaitRelease, // Pending timed out or drop cap exhausted; latched until Mouse3 is released
};

const char* phaseName(RagdollPhase p);

struct RagdollTelemetry {
    RagdollPhase phase               = RagdollPhase::Idle;
    bool         observedRagdoll     = false;
    float        observedSpeed       = 0.0f;
    uint32_t     submissionsThisHold = 0;
    uint32_t     dropReplacements    = 0;
    uint32_t     falseCutCount       = 0;
    bool         proofApplied        = false;
    bool         pendingRearm        = false;
};

// Ground-up on-foot ragdoll session engine built strictly on R98/R99 byte-verified Americas constraints:
// - Keeps generation-4 underlying ragdoll/settle behavior while using generation-5 controls.
// - Never uses a blind timer heartbeat (submissions append to a 32-slot list without deduping).
// - Latches WaitRelease on timeout or exhausted drop cap so holding Mouse3 never restarts a retry loop.
// - Latches quick Mouse3 taps through Pending (and adopts late-firing taps in Idle) -> Settling.
// - Never calls SET_PED_CAN_RAGDOLL(false) on Mouse3 key-up; waits for GET_ENTITY_SPEED to settle.
// - Preserves all pre-existing foreign entity proof bits via GET_ENTITY_PROOFS <-> SET_ENTITY_PROOFS bijection.
// - Leaves recovery honestly to the engine by default; N key is the explicit instant cut.
class RagdollSession {
public:
    void tick(IGameApi& api, const Config& cfg, const InputState& in, EntityRef ped, uint64_t nowMs);

    // Cleanly abort on vehicle entry, ped death/swap, or plugin shutdown (never snaps with FALSE).
    void abortWithoutSnap(IGameApi& api, const Config& cfg, uint64_t nowMs);

    // Populate / consume reload handoff fields for same-process reload recovery.
    void fillHandoff(ReloadHandoff& out) const;
    void recoverHandoff(IGameApi& api, const Config& cfg, const ReloadHandoff& h);

    RagdollPhase     phase() const { return phase_; }
    bool             isManaging() const { return phase_ != RagdollPhase::Idle; }
    RagdollTelemetry telemetry() const;

private:
    void startSession(IGameApi& api, const Config& cfg, EntityRef ped, uint64_t nowMs, bool alreadyRagdoll);
    bool submitOneRequest(IGameApi& api, const Config& cfg, EntityRef ped, uint64_t nowMs);
    void applyOnFootControls(IGameApi& api, const Config& cfg, const InputState& in, EntityRef ped, uint64_t nowMs);
    void enterSettling(IGameApi& api, const Config& cfg, uint64_t nowMs, float currentSpeed);
    void enterObserving(IGameApi& api, const Config& cfg, EntityRef ped, uint64_t nowMs);
    void enterWaitRelease(IGameApi& api, const Config& cfg, const char* reason);
    void performExplicitCut(IGameApi& api, const Config& cfg, EntityRef ped, uint64_t nowMs, const char* reason);
    void servicePendingRearm(IGameApi& api, const Config& cfg, EntityRef currentPed, uint64_t nowMs, bool forceNow);
    void syncProof(IGameApi& api, const Config& cfg, EntityRef ped);
    void restoreProofIfOwned(IGameApi& api);
    void resetToIdle(IGameApi& api);
    void logEvent(IGameApi& api, const Config& cfg, const char* msg);

    RagdollPhase phase_                  = RagdollPhase::Idle;
    EntityRef    subject_{};

    // Proof preservation (exact GET_ENTITY_PROOFS -> SET_ENTITY_PROOFS bijection)
    bool         proofOwned_             = false;
    EntityRef    proofEntity_{};
    int32_t      savedProofSetMask_      = 0;

    // Pending / submission tracking (strict one-outstanding rule)
    bool         taskQueued_             = false;
    bool         releasedWhilePending_   = false;
    uint64_t     pendingStartedAtMs_     = 0;
    uint64_t     lastSubmitAtMs_         = 0;
    uint32_t     falseReturnRetries_     = 0;
    uint32_t     submissionsThisHold_    = 0;
    uint32_t     dropReplacements_       = 0;
    uint64_t     lastDropAtMs_           = 0;

    // Late-firing tap adoption window (if a quick tap timed out in Pending then fired shortly after)
    bool         lateTapAdoptArmed_      = false;
    EntityRef    lateTapPed_{};
    uint64_t     lateTapUntilMs_         = 0;

    // Settling / Observing tracking
    uint64_t     settlingStartedAtMs_    = 0;
    uint64_t     settledSinceMs_         = 0;
    bool         belowSettleThreshold_   = false;
    uint64_t     observingStartedAtMs_   = 0;
    bool         blendFallbackFired_     = false;

    // Hop & re-arm tracking
    uint64_t     lastHopAtMs_            = 0;
    bool         pendingRearm_           = false;
    EntityRef    rearmPed_{};
    uint64_t     rearmDueAtMs_           = 0;

    // Telemetry
    bool         lastObservedRagdoll_    = false;
    float        lastObservedSpeed_      = 0.0f;
    uint32_t     totalFalseCuts_         = 0;
};

}  // namespace pc2
