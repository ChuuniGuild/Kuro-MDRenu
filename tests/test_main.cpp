#include "cf/detour.h"
#include "cf/loader_guard.h"
#include "coexistence.h"
#include "config.h"
#include "game_bridge.h"
#include "input_guard.h"
#include "integration.h"
#include "menu_model.h"
#include "overlay_policy.h"
#include "pc2/loader_guard.h"
#include "pc2_fake_game.h"
#include "target_image.h"

#include <windows.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

namespace {

int checks = 0;
int failures = 0;

void expect(bool condition, const char* expression, int line) {
    ++checks;
    if (!condition) {
        ++failures;
        std::cerr << "FAIL line " << line << ": " << expression << '\n';
    }
}
#define CHECK(x) expect((x), #x, __LINE__)

struct FakeBridge final : kuro::IGameBridge {
    std::array<kuro::CharacterView, 2> chars{};
    bool focusEnabled = true;
    float meter = 0.0f;
    int chargeCalls = 0;
    int writes = 0;
    bool writeOk = true;
    kuro::StoryState story{true, false, false};
    bool probed = true;

    bool ensureProbed() override { return probed; }
    bool isProbed() const override { return probed; }

    bool readStory(kuro::StoryState& out) override {
        out = story;
        return true;
    }

    bool readCharacter(int index, kuro::CharacterView& out) override {
        if (index < 0 || index >= 2 || !chars[index].available) return false;
        out = chars[index];
        return true;
    }
    bool writeCharacter(int index, int profile, float score, bool setProfile, bool setScore, int condition) override {
        if (!writeOk || index < 0 || index >= 2) return false;
        ++writes;
        if (setProfile) {
            chars[index].condition = profile == 4 ? 3 : condition;
            chars[index].profile = profile;
        }
        if (setScore) {
            if (!setProfile) chars[index].condition = 0;
            chars[index].score = score;
        }
        return true;
    }
    bool readFocus(bool& enabled, float& value) override {
        enabled = focusEnabled;
        value = meter;
        return true;
    }
    bool chargeFocus(bool requireStoryEnabled) override {
        ++chargeCalls;
        if (!focusEnabled && requireStoryEnabled) return false;
        for (int i = 0; i < 12; ++i) {
            const float before = meter;
            meter = std::min(13.0f, meter + 1.0f);
            ++chargeCalls;
            if (meter <= before + 0.01f) break;
        }
        return true;
    }
};

struct FakeSubmodules final : kuro::IIntegratedSubmodules {
    bool pcEligible = true;
    bool pcConflict = false;
    bool pcLive = true;
    bool pcEnabled = false;
    bool pcVehicle = true;
    bool pcBlend = false;

    bool cfEligible = true;
    bool cfConflict = false;
    bool cfAnchors = true;
    bool cfDetour = true;
    bool cfNatives = true;
    cf::Config cfCfg{};

    bool lastStoryLock = true;
    int storyLockChanges = 0;
    int reloadCalls = 0;
    bool reloadShouldSucceed = true;

    kuro::PlayerControlView queryPlayerControlView() override {
        kuro::PlayerControlHost host({}, pcEnabled);
        pc2::Config c = host.config();
        c.vehicleEnabled = pcVehicle;
        c.releaseMode = pcBlend ? pc2::ReleaseMode::BlendAfterSettle : pc2::ReleaseMode::Natural;
        host.setConfig(c);
        return host.buildView(pcEligible, pcConflict, pcLive, false, "");
    }

    bool togglePlayerControl(std::string& feedbackOut) override {
        if (!pcEligible || pcConflict || !pcLive) {
            feedbackOut = "PlayerControl unavailable";
            return false;
        }
        pcEnabled = !pcEnabled;
        feedbackOut = pcEnabled ? "PC ON" : "PC OFF";
        return true;
    }

    bool togglePlayerControlVehicle(std::string& feedbackOut) override {
        pcVehicle = !pcVehicle;
        feedbackOut = pcVehicle ? "Veh ON" : "Veh OFF";
        return true;
    }

    bool togglePlayerControlReleaseMode(std::string& feedbackOut) override {
        pcBlend = !pcBlend;
        feedbackOut = pcBlend ? "Blend" : "Natural";
        return true;
    }

    kuro::CameraFixView queryCameraFixView(bool storyLock, bool storyBlocked) override {
        return kuro::buildCameraFixView(
            cfEligible, cfConflict, cfAnchors, cfDetour, cfNatives,
            cfCfg, storyLock, storyBlocked, "", "Near-Relay (7B atomic)");
    }

    bool toggleCameraFix(std::string& feedbackOut) override {
        if (!kuro::isCameraFixAvailable(cfEligible, cfConflict, cfAnchors, cfDetour)) {
            feedbackOut = "CameraFix unavailable";
            return false;
        }
        cfCfg.enabled = !cfCfg.enabled;
        feedbackOut = cfCfg.enabled ? "CF ON" : "CF OFF";
        return true;
    }

    bool toggleCameraFixSuppressVehicle(std::string& feedbackOut) override {
        cfCfg.suppressVehicleCam = !cfCfg.suppressVehicleCam;
        feedbackOut = "Toggled suppress";
        return true;
    }

    bool toggleCameraFixExitCinematics(std::string& feedbackOut) override {
        cfCfg.exitActiveCinematics = !cfCfg.exitActiveCinematics;
        feedbackOut = "Toggled exit";
        return true;
    }

    bool toggleCameraFixDiagnostics(std::string& feedbackOut) override {
        cfCfg.diagnostics = !cfCfg.diagnostics;
        feedbackOut = "Toggled diag";
        return true;
    }

    void onStoryLockChanged(bool storyLock) override {
        lastStoryLock = storyLock;
        ++storyLockChanges;
    }

    bool reloadUnifiedConfig(std::string& feedbackOut) override {
        ++reloadCalls;
        feedbackOut = reloadShouldSucceed ? "Reloaded" : "Reload failed";
        return reloadShouldSucceed;
    }
};

kuro::FeatureView availableView() {
    kuro::FeatureView view;
    view.story = {true, false, false};
    view.storyLock = true;
    view.storyBlocked = false;
    view.criminalAvailable = true;
    view.focusAvailable = true;
    view.focusEnabled = true;
    for (int i = 0; i < 2; ++i) {
        view.characters[i].available = true;
        view.characters[i].profile = i == 0 ? 0 : 3;
        view.characters[i].score = i == 0 ? 0.0f : -85.0f;
    }
    view.playerControl.available = true;
    view.playerControl.status = "Inactive";
    view.cameraFix.available = true;
    view.cameraFix.anchorsMatched = true;
    view.cameraFix.detourInstalled = true;
    view.cameraFix.status = "Inactive";
    return view;
}

// 1. Preserved Kuro v0.1.0 model tests (adapted to 5-page Home + Story Lock)
void testModel() {
    CHECK(kuro::KuroConfig{}.hotkey == VK_F6);
    CHECK(kuro::parseHotkey("bad") == VK_F6);
    CHECK(kuro::parseHotkey("F6") == VK_F6);
    CHECK(kuro::parseHotkey("insert") == VK_INSERT);
    CHECK(kuro::parseHotkey("0x76") == VK_F7);
    CHECK(kuro::parseHotkey("bad", VK_F8) == VK_F8);
    CHECK(!mm::shouldSuppressGameVk(VK_ESCAPE, false, VK_F7));
    CHECK(mm::shouldSuppressGameVk(VK_ESCAPE, true, VK_F7));
    CHECK(mm::shouldSuppressGameVk(VK_UP, true, VK_F7));
    CHECK(mm::shouldSuppressGameVk(VK_RETURN, true, VK_F7));
    CHECK(!mm::shouldSuppressGameVk(VK_F7, true, VK_F7));
    CHECK(!mm::shouldSuppressGameVk('W', true, VK_ESCAPE));

    CHECK(kuro::MenuModel::profileFromScore(10.0f) == 0);
    CHECK(kuro::MenuModel::profileFromScore(-10.99f) == 0);
    CHECK(kuro::MenuModel::profileFromScore(-11.0f) == 1);
    CHECK(kuro::MenuModel::profileFromScore(-41.0f) == 2);
    CHECK(kuro::MenuModel::profileFromScore(-40.99f) == 1);
    CHECK(kuro::MenuModel::profileFromScore(-71.0f) == 3);
    CHECK(kuro::MenuModel::profileFromScore(-70.99f) == 2);
    CHECK(kuro::MenuModel::clampScore(-1000.0f) == -100.0f);
    CHECK(kuro::MenuModel::clampScore(1000.0f) == 10.0f);

    kuro::MenuModel model;
    model.open = true;
    model.rebuild(availableView());
    CHECK(model.rows.size() == 6);
    CHECK(model.rows[0].label == "Criminal Profile");
    CHECK(model.rows[1].label == "Focus");
    CHECK(model.rows[2].label == "PlayerControl");
    CHECK(model.rows[3].label == "CameraFix");
    CHECK(model.rows[4].label == "Story Lock");
    CHECK(model.rows[5].label == "Reload Config");

    auto action = model.handle({false, false, false, false, false, false, true});
    CHECK(action.type == kuro::ActionType::OpenPage);
    CHECK(action.page == static_cast<int>(kuro::Page::Criminal));
    model.page = kuro::Page::Criminal;
    model.rebuild(availableView());
    CHECK(model.rows.size() == 6);
    action = model.handle({false, false, false, false, false, true, false});
    CHECK(action.type == kuro::ActionType::None);
    CHECK(std::string(model.rows[0].value) == "Hardened");
    action = model.handle({false, false, false, false, false, false, true});
    CHECK(action.type == kuro::ActionType::SetProfile);
    CHECK(action.character == 0 && action.index == 1);

    model.selected = 1;
    action = model.handle({false, false, false, false, false, true, false});
    CHECK(std::string(model.rows[1].value).find("1") == 0);
    for (int i = 0; i < 20; ++i) model.handle({false, false, false, false, false, true, false});
    CHECK(model.scorePick[0] == 10.0f);
    action = model.handle({false, false, false, false, false, false, true});
    CHECK(action.type == kuro::ActionType::SetScore && action.value == 10.0f);

    model.selected = 2;
    action = model.handle({false, false, false, false, false, false, true});
    CHECK(action.type == kuro::ActionType::ToggleLock && action.character == 0);
    model.selected = 5;
    model.rebuild(availableView());
    CHECK(model.selected == 5);
    action = model.handle({false, false, false, false, false, false, true});
    CHECK(action.type == kuro::ActionType::ToggleLock && action.character == 1);

    kuro::FeatureView unavailable;
    model.page = kuro::Page::Criminal;
    model.rebuild(unavailable);
    action = model.handle({false, false, false, false, false, false, true});
    CHECK(action.type == kuro::ActionType::None);

    model.rebuild(availableView());
    model.open = true;
    model.page = kuro::Page::Criminal;
    action = model.handle({false, true, false, false, false, false, false});
    CHECK(model.open && model.page == kuro::Page::Home && action.type == kuro::ActionType::None);
    action = model.handle({false, true, false, false, false, false, false});
    CHECK(!model.open && action.type == kuro::ActionType::None);
    action = model.handle({false, false, false, false, false, false, true});
    CHECK(action.type == kuro::ActionType::None);

    // Navigate to PlayerControl & CameraFix pages
    model.open = true;
    model.page = kuro::Page::Home;
    model.rebuild(availableView());
    model.selected = 2;
    action = model.handle({false, false, false, false, false, false, true});
    CHECK(action.type == kuro::ActionType::OpenPage && action.page == static_cast<int>(kuro::Page::PlayerControl));
    model.selected = 3;
    action = model.handle({false, false, false, false, false, false, true});
    CHECK(action.type == kuro::ActionType::OpenPage && action.page == static_cast<int>(kuro::Page::CameraFix));
    model.selected = 5;
    action = model.handle({false, false, false, false, false, false, true});
    CHECK(action.type == kuro::ActionType::ReloadConfig);
}

// 2. Preserved Kuro service tests + REVISED Story Lock scope tests
void testServiceAndRevisedStoryLockScope() {
    FakeBridge bridge;
    FakeSubmodules subs;
    bridge.chars[0] = {true, 0, 0.0f, 0, false};
    bridge.chars[1] = {true, 3, -85.0f, 0, false};
    kuro::FeatureService service(bridge, &subs);
    kuro::MenuModel model;
    model.rebuild(service.snapshot());

    // Story Lock boots ON
    CHECK(service.storyLock());

    // Mission active: Criminal Profile writes BLOCKED, CameraFix BLOCKED, Focus & PlayerControl ALLOWED!
    bridge.story = {true, true, false};
    CHECK(service.snapshot().storyBlocked);
    service.apply({kuro::ActionType::SetProfile, 0, 0, 4, 0.0f}, model);
    CHECK(bridge.writes == 0);

    // CameraFix: OFF -> Inactive; ON during mission -> Blocked; Story Lock OFF -> Active!
    CHECK(service.snapshot().cameraFix.status == "Inactive");
    service.apply({kuro::ActionType::ToggleCameraFix, 0, -1, 0, 0.0f}, model);
    CHECK(subs.cfCfg.enabled == true);
    CHECK(service.snapshot().cameraFix.status == "Blocked");
    CHECK(service.snapshot().cameraFix.statusKind == kuro::CameraStatusKind::Blocked);

    // Focus during mission with Story Lock ON: STILL WORKS when IS_SPECIAL_ABILITY_ENABLED == true!
    bridge.focusEnabled = true;
    bridge.meter = 0.0f;
    bridge.chargeCalls = 0;
    service.apply({kuro::ActionType::RefillFocus, 0, -1, 0, 0.0f}, model);
    CHECK(bridge.meter == 12.0f);

    // Unlimited Focus tick during mission with Story Lock ON: STILL CHARGES!
    service.apply({kuro::ActionType::ToggleUnlimitedFocus, 0, -1, 0, 0.0f}, model);
    const int beforeMissionTick = bridge.chargeCalls;
    service.tick(1.0);
    CHECK(bridge.chargeCalls > beforeMissionTick);

    // Focus intrinsic guard: when IS_SPECIAL_ABILITY_ENABLED == false, NEVER charges even if Story Lock is OFF!
    bridge.focusEnabled = false;
    bridge.meter = 0.0f;
    service.apply({kuro::ActionType::ToggleStoryLock, 0, -1, 0, 0.0f}, model); // Story Lock OFF
    CHECK(!service.storyLock());
    CHECK(subs.lastStoryLock == false);
    CHECK(service.snapshot().cameraFix.status == "Active");
    service.apply({kuro::ActionType::RefillFocus, 0, -1, 0, 0.0f}, model);
    CHECK(bridge.meter == 0.0f); // Intrinsic IS_SPECIAL_ABILITY_ENABLED blocked charge!
    service.tick(1.5);
    CHECK(bridge.meter == 0.0f); // Unlimited Focus also respected IS_SPECIAL_ABILITY_ENABLED!

    // With Story Lock OFF, Criminal Profile write succeeds even during mission
    service.apply({kuro::ActionType::SetProfile, 0, 0, 4, 0.0f}, model);
    CHECK(bridge.writes == 1);

    // Re-enable Story Lock, turn off Unlimited Focus, exit mission
    service.apply({kuro::ActionType::ToggleStoryLock, 0, -1, 0, 0.0f}, model);
    CHECK(service.storyLock());
    CHECK(subs.lastStoryLock == true);
    service.apply({kuro::ActionType::ToggleUnlimitedFocus, 0, -1, 0, 0.0f}, model);
    bridge.story = {true, false, false};
    bridge.focusEnabled = true;

    // CameraFix active in free roam, blocked in cutscene and unknown story state
    CHECK(service.snapshot().cameraFix.status == "Active");
    bridge.story = {true, false, true}; // cutscene
    CHECK(service.snapshot().cameraFix.status == "Blocked");
    bridge.story = {false, false, false}; // unknown
    CHECK(service.snapshot().cameraFix.status == "Blocked");
    bridge.story = {true, false, false}; // back to free roam
    CHECK(service.snapshot().cameraFix.status == "Active");

    // PlayerControl toggles cleanly even while Story Lock is ON and mission/cutscene/unknown is active!
    bridge.story = {false, false, false}; // unknown story state
    CHECK(service.snapshot().storyBlocked);
    service.apply({kuro::ActionType::TogglePlayerControl, 0, -1, 0, 0.0f}, model);
    CHECK(subs.pcEnabled == true);
    service.apply({kuro::ActionType::TogglePlayerControl, 0, -1, 0, 0.0f}, model);
    CHECK(subs.pcEnabled == false);
    bridge.story = {true, false, false};

    // Focus page rows stay enabled during mission when focusEnabled is true, disabled for Refill when focusEnabled is false
    bridge.story = {true, true, false}; // mission active
    bridge.focusEnabled = true;
    model.page = kuro::Page::Focus;
    model.rebuild(service.snapshot());
    CHECK(model.rows[0].enabled); // Unlimited Focus NOT blocked by Story Lock
    CHECK(model.rows[1].enabled); // Refill Focus NOT blocked by Story Lock
    bridge.focusEnabled = false;
    model.rebuild(service.snapshot());
    CHECK(model.rows[0].enabled);  // Toggle still reachable
    CHECK(!model.rows[1].enabled); // Refill disabled by intrinsic IS_SPECIAL_ABILITY_ENABLED

    // Criminal Profile score, lock, and refill checks preserved from v0.1.0
    bridge.story = {true, false, false};
    bridge.focusEnabled = true;
    service.apply({kuro::ActionType::SetProfile, 0, 0, 4, 0.0f}, model);
    CHECK(bridge.chars[0].condition == 3 && bridge.chars[0].profile == 4);
    service.apply({kuro::ActionType::SetScore, 0, 0, 0, -56.0f}, model);
    CHECK(bridge.chars[0].condition == 0 && bridge.chars[0].score == -56.0f);

    service.apply({kuro::ActionType::ToggleLock, 0, 0, 0, 0.0f}, model);
    bridge.chars[0].score = 10.0f;
    bridge.chars[0].profile = 0;
    service.tick(3.0);
    CHECK(bridge.chars[0].score == -56.0f && bridge.chars[0].profile == 2);
    service.apply({kuro::ActionType::ToggleLock, 0, 0, 0, 0.0f}, model);
    bridge.chars[0].score = 10.0f;
    service.tick(5.0);
    CHECK(bridge.chars[0].score == 10.0f);

    bridge.meter = 0.0f;
    bridge.chargeCalls = 0;
    service.apply({kuro::ActionType::RefillFocus, 0, -1, 0, 0.0f}, model);
    CHECK(bridge.meter == 12.0f);
    const int calls = bridge.chargeCalls;
    service.apply({kuro::ActionType::RefillFocus, 0, -1, 0, 0.0f}, model);
    CHECK(bridge.meter == 13.0f && bridge.chargeCalls == calls + 3);

    FakeBridge partial;
    partial.chars[0] = {true, 0, 0.0f, 0, false};
    kuro::FeatureService partialService(partial);
    const auto view = partialService.snapshot();
    CHECK(view.criminalAvailable && view.characters[0].available && !view.characters[1].available);
}

// 3. Menu-open PlayerControl gating, safe non-snapping disable, retired F10/F9
void testPlayerControlMenuGatingAndSafeToggle() {
    pc2::test::FakeGameApi api;
    pc2::Config cfg{};
    cfg.impactProof = true;
    cfg.vehicleImpactProof = true;
    kuro::PlayerControlHost host(cfg, /*initialEnabled=*/false);

    // Default OFF: input does nothing
    pc2::InputState held{};
    held.activateHeld = true;
    held.activatePressed = true;
    held.forwardHeld = true;
    host.tick(api, held, /*menuOpen=*/false, /*eligible=*/true, /*liveNatives=*/true, 100);
    CHECK(api.requestCalls.empty());

    // Enable PlayerControl and enter active on-foot ragdoll
    host.setEnabled(true);
    host.tick(api, held, false, true, true, 200);
    CHECK(api.requestCalls.size() == 1);
    api.pedRagdoll = true;
    api.pedSpeed = 4.0f;
    held.activatePressed = false;
    host.tick(api, held, false, true, true, 220);
    CHECK(host.controller().ragdoll().phase() == pc2::RagdollPhase::Active);
    CHECK(!api.forceCalls.empty());

    // Menu opens while Mouse3 is held: feeds all-false input -> enters Settling cleanly with ZERO FALSE snap!
    const size_t forcesBeforeMenu = api.forceCalls.size();
    const size_t falseCutsBefore = host.controller().ragdoll().telemetry().falseCutCount;
    pc2::InputState noisy = held;
    noisy.hudPressed = true;
    noisy.reloadPressed = true;
    host.tick(api, noisy, /*menuOpen=*/true, true, true, 240);
    CHECK(host.controller().ragdoll().phase() == pc2::RagdollPhase::Settling);
    CHECK(api.forceCalls.size() == forcesBeforeMenu); // forces stopped
    CHECK(host.controller().ragdoll().telemetry().falseCutCount == falseCutsBefore); // NO snap FALSE!
    CHECK(api.hudRectCount == 0 && api.hudTexts.empty()); // dead F10 HUD retired

    // Disabling PlayerControl mid-session restores proofs with ZERO snap FALSE
    host.setEnabled(false);
    host.tick(api, held, false, true, true, 260);
    CHECK(host.controller().ragdoll().phase() == pc2::RagdollPhase::Idle);
    CHECK(host.controller().ragdoll().telemetry().falseCutCount == falseCutsBefore);
    CHECK(!api.proofCalls.empty() && api.proofCalls.back().entity == api.ped && api.proofCalls.back().mask == 0); // proofs restored

    // Vehicle session: menu open immediately unfreezes vehicle and restores vehicle proofs!
    api.pedInVehicle = true;
    api.freezeCalls.clear();
    api.proofCalls.clear();
    host.setEnabled(true);
    pc2::InputState vehFreeze{};
    vehFreeze.activateHeld = true;
    vehFreeze.activatePressed = true;
    vehFreeze.freezeHeld = true;
    host.tick(api, vehFreeze, false, true, true, 300);
    CHECK(host.controller().vehicle().isActive());
    CHECK(!api.freezeCalls.empty() && api.freezeCalls.back().freeze == true);

    host.tick(api, vehFreeze, /*menuOpen=*/true, true, true, 320);
    CHECK(!host.controller().vehicle().isActive());
    CHECK(!api.freezeCalls.empty() && api.freezeCalls.back().freeze == false); // unfrozen on menu open!
    CHECK(!api.proofCalls.empty() && api.proofCalls.back().entity == api.vehicle && api.proofCalls.back().mask == 0); // proofs restored!
}

// 4. Lazy native probe + cutscene native invocation error fail-closed (no fall-through!)
struct FakeViseHostState {
    bool nativesActive = false;
    bool cutsceneFailInvoke = false;
    bool cutsceneValue = false;
    int resolveCalls = 0;
    int cutsceneInvokeCalls = 0;
};

static FakeViseHostState* g_fakeVise = nullptr;

static vise_status_t VISE_CALL fakeQueryCap(void*, vise_str_view_t name, int32_t* out) {
    if (!out) return VISE_ERR_INVALID_ARG;
    const std::string s(name.data, name.len);
    if (s == "natives") *out = (g_fakeVise && g_fakeVise->nativesActive) ? 1 : 0;
    else if (s == "script_tick") *out = 1;
    else *out = 0;
    return VISE_OK;
}

static vise_status_t VISE_CALL fakeResolveNative(void*, vise_str_view_t name, uint64_t* outHash) {
    if (!g_fakeVise || !g_fakeVise->nativesActive) return VISE_ERR_UNAVAILABLE;
    ++g_fakeVise->resolveCalls;
    const std::string s(name.data, name.len);
    if (s == "ANIMSCENE::_IS_CUTSCENE_PLAYING") { *outHash = 0x5729033625EDA6F2ull; return VISE_OK; }
    return VISE_ERR_NOT_FOUND;
}

static vise_status_t VISE_CALL fakeInvokeNative(void*, uint64_t hash, vise_native_ctx_v1* ctx) {
    if (!g_fakeVise || !g_fakeVise->nativesActive) return VISE_ERR_UNAVAILABLE;
    if (hash == 0x5729033625EDA6F2ull) {
        ++g_fakeVise->cutsceneInvokeCalls;
        if (g_fakeVise->cutsceneFailInvoke) return VISE_ERR_INTERNAL;
        ctx->return_count = 1u;
        ctx->returns[0] = g_fakeVise->cutsceneValue ? 1ull : 0ull;
        return VISE_OK;
    }
    return VISE_ERR_NOT_FOUND;
}

void testLazyProbeAndCutsceneFailClosed() {
    FakeViseHostState state{};
    g_fakeVise = &state;

    vise_host_api_v1 host{};
    host.size = sizeof(host);
    host.abi_major = VISE_ABI_MAJOR;
    host.abi_minor = VISE_ABI_MINOR;
    host.query_capability = &fakeQueryCap;
    host.resolve_native_name = &fakeResolveNative;
    host.invoke_native = &fakeInvokeNative;

    // Synthetic coreMatched target with readable mission byte (0) and invalid cutscene predicate VA.
    // If readStory ever fell through to the raw predicate on native error, it would fault/fail;
    // with proper fail-closed handling, it returns false immediately without touching predicate!
    uint8_t fakeMissionByte = 0u;
    mm::TargetImageMatch fakeTarget{};
    fakeTarget.matched = true;
    fakeTarget.coreMatched = true;
    fakeTarget.imageBase = reinterpret_cast<uintptr_t>(&fakeMissionByte) - mm::kRvaMissionFlagByte;

    auto bridge = kuro::makeViseGameBridge(&host, fakeTarget);
    // Must NOT have probed during construction!
    CHECK(!bridge->isProbed());
    CHECK(state.resolveCalls == 0);

    // While natives capability is false: ensureProbed fails closed, readStory returns false/unknown.
    CHECK(!bridge->ensureProbed());
    CHECK(!bridge->isProbed());
    kuro::StoryState story{};
    CHECK(!bridge->readStory(story));
    CHECK(!story.known);

    // Flip natives capability true on live script tick: lazy probe succeeds once!
    state.nativesActive = true;
    CHECK(bridge->ensureProbed());
    CHECK(bridge->isProbed());
    const int callsAfterFirstProbe = state.resolveCalls;
    CHECK(callsAfterFirstProbe > 0);
    CHECK(bridge->ensureProbed());
    CHECK(state.resolveCalls == callsAfterFirstProbe); // one-shot probe

    // Cutscene native succeeds -> known=true, cutscene=false
    state.cutsceneFailInvoke = false;
    state.cutsceneValue = false;
    CHECK(bridge->readStory(story));
    CHECK(story.known && !story.mission && !story.cutscene);

    // Cutscene native succeeds with true -> known=true, cutscene=true
    state.cutsceneValue = true;
    CHECK(bridge->readStory(story));
    CHECK(story.known && story.cutscene);

    // Cutscene native invocation error -> MUST return false / known=false IMMEDIATELY!
    state.cutsceneFailInvoke = true;
    CHECK(!bridge->readStory(story));
    CHECK(!story.known);

    g_fakeVise = nullptr;
}

// 5. Split target identity: core tier vs CameraFix detour tier
void testSplitTargetIdentity() {
    mm::PeIdentity goodPe{};
    goodPe.valid = true;
    goodPe.machine = 0x8664u;
    goodPe.coffStamp = mm::kExpectedCoffStamp;
    goodPe.sizeOfImage = mm::kExpectedPeImageSize;

    // PE mismatch fails both tiers
    mm::PeIdentity badPe = goodPe;
    badPe.coffStamp = 0x12345678u;
    auto m0 = mm::evaluateSplitTargetIdentity(badPe, 0x140000000ull, 8u, 5u);
    CHECK(!m0.coreMatched && !m0.cameraDetourMatched);

    // Core tier mismatch (7/8) fails both tiers
    auto m1 = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 7u, 5u);
    CHECK(!m1.coreMatched && !m1.cameraDetourMatched);

    // Core tier 8/8, CameraFix tier 4/5 -> core stays active, CameraFix ONLY disabled!
    auto m2 = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 4u);
    CHECK(m2.coreMatched && m2.matched);
    CHECK(!m2.cameraDetourMatched);
    CHECK(m2.va(mm::kRvaMissionFlagByte) == 0x140000000ull + mm::kRvaMissionFlagByte);
    CHECK(m2.cameraVa(mm::kRvaVehicleCamSetter) == 0u);

    // All 13 anchors (8 core + 5 camera) -> both tiers matched!
    auto m3 = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 5u);
    CHECK(m3.coreMatched && m3.cameraDetourMatched);
    CHECK(m3.cameraVa(mm::kRvaVehicleCamSetter) == 0x140000000ull + mm::kRvaVehicleCamSetter);
}

// 6. Legacy slot coexistence (order-independent) + first-tick module checks
static bool g_fakePcDllPresent = false;
static bool g_fakeCfDllPresent = false;

static bool fakeModuleCheck(const wchar_t* name) {
    if (wcscmp(name, L"PlayerControl.asi") == 0) return g_fakePcDllPresent;
    if (wcscmp(name, L"CameraFix.asi") == 0) return g_fakeCfDllPresent;
    return false;
}

void testLegacyCoexistence() {
    const std::wstring scope1 = L"TEST_KURO_COEX_1_" + std::to_wstring(GetCurrentProcessId());
    const std::wstring scope2 = L"TEST_KURO_COEX_2_" + std::to_wstring(GetCurrentProcessId());
    const std::wstring scope3 = L"TEST_KURO_COEX_3_" + std::to_wstring(GetCurrentProcessId());

    // Order A: Standalone legacy slots claimed FIRST -> Kuro owns Kuro slot, PC2 & CF disabled!
    g_fakePcDllPresent = false;
    g_fakeCfDllPresent = false;
    {
        pc2::LoaderGuard standalonePc;
        cf::LoaderGuard standaloneCf;
        CHECK(standalonePc.tryClaim(0x1111ull, scope1));
        CHECK(standaloneCf.tryClaim(0x2222ull, scope1));

        kuro::CoexistenceGuard kuroCoex;
        CHECK(kuroCoex.claimAtInit(0x3333ull, scope1, &fakeModuleCheck));
        CHECK(kuroCoex.isKuroOwner());
        CHECK(!kuroCoex.playerControlEligible());
        CHECK(kuroCoex.playerControlStandaloneConflict());
        CHECK(!kuroCoex.cameraFixEligible());
        CHECK(kuroCoex.cameraFixStandaloneConflict());

        // Duplicate Kuro copy stands down
        kuro::CoexistenceGuard secondKuro;
        CHECK(!secondKuro.claimAtInit(0x4444ull, scope1, &fakeModuleCheck));
    }

    // Order B: Kuro claims FIRST -> standalone legacy claims FAIL!
    {
        kuro::CoexistenceGuard kuroCoex;
        CHECK(kuroCoex.claimAtInit(0x5555ull, scope2, &fakeModuleCheck));
        CHECK(kuroCoex.playerControlEligible());
        CHECK(kuroCoex.cameraFixEligible());

        pc2::LoaderGuard latePc;
        cf::LoaderGuard lateCf;
        CHECK(!latePc.tryClaim(0x6666ull, scope2));
        CHECK(!lateCf.tryClaim(0x7777ull, scope2));

        // First-tick module check detects late-loaded standalone ASIs, disables integrated copies,
        // and releases Kuro's legacy slot claims so the standalone copies can take ownership.
        g_fakePcDllPresent = true;
        g_fakeCfDllPresent = true;
        kuroCoex.checkFirstTickModules(&fakeModuleCheck);
        CHECK(!kuroCoex.playerControlEligible());
        CHECK(!kuroCoex.cameraFixEligible());
        CHECK(kuroCoex.playerControlStandaloneConflict());
        CHECK(kuroCoex.cameraFixStandaloneConflict());
        CHECK(latePc.tryClaim(0x6666ull, scope2));
        CHECK(lateCf.tryClaim(0x7777ull, scope2));
    }

    // Order C: PlayerControl.asi already present at init -> PC2 disabled, CF still eligible
    g_fakePcDllPresent = true;
    g_fakeCfDllPresent = false;
    {
        kuro::CoexistenceGuard kuroCoex;
        CHECK(kuroCoex.claimAtInit(0x8888ull, scope3, &fakeModuleCheck));
        CHECK(!kuroCoex.playerControlEligible());
        CHECK(kuroCoex.cameraFixEligible());
    }
    g_fakePcDllPresent = false;
    g_fakeCfDllPresent = false;
}

// 7. Unified INI compatibility & malformed reload fail-closed
void testUnifiedConfig() {
    // v0.1.0 backward-compatible root hotkey=F6; PlayerControl now defaults ON
    kuro::KuroConfig cfg{};
    std::string err;
    CHECK(kuro::parseUnifiedConfigText("hotkey=F6\n", cfg, &err));
    CHECK(cfg.hotkey == VK_F6);
    CHECK(cfg.playerControlEnabled);
    CHECK(!cfg.cameraFix.enabled);

    // Full unified INI with General, PlayerControl, CameraFix + tuned keys
    const std::string fullIni = R"(
hotkey = F5
[General]
hotkey = F8
storyLock = false
[PlayerControl]
enabled = true
activate = MMB
up = R
down = E
fast = SHIFT
turbo = CTRL
spin = SPACE
requestClass = switch
releaseMode = blend_after_settle
baseForce = 33.5
fastScale = 4.0
turboScale = 12.0
vehicleEnabled = false
vehicleBaseForce = 55.0
vehicleSpinScale = 0.6
hud = F10
reload = F9
[CameraFix]
enabled = true
suppressVehicleCam = false
exitActiveCinematics = true
diagnostics = false
exitRetryMs = 500
maxExitAttempts = 4
observeHeadshotRegister = false
scope = always
hotkey = F7
)";
    CHECK(kuro::parseUnifiedConfigText(fullIni, cfg, &err));
    CHECK(cfg.hotkey == VK_F8);
    CHECK(cfg.playerControlEnabled == true);
    CHECK(cfg.playerControl.keyActivate == 0x04);
    CHECK(cfg.playerControl.keyUp == 'R');
    CHECK(cfg.playerControl.keyDown == 'E');
    CHECK(cfg.playerControl.requestClass == pc2::RagdollClass::Switch);
    CHECK(cfg.playerControl.releaseMode == pc2::ReleaseMode::BlendAfterSettle);
    CHECK(std::fabs(cfg.playerControl.footBaseForce - 33.5f) < 1e-3f);
    CHECK(cfg.playerControl.vehicleEnabled == false);
    CHECK(std::fabs(cfg.playerControl.vehicleBaseForce - 55.0f) < 1e-3f);
    // Retired keys stay disabled
    CHECK(cfg.playerControl.hudEnabled == false);
    CHECK(cfg.playerControl.keyHud == 0);
    CHECK(cfg.playerControl.keyReload == 0);
    CHECK(cfg.cameraFix.enabled == true);
    CHECK(cfg.cameraFix.suppressVehicleCam == false);
    CHECK(cfg.cameraFix.exitRetryMs == 500u);
    CHECK(cfg.cameraFix.maxExitAttempts == 4u);
    CHECK(cfg.cameraFix.observeHeadshotRegister == false);
    CHECK(cfg.cameraFix.hotkeyVk == 0);
    CHECK(cfg.cameraFix.scope == cf::Scope::FreeRoam); // retired scope ignored

    // Malformed reload MUST fail closed and NEVER silently enable features or mutate existing cfg!
    kuro::KuroConfig safeBaseline{};
    safeBaseline.playerControlEnabled = false;
    safeBaseline.hotkey = VK_F6;
    safeBaseline.playerControl.footBaseForce = 42.0f;
    CHECK(!safeBaseline.playerControlEnabled && !safeBaseline.cameraFix.enabled);
    CHECK(!kuro::parseUnifiedConfigText("[PlayerControl\nenabled = true\n", safeBaseline, &err));
    CHECK(!safeBaseline.playerControlEnabled && !safeBaseline.cameraFix.enabled);
    CHECK(!kuro::parseUnifiedConfigText("[PlayerControl]\nenabled = true\ngarbage_line_without_equals\n", safeBaseline, &err));
    CHECK(!safeBaseline.playerControlEnabled && !safeBaseline.cameraFix.enabled);
    CHECK(!kuro::parseUnifiedConfigText("[CameraFix]\nenabled = not_a_bool\n", safeBaseline, &err));
    CHECK(!safeBaseline.cameraFix.enabled);
    CHECK(!kuro::parseUnifiedConfigText("[PlayerControl]\nenabled = true\nbaseForce = NaN\n", safeBaseline, &err));
    CHECK(!safeBaseline.playerControlEnabled);

    // Unknown sections and typo keys MUST fail closed (never silently reset to defaults or enable features!)
    CHECK(!kuro::parseUnifiedConfigText("[PlayerControll]\nenabled = true\n", safeBaseline, &err));
    CHECK(!kuro::parseUnifiedConfigText("[UnknownSection]\nfoo = bar\n", safeBaseline, &err));
    CHECK(!kuro::parseUnifiedConfigText("hotky = F8\n", safeBaseline, &err));
    CHECK(!kuro::parseUnifiedConfigText("[General]\nhotky = F8\n", safeBaseline, &err));
    CHECK(!kuro::parseUnifiedConfigText("[PlayerControl]\nenabled = true\nbaseForc = 30.0\n", safeBaseline, &err));
    CHECK(!kuro::parseUnifiedConfigText("[PlayerControl]\nenabledd = true\n", safeBaseline, &err));
    CHECK(!kuro::parseUnifiedConfigText("[PlayerControl]\nvehicleUnkn = 1\n", safeBaseline, &err));
    CHECK(!kuro::parseUnifiedConfigText("[CameraFix]\nenabled = true\nsuppressVehCam = false\n", safeBaseline, &err));
    CHECK(!kuro::parseUnifiedConfigText("[Keys]\nactivat = MOUSE3\n", safeBaseline, &err));
    CHECK(!kuro::parseUnifiedConfigText("[Ragdoll]\nsettleSped = 0.5\n", safeBaseline, &err));
    CHECK(!kuro::parseUnifiedConfigText("[OnFootForce]\nbaseForc = 20.0\n", safeBaseline, &err));
    CHECK(!kuro::parseUnifiedConfigText("[Vehicle]\nspinScal = 0.5\n", safeBaseline, &err));
    CHECK(!kuro::parseUnifiedConfigText("[Hud]\nshowFps = true\n", safeBaseline, &err));
    CHECK(safeBaseline.hotkey == VK_F6 && std::fabs(safeBaseline.playerControl.footBaseForce - 42.0f) < 1e-3f);
    CHECK(!safeBaseline.playerControlEnabled && !safeBaseline.cameraFix.enabled);

    // Integer & float overflow checks MUST fail closed before clamping!
    CHECK(!kuro::parseUnifiedConfigText("[CameraFix]\nexitRetryMs = 99999999999999999999999\n", safeBaseline, &err));
    CHECK(!kuro::parseUnifiedConfigText("[PlayerControl]\nsettleHoldMs = 4294967296\n", safeBaseline, &err));
    CHECK(!kuro::parseUnifiedConfigText("[PlayerControl]\nforceType = 99999999999999999999\n", safeBaseline, &err));
    CHECK(!kuro::parseUnifiedConfigText("[PlayerControl]\nforceType = -99999999999999999999\n", safeBaseline, &err));
    CHECK(!kuro::parseUnifiedConfigText("[PlayerControl]\nbaseForce = 1e309\n", safeBaseline, &err));
    CHECK(safeBaseline.hotkey == VK_F6 && std::fabs(safeBaseline.playerControl.footBaseForce - 42.0f) < 1e-3f);

    // Documented legacy pasted PlayerControl sections MUST still parse cleanly!
    const std::string legacyPasted = R"(
[General]
hotkey = F7
[Keys]
activate = MOUSE3
hud = F10
reload = F9
[Ragdoll]
requestClass = fallback
releaseMode = natural
[OnFootForce]
baseForce = 25.0
[Vehicle]
enabled = true
spinScale = 0.5
[Hud]
enabled = true
notifications = false
verboseLog = false
)";
    kuro::KuroConfig legacyCfg{};
    CHECK(kuro::parseUnifiedConfigText(legacyPasted, legacyCfg, &err));
    CHECK(std::fabs(legacyCfg.playerControl.footBaseForce - 25.0f) < 1e-3f);
    CHECK(std::fabs(legacyCfg.playerControl.vehicleSpinScale - 0.5f) < 1e-3f);
    CHECK(legacyCfg.playerControl.hudEnabled == false && legacyCfg.playerControl.keyHud == 0 && legacyCfg.playerControl.keyReload == 0);
    CHECK(!legacyCfg.playerControl.notifications && !legacyCfg.playerControl.verboseLog);
}

void testReloadMergePreservesLiveToggles() {
    kuro::KuroConfig disk{};
    disk.playerControlEnabled = false;
    disk.playerControl.vehicleEnabled = true;
    disk.cameraFix.enabled = false;
    disk.cameraFix.suppressVehicleCam = true;
    disk.cameraFix.exitActiveCinematics = true;
    disk.cameraFix.diagnostics = true;

    kuro::KuroConfig reloaded = disk;
    reloaded.playerControl.vehicleForceType = 1;
    reloaded.playerControl.vehicleBaseForce = 1.25f;
    reloaded.playerControl.vehicleVertForce = 2.0f;

    kuro::KuroConfig live = disk;
    live.playerControlEnabled = true;
    live.playerControl.vehicleEnabled = false;
    live.playerControl.releaseMode = pc2::ReleaseMode::BlendAfterSettle;
    live.cameraFix.enabled = true;
    live.cameraFix.suppressVehicleCam = false;
    live.cameraFix.exitActiveCinematics = false;
    live.cameraFix.diagnostics = false;

    const auto merged = kuro::mergeUnifiedConfigReload(disk, reloaded, live);
    CHECK(merged.playerControlEnabled);
    CHECK(!merged.playerControl.vehicleEnabled);
    CHECK(merged.playerControl.releaseMode == pc2::ReleaseMode::BlendAfterSettle);
    CHECK(merged.playerControl.vehicleForceType == 1);
    CHECK(std::fabs(merged.playerControl.vehicleBaseForce - 1.25f) < 1e-3f);
    CHECK(std::fabs(merged.playerControl.vehicleVertForce - 2.0f) < 1e-3f);
    CHECK(merged.cameraFix.enabled);
    CHECK(!merged.cameraFix.suppressVehicleCam);
    CHECK(!merged.cameraFix.exitActiveCinematics);
    CHECK(!merged.cameraFix.diagnostics);

    kuro::KuroConfig diskChanged = reloaded;
    diskChanged.playerControlEnabled = true;
    diskChanged.playerControl.vehicleEnabled = false;
    diskChanged.playerControl.releaseMode = pc2::ReleaseMode::BlendAfterSettle;
    diskChanged.cameraFix.enabled = true;
    diskChanged.cameraFix.suppressVehicleCam = false;
    diskChanged.cameraFix.exitActiveCinematics = false;
    diskChanged.cameraFix.diagnostics = false;
    const kuro::KuroConfig diskWinsLive = disk;
    const auto diskWins = kuro::mergeUnifiedConfigReload(disk, diskChanged, diskWinsLive);
    CHECK(diskWins.playerControlEnabled && !diskWins.playerControl.vehicleEnabled);
    CHECK(diskWins.playerControl.releaseMode == pc2::ReleaseMode::BlendAfterSettle);
    CHECK(diskWins.cameraFix.enabled && !diskWins.cameraFix.suppressVehicleCam);
    CHECK(!diskWins.cameraFix.exitActiveCinematics && !diskWins.cameraFix.diagnostics);
}

// 10. Regression test: CameraFix MUST fail closed (Unavailable, forced OFF) when detour is absent even if natives exist!
void testCameraFixRequiresInstalledDetour() {
    CHECK(!kuro::isCameraFixAvailable(/*eligible=*/true, /*conflict=*/false, /*anchors=*/true, /*detour=*/false));
    CHECK(kuro::isCameraFixAvailable(/*eligible=*/true, /*conflict=*/false, /*anchors=*/true, /*detour=*/true));

    cf::Config enabledCfg{};
    enabledCfg.enabled = true;
    const auto view = kuro::buildCameraFixView(
        /*eligible=*/true,
        /*standaloneConflict=*/false,
        /*anchorsMatched=*/true,
        /*detourInstalled=*/false,
        /*hasCinematicNatives=*/true,
        enabledCfg,
        /*storyLock=*/true,
        /*storyBlocked=*/false,
        "",
        "Failed closed",
        "near-relay atomic <=8-byte patch unavailable");
    CHECK(!view.available);
    CHECK(!view.enabled);
    CHECK(view.status == "Unavailable");
    CHECK(view.statusKind == kuro::CameraStatusKind::Unavailable);
    CHECK(view.detail.find("near-relay atomic <=8-byte patch unavailable") != std::string::npos);

    // Service toggle must also refuse when natives are present but detour is absent!
    FakeBridge bridge;
    FakeSubmodules subs;
    subs.cfDetour = false;
    subs.cfNatives = true;
    subs.cfCfg.enabled = false;
    kuro::FeatureService service(bridge, &subs);
    kuro::MenuModel model;
    service.apply({kuro::ActionType::ToggleCameraFix, 0, -1, 0, 0.0f}, model);
    CHECK(!subs.cfCfg.enabled);
    const auto snap = service.snapshot();
    CHECK(!snap.cameraFix.available);
    CHECK(snap.cameraFix.status == "Unavailable");
}

// 8. Overlay flicker-free snapshot/invalidation policy & top-left geometry
void testOverlayPolicyAndTopLeftGeometry() {
    using namespace kuro;

    // Top-left placement: gameRc.left + 16, gameRc.top + 16, clamped onscreen (NEVER centered!)
    const OverlayRect monitor{0, 0, 1920, 1080};
    const OverlayPoint pFull = computeOverlayPosition({0, 0, 1920, 1080}, monitor, 940, 560, 16);
    CHECK(pFull.x == 16 && pFull.y == 16);

    const OverlayPoint pWin = computeOverlayPosition({200, 100, 1480, 820}, monitor, 940, 560, 16);
    CHECK(pWin.x == 216 && pWin.y == 116);

    // Clamped onscreen when game window is partially off-left/top
    const OverlayPoint pOffLeft = computeOverlayPosition({-300, -50, 980, 670}, monitor, 940, 560, 16);
    CHECK(pOffLeft.x == 0 && pOffLeft.y == 0);

    // Clamped onscreen when game window is near bottom-right edge
    const OverlayPoint pOffRight = computeOverlayPosition({1500, 800, 2780, 1520}, monitor, 940, 560, 16);
    CHECK(pOffRight.x == 1920 - 940 && pOffRight.y == 1080 - 560);

    // Multi-monitor negative coordinates
    const OverlayRect leftMon{-1920, 0, 0, 1080};
    const OverlayPoint pLeftMon = computeOverlayPosition({-1920, 0, 0, 1080}, leftMon, 940, 560, 16);
    CHECK(pLeftMon.x == -1904 && pLeftMon.y == 16);

    // Snapshot tracker: identical snapshot does NOT advance generation
    OverlaySnapshotTracker tracker;
    OverlaySnapshot snap;
    snap.open = true;
    snap.page = Page::Home;
    snap.hotkeyLabel = "F6";
    snap.status = "Story Lock: ON (free roam)";
    CHECK(tracker.submit(snap) == true);
    const uint64_t g1 = tracker.generation();
    CHECK(tracker.submit(snap) == false);
    CHECK(tracker.generation() == g1);
    snap.selected = 1;
    CHECK(tracker.submit(snap) == true);
    const uint64_t g2 = tracker.generation();
    CHECK(g2 == g1 + 1u);

    // Invalidation policy: zero repaints on idle timer ticks!
    OverlaySyncState sync{};
    auto d1 = evaluateOverlaySync(sync, true, g1, 16, 16, 940, 560);
    CHECK(d1.shouldShow && d1.shouldMove && d1.shouldInvalidate);

    // Idle timer tick (same gen, same rect): ZERO move, ZERO invalidate!
    auto dIdle = evaluateOverlaySync(sync, true, g1, 16, 16, 940, 560);
    CHECK(!dIdle.shouldShow && !dIdle.shouldHide && !dIdle.shouldMove && !dIdle.shouldInvalidate);

    // Snapshot generation changes: invalidate ONLY, no redundant SetWindowPos move!
    auto dGen = evaluateOverlaySync(sync, true, g2, 16, 16, 940, 560);
    CHECK(!dGen.shouldShow && !dGen.shouldMove && dGen.shouldInvalidate);

    // Game window moved: move + invalidate
    auto dMove = evaluateOverlaySync(sync, true, g2, 116, 66, 940, 560);
    CHECK(!dMove.shouldShow && dMove.shouldMove && dMove.shouldInvalidate);

    // Closed / focus lost: hide, no invalidate
    auto dHide = evaluateOverlaySync(sync, false, g2, 116, 66, 940, 560);
    CHECK(dHide.shouldHide && !dHide.shouldInvalidate);
    auto dStayHidden = evaluateOverlaySync(sync, false, g2, 116, 66, 940, 560);
    CHECK(!dStayHidden.shouldHide && !dStayHidden.shouldInvalidate);
}

// 9. CameraFix live-tick near-relay-only policy (no non-atomic fallback)
void testNearRelayOnlyDetourPolicy() {
    std::array<uint8_t, 38> dummyCode = cf::kBytesVehicleSetter;
    cf::X64Detour detour;
    std::atomic<void*> tramp{nullptr};
    std::string err;

    // nearRelayOnly=true with forceAbsFallback=true MUST fail closed!
    CHECK(!detour.install(dummyCode.data(),
                          reinterpret_cast<void*>(&testNearRelayOnlyDetourPolicy),
                          cf::kBytesVehicleSetter,
                          cf::kVehicleSetterNearPatchLen,
                          cf::kVehicleSetterAbsPatchLen,
                          &tramp,
                          &err,
                          /*forceAbsFallback=*/true,
                          /*nearRelayOnly=*/true));
    CHECK(!detour.installed());

    // nearRelayOnly=true with unaligned target pointer MUST fail closed!
    alignas(16) std::array<uint8_t, 48> unalignedBuf{};
    std::memcpy(unalignedBuf.data() + 1u, cf::kBytesVehicleSetter.data(), cf::kBytesVehicleSetter.size());
    CHECK(!detour.install(unalignedBuf.data() + 1u,
                          reinterpret_cast<void*>(&testNearRelayOnlyDetourPolicy),
                          cf::kBytesVehicleSetter,
                          cf::kVehicleSetterNearPatchLen,
                          cf::kVehicleSetterAbsPatchLen,
                          &tramp,
                          &err,
                          /*forceAbsFallback=*/false,
                          /*nearRelayOnly=*/true));
    CHECK(!detour.installed());
}

// 11. Regression test: PlayerControlHost vehicle priority state across Mouse3 hold/release, enter/exit, menu open, disable.
void testPlayerControlVehiclePrioritySemantics() {
    pc2::test::FakeGameApi api;
    pc2::Config cfg{};
    kuro::PlayerControlHost host(cfg, /*initialEnabled=*/false);

    // Disabled by default -> never armed or active.
    {
        const auto p = host.computeVehiclePriority(/*menuOpen=*/false, /*eligible=*/true, /*liveNatives=*/true, 1000u);
        CHECK(!p.vehicleArmed && !p.vehicleActive && !p.inVehicle && p.activateVk == 0);
    }

    // Enable PlayerControl on foot -> armed=true, inVehicle=false, active=false.
    host.setEnabled(true);
    pc2::InputState idle{};
    host.tick(api, idle, /*menuOpen=*/false, /*eligible=*/true, /*liveNatives=*/true, 1050u);
    {
        const auto p = host.computeVehiclePriority(false, true, true, 1050u);
        CHECK(p.vehicleArmed && !p.vehicleActive && !p.inVehicle && p.activateVk == 0x04);
    }

    // Enter vehicle without holding Mouse3 -> armed=true, inVehicle=true, active=false (normal ctx driving).
    api.pedInVehicle = true;
    host.tick(api, idle, false, true, true, 1100u);
    {
        const auto p = host.computeVehiclePriority(false, true, true, 1100u);
        CHECK(p.vehicleArmed && !p.vehicleActive && p.inVehicle && p.activateVk == 0x04);
    }

    // Hold Mouse3 + W in vehicle -> vehicleActive=true (Kuro owns priority).
    pc2::InputState held{};
    held.activateHeld = true;
    held.forwardHeld  = true;
    host.tick(api, held, false, true, true, 1150u);
    {
        const auto p = host.computeVehiclePriority(false, true, true, 1150u);
        CHECK(p.vehicleArmed && p.vehicleActive && p.inVehicle && p.activateVk == 0x04);
    }

    // Menu opens while Mouse3 is still held -> priority clears immediately and vehicle releases cleanly.
    host.tick(api, held, /*menuOpen=*/true, true, true, 1200u);
    CHECK(!host.controller().vehicle().isActive());
    {
        const auto p = host.computeVehiclePriority(/*menuOpen=*/true, true, true, 1200u);
        CHECK(!p.vehicleArmed && !p.vehicleActive && !p.inVehicle && p.activateVk == 0);
    }

    // Close menu with Mouse3 held -> Kuro regains priority immediately.
    host.tick(api, held, /*menuOpen=*/false, true, true, 1250u);
    {
        const auto p = host.computeVehiclePriority(false, true, true, 1250u);
        CHECK(p.vehicleArmed && p.vehicleActive && p.inVehicle);
    }

    // Release Mouse3 -> vehicleActive=false while staying inVehicle=true (normal ctx driving resumes).
    host.tick(api, idle, false, true, true, 1300u);
    {
        const auto p = host.computeVehiclePriority(false, true, true, 1300u);
        CHECK(p.vehicleArmed && !p.vehicleActive && p.inVehicle);
    }

    // Exit vehicle while Mouse3 held -> inVehicle=false, vehicleActive=false (on-foot ragdoll only, no vehicle hold).
    api.pedInVehicle = false;
    host.tick(api, held, false, true, true, 1350u);
    {
        const auto p = host.computeVehiclePriority(false, true, true, 1350u);
        CHECK(p.vehicleArmed && !p.vehicleActive && !p.inVehicle);
    }

    // Disable vehicleEnabled -> armed=false even when re-entering vehicle.
    api.pedInVehicle = true;
    pc2::Config noVeh = host.config();
    noVeh.vehicleEnabled = false;
    host.setConfig(noVeh);
    host.tick(api, held, false, true, true, 1400u);
    {
        const auto p = host.computeVehiclePriority(false, true, true, 1400u);
        CHECK(!p.vehicleArmed && !p.vehicleActive && !p.inVehicle && p.activateVk == 0);
    }

    // Standalone conflict or missing live natives -> armed=false.
    noVeh.vehicleEnabled = true;
    host.setConfig(noVeh);
    CHECK(!host.computeVehiclePriority(false, /*eligible=*/false, true, 1450u).vehicleArmed);
    CHECK(!host.computeVehiclePriority(false, true, /*liveNatives=*/false, 1450u).vehicleArmed);
}

} // namespace

int main() {
    testModel();
    testServiceAndRevisedStoryLockScope();
    testPlayerControlMenuGatingAndSafeToggle();
    testLazyProbeAndCutsceneFailClosed();
    testSplitTargetIdentity();
    testLegacyCoexistence();
    testUnifiedConfig();
    testReloadMergePreservesLiveToggles();
    testOverlayPolicyAndTopLeftGeometry();
    testNearRelayOnlyDetourPolicy();
    testCameraFixRequiresInstalledDetour();
    testPlayerControlVehiclePrioritySemantics();
    std::cout << checks << " checks, " << failures << " failures\n";
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
