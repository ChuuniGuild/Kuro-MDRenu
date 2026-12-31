// test_pt.cpp -- PhoneTrace V3 unit & ABI regression tests:
// - Config parser, 3-site table invariants (H01, H06, H13)
// - Live x64 ABI stack-canary + register-canary tests on the ACTUAL Release-compiled stubs
//   (verifies ZERO writes above real parameter count, exact argument/float forwarding, exact RAX preservation,
//    and DnD veto behavior without calling original)
// - Lock-free MPSC ring, coherent AtomicDndContext seqlock under concurrent writer/reader load
// - Rolling -10s..+15s window (45s cap, 250ms extend throttle, strict START/EXTEND), tail snapshot formatter
// - No-rehook reload transition planner
// - Host-managed IHookBackend registration, rollback on collision, fail-closed on missing "hooks" capability,
//   PE identity / anchor gates, and verified teardown + crash-surviving KuroPhoneTail.txt flush.
#include <windows.h>

#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "../src/pt/pt_config.h"
#include "../src/pt/pt_ring.h"
#include "../src/pt/pt_rolling.h"
#include "../src/pt/pt_sha256.h"
#include "../src/pt/pt_sites.h"
#include "../src/pt/pt_trace.h"

namespace {

int g_fail = 0;

void check(bool cond, const char* what) {
    if (!cond) {
        std::printf("FAIL: %s\n", what);
        ++g_fail;
    }
}

// ---------------------------------------------------------------------------
// Live x64 ABI stack-canary + register-canary caller trampoline.
// Signature:
//   uint64_t callWithCanaries(void* stubFn, const uint64_t* regs4,
//                             uint32_t xmm2Bits, uint64_t* stack8InOut);
// Before calling stubFn:
//   - Copies stack8InOut[0..7] into [rsp+0x20..0x58] (= [callee_entry_rsp+0x28..0x60]).
//   - Loads xmm2 = float(xmm2Bits), rcx..r9 = regs4[0..3], r15 = 0x55AA123456789ABFull.
// After stubFn returns:
//   - Copies [rsp+0x20..0x58] back into stack8InOut[0..7] and checks r15 into stack8InOut[8].
//   - Returns stubFn's exact 64-bit RAX return value.
using CanaryCallerFn = uint64_t (*)(void* stubFn, const uint64_t* regs4,
                                    uint32_t xmm2Bits, uint64_t* stack9InOut);

void* buildCanaryCaller() {
    std::vector<uint8_t> c;
    auto emit = [&](std::initializer_list<uint8_t> bs) { c.insert(c.end(), bs.begin(), bs.end()); };

    // Prologue: push rbx, rbp, rsi, rdi, r12, r13, r14, r15; sub rsp, 0x88
    emit({0x53, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57});
    emit({0x48, 0x81, 0xEC, 0x88, 0x00, 0x00, 0x00});

    // mov r12, rcx (stubFn); mov r13, rdx (regs4); mov r14, r9 (stack9InOut)
    emit({0x49, 0x89, 0xCC});
    emit({0x49, 0x89, 0xD5});
    emit({0x4D, 0x89, 0xCE});

    // movd xmm2, r8d  -> 66 41 0F 6E D0
    emit({0x66, 0x41, 0x0F, 0x6E, 0xD0});

    // Copy 8 qwords from [r14 + i*8] to [rsp + 0x20 + i*8]
    for (uint8_t i = 0u; i < 8u; ++i) {
        const uint8_t srcOff = static_cast<uint8_t>(i * 8u);
        const uint8_t dstOff = static_cast<uint8_t>(0x20u + i * 8u);
        // mov rax, [r14 + srcOff]  -> 49 8B 46 srcOff
        emit({0x49, 0x8B, 0x46, srcOff});
        // mov [rsp + dstOff], rax  -> 48 89 44 24 dstOff
        emit({0x48, 0x89, 0x44, 0x24, dstOff});
    }

    // Load nonvolatile sentinel into r15: movabs r15, 0x55AA123456789ABFull
    emit({0x49, 0xBF, 0xBF, 0x9A, 0x78, 0x56, 0x34, 0x12, 0xAA, 0x55});

    // Load rcx, rdx, r8, r9 from [r13 + 0/8/16/24]
    emit({0x49, 0x8B, 0x4D, 0x00});  // mov rcx, [r13+0]
    emit({0x49, 0x8B, 0x55, 0x08});  // mov rdx, [r13+8]
    emit({0x4D, 0x8B, 0x45, 0x10});  // mov r8,  [r13+16]
    emit({0x4D, 0x8B, 0x4D, 0x18});  // mov r9,  [r13+24]

    // call r12  -> 41 FF D4
    emit({0x41, 0xFF, 0xD4});

    // Preserve stub's RAX return value in rbx
    emit({0x48, 0x89, 0xC3});  // mov rbx, rax

    // Copy 8 qwords back from [rsp + 0x20 + i*8] into [r14 + i*8]
    for (uint8_t i = 0u; i < 8u; ++i) {
        const uint8_t srcOff = static_cast<uint8_t>(0x20u + i * 8u);
        const uint8_t dstOff = static_cast<uint8_t>(i * 8u);
        emit({0x48, 0x8B, 0x44, 0x24, srcOff});  // mov rax, [rsp + srcOff]
        emit({0x49, 0x89, 0x46, dstOff});        // mov [r14 + dstOff], rax
    }
    // Store r15 into [r14 + 0x40] (slot 8)
    emit({0x4D, 0x89, 0x7E, 0x40});

    // Restore stub RAX from rbx, tear down frame, return
    emit({0x48, 0x89, 0xD8});  // mov rax, rbx
    emit({0x48, 0x81, 0xC4, 0x88, 0x00, 0x00, 0x00});
    emit({0x41, 0x5F, 0x41, 0x5E, 0x41, 0x5D, 0x41, 0x5C, 0x5F, 0x5E, 0x5D, 0x5B, 0xC3});

    void* mem = VirtualAlloc(nullptr, 4096u, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!mem) return nullptr;
    std::memcpy(mem, c.data(), c.size());
    (void)FlushInstructionCache(GetCurrentProcess(), mem, c.size());
    return mem;
}

// Synthetic originals called by the real compiled V3 stubs during ABI canary verification.
struct FakeOrigCapture {
    int      h01Calls = 0;
    void*    h01Task  = nullptr;
    int32_t  h01State = 0;
    uint32_t h01Bool  = 0u;
    uint32_t h01DurMs = 0u;

    int         h06Calls = 0;
    const void* h06Ped   = nullptr;
    int32_t     h06State = 0;
    float       h06Dur   = 0.0f;
    uint8_t     h06F1    = 0u;
    uint64_t    h06Model = 0u;
    uint8_t     h06F2    = 0u;

    int         h13Calls = 0;
    void*       h13Task  = nullptr;
    const void* h13Evt   = nullptr;
    uint32_t    h13Code  = 0u;
    uint8_t     h13Ans   = 0u;
};

FakeOrigCapture g_origCap{};

uint64_t fakeOrigH01(void* task, int32_t newState, uint32_t argBool, uint32_t durMs) {
    ++g_origCap.h01Calls;
    g_origCap.h01Task  = task;
    g_origCap.h01State = newState;
    g_origCap.h01Bool  = argBool;
    g_origCap.h01DurMs = durMs;
    return 0x1122334455667701ull;  // non-zero AL + full 64-bit RAX
}

void fakeOrigH06(const void* pedRef16, int32_t state, float dur,
                 uint8_t flag1, uint64_t model, uint8_t flag2) {
    ++g_origCap.h06Calls;
    g_origCap.h06Ped   = pedRef16;
    g_origCap.h06State = state;
    g_origCap.h06Dur   = dur;
    g_origCap.h06F1    = flag1;
    g_origCap.h06Model = model;
    g_origCap.h06F2    = flag2;
}

uint64_t fakeOrigH13(void* task, const void* evtPtr, uint32_t code, uint8_t doAnswer) {
    ++g_origCap.h13Calls;
    g_origCap.h13Task = task;
    g_origCap.h13Evt  = evtPtr;
    g_origCap.h13Code = code;
    g_origCap.h13Ans  = doAnswer;
    return 0xAABBCCDDEEFF0001ull;
}

void testConfig() {
    pt::Config c;
    pt::parseConfigText("", c);
    check(!c.enabled, "config default disabled");
    check(c.logDir.empty(), "config default log dir empty");

    pt::parseConfigText(
        "[other]\nenabled=1\n[phone_trace]\nenabled=1\nlog_dir=C:\\Logs\n", c);
    check(c.enabled, "config section-scoped enabled");
    check(c.logDir == "C:\\Logs", "config log_dir parsed");

    pt::parseConfigText("[phone_trace]\nenabled=0\n", c);
    check(!c.enabled, "config disabled parses false");

    pt::parseConfigText("[phone_trace]\nenabled=banana\n;comment\n#hash\n", c);
    check(!c.enabled, "config bad bool keeps default");
}

void testSiteTable() {
    check(pt::kPtSiteCount == 3u, "V3 site table has exactly 3 semantic entry sites");
    check(pt::kPtSites[0].id == 0x01u && pt::kPtSites[0].rva == 0x011C4BF0u &&
              pt::kPtSites[0].arity == 4u && !pt::kPtSites[0].hasFloatArg &&
              pt::kPtSites[0].returnsValue && !pt::kPtSites[0].requiredForDndOnly,
          "H01 state_setter metadata exact (4 args, live AL/RAX return)");
    check(pt::kPtSites[1].id == 0x06u && pt::kPtSites[1].rva == 0x04C22140u &&
              pt::kPtSites[1].arity == 6u && pt::kPtSites[1].hasFloatArg &&
              !pt::kPtSites[1].returnsValue && pt::kPtSites[1].requiredForDndOnly,
          "H06 nat_create_handler metadata exact (6 args, float xmm2, void return, DnD site)");
    check(pt::kPtSites[2].id == 0x0Du && pt::kPtSites[2].rva == 0x014A04D0u &&
              pt::kPtSites[2].arity == 4u && !pt::kPtSites[2].hasFloatArg &&
              pt::kPtSites[2].returnsValue && !pt::kPtSites[2].requiredForDndOnly,
          "H13 call_outcome_applier metadata exact (4 args, live AL/RAX return)");
    for (uint8_t i = 0u; i < pt::kPtSiteCount; ++i) {
        bool nonzero = false;
        for (uint8_t b : pt::kPtSites[i].bytes) nonzero = nonzero || (b != 0u);
        check(nonzero, "site anchor bytes non-zero");
        for (uint8_t j = static_cast<uint8_t>(i + 1u); j < pt::kPtSiteCount; ++j) {
            check(pt::kPtSites[i].rva != pt::kPtSites[j].rva, "site RVAs unique");
        }
    }
}

void testExactArityStubAbiCanaries() {
    void* mem = buildCanaryCaller();
    check(mem != nullptr, "buildCanaryCaller allocated");
    if (!mem) return;
    const auto caller = reinterpret_cast<CanaryCallerFn>(mem);

    g_origCap = FakeOrigCapture{};
    check(pt::testing::bindSyntheticOriginals(&fakeOrigH01, &fakeOrigH06, &fakeOrigH13),
          "bindSyntheticOriginals succeeded");

    constexpr uint64_t kR15Sentinel = 0x55AA123456789ABFull;
    auto initCanaries = [](uint64_t (&s)[9]) {
        for (int i = 0; i < 8; ++i) s[i] = 0xC0FFEE0000000001ull + static_cast<uint64_t>(i);
        s[8] = 0u;
    };

    // 1. H01 (4-arg, live RAX): ALL 8 stack slots [entry_rsp+0x28..+0x60] must be UNTOUCHED!
    {
        alignas(16) uint8_t fakeTask[0x300]{};
        const uint32_t oldSt = 7u, dl = 9999u;
        const uint8_t fl = 0x3Au;
        std::memcpy(fakeTask + 0x290u, &oldSt, sizeof(oldSt));
        std::memcpy(fakeTask + 0x2D4u, &dl, sizeof(dl));
        std::memcpy(fakeTask + 0x2D1u, &fl, sizeof(fl));

        uint64_t regs[4] = {reinterpret_cast<uint64_t>(fakeTask), 15u, 1u, 1500u};
        uint64_t stack9[9]{};
        initCanaries(stack9);
        const uint64_t ret = caller(pt::testing::getStubH01Ptr(), regs, 0u, stack9);
        check(ret == 0x1122334455667701ull, "H01 stub preserves exact 64-bit RAX return");
        check(g_origCap.h01Calls == 1 && g_origCap.h01Task == fakeTask &&
                  g_origCap.h01State == 15 && g_origCap.h01Bool == 1u && g_origCap.h01DurMs == 1500u,
              "H01 stub forwards all 4 args verbatim");
        check(stack9[8] == kR15Sentinel, "H01 preserves nonvolatile r15");
        for (int i = 0; i < 8; ++i) {
            check(stack9[i] == 0xC0FFEE0000000001ull + static_cast<uint64_t>(i),
                  "H01 NEVER touches caller stack above [entry_rsp+0x27]");
        }
        pt::PTEvent ev{};
        check(pt::testing::popCapturedEventForTest(ev) && ev.kind == pt::PtEvt::Set &&
                  ev.f1 == 7u && ev.a1 == 15u && ev.f2 == 9999u && ev.f3 == 0x3Au,
              "H01 emitted exact PHN|SET event");
    }

    // 2. H06 (6-arg with float xmm2, void): slots [entry_rsp+0x38..+0x60] (indices 2..7) must be UNTOUCHED,
    //    AND float dur=12.75f in xmm2 + model + flag2 arrive verbatim at original!
    {
        struct PedRef16 { uint64_t lo; uint64_t hi; };
        PedRef16 ped{0x0000000000460001ull, 0x1122334455667788ull};
        constexpr float    kDur   = 12.75f;
        constexpr uint64_t kModel = 0xCAFEBABE12345678ull;

        uint64_t regs[4] = {reinterpret_cast<uint64_t>(&ped), 15u, 0u, 1u};
        uint64_t stack9[9]{};
        initCanaries(stack9);
        stack9[0] = kModel;  // arg 5 at [entry_rsp+0x28]
        stack9[1] = 1u;      // arg 6 at [entry_rsp+0x30]
        (void)caller(pt::testing::getStubH06Ptr(), regs, std::bit_cast<uint32_t>(kDur), stack9);
        check(g_origCap.h06Calls == 1 && g_origCap.h06Ped == &ped && g_origCap.h06State == 15 &&
                  std::fabs(g_origCap.h06Dur - kDur) < 1e-6f && g_origCap.h06F1 == 1u &&
                  g_origCap.h06Model == kModel && g_origCap.h06F2 == 1u,
              "H06 forwards all 6 args including xmm2 float dur verbatim");
        check(stack9[8] == kR15Sentinel, "H06 preserves nonvolatile r15");
        for (int i = 2; i < 8; ++i) {
            check(stack9[i] == 0xC0FFEE0000000001ull + static_cast<uint64_t>(i),
                  "H06 NEVER touches caller stack above [entry_rsp+0x37]");
        }
        pt::PTEvent ev{};
        check(pt::testing::popCapturedEventForTest(ev) && ev.kind == pt::PtEvt::Create &&
                  ev.aux == 15u && ev.a2 == kModel &&
                  std::fabs(std::bit_cast<float>(static_cast<uint32_t>(ev.a3)) - kDur) < 1e-6f,
              "H06 emitted PHN|CREATE with real xmm2 float dur bits");

        // 2b. H06 DnD v2: ring state=15 vetoes original, arms 10s companion latch, keeps stack clean!
        pt::updatePhoneDndContext(true, false, true, ped.lo, ped.hi);
        initCanaries(stack9);
        stack9[0] = kModel;
        stack9[1] = 0u;
        (void)caller(pt::testing::getStubH06Ptr(), regs, std::bit_cast<uint32_t>(kDur), stack9);
        check(g_origCap.h06Calls == 1, "H06 DnD v2 ring veto skips calling original");
        for (int i = 2; i < 8; ++i) {
            check(stack9[i] == 0xC0FFEE0000000001ull + static_cast<uint64_t>(i),
                  "H06 DnD v2 ring veto NEVER touches caller stack above [entry_rsp+0x37]");
        }
        pt::PTEvent evCreate{}, evBlock{};
        check(pt::testing::popCapturedEventForTest(evCreate) && evCreate.kind == pt::PtEvt::Create &&
                  (evCreate.flags & 0x04u) != 0u,
              "H06 DnD v2 ring veto emitted flagged CREATE");
        check(pt::testing::popCapturedEventForTest(evBlock) && evBlock.kind == pt::PtEvt::DndBlock &&
                  evBlock.aux == 15u &&
                  evBlock.f2 == static_cast<uint64_t>(pt::DndVetoReason::Ring15),
              "H06 DnD v2 ring veto emitted paired DND_BLOCK with reason=ring15");

        // 2c. H06 DnD v2: companion forced-pickup state=4 inside 10s latch IS vetoed!
        uint64_t regsPose4[4] = {reinterpret_cast<uint64_t>(&ped), 4u, 0u, 0u};
        initCanaries(stack9);
        stack9[0] = 0u;
        stack9[1] = 0u;
        (void)caller(pt::testing::getStubH06Ptr(), regsPose4, std::bit_cast<uint32_t>(-1.0f), stack9);
        check(g_origCap.h06Calls == 1, "H06 DnD v2 latched companion pose=4 skips calling original");
        for (int i = 2; i < 8; ++i) {
            check(stack9[i] == 0xC0FFEE0000000001ull + static_cast<uint64_t>(i),
                  "H06 DnD v2 latched pose veto NEVER touches caller stack above [entry_rsp+0x37]");
        }
        check(pt::testing::popCapturedEventForTest(evCreate) && evCreate.kind == pt::PtEvt::Create &&
                  evCreate.aux == 4u && (evCreate.flags & 0x04u) != 0u,
              "H06 DnD v2 latched pose=4 emitted flagged CREATE");
        check(pt::testing::popCapturedEventForTest(evBlock) && evBlock.kind == pt::PtEvt::DndBlock &&
                  evBlock.aux == 4u &&
                  evBlock.f2 == static_cast<uint64_t>(pt::DndVetoReason::CompanionPoseLatch),
              "H06 DnD v2 latched pose=4 emitted paired DND_BLOCK with reason=pose_latch");

        // 2d. Clearing latch (e.g. toggling DnD OFF then ON, or character swap) lets unlatched
        //     player-initiated state=4 pass straight through to original!
        pt::updatePhoneDndContext(false, false, true, ped.lo, ped.hi);
        pt::updatePhoneDndContext(true, false, true, ped.lo, ped.hi);
        initCanaries(stack9);
        stack9[0] = 0u;
        stack9[1] = 0u;
        (void)caller(pt::testing::getStubH06Ptr(), regsPose4, std::bit_cast<uint32_t>(-1.0f), stack9);
        check(g_origCap.h06Calls == 2 && g_origCap.h06State == 4,
              "H06 DnD v2 unlatched player pose=4 passes through to original");
        check(pt::testing::popCapturedEventForTest(evCreate) && evCreate.kind == pt::PtEvt::Create &&
                  evCreate.aux == 4u && (evCreate.flags & 0x04u) == 0u,
              "H06 DnD v2 unlatched player pose=4 emitted non-vetoed CREATE");

        // 2e. Story Lock block->unblock & character swap also invalidate any active latch immediately!
        //     Re-arm ring latch, trigger Story Lock block->unblock, verify pose=4 passes through.
        (void)caller(pt::testing::getStubH06Ptr(), regs, std::bit_cast<uint32_t>(kDur), stack9);  // ring15 -> arms latch
        check(pt::testing::popCapturedEventForTest(evCreate) && pt::testing::popCapturedEventForTest(evBlock),
              "H06 re-armed ring latch before Story Lock transition");
        pt::updatePhoneDndContext(true, true, true, ped.lo, ped.hi);   // Story Lock active
        pt::updatePhoneDndContext(true, false, true, ped.lo, ped.hi);  // Story Lock cleared (new epoch!)
        initCanaries(stack9);
        stack9[0] = 0u;
        stack9[1] = 0u;
        (void)caller(pt::testing::getStubH06Ptr(), regsPose4, std::bit_cast<uint32_t>(-1.0f), stack9);
        check(g_origCap.h06Calls == 3 && g_origCap.h06State == 4,
              "H06 DnD v2 Story Lock block->unblock invalidates prior latch (pose=4 passes through)");
        check(pt::testing::popCapturedEventForTest(evCreate) && evCreate.kind == pt::PtEvt::Create &&
                  evCreate.aux == 4u && (evCreate.flags & 0x04u) == 0u,
              "H06 DnD v2 post-StoryLock pose=4 emitted non-vetoed CREATE");
    }

    // 3. H13 (4-arg, live RAX): ALL 8 stack slots [entry_rsp+0x28..+0x60] must be UNTOUCHED!
    {
        struct FakeEvt { uint32_t id; float f; };
        FakeEvt evt{42u, 3.5f};
        int dummyTask = 0;

        uint64_t regs[4] = {reinterpret_cast<uint64_t>(&dummyTask),
                            reinterpret_cast<uint64_t>(&evt), 2u, 1u};
        uint64_t stack9[9]{};
        initCanaries(stack9);
        const uint64_t ret = caller(pt::testing::getStubH13Ptr(), regs, 0u, stack9);
        check(ret == 0xAABBCCDDEEFF0001ull, "H13 stub preserves exact 64-bit RAX return");
        check(g_origCap.h13Calls == 1 && g_origCap.h13Task == &dummyTask &&
                  g_origCap.h13Evt == &evt && g_origCap.h13Code == 2u && g_origCap.h13Ans == 1u,
              "H13 stub forwards all 4 args verbatim");
        check(stack9[8] == kR15Sentinel, "H13 preserves nonvolatile r15");
        for (int i = 0; i < 8; ++i) {
            check(stack9[i] == 0xC0FFEE0000000001ull + static_cast<uint64_t>(i),
                  "H13 NEVER touches caller stack above [entry_rsp+0x27]");
        }
        pt::PTEvent ev{};
        check(pt::testing::popCapturedEventForTest(ev) && ev.kind == pt::PtEvt::Outcome &&
                  ev.f1 == 42u && ev.a2 == 2u && ev.a3 == 1u,
              "H13 emitted exact PHN|OUTCOME event");
    }

    pt::testing::unbindSyntheticOriginals();
    (void)VirtualFree(mem, 0u, MEM_RELEASE);
}

void testAtomicDndContextConcurrency() {
    pt::AtomicDndContext ctx;
    std::atomic<bool> stop{false};
    std::atomic<int>  tornCount{0};

    std::thread writer([&] {
        for (uint64_t i = 1u; i <= 50000u; ++i) {
            pt::DndContextSnapshot s{};
            const bool odd = (i & 1u) != 0u;
            s.dndEnabled     = odd;
            s.storyBlocked   = !odd;
            s.playerPedKnown = odd;
            s.playerPedLo    = odd ? (0x100000000ull | i) : 0u;
            s.playerPedHi    = odd ? (0x200000000ull | i) : 0u;
            s.sampleMs       = odd ? (0x300000000ull | i) : 0u;
            s.epoch          = odd ? (0x400000000ull | i) : 0u;
            ctx.store(s);
        }
        stop.store(true, std::memory_order_release);
    });

    std::thread reader([&] {
        while (!stop.load(std::memory_order_acquire)) {
            const pt::DndContextSnapshot s = ctx.loadCoherent();
            if (s.playerPedKnown) {
                const uint64_t loId = s.playerPedLo & 0xFFFFFFFFull;
                const uint64_t hiId = s.playerPedHi & 0xFFFFFFFFull;
                const uint64_t msId = s.sampleMs & 0xFFFFFFFFull;
                const uint64_t epId = s.epoch & 0xFFFFFFFFull;
                if (loId != hiId || loId != msId || loId != epId || !s.dndEnabled || s.storyBlocked) {
                    tornCount.fetch_add(1, std::memory_order_relaxed);
                }
            } else {
                if (s.dndEnabled || !s.storyBlocked || s.playerPedLo != 0u ||
                    s.playerPedHi != 0u || s.sampleMs != 0u || s.epoch != 0u) {
                    tornCount.fetch_add(1, std::memory_order_relaxed);
                }
            }
        }
    });

    writer.join();
    reader.join();
    check(tornCount.load() == 0, "AtomicDndContext produced zero torn snapshots under concurrent load");

    // Deterministic bounded nonblocking contention test on AtomicDndRingLatch:
    // while a writer holds the odd sequence bit, tryArm() MUST return false in O(1) bounded
    // attempts without spinning/blocking and MUST NOT corrupt the previously published snapshot.
    {
        pt::AtomicDndRingLatch latch;
        check(latch.tryArm(0x1111u, 0x2222u, 30000u, 7u), "initial uncontended tryArm succeeds");
        uint32_t heldSeq = 0u;
        check(latch.acquireWriteLockForTest(heldSeq), "acquired test write lock");
        check(!latch.tryArm(0x9999u, 0x8888u, 99999u, 99u),
              "contended tryArm returns false immediately without unbounded spin");
        const pt::DndRingLatchSnapshot whileHeld = latch.loadCoherent();
        check(whileHeld.untilMs == 0u && whileHeld.epoch == 0u,
              "contended loadCoherent fails open immediately without blocking");
        latch.releaseWriteLockForTest(heldSeq);
        const pt::DndRingLatchSnapshot afterRel = latch.loadCoherent();
        check(afterRel.playerPedLo == 0x1111u && afterRel.playerPedHi == 0x2222u &&
                  afterRel.untilMs == 30000u && afterRel.epoch == 7u,
              "previous latch snapshot preserved intact after contended tryArm fail-open");
    }

    // Concurrent multi-writer tryArm + reader stress test for AtomicDndRingLatch.
    pt::AtomicDndRingLatch latch;
    std::atomic<bool> latchStop{false};
    std::atomic<int>  latchTorn{0};
    std::thread lWriter1([&] {
        for (uint64_t i = 1u; i <= 25000u; ++i) {
            (void)latch.tryArm(0x100000000ull | i, 0x200000000ull | i,
                               0x300000000ull | i, 0x400000000ull | i);
        }
        latchStop.store(true, std::memory_order_release);
    });
    std::thread lWriter2([&] {
        uint64_t i = 100000u;
        while (!latchStop.load(std::memory_order_acquire)) {
            ++i;
            (void)latch.tryArm(0x100000000ull | i, 0x200000000ull | i,
                               0x300000000ull | i, 0x400000000ull | i);
        }
    });
    std::thread lReader([&] {
        while (!latchStop.load(std::memory_order_acquire)) {
            const pt::DndRingLatchSnapshot s = latch.loadCoherent();
            if (s.untilMs == 0u) {
                if (s.playerPedLo != 0u || s.playerPedHi != 0u || s.epoch != 0u) {
                    latchTorn.fetch_add(1, std::memory_order_relaxed);
                }
            } else {
                const uint64_t loId = s.playerPedLo & 0xFFFFFFFFull;
                const uint64_t hiId = s.playerPedHi & 0xFFFFFFFFull;
                const uint64_t msId = s.untilMs & 0xFFFFFFFFull;
                const uint64_t epId = s.epoch & 0xFFFFFFFFull;
                if (loId != hiId || loId != msId || loId != epId) {
                    latchTorn.fetch_add(1, std::memory_order_relaxed);
                }
            }
        }
    });
    lWriter1.join();
    lWriter2.join();
    lReader.join();
    check(latchTorn.load() == 0, "AtomicDndRingLatch produced zero torn snapshots under concurrent tryArm");
}

void testRing() {
    pt::PtEventRing<64> ring;
    int pushed = 0;
    for (int i = 0; i < 100; ++i) {
        pt::PTEvent e{};
        e.kind = pt::PtEvt::Set;
        e.aux = static_cast<uint32_t>(i);
        if (ring.tryPush(e)) ++pushed;
    }
    check(pushed == 64, "ring capacity respected");
    check(ring.droppedCount() == 36u, "drop-newest counted");
    int popped = 0;
    pt::PTEvent out{};
    while (ring.tryPop(out)) ++popped;
    check(popped == 64, "ring drained");

    pt::PtEventRing<256> ring2;
    std::atomic<int> totalPushed{0};
    std::atomic<bool> done{false};
    std::thread consumer([&] {
        int got = 0;
        while (!done.load(std::memory_order_relaxed) || got < totalPushed.load()) {
            pt::PTEvent e{};
            while (ring2.tryPop(e)) ++got;
            std::this_thread::yield();
        }
        check(got == totalPushed.load(), "ring MPSC delivered all pushes");
    });
    std::thread p1([&] {
        for (int i = 0; i < 500; ++i) {
            pt::PTEvent e{};
            e.kind = pt::PtEvt::Set;
            if (ring2.tryPush(e)) totalPushed.fetch_add(1);
        }
    });
    std::thread p2([&] {
        for (int i = 0; i < 500; ++i) {
            pt::PTEvent e{};
            e.kind = pt::PtEvt::Create;
            if (ring2.tryPush(e)) totalPushed.fetch_add(1);
        }
    });
    p1.join();
    p2.join();
    done.store(true);
    consumer.join();
    check(ring2.takeDroppedCount() + static_cast<uint64_t>(totalPushed.load()) >= 1000u,
          "ring accounting");
}

void testSha256() {
    uint8_t dig[32];
    char hex[65];
    pt::sha256(reinterpret_cast<const uint8_t*>("abc"), 3u, dig);
    pt::sha256Hex(dig, hex);
    check(std::strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0,
          "sha256 abc vector");
    pt::sha256(nullptr, 0u, dig);
    pt::sha256Hex(dig, hex);
    check(std::strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0,
          "sha256 empty vector");
}

void testRollingWindowAndReloadPlanner() {
    // 1. V3 START vs EXTEND-only classifier
    {
        pt::PTEvent createRing{};
        createRing.kind  = pt::PtEvt::Create;
        createRing.flags = 0x03u;
        createRing.aux   = 15u;
        check(pt::classifyPhoneAutoTrigger(createRing) == pt::PhoneAutoTriggerKind::CreateRing,
              "V3 exact-player CREATE state=15 starts capture");

        pt::PTEvent createUnknown = createRing;
        createUnknown.flags = 0x01u | 0x08u;
        check(pt::classifyPhoneAutoTrigger(createUnknown) == pt::PhoneAutoTriggerKind::None &&
                  !pt::isPhoneSessionExtendEvent(createUnknown),
              "V3 ignores PlayerUnknown CREATE 15");

        pt::PTEvent createPose = createRing;
        createPose.aux = 4u;
        check(pt::classifyPhoneAutoTrigger(createPose) == pt::PhoneAutoTriggerKind::None &&
                  pt::isPhoneSessionExtendEvent(createPose),
              "V3 player CREATE 4 is EXTEND-only");

        pt::PTEvent vetoed = createRing;
        vetoed.flags = 0x01u | 0x02u | 0x04u;
        check(pt::classifyPhoneAutoTrigger(vetoed) == pt::PhoneAutoTriggerKind::None,
              "V3 vetoed CREATE never hijacks DND_BLOCK");

        pt::PTEvent dndEv{};
        dndEv.kind = pt::PtEvt::DndBlock;
        dndEv.aux  = 15u;
        check(pt::classifyPhoneAutoTrigger(dndEv) == pt::PhoneAutoTriggerKind::DndBlocked,
              "V3 DND_BLOCK starts capture");

        pt::PTEvent setRing{};
        setRing.kind = pt::PtEvt::Set;
        setRing.f1   = 0u;
        setRing.a1   = 15u;
        check(pt::classifyPhoneAutoTrigger(setRing) == pt::PhoneAutoTriggerKind::IncomingRing,
              "V3 SET new=15 starts capture");

        pt::PTEvent setForced{};
        setForced.kind = pt::PtEvt::Set;
        setForced.f1   = 15u;
        setForced.a1   = 9u;
        check(pt::classifyPhoneAutoTrigger(setForced) == pt::PhoneAutoTriggerKind::ForcedPickup,
              "V3 SET 15->9 starts capture");

        pt::PTEvent outcomeAns{};
        outcomeAns.kind = pt::PtEvt::Outcome;
        outcomeAns.a3   = 1u;
        check(pt::classifyPhoneAutoTrigger(outcomeAns) == pt::PhoneAutoTriggerKind::None &&
                  pt::isPhoneSessionExtendEvent(outcomeAns),
              "V3 OUTCOME answer=1 is EXTEND-only");
    }

    // 2. Manual + auto window formatting & tail snapshot formatting
    {
        pt::PhoneRollingWindow win;
        check(!win.pushEvent(10000u, "PHN|SET|old|t=10000", pt::PhoneAutoTriggerKind::None, true), "old pre");
        check(!win.pushEvent(12000u, "PHN|SET|keep1|t=12000", pt::PhoneAutoTriggerKind::None, true), "keep1");
        check(win.triggerManual(21000u, "hotkey"), "manual trigger");
        check(!win.pushEvent(22500u, "PHN|CREATE|post1|t=22500", pt::PhoneAutoTriggerKind::None, true), "post1");
        check(!win.triggerManual(23000u, "hotkey"), "manual mark");
        pt::PhoneWindowReport rep{};
        check(!win.pollReady(35999u, rep), "not ready before +15s");
        check(win.pollReady(36000u, rep), "ready at +15s");
        check(rep.preEvents.size() == 1u && rep.postEvents.size() == 2u, "window event counts");

        pt::PhoneWindowDiagCounters diag{3u, 5u, 2u, 1u};
        const std::string text = pt::formatPhoneWindowReport(rep, "deadbeef", 3u, 3u, 0u, diag);
        check(text.find("PHN|META|v=3|sha256=deadbeef|sites=3/3|hooks=vise|mode=window|kind=manual|trigger=hotkey|") == 0u,
              "V3 window report META header exact");
        check(text.find("PHN|FOOT|preLines=1|postLines=2|prePruned=0|postDropped=0|ringDropped=0|h01Hits=3|h06Hits=5|h13Hits=2|dndBlocked=1\n") != std::string::npos,
              "V3 window report FOOT counters exact");

        std::deque<std::string> tail{"PHN|SET|a", "PHN|CREATE|b"};
        const std::string tailText = pt::formatPhoneTailSnapshot(tail, "deadbeef", 3u, 3u, 1234u, 0u, diag);
        check(tailText.find("PHN|META|v=3|sha256=deadbeef|sites=3/3|hooks=vise|mode=tail|t=1234|maxLines=200\n") == 0u,
              "V3 tail snapshot META header exact");
        check(tailText.find("PHN|TAIL_FOOT|lines=2|ringDropped=0|h01Hits=3|h06Hits=5|h13Hits=2|dndBlocked=1\n") != std::string::npos,
              "V3 tail snapshot TAIL_FOOT exact");
    }

    // 3. Reload planner (never arms hooks on reload; DevMode OFF tears down completely to dormant)
    {
        using A = pt::PhoneTraceReloadAction;
        // Dormant: DevMode alone stays dormant; enabling opt-in requires restart
        check(pt::planPhoneTraceReload(false, false, false, false, true, false, false) == A::StayDormant,
              "reload dormant + DevMode only stays dormant (zero hooks)");
        check(pt::planPhoneTraceReload(false, false, false, false, true, true, false) == A::RestartRequired,
              "reload dormant + phoneTraceEnabled=true requires restart");
        check(pt::planPhoneTraceReload(false, false, false, false, true, false, true) == A::RestartRequired,
              "reload dormant + phoneDnd=true requires restart");
        // Active DnD-only (H06 only): turning on full trace requires restart
        check(pt::planPhoneTraceReload(true, false, true, false, true, true, true) == A::RestartRequired,
              "reload DnD-only -> full trace requires restart");
        // Active full trace or passive-only: DevMode OFF ALWAYS tears down completely to dormant
        check(pt::planPhoneTraceReload(true, true, true, true, false, true, false) == A::ShutdownToDormant,
              "reload active windowed + DevMode off triggers full ShutdownToDormant teardown");
        check(pt::planPhoneTraceReload(true, true, true, false, false, false, false) == A::ShutdownToDormant,
              "reload active passive-only + DevMode off triggers full ShutdownToDormant teardown");
        // Active full trace with DevMode still ON: disabling phoneTraceEnabled with no DnD hook tears down completely
        check(pt::planPhoneTraceReload(true, true, true, true, true, false, false) == A::ShutdownToDormant,
              "reload active + DevMode on + phoneTraceEnabled off (no DnD hook) triggers full ShutdownToDormant");
        check(pt::planPhoneTraceReload(true, true, true, true, true, false, true) == A::PauseWindowKeepHooks,
              "reload active + DevMode on + phoneTraceEnabled off + DnD hook wanted pauses window");
        check(pt::planPhoneTraceReload(true, true, true, false, true, true, false) == A::ResumeWindowOnActive,
              "reload active + DevMode on + phoneTraceEnabled on resumes window");
        check(pt::planPhoneTraceReload(true, true, true, true, true, true, false) == A::NoChange,
              "reload active unchanged -> NoChange");
    }
}

void testDndPolicy() {
    constexpr uint64_t kPlLo  = 0x0000000000460001ull;
    constexpr uint64_t kPlHi  = 0x1122334455667788ull;
    constexpr uint64_t kAltLo = 0x0000000000460099ull;

    check(pt::isPhoneCallState(15) && pt::isPhoneCallState(4) &&
          pt::isPhoneCallState(6) && pt::isPhoneCallState(21),
          "call states {15,4,6,21} recognized");
    check(!pt::isPhoneCompanionPoseState(15) && pt::isPhoneCompanionPoseState(4) &&
          pt::isPhoneCompanionPoseState(6) && pt::isPhoneCompanionPoseState(21),
          "companion pose states {4,6,21} distinct from ring 15");
    check(!pt::isPhoneCallState(0) && !pt::isPhoneCallState(9) &&
          !pt::isPhoneCallState(13) && !pt::isPhoneCallState(16) && !pt::isPhoneCallState(-1),
          "non-call states not vetoed");
    check(std::strcmp(pt::dndVetoReasonName(pt::DndVetoReason::None), "none") == 0 &&
          std::strcmp(pt::dndVetoReasonName(pt::DndVetoReason::Ring15), "ring15") == 0 &&
          std::strcmp(pt::dndVetoReasonName(pt::DndVetoReason::CompanionPoseLatch), "pose_latch") == 0,
          "DnD v2 veto reason names exact");

    // Single-call wrapper checks (no latch active: state 15 vetoed, 4/6/21 pass through)
    check(pt::shouldVetoPhoneCreate(true, false, true, kPlLo, kPlHi, kPlLo, kPlHi, 15),
          "DnD v2 vetoes player ring in free roam");
    check(!pt::shouldVetoPhoneCreate(true, false, true, kPlLo, kPlHi, kPlLo, kPlHi, 4) &&
          !pt::shouldVetoPhoneCreate(true, false, true, kPlLo, kPlHi, kPlLo, kPlHi, 6) &&
          !pt::shouldVetoPhoneCreate(true, false, true, kPlLo, kPlHi, kPlLo, kPlHi, 21),
          "DnD v2 does NOT veto companion poses {4,6,21} globally without ring latch");
    check(!pt::shouldVetoPhoneCreate(false, false, true, kPlLo, kPlHi, kPlLo, kPlHi, 15),
          "DnD OFF passes through");
    check(!pt::shouldVetoPhoneCreate(true, true, true, kPlLo, kPlHi, kPlLo, kPlHi, 15),
          "Story Lock passes through");
    check(!pt::shouldVetoPhoneCreate(true, false, false, kPlLo, kPlHi, kPlLo, kPlHi, 15),
          "Unknown player fails open");
    check(!pt::shouldVetoPhoneCreate(true, false, true, kPlLo, kPlHi, kPlLo + 1u, kPlHi, 15),
          "NPC passes through");

    // Full DnD v2 evaluator: freshness + per-player exact-epoch 10s companion latch
    pt::DndContextSnapshot freshCtx{};
    freshCtx.dndEnabled     = true;
    freshCtx.storyBlocked   = false;
    freshCtx.playerPedKnown = true;
    freshCtx.playerPedLo    = kPlLo;
    freshCtx.playerPedHi    = kPlHi;
    freshCtx.sampleMs       = 10000u;
    freshCtx.epoch          = 5u;

    const pt::DndRingLatchSnapshot noLatch{};
    const pt::DndRingLatchSnapshot liveLatch{kPlLo, kPlHi, 20000u, 5u};
    const pt::DndRingLatchSnapshot otherPedLatch{kAltLo, kPlHi, 20000u, 5u};
    const pt::DndRingLatchSnapshot staleEpochLatch{kPlLo, kPlHi, 20000u, 4u};

    // Zero-epoch context fails open
    pt::DndContextSnapshot zeroEpochCtx = freshCtx;
    zeroEpochCtx.epoch = 0u;
    check(pt::evaluatePhoneDndVeto(zeroEpochCtx, liveLatch, 10000u, kPlLo, kPlHi, 15) == pt::DndVetoReason::None,
          "zero-epoch context fails open for ring 15");

    // Freshness boundary: <= 500 ms passes; > 500 ms, sampleMs==0, or clock regression fails open
    check(pt::evaluatePhoneDndVeto(freshCtx, noLatch, 10500u, kPlLo, kPlHi, 15) == pt::DndVetoReason::Ring15,
          "fresh snapshot at exact 500ms boundary vetoes ring 15");
    check(pt::evaluatePhoneDndVeto(freshCtx, noLatch, 10501u, kPlLo, kPlHi, 15) == pt::DndVetoReason::None,
          "stale snapshot (>500ms) fails open for ring 15");
    check(pt::evaluatePhoneDndVeto(freshCtx, noLatch, 9999u, kPlLo, kPlHi, 15) == pt::DndVetoReason::None,
          "clock-before-sample snapshot fails open");
    pt::DndContextSnapshot zeroTsCtx = freshCtx;
    zeroTsCtx.sampleMs = 0u;
    check(pt::evaluatePhoneDndVeto(zeroTsCtx, noLatch, 10000u, kPlLo, kPlHi, 15) == pt::DndVetoReason::None,
          "zero-timestamp snapshot fails open");

    // Companion poses {4,6,21} gated strictly on active same-player, exact-epoch latch
    for (int32_t pose : {4, 6, 21}) {
        check(pt::evaluatePhoneDndVeto(freshCtx, noLatch, 10200u, kPlLo, kPlHi, pose) == pt::DndVetoReason::None,
              "unlatched companion pose passes through (player outgoing/normal phone use)");
        check(pt::evaluatePhoneDndVeto(freshCtx, liveLatch, 10200u, kPlLo, kPlHi, pose) ==
                  pt::DndVetoReason::CompanionPoseLatch,
              "latched same-player exact-epoch companion pose vetoed");
        check(pt::evaluatePhoneDndVeto(freshCtx, otherPedLatch, 10200u, kPlLo, kPlHi, pose) ==
                  pt::DndVetoReason::None,
              "other-ped latch does not veto current player companion pose");
        check(pt::evaluatePhoneDndVeto(freshCtx, staleEpochLatch, 10200u, kPlLo, kPlHi, pose) ==
                  pt::DndVetoReason::None,
              "stale-epoch latch (raced OFF->ON or StoryLock block->unblock) cannot resurrect pose veto");
    }
    // Explicit interleaving regression: an in-flight H06 Ring15 veto reads ctx1 (epoch 5), then
    // DnD toggles OFF->ON (or Story Lock toggles ON->OFF) advancing ctx2 to epoch 7, THEN the
    // late H06 callback executes latch.tryArm(..., epoch 5). Evaluating ctx2 + that late latch
    // MUST fail open for companion pose 4!
    {
        pt::DndContextSnapshot ctxBefore = freshCtx;  // epoch 5
        pt::DndContextSnapshot ctxAfter  = freshCtx;
        ctxAfter.epoch = 7u;  // advanced across OFF->ON or StoryLock block->unblock
        pt::AtomicDndRingLatch racedLatch;
        check(racedLatch.tryArm(kPlLo, kPlHi, 20000u, ctxBefore.epoch),
              "simulated late in-flight H06 tryArm writes old epoch");
        check(pt::evaluatePhoneDndVeto(ctxAfter, racedLatch.loadCoherent(), 10200u, kPlLo, kPlHi, 4) ==
                  pt::DndVetoReason::None,
              "interleaved late H06 tryArm cannot resurrect latch across disable/StoryLock transition");
    }
    // Expired latch fails open even with a fresh context
    pt::DndContextSnapshot laterCtx = freshCtx;
    laterCtx.sampleMs = 20000u;
    check(pt::evaluatePhoneDndVeto(laterCtx, liveLatch, 20000u, kPlLo, kPlHi, 4) ==
              pt::DndVetoReason::CompanionPoseLatch,
          "companion pose at exact latch expiry boundary still vetoed");
    check(pt::evaluatePhoneDndVeto(laterCtx, liveLatch, 20001u, kPlLo, kPlHi, 4) ==
              pt::DndVetoReason::None,
          "companion pose 1ms past latch expiry passes through");
    // Story Lock overrides active latch
    pt::DndContextSnapshot storyCtx = freshCtx;
    storyCtx.storyBlocked = true;
    check(pt::evaluatePhoneDndVeto(storyCtx, liveLatch, 10200u, kPlLo, kPlHi, 4) ==
              pt::DndVetoReason::None,
          "Story Lock overrides active companion latch");
}

struct SlowShutdownSync {
    std::atomic<bool> entered{false};
    std::atomic<bool> release{false};
};

SlowShutdownSync g_slowSync{};

uint64_t slowFakeOrigH01(void* task, int32_t newState, uint32_t argBool, uint32_t durMs) {
    (void)task;
    (void)newState;
    (void)argBool;
    (void)durMs;
    g_slowSync.entered.store(true, std::memory_order_release);
    // Hold callback in-flight while shutdownPhoneTrace() begins draining; release after ~80 ms.
    const uint64_t until = GetTickCount64() + 80u;
    while (!g_slowSync.release.load(std::memory_order_acquire) && GetTickCount64() < until) {
        Sleep(2u);
    }
    return 1u;
}

// Fake VISE host hook backend for offline bootstrap, rollback, and teardown testing.
struct FakeHookBackend final : pt::IHookBackend {
    bool          hooksCap      = true;
    bool          useSlowH01    = false;
    int           failAtCall    = -1;  // 1-based registration call to fail
    vise_status_t failStatus    = VISE_ERR_ALREADY_REGISTERED;
    uint32_t      nextId        = 1u;
    int           regCalls      = 0;
    int           unregCalls    = 0;
    std::vector<uint64_t> registeredRvas;

    [[nodiscard]] bool hasHooks() const noexcept override { return hooksCap; }

    vise_status_t registerHook(const vise_hook_desc_v1& desc,
                               vise_handle_t* outHandle) noexcept override {
        ++regCalls;
        if (failAtCall > 0 && regCalls == failAtCall) return failStatus;
        if (desc.original) {
            if (desc.target_rva == 0x011C4BF0u) {
                *desc.original = useSlowH01 ? reinterpret_cast<void*>(&slowFakeOrigH01)
                                            : reinterpret_cast<void*>(&fakeOrigH01);
            } else if (desc.target_rva == 0x04C22140u) {
                *desc.original = reinterpret_cast<void*>(&fakeOrigH06);
            } else {
                *desc.original = reinterpret_cast<void*>(&fakeOrigH13);
            }
        }
        if (outHandle) *outHandle = vise_handle_t{nextId++, 1u};
        registeredRvas.push_back(desc.target_rva);
        return VISE_OK;
    }

    vise_status_t unregisterHook(vise_handle_t handle) noexcept override {
        if (handle.id == 0u) return VISE_ERR_INVALID_ARG;
        ++unregCalls;
        return VISE_OK;
    }
};

void testBootstrapHostHooksRollbackAndTail() {
    mm::TargetImageMatch validPe{};
    validPe.coreMatched = true;
    validPe.coffStamp   = mm::kExpectedCoffStamp;
    validPe.sizeOfImage = mm::kExpectedPeImageSize;

    // Expanded liquor worm Native PC Renderer image: fails closed uncorroborated, passes corroborated
    {
        mm::TargetImageMatch expPe = validPe;
        expPe.imageBase           = 0x7FF77D170000ull;
        expPe.sizeOfImage         = 0x0B073000u;
        expPe.originalImageSize   = mm::kExpectedPeImageSize;
        expPe.expandedMappedImage = false;
        check(!pt::matchesPhoneTraceTargetPe(expPe), "uncorroborated expanded PE fails closed");
        expPe.expandedMappedImage = true;
        check(pt::matchesPhoneTraceTargetPe(expPe), "corroborated expanded PE passes PhoneTrace gate");
    }

    // 1. Default opt-in OFF: stays 100% dormant (zero capability/anchor/hook calls).
    {
        FakeHookBackend fb;
        fb.hooksCap = false;
        pt::PhoneTraceOptions opts{};
        const auto boot = pt::bootstrapPhoneTrace(L".", validPe, fb, opts);
        check(!boot.attempted && !boot.ok && fb.regCalls == 0,
              "default opt-in OFF stays 100% dormant");
    }

    // 2. Host lacks "hooks" capability (VISE 0.3.2..0.5.0): fails closed cleanly!
    {
        FakeHookBackend fb;
        fb.hooksCap = false;
        pt::PhoneTraceOptions opts{};
        opts.enableTraceHooks   = true;
        opts.enableWindowedGrab = true;
        const auto boot = pt::bootstrapPhoneTrace(L".", validPe, fb, opts);
        check(boot.attempted && !boot.ok && fb.regCalls == 0,
              "missing hooks capability fails closed before anchor check");
        check(boot.error.find("hooks") != std::string::npos,
              "missing hooks capability reports exact error");
    }

    // 3. Allocate a synthetic mapped image placing exact 20-byte V3 anchors at offsets H01/H06/H13
    //    (use a sparse virtual allocation covering up to 0x04C30000 with only the 3 anchor pages committed!).
    void* imgBase = VirtualAlloc(nullptr, mm::kExpectedPeImageSize, MEM_RESERVE, PAGE_NOACCESS);
    check(imgBase != nullptr, "VirtualAlloc reserve sparse synthetic 1.0.2.1 image");
    if (!imgBase) return;
    const uintptr_t base = reinterpret_cast<uintptr_t>(imgBase);
    for (uint8_t i = 0u; i < pt::kPtSiteCount; ++i) {
        const uintptr_t pageAddr = (base + pt::kPtSites[i].rva) & ~static_cast<uintptr_t>(0xFFFull);
        void* p = VirtualAlloc(reinterpret_cast<void*>(pageAddr), 0x2000u, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        check(p != nullptr, "commit synthetic anchor page");
        if (p) {
            std::memcpy(reinterpret_cast<void*>(base + pt::kPtSites[i].rva), pt::kPtSites[i].bytes, 20u);
        }
    }
    validPe.imageBase = base;

    const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / L"kuro_pt_v3_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    // 3a. Non-DevMode guard (allowPassiveIni=false): even with enabled=1 in KuroMDRenu-PhoneTrace.ini,
    //     bootstrapPhoneTrace MUST remain 100% dormant (0 hooks, 0 writer thread)!
    {
        const std::filesystem::path passiveIni = tmpDir / L"KuroMDRenu-PhoneTrace.ini";
        {
            std::ofstream out(passiveIni, std::ios::binary | std::ios::trunc);
            out << "[phone_trace]\nenabled=1\n";
        }
        FakeHookBackend fb;
        pt::PhoneTraceOptions opts{};
        opts.enableTraceHooks   = false;
        opts.enableDndHookOnly  = false;
        opts.enableWindowedGrab = false;
        opts.allowPassiveIni    = false;
        opts.windowOutDir       = tmpDir.wstring();
        const auto boot = pt::bootstrapPhoneTrace(tmpDir.wstring(), validPe, fb, opts);
        check(!boot.attempted && !boot.ok && fb.regCalls == 0 && !pt::queryPhoneTraceStatus().active,
              "allowPassiveIni=false ignores KuroMDRenu-PhoneTrace.ini enabled=1 and stays 100% dormant");
        std::filesystem::remove(passiveIni, ec);
    }

    // 3b. Collision on 2nd hook (H06 VISE_ERR_ALREADY_REGISTERED) rolls back 1st hook (H01) cleanly!
    {
        FakeHookBackend fb;
        fb.failAtCall = 2;
        fb.failStatus = VISE_ERR_ALREADY_REGISTERED;
        pt::PhoneTraceOptions opts{};
        opts.enableTraceHooks   = true;
        opts.enableWindowedGrab = true;
        opts.windowOutDir       = tmpDir.wstring();
        const auto boot = pt::bootstrapPhoneTrace(tmpDir.wstring(), validPe, fb, opts);
        check(boot.attempted && !boot.ok, "collision on 2nd hook fails closed");
        check(fb.regCalls == 2 && fb.unregCalls == 1, "collision rolled back 1st hook cleanly");
        check(boot.error.find("VISE_ERR_ALREADY_REGISTERED") != std::string::npos,
              "collision error names VISE_ERR_ALREADY_REGISTERED");
        check(!pt::queryPhoneTraceStatus().active, "inactive after rollback");
    }

    // 3b. DnD-only mode (enableDndHookOnly=true): registers ONLY H06 (1/1 site)!
    {
        FakeHookBackend fb;
        pt::PhoneTraceOptions opts{};
        opts.enableDndHookOnly = true;
        opts.windowOutDir      = tmpDir.wstring();
        const auto boot = pt::bootstrapPhoneTrace(tmpDir.wstring(), validPe, fb, opts);
        check(boot.ok && !boot.traceHooksArmed && boot.dndHookArmed &&
                  boot.sitesOk == 1u && boot.sitesTotal == 1u,
              "DnD-only mode arms strictly 1/1 site (H06)");
        check(fb.registeredRvas.size() == 1u && fb.registeredRvas[0] == 0x04C22140u,
              "DnD-only mode registered exact H06 RVA 0x04C22140");
        const auto td = pt::shutdownPhoneTrace();
        check(td.attempted && td.allUnregistered && td.drained && td.writerJoined && fb.unregCalls == 1,
              "DnD-only clean shutdown unregistered H06");
    }

    // 3c. Full V3 trace mode (3/3 sites: H01, H06, H13) + event push -> crash-surviving KuroPhoneTail.txt!
    {
        FakeHookBackend fb;
        pt::PhoneTraceOptions opts{};
        opts.enableTraceHooks   = true;
        opts.enableWindowedGrab = true;
        opts.autoGrab           = false;
        opts.windowOutDir       = tmpDir.wstring();
        const auto boot = pt::bootstrapPhoneTrace(tmpDir.wstring(), validPe, fb, opts);
        check(boot.ok && boot.traceHooksArmed && boot.dndHookArmed &&
                  boot.sitesOk == 3u && boot.sitesTotal == 3u,
              "Full V3 trace arms exact 3/3 host-managed sites");
        check(fb.registeredRvas.size() == 3u &&
                  fb.registeredRvas[0] == 0x011C4BF0u &&
                  fb.registeredRvas[1] == 0x04C22140u &&
                  fb.registeredRvas[2] == 0x014A04D0u,
              "Full V3 registered exact H01/H06/H13 RVAs");

        // Invoke live stubH01 once while active, wait >300ms for off-thread tail flush!
        alignas(16) uint8_t fakeTask[0x300]{};
        const auto h01 = reinterpret_cast<pt::FnStateSetter>(pt::testing::getStubH01Ptr());
        (void)h01(fakeTask, 15, 1u, 500u);
        Sleep(350u);

        const std::filesystem::path tailPath = tmpDir / L"KuroPhoneTail.txt";
        std::ifstream tf(tailPath);
        check(tf.good(), "crash-surviving KuroPhoneTail.txt flushed off-thread");
        if (tf.good()) {
            std::ostringstream ss;
            ss << tf.rdbuf();
            const std::string body = ss.str();
            check(body.find("PHN|META|v=3|") != std::string::npos &&
                      body.find("PHN|SET|") != std::string::npos &&
                      body.find("PHN|TAIL_FOOT|") != std::string::npos,
                  "KuroPhoneTail.txt contains META, SET event, and TAIL_FOOT");
        }

        const auto td = pt::shutdownPhoneTrace();
        check(td.attempted && td.allUnregistered && td.drained && td.writerJoined && fb.unregCalls == 3,
              "Full V3 clean shutdown unregistered all 3 hooks");
        check(!pt::queryPhoneTraceStatus().active, "dormant after clean shutdown");
    }

    // 3d. Concurrent shutdown regression test: an in-flight callback finishing AFTER unregister
    //     must complete pushEvent() BEFORE the writer is signaled to stop, so its final event
    //     is flushed to KuroPhoneTail.txt and NEVER lost!
    {
        const std::filesystem::path tailPath = tmpDir / L"KuroPhoneTail.txt";
        std::filesystem::remove(tailPath, ec);
        g_slowSync.entered.store(false, std::memory_order_release);
        g_slowSync.release.store(false, std::memory_order_release);

        FakeHookBackend fb;
        fb.useSlowH01 = true;
        pt::PhoneTraceOptions opts{};
        opts.enableTraceHooks   = true;
        opts.enableWindowedGrab = true;
        opts.autoGrab           = false;
        opts.windowOutDir       = tmpDir.wstring();
        const auto boot = pt::bootstrapPhoneTrace(tmpDir.wstring(), validPe, fb, opts);
        check(boot.ok, "concurrent shutdown test bootstrap ok");

        alignas(16) uint8_t fakeTask[0x300]{};
        std::thread callerThread([&] {
            const auto h01 = reinterpret_cast<pt::FnStateSetter>(pt::testing::getStubH01Ptr());
            (void)h01(fakeTask, 777, 1u, 12345u);
        });

        while (!g_slowSync.entered.load(std::memory_order_acquire)) {
            Sleep(1u);
        }
        // Start shutdown while callerThread is still inside H01 (before pushEvent!).
        const auto td = pt::shutdownPhoneTrace();
        callerThread.join();
        check(td.attempted && td.allUnregistered && td.drained && td.writerJoined && fb.unregCalls == 3,
              "concurrent shutdown drained in-flight callback and joined writer cleanly");

        std::ifstream tf(tailPath);
        check(tf.good(), "concurrent shutdown flushed KuroPhoneTail.txt");
        if (tf.good()) {
            std::ostringstream ss;
            ss << tf.rdbuf();
            const std::string body = ss.str();
            check(body.find("new=777") != std::string::npos && body.find("durms=12345") != std::string::npos,
                  "final event from draining in-flight callback preserved in KuroPhoneTail.txt");
        }
    }

    // 3e. DevMode ON -> OFF teardown regression: active trace + passive phone_trace_*.log ->
    //     planPhoneTraceReload returns ShutdownToDormant -> shutdownPhoneTrace() unregisters all
    //     3 hooks, joins writer, closes passive log, stops all further file output, and requires
    //     a restart to re-arm if DevMode is later turned back ON.
    {
        const std::filesystem::path devOffDir = tmpDir / L"devmode_off_teardown";
        std::filesystem::remove_all(devOffDir, ec);
        std::filesystem::create_directories(devOffDir, ec);
        {
            std::ofstream out(devOffDir / L"KuroMDRenu-PhoneTrace.ini", std::ios::binary | std::ios::trunc);
            out << "[phone_trace]\nenabled=1\n";
        }

        FakeHookBackend fb;
        pt::PhoneTraceOptions opts{};
        opts.enableTraceHooks   = true;
        opts.enableWindowedGrab = true;
        opts.allowPassiveIni    = true;
        opts.autoGrab           = false;
        opts.windowOutDir       = devOffDir.wstring();
        const auto boot = pt::bootstrapPhoneTrace(devOffDir.wstring(), validPe, fb, opts);
        check(boot.ok && boot.traceHooksArmed && boot.sitesOk == 3u,
              "DevMode ON session armed 3/3 hooks with passive + windowed logging");

        alignas(16) uint8_t fakeTask[0x300]{};
        const auto h01 = reinterpret_cast<pt::FnStateSetter>(pt::testing::getStubH01Ptr());
        (void)h01(fakeTask, 15, 1u, 900u);
        Sleep(300u);

        const auto stBefore = pt::queryPhoneTraceStatus();
        check(stBefore.active && stBefore.traceHooksArmed && stBefore.passiveEnabled && stBefore.windowEnabled,
              "active status reflects both passive and windowed tracing before DevMode OFF");
        // Also verify phoneTraceEnabled ON->OFF while DevMode stays ON plans ShutdownToDormant
        const auto traceOffAct = pt::planPhoneTraceReload(
            stBefore.active, stBefore.traceHooksArmed, stBefore.dndHookArmed,
            stBefore.windowEnabled && !stBefore.windowPaused,
            /*nextDevMode=*/true, /*nextPhoneTraceEnabled=*/false, /*nextPhoneDnd=*/false);
        check(traceOffAct == pt::PhoneTraceReloadAction::ShutdownToDormant,
              "phoneTraceEnabled ON->OFF (DevMode still ON) plans ShutdownToDormant");
        const auto reloadAct = pt::planPhoneTraceReload(
            stBefore.active, stBefore.traceHooksArmed, stBefore.dndHookArmed,
            stBefore.windowEnabled && !stBefore.windowPaused,
            /*nextDevMode=*/false, /*nextPhoneTraceEnabled=*/true, /*nextPhoneDnd=*/false);
        check(reloadAct == pt::PhoneTraceReloadAction::ShutdownToDormant,
              "DevMode ON->OFF plans ShutdownToDormant");

        const auto td = pt::shutdownPhoneTrace();
        check(td.attempted && td.allUnregistered && td.drained && td.writerJoined && fb.unregCalls == 3,
              "DevMode OFF teardown unregistered all 3 hooks, drained, and joined writer");
        const auto stAfter = pt::queryPhoneTraceStatus();
        check(!stAfter.active && !stAfter.traceHooksArmed && !stAfter.dndHookArmed &&
                  !stAfter.passiveEnabled && !stAfter.windowEnabled &&
                  stAfter.sitesOk == 0u && stAfter.sitesTotal == 0u,
              "post-teardown status is 100% dormant (0 hooks, 0 passive, 0 window)");

        // Find the passive log, check it contains PHN|FOOT (closed cleanly), then verify zero further output.
        std::filesystem::path passiveLogPath;
        int passiveLogCount = 0;
        for (const auto& ent : std::filesystem::directory_iterator(devOffDir)) {
            const std::wstring fn = ent.path().filename().wstring();
            if (fn.rfind(L"phone_trace_", 0u) == 0u) {
                passiveLogPath = ent.path();
                ++passiveLogCount;
            }
        }
        check(passiveLogCount == 1, "exactly one passive log file created during DevMode ON");
        const uintmax_t passiveSizeAfter = passiveLogPath.empty() ? 0u : std::filesystem::file_size(passiveLogPath, ec);
        const std::filesystem::path tailPath = devOffDir / L"KuroPhoneTail.txt";
        const uintmax_t tailSizeAfter = std::filesystem::exists(tailPath, ec) ? std::filesystem::file_size(tailPath, ec) : 0u;
        if (!passiveLogPath.empty()) {
            std::ifstream pf(passiveLogPath);
            std::ostringstream ss;
            ss << pf.rdbuf();
            const std::string pbody = ss.str();
            check(pbody.find("PHN|SET|") != std::string::npos && pbody.find("PHN|FOOT|") != std::string::npos,
                  "passive log captured event and closed with PHN|FOOT on teardown");
        }

        // Wait past tail flush interval: zero new files and zero byte growth after teardown!
        Sleep(350u);
        int passiveLogCountLater = 0;
        for (const auto& ent : std::filesystem::directory_iterator(devOffDir)) {
            if (ent.path().filename().wstring().rfind(L"phone_trace_", 0u) == 0u) {
                ++passiveLogCountLater;
            }
        }
        const uintmax_t passiveSizeLater = passiveLogPath.empty() ? 0u : std::filesystem::file_size(passiveLogPath, ec);
        const uintmax_t tailSizeLater = std::filesystem::exists(tailPath, ec) ? std::filesystem::file_size(tailPath, ec) : 0u;
        check(passiveLogCountLater == 1 && passiveSizeLater == passiveSizeAfter && tailSizeLater == tailSizeAfter,
              "zero further file output after DevMode OFF teardown");

        // Re-enabling DevMode + phoneTraceEnabled after teardown explicitly reports RestartRequired.
        const auto reEnableAct = pt::planPhoneTraceReload(
            stAfter.active, stAfter.traceHooksArmed, stAfter.dndHookArmed,
            stAfter.windowEnabled && !stAfter.windowPaused,
            /*nextDevMode=*/true, /*nextPhoneTraceEnabled=*/true, /*nextPhoneDnd=*/false);
        check(reEnableAct == pt::PhoneTraceReloadAction::RestartRequired,
              "re-enabling PhoneTrace after DevMode OFF teardown requires restart");
    }

    std::filesystem::remove_all(tmpDir, ec);
    (void)VirtualFree(imgBase, 0u, MEM_RELEASE);
}

}  // namespace

int main() {
    testConfig();
    testSiteTable();
    testExactArityStubAbiCanaries();
    testAtomicDndContextConcurrency();
    testRing();
    testSha256();
    testRollingWindowAndReloadPlanner();
    testDndPolicy();
    testBootstrapHostHooksRollbackAndTail();
    if (g_fail == 0) {
        std::printf("pt_tests: ALL PASS\n");
        return 0;
    }
    std::printf("pt_tests: %d FAILURES\n", g_fail);
    return 1;
}
