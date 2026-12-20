// test_dnd.cpp -- Offline unit tests for Goal-Context Do Not Disturb (v3) controller,
// hot-reload handoff, and strict VISE native adapter ABI.
#include "dnd/phone_dnd.h"
#include "dnd/vise_phone_dnd_ops.h"

#include <cstdio>
#include <cstring>
#include <iostream>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

int g_checks = 0;
int g_fails  = 0;

void check(bool cond, const char* msg) {
    ++g_checks;
    if (!cond) {
        ++g_fails;
        std::cerr << "FAIL: " << msg << "\n";
    }
}

struct RecordedOp {
    std::string kind;
    uint32_t    a = 0u;
    uint32_t    b = 0u;
    uint32_t    c = 0u;
    uint32_t    tid = 0u;
};

// Realistic fake engine Goal-Context table enforcing owner-ID checks, child-link sets,
// active-parent sets, ACTIVATE return semantics, and script-thread termination cleanup
// (0x0159D6F0 -> 0x029D18B0 -> 0x029D1E10) byte-verified in the pinned 1.0.2.1 Americas executable.
struct FakeGoalContextEngine final : kuro::dnd::IPhoneDndGoalContextOps {
    bool     available     = true;
    uint32_t currentTid    = 100u;
    uint32_t currentScript = 0x12345678u;
    std::set<uint32_t> aliveThreads{100u, 200u, 300u};

    // parent -> {child, mode, ownerTid}
    struct ChildLink {
        uint32_t child = 0u;
        uint32_t mode  = 0u;
        uint32_t owner = 0u;
    };
    std::unordered_map<uint32_t, std::vector<ChildLink>> childLinks;
    // active parent -> ownerTid
    std::unordered_map<uint32_t, uint32_t> activeParents;
    // child -> active parents suspending it
    std::unordered_map<uint32_t, std::set<uint32_t>> suspendedBy;

    int suspendCallbacks = 0;
    int resumeCallbacks  = 0;
    uint32_t lastSuspendMode = 0u;

    bool failAddChild       = false;
    bool failActivate       = false;
    bool failDeactivate     = false;
    bool failRemoveChild    = false;
    bool failIsThreadActive = false;

    std::vector<RecordedOp> ops;

    bool isIncomingCallSuspended() const {
        auto it = suspendedBy.find(kuro::dnd::kIncomingCallsGoalContext);
        return it != suspendedBy.end() && !it->second.empty();
    }

    // Models engine script kill (0x0159D6F0 -> 0x029D18B0 -> 0x029D1E10(tid)):
    // removes every active parent and child link owned by `tid` and fires resume callbacks
    // when a child's active-parent set becomes empty.
    void killScriptThread(uint32_t tid) {
        aliveThreads.erase(tid);
        std::vector<uint32_t> ownedParents;
        for (const auto& [parent, owner] : activeParents) {
            if (owner == tid) ownedParents.push_back(parent);
        }
        for (uint32_t parent : ownedParents) {
            activeParents.erase(parent);
            auto lit = childLinks.find(parent);
            if (lit != childLinks.end()) {
                for (const auto& link : lit->second) {
                    auto sit = suspendedBy.find(link.child);
                    if (sit != suspendedBy.end() && sit->second.erase(parent) > 0u) {
                        if (sit->second.empty() && link.child == kuro::dnd::kIncomingCallsGoalContext) {
                            ++resumeCallbacks;
                        }
                    }
                }
            }
        }
        for (auto& [parent, vec] : childLinks) {
            for (auto it = vec.begin(); it != vec.end();) {
                if (it->owner == tid) {
                    it = vec.erase(it);
                } else {
                    ++it;
                }
            }
        }
    }

    bool isAvailable() const noexcept override { return available; }
    uint32_t getCurrentScriptThreadId() noexcept override { return currentTid; }
    kuro::dnd::ThreadActiveQuery queryScriptThreadActive(uint32_t tid) noexcept override {
        if (failIsThreadActive || tid == 0u) return kuro::dnd::ThreadActiveQuery::QueryFailed;
        return (aliveThreads.count(tid) != 0u)
            ? kuro::dnd::ThreadActiveQuery::Active
            : kuro::dnd::ThreadActiveQuery::Inactive;
    }
    uint32_t getCurrentScriptNameHash() noexcept override { return currentScript; }

    bool addChildGoalContext(uint32_t parentHash, uint32_t childHash, uint32_t mode) noexcept override {
        ops.push_back({"add_child", parentHash, childHash, mode, currentTid});
        if (failAddChild) return false;
        if (currentTid == 0u || parentHash == childHash) return true;  // engine silent bail
        childLinks[parentHash].push_back({childHash, mode, currentTid});
        if (activeParents.count(parentHash) != 0u) {
            auto& parents = suspendedBy[childHash];
            const bool wasEmpty = parents.empty();
            parents.insert(parentHash);
            if (wasEmpty && childHash == kuro::dnd::kIncomingCallsGoalContext) {
                ++suspendCallbacks;
                lastSuspendMode = mode;
            }
        }
        return true;
    }

    bool removeChildGoalContext(uint32_t parentHash, uint32_t childHash) noexcept override {
        ops.push_back({"remove_child", parentHash, childHash, 0u, currentTid});
        if (failRemoveChild) return false;
        if (currentTid == 0u) return true;
        auto it = childLinks.find(parentHash);
        if (it == childLinks.end()) return true;
        auto& vec = it->second;
        for (auto vit = vec.begin(); vit != vec.end(); ++vit) {
            if (vit->child == childHash) {
                if (vit->owner != currentTid) {
                    return true;  // engine enforces owner match; silent no-op
                }
                vec.erase(vit);
                break;
            }
        }
        return true;
    }

    bool activateGoalContext(uint32_t parentHash, uint32_t& returnedHandleOut) noexcept override {
        ops.push_back({"activate", parentHash, 0u, 0u, currentTid});
        returnedHandleOut = 0u;
        if (failActivate) return false;
        if (activeParents.count(parentHash) != 0u) {
            returnedHandleOut = 0u;  // already active
            return true;
        }
        activeParents[parentHash] = currentTid;
        returnedHandleOut = parentHash;
        auto it = childLinks.find(parentHash);
        if (it != childLinks.end()) {
            for (const auto& link : it->second) {
                auto& parents = suspendedBy[link.child];
                const bool wasEmpty = parents.empty();
                parents.insert(parentHash);
                if (wasEmpty && link.child == kuro::dnd::kIncomingCallsGoalContext) {
                    ++suspendCallbacks;
                    lastSuspendMode = link.mode;
                }
            }
        }
        return true;
    }

    bool deactivateGoalContext(uint32_t handle) noexcept override {
        ops.push_back({"deactivate", handle, 0u, 0u, currentTid});
        if (failDeactivate) return false;
        auto it = activeParents.find(handle);
        if (it == activeParents.end()) return true;
        if (it->second != currentTid) {
            return true;  // engine enforces owner == callerScriptId (silent no-op)
        }
        activeParents.erase(it);
        auto lit = childLinks.find(handle);
        if (lit != childLinks.end()) {
            for (const auto& link : lit->second) {
                auto sit = suspendedBy.find(link.child);
                if (sit != suspendedBy.end() && sit->second.erase(handle) > 0u) {
                    if (sit->second.empty() && link.child == kuro::dnd::kIncomingCallsGoalContext) {
                        ++resumeCallbacks;
                    }
                }
            }
        }
        return true;
    }
};

void testHashDerivationSafety() {
    check(!kuro::dnd::isReservedGoalContextHash(kuro::dnd::kKuroDndBaseParentHash),
          "base parent hash is not reserved");
    check(kuro::dnd::isReservedGoalContextHash(0u), "0 is reserved");
    check(kuro::dnd::isReservedGoalContextHash(kuro::dnd::kIncomingCallsGoalContext),
          "incoming calls hash is reserved");
    check(kuro::dnd::isReservedGoalContextHash(kuro::dnd::kOutgoingCallsGoalContext),
          "outgoing calls hash is reserved");
    check(kuro::dnd::isReservedGoalContextHash(kuro::dnd::kSpecialCallGoalContext),
          "special call hash is reserved");
    check(kuro::dnd::isReservedGoalContextHash(kuro::dnd::kPhoneLockGoalContext),
          "phone lock hash is reserved");
    check(kuro::dnd::isReservedGoalContextHash(kuro::dnd::kEngineMagicContextA),
          "engine magic A hash is reserved");
    check(kuro::dnd::isReservedGoalContextHash(kuro::dnd::kEngineMagicContextB),
          "engine magic B hash is reserved");

    check(kuro::dnd::deriveKuroDndParentHash(0u) == kuro::dnd::kKuroDndBaseParentHash,
          "generation 0 yields base parent hash");

    std::set<uint32_t> seen;
    for (uint32_t gen = 0u; gen < 1024u; ++gen) {
        const uint32_t h = kuro::dnd::deriveKuroDndParentHash(gen);
        check(!kuro::dnd::isReservedGoalContextHash(h), "derived hash must never be reserved");
        seen.insert(h);
    }
    check(seen.size() == 1024u, "first 1024 derived generations are unique");
}

void testNormalLifecycleAndExactOrdering() {
    FakeGoalContextEngine eng;
    kuro::dnd::PhoneDndController ctrl;
    std::string log;

    // Unavailable natives: fail closed
    eng.available = false;
    ctrl.tick(eng, {true, false, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::Inactive, "unavailable fails closed");
    check(eng.ops.empty(), "no native calls while unavailable");

    // Available, enabled OFF: stays inactive
    eng.available = true;
    ctrl.tick(eng, {false, false, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::Inactive, "enabled OFF stays inactive");
    check(eng.ops.empty(), "no native calls when disabled");

    // Available, enabled ON, free roam (live — no DevMode required): ADD_CHILD -> ACTIVATE exact order
    ctrl.tick(eng, {true, false, true}, &log);
    const auto s1 = ctrl.status();
    check(s1.state == kuro::dnd::PhoneDndState::Active, "engaged in free roam");
    check(s1.engagedHash == kuro::dnd::kKuroDndBaseParentHash, "engaged hash matches gen 0");
    check(s1.ownerThreadId == 100u, "recorded owner thread ID");
    check(s1.ownerScriptNameHash == 0x12345678u, "recorded owner script name hash");
    check(s1.activations == 1u && s1.deactivations == 0u, "activation count incremented");
    check(eng.isIncomingCallSuspended(), "incoming call goal context suspended");
    check(eng.suspendCallbacks == 1 && eng.lastSuspendMode == 2u, "suspend callback fired with mode 2");
    check(eng.ops.size() == 2u && eng.ops[0].kind == "add_child" && eng.ops[1].kind == "activate",
          "engage calls ADD_CHILD before ACTIVATE");
    check(eng.ops[0].b == kuro::dnd::kIncomingCallsGoalContext && eng.ops[0].c == 2u,
          "ADD_CHILD targets 0x61C1B6BF with mode 2");
    check(!log.empty(), "emitted engage log");

    // Transient IS_THREAD_ACTIVE query failure MUST NOT be treated as owner death!
    eng.failIsThreadActive = true;
    eng.ops.clear();
    ctrl.tick(eng, {false, false, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::Active &&
              ctrl.status().engagedHash == kuro::dnd::kKuroDndBaseParentHash &&
              ctrl.status().ownerThreadId == 100u &&
              ctrl.status().threadDeathsDetected == 0u,
          "IS_THREAD_ACTIVE QueryFailed preserves active hash/owner and never fakes owner death");
    check(eng.ops.empty(), "no native mutation on QueryFailed tick");
    eng.failIsThreadActive = false;
    ctrl.tick(eng, {false, false, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::Inactive && !eng.isIncomingCallSuspended(),
          "disengages cleanly once IS_THREAD_ACTIVE recovers");
    check(eng.resumeCallbacks == 1, "resume callback fired cleanly after QueryFailed recovery");

    // Re-engage, verify transient native unavailability also preserves ownership
    eng.ops.clear();
    ctrl.tick(eng, {true, false, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::Active, "re-engaged after QueryFailed recovery");

    // Transiently unavailable natives MUST preserve local ownership (never orphan handle!)
    eng.available = false;
    eng.ops.clear();
    ctrl.tick(eng, {false, false, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::Active &&
              ctrl.status().engagedHash == kuro::dnd::kKuroDndBaseParentHash &&
              ctrl.status().ownerThreadId == 100u,
          "transient native unavailability preserves local ownership instead of dropping it");
    check(eng.ops.empty(), "no native calls during unavailability");
    eng.available = true;
    ctrl.tick(eng, {false, false, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::Inactive && !eng.isIncomingCallSuspended(),
          "disengages cleanly once natives recover after transient unavailability");
    check(eng.resumeCallbacks == 2, "resume callback fired after availability recovery");

    // Re-engage, verify idempotent tick, then Story Lock disengage
    eng.ops.clear();
    ctrl.tick(eng, {true, false, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::Active, "re-engaged after recovery");
    eng.ops.clear();
    ctrl.tick(eng, {true, false, true}, &log);
    check(eng.ops.empty() && log.empty(), "steady-state active tick is idempotent");

    // Story Lock engages: DEACTIVATE -> REMOVE_CHILD exact order, resume callback fires!
    ctrl.tick(eng, {true, true, true}, &log);
    const auto s2 = ctrl.status();
    check(s2.state == kuro::dnd::PhoneDndState::Inactive, "disengaged on Story Lock");
    check(s2.engagedHash == 0u && s2.ownerThreadId == 0u, "cleared active handle and owner");
    check(s2.deactivations == 3u, "deactivation count incremented");
    check(!eng.isIncomingCallSuspended(), "incoming calls resumed on Story Lock");
    check(eng.resumeCallbacks == 3, "resume callback fired cleanly");
    check(eng.ops.size() == 2u && eng.ops[0].kind == "deactivate" && eng.ops[1].kind == "remove_child",
          "disengage calls DEACTIVATE before REMOVE_CHILD");
    check(eng.childLinks[kuro::dnd::kKuroDndBaseParentHash].empty(), "child link table cleaned (zero leak)");
}

void testFailedTeardownRetainsOwnershipAndRetries() {
    FakeGoalContextEngine eng;
    kuro::dnd::PhoneDndController ctrl;
    std::string log;

    eng.currentTid = 100u;
    ctrl.tick(eng, {true, false, true}, &log);
    const uint32_t h0 = ctrl.status().engagedHash;
    check(ctrl.status().state == kuro::dnd::PhoneDndState::Active && eng.isIncomingCallSuspended(),
          "engaged before teardown-failure test");

    // DEACTIVATE fails: MUST NOT call REMOVE_CHILD and MUST retain ownership for retry!
    eng.failDeactivate = true;
    eng.ops.clear();
    ctrl.tick(eng, {false, false, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::PendingDeactivate,
          "failed DEACTIVATE stays PendingDeactivate");
    check(ctrl.status().engagedHash == h0 && ctrl.status().ownerThreadId == 100u,
          "failed DEACTIVATE retains engagedHash and ownerThreadId");
    check(ctrl.status().deactivateRetries == 1u, "recorded deactivate retry count");
    check(eng.ops.size() == 1u && eng.ops[0].kind == "deactivate",
          "failed DEACTIVATE does NOT call REMOVE_CHILD (preserves child link for retry!)");
    check(!eng.childLinks[h0].empty() && eng.isIncomingCallSuspended(),
          "child link intact in engine while awaiting DEACTIVATE retry");

    // Second failed tick retries DEACTIVATE silently without log spam
    eng.ops.clear();
    ctrl.tick(eng, {false, false, true}, &log);
    check(ctrl.status().deactivateRetries == 2u && log.empty(), "second retry throttles duplicate log");
    check(eng.ops.size() == 1u && eng.ops[0].kind == "deactivate", "still only retries DEACTIVATE");

    // Clear fault -> retry succeeds cleanly with DEACTIVATE -> REMOVE_CHILD!
    eng.failDeactivate = false;
    eng.ops.clear();
    ctrl.tick(eng, {false, false, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::Inactive, "teardown succeeds on retry");
    check(!eng.isIncomingCallSuspended() && eng.resumeCallbacks == 1,
          "incoming calls cleanly resumed on retry");
    check(eng.ops.size() == 2u && eng.ops[0].kind == "deactivate" && eng.ops[1].kind == "remove_child",
          "retry executes DEACTIVATE then REMOVE_CHILD");
    check(eng.childLinks[h0].empty(), "child link removed cleanly after retry");

    // Now test REMOVE_CHILD failure after successful DEACTIVATE: incoming calls ARE resumed
    // and generation bumps so next engage uses a fresh hash without duplicate links!
    ctrl.tick(eng, {true, false, true}, &log);
    const uint32_t genBefore = ctrl.status().generation;
    eng.failRemoveChild = true;
    eng.ops.clear();
    ctrl.tick(eng, {false, false, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::Inactive, "disengaged after DEACTIVATE ok");
    check(!eng.isIncomingCallSuspended() && eng.resumeCallbacks == 2,
          "resume callback still fired when only REMOVE_CHILD failed");
    check(ctrl.status().generation == genBefore + 1u,
          "bumped generation after REMOVE_CHILD failure to avoid duplicate links");
}

void testCrossThreadOwnerDeferralAndResumeCancel() {
    FakeGoalContextEngine eng;
    kuro::dnd::PhoneDndController ctrl;
    std::string log;

    // Engage on thread 100
    eng.currentTid = 100u;
    ctrl.tick(eng, {true, false, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::Active && ctrl.status().ownerThreadId == 100u,
          "engaged on tid 100");

    // Story Lock triggers while VISE ticks on another thread 200 (tid 100 still alive!)
    eng.ops.clear();
    eng.currentTid = 200u;
    ctrl.tick(eng, {true, true, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::PendingDeactivate,
          "defers deactivate when ticked on non-owner thread");
    check(eng.ops.empty(), "does NOT call DEACTIVATE from wrong owner thread");
    check(eng.isIncomingCallSuspended(), "context remains tracked until owner ticks");

    // If wantActive turns back ON before owner ticks, resumes Active without duplicate calls
    ctrl.tick(eng, {true, false, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::Active,
          "re-enabling during PendingDeactivate returns to Active cleanly");
    check(eng.ops.empty(), "no duplicate ADD_CHILD/ACTIVATE on PendingDeactivate cancel");

    // Now toggle OFF on thread 200 -> PendingDeactivate, then thread 100 ticks -> clean disengage!
    ctrl.tick(eng, {false, false, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::PendingDeactivate, "enters PendingDeactivate");
    eng.currentTid = 100u;
    ctrl.tick(eng, {false, false, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::Inactive, "disengaged once owner tid 100 ticked");
    check(!eng.isIncomingCallSuspended() && eng.resumeCallbacks == 1,
          "owner-matched DEACTIVATE fired resume callback");
}

void testSaveReloadThreadDeathAndCollisionRecovery() {
    FakeGoalContextEngine eng;
    kuro::dnd::PhoneDndController ctrl;
    std::string log;

    // Engage on tid 100 (gen 0)
    eng.currentTid = 100u;
    ctrl.tick(eng, {true, false, true}, &log);
    const uint32_t hashGen0 = ctrl.status().engagedHash;
    check(ctrl.status().state == kuro::dnd::PhoneDndState::Active, "gen 0 active on tid 100");

    // Simulate engine script termination (0x0159D6F0 -> 0x029D18B0 -> 0x029D1E10):
    // old tid 100 is killed and engine sweeps its active parent + child link & fires resume!
    eng.killScriptThread(100u);
    check(eng.activeParents.count(hashGen0) == 0u && eng.childLinks[hashGen0].empty(),
          "engine script-kill cleanup removed old parent and child link");
    check(!eng.isIncomingCallSuspended() && eng.resumeCallbacks == 1,
          "engine script-kill cleanup fired resume callback");

    // New gameplay thread 300 ticks while DnD stays ON -> detects dead owner and cleanly re-arms
    eng.currentTid = 300u;
    eng.ops.clear();
    ctrl.tick(eng, {true, false, true}, &log);
    const auto sAfter = ctrl.status();
    check(sAfter.state == kuro::dnd::PhoneDndState::Active, "auto re-engaged on new thread after reload");
    check(sAfter.ownerThreadId == 300u, "new owner is tid 300");
    check(sAfter.generation == 1u && sAfter.engagedHash != hashGen0, "advanced generation after thread death");
    check(sAfter.threadDeathsDetected == 1u, "recorded thread death");
    check(eng.isIncomingCallSuspended() && eng.suspendCallbacks == 2,
          "re-armed incoming-call suppression on new gameplay thread");
    check(log.find("ended") != std::string::npos && log.find("engaged") != std::string::npos,
          "log preserves both thread-death recovery and re-arm messages");

    // Simulate ACTIVATE==0 collision on next engage (pre-existing hash in engine)
    ctrl.tick(eng, {false, false, true}, &log);  // disengage cleanly on tid 300
    const uint32_t nextCandidate = kuro::dnd::deriveKuroDndParentHash(ctrl.status().generation);
    eng.activeParents[nextCandidate] = 999u;
    eng.ops.clear();
    ctrl.tick(eng, {true, false, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::Inactive, "collision tick does not claim Active");
    check(ctrl.status().consecutiveCollisions == 1u, "collision counter incremented");
    check(eng.childLinks[nextCandidate].empty(), "cleaned up child link after ACTIVATE==0 collision");

    // Next tick uses bumped generation and succeeds!
    ctrl.tick(eng, {true, false, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::Active, "recovered on next generation after collision");
    check(ctrl.status().consecutiveCollisions == 0u, "collision counter reset on success");

    // Exhaust collision retries -> latches faulted, cleared by enabled=false
    ctrl.tick(eng, {false, false, true}, &log);
    for (uint32_t i = 0u; i < kuro::dnd::kMaxCollisionRetries; ++i) {
        const uint32_t h = kuro::dnd::deriveKuroDndParentHash(ctrl.status().generation);
        eng.activeParents[h] = 888u;
        ctrl.tick(eng, {true, false, true}, &log);
    }
    check(ctrl.status().faulted, "latches faulted after max collision retries");
    eng.ops.clear();
    ctrl.tick(eng, {true, false, true}, &log);
    check(eng.ops.empty(), "faulted controller does not spin native calls");
    ctrl.tick(eng, {false, false, true}, &log);
    check(!ctrl.status().faulted, "disabling DnD clears faulted backoff");
}

void testHotReloadHandoff() {
    const std::wstring scope = L"UNITTEST_DND_HANDOFF_V3";
    FakeGoalContextEngine eng;
    kuro::dnd::PhoneDndController gen1;
    std::string log;

    // Gen 1 engages on tid 100, then unloads via VISE_PLUGIN_SHUTDOWN (no invoke_native allowed!)
    eng.currentTid = 100u;
    gen1.tick(eng, {true, false, true}, &log);
    const auto h1 = gen1.buildHandoff();
    check(!h1.empty() && h1.engagedHash == kuro::dnd::kKuroDndBaseParentHash && h1.ownerThreadId == 100u,
          "buildHandoff captures active engagedHash and ownerThreadId");
    check(kuro::dnd::publishDndReloadHandoff(h1, scope), "published per-PID reload handoff blob");

    // Gen 2 reloads with DnD OFF -> adopts handoff and cleanly disarms on tid 100's first tick!
    kuro::dnd::PhoneDndReloadHandoff loaded{};
    check(kuro::dnd::takePendingDndReloadHandoff(loaded, scope), "consumed reload handoff blob once");
    check(loaded.engagedHash == h1.engagedHash && loaded.ownerThreadId == 100u, "handoff values round-trip");
    kuro::dnd::PhoneDndReloadHandoff secondRead{};
    check(!kuro::dnd::takePendingDndReloadHandoff(secondRead, scope), "handoff blob deleted on first take");

    kuro::dnd::PhoneDndController gen2;
    check(gen2.adoptHandoff(loaded, &log), "gen 2 adopts handoff");
    check(gen2.status().state == kuro::dnd::PhoneDndState::PendingDeactivate,
          "adopted handoff starts in PendingDeactivate");
    eng.ops.clear();
    gen2.tick(eng, {false, false, true}, &log);
    check(gen2.status().state == kuro::dnd::PhoneDndState::Inactive,
          "gen 2 cleanly disarmed inherited context when DnD is OFF");
    check(!eng.isIncomingCallSuspended() && eng.resumeCallbacks == 1,
          "gen 2 disarm fired resume callback on inherited context");
    check(eng.ops.size() == 2u && eng.ops[0].kind == "deactivate" && eng.ops[1].kind == "remove_child",
          "gen 2 disarm ran DEACTIVATE -> REMOVE_CHILD");

    // Now test Gen 3 reloading with DnD STILL ON -> seamlessly resumes Active with zero duplicate calls!
    gen2.tick(eng, {true, false, true}, &log);
    const auto h2 = gen2.buildHandoff();
    check(kuro::dnd::publishDndReloadHandoff(h2, scope), "published second reload handoff");
    kuro::dnd::PhoneDndReloadHandoff loaded2{};
    check(kuro::dnd::takePendingDndReloadHandoff(loaded2, scope), "consumed second reload handoff");
    kuro::dnd::PhoneDndController gen3;
    check(gen3.adoptHandoff(loaded2, &log), "gen 3 adopts handoff");
    eng.ops.clear();
    gen3.tick(eng, {true, false, true}, &log);
    check(gen3.status().state == kuro::dnd::PhoneDndState::Active && eng.ops.empty(),
          "gen 3 seamlessly adopted live context with zero duplicate native calls");
    // And gen 3 can still disarm it cleanly later!
    gen3.tick(eng, {false, false, true}, &log);
    check(gen3.status().state == kuro::dnd::PhoneDndState::Inactive && !eng.isIncomingCallSuspended(),
          "gen 3 later disarmed adopted context cleanly");
}

void testZeroTidAndNativeErrorsFailClosed() {
    FakeGoalContextEngine eng;
    kuro::dnd::PhoneDndController ctrl;
    std::string log;

    // tid == 0 (missing TLS script record): fail closed without native mutation
    eng.currentTid = 0u;
    ctrl.tick(eng, {true, false, true}, &log);
    check(ctrl.status().state == kuro::dnd::PhoneDndState::Inactive && eng.ops.empty(),
          "tid==0 fails closed without touching goal contexts");

    // ADD_CHILD native failure -> faulted, zero ACTIVATE call
    eng.currentTid   = 100u;
    eng.failAddChild = true;
    ctrl.tick(eng, {true, false, true}, &log);
    check(ctrl.status().faulted && eng.ops.size() == 1u && eng.ops[0].kind == "add_child",
          "ADD_CHILD failure faults before ACTIVATE");

    // ACTIVATE native failure -> best-effort REMOVE_CHILD cleanup
    ctrl.clearBackoff();
    eng.failAddChild = false;
    eng.failActivate = true;
    eng.ops.clear();
    ctrl.tick(eng, {true, false, true}, &log);
    check(ctrl.status().faulted, "ACTIVATE failure faults");
    check(eng.ops.size() == 3u && eng.ops[2].kind == "remove_child",
          "ACTIVATE failure cleans up child link");
}

// Fake vise_host_api_v1 to verify VisePhoneDndOps strict probe and exact argument counts/types/hashes.
struct FakeViseHostState {
    struct CallLog {
        uint64_t hash = 0u;
        uint32_t argCount = 0u;
        uint64_t args[4]{};
    };
    std::vector<CallLog> calls;
    bool wrongHashOnResolve   = false;
    bool missingNameOnResolve = false;
    bool failIsThreadInvoke   = false;
};

vise_status_t fakeQueryCap(void*, vise_str_view_t cap, int32_t* out) {
    if (!out) return VISE_ERR_INVALID_ARG;
    *out = (cap.data && cap.len == 7u && std::memcmp(cap.data, "natives", 7u) == 0) ? 1 : 0;
    return VISE_OK;
}

vise_status_t fakeResolveNative(void* ctx, vise_str_view_t name, uint64_t* outId) {
    auto* st = static_cast<FakeViseHostState*>(ctx);
    if (!outId || !name.data) return VISE_ERR_INVALID_ARG;
    const std::string s(name.data, name.len);
    if (st->missingNameOnResolve && s == "MISC::_ADD_CHILD_GOAL_CONTEXT") {
        return VISE_ERR_NOT_FOUND;
    }
    if (st->wrongHashOnResolve && s == "MISC::ACTIVATE_GOAL_CONTEXT") {
        *outId = 0xDEADBEEFull;
        return VISE_OK;
    }
    if (s == "MISC::ACTIVATE_GOAL_CONTEXT")          { *outId = kuro::dnd::kNativeActivateGoalContext; return VISE_OK; }
    if (s == "MISC::DEACTIVATE_GOAL_CONTEXT")        { *outId = kuro::dnd::kNativeDeactivateGoalContext; return VISE_OK; }
    if (s == "MISC::_ADD_CHILD_GOAL_CONTEXT")        { *outId = kuro::dnd::kNativeAddChildGoalContext; return VISE_OK; }
    if (s == "MISC::_REMOVE_CHILD_GOAL_CONTEXT")     { *outId = kuro::dnd::kNativeRemoveChildGoalContext; return VISE_OK; }
    if (s == "SCRIPT::GET_ID_OF_THIS_THREAD")        { *outId = kuro::dnd::kNativeGetIdOfThisThread; return VISE_OK; }
    if (s == "SCRIPT::IS_THREAD_ACTIVE")             { *outId = kuro::dnd::kNativeIsThreadActive; return VISE_OK; }
    if (s == "SCRIPT::GET_HASH_OF_THIS_SCRIPT_NAME") { *outId = kuro::dnd::kNativeGetHashOfThisScript; return VISE_OK; }
    return VISE_ERR_NOT_FOUND;
}

vise_status_t fakeInvokeNative(void* ctx, uint64_t nativeId, vise_native_ctx_v1* nctx) {
    auto* st = static_cast<FakeViseHostState*>(ctx);
    FakeViseHostState::CallLog entry{};
    entry.hash     = nativeId;
    entry.argCount = nctx->arg_count;
    for (uint32_t i = 0u; i < nctx->arg_count && i < 4u; ++i) {
        entry.args[i] = nctx->args[i];
    }
    st->calls.push_back(entry);

    if (nativeId == kuro::dnd::kNativeIsThreadActive && st->failIsThreadInvoke) {
        return VISE_ERR_INTERNAL;
    }

    nctx->return_count = 1u;
    if (nativeId == kuro::dnd::kNativeGetIdOfThisThread) {
        nctx->returns[0] = 77u;
    } else if (nativeId == kuro::dnd::kNativeIsThreadActive) {
        nctx->returns[0] = (nctx->args[0] == 77u && nctx->args[1] == 0u) ? 1u : 0u;
    } else if (nativeId == kuro::dnd::kNativeGetHashOfThisScript) {
        nctx->returns[0] = 0xAABBCCDDu;
    } else if (nativeId == kuro::dnd::kNativeActivateGoalContext) {
        nctx->returns[0] = nctx->args[0];  // echo parent hash
    } else {
        nctx->return_count = 0u;
    }
    return VISE_OK;
}

void testViseNativeAdapterAbi() {
    FakeViseHostState st{};
    vise_host_api_v1 api{};
    api.size                = sizeof(vise_host_api_v1);
    api.abi_major           = VISE_ABI_MAJOR;
    api.abi_minor           = VISE_ABI_MINOR;
    api.ctx                 = &st;
    api.query_capability    = &fakeQueryCap;
    api.resolve_native_name = &fakeResolveNative;
    api.invoke_native       = &fakeInvokeNative;

    // Missing native name (VISE_ERR_NOT_FOUND) MUST fail closed!
    st.missingNameOnResolve = true;
    kuro::dnd::VisePhoneDndOps missingOps{vise::Host(&api)};
    check(!missingOps.ensureProbed() && !missingOps.isAvailable(),
          "missing native name (VISE_ERR_NOT_FOUND) fails closed");
    st.missingNameOnResolve = false;

    // Hash mismatch fails closed
    st.wrongHashOnResolve = true;
    kuro::dnd::VisePhoneDndOps badOps{vise::Host(&api)};
    check(!badOps.ensureProbed() && !badOps.isAvailable(), "mismatched native hash fails closed");

    // Exact 1.0.2.1 hashes succeed and push verified argument counts
    st.wrongHashOnResolve = false;
    kuro::dnd::VisePhoneDndOps ops{vise::Host(&api)};
    check(ops.ensureProbed() && ops.isAvailable(), "valid 1.0.2.1 natives probe ready");

    check(ops.getCurrentScriptThreadId() == 77u, "GET_ID_OF_THIS_THREAD returns tid");
    check(ops.queryScriptThreadActive(77u) == kuro::dnd::ThreadActiveQuery::Active,
          "IS_THREAD_ACTIVE pushes 2 args (tid, false) and returns Active");
    check(ops.queryScriptThreadActive(99u) == kuro::dnd::ThreadActiveQuery::Inactive,
          "IS_THREAD_ACTIVE returns Inactive for dead thread");
    st.failIsThreadInvoke = true;
    check(ops.queryScriptThreadActive(77u) == kuro::dnd::ThreadActiveQuery::QueryFailed,
          "IS_THREAD_ACTIVE returns QueryFailed when invoke_native fails");
    st.failIsThreadInvoke = false;
    check(ops.getCurrentScriptNameHash() == 0xAABBCCDDu, "GET_HASH_OF_THIS_SCRIPT_NAME returns hash");
    check(ops.addChildGoalContext(0xD41C3505u, 0x61C1B6BFu, 2u), "ADD_CHILD_GOAL_CONTEXT ok");
    uint32_t retHandle = 0u;
    check(ops.activateGoalContext(0xD41C3505u, retHandle) && retHandle == 0xD41C3505u,
          "ACTIVATE_GOAL_CONTEXT echoes parent hash");
    check(ops.deactivateGoalContext(0xD41C3505u), "DEACTIVATE_GOAL_CONTEXT ok");
    check(ops.removeChildGoalContext(0xD41C3505u, 0x61C1B6BFu), "REMOVE_CHILD_GOAL_CONTEXT ok");

    check(st.calls.size() == 9u, "recorded all 9 native calls");
    check(st.calls[1].hash == kuro::dnd::kNativeIsThreadActive &&
              st.calls[1].argCount == 2u && st.calls[1].args[0] == 77u && st.calls[1].args[1] == 0u,
          "IS_THREAD_ACTIVE exact 2-arg ABI verified");
    check(st.calls[5].hash == kuro::dnd::kNativeAddChildGoalContext &&
              st.calls[5].argCount == 3u && st.calls[5].args[0] == 0xD41C3505u &&
              st.calls[5].args[1] == 0x61C1B6BFu && st.calls[5].args[2] == 2u,
          "ADD_CHILD exact 3-arg ABI verified");
    check(st.calls[6].hash == kuro::dnd::kNativeActivateGoalContext &&
              st.calls[6].argCount == 1u && st.calls[6].args[0] == 0xD41C3505u,
          "ACTIVATE exact 1-arg ABI verified");
    check(st.calls[7].hash == kuro::dnd::kNativeDeactivateGoalContext &&
              st.calls[7].argCount == 1u && st.calls[7].args[0] == 0xD41C3505u,
          "DEACTIVATE exact 1-arg ABI verified");
    check(st.calls[8].hash == kuro::dnd::kNativeRemoveChildGoalContext &&
              st.calls[8].argCount == 2u && st.calls[8].args[0] == 0xD41C3505u &&
              st.calls[8].args[1] == 0x61C1B6BFu,
          "REMOVE_CHILD exact 2-arg ABI verified");
}

}  // namespace

int main() {
    testHashDerivationSafety();
    testNormalLifecycleAndExactOrdering();
    testFailedTeardownRetainsOwnershipAndRetries();
    testCrossThreadOwnerDeferralAndResumeCancel();
    testSaveReloadThreadDeathAndCollisionRecovery();
    testHotReloadHandoff();
    testZeroTidAndNativeErrorsFailClosed();
    testViseNativeAdapterAbi();

    std::cout << "dnd_tests: " << g_checks << " checks, " << g_fails << " failures\n";
    return (g_fails == 0) ? 0 : 1;
}
