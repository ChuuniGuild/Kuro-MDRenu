#include "ragdoll_session.h"

#include <cstdio>

namespace pc2 {

namespace {

constexpr uint32_t kMaxFalseReturnRetries = 3;
constexpr uint32_t kFalseRetryIntervalMs  = 250;
constexpr uint32_t kLateTapAdoptWindowMs  = 3000;

}  // namespace

const char* phaseName(RagdollPhase p) {
    switch (p) {
        case RagdollPhase::Idle:        return "Idle";
        case RagdollPhase::Pending:     return "Pending";
        case RagdollPhase::Active:      return "Active";
        case RagdollPhase::Settling:    return "Settling";
        case RagdollPhase::Observing:   return "Observing";
        case RagdollPhase::WaitRelease: return "Stopped";
    }
    return "Unknown";
}

RagdollTelemetry RagdollSession::telemetry() const {
    RagdollTelemetry t{};
    t.phase               = phase_;
    t.observedRagdoll     = lastObservedRagdoll_;
    t.observedSpeed       = lastObservedSpeed_;
    t.submissionsThisHold = submissionsThisHold_;
    t.dropReplacements    = dropReplacements_;
    t.falseCutCount       = totalFalseCuts_;
    t.proofApplied        = proofOwned_;
    t.pendingRearm        = pendingRearm_;
    return t;
}

void RagdollSession::logEvent(IGameApi& api, const Config& cfg, const char* msg) {
    if (cfg.verboseLog) {
        api.log(msg);
    }
}

void RagdollSession::fillHandoff(ReloadHandoff& out) const {
    if (proofOwned_ && proofEntity_.valid()) {
        out.pedProofEntity       = proofEntity_;
        out.pedSavedProofSetMask = savedProofSetMask_;
        out.hasPedSavedProof     = true;
    }
    if (pendingRearm_ && rearmPed_.valid()) {
        out.pendingRearmPed = rearmPed_;
        out.hasPendingRearm = true;
    }
}

void RagdollSession::recoverHandoff(IGameApi& api, const Config& cfg, const ReloadHandoff& h) {
    if (h.hasPedSavedProof && h.pedProofEntity.valid() && api.entityExists(h.pedProofEntity)) {
        api.setEntityProofs(h.pedProofEntity, h.pedSavedProofSetMask, false);
        logEvent(api, cfg, "PlayerControl 2.1: restored leftover ped proofs from previous generation");
    }
    if (h.hasPendingRearm && h.pendingRearmPed.valid() && api.entityExists(h.pendingRearmPed)) {
        api.setPedCanRagdoll(h.pendingRearmPed, true);
        logEvent(api, cfg, "PlayerControl 2.1: completed leftover ragdoll re-arm from previous generation");
    }
}

void RagdollSession::syncProof(IGameApi& api, const Config& cfg, EntityRef ped) {
    // Handle live true -> false config reload immediately so proofs are never stranded.
    if (!cfg.impactProof) {
        restoreProofIfOwned(api);
        return;
    }
    if (!ped.valid() || !api.caps().getEntityProofs || !api.caps().setEntityProofs) {
        return;
    }
    if (proofOwned_ && proofEntity_ == ped) {
        return;
    }
    if (proofOwned_ && proofEntity_ != ped) {
        restoreProofIfOwned(api);
    }

    // Read current proofs first and convert via the byte-verified R99 bijection so we OR only
    // bit 3 (0x08 -> raw proof bit 2, collision) without clobbering pre-existing foreign proofs.
    const uint32_t currentGetMask = api.getEntityProofs(ped);
    savedProofSetMask_            = getProofsToSetMask(currentGetMask);
    api.setEntityProofs(ped, savedProofSetMask_ | kProofMaskCollisionOnly, false);
    proofOwned_  = true;
    proofEntity_ = ped;
}

void RagdollSession::restoreProofIfOwned(IGameApi& api) {
    if (!proofOwned_) return;
    if (proofEntity_.valid() && api.entityExists(proofEntity_)) {
        api.setEntityProofs(proofEntity_, savedProofSetMask_, false);
    }
    proofOwned_        = false;
    proofEntity_       = {};
    savedProofSetMask_ = 0;
}

void RagdollSession::servicePendingRearm(IGameApi& api, const Config& cfg, EntityRef currentPed, uint64_t nowMs, bool forceNow) {
    if (!pendingRearm_) return;
    if (!forceNow && nowMs < rearmDueAtMs_) return;

    EntityRef target = rearmPed_.valid() ? rearmPed_ : currentPed;
    if (target.valid() && api.entityExists(target)) {
        // TRUE only writes 2 from 0 and is a byte-verified no-op from nonzero nibbles (0x144BE1B40).
        api.setPedCanRagdoll(target, true);
        logEvent(api, cfg, "PlayerControl 2.1: sent SET_PED_CAN_RAGDOLL(TRUE) re-arm after explicit cut");
    }
    pendingRearm_ = false;
    rearmPed_     = {};
    rearmDueAtMs_ = 0;
}

void RagdollSession::resetToIdle(IGameApi& api) {
    restoreProofIfOwned(api);
    phase_                = RagdollPhase::Idle;
    subject_              = {};
    taskQueued_           = false;
    releasedWhilePending_ = false;
    pendingStartedAtMs_   = 0;
    lastSubmitAtMs_       = 0;
    falseReturnRetries_   = 0;
    submissionsThisHold_  = 0;
    dropReplacements_     = 0;
    lastDropAtMs_         = 0;
    settlingStartedAtMs_  = 0;
    settledSinceMs_       = 0;
    belowSettleThreshold_ = false;
    observingStartedAtMs_ = 0;
    blendFallbackFired_   = false;
}

void RagdollSession::enterWaitRelease(IGameApi& api, const Config& cfg, const char* reason) {
    restoreProofIfOwned(api);
    phase_                = RagdollPhase::WaitRelease;
    taskQueued_           = false;
    releasedWhilePending_ = false;
    char buf[160];
    std::snprintf(buf, sizeof(buf),
                  "PlayerControl 2.1: %s -> waiting for Mouse3 release (no further submits)", reason);
    logEvent(api, cfg, buf);
}

void RagdollSession::abortWithoutSnap(IGameApi& api, const Config& cfg, uint64_t nowMs) {
    servicePendingRearm(api, cfg, subject_, nowMs, true);
    lateTapAdoptArmed_ = false;
    lateTapPed_        = {};
    if (phase_ != RagdollPhase::Idle) {
        logEvent(api, cfg, "PlayerControl 2.1: on-foot session cleared cleanly (no FALSE sent)");
    }
    resetToIdle(api);
}

bool RagdollSession::submitOneRequest(IGameApi& api, const Config& cfg, EntityRef ped, uint64_t nowMs) {
    // Ensure ragdoll permission is armed (safe no-op if already nonzero).
    api.setPedCanRagdoll(ped, true);

    RagdollRequestParams params{};
    params.selector = static_cast<uint32_t>(cfg.requestClass);
    params.paramA   = -1;
    params.paramB   = -1;
    params.paramC   = 0;

    const bool accepted = api.requestRagdoll(ped, params);
    lastSubmitAtMs_ = nowMs;
    if (accepted) {
        taskQueued_ = true;
        submissionsThisHold_ += 1;
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "PlayerControl 2.1: submitted ragdoll request (class=0x%08X, count=%u)",
                      params.selector, submissionsThisHold_);
        logEvent(api, cfg, buf);
    } else {
        logEvent(api, cfg, "PlayerControl 2.1: ragdoll request returned FALSE (entity/alloc failure)");
    }
    return accepted;
}

void RagdollSession::startSession(IGameApi& api, const Config& cfg, EntityRef ped, uint64_t nowMs, bool alreadyRagdoll) {
    servicePendingRearm(api, cfg, ped, nowMs, true);

    lateTapAdoptArmed_    = false;
    lateTapPed_           = {};
    subject_              = ped;
    taskQueued_           = false;
    releasedWhilePending_ = false;
    pendingStartedAtMs_   = nowMs;
    lastSubmitAtMs_       = 0;
    falseReturnRetries_   = 0;
    submissionsThisHold_  = 0;
    dropReplacements_     = 0;
    lastDropAtMs_         = 0;
    settlingStartedAtMs_  = 0;
    settledSinceMs_       = 0;
    belowSettleThreshold_ = false;
    observingStartedAtMs_ = 0;
    blendFallbackFired_   = false;

    syncProof(api, cfg, ped);

    if (alreadyRagdoll) {
        phase_ = RagdollPhase::Active;
        logEvent(api, cfg, "PlayerControl 2.1: resumed active control on already-ragdolled ped (0 new submits)");
        return;
    }

    phase_ = RagdollPhase::Pending;
    submitOneRequest(api, cfg, ped, nowMs);
}

void RagdollSession::enterSettling(IGameApi& api, const Config& cfg, uint64_t nowMs, float currentSpeed) {
    phase_               = RagdollPhase::Settling;
    settlingStartedAtMs_ = nowMs;
    if (currentSpeed <= cfg.settleSpeed) {
        belowSettleThreshold_ = true;
        settledSinceMs_       = nowMs;
    } else {
        belowSettleThreshold_ = false;
        settledSinceMs_       = 0;
    }
    logEvent(api, cfg, "PlayerControl 2.1: Mouse3 released -> Settling (forces stopped, preserving limp momentum)");
}

void RagdollSession::enterObserving(IGameApi& api, const Config& cfg, EntityRef ped, uint64_t nowMs) {
    phase_                = RagdollPhase::Observing;
    observingStartedAtMs_ = nowMs;
    blendFallbackFired_   = false;

    if (cfg.unblockGetupOnSettle && ped.valid()) {
        // Opt-in probe: zeroes getup-block deadline [ragdollComp+0x198] (does not itself start a get-up clip).
        api.unblockPedGetup(ped);
        logEvent(api, cfg, "PlayerControl 2.1: body settled -> _UNBLOCK_PED_GETUP called, observing state (press N to cut if still limp)");
    } else {
        logEvent(api, cfg, "PlayerControl 2.1: body settled -> observing state (no FALSE sent; press N to cut if still limp)");
    }
}

void RagdollSession::performExplicitCut(IGameApi& api, const Config& cfg, EntityRef ped, uint64_t nowMs, const char* reason) {
    if (!ped.valid() || !api.entityExists(ped)) {
        resetToIdle(api);
        return;
    }

    if (cfg.unblockGetupOnSettle) {
        api.unblockPedGetup(ped);
    }

    // One FALSE (0x144BE1B40 runs 0.75s blend prepare then writes state 0), followed by one TRUE
    // re-arm after cutRearmMs (0..500 ms; runtime blend-vs-snap interaction remains unverified).
    api.setPedCanRagdoll(ped, false);
    totalFalseCuts_ += 1;

    char buf[160];
    std::snprintf(buf, sizeof(buf),
                  "PlayerControl 2.1: explicit cut (%s) -> sent one FALSE, re-arm in %u ms",
                  reason, cfg.cutRearmMs);
    logEvent(api, cfg, buf);

    pendingRearm_ = true;
    rearmPed_     = ped;
    rearmDueAtMs_ = nowMs + cfg.cutRearmMs;
    if (cfg.cutRearmMs == 0) {
        servicePendingRearm(api, cfg, ped, nowMs, true);
    }

    lateTapAdoptArmed_ = false;
    resetToIdle(api);
}

void RagdollSession::applyOnFootControls(IGameApi& api, const Config& cfg, const InputState& in, EntityRef ped, uint64_t nowMs) {
    if (in.freezeHeld) {
        api.setEntityVelocity(ped, {0.0f, 0.0f, 0.0f});
        return;
    }

    const Vec3 camRot = api.gameplayCamRot();
    const float yawRad = cfg.camRotDegrees ? degreesToRadians(camRot.z) : camRot.z;
    const CameraBasis basis = horizontalBasisFromYaw(yawRad);

    Vec3 wish{};
    if (in.forwardHeld) wish = wish + basis.forward;
    if (in.backHeld)    wish = wish - basis.forward;
    if (in.rightHeld)   wish = wish + basis.right;
    if (in.leftHeld)    wish = wish - basis.right;
    wish = normalizeSafe(wish);

    // Generation-5 stacked speed multipliers: Shift (x3), Ctrl (x10), Shift+Ctrl (x30), plus optional slow.
    float scale = 1.0f;
    if (in.fastHeld)  scale *= cfg.footFastScale;
    if (in.turboHeld) scale *= cfg.footTurboScale;
    if (in.slowHeld)  scale *= cfg.footSlowScale;

    Vec3 force = wish * (cfg.footBaseForce * scale);
    if (in.upHeld)   force.z += cfg.footVertForce * scale;
    if (in.downHeld) force.z -= cfg.footVertForce * scale;

    if (in.hopPressed && cfg.footHopForce > 0.0f && (nowMs - lastHopAtMs_) >= cfg.footHopCooldown) {
        const bool inAir = api.isEntityInAir(ped);
        const float height = api.entityHeightAboveGround(ped);
        if (!inAir || height <= cfg.footHopMaxH) {
            force.z += cfg.footHopForce;
            lastHopAtMs_ = nowMs;
        }
    }

    if (force.lengthSq() > 1e-6f) {
        // 13-cell tail (bone=1, isDirRel=false, ignoreUpVec=false, isForceRel=true) verified against R99 handler.
        api.applyForce(ped, cfg.footForceType, force, {0.0f, 0.0f, 0.0f}, 1, false, false, true);
    }
}

void RagdollSession::tick(IGameApi& api, const Config& cfg, const InputState& in, EntityRef ped, uint64_t nowMs) {
    servicePendingRearm(api, cfg, ped, nowMs, false);

    if (!ped.valid() || !api.entityExists(ped) || api.isEntityDead(ped)) {
        lastObservedRagdoll_ = false;
        lastObservedSpeed_   = 0.0f;
        if (phase_ != RagdollPhase::Idle) {
            abortWithoutSnap(api, cfg, nowMs);
        }
        return;
    }

    if (phase_ != RagdollPhase::Idle && subject_ != ped) {
        abortWithoutSnap(api, cfg, nowMs);
    }

    // Live config disable (impactProof true -> false) restores saved proofs immediately.
    if (!cfg.impactProof && proofOwned_) {
        restoreProofIfOwned(api);
    }

    const bool liveRagdoll = api.isPedRagdoll(ped);
    const float speed      = api.entitySpeed(ped);
    lastObservedRagdoll_   = liveRagdoll;
    lastObservedSpeed_     = speed;

    // Explicit N emergency cut works in ANY phase (including Idle/WaitRelease if ped remained limp).
    if (in.cutPressed && liveRagdoll) {
        performExplicitCut(api, cfg, ped, nowMs, "user cut key");
        return;
    }

    switch (phase_) {
        case RagdollPhase::Idle: {
            // Adopt a late-firing tap if a queued request took longer than pendingTimeoutMs.
            if (lateTapAdoptArmed_) {
                if (nowMs > lateTapUntilMs_ || lateTapPed_ != ped) {
                    lateTapAdoptArmed_ = false;
                    lateTapPed_        = {};
                } else if (liveRagdoll && !in.activateHeld) {
                    lateTapAdoptArmed_ = false;
                    subject_           = ped;
                    syncProof(api, cfg, ped);
                    logEvent(api, cfg, "PlayerControl 2.1: adopted late-confirming tap into Settling");
                    enterSettling(api, cfg, nowMs, speed);
                    break;
                }
            }

            // Start a fresh session ONLY on a rising-edge press (prevents silent retry loops).
            if (in.activatePressed) {
                startSession(api, cfg, ped, nowMs, liveRagdoll);
                if (phase_ == RagdollPhase::Active && in.activateHeld) {
                    applyOnFootControls(api, cfg, in, ped, nowMs);
                }
            }
            break;
        }

        case RagdollPhase::WaitRelease: {
            if (!in.activateHeld) {
                logEvent(api, cfg, "PlayerControl 2.1: Mouse3 released after stop -> Idle");
                resetToIdle(api);
            }
            break;
        }

        case RagdollPhase::Pending: {
            if (!in.activateHeld) {
                releasedWhilePending_ = true;
            }

            if (liveRagdoll) {
                if (releasedWhilePending_) {
                    enterSettling(api, cfg, nowMs, speed);
                } else {
                    phase_ = RagdollPhase::Active;
                    logEvent(api, cfg, "PlayerControl 2.1: ragdoll observed live -> Active");
                    applyOnFootControls(api, cfg, in, ped, nowMs);
                }
                break;
            }

            // Retry ONLY if the native returned FALSE (nothing was queued). Never stack after TRUE!
            if (!taskQueued_ &&
                falseReturnRetries_ < kMaxFalseReturnRetries &&
                (nowMs - lastSubmitAtMs_) >= kFalseRetryIntervalMs) {
                falseReturnRetries_ += 1;
                submitOneRequest(api, cfg, ped, nowMs);
            }

            if ((nowMs - pendingStartedAtMs_) >= cfg.pendingTimeoutMs) {
                if (in.activateHeld) {
                    // Latched failure: NEVER re-enter Pending while Mouse3 stays held!
                    enterWaitRelease(api, cfg, "pending timeout without ragdoll confirmation");
                } else {
                    // Quick tap timed out before confirm: arm brief late-adoption window in Idle.
                    if (taskQueued_) {
                        lateTapAdoptArmed_ = true;
                        lateTapPed_        = ped;
                        lateTapUntilMs_    = nowMs + kLateTapAdoptWindowMs;
                    }
                    logEvent(api, cfg, "PlayerControl 2.1: tap pending timeout -> Idle (late-adoption armed)");
                    resetToIdle(api);
                }
            }
            break;
        }

        case RagdollPhase::Active: {
            if (!in.activateHeld) {
                if (liveRagdoll) {
                    enterSettling(api, cfg, nowMs, speed);
                } else {
                    logEvent(api, cfg, "PlayerControl 2.1: Mouse3 released while non-ragdoll -> Idle");
                    resetToIdle(api);
                }
                break;
            }

            if (!liveRagdoll) {
                // Observed drop while Mouse3 is still held: capped event-driven replacement.
                if (dropReplacements_ < cfg.maxDropReplacements) {
                    if ((nowMs - lastDropAtMs_) >= cfg.dropCooldownMs) {
                        dropReplacements_ += 1;
                        lastDropAtMs_ = nowMs;
                        taskQueued_   = false;
                        char buf[160];
                        std::snprintf(buf, sizeof(buf),
                                      "PlayerControl 2.1: observed ragdoll drop while held -> replacement %u/%u",
                                      dropReplacements_, cfg.maxDropReplacements);
                        logEvent(api, cfg, buf);
                        submitOneRequest(api, cfg, ped, nowMs);
                    }
                } else {
                    // Cap reached and ped is not ragdolling: do not claim Active while inert.
                    enterWaitRelease(api, cfg, "drop replacement cap reached while ped non-ragdoll");
                }
                break;
            }

            syncProof(api, cfg, ped);
            applyOnFootControls(api, cfg, in, ped, nowMs);
            break;
        }

        case RagdollPhase::Settling: {
            if (in.activateHeld) {
                if (liveRagdoll) {
                    phase_ = RagdollPhase::Active;
                    logEvent(api, cfg, "PlayerControl 2.1: Mouse3 re-held during Settling -> Active");
                    applyOnFootControls(api, cfg, in, ped, nowMs);
                } else {
                    startSession(api, cfg, ped, nowMs, false);
                }
                break;
            }

            if (!liveRagdoll) {
                logEvent(api, cfg, "PlayerControl 2.1: ragdoll state ended (IS_PED_RAGDOLL=false) during Settling -> Idle");
                resetToIdle(api);
                break;
            }

            if (speed <= cfg.settleSpeed) {
                if (!belowSettleThreshold_) {
                    belowSettleThreshold_ = true;
                    settledSinceMs_       = nowMs;
                }
                if ((nowMs - settledSinceMs_) >= cfg.settleHoldMs) {
                    enterObserving(api, cfg, ped, nowMs);
                    break;
                }
            } else {
                belowSettleThreshold_ = false;
                settledSinceMs_       = 0;
            }

            if ((nowMs - settlingStartedAtMs_) >= cfg.settleMaxMs) {
                logEvent(api, cfg, "PlayerControl 2.1: settle safety ceiling reached -> Observing");
                enterObserving(api, cfg, ped, nowMs);
            }
            break;
        }

        case RagdollPhase::Observing: {
            if (in.activateHeld) {
                if (liveRagdoll) {
                    phase_ = RagdollPhase::Active;
                    logEvent(api, cfg, "PlayerControl 2.1: Mouse3 re-held during Observing -> Active");
                    applyOnFootControls(api, cfg, in, ped, nowMs);
                } else {
                    startSession(api, cfg, ped, nowMs, false);
                }
                break;
            }

            if (!liveRagdoll) {
                logEvent(api, cfg, "PlayerControl 2.1: ragdoll state ended (IS_PED_RAGDOLL=false) during Observing -> Idle");
                resetToIdle(api);
                break;
            }

            const uint64_t elapsed = nowMs - observingStartedAtMs_;

            if (cfg.releaseMode == ReleaseMode::BlendAfterSettle) {
                if (!blendFallbackFired_ && elapsed >= cfg.engineWaitAfterSettleMs) {
                    blendFallbackFired_ = true;
                    performExplicitCut(api, cfg, ped, nowMs, "blend_after_settle timeout");
                }
            } else {
                // ReleaseMode::Natural (DEFAULT): NEVER auto-fire FALSE.
                if (elapsed >= cfg.naturalObserveMaxMs) {
                    logEvent(api, cfg, "PlayerControl 2.1: observation window ended with ped still limp (no FALSE sent; press N for explicit cut) -> Idle");
                    resetToIdle(api);
                }
            }
            break;
        }
    }
}

}  // namespace pc2
