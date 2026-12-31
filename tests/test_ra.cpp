#include "../src/ra/ra_engine.h"
#include "../src/ra/ra_sites.h"

#include <cstdio>
#include <cstring>
#include <unordered_set>

namespace {

int g_checks   = 0;
int g_failures = 0;

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        ++g_checks;                                                                      \
        if (!(cond)) {                                                                   \
            ++g_failures;                                                                \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
        }                                                                                \
    } while (0)

void testSiteTableInvariants() {
    using namespace kuro::ra;

    static_assert(kCalledSigs.size() == 15u);
    static_assert(kDetourSpecs.size() == 35u);
    static_assert(kFriendSiteSpecs.size() == 12u);
    static_assert(kTotalCheckCount == 47u);
    static_assert(kKeepInputNames.size() == 58u);
    g_checks += 5;

    std::unordered_set<uint32_t> detourRvas;
    for (std::size_t i = 0u; i < kDetourSpecs.size(); ++i) {
        const DetourSpec& d = kDetourSpecs[i];
        CHECK(static_cast<std::size_t>(d.id) == i);
        CHECK((d.rva & 7u) == 0u);  // 8-byte aligned entries
        CHECK(d.headLen >= 5u && d.headLen <= d.checkLen && d.checkLen <= 20u);
        CHECK(d.name != nullptr && d.name[0] != '\0');
        CHECK(detourRvas.insert(d.rva).second);
    }

    std::unordered_set<uint32_t> siteRvas;
    for (const FriendSiteSpec& s : kFriendSiteSpecs) {
        CHECK(s.oldBytes[0] == 0xE8u);
        int32_t rel = 0;
        std::memcpy(&rel, s.oldBytes + 1u, 4u);
        const int64_t target = static_cast<int64_t>(s.rva) + 5ll + static_cast<int64_t>(rel);
        CHECK(target == static_cast<int64_t>(kRvaIsFriendly));
        CHECK(siteRvas.insert(s.rva).second);
        CHECK(detourRvas.count(s.rva) == 0u);
    }

    // Verify zero collisions with CombatTrace V2 10 sites
    constexpr uint32_t kCtRvas[10] = {
        0x0463B5B0u, 0x037B57C0u, 0x01B2D7B0u, 0x04644C60u,
        0x036AF790u, 0x036B0490u, 0x036AF080u, 0x04639FB0u,
        0x04640B70u, 0x04646DD0u,
    };
    for (uint32_t cr : kCtRvas) {
        CHECK(detourRvas.count(cr) == 0u);
        CHECK(siteRvas.count(cr) == 0u);
    }
}

void testPolicyAndClassifiers() {
    using namespace kuro::ra;

    // Default config is dormant (enabled = false)
    const RaConfig def{};
    CHECK(!def.enabled);
    CHECK(def.useWeapons && def.attackAnyone && def.spareStoryCharacters && def.stealCars);

    // Off -> nothing live
    {
        const auto eff = computeEffectiveFlags(def, true, false);
        CHECK(!eff.gunLive && !eff.hurtLive && !eff.carLive && eff.spareLive);
    }

    // On + installed + Story Lock blocked -> nothing live (pass-through!)
    {
        RaConfig on{};
        on.enabled = true;
        const auto blocked = computeEffectiveFlags(on, true, true);
        CHECK(!blocked.gunLive && !blocked.hurtLive && !blocked.carLive && blocked.spareLive);

        // On + installed + free roam -> all enabled sub-switches live
        const auto freeRoam = computeEffectiveFlags(on, true, false);
        CHECK(freeRoam.gunLive && freeRoam.hurtLive && freeRoam.carLive && freeRoam.spareLive);

        // Sub-switch isolation
        on.useWeapons           = false;
        on.spareStoryCharacters = false;
        const auto partial = computeEffectiveFlags(on, true, false);
        CHECK(!partial.gunLive && partial.hurtLive && partial.carLive && !partial.spareLive);

        // Hooks not installed -> nothing live
        const auto noHooks = computeEffectiveFlags(on, false, false);
        CHECK(!noHooks.gunLive && !noHooks.hurtLive && !noHooks.carLive);
    }

    // JOAAT known GTA hashes (case-insensitive)
    CHECK(joaatLower("GROUP_UNARMED") == 0xA00FC1E4u);
    CHECK(joaatLower("group_unarmed") == 0xA00FC1E4u);
    CHECK(joaatLower("player_jason")  == 0x072B3FF4u);
    CHECK(joaatLower("player_lucia")  == 0xD058819Fu);
    CHECK(joaatLower(nullptr)         == 0u);

    // Weapon block reasons
    CHECK(isLiftedOuterBlockReason(0x04u));
    CHECK(isLiftedOuterBlockReason(0x09u));
    CHECK(isLiftedOuterBlockReason(0x0Au));
    CHECK(isLiftedOuterBlockReason(0x14u));
    CHECK(!isLiftedOuterBlockReason(0x15u));  // 0x15 is inner-only
    CHECK(isLiftedInnerBlockReason(0x15u));
    CHECK(isLiftedOuterBlockReason(0x26u));
    CHECK(isLiftedOuterBlockReason(0x27u));
    CHECK(isLiftedOuterBlockReason(0x28u));
    CHECK(isLiftedOuterBlockReason(0x2Eu));
    CHECK(!isLiftedInnerBlockReason(0x01u));  // dead/ragdoll/swimming left to game

    // Area car theft bits
    CHECK(isCarTheftAreaBit(0x12u));
    CHECK(isCarTheftAreaBit(0x13u));
    CHECK(!isCarTheftAreaBit(0x11u));
    CHECK(!isCarTheftAreaBit(0x14u));
}

void testDormantLifecycleOffline() {
    using namespace kuro::ra;

    RestrictedAreasEngine engine;
    RaConfig cfg{};
    engine.setConfig(cfg, /*storyBlocked=*/false, /*allowNativeCalls=*/false);
    engine.tick(1000u, false);
    const RaStatus st = engine.status();
    CHECK(!st.enabled && !st.installed && !st.unavailable && !st.active);
    CHECK(st.total == 47);
    CHECK(st.summary == "OFF");

    // Enabling while Story Lock blocked stays safely blocked and does not attempt install yet
    cfg.enabled = true;
    engine.setConfig(cfg, /*storyBlocked=*/true, /*allowNativeCalls=*/false);
    engine.tick(2000u, true);
    const RaStatus stBlk = engine.status();
    CHECK(stBlk.enabled && !stBlk.installed && stBlk.blockedByStory && !stBlk.active);
    CHECK(stBlk.summary == "Blocked (Story Lock)");

    // Read-only snapshot off the game executable fails closed cleanly (both default and explicit bad base)
    const auto rSnap = RestrictedAreasEngine::readPlayerRestrictionSnapshot();
    CHECK(!rSnap.valid);
    engine.setTargetImageBase(0x12340000u);
    const auto rSnapBad = RestrictedAreasEngine::readPlayerRestrictionSnapshot(0x12340000u);
    CHECK(!rSnapBad.valid);
    engine.setTargetImageBase(0u);

    // Shutdown while dormant is a safe no-op
    engine.shutdown(false);
}

class FakeRaHookBackend final : public kuro::ra::IRaHookBackend {
public:
    int  installCalls  = 0;
    int  teardownCalls = 0;
    int  pinCalls      = 0;
    int  livePatches   = 0;
    bool failInstall   = false;
    bool failDrain     = false;
    bool failRestore   = false;

    bool installOrRearm(int& inPlaceOut, int& totalOut, std::string& whyOut) override {
        ++installCalls;
        totalOut = 47;
        if (failInstall) {
            inPlaceOut = 0;
            whyOut     = "simulated install refusal";
            return false;
        }
        livePatches = 47;
        inPlaceOut  = 47;
        whyOut.clear();
        return true;
    }

    kuro::ra::RaTeardownResult teardown(bool processExit) override {
        ++teardownCalls;
        if (processExit) {
            livePatches = 0;
            return {true, true};
        }
        if (failRestore) {
            livePatches = 3;  // simulate stuck patches
            return {!failDrain, false};
        }
        livePatches = 0;
        return {!failDrain, true};
    }

    void pinModule() noexcept override { ++pinCalls; }
    int  installedCount() const noexcept override { return livePatches; }
};

class FakeRaNatives final : public kuro::ra::IRestrictedNatives {
public:
    int                                      probedCalls = 0;
    int                                      nativeCalls = 0;
    std::vector<kuro::ra::RaHandle16>        existingPeds;
    std::vector<kuro::ra::RaHandle16>        deadPeds;
    std::vector<std::pair<kuro::ra::RaHandle16, bool>> stopSpeakingLog;

    void ensureProbed() noexcept override { ++probedCalls; }
    bool getPlayerPed(kuro::ra::RaHandle16&) override { ++nativeCalls; return false; }
    bool getPlayerIndex(int32_t&) override { ++nativeCalls; return false; }
    bool doesEntityExist(const kuro::ra::RaHandle16& ent) override {
        ++nativeCalls;
        for (const auto& h : existingPeds) if (h == ent) return true;
        return false;
    }
    bool getEntityCoords(const kuro::ra::RaHandle16&, kuro::ra::RaVec3&) override { ++nativeCalls; return false; }
    bool isEntityAPed(const kuro::ra::RaHandle16&) override { ++nativeCalls; return true; }
    bool isPedAPlayer(const kuro::ra::RaHandle16&) override { ++nativeCalls; return false; }
    bool isPedDeadOrDying(const kuro::ra::RaHandle16& ped) override {
        ++nativeCalls;
        for (const auto& h : deadPeds) if (h == ped) return true;
        return false;
    }
    bool getEntityHealth(const kuro::ra::RaHandle16&, int32_t&) override { ++nativeCalls; return false; }
    bool getEntityMaxHealth(const kuro::ra::RaHandle16&, int32_t&) override { ++nativeCalls; return false; }
    bool getFreeAimingEntity(int32_t, kuro::ra::RaHandle16&) override { ++nativeCalls; return false; }
    bool getPlayerTargetEntity(int32_t, kuro::ra::RaHandle16&) override { ++nativeCalls; return false; }
    bool getMeleeTargetForPed(const kuro::ra::RaHandle16&, kuro::ra::RaHandle16&) override { ++nativeCalls; return false; }
    void getNearbyPeds(const kuro::ra::RaHandle16&, float, int, std::vector<kuro::ra::RaHandle16>&) override { ++nativeCalls; }
    bool stopPedSpeaking(const kuro::ra::RaHandle16& ped, bool shaking) override {
        ++nativeCalls;
        stopSpeakingLog.push_back({ped, shaking});
        return true;
    }
    bool stopCurrentPlayingSpeech(const kuro::ra::RaHandle16&) override { ++nativeCalls; return true; }
    bool isAnySpeechPlaying(const kuro::ra::RaHandle16&) override { ++nativeCalls; return false; }
    uint32_t getPlayingSpeechContext(const kuro::ra::RaHandle16&) override { ++nativeCalls; return 0u; }
};

void testOffTeardownRearmAndPinFallback() {
    using namespace kuro::ra;

    FakeRaHookBackend backend;
    FakeRaNatives     natives;
    const RaHandle16  livingNpc{0x1001u, 1u};
    natives.existingPeds.push_back(livingNpc);

    RestrictedAreasEngine engine;
    engine.setHookBackendForTest(&backend);
    engine.setNatives(&natives);
    engine.setHandoffScope(L"test_ra_off_teardown");

    // 1. Boot OFF -> zero hooks installed
    RaConfig cfg{};
    engine.setConfig(cfg, false, true);
    engine.tick(100u, false);
    CHECK(backend.installCalls == 0 && backend.livePatches == 0);
    CHECK(!engine.status().installed && engine.status().inPlace == 0);

    // 2. Enable ON -> installs all 47 patches
    cfg.enabled = true;
    engine.setConfig(cfg, false, true);
    engine.tick(200u, false);
    CHECK(backend.installCalls == 1 && backend.livePatches == 47);
    CHECK(engine.status().installed && engine.status().inPlace == 47 && engine.status().active);

    // 3. Story Lock blocks -> keeps patches in pass-through (zero hook churn) AND unmutes guarded NPCs
    engine.recordMutedPedForTest(0xAAA0u, 11u, livingNpc);
    CHECK(engine.trackedMutedPedCountForTest() == 1u);
    engine.tick(300u, /*storyBlocked=*/true);
    CHECK(backend.teardownCalls == 0 && backend.livePatches == 47);
    CHECK(engine.status().installed && engine.status().blockedByStory && !engine.status().active);
    CHECK(natives.stopSpeakingLog.size() == 1u &&
          natives.stopSpeakingLog[0].first == livingNpc &&
          natives.stopSpeakingLog[0].second == false);

    // 4. Story Lock lifts -> active again without re-installing
    engine.tick(400u, /*storyBlocked=*/false);
    CHECK(backend.installCalls == 1 && engine.status().active);

    // 5. Toggle OFF -> unmutes guarded NPCs AND tears down all 47 patches back to zero-hook dormancy
    engine.recordMutedPedForTest(0xAAA0u, 11u, livingNpc);
    cfg.enabled = false;
    engine.setConfig(cfg, false, true);
    CHECK(backend.teardownCalls == 1 && backend.livePatches == 0 && backend.pinCalls == 0);
    CHECK(!engine.status().installed && engine.status().inPlace == 0 && !engine.status().active);
    CHECK(engine.status().summary == "OFF");
    CHECK(natives.stopSpeakingLog.size() == 2u);
    engine.tick(500u, false);
    CHECK(backend.installCalls == 1 && backend.livePatches == 0);

    // 6. Re-enable ON -> cleanly re-arms all 47 patches
    cfg.enabled = true;
    engine.setConfig(cfg, false, true);
    engine.tick(600u, false);
    CHECK(backend.installCalls == 2 && backend.livePatches == 47 && engine.status().active);

    // 7. Incomplete OFF teardown (stuck caller / failed restore) -> pins module & fails closed
    backend.failDrain = true;
    cfg.enabled       = false;
    engine.setConfig(cfg, false, true);
    CHECK(backend.teardownCalls == 2 && backend.pinCalls == 1);
    CHECK(engine.status().unavailable);
    CHECK(engine.status().why.find("pinned") != std::string::npos);

    // Must refuse to re-arm once pinned
    cfg.enabled = true;
    engine.setConfig(cfg, false, true);
    engine.tick(700u, false);
    CHECK(backend.installCalls == 2 && engine.status().unavailable);
}

void testHotReloadNpcUnmuteHandoff() {
    using namespace kuro::ra;

    const std::wstring scope = L"test_ra_hot_reload_unmute";
    // Clean any leftover file from a previous interrupted run
    {
        RaReloadUnmuteHandoff dummy{};
        (void)takePendingRaReloadUnmuteHandoff(dummy, scope);
    }

    FakeRaHookBackend backend1;
    FakeRaNatives     natives1;
    const RaHandle16  livingNpc{0x2001u, 1u};
    const RaHandle16  deadNpc{0x2002u, 1u};
    const RaHandle16  goneNpc{0x2003u, 1u};

    RestrictedAreasEngine engine1;
    engine1.setHookBackendForTest(&backend1);
    engine1.setNatives(&natives1);
    engine1.setHandoffScope(scope);

    RaConfig cfg{};
    cfg.enabled      = true;
    cfg.attackAnyone = true;
    engine1.setConfig(cfg, false, true);
    engine1.tick(100u, false);
    CHECK(backend1.livePatches == 47);

    // Simulate three muted NPCs still tracked when VISE hot-reload calls shutdown(false)
    engine1.recordMutedPedForTest(0xBBB1u, 21u, livingNpc);
    engine1.recordMutedPedForTest(0xBBB2u, 22u, deadNpc);
    engine1.recordMutedPedForTest(0xBBB3u, 23u, goneNpc);
    CHECK(engine1.trackedMutedPedCountForTest() == 3u);

    const int nativeCallsBeforeShutdown = natives1.nativeCalls;
    engine1.shutdown(/*processExit=*/false);

    // Zero VISE natives invoked during VISE_PLUGIN_SHUTDOWN, and all patches restored
    CHECK(natives1.nativeCalls == nativeCallsBeforeShutdown);
    CHECK(natives1.stopSpeakingLog.empty());
    CHECK(backend1.livePatches == 0);
    CHECK(engine1.trackedMutedPedCountForTest() == 0u);

    // Reloaded plugin instance boots with RA OFF -> first live script tick STILL drains handoff
    // and unmutes ONLY the living existing NPC!
    FakeRaHookBackend backend2;
    FakeRaNatives     natives2;
    natives2.existingPeds.push_back(livingNpc);
    natives2.existingPeds.push_back(deadNpc);
    natives2.deadPeds.push_back(deadNpc);

    RestrictedAreasEngine engine2;
    engine2.setHookBackendForTest(&backend2);
    engine2.setNatives(&natives2);
    engine2.setHandoffScope(scope);

    RaConfig offCfg{};
    offCfg.enabled = false;
    engine2.setConfig(offCfg, false, /*allowNativeCalls=*/false);
    engine2.tick(200u, false);

    CHECK(backend2.installCalls == 0 && backend2.livePatches == 0);
    CHECK(natives2.stopSpeakingLog.size() == 1u);
    CHECK(natives2.stopSpeakingLog[0].first == livingNpc && natives2.stopSpeakingLog[0].second == false);

    // Second tick must not re-unmute (handoff file was consumed and deleted)
    engine2.tick(300u, false);
    CHECK(natives2.stopSpeakingLog.size() == 1u);
}

}  // namespace

int main() {
    testSiteTableInvariants();
    testPolicyAndClassifiers();
    testDormantLifecycleOffline();
    testOffTeardownRearmAndPinFallback();
    testHotReloadNpcUnmuteHandoff();
    std::printf("ra_tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
