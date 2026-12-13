#include "camera_diag.h"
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
#include "unlocks.h"
#include "vehicle_diag.h"
#include "vehicle_reg.h"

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
    bool hotwireAvail = true;
    bool inVehicle = true;
    int hotwireCalls = 0;
    std::string lastHint;

    bool ensureProbed() override { return probed; }
    bool isProbed() const override { return probed; }
    bool hotwireAvailable() const override { return probed && hotwireAvail; }
    bool bypassVehicleHotwire(bool& inVehicleOut) override {
        ++hotwireCalls;
        inVehicleOut = inVehicle;
        return probed && hotwireAvail && inVehicle;
    }
    void showHint(const std::string& msg) override { lastHint = msg; }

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
            if (!setProfile) {
                chars[index].condition = 0;
                chars[index].profile = kuro::MenuModel::profileFromScore(score);
            }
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
    bool pcToggleActivate = false;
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
    int unlockBankCalls = 0;
    int unlockWorkshopCalls = 0;
    int pollToggleCalls = 0;
    int dumpSnapshotCalls = 0;
    int dumpCamCalls = 0;
    int camTraceToggleCalls = 0;
    int camAutoGrabToggleCalls = 0;
    bool devMode = false;
    bool camDiagReady = true;
    bool camTraceRecording = false;
    bool camAutoGrab = true;
    bool camRollingArmed = true;
    bool unlockEngineReady = true;
    bool unlockTableLoaded = true;
    bool bankInventoryLoaded = true;
    bool bankReady = false;
    bool pollRecording = false;
    uint32_t workshopsConfigured = 9u;
    uint32_t workshopsUnlocked = 0u;

    kuro::PlayerControlView queryPlayerControlView() override {
        kuro::PlayerControlHost host({}, pcEnabled);
        pc2::Config c = host.config();
        c.vehicleEnabled = pcVehicle;
        c.activateMode = pcToggleActivate ? pc2::ActivateMode::Toggle : pc2::ActivateMode::Hold;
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

    bool togglePlayerControlActivateMode(std::string& feedbackOut) override {
        pcToggleActivate = !pcToggleActivate;
        feedbackOut = pcToggleActivate ? "Toggle" : "Hold";
        return true;
    }

    bool togglePlayerControlReleaseMode(std::string& feedbackOut) override {
        pcBlend = !pcBlend;
        feedbackOut = pcBlend ? "Blend" : "Natural";
        return true;
    }

    kuro::CameraFixView queryCameraFixView(bool storyLock, bool storyBlocked) override {
        kuro::CameraFixView v = kuro::buildCameraFixView(
            cfEligible, cfConflict, cfAnchors, cfDetour, cfNatives,
            cfCfg, storyLock, storyBlocked, "", "Near-Relay (7B atomic)");
        v.cameraDiagReady         = camDiagReady;
        v.cameraTraceRecording    = camTraceRecording;
        v.cameraAutoGrab          = camAutoGrab;
        v.cameraRollingArmed      = devMode && camRollingArmed;
        v.cameraTraceRemainingSec = camTraceRecording ? 11u : 0u;
        v.cameraDumpKeyLabel      = "O";
        return v;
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

    kuro::ToolsUnlocksView queryToolsUnlocksView(bool hotwireAvail) override {
        kuro::ToolsUnlocksView v{};
        v.hotwireAvailable    = hotwireAvail;
        v.hotwireKeyLabel     = "L";
        v.unlockEngineReady   = unlockEngineReady;
        v.unlockTableLoaded   = unlockTableLoaded;
        v.workshopsConfigured = workshopsConfigured;
        v.workshopsUnlocked   = workshopsUnlocked;
        v.bankInventoryLoaded = bankInventoryLoaded;
        v.bankReady           = bankReady;
        v.bankBalance         = bankReady ? 1 : 0;
        v.pollRecording       = pollRecording;
        v.pollRemainingSec    = pollRecording ? 12u : 0u;
        v.vehicleRegReady     = vehicleRegReady;
        v.vehicleRegBusy      = vehicleRegBusy;
        v.unlockEngineDetail  = unlockEngineReady ? "18/18 Unlock, BankTx & Poll anchors verified" : "Unavailable";
        return v;
    }

    bool unlockBankAccount(std::string& feedbackOut) override {
        ++unlockBankCalls;
        bankReady = true;
        feedbackOut = "Bank account unlocked";
        return true;
    }

    bool unlockWorkshops(std::string& feedbackOut) override {
        ++unlockWorkshopCalls;
        workshopsUnlocked = workshopsConfigured;
        feedbackOut = "Workshops unlocked";
        return true;
    }

    bool toggleUnlockPollRecord(std::string& feedbackOut) override {
        ++pollToggleCalls;
        pollRecording = !pollRecording;
        feedbackOut = pollRecording ? "Recording polls" : "Saved unlock polls";
        return true;
    }

    bool dumpUnlockSnapshot(std::string& feedbackOut) override {
        ++dumpSnapshotCalls;
        feedbackOut = "Saved snapshot";
        return true;
    }

    int dumpVehicleCalls = 0;
    bool dumpVehicleInfo(std::string& feedbackOut) override {
        ++dumpVehicleCalls;
        feedbackOut = "Saved KuroVehicleInfo_test.txt";
        return true;
    }

    bool vehicleRegReady = true;
    bool vehicleRegBusy = false;
    int registerVehCalls = 0;
    bool registerCurrentVehicle(std::string& feedbackOut) override {
        ++registerVehCalls;
        feedbackOut = "Car registered (Exp): item=0x207709B7";
        return true;
    }

    bool queryDevMode() const noexcept override { return devMode; }

    bool dumpCameraSnapshot(std::string& feedbackOut) override {
        ++dumpCamCalls;
        feedbackOut = "Saved camera state";
        return true;
    }

    bool toggleCameraTraceRecord(std::string& feedbackOut) override {
        ++camTraceToggleCalls;
        camTraceRecording = !camTraceRecording;
        feedbackOut = camTraceRecording ? "Recording camera trace" : "Saved camera trace";
        return true;
    }

    bool toggleCameraAutoGrab(std::string& feedbackOut) override {
        ++camAutoGrabToggleCalls;
        camAutoGrab = !camAutoGrab;
        feedbackOut = camAutoGrab ? "Camera Auto-Grab ON" : "Camera Auto-Grab OFF";
        return true;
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
    CHECK(model.rows.size() == 7);
    CHECK(model.rows[0].label == "Criminal Profile");
    CHECK(model.rows[1].label == "Focus");
    CHECK(model.rows[2].label == "PlayerControl");
    CHECK(model.rows[3].label == "No Forced Cam");
    CHECK(std::string(kuro::MenuModel::pageName(kuro::Page::CameraFix)) == "No Forced Cam");
    CHECK(model.rows[4].label == "Tools & Unlocks");
    CHECK(model.rows[5].label == "Story Lock");
    CHECK(model.rows[6].label == "Reload Config");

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
    model.selected = 4;
    action = model.handle({false, false, false, false, false, false, true});
    CHECK(action.type == kuro::ActionType::OpenPage && action.page == static_cast<int>(kuro::Page::ToolsUnlocks));
    model.selected = 6;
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
    auto m0 = mm::evaluateSplitTargetIdentity(badPe, 0x140000000ull, 8u, 6u);
    CHECK(!m0.coreMatched && !m0.cameraDetourMatched);

    // Core tier mismatch (7/8) fails both tiers
    auto m1 = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 7u, 6u);
    CHECK(!m1.coreMatched && !m1.cameraDetourMatched);

    // Core tier 8/8, CameraFix tier 5/6 -> core stays active, CameraFix ONLY disabled!
    auto m2 = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 5u);
    CHECK(m2.coreMatched && m2.matched);
    CHECK(!m2.cameraDetourMatched);
    CHECK(m2.va(mm::kRvaMissionFlagByte) == 0x140000000ull + mm::kRvaMissionFlagByte);
    CHECK(m2.cameraVa(mm::kRvaVehicleCamSetter) == 0u);
    CHECK(m2.cameraVa(mm::kRvaCamContextUpdate) == 0u);

    // All 14 anchors (8 core + 6 camera) -> both tiers matched!
    auto m3 = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u);
    CHECK(m3.coreMatched && m3.cameraDetourMatched);
    CHECK(m3.cameraVa(mm::kRvaVehicleCamSetter) == 0x140000000ull + mm::kRvaVehicleCamSetter);
    CHECK(m3.cameraVa(mm::kRvaCamContextUpdate) == 0x140000000ull + mm::kRvaCamContextUpdate);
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
        CHECK(kuroCoex.cameraFixReason().find("integrated No Forced Cam disabled") != std::string::npos);
        CHECK(kuroCoex.cameraFixReason().find("integrated CameraFix") == std::string::npos);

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
        CHECK(kuroCoex.cameraFixReason().find("integrated No Forced Cam disabled") != std::string::npos);
        CHECK(kuroCoex.cameraFixReason().find("integrated CameraFix") == std::string::npos);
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

    // Primary [NoForcedCam] section parses identically to legacy [CameraFix]
    {
        kuro::KuroConfig nfcCfg{};
        std::string nfcErr;
        CHECK(kuro::parseUnifiedConfigText(
            "[NoForcedCam]\nenabled = true\nsuppressVehicleCam = false\nsuppressCombatCam = false\n"
            "exitActiveCinematics = false\ndiagnostics = false\nexitRetryMs = 400\nmaxExitAttempts = 5\n",
            nfcCfg, &nfcErr));
        CHECK(nfcCfg.cameraFix.enabled == true);
        CHECK(nfcCfg.cameraFix.suppressVehicleCam == false);
        CHECK(nfcCfg.cameraFix.suppressCombatCam == false);
        CHECK(nfcCfg.cameraFix.exitActiveCinematics == false);
        CHECK(nfcCfg.cameraFix.diagnostics == false);
        CHECK(nfcCfg.cameraFix.exitRetryMs == 400u);
        CHECK(nfcCfg.cameraFix.maxExitAttempts == 5u);
    }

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

// 11. Vehicle hotwire bypass, [Unlocks] config, Story Lock gating, snapshot diff, and 3-tier anchors
void testHotwireAndUnlocks() {
    // Default config: hotwireKey = 'L', empty workshopIds, setVisible/markPersist ON
    kuro::KuroConfig cfg{};
    CHECK(cfg.hotwireKey == 'L');
    CHECK(cfg.unlocks.workshopIds.empty());
    CHECK(cfg.unlocks.setVisible && cfg.unlocks.markPersist);

    // Valid [General] hotwireKey + [Unlocks] section
    std::string err;
    const std::string ini = R"(
[General]
hotkey = F6
hotwireKey = K
[Unlocks]
workshopIds = 0x11223344, 0xAABBCCDD, 0x11223344
setVisible = false
markPersist = true
)";
    CHECK(kuro::parseUnifiedConfigText(ini, cfg, &err));
    CHECK(cfg.hotwireKey == 'K');
    CHECK(cfg.unlocks.workshopIds.size() == 2u); // deduplicated
    CHECK(cfg.unlocks.workshopIds[0] == 0x11223344u);
    CHECK(cfg.unlocks.workshopIds[1] == 0xAABBCCDDu);
    CHECK(!cfg.unlocks.setVisible && cfg.unlocks.markPersist);

    // hotwireKey = NONE disables hotkey cleanly
    CHECK(kuro::parseUnifiedConfigText("[General]\nhotwireKey = NONE\n[Unlocks]\nworkshopIds =\n", cfg, &err));
    CHECK(cfg.hotwireKey == 0);
    CHECK(cfg.unlocks.workshopIds.empty());

    // Malformed hotwireKey or workshopIds fail closed without mutating cfg
    cfg.hotwireKey = 'L';
    CHECK(!kuro::parseUnifiedConfigText("[General]\nhotwireKey = NOTAKEY\n", cfg, &err));
    CHECK(cfg.hotwireKey == 'L');
    CHECK(!kuro::parseUnifiedConfigText("[Unlocks]\nworkshopIds = 0x0\n", cfg, &err));
    CHECK(!kuro::parseUnifiedConfigText("[Unlocks]\nworkshopIds = not_hex\n", cfg, &err));
    CHECK(!kuro::parseUnifiedConfigText("[Unlocks]\nunknownKey = true\n", cfg, &err));

    // Story Lock gating: during mission with Story Lock ON,
    // - BypassVehicleHotwire STILL runs (independent usability fix)
    // - DumpUnlockSnapshot STILL runs (pure read-only)
    // - UnlockWorkshops is BLOCKED until free roam or Story Lock OFF
    FakeBridge bridge;
    bridge.story = {true, true, false}; // mission active
    FakeSubmodules subs;
    kuro::FeatureService service(bridge, &subs);
    kuro::MenuModel model;

    service.apply({kuro::ActionType::BypassVehicleHotwire, 0, -1, 0, 0.0f}, model);
    CHECK(bridge.hotwireCalls == 1);
    CHECK(model.feedback == "Vehicle unlocked & hotwire bypassed");
    CHECK(bridge.lastHint.empty()); // subtle overlay toast replaces giant game hint box

    bridge.inVehicle = false;
    service.apply({kuro::ActionType::BypassVehicleHotwire, 0, -1, 0, 0.0f}, model);
    CHECK(bridge.hotwireCalls == 2);
    CHECK(model.feedback == "Not in a vehicle");

    // DevMode OFF by default: diagnostic dump/poll actions fail closed
    service.apply({kuro::ActionType::DumpUnlockSnapshot, 0, -1, 0, 0.0f}, model);
    CHECK(subs.dumpSnapshotCalls == 0);
    CHECK(model.feedback.find("DevMode") != std::string::npos);

    service.apply({kuro::ActionType::ToggleUnlockPollRecord, 0, -1, 0, 0.0f}, model);
    CHECK(subs.pollToggleCalls == 0 && !subs.pollRecording);

    // Enable DevMode: read-only snapshot & poll observer run even during mission; bank & workshop writes stay Story-Lock blocked
    subs.devMode = true;
    service.apply({kuro::ActionType::DumpUnlockSnapshot, 0, -1, 0, 0.0f}, model);
    CHECK(subs.dumpSnapshotCalls == 1);

    service.apply({kuro::ActionType::ToggleUnlockPollRecord, 0, -1, 0, 0.0f}, model);
    CHECK(subs.pollToggleCalls == 1 && subs.pollRecording);

    service.apply({kuro::ActionType::UnlockBankAccount, 0, -1, 0, 0.0f}, model);
    CHECK(subs.unlockBankCalls == 0);
    CHECK(model.feedback.find("Story Lock blocked") != std::string::npos);

    service.apply({kuro::ActionType::UnlockWorkshops, 0, -1, 0, 0.0f}, model);
    CHECK(subs.unlockWorkshopCalls == 0);
    CHECK(model.feedback.find("Story Lock blocked") != std::string::npos);

    // Free roam allows UnlockBankAccount and UnlockWorkshops
    bridge.story = {true, false, false};
    service.apply({kuro::ActionType::UnlockBankAccount, 0, -1, 0, 0.0f}, model);
    CHECK(subs.unlockBankCalls == 1 && subs.bankReady);
    service.apply({kuro::ActionType::UnlockWorkshops, 0, -1, 0, 0.0f}, model);
    CHECK(subs.unlockWorkshopCalls == 1);
    CHECK(subs.workshopsUnlocked == 9u);

    // Tools & Unlocks menu page renders cleanly (9 rows when DevMode = true; 5 rows when DevMode = false)
    model.open = true;
    model.page = kuro::Page::ToolsUnlocks;
    const auto view = service.snapshot();
    model.rebuild(view);
    CHECK(model.rows.size() == 9u);
    CHECK(model.rows.size() <= static_cast<size_t>(kuro::kMaxRows));
    CHECK(model.rows[0].label == "Bypass Vehicle Hotwire");
    CHECK(model.rows[1].label == "Unlock Bank Account");
    CHECK(model.rows[1].value == "Active ($1)");
    CHECK(model.rows[2].label == "Unlock Workshops");
    CHECK(model.rows[2].value == "9 / 9 unlocked");
    CHECK(model.rows[3].label == "Record Unlock Polls");
    CHECK(model.rows[3].value == "Recording (12s)");
    CHECK(model.rows[4].label == "Dump Unlock Snapshot");
    CHECK(model.rows[5].label == "Dump Vehicle Info");
    CHECK(model.rows[5].value == "Write .txt");
    CHECK(model.rows[5].detail.find(kuro::kDevModeWarning) != std::string::npos);
    CHECK(model.rows[6].label == "Register Current Car (Exp)");
    CHECK(model.rows[6].value == "Write Slot 0");
    CHECK(model.rows[6].enabled);
    CHECK(model.rows[6].detail.find(kuro::kDevModeWarning) != std::string::npos);

    service.apply({kuro::ActionType::DumpVehicleInfo, 0, -1, 0, 0.0f}, model);
    CHECK(subs.dumpVehicleCalls == 1);
    CHECK(model.feedback.find("KuroVehicleInfo") != std::string::npos);

    subs.devMode = false;
    model.rebuild(service.snapshot());
    CHECK(model.rows.size() == 5u);
    CHECK(model.rows[3].label == "Unlock Engine");
    CHECK(model.rows[4].label == "Reload Config");
    service.apply({kuro::ActionType::DumpVehicleInfo, 0, -1, 0, 0.0f}, model);
    CHECK(subs.dumpVehicleCalls == 1);
    CHECK(model.feedback.find("DevMode") != std::string::npos);

    // VISE v0.4.0 shadow-copy hot-reload (.vise-hot) directory resolution
    CHECK(kuro::resolvePluginDirectory(L"C:\\Game\\plugins\\.vise-hot") == L"C:\\Game\\plugins");
    CHECK(kuro::resolvePluginDirectory(L"C:\\Game\\plugins\\.VISE-HOT\\") == L"C:\\Game\\plugins");
    CHECK(kuro::resolvePluginDirectory(L"C:\\Game\\plugins") == L"C:\\Game\\plugins");

    // Snapshot formatter & before/after diff helper
    const std::vector<kuro::UnlockSnapshotEntry> before = {
        {0x1000u, 0x80u},
        {0x2000u, 0x82u},
        {0x3000u, 0x80u},
    };
    const std::vector<kuro::UnlockSnapshotEntry> after = {
        {0x1000u, 0x86u}, // newly unlocked + visible
        {0x2000u, 0x82u}, // already unlocked
        {0x3000u, 0x80u}, // still locked
        {0x4000u, 0x82u}, // newly created + unlocked
    };
    const auto gained = kuro::diffNewlyUnlocked(before, after);
    CHECK(gained.size() == 2u);
    CHECK(gained[0].id == 0x1000u && gained[1].id == 0x4000u);
    const std::string formatted = kuro::formatUnlockSnapshot(after, 256u, 4u, 0x02u);
    CHECK(formatted.find("0x00001000 0x86 UVP--") != std::string::npos);
    CHECK(formatted.find("0x00003000 0x80 --P--") != std::string::npos);

    // 3-tier split target identity: Unlock/BankTx/Poll mismatch disables UnlockMgr ONLY while keeping core & CameraFix matched
    mm::PeIdentity goodPe{true, 0x8664u, mm::kExpectedCoffStamp, mm::kExpectedPeImageSize};
    const auto partialUnlock = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u, 17u);
    CHECK(partialUnlock.coreMatched && partialUnlock.cameraDetourMatched && !partialUnlock.unlockMatched);
    CHECK(partialUnlock.unlockVa(mm::kRvaUnlockMgrPtr) == 0u);
    const auto fullMatch = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u, 18u);
    CHECK(fullMatch.unlockMatched && fullMatch.unlockVa(mm::kRvaUnlockMgrPtr) == 0x14A922F90ull);

    // UnlockPollTable lock-free recording, overflow tracking, and report sorting (false_polls > 0 first)
    kuro::UnlockPollTable<16u> pollTab;
    pollTab.clear();
    pollTab.record(0xAAAAAAAAu, true);
    pollTab.record(0xBBBBBBBBu, false);
    pollTab.record(0xBBBBBBBBu, false);
    pollTab.record(0xCCCCCCCCu, false);
    pollTab.record(0xCCCCCCCCu, true);
    uint32_t pollOverflow = 99u;
    auto pollEntries = pollTab.snapshot(pollOverflow);
    CHECK(pollOverflow == 0u && pollEntries.size() == 3u);
    for (auto& pe : pollEntries) {
        if (pe.id == 0xBBBBBBBBu) { pe.hasMgrFlags = true; pe.mgrFlags = 0x84u; }
    }
    const std::string pollRep = kuro::formatUnlockPollReport(pollEntries, pollOverflow, 15000u);
    CHECK(pollRep.find("unique_ids=3 unique_returned_false=2") != std::string::npos);
    const auto posB = pollRep.find("0xBBBBBBBB false=2 true=0 mgr=0x84");
    const auto posC = pollRep.find("0xCCCCCCCC false=1 true=1 mgr=NONE");
    const auto posA = pollRep.find("0xAAAAAAAA false=0 true=1 mgr=NONE");
    CHECK(posB != std::string::npos && posC != std::string::npos && posA != std::string::npos);
    CHECK(posB < posC && posC < posA);

    // Verify 6-byte prologue of UNLOCK_IS_UNLOCKED (0x01500390) relocates cleanly for near-relay detour
    uint8_t relocOut[64]{};
    const cf::RelocateResult pollReloc = cf::relocateX64Prologue(
        mm::kBytesUnlockIsUnlocked.data(),
        mm::kUnlockIsUnlockedNearPatchLen,
        mm::kPreferredImageBase + mm::kRvaUnlockIsUnlocked,
        relocOut,
        sizeof(relocOut));
    CHECK(pollReloc.ok && pollReloc.outBytes == 6u && pollReloc.relocCount == 0u);

    // Per-tier 4-box BankSeedTracker retry planner: partial submission MUST retry rejected siblings without duplicating accepted txs
    kuro::BankSeedTracker bt{};
    {
        // Initial state: none of the 4 official checking boxes exist -> submit all 4 boxes, zero cash yet
        const auto p0 = kuro::planBankSeedActions({false, false, false, false}, {false, false, false, false}, bt);
        CHECK(p0.submitBox[0] && p0.submitBox[1] && p0.submitBox[2] && p0.submitBox[3]);
        CHECK(!p0.submitCash[0] && !p0.submitCash[1] && !p0.submitCash[2] && !p0.submitCash[3]);
    }
    // STANDARD (0) & SILVER (1) accepted, GOLD (2) & BLACK (3) rejected -> retry MUST submit ONLY GOLD & BLACK!
    bt.boxSubmitted[0] = true; bt.boxTxId[0] = 0x100u;
    bt.boxSubmitted[1] = true; bt.boxTxId[1] = 0x101u;
    {
        const auto p1 = kuro::planBankSeedActions({false, false, false, false}, {false, false, false, false}, bt);
        CHECK(!p1.submitBox[0] && !p1.submitBox[1] && p1.submitBox[2] && p1.submitBox[3]);
        CHECK(!p1.submitCash[0] && !p1.submitCash[1] && !p1.submitCash[2] && !p1.submitCash[3]);
    }
    // All 4 boxes accepted, STANDARD & SILVER materialize -> submit Cash for 0 & 1 only (2 & 3 not materialized yet)
    bt.boxSubmitted[2] = true; bt.boxTxId[2] = 0x102u;
    bt.boxSubmitted[3] = true; bt.boxTxId[3] = 0x103u;
    {
        const auto p2 = kuro::planBankSeedActions({true, true, false, false}, {false, false, false, false}, bt);
        CHECK(!p2.submitBox[0] && !p2.submitBox[1] && !p2.submitBox[2] && !p2.submitBox[3]);
        CHECK(p2.submitCash[0] && p2.submitCash[1] && !p2.submitCash[2] && !p2.submitCash[3]);
    }
    // Cash 0 accepted, Cash 1 rejected, GOLD & BLACK materialize -> retry MUST submit Cash 1, 2, 3 without duplicating Cash 0!
    bt.cashSubmitted[0] = true; bt.cashTxId[0] = 0x200u;
    {
        const auto p3 = kuro::planBankSeedActions({true, true, true, true}, {false, false, false, false}, bt);
        CHECK(!p3.submitCash[0] && p3.submitCash[1] && p3.submitCash[2] && p3.submitCash[3]);
    }
    // All 4 cash txs accepted -> zero duplicate submissions while waiting for flush!
    bt.cashSubmitted[1] = true; bt.cashSubmitted[2] = true; bt.cashSubmitted[3] = true;
    {
        const auto p4 = kuro::planBankSeedActions({true, true, true, true}, {false, false, false, false}, bt);
        CHECK(!p4.submitBox[0] && !p4.submitBox[1] && !p4.submitBox[2] && !p4.submitBox[3]);
        CHECK(!p4.submitCash[0] && !p4.submitCash[1] && !p4.submitCash[2] && !p4.submitCash[3]);
    }

    // Subtle bottom-center toast positioning & snapshot tracker tests
    const kuro::OverlayRect gameRc{0, 0, 1920, 1080};
    const kuro::OverlayRect monRc{0, 0, 1920, 1080};
    const kuro::OverlayPoint tpos = kuro::computeToastPosition(gameRc, monRc);
    CHECK(tpos.x == (1920 - kuro::kToastWidth) / 2);
    CHECK(tpos.y == 1080 - kuro::kToastBottomMargin - kuro::kToastHeight);
    kuro::OverlaySnapshotTracker tracker;
    kuro::OverlaySnapshot s1{};
    s1.toast = "Vehicle hotwired";
    CHECK(tracker.submit(s1));
    CHECK(!tracker.submit(s1));
    s1.toast.clear();
    CHECK(tracker.submit(s1));

    // Inventory snapshot formatter test
    const std::vector<kuro::InventorySnapshotNode> invNodes = {
        {0u, 0x00000000u, 0x11111111u, 1, 0x1234ull, 0x5678ull, 1u},
        {1u, 0x545AA73Au, 0x22222222u, 5000, 0xABCDull, 0xEF01ull, 0u},
    };
    const std::string invText = kuro::formatInventorySnapshot(invNodes);
    CHECK(invText.find("total_nodes=2") != std::string::npos);
    CHECK(invText.find("  d=1 slot=0x545AA73A item=0x22222222 qty=5000") != std::string::npos);
}

// 13. Regression test: PlayerControlHost vehicle priority state across Mouse3 hold/release, enter/exit, menu open, disable.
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

// 13. DevMode INI gating, WIP page, CameraFix diagnostics dump/trace, 4-tier anchors, and near-relay-only patchLen fix
void testDevModeAndCameraDiagnostics() {
    // Defaults: DevMode = false, cameraDumpKey = 'O'
    kuro::KuroConfig defCfg{};
    CHECK(!defCfg.devMode);
    CHECK(defCfg.cameraDumpKey == 'O');

    // Valid INI parsing + reload propagation
    std::string err;
    kuro::KuroConfig cfg{};
    CHECK(kuro::parseUnifiedConfigText("[General]\nDevMode = true\ncameraDumpKey = P\n", cfg, &err));
    CHECK(cfg.devMode);
    CHECK(cfg.cameraDumpKey == 'P');

    CHECK(kuro::parseUnifiedConfigText("[General]\nDevMode = false\ncameraDumpKey = NONE\n", cfg, &err));
    CHECK(!cfg.devMode);
    CHECK(cfg.cameraDumpKey == 0);

    // Malformed DevMode / cameraDumpKey fail closed without mutating cfg
    cfg.devMode       = true;
    cfg.cameraDumpKey = 'O';
    CHECK(!kuro::parseUnifiedConfigText("[General]\nDevMode = maybe\n", cfg, &err));
    CHECK(cfg.devMode && cfg.cameraDumpKey == 'O');
    CHECK(!kuro::parseUnifiedConfigText("[General]\ncameraDumpKey = BADKEY\n", cfg, &err));
    CHECK(cfg.devMode && cfg.cameraDumpKey == 'O');

    // Menu visibility gating: DevMode=false hides Cyberpunk (WIP), Unlock dump/poll, and Camera dump/trace
    FakeBridge bridge;
    FakeSubmodules subs;
    kuro::FeatureService service(bridge, &subs);
    kuro::MenuModel model;
    model.open = true;

    subs.devMode = false;
    model.page = kuro::Page::Home;
    model.rebuild(service.snapshot());
    CHECK(model.rows.size() == 7u);

    model.page = kuro::Page::CameraFix;
    model.rebuild(service.snapshot());
    CHECK(model.rows.size() == 7u);
    CHECK(model.rows[2].label == "Suppress Vehicle Cam");
    CHECK(model.rows[3].label == "Suppress Combat Killcam");

    // Camera dump/trace/auto-grab actions fail closed when DevMode=false
    service.apply({kuro::ActionType::DumpCameraSnapshot, 0, -1, 0, 0.0f}, model);
    CHECK(subs.dumpCamCalls == 0);
    service.apply({kuro::ActionType::ToggleCameraTraceRecord, 0, -1, 0, 0.0f}, model);
    CHECK(subs.camTraceToggleCalls == 0 && !subs.camTraceRecording);
    service.apply({kuro::ActionType::ToggleCameraAutoGrab, 0, -1, 0, 0.0f}, model);
    CHECK(subs.camAutoGrabToggleCalls == 0 && subs.camAutoGrab);

    // DevMode=true exposes Cyberpunk (WIP) on Home, Camera dump/trace on CameraFix, with exact warning text
    subs.devMode = true;
    model.page = kuro::Page::Home;
    model.rebuild(service.snapshot());
    CHECK(model.rows.size() == 8u);
    CHECK(model.rows[5].label == "Cyberpunk (WIP)");
    CHECK(model.rows[5].detail.find(kuro::kDevModeWarning) != std::string::npos);

    model.page = kuro::Page::CyberpunkWip;
    model.rebuild(service.snapshot());
    CHECK(model.rows.size() == 3u);
    CHECK(model.rows[0].detail == kuro::kDevModeWarning);

    // Turning DevMode OFF while on Page::CyberpunkWip bounces cleanly back to Home
    subs.devMode = false;
    model.rebuild(service.snapshot());
    CHECK(model.page == kuro::Page::Home);

    // CameraFix page in DevMode shows Dump Camera State (Key: O), Camera Auto-Grab, and Record Camera Trace
    subs.devMode = true;
    model.page = kuro::Page::CameraFix;
    model.rebuild(service.snapshot());
    CHECK(model.rows.size() == 10u);
    CHECK(model.rows[6].label == "Dump Camera State");
    CHECK(model.rows[6].value == "Key: O");
    CHECK(model.rows[6].detail.find(kuro::kDevModeWarning) != std::string::npos);
    CHECK(model.rows[7].label == "Camera Auto-Grab");
    CHECK(model.rows[7].value == "ON (Armed)");
    CHECK(model.rows[8].label == "Record Camera Trace");
    CHECK(model.rows[8].value == "Trigger -10s..+10s");

    service.apply({kuro::ActionType::DumpCameraSnapshot, 0, -1, 0, 0.0f}, model);
    CHECK(subs.dumpCamCalls == 1);
    service.apply({kuro::ActionType::ToggleCameraAutoGrab, 0, -1, 0, 0.0f}, model);
    CHECK(subs.camAutoGrabToggleCalls == 1 && !subs.camAutoGrab);
    service.apply({kuro::ActionType::ToggleCameraTraceRecord, 0, -1, 0, 0.0f}, model);
    CHECK(subs.camTraceToggleCalls == 1 && subs.camTraceRecording);
    model.rebuild(service.snapshot());
    CHECK(model.rows[7].value == "OFF");
    CHECK(model.rows[8].value == "Capturing (11s)");

    // OverlaySnapshot tracks devMode change so warning bar repaints immediately
    kuro::OverlaySnapshotTracker tracker;
    kuro::OverlaySnapshot os{};
    os.open = true;
    os.devMode = false;
    CHECK(tracker.submit(os));
    os.devMode = true;
    CHECK(tracker.submit(os));

    // CameraCallLog recording & overflow tracking
    kuro::CameraCallLog<4u> callLog;
    callLog.clear();
    for (uint32_t i = 0u; i < 6u; ++i) {
        kuro::CameraCallRecord rec{};
        rec.kind = (i % 2u == 0u) ? kuro::CameraCallKind::ForceCinRender : kuro::CameraCallKind::AudioSlowmoAct;
        rec.arg0 = 1u;
        rec.argU32 = 0x12340000u + i;
        rec.returnAddress = mm::kPreferredImageBase + 0x03CD08BEu;
        rec.timestampMs = 1000u + i * 50u;
        callLog.record(rec);
    }
    uint32_t dropped = 0u;
    const auto calls = callLog.snapshot(dropped);
    CHECK(calls.size() == 4u && dropped == 2u);

    // diffCameraSnapshots detects native flag flips, FOV jumps, time-scale drops, and [camMgr + 0x3D0..+0x43F] byte diffs
    kuro::CameraDiagSnapshot s0{};
    s0.timestampMs = 1000u;
    s0.devMode = true;
    s0.mem.baseValid = true;
    s0.mem.imageBase = static_cast<uintptr_t>(mm::kPreferredImageBase);
    s0.mem.hasCamMgrWindow = true;
    s0.mem.timeScale = {true, 1.0f, 1.0f};
    s0.queries.hasCinRender = true;
    s0.queries.cinRender = false;
    s0.queries.hasFinalFov = true;
    s0.queries.finalFov = 55.0f;

    kuro::CameraDiagSnapshot s1 = s0;
    s1.timestampMs = 1250u;
    kuro::CameraStateTransition tr{};
    CHECK(!kuro::diffCameraSnapshots(s0, s1, tr)); // unchanged

    s1.queries.cinRender = true;
    s1.queries.finalFov = 38.5f;
    s1.mem.timeScale.effective = 0.25f;
    s1.mem.camMgrWindow[0x3F7u - kuro::kCamMgrDumpBaseOffset] = 0x21u; // +0x3F7 changed
    CHECK(kuro::diffCameraSnapshots(s0, s1, tr));
    CHECK(tr.camMgrDiffs.size() == 1u && tr.camMgrDiffs[0].offset == 0x3F7u && tr.camMgrDiffs[0].newValue == 0x21u);
    CHECK(tr.summary.find("cinRender:false->true") != std::string::npos);
    CHECK(tr.summary.find("finalFov:55.00->38.50") != std::string::npos);
    CHECK(tr.summary.find("tsEff:1.0000->0.2500") != std::string::npos);
    CHECK(tr.summary.find("+0x3F7:00->21") != std::string::npos);

    // Report formatters include DevMode warning, call counts, and base+RVA
    const std::string stateRep = kuro::formatCameraStateReport(s1, calls);
    CHECK(stateRep.find("Don't report issues with DevMode on") != std::string::npos);
    CHECK(stateRep.find("base+0x03CD08BE") != std::string::npos);

    kuro::CameraTraceHookStatus hs{};
    hs.vehicleSetterObserved = true;
    hs.forceCinRenderHooked = true;
    hs.audioSlowmoActHooked = true;
    const std::string traceRep = kuro::formatCameraTraceReport(s0, s1, calls, dropped, {tr}, 15000u, hs);
    CHECK(traceRep.find("ForceCinRender=2") != std::string::npos);
    CHECK(traceRep.find("AudioSlowmoAct=2") != std::string::npos);
    CHECK(traceRep.find("+0x3F7:00->21") != std::string::npos);

    // 4-tier split target identity: cameraDiag mismatch disables cameraDiag ONLY (5/5 required)
    mm::PeIdentity goodPe{true, 0x8664u, mm::kExpectedCoffStamp, mm::kExpectedPeImageSize};
    const auto partialCamDiag = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u, 18u, 4u);
    CHECK(partialCamDiag.coreMatched && partialCamDiag.cameraDetourMatched && partialCamDiag.unlockMatched && !partialCamDiag.cameraDiagMatched);
    CHECK(partialCamDiag.cameraDiagVa(mm::kRvaForceCinRenderImpl) == 0u);
    CHECK(partialCamDiag.cameraDiagVa(mm::kRvaPlayBehaviourById) == 0u);
    const auto fullCamDiag = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u, 18u, 5u);
    CHECK(fullCamDiag.cameraDiagMatched && fullCamDiag.cameraDiagVa(mm::kRvaForceCinRenderImpl) == 0x143CE3370ull);
    CHECK(fullCamDiag.cameraDiagVa(mm::kRvaPlayBehaviourById) == 0x144166C40ull);
    CHECK(fullCamDiag.cameraDiagVa(mm::kRvaPushBehaviourStack) == 0x145761F60ull);

    // Verify all 5 observer prologues relocate cleanly for near-relay-only atomic detours
    uint8_t relocOut[64]{};
    const auto r1 = cf::relocateX64Prologue(
        mm::kBytesForceCinRenderImpl.data(), mm::kForceCinRenderNearPatchLen,
        mm::kPreferredImageBase + mm::kRvaForceCinRenderImpl, relocOut, sizeof(relocOut));
    CHECK(r1.ok && r1.outBytes == 6u && r1.relocCount == 0u);

    const auto r2 = cf::relocateX64Prologue(
        mm::kBytesAudioSlowmoActImpl.data(), mm::kAudioSlowmoNearPatchLen,
        mm::kPreferredImageBase + mm::kRvaAudioSlowmoActImpl, relocOut, sizeof(relocOut));
    CHECK(r2.ok && r2.outBytes == 7u && r2.relocCount == 0u);

    const auto r3 = cf::relocateX64Prologue(
        mm::kBytesAudioSlowmoDeactImpl.data(), mm::kAudioSlowmoNearPatchLen,
        mm::kPreferredImageBase + mm::kRvaAudioSlowmoDeactImpl, relocOut, sizeof(relocOut));
    CHECK(r3.ok && r3.outBytes == 7u && r3.relocCount == 0u);

    const auto r4 = cf::relocateX64Prologue(
        mm::kBytesPlayBehaviourById.data(), mm::kPlayBehaviourByIdNearPatchLen,
        mm::kPreferredImageBase + mm::kRvaPlayBehaviourById, relocOut, sizeof(relocOut));
    CHECK(r4.ok && r4.outBytes == 6u && r4.relocCount == 0u);

    const auto r5 = cf::relocateX64Prologue(
        mm::kBytesPushBehaviourStack.data(), mm::kPushBehaviourNearPatchLen,
        mm::kPreferredImageBase + mm::kRvaPushBehaviourStack, relocOut, sizeof(relocOut));
    CHECK(r5.ok && r5.outBytes == 8u && r5.relocCount == 0u);

    // Regression test: nearRelayOnly=true MUST accept nearPatchLen=6u / absPatchLen=6u (fixes poll & camera observers!)
    void* synthPage = VirtualAlloc(nullptr, 4096u, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    CHECK(synthPage != nullptr);
    if (synthPage) {
        std::array<uint8_t, 16> synthPrologue = mm::kBytesForceCinRenderImpl;
        std::memcpy(synthPage, synthPrologue.data(), synthPrologue.size());
        static auto dummyDetour = +[](uint8_t, uint8_t) noexcept {};
        std::atomic<void*> origPtr{nullptr};
        cf::X64Detour det;
        std::string detErr;
        const bool ok = det.install(
            synthPage,
            reinterpret_cast<void*>(dummyDetour),
            synthPrologue,
            6u,
            6u,
            &origPtr,
            &detErr,
            /*forceAbsFallback=*/false,
            /*nearRelayOnly=*/true);
        CHECK(ok);
        CHECK(det.installed() && det.mode() == cf::DetourMode::NearRelayAtomic && det.patchLen() == 6u);
        std::atomic<bool> shut{false};
        std::atomic<uint32_t> inflight{0u};
        const auto td = det.uninstallSafe(shut, inflight, &origPtr, 100u, 1u);
        CHECK(td.wasInstalled && td.targetRestored && td.drained && td.trampolineFreed);
        (void)VirtualFree(synthPage, 0u, MEM_RELEASE);
    }
}

// 14. PlayerControl activateMode = hold (default, Mouse3) vs toggle (INI, reload merge, menu, on-foot/vehicle latch & unlatch)
void testPlayerControlActivateHoldAndToggle() {
    // Default is Hold, bound to Mouse3 (0x04)
    kuro::KuroConfig defCfg{};
    CHECK(defCfg.playerControl.keyActivate == 0x04);
    CHECK(defCfg.playerControl.activateMode == pc2::ActivateMode::Hold);

    // Valid INI parsing in [PlayerControl] and legacy [Keys]
    std::string err;
    kuro::KuroConfig cfg{};
    CHECK(kuro::parseUnifiedConfigText("[PlayerControl]\nactivate = MOUSE3\nactivateMode = toggle\n", cfg, &err));
    CHECK(cfg.playerControl.keyActivate == 0x04);
    CHECK(cfg.playerControl.activateMode == pc2::ActivateMode::Toggle);

    CHECK(kuro::parseUnifiedConfigText("[Keys]\nactivate = MOUSE3\nactivateMode = hold\n", cfg, &err));
    CHECK(cfg.playerControl.activateMode == pc2::ActivateMode::Hold);

    // Invalid activateMode fails closed without mutating cfg
    cfg.playerControl.activateMode = pc2::ActivateMode::Toggle;
    CHECK(!kuro::parseUnifiedConfigText("[PlayerControl]\nactivateMode = sticky\n", cfg, &err));
    CHECK(cfg.playerControl.activateMode == pc2::ActivateMode::Toggle);

    // Reload merge preserves live toggle when unchanged on disk, and applies disk change when edited
    kuro::KuroConfig lastDisk{};
    kuro::KuroConfig reloaded{};
    kuro::KuroConfig live{};
    live.playerControl.activateMode = pc2::ActivateMode::Toggle;
    const auto mergedKeep = kuro::mergeUnifiedConfigReload(lastDisk, reloaded, live);
    CHECK(mergedKeep.playerControl.activateMode == pc2::ActivateMode::Toggle);

    reloaded.playerControl.activateMode = pc2::ActivateMode::Toggle;
    live.playerControl.activateMode     = pc2::ActivateMode::Hold;
    const auto mergedDisk = kuro::mergeUnifiedConfigReload(lastDisk, reloaded, live);
    CHECK(mergedDisk.playerControl.activateMode == pc2::ActivateMode::Toggle);

    // Standalone pc2::parseConfigText also supports [Keys] activateMode
    pc2::Config pcStandalone{};
    pc2::parseConfigText("[Keys]\nactivate = MOUSE3\nactivateMode = toggle\n", pcStandalone);
    CHECK(pcStandalone.activateMode == pc2::ActivateMode::Toggle);

    // Menu toggle row flips Activate Mode cleanly
    FakeBridge bridge;
    FakeSubmodules subs;
    kuro::FeatureService service(bridge, &subs);
    kuro::MenuModel model;
    model.open = true;
    model.page = kuro::Page::PlayerControl;
    model.rebuild(service.snapshot());
    CHECK(model.rows[3].label == "Activate Mode" && model.rows[3].value == "Hold");
    service.apply({kuro::ActionType::TogglePlayerControlActivateMode, 0, -1, 0, 0.0f}, model);
    model.rebuild(service.snapshot());
    CHECK(model.rows[3].value == "Toggle");

    // Runtime Toggle semantics: vehicle press latches active after Mouse3 release (keeping vise-ctx priority active),
    // second press releases, menu-open unlatches, seat change unlatches, and on-foot N cut unlatches.
    pc2::test::FakeGameApi api;
    api.pedInVehicle = true;
    pc2::Config tcfg{};
    tcfg.activateMode   = pc2::ActivateMode::Toggle;
    tcfg.vehicleEnabled = true;
    kuro::PlayerControlHost host(tcfg, /*initialEnabled=*/true);

    pc2::InputState press{};
    press.activateHeld    = true;
    press.activatePressed = true;
    pc2::InputState released{};
    released.forwardHeld = true;

    // First press engages vehicle control and latches toggle ON
    host.tick(api, press, false, true, true, 1000u);
    CHECK(host.controller().isToggleLatched());
    CHECK(host.controller().vehicle().isActive());

    // Releasing Mouse3 keeps vehicle control active and vise-ctx priority claimed
    host.tick(api, released, false, true, true, 1050u);
    CHECK(host.controller().isToggleLatched());
    CHECK(host.controller().vehicle().isActive());
    {
        const auto p = host.computeVehiclePriority(false, true, true, 1050u);
        CHECK(p.vehicleArmed && p.vehicleActive && p.inVehicle);
    }

    // Second Mouse3 press unlatches and releases vehicle cleanly
    host.tick(api, press, false, true, true, 1100u);
    CHECK(!host.controller().isToggleLatched());
    CHECK(!host.controller().vehicle().isActive());

    // Re-latch, then exit vehicle -> seat transition MUST clear toggle latch so ped does not ragdoll on foot
    host.tick(api, press, false, true, true, 1150u);
    CHECK(host.controller().isToggleLatched() && host.controller().vehicle().isActive());
    api.pedInVehicle = false;
    host.tick(api, released, false, true, true, 1200u);
    CHECK(!host.controller().isToggleLatched());
    CHECK(!host.controller().vehicle().isActive());
    CHECK(!host.controller().ragdoll().isManaging());

    // On foot: press toggles ragdoll ON, stays latched on release, explicit N cut clears toggle latch
    host.tick(api, press, false, true, true, 1250u);
    CHECK(host.controller().isToggleLatched());
    CHECK(host.controller().ragdoll().isManaging());
    host.tick(api, released, false, true, true, 1300u);
    CHECK(host.controller().isToggleLatched());

    pc2::InputState cut{};
    cut.cutPressed = true;
    host.tick(api, cut, false, true, true, 1350u);
    CHECK(!host.controller().isToggleLatched());

    // Re-latch in vehicle, then open menu -> menu-open MUST clear toggle latch and release vehicle
    api.pedInVehicle = true;
    host.tick(api, released, false, true, true, 1400u);
    host.tick(api, press, false, true, true, 1450u);
    CHECK(host.controller().isToggleLatched() && host.controller().vehicle().isActive());
    host.tick(api, released, /*menuOpen=*/true, true, true, 1500u);
    CHECK(!host.controller().isToggleLatched());
    CHECK(!host.controller().vehicle().isActive());
}

// 15. Rolling -10s..+10s camera auto-grab ring, CameraCallRing seqlock wrap/window, trigger detection, and report formatting
void testRollingCameraAutoGrab() {
    // Config default + parsing + reload merge for cameraAutoGrab
    kuro::KuroConfig defCfg{};
    CHECK(defCfg.cameraAutoGrab);
    std::string err;
    kuro::KuroConfig cfg{};
    CHECK(kuro::parseUnifiedConfigText("[General]\nDevMode = true\ncameraAutoGrab = false\n", cfg, &err));
    CHECK(cfg.devMode && !cfg.cameraAutoGrab);
    CHECK(!kuro::parseUnifiedConfigText("[General]\ncameraAutoGrab = bogus\n", cfg, &err));
    CHECK(!cfg.cameraAutoGrab);

    kuro::KuroConfig lastDisk{};
    kuro::KuroConfig reloaded{};
    kuro::KuroConfig live{};
    live.cameraAutoGrab = false;
    CHECK(!kuro::mergeUnifiedConfigReload(lastDisk, reloaded, live).cameraAutoGrab);
    reloaded.cameraAutoGrab = false;
    live.cameraAutoGrab     = true;
    CHECK(!kuro::mergeUnifiedConfigReload(lastDisk, reloaded, live).cameraAutoGrab);

    // CameraCallRing wrap-around and [minTs, maxTs] window filtering
    kuro::CameraCallRing<8u> ring;
    ring.clear();
    for (uint32_t i = 0u; i < 12u; ++i) {
        kuro::CameraCallRecord rec{};
        rec.kind = (i % 2u == 0u) ? kuro::CameraCallKind::PlayBehaviourById : kuro::CameraCallKind::PushBehaviourStack;
        rec.argU32 = (i % 2u == 0u) ? mm::kCamBehavHashCombat : mm::kCamBehavHashVehicle;
        rec.argFloat = 0.25f;
        rec.argU32_2 = 1u;
        rec.argU32_3 = 0u;
        rec.stackDepth = 2u;
        rec.camMgrPtr = 0x12F026B60ull;
        rec.behavResPtr = 0x160001000ull;
        rec.returnAddress = mm::kPreferredImageBase + 0x04166E9Du;
        rec.timestampMs = 10000u + static_cast<uint64_t>(i) * 1000u;
        ring.record(rec);
    }
    uint64_t totalCalls = 0u;
    const auto win = ring.snapshotWindow(15000u, 19000u, totalCalls);
    CHECK(totalCalls == 12u);
    CHECK(win.size() == 5u);
    CHECK(win.front().timestampMs == 15000u && win.back().timestampMs == 19000u);

    // Helper to build a baseline normal-driving snapshot
    auto makeSnap = [](uint64_t tsMs) {
        kuro::CameraDiagSnapshot s{};
        s.timestampMs = tsMs;
        s.devMode = true;
        s.cutsceneState = cf::GuardState::Inactive;
        s.mem.baseValid = true;
        s.mem.imageBase = static_cast<uintptr_t>(mm::kPreferredImageBase);
        s.mem.flags.valid = true;
        s.mem.flags.byte3F6 = 0x00u;
        s.mem.flags.byte3F7 = 0x00u;
        s.mem.flags.byte3F9 = 0x00u;
        s.mem.hasCamMgrWindow = true;
        s.mem.camMgrWindow[0x3E8u - kuro::kCamMgrDumpBaseOffset] = 0x03u;
        s.mem.camMgrWindow[0x3F8u - kuro::kCamMgrDumpBaseOffset] = 0x04u;
        s.mem.hasCamMgrInternals = true;
        s.mem.activeCamObjPtr = 0x11110000ull;
        s.mem.behavStackDepth = 1u;
        s.mem.authState = 3u;
        s.mem.hasActiveBehavHash = true;
        s.mem.activeBehavHash = 0xD7946DABu;
        s.mem.timeScale = {true, 1.0f, 1.0f};
        s.mem.hasClampFloats = true;
        s.mem.clampFloats = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
        s.queries.hasCinRender = true;
        s.queries.cinRender = false;
        s.queries.hasGameplay = true;
        s.queries.gameplay = true;
        s.queries.hasFinalFov = true;
        s.queries.finalFov = 50.0f;
        return s;
    };

    // Cutscene active suppresses auto-trigger
    {
        auto prev = makeSnap(1000u);
        auto cur  = makeSnap(1030u);
        cur.cutsceneState = cf::GuardState::Active;
        cur.mem.flags.byte3F9 = 0x80u;
        cur.mem.clampFloats[0] = 0.10f;
        std::string reason;
        CHECK(!kuro::detectCameraAutoTrigger(&prev, cur, reason));
    }

    // Rising +0x3F9 bit 7 triggers auto-capture with -10s pre-roll and +10s post-roll
    kuro::CameraRollingCapture cap;
    // Feed 15s of normal pre-roll ticks (t=5000..20000); ticks older than T0-10s must prune cleanly
    for (uint64_t t = 5000u; t <= 19500u; t += 500u) {
        auto s = makeSnap(t);
        if (t == 16000u) s.queries.finalFov = 52.0f; // pre-roll diff at -4000ms
        CHECK(cap.pushTick(s, /*allowAutoTrigger=*/true) == kuro::CameraRollingEvent::None);
    }
    CHECK(cap.preRollCount() <= 21u);

    // T0 = 20000ms: combat killcam SM4 trigger (+0x3F9=0x80, +0x3F3=0x01, +0x3F6=0x11, behav=0xBAEE1CD8)
    auto t0 = makeSnap(20000u);
    t0.queries.cinRender = true;
    t0.mem.flags.byte3F6 = 0x11u;
    t0.mem.flags.byte3F9 = 0x80u;
    t0.mem.camMgrWindow[0x3F3u - kuro::kCamMgrDumpBaseOffset] = 0x01u;
    t0.mem.camMgrWindow[0x3F6u - kuro::kCamMgrDumpBaseOffset] = 0x11u;
    t0.mem.camMgrWindow[0x3F9u - kuro::kCamMgrDumpBaseOffset] = 0x80u;
    t0.mem.activeBehavHash = mm::kCamBehavHashCombat;
    CHECK(cap.pushTick(t0, /*allowAutoTrigger=*/true) == kuro::CameraRollingEvent::AutoTriggered);
    CHECK(cap.capturing() && cap.isAutoCapture());
    CHECK(cap.triggerReason().find("+0x3F9.b7(SM4)") != std::string::npos);
    CHECK(cap.triggerReason().find("combat") != std::string::npos);

    // T0 + 31ms: slot0 drops to 0.10, +0x3F0 lights up
    auto t1 = t0;
    t1.timestampMs = 20031u;
    t1.queries.gameplay = false;
    t1.queries.finalFov = 25.0f;
    t1.mem.timeScale.effective = 0.10f;
    t1.mem.clampFloats[0] = 0.10f;
    t1.mem.flags.byte3F6 = 0x13u;
    t1.mem.flags.byte3F9 = 0x00u;
    t1.mem.camMgrWindow[0x3F0u - kuro::kCamMgrDumpBaseOffset] = 0x01u;
    t1.mem.camMgrWindow[0x3F3u - kuro::kCamMgrDumpBaseOffset] = 0x00u;
    t1.mem.camMgrWindow[0x3F6u - kuro::kCamMgrDumpBaseOffset] = 0x13u;
    t1.mem.camMgrWindow[0x3F9u - kuro::kCamMgrDumpBaseOffset] = 0x00u;
    t1.mem.behavStackDepth = 2u;
    t1.mem.authState = 1u;
    CHECK(cap.pushTick(t1, /*allowAutoTrigger=*/true) == kuro::CameraRollingEvent::None);

    // T0 + 2000ms: shot exits back to normal; post-roll continues until +10000ms
    auto tExit = makeSnap(22000u);
    CHECK(cap.pushTick(tExit, /*allowAutoTrigger=*/true) == kuro::CameraRollingEvent::None);
    CHECK(cap.remainingSec(22000u) == 8u);

    auto tEnd = makeSnap(30000u);
    CHECK(cap.pushTick(tEnd, /*allowAutoTrigger=*/true) == kuro::CameraRollingEvent::ReadyToFlush);

    kuro::CameraRollingReportBundle bundle{};
    CHECK(cap.takeReadyReport(bundle));
    CHECK(!cap.capturing());
    CHECK(bundle.isAuto && bundle.triggerMs == 20000u && bundle.windowStartMs == 10000u && bundle.windowEndMs == 30000u);
    CHECK(bundle.preTickCount >= 18u && bundle.postTickCount == 4u);

    kuro::CameraTraceHookStatus hs{};
    hs.playBehaviourByIdHooked = true;
    hs.pushBehaviourStackHooked = true;
    const std::string rep = kuro::formatCameraRollingReport(bundle, win, totalCalls, hs);
    CHECK(rep.find("mode=AUTO") != std::string::npos);
    CHECK(rep.find("PlayBehaviourById=2") != std::string::npos);
    CHECK(rep.find("PushBehaviourStack=3") != std::string::npos);
    CHECK(rep.find("-4000ms") != std::string::npos);
    CHECK(rep.find("+0ms [TRIGGER]") != std::string::npos);
    CHECK(rep.find("+31ms") != std::string::npos);
    CHECK(rep.find("slot0:1.0000->0.1000") != std::string::npos);
    CHECK(rep.find("0xBAEE1CD8(combat)") != std::string::npos);
    CHECK(rep.find("base+0x04166E9D") != std::string::npos);

    // Cooldown prevents immediate re-trigger within 2s of flush
    auto spam = t0;
    spam.timestampMs = 31000u;
    CHECK(cap.pushTick(spam, /*allowAutoTrigger=*/true) == kuro::CameraRollingEvent::None);
    CHECK(!cap.capturing());

    // Manual trigger works immediately and forceFinishNow produces a MANUAL bundle
    auto manStart = makeSnap(35000u);
    CHECK(cap.triggerManual(manStart));
    CHECK(cap.capturing() && !cap.isAutoCapture());
    kuro::CameraRollingReportBundle manBundle{};
    CHECK(cap.forceFinishNow(makeSnap(36500u), manBundle));
    CHECK(!manBundle.isAuto && manBundle.triggerMs == 35000u && manBundle.windowEndMs == 36500u);
}

void testCameraFixV02ConfigRingAndContextFormat() {
    // Unified INI parsing & strict validation for [CameraFix] suppressCombatCam
    kuro::KuroConfig cfg{};
    std::string err;
    CHECK(kuro::parseUnifiedConfigText("[CameraFix]\nsuppressVehicleCam = false\nsuppressCombatCam = false\n", cfg, &err));
    CHECK(!cfg.cameraFix.suppressVehicleCam && !cfg.cameraFix.suppressCombatCam);

    kuro::KuroConfig bad{};
    CHECK(!kuro::parseUnifiedConfigText("[CameraFix]\nsuppressCombatCam = maybe\n", bad, &err));
    CHECK(err.find("suppressCombatCam") != std::string::npos);

    // Reload merge preserves in-menu suppressCombatCam toggle when disk did not change
    kuro::KuroConfig lastDisk{};
    kuro::KuroConfig reloaded{};
    kuro::KuroConfig live{};
    live.cameraFix.suppressCombatCam = false;
    const auto mergedKeep = kuro::mergeUnifiedConfigReload(lastDisk, reloaded, live);
    CHECK(!mergedKeep.cameraFix.suppressCombatCam);
    reloaded.cameraFix.suppressCombatCam = false;
    live.cameraFix.suppressCombatCam = true;
    const auto mergedDiskWins = kuro::mergeUnifiedConfigReload(lastDisk, reloaded, live);
    CHECK(!mergedDiskWins.cameraFix.suppressCombatCam);

    // Ticket-lap seqlock CameraCallRing wraparound (> 2 * Capacity) and CamContextUpdate formatting
    kuro::CameraCallRing<8u> smallRing;
    smallRing.clear();
    for (uint32_t i = 0u; i < 20u; ++i) {
        kuro::CameraCallRecord rec{};
        rec.kind = kuro::CameraCallKind::CamContextUpdate;
        rec.arg0 = 0x00u;
        rec.arg1 = 0x01u;
        rec.forwarded = 1u;
        rec.argU32 = (i % 2u == 0u) ? mm::kCamBehavHashVehicle : mm::kCamBehavHashCombat;
        rec.argU32_2 = static_cast<uint32_t>((i % 2u == 0u)
            ? cf::ContextGateAction::SuppressedVehicle
            : cf::ContextGateAction::SuppressedCombat);
        rec.timestampMs = 1000u + static_cast<uint64_t>(i) * 10u;
        smallRing.record(rec);
    }
    uint64_t total = 0u;
    const auto wrapped = smallRing.snapshotWindow(0u, 5000u, total);
    CHECK(total == 20u);
    CHECK(wrapped.size() == 8u);
    CHECK(wrapped.front().timestampMs == 1120u && wrapped.back().timestampMs == 1190u);
    CHECK(wrapped.front().seqOrder == 13u && wrapped.back().seqOrder == 20u);

    kuro::CameraDiagSnapshot snap{};
    snap.contextDetourInstalled = true;
    snap.vehicleDetourInstalled = true;
    snap.cfConfig.suppressCombatCam = true;
    snap.cfStats.exitGuardedByOnFoot = 2u;
    const std::string stateRep = kuro::formatCameraStateReport(snap, wrapped);
    CHECK(stateRep.find("suppressCombat=1") != std::string::npos);
    CHECK(stateRep.find("ctxInstalled=1") != std::string::npos);
    CHECK(stateRep.find("exitGuardedByOnFoot=2") != std::string::npos);
    CHECK(stateRep.find("CamContextUpdate(0x05069930)") != std::string::npos);
    CHECK(stateRep.find("action=suppressed_vehicle") != std::string::npos);
    CHECK(stateRep.find("action=suppressed_combat") != std::string::npos);
}

void testVehicleInfoDumpAndSplitTier() {
    // 5th split target identity tier: VehicleDiag (5/5 read-only anchors) degrades independently
    mm::PeIdentity goodPe{true, 0x8664u, mm::kExpectedCoffStamp, mm::kExpectedPeImageSize};
    const auto partialVeh = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u, 18u, 5u, 4u);
    CHECK(partialVeh.coreMatched && partialVeh.cameraDetourMatched && partialVeh.unlockMatched &&
          partialVeh.cameraDiagMatched && !partialVeh.vehicleDiagMatched);
    CHECK(partialVeh.vehicleDiagVa(mm::kRvaVehIdToCVehicle) == 0u);

    const auto fullVeh = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u, 18u, 5u, 5u);
    CHECK(fullVeh.vehicleDiagMatched);
    CHECK(fullVeh.vehicleDiagVa(mm::kRvaVehHandleToEntity) == 0x140D35050ull);
    CHECK(fullVeh.vehicleDiagVa(mm::kRvaVehIdToCVehicle) == 0x144FC0920ull);
    CHECK(fullVeh.vehicleDiagVa(mm::kRvaVehIdToKeysObj) == 0x1450572A0ull);
    CHECK(fullVeh.vehicleDiagVa(mm::kRvaVehIdToEventsObj) == 0x1408A1820ull);
    CHECK(fullVeh.vehicleDiagVa(mm::kRvaStoredVehDetailed) == 0x141B67140ull);

    // filterVehicleStorageSubtree extracts ONLY SLOTID_VEHICLE_STORAGE (0x54952067) + descendants
    const std::vector<kuro::InventorySnapshotNode> inv = {
        {0u, 0x11111111u, 0x00000001u, 1, 1u, 2u, 2u},
        {1u, kuro::kSlotIdBanks, kuro::kItemBankChecking, 1, 3u, 4u, 1u},
        {2u, kuro::kSlotBankAccountChild, kuro::kItemBankBoxStandard, 1, 5u, 6u, 0u},
        {1u, kuro::kSlotIdVehicleStorage, 0xAAAA0001u, 1, 0x10u, 0x20u, 1u},
        {2u, kuro::kVehStorageChildSlotHash, kuro::kVehStorageItemTypeHash, 1, 0x30u, 0x40u, 0u},
        {1u, 0x22222222u, 0x00000002u, 5, 7u, 8u, 0u},
    };
    const auto vehSub = kuro::filterVehicleStorageSubtree(inv);
    CHECK(vehSub.size() == 2u);
    CHECK(vehSub[0].slotHash == kuro::kSlotIdVehicleStorage);
    CHECK(vehSub[1].itemHash == kuro::kVehStorageItemTypeHash);

    // VehicleStructDiag bit decoding + formatVehicleInfoReport verification
    kuro::VehicleInfoSnapshot snap{};
    snap.timestampMs        = 98765u;
    snap.storyLock          = true;
    snap.storyKnown         = true;
    snap.missionFlag        = false;
    snap.cutsceneActive     = false;
    snap.hasCharSwapFlag    = true;
    snap.charSwapFlagByte   = 0x00u;
    snap.playerPed          = {0x1111u, 0x2222u};
    snap.hasPlayerCoords    = true;
    snap.playerCoords[0]    = 10.5f;
    snap.playerCoords[1]    = -20.25f;
    snap.playerCoords[2]    = 3.0f;
    snap.hasOperatingStolen = true;
    snap.operatingStolen    = false;
    snap.targetSource       = "current";
    snap.targetVeh          = {0x3333u, 0x4444u};
    snap.currentVeh         = snap.targetVeh;
    snap.playersLastVeh     = snap.targetVeh;
    snap.lastVehMatch       = true;
    snap.hasModelHash       = true;
    snap.modelHash          = 0xAABBCCDD11223344ull;
    snap.hasVehClass        = true;
    snap.vehClass           = 6;
    snap.hasIsStolen        = true;
    snap.isStolen           = false;
    snap.hasIsMissionEnt    = true;
    snap.isMissionEnt       = true;
    snap.hasTreatedMission  = true;
    snap.treatedMission     = false;
    snap.hasDriveable       = true;
    snap.driveable          = true;
    snap.hasDoorLockStatus  = true;
    snap.doorLockStatus     = 1;
    snap.hasKeyLocked       = true;
    snap.keyLocked          = false;
    snap.hasSupportsKeys    = true;
    snap.supportsKeys       = true;
    snap.hasPlateType       = true;
    snap.plateType          = 2;

    snap.structs.anchorsMatched = true;
    snap.structs.imageBase      = 0x140000000ull;
    snap.structs.hasEntity      = true;
    snap.structs.entityPtr      = 0x700010000ull;
    snap.structs.entityId       = 0x00040123u;
    snap.structs.entityFlagsE8  = 0x00180001u;
    snap.structs.hasCVeh        = true;
    snap.structs.cvehPtr        = 0x700020000ull;
    snap.structs.cvehVtable     = 0x146500100ull;
    snap.structs.cvehFlagsE0    = 0x00000002u;  // owned=1, stolen=0
    snap.structs.hasCVehWindow  = true;
    snap.structs.cvehWindow[0x20] = 0x02u;
    snap.structs.hasKeys        = true;
    snap.structs.keysPtr        = 0x700030000ull;
    snap.structs.keysFlags10    = 0x00003000u;  // neverUnlocks=1, needsKeys=1
    snap.structs.keysByte11     = 0x10u;        // keyLocked=1
    snap.structs.keysByte12     = 0x08u;        // supportsKeys=1
    snap.structs.hasEvents      = true;
    snap.structs.eventsPtr      = 0x700040000ull;
    snap.structs.eventsFlags10  = 0x00000400u;  // registeredForEvents=1

    CHECK(snap.structs.ownedByPlayer() && !snap.structs.stolenBit());
    CHECK(snap.structs.isMissionBits());
    CHECK(snap.structs.neverUnlocksBit() && snap.structs.needsKeysBit());
    CHECK(snap.structs.keyLockedBit() && snap.structs.supportsKeysBit());
    CHECK(snap.structs.registeredEventsBit());

    snap.hasStoredRegistry   = true;
    snap.storedRegistryCount = 1u;
    kuro::StoredVehicleEntryDiag se{};
    se.index          = 0u;
    se.entryPtr       = 0x700050000ull;
    se.qword0         = 0x0000000100000005ull;
    se.bit32          = true;
    se.byte8          = 0x04u;
    se.detailedActive = true;
    se.stateId        = 0x5CDCFAA7u;
    se.hasRawBytes    = true;
    snap.storedEntries.push_back(se);

    snap.inventoryLoaded     = true;
    snap.vehicleStorageNodes = vehSub;

    const std::string rep = kuro::formatVehicleInfoReport(snap);
    CHECK(rep.find("missionByte(0x09E40E38)=0") != std::string::npos);
    CHECK(rep.find("charSwap(0x098F84A8)=0x00") != std::string::npos);
    CHECK(rep.find("flagsE0(+0xE0)=0x00000002 ownedByPlayer(b1)=1 stolen(b3)=0") != std::string::npos);
    CHECK(rep.find("missionBits=3(isMission=1)") != std::string::npos);
    CHECK(rep.find("neverUnlocks(b12)=1 needsKeys(b13)=1") != std::string::npos);
    CHECK(rep.find("registeredForEvents(b10)=1") != std::string::npos);
    CHECK(rep.find("stateId(+0x10)=0x5CDCFAA7 detailed(b2)=1") != std::string::npos);
    CHECK(rep.find("slot=0x54952067") != std::string::npos);
    CHECK(rep.find("item=0xDD245B9C") != std::string::npos);

    // Camera state report now labels 0x098F84A8 accurately as charSwapFlag (NOT scriptedFlag)
    kuro::CameraDiagSnapshot camSnap{};
    camSnap.mem.baseValid = true;
    camSnap.mem.hasCharSwapFlag = true;
    camSnap.mem.charSwapFlagByte = 0x01u;
    const std::string camRep = kuro::formatCameraStateReport(camSnap, {});
    CHECK(camRep.find("charSwapFlag(0x098F84A8)=0x01") != std::string::npos);
    CHECK(camRep.find("scriptedFlag") == std::string::npos);

    // Fake-host native argument-layout test for VehicleDiagCapture::capture:
    // verifies exact 1.0.2.1 cell counts & argument ordering including
    // PED::_IS_PED_OPERATING_STOLEN_VEHICLE(ped[0..1], veh[2..3]) (handler 0x04BF5D00).
    struct VehMockState {
        kuro::EntityHandle16 ped{0x1001ull, 0x2002ull};
        kuro::EntityHandle16 veh{0x3003ull, 0x4004ull};
        bool                 returnVeh = true;
        int                  opStolenCalls = 0;
        int                  driveableCalls = 0;
        int                  closestCalls = 0;
        int                  coordsCalls = 0;
        bool                 opStolenLayoutOk = false;
        bool                 driveableLayoutOk = false;
        bool                 closestLayoutOk = false;
        bool                 coordsLayoutOk = false;
    };
    static VehMockState g_vehMock{};
    g_vehMock = {};

    auto mockQueryCap = [](void*, vise_str_view_t cap, int32_t* out) -> vise_status_t {
        if (!out) return VISE_ERR_INTERNAL;
        const std::string_view sv(cap.data ? cap.data : "", cap.len);
        *out = (sv == "natives") ? 1 : 0;
        return VISE_OK;
    };
    auto mockResolve = [](void*, vise_str_view_t, uint64_t*) -> vise_status_t {
        return VISE_ERR_NOT_FOUND; // exercise hash-addressed dispatch
    };
    auto mockInvoke = [](void*, uint64_t hash, vise_native_ctx_v1* ctx) -> vise_status_t {
        if (!ctx) return VISE_ERR_INTERNAL;
        if (hash == kuro::kNatVehPlayerPedId) {
            ctx->returns[0] = g_vehMock.ped.lo;
            ctx->returns[1] = g_vehMock.ped.hi;
            ctx->return_count = 2u;
            return VISE_OK;
        }
        if (hash == kuro::kNatVehDoesEntityExist) {
            const bool ok = (ctx->arg_count == 2u) &&
                            ((ctx->args[0] == g_vehMock.ped.lo && ctx->args[1] == g_vehMock.ped.hi) ||
                             (g_vehMock.returnVeh && ctx->args[0] == g_vehMock.veh.lo && ctx->args[1] == g_vehMock.veh.hi));
            ctx->returns[0] = ok ? 1ull : 0ull;
            ctx->return_count = 1u;
            return VISE_OK;
        }
        if (hash == kuro::kNatVehGetEntityCoords) {
            ++g_vehMock.coordsCalls;
            if (ctx->arg_count == 3u && ctx->args[2] == 1ull) {
                g_vehMock.coordsLayoutOk = true;
            }
            const float x = 1.0f, y = 2.0f, z = 3.0f;
            uint32_t bx = 0u, by = 0u, bz = 0u;
            std::memcpy(&bx, &x, 4u);
            std::memcpy(&by, &y, 4u);
            std::memcpy(&bz, &z, 4u);
            ctx->returns[0] = static_cast<uint64_t>(bx) | (static_cast<uint64_t>(by) << 32u);
            ctx->returns[1] = static_cast<uint64_t>(bz);
            ctx->return_count = 2u;
            return VISE_OK;
        }
        if (hash == kuro::kNatVehGetPedVehicleUsing ||
            hash == kuro::kNatVehGetPedLastVehicle ||
            hash == kuro::kNatVehGetPlayersLastVehicle) {
            if (g_vehMock.returnVeh) {
                ctx->returns[0] = g_vehMock.veh.lo;
                ctx->returns[1] = g_vehMock.veh.hi;
            } else {
                ctx->returns[0] = 0ull;
                ctx->returns[1] = 0ull;
            }
            ctx->return_count = 2u;
            return VISE_OK;
        }
        if (hash == kuro::kNatVehGetClosestVehicle) {
            ++g_vehMock.closestCalls;
            float rad = 0.0f;
            const uint32_t rawRad = static_cast<uint32_t>(ctx->args[2] & 0xFFFFFFFFull);
            std::memcpy(&rad, &rawRad, 4u);
            if (ctx->arg_count == 5u && std::fabs(rad - 15.0f) < 1e-4f && ctx->args[3] == 0ull &&
                (ctx->args[4] == 70ull || ctx->args[4] == 127ull)) {
                g_vehMock.closestLayoutOk = true;
            }
            ctx->returns[0] = 0ull;
            ctx->returns[1] = 0ull;
            ctx->return_count = 2u;
            return VISE_OK;
        }
        if (hash == kuro::kNatVehIsVehicleDriveable) {
            ++g_vehMock.driveableCalls;
            g_vehMock.driveableLayoutOk =
                (ctx->arg_count == 4u) &&
                ctx->args[0] == g_vehMock.veh.lo && ctx->args[1] == g_vehMock.veh.hi &&
                ctx->args[2] == 0ull && ctx->args[3] == 0ull;
            ctx->returns[0] = 1ull;
            ctx->return_count = 1u;
            return VISE_OK;
        }
        if (hash == kuro::kNatVehIsOperatingStolen) {
            ++g_vehMock.opStolenCalls;
            // Exact 1.0.2.1 0x04BF5D00 layout: ped handle in cells 0..1, vehicle handle in cells 2..3
            g_vehMock.opStolenLayoutOk =
                (ctx->arg_count == 4u) &&
                ctx->args[0] == g_vehMock.ped.lo && ctx->args[1] == g_vehMock.ped.hi &&
                ctx->args[2] == g_vehMock.veh.lo && ctx->args[3] == g_vehMock.veh.hi;
            ctx->returns[0] = 1ull;
            ctx->return_count = 1u;
            return VISE_OK;
        }
        ctx->returns[0] = 0ull;
        ctx->return_count = 1u;
        return VISE_OK;
    };

    vise_host_api_v1 rawHost{};
    rawHost.size                = sizeof(vise_host_api_v1);
    rawHost.abi_major           = VISE_ABI_MAJOR;
    rawHost.abi_minor           = VISE_ABI_MINOR;
    rawHost.query_capability    = mockQueryCap;
    rawHost.resolve_native_name = mockResolve;
    rawHost.invoke_native       = mockInvoke;

    kuro::VehicleDiagCapture cap(&rawHost);
    mm::TargetImageMatch offlineTarget{};
    kuro::StoryState story{true, false, false};

    const auto liveSnap = cap.capture(offlineTarget, true, story, inv, true);
    CHECK(liveSnap.targetSource == "current");
    CHECK(liveSnap.hasOperatingStolen && liveSnap.operatingStolen);
    CHECK(g_vehMock.opStolenCalls == 1 && g_vehMock.opStolenLayoutOk);
    CHECK(g_vehMock.driveableCalls == 1 && g_vehMock.driveableLayoutOk);
    CHECK(g_vehMock.closestCalls >= 1 && g_vehMock.closestLayoutOk);
    CHECK(g_vehMock.coordsCalls == 2 && g_vehMock.coordsLayoutOk);

    // When no target vehicle exists, _IS_PED_OPERATING_STOLEN_VEHICLE must NOT be called
    g_vehMock.returnVeh = false;
    g_vehMock.opStolenCalls = 0;
    const auto noVehSnap = cap.capture(offlineTarget, true, story, inv, true);
    CHECK(!noVehSnap.targetVeh.valid());
    CHECK(!noVehSnap.hasOperatingStolen);
    CHECK(g_vehMock.opStolenCalls == 0);
}

void testExperimentalVehicleRegistration() {
    // 1. 6th split target identity tier: VehicleReg (3/3 anchors) degrades independently
    mm::PeIdentity goodPe{true, 0x8664u, mm::kExpectedCoffStamp, mm::kExpectedPeImageSize};
    const auto partialReg = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u, 18u, 5u, 5u, 2u);
    CHECK(partialReg.coreMatched && partialReg.cameraDetourMatched && partialReg.unlockMatched &&
          partialReg.cameraDiagMatched && partialReg.vehicleDiagMatched && !partialReg.vehicleRegMatched);
    CHECK(partialReg.vehicleRegVa(mm::kRvaVehIdToInvComp) == 0u);
    CHECK(partialReg.vehicleRegVa(mm::kRvaInvRemoveItem) == 0u);

    const auto fullReg = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u, 18u, 5u, 5u, 3u);
    CHECK(fullReg.vehicleRegMatched);
    CHECK(fullReg.vehicleRegVa(mm::kRvaVehIdToInvComp) == 0x144E68150ull);
    CHECK(fullReg.vehicleRegVa(mm::kRvaModelItemKeysImpl) == 0x144AAFC20ull);
    CHECK(fullReg.vehicleRegVa(mm::kRvaInvRemoveItem) == 0x142EC0D10ull);

    // 2. DevMode + Story Lock gating for ActionType::RegisterCurrentVehicle
    FakeBridge bridge;
    FakeSubmodules subs;
    kuro::FeatureService service(bridge, &subs);
    kuro::MenuModel model;
    model.open = true;
    model.page = kuro::Page::ToolsUnlocks;

    // DevMode OFF: hidden on menu and refused even in free roam
    subs.devMode = false;
    bridge.story = {true, false, false};
    model.rebuild(service.snapshot());
    CHECK(model.rows.size() == 5u);
    service.apply({kuro::ActionType::RegisterCurrentVehicle, 0, -1, 0, 0.0f}, model);
    CHECK(subs.registerVehCalls == 0);
    CHECK(model.feedback.find("DevMode") != std::string::npos);

    // DevMode ON + Story Lock active (mission): row shows Blocked & disabled; action refused
    subs.devMode = true;
    bridge.story = {true, true, false};
    model.rebuild(service.snapshot());
    CHECK(model.rows.size() == 9u);
    CHECK(model.rows[6].label == "Register Current Car (Exp)");
    CHECK(model.rows[6].value == "Blocked");
    CHECK(!model.rows[6].enabled);
    service.apply({kuro::ActionType::RegisterCurrentVehicle, 0, -1, 0, 0.0f}, model);
    CHECK(subs.registerVehCalls == 0);
    CHECK(model.feedback.find("Story Lock blocked") != std::string::npos);

    // DevMode ON + Busy / Unavailable states disable row cleanly
    bridge.story = {true, false, false};
    subs.vehicleRegBusy = true;
    model.rebuild(service.snapshot());
    CHECK(model.rows[6].value == "Busy..." && !model.rows[6].enabled);
    subs.vehicleRegBusy = false;
    subs.vehicleRegReady = false;
    model.rebuild(service.snapshot());
    CHECK(model.rows[6].value == "Unavailable" && !model.rows[6].enabled);

    // DevMode ON + free roam + ready: executes cleanly
    subs.vehicleRegReady = true;
    model.rebuild(service.snapshot());
    CHECK(model.rows[6].value == "Write Slot 0" && model.rows[6].enabled);
    service.apply({kuro::ActionType::RegisterCurrentVehicle, 0, -1, 0, 0.0f}, model);
    CHECK(subs.registerVehCalls == 1);
    CHECK(model.feedback.find("Car registered (Exp)") != std::string::npos);

    // 3. Road vehicle class filter
    CHECK(kuro::isSupportedRoadVehicleClass(0));   // Compacts
    CHECK(kuro::isSupportedRoadVehicleClass(6));   // Sports
    CHECK(kuro::isSupportedRoadVehicleClass(8));   // Motorcycles
    CHECK(kuro::isSupportedRoadVehicleClass(18));  // Emergency
    CHECK(!kuro::isSupportedRoadVehicleClass(-1));
    CHECK(!kuro::isSupportedRoadVehicleClass(14)); // Boats
    CHECK(!kuro::isSupportedRoadVehicleClass(15)); // Helicopters
    CHECK(!kuro::isSupportedRoadVehicleClass(16)); // Planes
    CHECK(!kuro::isSupportedRoadVehicleClass(21)); // Trains

    // 4. pickVehicleCatalogItem: prefers verified currentVehItem, falls back to verified ItemDB candidate
    auto fakeModelLookup = [](uint32_t itemKey, uint64_t& modelOut) -> bool {
        if (itemKey == 0x207709B7u) { modelOut = 0x1122334455667788ull; return true; }
        if (itemKey == 0x1C50690Bu) { modelOut = 0xAABBCCDDEEFF0011ull; return true; }
        return false;
    };
    CHECK(kuro::pickVehicleCatalogItem(0x207709B7u, {0x1C50690Bu}, 0x1122334455667788ull, fakeModelLookup) == 0x207709B7u);
    CHECK(kuro::pickVehicleCatalogItem(0u, {0xDEADBEEFu, 0x1C50690Bu}, 0xAABBCCDDEEFF0011ull, fakeModelLookup) == 0x1C50690Bu);
    CHECK(kuro::pickVehicleCatalogItem(0x1C50690Bu, {0xDEADBEEFu}, 0x1122334455667788ull, fakeModelLookup) == 0u);

    // 5. planVehicleRegStep multi-phase state machine
    kuro::VehicleRegSession sess{};
    sess.targetItemHash = 0x207709B7u;
    sess.mods.push_back({0xAAA10001u, 0x11110001u, false, 0xFFFFFFFFu});
    sess.mods.push_back({0xAAA20002u, 0x22220002u, false, 0xFFFFFFFFu});

    // 5a. Missing personal container -> fail closed
    {
        kuro::PersonalVehicleSlotState tree{};
        const auto p = kuro::planVehicleRegStep(tree, sess);
        CHECK(p.failed && !p.finished);
    }

    // 5b. Occupied slot 0 with old car -> submit remove once, then wait
    {
        kuro::PersonalVehicleSlotState tree{};
        tree.inventoryLoaded = true;
        tree.personalFound   = true;
        tree.personalGuidLo  = 0x1111ull;
        tree.personalGuidHi  = 0x2222ull;
        tree.slot0Found      = true;
        tree.slot0ItemHash   = 0xD5F56270u; // old starter car
        tree.slot0GuidLo     = 0x3333ull;
        tree.slot0GuidHi     = 0x4444ull;

        const auto p1 = kuro::planVehicleRegStep(tree, sess);
        CHECK(!p1.failed && !p1.finished && p1.submitRemoveOldSlot0 && p1.oldSlot0ItemHash == 0xD5F56270u);

        sess.removeSubmitted = true;
        const auto p2 = kuro::planVehicleRegStep(tree, sess);
        CHECK(!p2.failed && !p2.finished && !p2.submitRemoveOldSlot0 && !p2.submitAddVehicle);
    }

    // 5c. Empty slot 0 -> submit add vehicle once, then wait
    {
        kuro::PersonalVehicleSlotState tree{};
        tree.inventoryLoaded = true;
        tree.personalFound   = true;
        tree.personalGuidLo  = 0x1111ull;
        tree.personalGuidHi  = 0x2222ull;

        const auto p1 = kuro::planVehicleRegStep(tree, sess);
        CHECK(!p1.failed && !p1.finished && p1.submitAddVehicle);

        sess.addVehSubmitted = true;
        const auto p2 = kuro::planVehicleRegStep(tree, sess);
        CHECK(!p2.failed && !p2.finished && !p2.submitAddVehicle);
    }

    // 5d. Materialized target vehicle -> submit trunk + both mods; once present -> finished
    {
        kuro::PersonalVehicleSlotState tree{};
        tree.inventoryLoaded = true;
        tree.personalFound   = true;
        tree.personalGuidLo  = 0x1111ull;
        tree.personalGuidHi  = 0x2222ull;
        tree.slot0Found      = true;
        tree.slot0ItemHash   = 0x207709B7u;
        tree.slot0GuidLo     = 0x5555ull;
        tree.slot0GuidHi     = 0x6666ull;

        const auto p1 = kuro::planVehicleRegStep(tree, sess);
        CHECK(!p1.failed && !p1.finished && p1.submitAddTrunk && p1.submitModIndices.size() == 2u);

        // Idempotent partial state: trunk + mod 0 present, mod 1 still missing
        tree.slot0ChildSlots = {kuro::kSlotIdTrunk, 0x11110001u};
        sess.trunkSubmitted = true;
        sess.mods[0].submitted = true;
        sess.modsSubmittedCount = 1u;
        const auto p2 = kuro::planVehicleRegStep(tree, sess);
        CHECK(!p2.failed && !p2.finished && !p2.submitAddTrunk &&
              p2.submitModIndices.size() == 1u && p2.submitModIndices[0] == 1u);

        // All children present -> finished
        tree.slot0ChildSlots.push_back(0x22220002u);
        const auto p3 = kuro::planVehicleRegStep(tree, sess);
        CHECK(!p3.failed && p3.finished);
    }

    // 6. Fake-host native ABI cell-layout test for all 7 new VehicleReg natives
    struct RegMockState {
        kuro::EntityHandle16 veh{0x5005ull, 0x6006ull};
        bool stolenOk     = false;
        bool ownedOk      = false;
        bool missionOk    = false;
        bool storedOk     = false;
        bool modelFromOk  = false;
        bool modSlotOk    = false;
        bool curVehItemOk = false;
    };
    static RegMockState g_regMock{};
    g_regMock = {};

    auto regQueryCap = [](void*, vise_str_view_t cap, int32_t* out) -> vise_status_t {
        if (!out) return VISE_ERR_INTERNAL;
        const std::string_view sv(cap.data ? cap.data : "", cap.len);
        *out = (sv == "natives") ? 1 : 0;
        return VISE_OK;
    };
    auto regResolve = [](void*, vise_str_view_t, uint64_t*) -> vise_status_t {
        return VISE_ERR_NOT_FOUND;
    };
    auto regInvoke = [](void*, uint64_t hash, vise_native_ctx_v1* ctx) -> vise_status_t {
        if (!ctx) return VISE_ERR_INTERNAL;
        if (hash == kuro::kNatVehSetIsStolen) {
            g_regMock.stolenOk = (ctx->arg_count == 3u &&
                                  ctx->args[0] == g_regMock.veh.lo &&
                                  ctx->args[1] == g_regMock.veh.hi &&
                                  ctx->args[2] == 0ull);
            ctx->return_count = 0u;
            return VISE_OK;
        }
        if (hash == kuro::kNatVehSetHasBeenOwnedByPlayer) {
            g_regMock.ownedOk = (ctx->arg_count == 3u &&
                                 ctx->args[0] == g_regMock.veh.lo &&
                                 ctx->args[1] == g_regMock.veh.hi &&
                                 ctx->args[2] == 1ull);
            ctx->return_count = 0u;
            return VISE_OK;
        }
        if (hash == kuro::kNatEntSetAsMissionEntity) {
            g_regMock.missionOk = (ctx->arg_count == 4u &&
                                   ctx->args[0] == g_regMock.veh.lo &&
                                   ctx->args[1] == g_regMock.veh.hi &&
                                   ctx->args[2] == 1ull &&
                                   ctx->args[3] == 1ull);
            ctx->return_count = 0u;
            return VISE_OK;
        }
        if (hash == kuro::kNatVehAddToStoredStates) {
            g_regMock.storedOk = (ctx->arg_count == 3u &&
                                  ctx->args[0] == g_regMock.veh.lo &&
                                  ctx->args[1] == g_regMock.veh.hi &&
                                  ctx->args[2] == 1ull);
            ctx->returns[0]   = 0x91FBB2B0ull;
            ctx->return_count = 1u;
            return VISE_OK;
        }
        if (hash == kuro::kNatVehGetModelFromItem) {
            g_regMock.modelFromOk = (ctx->arg_count == 1u && ctx->args[0] == 0x207709B7ull);
            ctx->returns[0]       = 0x00000000AABBCCDDull;
            ctx->return_count     = 1u;
            return VISE_OK;
        }
        if (hash == kuro::kNatVehGetModItemSlot) {
            g_regMock.modSlotOk = (ctx->arg_count == 1u && ctx->args[0] == 0xAAA10001ull);
            ctx->returns[0]     = 0x11110001ull;
            ctx->return_count   = 1u;
            return VISE_OK;
        }
        if (hash == kuro::kNatVehGetCurrentVehicleItem) {
            g_regMock.curVehItemOk = (ctx->arg_count == 2u &&
                                      ctx->args[0] == g_regMock.veh.lo &&
                                      ctx->args[1] == g_regMock.veh.hi);
            ctx->returns[0]        = 0x207709B7ull;
            ctx->return_count      = 1u;
            return VISE_OK;
        }
        return VISE_ERR_NOT_FOUND;
    };

    vise_host_api_v1 regHost{};
    regHost.size                = sizeof(vise_host_api_v1);
    regHost.abi_major           = VISE_ABI_MAJOR;
    regHost.abi_minor           = VISE_ABI_MINOR;
    regHost.query_capability    = regQueryCap;
    regHost.resolve_native_name = regResolve;
    regHost.invoke_native       = regInvoke;

    kuro::VehicleRegController ctrl(&regHost);
    ctrl.ensureProbed();
    CHECK(ctrl.isProbed());
    CHECK(ctrl.callSetVehicleIsStolen(g_regMock.veh, false) && g_regMock.stolenOk);
    CHECK(ctrl.callSetVehicleHasBeenOwned(g_regMock.veh, true) && g_regMock.ownedOk);
    CHECK(ctrl.callSetEntityAsMissionEntity(g_regMock.veh, true, true) && g_regMock.missionOk);
    uint32_t stateId = 0u;
    CHECK(ctrl.callAddVehicleToStoredStates(g_regMock.veh, true, stateId) && g_regMock.storedOk && stateId == 0x91FBB2B0u);
    uint64_t modelOut = 0u;
    CHECK(ctrl.callGetVehicleModelFromItem(0x207709B7u, modelOut) && g_regMock.modelFromOk && modelOut == 0xAABBCCDDull);
    uint32_t slotOut = 0u;
    CHECK(ctrl.callGetVehicleModItemSlot(0xAAA10001u, slotOut) && g_regMock.modSlotOk && slotOut == 0x11110001u);
    uint32_t curItemOut = 0u;
    CHECK(ctrl.callGetCurrentVehicleItem(g_regMock.veh, curItemOut) && g_regMock.curVehItemOk && curItemOut == 0x207709B7u);

    // 7. Report formatter smoke test
    sess.phase         = kuro::VehicleRegPhase::Completed;
    sess.storedStateId = 0x91FBB2B0u;
    sess.setStolenOk   = true;
    sess.setOwnedOk    = true;
    sess.setMissionOk  = true;
    sess.summary       = "Car registered (Exp): item=0x207709B7";
    const std::string regRep = kuro::formatVehicleRegReport(sess);
    CHECK(regRep.find("phase=Completed") != std::string::npos);
    CHECK(regRep.find("targetCatalogItem=0x207709B7") != std::string::npos);
    CHECK(regRep.find("storedStateId=0x91FBB2B0") != std::string::npos);
    CHECK(regRep.find("item=0xAAA10001 slot=0x11110001") != std::string::npos);
}

void testWin98UiOverhaulHelpers() {
    // 1. Rotating 9-emote index cycles deterministically at kKuroEmoteRotateIntervalMs (6000ms)
    CHECK(kuro::computeBannerEmoteIndex(0u, 0u) == 0u);
    CHECK(kuro::computeBannerEmoteIndex(5999u, 0u) == 0u);
    CHECK(kuro::computeBannerEmoteIndex(6000u, 0u) == 1u);
    CHECK(kuro::computeBannerEmoteIndex(6000u * 9u, 0u) == 0u);
    CHECK(kuro::computeBannerEmoteIndex(0u, 3u) == 3u);
    for (uint32_t i = 0u; i < kuro::kKuroEmoteCount; ++i) {
        const char* cap = kuro::lookupKuroEmoteCaption(i);
        CHECK(cap != nullptr && cap[0] != '\0');
    }

    // 2. Deterministic Grifchan tripcode, timestamp, hit counter, and Kuro row blurbs
    const std::string t1 = kuro::formatPostTripcode("HomeCriminal Profile");
    const std::string t2 = kuro::formatPostTripcode("HomeCriminal Profile");
    const std::string t3 = kuro::formatPostTripcode("HomeFocus");
    CHECK(t1.size() == 7u && t1[0] == '!' && t1 == t2 && t1 != t3);
    CHECK(kuro::formatPostTimestamp("Criminal Profile", 0, 0).rfind("12/12 ", 0) == 0);
    CHECK(kuro::formatHitCounterDigits(480u) == "000480");
    CHECK(kuro::formatHitCounterDigits(1000480u) == "000480");
    CHECK(kuro::lookupKuroRowBlurb(kuro::Page::Home, "No Forced Cam", "fallback") == "the camera is drunk. i fix it.");
    CHECK(kuro::lookupKuroRowBlurb(kuro::Page::ToolsUnlocks, "Register Current Car (Exp)", "fallback").find("slot 0") != std::string::npos);
    CHECK(kuro::lookupKuroRowBlurb(kuro::Page::Home, "Unknown Row", "my fallback") == "my fallback");

    // 3. 4x4 ordered Bayer 256/16-bit dithered gradient produces valid 6-level quantized RGB colors
    //    and actually dithers across neighboring 2x2 pixel blocks at mid-gradient t = 0.5
    const kuro::RgbColor c0{216, 41, 76};
    const kuro::RgbColor c1{31, 63, 191};
    bool sawDistinctMidPixels = false;
    const kuro::RgbColor refMid = kuro::sampleBayerDitheredGradient(0, 0, c0, c1, 0.5f, 2);
    for (int y = 0; y < 8; y += 2) {
        for (int x = 0; x < 8; x += 2) {
            const kuro::RgbColor p = kuro::sampleBayerDitheredGradient(x, y, c0, c1, 0.5f, 2);
            CHECK(p.r % 51u == 0u && p.g % 51u == 0u && p.b % 51u == 0u);
            if (!(p == refMid)) sawDistinctMidPixels = true;
            // Verify 2x2 pixel block consistency
            const kuro::RgbColor pSame = kuro::sampleBayerDitheredGradient(x + 1, y + 1, c0, c1, 0.5f, 2);
            CHECK(p == pSame);
        }
    }
    CHECK(sawDistinctMidPixels);

    // 4. OverlaySnapshotTracker detects emoteIndex, storyLock, and hitCounter updates cleanly
    kuro::OverlaySnapshotTracker tracker;
    kuro::OverlaySnapshot snap{};
    snap.open = true;
    snap.emoteIndex = 0u;
    snap.hitCounter = 480u;
    CHECK(tracker.submit(snap));
    CHECK(!tracker.submit(snap));
    snap.emoteIndex = 1u;
    CHECK(tracker.submit(snap));
    snap.storyLock = false;
    CHECK(tracker.submit(snap));
    snap.hitCounter = 481u;
    CHECK(tracker.submit(snap));
}

void testCriminalProfileSyncAndClarity() {
    // Verify preset scores match Kerosene / 1.0.2.1 bands
    CHECK(kuro::MenuModel::presetScoreForProfile(0) == 0.0f);
    CHECK(kuro::MenuModel::presetScoreForProfile(1) == -26.0f);
    CHECK(kuro::MenuModel::presetScoreForProfile(2) == -56.0f);
    CHECK(kuro::MenuModel::presetScoreForProfile(3) == -85.0f);

    FakeBridge bridge;
    bridge.story = {true, false, false};
    bridge.chars[0] = {true, 0, 0.0f, 0, false};     // Jason Professional (0)
    bridge.chars[1] = {true, 1, -28.0f, 0, false};   // Lucia Hardened (-28, like 70% save)
    FakeSubmodules subs;
    kuro::FeatureService service(bridge, &subs);
    kuro::MenuModel model;
    model.open = true;
    model.page = kuro::Page::Criminal;

    // 1. Opening Criminal Profile MUST sync scorePick from live score (never stuck at 0!)
    model.rebuild(service.snapshot());
    CHECK(model.profilePick[0] == 0 && model.scorePick[0] == 0.0f);
    CHECK(model.profilePick[1] == 1 && model.scorePick[1] == -28.0f);
    CHECK(model.rows[3].value == "Hardened");
    CHECK(model.rows[4].value == "-28 (Hardened)");

    // 2. Setting Jason's Profile to Hardened immediately syncs Jason's scorePick to -26
    service.apply({kuro::ActionType::SetProfile, static_cast<int>(kuro::Page::Criminal), 0, 1, 0.0f}, model);
    CHECK(bridge.chars[0].profile == 1 && bridge.chars[0].score == -26.0f);
    CHECK(model.profilePick[0] == 1 && model.scorePick[0] == -26.0f);
    CHECK(model.feedback.find("Hardened") != std::string::npos && model.feedback.find("-26") != std::string::npos);
    model.rebuild(service.snapshot());
    CHECK(model.rows[0].value == "Hardened");
    CHECK(model.rows[1].value == "-26 (Hardened)");

    // 3. Setting Lucia's Score to -75 immediately syncs Lucia's profilePick to Psycho (3)
    service.apply({kuro::ActionType::SetScore, static_cast<int>(kuro::Page::Criminal), 1, 0, -75.0f}, model);
    CHECK(bridge.chars[1].profile == 3 && bridge.chars[1].score == -75.0f);
    CHECK(model.profilePick[1] == 3 && model.scorePick[1] == -75.0f);
    CHECK(model.feedback.find("-75") != std::string::npos && model.feedback.find("Psycho") != std::string::npos);
    model.rebuild(service.snapshot());
    CHECK(model.rows[3].value == "Psycho");
    CHECK(model.rows[4].value == "-75 (Psycho)");

    // 4. Setting Lucia to Irredeemable sets condition=3 while preserving score=-75
    service.apply({kuro::ActionType::SetProfile, static_cast<int>(kuro::Page::Criminal), 1, 4, 0.0f}, model);
    CHECK(bridge.chars[1].profile == 4 && bridge.chars[1].condition == 3 && bridge.chars[1].score == -75.0f);
    CHECK(model.profilePick[1] == 4 && model.scorePick[1] == -75.0f);
    CHECK(model.feedback.find("Irredeemable") != std::string::npos && model.feedback.find("condition 3") != std::string::npos);
    model.rebuild(service.snapshot());
    CHECK(model.rows[3].value == "Irredeemable");
    CHECK(model.rows[4].value == "-75 (Psycho)");

    // 5. Locking an Irredeemable character restores BOTH condition=3 AND score=-75 if either drifts
    service.apply({kuro::ActionType::ToggleLock, static_cast<int>(kuro::Page::Criminal), 1, 0, 0.0f}, model);
    bridge.chars[1].condition = 0;
    bridge.chars[1].score = -20.0f;
    bridge.chars[1].profile = 1;
    service.tick(2.0);
    CHECK(bridge.chars[1].condition == 3 && bridge.chars[1].profile == 4 && bridge.chars[1].score == -75.0f);

    // Unlock Lucia, then setting score to -25 clears Irredeemable back to Hardened
    service.apply({kuro::ActionType::ToggleLock, static_cast<int>(kuro::Page::Criminal), 1, 0, 0.0f}, model);
    service.apply({kuro::ActionType::SetScore, static_cast<int>(kuro::Page::Criminal), 1, 0, -25.0f}, model);
    CHECK(bridge.chars[1].condition == 0 && bridge.chars[1].profile == 1 && bridge.chars[1].score == -25.0f);
    CHECK(model.profilePick[1] == 1 && model.scorePick[1] == -25.0f);

    // 6. Unapplied Left/Right edit shows "(live: ...)" / "| live ..." so pending vs live is unmistakable
    model.rebuild(service.snapshot());
    model.selected = 4; // Lucia - Score (-25)
    (void)model.handle({false, false, false, false, true, false, false}); // Left -> -26
    CHECK(model.scorePick[1] == -26.0f);
    model.rebuild(service.snapshot());
    CHECK(model.rows[4].value == "-26 (Hardened) | live -25");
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
    testHotwireAndUnlocks();
    testPlayerControlVehiclePrioritySemantics();
    testDevModeAndCameraDiagnostics();
    testPlayerControlActivateHoldAndToggle();
    testRollingCameraAutoGrab();
    testCameraFixV02ConfigRingAndContextFormat();
    testVehicleInfoDumpAndSplitTier();
    testExperimentalVehicleRegistration();
    testWin98UiOverhaulHelpers();
    testCriminalProfileSyncAndClarity();
    std::cout << checks << " checks, " << failures << " failures\n";
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
