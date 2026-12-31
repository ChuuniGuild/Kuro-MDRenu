// test_ct.cpp -- Offline unit tests for Combat Trace Finder V2 (src/ct).
#include <windows.h>

#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "ct_ring.h"
#include "ct_rolling.h"
#include "ct_sites.h"
#include "ct_trace.h"

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(expr)                                                                         \
    do {                                                                                    \
        ++g_checks;                                                                         \
        if (!(expr)) {                                                                      \
            ++g_failures;                                                                   \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr);            \
        }                                                                                   \
    } while (0)

// ---------------------------------------------------------------------------
// 1. Site table integrity (10 focused forced-melee hooks C01..C10)
void testSiteTableAndClassifiers() {
    static_assert(ct::kCtSiteCount == 10u);
    constexpr uint8_t kExpectedArity[10] = { 2u, 7u, 3u, 2u, 2u, 3u, 2u, 2u, 5u, 4u };
    for (uint8_t i = 0u; i < ct::kCtSiteCount; ++i) {
        const auto& s = ct::kCtSites[i];
        CHECK(s.id == static_cast<uint8_t>(i + 1u));
        CHECK(s.code != nullptr && s.code[0] == 'C');
        CHECK(s.name != nullptr && s.name[0] != '\0');
        CHECK(s.rva != 0u && (s.rva & 0xFu) == 0u);
        CHECK(s.arity == kExpectedArity[i]);
        for (uint8_t j = i + 1u; j < ct::kCtSiteCount; ++j) {
            CHECK(s.id != ct::kCtSites[j].id);
            CHECK(s.rva != ct::kCtSites[j].rva);
        }
    }

    // Weapon class & entity target type classifiers
    CHECK(std::string(ct::classifyWeaponClassTag(ct::kWeaponHashUnarmed, 0u, false, false)) == "unarmed");
    CHECK(std::string(ct::classifyWeaponClassTag(0x11111111u, ct::kWeaponGroupUnarmed, false, false)) == "unarmed");
    CHECK(std::string(ct::classifyWeaponClassTag(0xA0F6D6A7u, 0x18D5FA97u, true, false)) == "gun");
    CHECK(std::string(ct::classifyWeaponClassTag(0x22222222u, ct::kWeaponGroupMelee, false, true)) == "melee");
    CHECK(std::string(ct::classifyWeaponClassTag(0x33333333u, ct::kWeaponGroupMelee, false, false)) == "melee");
    CHECK(std::string(ct::classifyWeaponClassTag(0x44444444u, 0x55555555u, false, false)) == "other");

    CHECK(std::string(ct::entityTargetTypeTag(3u)) == "ped");
    CHECK(std::string(ct::entityTargetTypeTag(2u)) == "veh");
    CHECK(std::string(ct::entityTargetTypeTag(4u)) == "obj");
    CHECK(std::string(ct::entityTargetTypeTag(0u)) == "unk");
}

// ---------------------------------------------------------------------------
// 2. Ring & lock-free transition throttle
void testRingAndThrottle() {
    ct::CtEventRing<4> ring;
    ct::CtEvent out{};
    CHECK(!ring.tryPop(out));
    for (uint32_t i = 1u; i <= 4u; ++i) {
        ct::CtEvent ev{};
        ev.kind = ct::CtEvt::MeleeEvent1Decide;
        ev.aux32 = i;
        CHECK(ring.tryPush(ev));
    }
    {
        ct::CtEvent overflow{};
        overflow.kind = ct::CtEvt::MeleeEvent1Decide;
        overflow.aux32 = 99u;
        CHECK(!ring.tryPush(overflow));
        CHECK(ring.droppedCount() == 1u);
    }
    for (uint32_t i = 1u; i <= 4u; ++i) {
        CHECK(ring.tryPop(out));
        CHECK(out.aux32 == i);
    }
    CHECK(!ring.tryPop(out));

    ct::AtomicTransitionThrottle<64> throttle;
    throttle.reset();
    CHECK(throttle.shouldEmit(0x1111ull, 0x01ull, 1000u, 250u));
    CHECK(!throttle.shouldEmit(0x1111ull, 0x01ull, 1120u, 250u));
    CHECK(throttle.shouldEmit(0x1111ull, 0x00ull, 1130u, 250u));
    CHECK(!throttle.shouldEmit(0x1111ull, 0x00ull, 1200u, 250u));
    CHECK(throttle.shouldEmit(0x1111ull, 0x00ull, 1260u, 250u));
}

// ---------------------------------------------------------------------------
// 3. Rolling window (manual -10s..+15s & auto -5s..+5s) + formatters + reload policy
void testRollingWindowAndReload() {
    ct::CombatRollingWindow win;
    win.pushEvent(1000u, "t=1000 | old_pruned");
    win.pushEvent(13000u, "t=13000 | manual_only_pre");
    win.pushEvent(17000u, "t=17000 | auto_and_manual_pre");
    win.pushEvent(20000u, "t=20000 | trigger_ev");
    CHECK(win.preBufferSize() == 3u);
    CHECK(!win.capturing());

    // Auto-grab keeps only -5s..+5s
    CHECK(win.triggerAuto(20000u, "auto_c04_strike", "gun_veh", "wpnClass=gun tgtType=2(veh)"));
    CHECK(win.capturing() && win.capturingAuto());
    CHECK(win.remainingSec(20000u) == 5u);
    win.pushEvent(22000u, "t=22000 | auto_post_1");
    ct::CombatWindowReport autoRep{};
    CHECK(!win.pollReady(24999u, autoRep, false));
    CHECK(win.pollReady(25000u, autoRep, false));
    CHECK(!win.capturing());
    CHECK(autoRep.isAuto && !autoRep.forcedEarly);
    CHECK(autoRep.fileTag == "gun_veh");
    CHECK(autoRep.preEvents.size() == 2u);  // 17000 and 20000 (13000 excluded from -5s window)
    CHECK(autoRep.postEvents.size() == 1u);

    // Manual grab keeps -10s..+15s + early flush
    CHECK(win.triggerManual(25000u, "hotkey"));
    CHECK(win.capturing() && !win.capturingAuto());
    CHECK(win.remainingSec(25000u) == 15u);
    win.pushEvent(26000u, "t=26000 | post_1");
    ct::CombatWindowReport rep{};
    CHECK(!win.pollReady(28000u, rep, false));
    CHECK(win.pollReady(28000u, rep, true));
    CHECK(!win.capturing());
    CHECK(!rep.isAuto && rep.forcedEarly);
    CHECK(rep.postEvents.size() == 1u);

    ct::CombatDiagCounters diag{};
    diag.siteHits[0] = 3u;
    diag.siteHits[5] = 12u;
    diag.snapCount = 4u;
    diag.throttledCount = 9u;
    const std::string body = ct::formatCombatWindowReport(
        autoRep, "deadbeef", 0x140000000ull, 10u, 10u, 0u, diag);
    CHECK(body.find("sites=10/10") != std::string::npos);
    CHECK(body.find("mode=auto trigger=auto_c04_strike") != std::string::npos);
    CHECK(body.find("# trigger_context: wpnClass=gun tgtType=2(veh)") != std::string::npos);
    CHECK(body.find("C06=gun_melee_divert(0x036B0490)") != std::string::npos);
    CHECK(body.find("C10=strike_queue_start(0x04646DD0)") != std::string::npos);
    CHECK(body.find("PRE-ROLL (-5s)") != std::string::npos);
    CHECK(body.find("POST-ROLL (+5s)") != std::string::npos);

    std::deque<std::string> tail{ "line1", "line2" };
    const std::string tailTxt = ct::formatCombatTailSnapshot(
        tail, "deadbeef", 0x140000000ull, 10u, 10u, 25000u, 0u, diag);
    CHECK(tailTxt.find("last 2 lines") != std::string::npos);
    CHECK(tailTxt.find("line2") != std::string::npos);

    using A = ct::CombatTraceReloadAction;
    CHECK(ct::planCombatTraceReload(false, false, false, false) == A::StayDormant);
    CHECK(ct::planCombatTraceReload(false, false, false, true)  == A::StayDormant);
    CHECK(ct::planCombatTraceReload(false, false, true,  true)  == A::RestartRequired);
    CHECK(ct::planCombatTraceReload(true,  true,  false, true)  == A::ShutdownToDormant);
    CHECK(ct::planCombatTraceReload(true,  true,  false, false) == A::ShutdownToDormant);
    CHECK(ct::planCombatTraceReload(true,  true,  true,  false) == A::ShutdownToDormant);
    CHECK(ct::planCombatTraceReload(true,  true,  true,  true)  == A::NoChange);
    CHECK(ct::planCombatTraceReload(true,  false, true,  true)  == A::RestartRequired);

    // Blocker 1: C04 strike transition predicate (bit-7 rising edge only)
    CHECK(ct::isC04StrikeTriggerTransition(0x00u, 0x80u));
    CHECK(ct::isC04StrikeTriggerTransition(0x00u, 0xA0u));
    CHECK(ct::isC04StrikeTriggerTransition(0x20u, 0x80u));
    CHECK(!ct::isC04StrikeTriggerTransition(0x80u, 0xA0u));
    CHECK(!ct::isC04StrikeTriggerTransition(0x80u, 0x00u));
    CHECK(!ct::isC04StrikeTriggerTransition(0x01u, 0x02u));
    CHECK(!ct::isC04StrikeTriggerTransition(0x00u, 0x00u));
    CHECK(!ct::isC04StrikeTriggerTransition(0x80u, 0x80u));

    // Blocker 3: Post-roll deadline bounds & early-flush cutoff
    {
        ct::CombatRollingWindow w;
        w.pushEvent(15000u, "pre_15s");
        CHECK(w.triggerManual(20000u, "deadline_test", "ctx"));
        CHECK(w.deadlineMs() == 35000u);
        w.pushEvent(25000u, "post_25s");
        w.pushEvent(35000u, "post_35s_exact");
        w.pushEvent(35001u, "post_35001_late");
        w.pushEvent(40000u, "post_40s_late");
        ct::CombatWindowReport dlRep;
        CHECK(w.pollReady(40000u, dlRep));
        CHECK(!dlRep.forcedEarly);
        CHECK(dlRep.postEvents.size() == 2u);
        CHECK(dlRep.postEvents[0].elapsedMs == 25000u);
        CHECK(dlRep.postEvents[1].elapsedMs == 35000u);

        // Early flush with cutoff=52000 must exclude post_53s
        CHECK(w.triggerManual(50000u, "early_cutoff_test", "ctx"));
        w.pushEvent(51000u, "post_51s");
        w.pushEvent(52000u, "post_52s_exact");
        w.pushEvent(53000u, "post_53s_after_keypress");
        ct::CombatWindowReport earlyRep;
        CHECK(w.pollReady(53500u, earlyRep, /*forceFlush=*/true, /*flushCutoffMs=*/52000u));
        CHECK(earlyRep.forcedEarly);
        CHECK(earlyRep.actualEndMs == 52000u);
        CHECK(earlyRep.postEvents.size() == 2u);
        CHECK(earlyRep.postEvents[0].elapsedMs == 51000u);
        CHECK(earlyRep.postEvents[1].elapsedMs == 52000u);
    }

    // Blocker 4: Out-of-order MPSC publication must not defeat pre-roll pruning
    {
        ct::CombatRollingWindow w;
        w.pushEvent(20000u, "ev_20s");
        w.pushEvent(5000u,  "ev_5s_stale_ooo");   // outside -10s of 20000 -> must be dropped
        w.pushEvent(19500u, "ev_19500_recent_ooo"); // inside -10s -> must be kept in timestamp order
        w.pushEvent(21000u, "ev_21s");
        CHECK(w.triggerManual(21000u, "ooo_test", "ctx"));
        ct::CombatWindowReport oooRep;
        CHECK(w.pollReady(21000u, oooRep, /*forceFlush=*/true, /*flushCutoffMs=*/21000u));
        CHECK(oooRep.preEvents.size() == 3u);
        CHECK(oooRep.preEvents[0].elapsedMs == 19500u);
        CHECK(oooRep.preEvents[1].elapsedMs == 20000u);
        CHECK(oooRep.preEvents[2].elapsedMs == 21000u);
    }
}

// ---------------------------------------------------------------------------
// 4. Exact-arity Windows x64 ABI tests for all 10 stubs (C01..C10!)
struct AbiRecorder {
    int calls[10]{};
    uint32_t c02Action = 0u;
    void*    c02Extra  = nullptr;
    uint32_t c02Arg5   = 0u;
    uint8_t  c02Arg6   = 0u;
    uint8_t  c02Arg7   = 0u;
    uint32_t c03Flag   = 0u;
    uint32_t c03Val    = 0u;
    uint8_t  c09Flag   = 0u;
    uint32_t c09Arg5   = 0u;
    uint32_t c10MoveId = 0u;
} g_abi{};

void fakeOrigC01(void*, void*) { ++g_abi.calls[0]; }
uint8_t fakeOrigC02(void*, void*, uint32_t actionId, void* extraPtr,
                    uint32_t arg5, uint8_t arg6, uint8_t arg7) {
    ++g_abi.calls[1];
    g_abi.c02Action = actionId;
    g_abi.c02Extra  = extraPtr;
    g_abi.c02Arg5   = arg5;
    g_abi.c02Arg6   = arg6;
    g_abi.c02Arg7   = arg7;
    return 1u;
}
void fakeOrigC03(void*, uint32_t flagId, uint32_t value) {
    ++g_abi.calls[2];
    g_abi.c03Flag = flagId;
    g_abi.c03Val  = value;
}
uint8_t g_c04WriteAfterByte = 0x80u;

void fakeOrigC04(void* task, void*) {
    ++g_abi.calls[3];
    if (task) {
        *(reinterpret_cast<uint8_t*>(task) + 0xA98u) = g_c04WriteAfterByte;
    }
}
uint64_t fakeOrigC05(void*, void**) {
    ++g_abi.calls[4];
    return 0xB2ull;
}
uint64_t fakeOrigC06(void*, void**, void*) {
    ++g_abi.calls[5];
    return 1ull;
}
uint64_t fakeOrigC07(void*, void**) {
    ++g_abi.calls[6];
    return 0x11Cull;
}
void fakeOrigC08(void*, void*) {
    ++g_abi.calls[7];
}
void* fakeOrigC09(void* newTask, void*, void*, uint8_t flag, uint32_t arg5) {
    ++g_abi.calls[8];
    g_abi.c09Flag = flag;
    g_abi.c09Arg5 = arg5;
    return newTask;
}
void fakeOrigC10(void* task, void*, void*, uint32_t moveId) {
    ++g_abi.calls[9];
    g_abi.c10MoveId = moveId;
    if (task) {
        *(reinterpret_cast<uint8_t*>(task) + 0xA98u) = 0xC0u;
    }
}

void testAllTenExactArityStubs() {
    g_abi = {};
    CHECK(ct::testing::bindSyntheticOriginals(
        &fakeOrigC01, &fakeOrigC02, &fakeOrigC03, &fakeOrigC04,
        &fakeOrigC05, &fakeOrigC06, &fakeOrigC07, &fakeOrigC08,
        &fakeOrigC09, &fakeOrigC10));

    alignas(16) uint8_t fakeTask[0xB00]{};
    alignas(16) uint8_t fakePed[0x100]{};
    alignas(16) uint8_t fakeTargetVeh[0x100]{};
    alignas(16) uint8_t fakeCtx[0x100]{};
    alignas(16) uint8_t fakeEng[0x100]{};
    void* pedRef = fakePed;

    *reinterpret_cast<uint64_t*>(fakeTask + 0x10u)   = reinterpret_cast<uint64_t>(fakePed);
    *reinterpret_cast<uint32_t*>(fakeTask + 0x18u)   = 0x06u;
    *reinterpret_cast<uint64_t*>(fakeTask + 0x128u)  = reinterpret_cast<uint64_t>(fakeEng);
    *reinterpret_cast<uint32_t*>(fakeTask + 0x130u)  = 0x5Au;
    *reinterpret_cast<uint32_t*>(fakeTask + 0x1A0u)  = 0xBEEF01u;
    *reinterpret_cast<uint64_t*>(fakeTask + 0x5F0u)  = reinterpret_cast<uint64_t>(fakeTargetVeh);
    *reinterpret_cast<uint32_t*>(fakeTask + 0x9E0u)  = 0xCAFE02u;
    *reinterpret_cast<uint8_t*>(fakeTask + 0xA30u)   = 0x03u;
    *reinterpret_cast<uint8_t*>(fakeTask + 0xA98u)   = 0x00u;

    *reinterpret_cast<uint32_t*>(fakePed + 0x9Cu)       = 0x00460001u;
    *reinterpret_cast<uint8_t*>(fakeTargetVeh + 0x30u)  = 2u;  // vehicle target type
    *reinterpret_cast<uint32_t*>(fakeTargetVeh + 0x9Cu) = 0x00990005u;
    *reinterpret_cast<uint32_t*>(fakeCtx + 0x60u)       = 0xDEAD03u;
    *reinterpret_cast<uint8_t*>(fakeCtx + 0xB0u)        = 0x07u;
    *reinterpret_cast<uint32_t*>(fakeEng + 0xB0u)       = 0x7777u;

    ct::CtEvent ev{};

    // C01
    reinterpret_cast<ct::FnMeleeDecide>(ct::testing::getStubPtr(0))(fakeTask, fakePed);
    CHECK(g_abi.calls[0] == 1 && ct::testing::popCapturedEventForTest(ev));
    CHECK(ev.kind == ct::CtEvt::MeleeDecide && ev.aux32 == 0x00460001u &&
          ev.f0 == 0x06u && ev.f1 == 0x5Au && (ev.f2 & 0xFFFFFFFFull) == 0xBEEF01u);

    // C02 (7 args!)
    void* extraCanary = reinterpret_cast<void*>(0x0000123456789AB0ull);
    const uint8_t c02Ret = reinterpret_cast<ct::FnMeleeActionStart>(ct::testing::getStubPtr(1))(
        fakePed, fakeCtx, 10u, extraCanary, 0x135u, 0u, 1u);
    CHECK(c02Ret == 1u && g_abi.calls[1] == 1);
    CHECK(g_abi.c02Action == 10u && g_abi.c02Extra == extraCanary &&
          g_abi.c02Arg5 == 0x135u && g_abi.c02Arg6 == 0u && g_abi.c02Arg7 == 1u);
    CHECK(ct::testing::popCapturedEventForTest(ev));
    CHECK(ev.kind == ct::CtEvt::MeleeActionStart && ev.flags == 1u && ev.aux32 == 10u &&
          static_cast<uint32_t>(ev.f0 & 0xFFFFFFFFu) == 0x135u &&
          static_cast<uint32_t>(ev.f2 >> 8u) == 0xDEAD03u && (ev.f2 & 0xFFu) == 0x07u);

    // C03
    reinterpret_cast<ct::FnMeleeBitsetSet>(ct::testing::getStubPtr(2))(fakePed, 60u, 1u);
    CHECK(g_abi.calls[2] == 1 && g_abi.c03Flag == 60u && g_abi.c03Val == 1u);
    CHECK(ct::testing::popCapturedEventForTest(ev));
    CHECK(ev.kind == ct::CtEvt::MeleeBitsetSet && ev.aux32 == 60u && ev.f1 == 1u);

    // C04 (flips +0xA98 0x00 -> 0x80 and reads vehicle target type = 2!)
    reinterpret_cast<ct::FnMeleeTaskReassert>(ct::testing::getStubPtr(3))(fakeTask, fakePed);
    CHECK(g_abi.calls[3] == 1 && ct::testing::popCapturedEventForTest(ev));
    CHECK(ev.kind == ct::CtEvt::MeleeTaskReassert && ev.flags == 1u &&
          ev.aux8 == 2u && ev.f0 == 0x0080u && ev.f1 == 0x7777u);

    // C05 (2 args, u64 return)
    const uint64_t c05Ret = reinterpret_cast<ct::FnCombatGate>(ct::testing::getStubPtr(4))(fakeTask, &pedRef);
    CHECK(c05Ret == 0xB2ull && g_abi.calls[4] == 1 && ct::testing::popCapturedEventForTest(ev));
    CHECK(ev.kind == ct::CtEvt::CombatGate && ev.aux32 == 0x00460001u && ev.f0 == 0xB2ull);

    // C06 (3 args, u64 return)
    const uint64_t c06Ret = reinterpret_cast<ct::FnGunMeleeDivert>(ct::testing::getStubPtr(5))(fakeTask, &pedRef, fakeCtx);
    CHECK(c06Ret == 1ull && g_abi.calls[5] == 1 && ct::testing::popCapturedEventForTest(ev));
    CHECK(ev.kind == ct::CtEvt::GunMeleeDivert && ev.flags == 1u && ev.aux32 == 0x00460001u && ev.f0 == 1ull);

    // C07 (2 args, u64 return)
    const uint64_t c07Ret = reinterpret_cast<ct::FnWeaponMeleeAttempt>(ct::testing::getStubPtr(6))(fakeTask, &pedRef);
    CHECK(c07Ret == 0x11Cull && g_abi.calls[6] == 1 && ct::testing::popCapturedEventForTest(ev));
    CHECK(ev.kind == ct::CtEvt::WeaponMeleeAttempt && ev.flags == 0u && ev.f0 == 0x11Cull);

    // C08 (2 args, void return: melee_event1_decide 0x04639FB0)
    reinterpret_cast<ct::FnMeleeEvent1Decide>(ct::testing::getStubPtr(7))(fakeTask, fakePed);
    CHECK(g_abi.calls[7] == 1 && ct::testing::popCapturedEventForTest(ev));
    CHECK(ev.kind == ct::CtEvt::MeleeEvent1Decide && ev.aux32 == 0x00460001u &&
          ev.f0 == 0x06u && ev.f1 == 0x5Au && (ev.f2 & 0xFFFFFFFFull) == 0xBEEF01u);

    // C09 (5 args, void* return)
    void* c09Ret = reinterpret_cast<ct::FnVt2TaskCtor>(ct::testing::getStubPtr(8))(fakeTask, fakeCtx, fakeEng, 1u, 0x42u);
    CHECK(c09Ret == fakeTask && g_abi.calls[8] == 1 && g_abi.c09Flag == 1u && g_abi.c09Arg5 == 0x42u);
    CHECK(ct::testing::popCapturedEventForTest(ev));
    CHECK(ev.kind == ct::CtEvt::Vt2TaskCtor && ev.aux32 == 0x00460001u && ev.aux8 == 1u && ev.f1 == 0x42u);

    // C10 (4 args, void return, reads moveId + target type 2 + post-a98 0xC0)
    reinterpret_cast<ct::FnStrikeQueueStart>(ct::testing::getStubPtr(9))(fakeTask, fakePed, fakeCtx, 0x19u);
    CHECK(g_abi.calls[9] == 1 && g_abi.c10MoveId == 0x19u && ct::testing::popCapturedEventForTest(ev));
    CHECK(ev.kind == ct::CtEvt::StrikeQueueStart && ev.aux32 == 0x00460001u &&
          ev.aux8 == 2u && ev.f0 == 0x19u && ev.flags == 0xC0u);

    ct::testing::unbindSyntheticOriginals();
}

// ---------------------------------------------------------------------------
// 5. Full bootstrap -> auto-grab + manual capture -> early flush -> shutdown
class FakeHookBackend final : public ct::IHookBackend {
public:
    bool     hasHooksCap          = true;
    int      failAtIndex          = -1;
    int      unregUnavailableLeft = 0;
    bool     unregAlwaysBusy      = false;
    int      regCount             = 0;
    int      unregCount           = 0;
    int      unregBusyCount       = 0;
    uint32_t nextId               = 100u;
    std::vector<uint64_t> registeredRvas;

    [[nodiscard]] bool hasHooks() const noexcept override { return hasHooksCap; }

    vise_status_t registerHook(const vise_hook_desc_v1& desc,
                               vise_handle_t* outHandle) noexcept override {
        if (failAtIndex >= 0 && regCount == failAtIndex) {
            return VISE_ERR_ALREADY_REGISTERED;
        }
        ++regCount;
        registeredRvas.push_back(desc.target_rva);
        if (desc.original) {
            // Wire synthetic originals for C04 so live auto-grab test can fire stubC04!
            if (desc.target_rva == ct::kCtSites[3].rva) {
                *desc.original = reinterpret_cast<void*>(&fakeOrigC04);
            } else {
                *desc.original = reinterpret_cast<void*>(static_cast<uintptr_t>(0x1000u + regCount));
            }
        }
        if (outHandle) {
            outHandle->id = nextId++;
            outHandle->generation = 1u;
        }
        return VISE_OK;
    }

    vise_status_t unregisterHook(vise_handle_t handle) noexcept override {
        if (handle.id == 0u) return VISE_ERR_NOT_FOUND;
        if (unregAlwaysBusy) {
            ++unregBusyCount;
            return VISE_ERR_UNAVAILABLE;
        }
        if (unregUnavailableLeft > 0) {
            --unregUnavailableLeft;
            ++unregBusyCount;
            return VISE_ERR_UNAVAILABLE;
        }
        ++unregCount;
        return VISE_OK;
    }
};

void testBootstrapAutoGrabAndTeardown() {
    const SIZE_T imgSize = mm::kExpectedPeImageSize;
    void* basePtr = VirtualAlloc(nullptr, imgSize, MEM_RESERVE, PAGE_NOACCESS);
    CHECK(basePtr != nullptr);
    if (!basePtr) return;

    auto commitAndWriteSite = [&](uint32_t rva, const uint8_t* bytes, std::size_t len) {
        uintptr_t page = (reinterpret_cast<uintptr_t>(basePtr) + rva) & ~static_cast<uintptr_t>(0xFFFu);
        void* ok = VirtualAlloc(reinterpret_cast<void*>(page), 0x2000u, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        CHECK(ok != nullptr);
        std::memcpy(reinterpret_cast<uint8_t*>(basePtr) + rva, bytes, len);
    };
    for (uint8_t i = 0u; i < ct::kCtSiteCount; ++i) {
        commitAndWriteSite(ct::kCtSites[i].rva, ct::kCtSites[i].bytes, 20u);
    }

    mm::TargetImageMatch target{};
    target.coreMatched = true;
    target.imageBase   = reinterpret_cast<uintptr_t>(basePtr);
    target.sizeOfImage = mm::kExpectedPeImageSize;
    target.coffStamp   = mm::kExpectedCoffStamp;
    CHECK(ct::matchesCombatTraceTargetPe(target));

    // Corroborated expanded mapped PE image (liquor worm Native PC Renderer) must pass; uncorroborated must fail closed
    mm::TargetImageMatch expTarget = target;
    expTarget.sizeOfImage         = 0x0B073000u;
    expTarget.originalImageSize   = mm::kExpectedPeImageSize;
    expTarget.expandedMappedImage = false;
    CHECK(!ct::matchesCombatTraceTargetPe(expTarget));
    expTarget.expandedMappedImage = true;
    CHECK(ct::matchesCombatTraceTargetPe(expTarget));

    const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / "kuro_ct_v2_test_out";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);

    // 5a. Dormant when opt-in disabled
    {
        FakeHookBackend fb;
        ct::CombatTraceOptions opts{};
        opts.enabled = false;
        opts.outDir  = tmpDir.wstring();
        const auto boot = ct::bootstrapCombatTrace(tmpDir.wstring(), target, fb, opts);
        CHECK(!boot.attempted && !boot.ok && fb.regCount == 0);
        CHECK(!ct::isCombatTraceActive());
    }

    // 5b. Fails closed when host lacks hooks capability
    {
        FakeHookBackend fb;
        fb.hasHooksCap = false;
        ct::CombatTraceOptions opts{};
        opts.enabled = true;
        opts.outDir  = tmpDir.wstring();
        const auto boot = ct::bootstrapCombatTrace(tmpDir.wstring(), target, fb, opts);
        CHECK(boot.attempted && !boot.ok && fb.regCount == 0);
    }

    // 5c. Fails closed on single-byte anchor mismatch (0 hooks registered)
    {
        uint8_t* p = reinterpret_cast<uint8_t*>(basePtr) + ct::kCtSites[5].rva;
        const uint8_t saved = p[7];
        p[7] ^= 0xFFu;
        FakeHookBackend fb;
        ct::CombatTraceOptions opts{};
        opts.enabled = true;
        opts.outDir  = tmpDir.wstring();
        const auto boot = ct::bootstrapCombatTrace(tmpDir.wstring(), target, fb, opts);
        CHECK(boot.attempted && !boot.ok && fb.regCount == 0);
        p[7] = saved;
    }

    // 5d. Mid-registration failure rolls back earlier hooks all-or-nothing
    {
        FakeHookBackend fb;
        fb.failAtIndex = 6;
        ct::CombatTraceOptions opts{};
        opts.enabled = true;
        opts.outDir  = tmpDir.wstring();
        const auto boot = ct::bootstrapCombatTrace(tmpDir.wstring(), target, fb, opts);
        CHECK(boot.attempted && !boot.ok);
        CHECK(fb.regCount == 6 && fb.unregCount == 6);
        CHECK(!ct::isCombatTraceActive());
    }

    // 5e. Clean 10/10 bootstrap -> live auto-grab on gun vs vehicle -> early flush -> manual grab -> clean shutdown
    {
        FakeHookBackend fb;
        ct::CombatTraceOptions opts{};
        opts.enabled  = true;
        opts.autoGrab = true;
        opts.outDir   = tmpDir.wstring();
        const auto boot = ct::bootstrapCombatTrace(tmpDir.wstring(), target, fb, opts);
        CHECK(boot.attempted && boot.ok && boot.hooksArmed && boot.sitesOk == 10u && boot.sitesTotal == 10u);
        CHECK(fb.regCount == 10 && ct::isCombatTraceActive() && ct::isCombatTraceAutoGrabEnabled());

        ct::CombatScriptSnapshot snap{};
        snap.pedLo            = 0xAABBCCDDull;
        snap.pedIdx           = 0x00460001u;
        snap.weaponHash       = 0xA0F6D6A7u;
        snap.weaponGroup      = 0x18D5FA97u;
        snap.interiorId       = 0;
        snap.actionCatByte    = 0x08u;
        snap.isGun            = true;
        snap.isMeleeWeapon    = false;
        snap.meleeCombat      = false;
        snap.meleeTargetValid = false;
        snap.wselDis0         = false;
        snap.wselDis1         = true;
        snap.wselQueried      = true;
        snap.restrictionValid = true;
        snap.piFiringByte     = 0x40u;
        snap.defensiveByte    = 0x20u;
        snap.tgtAreaLockMask  = 0x05u;
        snap.safezoneBan      = true;
        snap.raActive         = true;
        snap.raLifts          = 17u;
        ct::pushCombatScriptSnapshot(snap);
        Sleep(30u);

        // Negative C04 live tests (Blocker 1): 0x80->0xA0, 0x80->0x00, and 0x01->0x02 must NOT auto-trigger!
        alignas(16) uint8_t fakeTask[0xB00]{};
        alignas(16) uint8_t fakePed[0x100]{};
        alignas(16) uint8_t fakeVeh[0x100]{};
        *reinterpret_cast<uint32_t*>(fakePed + 0x9Cu)   = 0x00460001u;
        *reinterpret_cast<uint8_t*>(fakeVeh + 0x30u)    = 2u;  // vehicle!
        *reinterpret_cast<uint64_t*>(fakeTask + 0x5F0u) = reinterpret_cast<uint64_t>(fakeVeh);

        const auto c04Stub = reinterpret_cast<ct::FnMeleeTaskReassert>(ct::testing::getStubPtr(3));
        *reinterpret_cast<uint8_t*>(fakeTask + 0xA98u) = 0x80u;
        g_c04WriteAfterByte = 0xA0u;
        c04Stub(fakeTask, fakePed);
        *reinterpret_cast<uint8_t*>(fakeTask + 0xA98u) = 0x80u;
        g_c04WriteAfterByte = 0x00u;
        c04Stub(fakeTask, fakePed);
        *reinterpret_cast<uint8_t*>(fakeTask + 0xA98u) = 0x01u;
        g_c04WriteAfterByte = 0x02u;
        c04Stub(fakeTask, fakePed);
        Sleep(50u);
        CHECK(!ct::queryCombatTraceStatus().capturing);
        CHECK(ct::queryCombatTraceStatus().autoSaved == 0u);

        // Positive C04 live test: 0x00->0x80 targeting a vehicle (type 2) -> must auto-trigger KuroCombatAuto_*_gun_veh.txt!
        *reinterpret_cast<uint8_t*>(fakeTask + 0xA98u) = 0x00u;
        g_c04WriteAfterByte = 0x80u;
        c04Stub(fakeTask, fakePed);

        // Wait up to 500ms for writer to enter auto-capture state
        for (int tries = 0; tries < 25; ++tries) {
            if (ct::queryCombatTraceStatus().capturingAuto) break;
            Sleep(20u);
        }
        CHECK(ct::queryCombatTraceStatus().capturingAuto);

        // Flush auto-grab early via manual flush to keep the test fast
        CHECK(ct::requestCombatTraceManualGrabOrFlush("flush_auto") == ct::ManualGrabAction::FlushedEarly);
        for (int tries = 0; tries < 50; ++tries) {
            if (ct::queryCombatTraceStatus().autoSaved >= 1u) break;
            Sleep(20u);
        }
        const auto stAuto = ct::queryCombatTraceStatus();
        CHECK(stAuto.autoSaved == 1u && stAuto.totalSaved == 1u);
        CHECK(stAuto.lastSavedFile.find("KuroCombatAuto_") == 0u);
        CHECK(stAuto.lastSavedFile.find("_gun_veh.txt") != std::string::npos);

        // Toggle auto-grab OFF and run a standard manual F10 grab + flush
        ct::setCombatTraceAutoGrab(false);
        CHECK(!ct::isCombatTraceAutoGrabEnabled());
        CHECK(ct::requestCombatTraceManualGrabOrFlush("test_manual") == ct::ManualGrabAction::Started);
        Sleep(25u);
        CHECK(ct::requestCombatTraceManualGrabOrFlush("test_flush") == ct::ManualGrabAction::FlushedEarly);
        for (int tries = 0; tries < 50; ++tries) {
            if (ct::queryCombatTraceStatus().totalSaved >= 2u) break;
            Sleep(20u);
        }
        const auto stManual = ct::queryCombatTraceStatus();
        CHECK(stManual.totalSaved == 2u && stManual.autoSaved == 1u);
        CHECK(stManual.lastSavedFile.find("KuroCombatTrace_") == 0u);

        fb.unregUnavailableLeft = 4;
        const auto td = ct::shutdownCombatTrace();
        CHECK(td.attempted && td.allUnregistered && td.drained && td.writerJoined);
        CHECK(fb.unregBusyCount == 4 && fb.unregCount == 10);
        CHECK(!ct::isCombatTraceActive());

        const auto autoPath = tmpDir / stAuto.lastSavedFile;
        CHECK(std::filesystem::exists(autoPath));
        std::ifstream f(autoPath);
        std::ostringstream ss;
        ss << f.rdbuf();
        const std::string content = ss.str();
        CHECK(content.find("sites=10/10") != std::string::npos);
        CHECK(content.find("mode=auto trigger=auto_c04_strike") != std::string::npos);
        CHECK(content.find("cls=gun weap=0xA0F6D6A7 grp=0x18D5FA97") != std::string::npos);
        CHECK(content.find("tgtType=2(veh)") != std::string::npos);
        CHECK(content.find("piFire=0x40 def=0x20 tgtLock=0x5 szBan=1 ra=1 raLifts=17") != std::string::npos);
    }

    // 5e-2. Blocker 2 regression (fresh session with zero auto-grab cooldown):
    // manual grab queued BEHIND an eligible C04 0x00->0x80 auto-trigger must strictly win
    // and produce a manual KuroCombatTrace_*.txt report (autoSaved stays 0).
    {
        FakeHookBackend fb;
        ct::CombatTraceOptions opts{};
        opts.enabled  = true;
        opts.autoGrab = true;
        opts.outDir   = tmpDir.wstring();
        const auto boot = ct::bootstrapCombatTrace(tmpDir.wstring(), target, fb, opts);
        CHECK(boot.attempted && boot.ok && ct::isCombatTraceActive());

        ct::CombatScriptSnapshot snap{};
        snap.pedIdx     = 0x00460001u;
        snap.weaponHash = 0xA0F6D6A7u;
        snap.isGun      = true;
        ct::pushCombatScriptSnapshot(snap);
        Sleep(30u);

        alignas(16) uint8_t fakeTask[0xB00]{};
        alignas(16) uint8_t fakePed[0x100]{};
        alignas(16) uint8_t fakeVeh[0x100]{};
        *reinterpret_cast<uint32_t*>(fakePed + 0x9Cu)   = 0x00460001u;
        *reinterpret_cast<uint8_t*>(fakeVeh + 0x30u)    = 2u;
        *reinterpret_cast<uint64_t*>(fakeTask + 0x5F0u) = reinterpret_cast<uint64_t>(fakeVeh);
        *reinterpret_cast<uint8_t*>(fakeTask + 0xA98u)  = 0x00u;
        g_c04WriteAfterByte = 0x80u;

        // Pause writer so qualifying C04 event sits in ring BEFORE manual request arrives.
        ct::testing::setWriterPauseForTest(true);
        Sleep(25u);
        reinterpret_cast<ct::FnMeleeTaskReassert>(ct::testing::getStubPtr(3))(fakeTask, fakePed);
        CHECK(ct::requestCombatTraceManualGrabOrFlush("manual_priority") == ct::ManualGrabAction::Started);
        ct::testing::setWriterPauseForTest(false);

        for (int tries = 0; tries < 25; ++tries) {
            if (ct::queryCombatTraceStatus().capturing) break;
            Sleep(20u);
        }
        const auto stCap = ct::queryCombatTraceStatus();
        CHECK(stCap.capturing && !stCap.capturingAuto);
        CHECK(ct::requestCombatTraceManualGrabOrFlush("flush_priority") == ct::ManualGrabAction::FlushedEarly);
        for (int tries = 0; tries < 50; ++tries) {
            if (ct::queryCombatTraceStatus().totalSaved >= 1u) break;
            Sleep(20u);
        }
        const auto stDone = ct::queryCombatTraceStatus();
        CHECK(stDone.totalSaved == 1u && stDone.autoSaved == 0u);
        CHECK(stDone.lastSavedFile.find("KuroCombatTrace_") == 0u);
        {
            const auto manPath = tmpDir / stDone.lastSavedFile;
            CHECK(std::filesystem::exists(manPath));
            std::ifstream mf(manPath);
            std::ostringstream mss;
            mss << mf.rdbuf();
            CHECK(mss.str().find("mode=manual trigger=manual_priority") != std::string::npos);
        }

        const auto td = ct::shutdownCombatTrace();
        CHECK(td.attempted && td.allUnregistered && td.drained && td.writerJoined && !td.writerFaulted);
    }

    // 5f. Incomplete bootstrap rollback retains faulted non-dormant state and flags rollbackIncomplete
    {
        FakeHookBackend fb;
        fb.failAtIndex     = 3;
        fb.unregAlwaysBusy = true;
        ct::CombatTraceOptions opts{};
        opts.enabled = true;
        opts.outDir  = tmpDir.wstring();
        const auto boot = ct::bootstrapCombatTrace(tmpDir.wstring(), target, fb, opts);
        CHECK(boot.attempted && !boot.ok && boot.rollbackIncomplete);
        CHECK(fb.regCount == 3 && fb.unregCount == 0 && fb.unregBusyCount >= 3);
        const auto st = ct::queryCombatTraceStatus();
        CHECK(st.active && !st.hooksArmed && st.teardownFaulted);
        CHECK(!ct::isCombatTraceActive());

        fb.unregAlwaysBusy = false;
        const auto td = ct::shutdownCombatTrace();
        CHECK(td.attempted && td.allUnregistered && td.drained && td.writerJoined);
        CHECK(fb.unregCount == 3);
        const auto stAfter = ct::queryCombatTraceStatus();
        CHECK(!stAfter.active && !stAfter.teardownFaulted);
    }

    // 5g. Blocker 5 regression: std::bad_alloc inside writer thread is contained (no process terminate),
    // records diagnostic fault, disarms active state, and shuts down cleanly.
    {
        FakeHookBackend fb;
        ct::CombatTraceOptions opts{};
        opts.enabled  = true;
        opts.autoGrab = true;
        opts.outDir   = tmpDir.wstring();
        const auto boot = ct::bootstrapCombatTrace(tmpDir.wstring(), target, fb, opts);
        CHECK(boot.attempted && boot.ok && ct::isCombatTraceActive());

        ct::testing::setWriterFaultInjectionForTest(true);
        for (int tries = 0; tries < 50; ++tries) {
            if (ct::queryCombatTraceStatus().writerFaulted) break;
            Sleep(20u);
        }
        const auto stFault = ct::queryCombatTraceStatus();
        CHECK(stFault.writerFaulted && !stFault.hooksArmed);
        CHECK(!ct::isCombatTraceActive());
        CHECK(stFault.lastError.find("writer thread faulted") != std::string::npos);

        const auto td = ct::shutdownCombatTrace();
        CHECK(td.attempted && td.allUnregistered && td.drained && td.writerJoined && td.writerFaulted);
        CHECK(td.error.find("writer thread faulted") != std::string::npos);
        CHECK(fb.unregCount == 10);
        CHECK(!ct::queryCombatTraceStatus().active);
    }

    std::filesystem::remove_all(tmpDir, ec);
    VirtualFree(basePtr, 0u, MEM_RELEASE);
}

}  // namespace

int main() {
    testSiteTableAndClassifiers();
    testRingAndThrottle();
    testRollingWindowAndReload();
    testAllTenExactArityStubs();
    testBootstrapAutoGrabAndTeardown();

    std::printf("ct_tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
