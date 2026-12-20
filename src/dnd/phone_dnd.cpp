#include "phone_dnd.h"

#include <windows.h>

#include <cstdio>
#include <fstream>

namespace kuro::dnd {

namespace {

constexpr uint32_t kHandoffMagic   = 0x4B444E33u;  // "KDN3"
constexpr uint32_t kHandoffVersion = 1u;

struct HandoffDiskBlob {
    uint32_t magic;
    uint32_t version;
    DWORD    pid;
    uint32_t active;
    uint32_t engagedHash;
    uint32_t ownerThreadId;
    uint32_t generation;
};

std::wstring buildHandoffPath(const std::wstring& scopeName) {
    wchar_t tmpDir[MAX_PATH]{};
    const DWORD n = GetTempPathW(MAX_PATH, tmpDir);
    const std::wstring base = (n > 0u && n < MAX_PATH) ? std::wstring(tmpDir, n) : std::wstring(L".\\");
    const std::wstring suffix = scopeName.empty()
        ? (L"PID_" + std::to_wstring(GetCurrentProcessId()))
        : scopeName;
    return base + L"KuroMDRenu_dnd_handoff_" + suffix + L".bin";
}

void emitLog(std::string* logOut, const std::string& msg) {
    if (!logOut || msg.empty()) return;
    if (!logOut->empty()) {
        logOut->append(" | ");
    }
    logOut->append(msg);
}

std::string hex32(uint32_t v) {
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "0x%08X", v);
    return std::string(buf);
}

}  // namespace

bool isReservedGoalContextHash(uint32_t hash) noexcept {
    return hash == 0u ||
           hash == kIncomingCallsGoalContext ||
           hash == kOutgoingCallsGoalContext ||
           hash == kSpecialCallGoalContext ||
           hash == kPhoneLockGoalContext ||
           hash == kEngineMagicContextA ||
           hash == kEngineMagicContextB;
}

uint32_t deriveKuroDndParentHash(uint32_t generation) noexcept {
    // Deterministic Murmur3-style mix over kKuroDndBaseParentHash + generation;
    // generation 0 returns kKuroDndBaseParentHash directly.
    uint32_t step = generation;
    for (uint32_t attempt = 0u; attempt < 32u; ++attempt) {
        uint32_t h = kKuroDndBaseParentHash;
        if (step != 0u) {
            uint32_t x = kKuroDndBaseParentHash ^ (step * 0x9E3779B9u);
            x ^= x >> 16u;
            x *= 0x85EBCA6Bu;
            x ^= x >> 13u;
            x *= 0xC2B2AE35u;
            x ^= x >> 16u;
            h = x;
        }
        if (!isReservedGoalContextHash(h)) {
            return h;
        }
        ++step;
    }
    return kKuroDndBaseParentHash;
}

bool publishDndReloadHandoff(const PhoneDndReloadHandoff& handoff,
                             const std::wstring& scopeName) noexcept {
    try {
        const std::wstring path = buildHandoffPath(scopeName);
        if (handoff.empty()) {
            (void)DeleteFileW(path.c_str());
            return true;
        }
        HandoffDiskBlob blob{};
        blob.magic         = kHandoffMagic;
        blob.version       = kHandoffVersion;
        blob.pid           = GetCurrentProcessId();
        blob.active        = 1u;
        blob.engagedHash   = handoff.engagedHash;
        blob.ownerThreadId = handoff.ownerThreadId;
        blob.generation    = handoff.generation;

        const std::wstring tmpPath = path + L".tmp";
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(reinterpret_cast<const char*>(&blob), static_cast<std::streamsize>(sizeof(blob)));
        out.flush();
        if (!out.good()) {
            out.close();
            (void)DeleteFileW(tmpPath.c_str());
            return false;
        }
        out.close();
        if (!MoveFileExW(tmpPath.c_str(), path.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            (void)DeleteFileW(tmpPath.c_str());
            return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool takePendingDndReloadHandoff(PhoneDndReloadHandoff& out,
                                 const std::wstring& scopeName) noexcept {
    out = {};
    try {
        const std::wstring path = buildHandoffPath(scopeName);
        HandoffDiskBlob blob{};
        bool readOk = false;
        {
            std::ifstream in(path, std::ios::binary);
            if (in) {
                in.read(reinterpret_cast<char*>(&blob), static_cast<std::streamsize>(sizeof(blob)));
                readOk = in.good() || (in.gcount() == static_cast<std::streamsize>(sizeof(blob)));
            }
        }
        (void)DeleteFileW(path.c_str());
        if (!readOk ||
            blob.magic != kHandoffMagic ||
            blob.version != kHandoffVersion ||
            blob.pid != GetCurrentProcessId() ||
            blob.active == 0u ||
            blob.engagedHash == 0u ||
            blob.ownerThreadId == 0u ||
            isReservedGoalContextHash(blob.engagedHash)) {
            return false;
        }
        out.active        = true;
        out.engagedHash   = blob.engagedHash;
        out.ownerThreadId = blob.ownerThreadId;
        out.generation    = blob.generation;
        return true;
    } catch (...) {
        return false;
    }
}

void PhoneDndController::clearBackoff() noexcept {
    consecutiveCollisions_ = 0u;
    faulted_               = false;
    loggedDeactFailure_    = false;
    lastError_.clear();
}

PhoneDndReloadHandoff PhoneDndController::buildHandoff() const noexcept {
    PhoneDndReloadHandoff h{};
    if (state_ != PhoneDndState::Inactive && engagedHash_ != 0u && ownerThreadId_ != 0u) {
        h.active        = true;
        h.engagedHash   = engagedHash_;
        h.ownerThreadId = ownerThreadId_;
        h.generation    = generation_;
    }
    return h;
}

bool PhoneDndController::adoptHandoff(const PhoneDndReloadHandoff& handoff,
                                      std::string* logOut) {
    if (logOut) logOut->clear();
    if (handoff.empty() || isReservedGoalContextHash(handoff.engagedHash)) {
        return false;
    }
    if (state_ != PhoneDndState::Inactive) {
        return false;
    }
    state_              = PhoneDndState::PendingDeactivate;
    engagedHash_        = handoff.engagedHash;
    ownerThreadId_      = handoff.ownerThreadId;
    ownerScriptNameHash_ = 0u;
    generation_         = handoff.generation;
    loggedDeactFailure_ = false;
    emitLog(logOut,
            "adopted hot-reload DnD ctx=" + hex32(engagedHash_) +
                " owner tid=" + std::to_string(ownerThreadId_) +
                " gen=" + std::to_string(generation_));
    return true;
}

void PhoneDndController::tick(IPhoneDndGoalContextOps& ops,
                              const PhoneDndTickInput& input,
                              std::string* logOut) {
    if (logOut) logOut->clear();

    lastAvailable_ = ops.isAvailable();
    if (!lastAvailable_) {
        // Natives not yet probed or temporarily unavailable: fail closed without changing
        // engine state AND preserve any existing local ownership (state_/engagedHash_/
        // ownerThreadId_) so we still disarm cleanly once natives become available again.
        return;
    }

    // 1. Detect owning script thread termination (e.g. save reload / session restart).
    //    Verified in the pinned 1.0.2.1 executable: script kill (0x0159D6F0) calls the
    //    script cleanup hub (0x029D18B0 -> 0x029D1E10(scriptId)), which sweeps all six
    //    goal-context tables (0x07BC5D00..0x07BC5D58), deletes every context and child link
    //    owned by that script ID, and invokes the resume workers (0x029D3A60 / 0x029D4380 /
    //    0x029D43D0 -> gamemodes func_09B77D). Session shutdown (0x02A20F00) bulk-clears
    //    all six tables on SHUTDOWN_SESSION.
    if (state_ != PhoneDndState::Inactive && ownerThreadId_ != 0u) {
        const ThreadActiveQuery aliveQ = ops.queryScriptThreadActive(ownerThreadId_);
        if (aliveQ == ThreadActiveQuery::QueryFailed) {
            // Transient native-call error: NEVER treat invocation failure as owner death.
            // Preserve local ownership intact and retry on the next tick.
            return;
        }
        if (aliveQ == ThreadActiveQuery::Inactive) {
            const uint32_t oldTid  = ownerThreadId_;
            const uint32_t oldHash = engagedHash_;
            state_               = PhoneDndState::Inactive;
            engagedHash_         = 0u;
            ownerThreadId_       = 0u;
            ownerScriptNameHash_ = 0u;
            loggedDeactFailure_  = false;
            ++generation_;
            ++threadDeathsDetected_;
            emitLog(logOut,
                    "owner script thread " + std::to_string(oldTid) +
                        " ended (engine teardown cleaned ctx=" + hex32(oldHash) +
                        "); reset DnD state for fresh re-arm");
        }
    }

    const bool wantActive =
        input.enabled && !input.storyBlocked && input.inGameplay;
    if (!input.enabled && (faulted_ || consecutiveCollisions_ > 0u)) {
        clearBackoff();
    }

    // 2. Desired ACTIVE path.
    if (wantActive) {
        if (state_ == PhoneDndState::Active) {
            return;
        }
        if (state_ == PhoneDndState::PendingDeactivate) {
            // Re-enabled (or hot-reloaded with DnD still ON) while the original owner thread
            // and goal context are still live: resume Active without duplicate adds.
            state_              = PhoneDndState::Active;
            loggedDeactFailure_ = false;
            emitLog(logOut,
                    "resumed live DnD ctx=" + hex32(engagedHash_) +
                        " on owner tid=" + std::to_string(ownerThreadId_));
            return;
        }
        if (faulted_) {
            return;
        }

        const uint32_t curTid = ops.getCurrentScriptThreadId();
        if (curTid == 0u) {
            // TLS script record not present on this tick: fail closed and wait for a real script tick.
            return;
        }

        const uint32_t candidateHash = deriveKuroDndParentHash(generation_);
        if (!ops.addChildGoalContext(candidateHash, kIncomingCallsGoalContext, kGoalContextBlockMode)) {
            faulted_   = true;
            lastError_ = "MISC::_ADD_CHILD_GOAL_CONTEXT invocation failed";
            emitLog(logOut, "engage failed: " + lastError_);
            return;
        }

        uint32_t returnedHandle = 0u;
        if (!ops.activateGoalContext(candidateHash, returnedHandle)) {
            (void)ops.removeChildGoalContext(candidateHash, kIncomingCallsGoalContext);
            faulted_   = true;
            lastError_ = "MISC::ACTIVATE_GOAL_CONTEXT invocation failed";
            emitLog(logOut, "engage failed: " + lastError_);
            return;
        }

        if (returnedHandle == candidateHash) {
            state_                 = PhoneDndState::Active;
            engagedHash_           = candidateHash;
            ownerThreadId_         = curTid;
            ownerScriptNameHash_   = ops.getCurrentScriptNameHash();
            consecutiveCollisions_ = 0u;
            faulted_               = false;
            loggedDeactFailure_    = false;
            lastError_.clear();
            ++activations_;
            emitLog(logOut,
                    "engaged incoming-call DnD ctx=" + hex32(engagedHash_) +
                        " -> child=" + hex32(kIncomingCallsGoalContext) +
                        " mode=" + std::to_string(kGoalContextBlockMode) +
                        " tid=" + std::to_string(ownerThreadId_) +
                        " script=" + hex32(ownerScriptNameHash_));
            return;
        }

        // ACTIVATE returned 0 (already active) or an unexpected handle: clean up our child
        // link and advance generation deterministically.
        (void)ops.removeChildGoalContext(candidateHash, kIncomingCallsGoalContext);
        ++generation_;
        ++consecutiveCollisions_;
        if (consecutiveCollisions_ >= kMaxCollisionRetries) {
            faulted_   = true;
            lastError_ = "ACTIVATE_GOAL_CONTEXT did not echo parent hash after " +
                         std::to_string(kMaxCollisionRetries) + " attempts (last ret=" +
                         hex32(returnedHandle) + ")";
            emitLog(logOut, "engage halted: " + lastError_);
        } else {
            emitLog(logOut,
                    "ctx=" + hex32(candidateHash) + " returned " + hex32(returnedHandle) +
                        " (already active); advancing generation to " + std::to_string(generation_));
        }
        return;
    }

    // 3. Desired INACTIVE path (toggle OFF, Story Lock engaged, or out of gameplay).
    if (state_ == PhoneDndState::Inactive) {
        return;
    }

    const uint32_t curTid = ops.getCurrentScriptThreadId();
    if (curTid != 0u && curTid == ownerThreadId_) {
        // Exact owner match guaranteed: DEACTIVATE FIRST (walks child list and triggers
        // gamemodes resume callback func_09B77D). If DEACTIVATE fails, DO NOT call
        // REMOVE_CHILD and DO NOT drop local ownership — stay PendingDeactivate and retry
        // on the next owner-thread tick so the parent link is never orphaned!
        const uint32_t oldHash = engagedHash_;
        const uint32_t oldTid  = ownerThreadId_;
        if (!ops.deactivateGoalContext(oldHash)) {
            state_     = PhoneDndState::PendingDeactivate;
            lastError_ = "MISC::DEACTIVATE_GOAL_CONTEXT failed; retaining ownership for retry";
            ++deactivateRetries_;
            ++pendingDeactTicks_;
            if (!loggedDeactFailure_) {
                loggedDeactFailure_ = true;
                emitLog(logOut,
                        "deactivate failed for ctx=" + hex32(oldHash) +
                            " tid=" + std::to_string(oldTid) + "; keeping link and retrying");
            }
            return;
        }

        const bool remOk = ops.removeChildGoalContext(oldHash, kIncomingCallsGoalContext);
        state_               = PhoneDndState::Inactive;
        engagedHash_         = 0u;
        ownerThreadId_       = 0u;
        ownerScriptNameHash_ = 0u;
        loggedDeactFailure_  = false;
        ++deactivations_;
        if (!remOk) {
            // Context is already deactivated and resume callback fired; bump generation so a
            // future engage uses a fresh parent hash rather than appending a duplicate link.
            ++generation_;
            lastError_ = "MISC::_REMOVE_CHILD_GOAL_CONTEXT failed after deactivate; bumped generation";
            emitLog(logOut,
                    "disengaged ctx=" + hex32(oldHash) + " tid=" + std::to_string(oldTid) +
                        " with warning: " + lastError_);
        } else {
            lastError_.clear();
            emitLog(logOut,
                    "disengaged incoming-call DnD ctx=" + hex32(oldHash) +
                        " tid=" + std::to_string(oldTid) +
                        (input.storyBlocked ? " (Story Lock)" : " (OFF)"));
        }
        return;
    }

    // Different script thread than owner (still alive per step 1): defer disengage until the
    // owning script thread ticks (RichThreadPin returns to it on the next gameplay frame).
    if (state_ != PhoneDndState::PendingDeactivate) {
        state_ = PhoneDndState::PendingDeactivate;
        emitLog(logOut,
                "waiting for owner tid=" + std::to_string(ownerThreadId_) +
                    " (cur tid=" + std::to_string(curTid) + ") to disengage ctx=" +
                    hex32(engagedHash_));
    }
    ++pendingDeactTicks_;
}

PhoneDndStatus PhoneDndController::status() const {
    PhoneDndStatus s{};
    s.available             = lastAvailable_;
    s.state                 = state_;
    s.engagedHash           = engagedHash_;
    s.ownerThreadId         = ownerThreadId_;
    s.ownerScriptNameHash   = ownerScriptNameHash_;
    s.generation            = generation_;
    s.activations           = activations_;
    s.deactivations         = deactivations_;
    s.threadDeathsDetected  = threadDeathsDetected_;
    s.pendingDeactTicks     = pendingDeactTicks_;
    s.deactivateRetries     = deactivateRetries_;
    s.consecutiveCollisions = consecutiveCollisions_;
    s.faulted               = faulted_;
    s.lastError             = lastError_;
    return s;
}

}  // namespace kuro::dnd
