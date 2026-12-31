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
#include "paynspray_diag.h"
#include "pc2/loader_guard.h"
#include "pc2_fake_game.h"
#include "target_image.h"
#include "unlocks.h"
#include "vehicle_diag.h"
#include "vehicle_reg.h"
#include "vehicle_reg_pns.h"
#include "vehicle_reg_pns_dev.h"

#include <windows.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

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
    bool cameraTraceEnabled = false;
    bool paynSprayTraceEnabled = false;
    bool unlockTraceEnabled = false;
    bool vehicleDiagEnabled = false;
    bool camDiagReady = true;
    bool camTraceRecording = false;
    bool camAutoGrab = false;
    bool camRollingArmed = true;
    std::string cameraDumpKeyLabel{};
    std::string paynSprayObsKeyLabel{};
    std::string phoneTraceKeyLabel{};
    std::string combatTraceKeyLabel = "O";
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
        v.cameraTraceEnabled      = devMode && cameraTraceEnabled;
        v.cameraDiagReady         = camDiagReady;
        v.cameraTraceRecording    = camTraceRecording;
        v.cameraAutoGrab          = camAutoGrab;
        v.cameraRollingArmed      = devMode && cameraTraceEnabled && camRollingArmed;
        v.cameraTraceRemainingSec = camTraceRecording ? 11u : 0u;
        v.cameraDumpKeyLabel      = cameraDumpKeyLabel;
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

    bool toggleCameraFixSuppressCombat(std::string& feedbackOut) override {
        cfCfg.suppressCombatCam = !cfCfg.suppressCombatCam;
        feedbackOut = "Toggled combat";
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

    // Persisted menu toggles: record every save request (stand-in for the KuroMDRenu.ini write).
    int persistCalls = 0;
    std::vector<kuro::PersistedSetting> persisted;
    bool persistShouldSucceed = true;
    bool persistMenuSetting(kuro::PersistedSetting setting) override {
        ++persistCalls;
        persisted.push_back(setting);
        return persistShouldSucceed;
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
        v.vehicleRegPnsReady      = vehicleRegPnsReady;
        v.vehicleRegPnsBusy       = vehicleRegPnsBusy;
        v.vehicleRegPnsFaulted    = vehicleRegPnsFaulted;
        v.vehicleRegPnsDevReady   = vehicleRegPnsDevReady;
        v.vehicleRegPnsDevBusy    = vehicleRegPnsDevBusy;
        v.vehicleRegPnsDevFaulted = vehicleRegPnsDevFaulted;
        v.unlockTraceEnabled    = devMode && unlockTraceEnabled;
        v.vehicleDiagEnabled    = devMode && vehicleDiagEnabled;
        v.paynSprayTraceEnabled = devMode && paynSprayTraceEnabled;
        v.paynSprayObsReady     = paynSprayObsReady;
        v.paynSprayObsActive    = paynSprayObsActive;
        v.paynSprayObsElapsedS  = paynSprayObsActive ? 14u : 0u;
        v.paynSprayObsEvents    = paynSprayObsActive ? 7u : 0u;
        v.paynSprayObsKeyLabel  = paynSprayObsKeyLabel;
        v.phoneTraceOptIn       = devMode && phoneTraceOptIn;
        v.phoneTraceActive      = phoneTraceActive;
        v.phoneDndArmed         = phoneDndArmed;
        v.phoneDndActive        = phoneDndActive;
        v.phoneDndPending       = phoneDndPending;
        v.phoneDndFaulted       = phoneDndFaulted;
        v.phoneTraceCapturing   = phoneTraceCapturing;
        v.phoneTraceAutoGrab    = phoneAutoGrab;
        v.phoneDndEnabled       = phoneDnd && phoneDndArmed;
        v.phoneTraceRemSec      = phoneTraceCapturing ? 9u : 0u;
        v.phoneTraceSitesOk     = phoneTraceActive ? 3u : 0u;
        v.phoneTraceSitesTotal  = 3u;
        v.phoneDndBlockedCount  = phoneDndBlockedCount;
        v.phoneTraceKeyLabel    = phoneTraceKeyLabel;
        v.phoneDndError         = phoneDndError;
        v.combatTraceOptIn      = devMode && combatTraceOptIn;
        v.combatTraceActive     = combatTraceActive;
        v.combatTraceAutoGrab   = combatAutoGrab;
        v.combatTraceCapturing  = combatTraceCapturing;
        v.combatTraceRemSec     = combatTraceCapturing ? 8u : 0u;
        v.combatTraceSitesOk    = combatTraceActive ? 10u : 0u;
        v.combatTraceSitesTotal = 10u;
        v.combatTraceKeyLabel   = combatTraceKeyLabel;
        v.viseTracerAvailable   = viseTracerAvailable;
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

    bool vehicleRegPnsReady = true;
    bool vehicleRegPnsBusy = false;
    bool vehicleRegPnsFaulted = false;
    bool vehicleRegPnsDevReady = true;
    bool vehicleRegPnsDevBusy = false;
    bool vehicleRegPnsDevFaulted = false;
    int registerVehPnsCalls = 0;
    int registerVehPnsDevCalls = 0;
    bool registerCurrentVehiclePns(std::string& feedbackOut) override {
        ++registerVehPnsCalls;
        feedbackOut = "Car registered (Game PnS): item=0x207709B7";
        return true;
    }
    bool registerCurrentVehiclePnsDev(std::string& feedbackOut) override {
        ++registerVehPnsDevCalls;
        feedbackOut = "Car registered (High-End): item=0x207709B7";
        return true;
    }

    bool paynSprayObsReady = true;
    bool paynSprayObsActive = false;
    bool viseTracerAvailable = true;
    int pnsToggleCalls = 0;
    bool togglePaynSprayObserver(std::string& feedbackOut) override {
        ++pnsToggleCalls;
        paynSprayObsActive = !paynSprayObsActive;
        feedbackOut = paynSprayObsActive ? "Pay 'n' Spray observer ACTIVE" : "Saved KuroPaynSprayTrace_test.txt";
        return true;
    }

    bool phoneTraceOptIn = false;
    bool phoneTraceActive = true;
    bool combatTraceOptIn = false;
    bool combatTraceActive = false;
    bool combatTraceCapturing = false;
    bool combatAutoGrab = true;
    int combatGrabCalls = 0;
    int combatAutoGrabToggleCalls = 0;
    bool phoneDndArmed = true;
    bool phoneDndActive = false;
    bool phoneDndPending = false;
    bool phoneDndFaulted = false;
    bool phoneTraceCapturing = false;
    bool phoneAutoGrab = true;
    bool phoneDnd = false;
    uint64_t phoneDndBlockedCount = 0u;
    std::string phoneDndError{};
    int phoneGrabCalls = 0;
    int phoneAutoGrabToggleCalls = 0;
    int phoneDndToggleCalls = 0;
    bool triggerPhoneTraceGrab(std::string& feedbackOut) override {
        ++phoneGrabCalls;
        phoneTraceCapturing = true;
        feedbackOut = "Phone Trace grabbing (-10s..+15s)";
        return true;
    }
    bool togglePhoneAutoGrab(std::string& feedbackOut) override {
        ++phoneAutoGrabToggleCalls;
        phoneAutoGrab = !phoneAutoGrab;
        feedbackOut = phoneAutoGrab ? "Phone Auto-Grab ON" : "Phone Auto-Grab OFF";
        return true;
    }
    bool triggerCombatTraceGrab(std::string& feedbackOut) override {
        ++combatGrabCalls;
        combatTraceCapturing = true;
        feedbackOut = "Combat Trace V2 grabbing (-10s..+15s)";
        return true;
    }
    bool toggleCombatAutoGrab(std::string& feedbackOut) override {
        ++combatAutoGrabToggleCalls;
        combatAutoGrab = !combatAutoGrab;
        feedbackOut = combatAutoGrab ? "Combat Auto-Grab ON" : "Combat Auto-Grab OFF";
        return true;
    }
    bool togglePhoneDnd(std::string& feedbackOut) override {
        ++phoneDndToggleCalls;
        phoneDnd = !phoneDnd;
        feedbackOut = phoneDnd ? "Do Not Disturb ON" : "Do Not Disturb OFF";
        return true;
    }

    bool queryDevMode() const noexcept override { return devMode; }
    bool queryCameraTraceEnabled() const noexcept override { return devMode && cameraTraceEnabled; }
    bool queryPaynSprayTraceEnabled() const noexcept override { return devMode && paynSprayTraceEnabled; }
    bool queryPhoneTraceEnabled() const noexcept override { return devMode && phoneTraceOptIn; }
    bool queryCombatTraceEnabled() const noexcept override { return devMode && combatTraceOptIn; }
    bool queryUnlockTraceEnabled() const noexcept override { return devMode && unlockTraceEnabled; }
    bool queryVehicleDiagEnabled() const noexcept override { return devMode && vehicleDiagEnabled; }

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

void testMenuActionGuard() {
    struct PadHost {
        bool live = false;
        bool fail = false;
        uint64_t resolved = 0xF863094301664992ull;
        int probes = 0;
        int calls = 0;
        bool valid = true;
        std::set<uint64_t> gameplay;
        std::set<uint64_t> frontend;
    } pad;
    vise_host_api_v1 api{};
    api.size = sizeof(api);
    api.abi_major = 1;
    api.abi_minor = 7;
    api.ctx = &pad;
    api.query_capability = [](void* user, vise_str_view_t cap, int32_t* out) -> vise_status_t {
        *out = static_cast<PadHost*>(user)->live && std::string_view(cap.data, cap.len) == "natives";
        return VISE_OK;
    };
    api.resolve_native_name = [](void* user, vise_str_view_t name, uint64_t* out) -> vise_status_t {
        auto& mock = *static_cast<PadHost*>(user);
        ++mock.probes;
        if (std::string_view(name.data, name.len) != "PAD::DISABLE_CONTROL_ACTION") return VISE_ERR_NOT_FOUND;
        *out = mock.resolved;
        return VISE_OK;
    };
    api.invoke_native = [](void* user, uint64_t id, vise_native_ctx_v1* call) -> vise_status_t {
        auto& mock = *static_cast<PadHost*>(user);
        ++mock.calls;
        if (mock.fail) return VISE_ERR_UNAVAILABLE;
        const auto group = call->args[0];
        if (id != 0xF863094301664992ull || call->arg_count != 3 || call->args[2] != 1 ||
            (group != 0 && group != 2)) mock.valid = false;
        (group == 0 ? mock.gameplay : mock.frontend).insert(call->args[1]);
        return VISE_OK;
    };

    const vise::Host host(&api);
    mm::MenuActionGuard guard;
    guard.update(true);
    guard.probe(host);
    guard.update(true);
    CHECK(pad.probes == 0 && pad.calls == 0);
    pad.live = true;
    guard.update(true);
    CHECK(pad.calls == 0); // Still unprobed.
    auto missing = api;
    missing.resolve_native_name = nullptr;
    guard.probe(vise::Host(&missing));
    guard.update(true);
    CHECK(pad.calls == 0);
    ++pad.resolved;
    guard.probe(host);
    guard.update(true);
    CHECK(pad.probes == 1 && pad.calls == 0);
    --pad.resolved;
    guard.probe(host);
    guard.update(false);
    CHECK(pad.probes == 2 && pad.calls == 0);

    // Independent 0.6.2+ action hashes, including INPUT_PHONE (0x4CF871D0),
    // INPUT_FRONTEND_PAUSE (0xD35E3D07 -> computed via JOAAT), and INPUT_FRONTEND_PAUSE_ALTERNATE.
    auto joaat = [](std::string_view name) -> uint32_t {
        uint32_t h = 0;
        for (char c : name) {
            h += static_cast<uint32_t>(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
            h += h << 10;
            h ^= h >> 6;
        }
        h += h << 3;
        h ^= h >> 11;
        return h + (h << 15);
    };
    const uint32_t hPause    = joaat("INPUT_FRONTEND_PAUSE");
    const uint32_t hPauseAlt = joaat("INPUT_FRONTEND_PAUSE_ALTERNATE");
    const uint32_t hCancelFe = joaat("INPUT_FRONTEND_CANCEL");
    const uint32_t hCancelGm = joaat("INPUT_GAME_MENU_CANCEL");
    const std::set<uint64_t> expected{
        0x911CB09E, 0x4403F97F, 0xAD7FCC5B, 0x65F9EC5B, 0x43DBF61F, 0x308588E6,
        0xFBD7B3E6, 0xCBD5B26E, 0x110AD1D2, 0x6319DB71, 0x05CA7C52, 0xA65EBAB4,
        0xDEB34313, 0xC7B5340A, 0x156F7119, 0x6DB8C62F, 0x7C0162C0, 0x4CF871D0,
        0xDD833287, 0x580C4473, 0xCEE12B50, 0xD9D0E1C0, 0x8FFC75D6, 0xCEFD9220,
        0xFEFAB9B4, 0x07CE1E61, 0xF84FA74F, 0x215BD5F2, 0x72C288E6, 0xE30CD707,
        0xAC4BD4F1, 0xB73BCA77, 0xD51B784F, 0xDE794E3E, 0xF4330038, 0xD7CAFCEF,
        0x63A0D258, 0x65D24C98, hPause, hPauseAlt,
    };
    guard.update(true);
    CHECK(pad.valid && pad.calls == 80);
    CHECK(pad.gameplay == expected && pad.frontend == expected);
    guard.update(true);
    CHECK(pad.calls == 160 && pad.probes == 2);
    guard.update(false);
    CHECK(pad.calls == 160 && !guard.backLatchActive()); // No explicit re-enable on normal close.

    // Post-close Esc/Backspace latch: keeps Pause & Cancel disabled for >= 260ms (covering
    // wrapper key-tap latches) and up to 450ms while held, then releases cleanly.
    static bool backKeyHeld = false;
    backKeyHeld = false;
    guard.setBackKeyDownProbe([]() noexcept { return backKeyHeld; });
    pad.gameplay.clear();
    pad.frontend.clear();
    const std::set<uint64_t> expectedPostClose{hPause, hPauseAlt, hCancelFe, hCancelGm};
    guard.update(false, 1000u, /*closedViaBack=*/true);
    CHECK(guard.backLatchActive() && pad.calls == 168);
    CHECK(pad.gameplay == expectedPostClose && pad.frontend == expectedPostClose);
    guard.update(false, 1259u, false); // still inside kBackLatchMinMs even after release
    CHECK(guard.backLatchActive() && pad.calls == 176);
    guard.update(false, 1260u, false); // past min window & released -> disarms
    CHECK(!guard.backLatchActive() && pad.calls == 176);
    // Held key extends suppression up to kBackLatchMaxMs (450ms)
    backKeyHeld = true;
    guard.update(false, 2000u, /*closedViaBack=*/true);
    CHECK(guard.backLatchActive() && pad.calls == 184);
    guard.update(false, 2449u, false);
    CHECK(guard.backLatchActive() && pad.calls == 192);
    guard.update(false, 2450u, false); // cap reached -> disarms even if key still held
    CHECK(!guard.backLatchActive() && pad.calls == 192);
    guard.setBackKeyDownProbe(nullptr);

    pad.live = false;
    guard.update(true);
    CHECK(pad.calls == 192);
    pad.live = true;
    pad.fail = true;
    guard.update(true);
    CHECK(pad.calls == 193); // Abort on first failure.
    pad.fail = false;
    guard.update(true);
    CHECK(pad.calls == 273);
    guard.shutdown();
    guard.update(true);
    CHECK(pad.calls == 273);
}

void testMenuInputRelease() {
    static uint16_t mask;
    mm::XInputSuppressor proxy;
    proxy.setCustomCallback([](uint16_t value) { mask = value; });
    proxy.update(true);
    CHECK(mask == 0x701Fu); // D-pad + Start + A/B/X
    proxy.update(false);
    CHECK(mask == 0);
    proxy.update(true);
    proxy.shutdown();
    CHECK(mask == 0);

    using KeyFn = SHORT(WINAPI*)(int);
    static bool heldEsc;
    static bool heldBack;
    heldEsc  = true;
    heldBack = false;
    KeyFn raw = [](int vk) -> SHORT {
        if (vk == VK_ESCAPE) return heldEsc  ? static_cast<SHORT>(0x8000) : 0;
        if (vk == VK_BACK)   return heldBack ? static_cast<SHORT>(0x8000) : 0;
        return static_cast<SHORT>(0x8000);
    };
    void* slot = reinterpret_cast<void*>(raw);
    mm::HostKeyIatGuard keys;
    CHECK(keys.installAtSlot(&slot));
    keys.updateInstalledState(true, VK_F11, 10, false);
    const auto read = reinterpret_cast<KeyFn>(slot);
    CHECK(read(VK_UP) == 0 && read(VK_RETURN) == 0 && read(VK_BACK) == 0 && read(VK_ESCAPE) == 0 && read(VK_F11) != 0);
    keys.updateInstalledState(false, VK_F11, 20, true);
    CHECK(read(VK_UP) != 0 && read(VK_ESCAPE) == 0 && read(VK_BACK) == 0);
    keys.updateInstalledState(false, VK_F11, 419, false);
    CHECK(keys.escLatchActive());
    keys.updateInstalledState(false, VK_F11, 420, false);
    CHECK(!keys.installed() && slot == reinterpret_cast<void*>(raw));
    CHECK(keys.installAtSlot(&slot));
    keys.updateInstalledState(true, VK_F11, 500, false);
    keys.updateInstalledState(false, VK_F11, 510, true);
    heldEsc  = false;
    heldBack = true; // Backspace still down -> latch remains armed until BOTH release
    CHECK(reinterpret_cast<KeyFn>(slot)(VK_ESCAPE) == 0 && keys.escLatchActive());
    heldBack = false;
    CHECK(reinterpret_cast<KeyFn>(slot)(VK_BACK) == 0 && !keys.escLatchActive());
    keys.updateInstalledState(false, VK_F11, 511, false);
    CHECK(!keys.installed() && slot == reinterpret_cast<void*>(raw));
}

// 1. Preserved Kuro v0.1.0 model tests (adapted to 5-page Home + Story Lock)
void testModel() {
    CHECK(kuro::KuroConfig{}.hotkey == VK_F11);
    CHECK(kuro::MenuModel{}.hotkeyLabel == "F11");
    CHECK(kuro::parseHotkey("bad") == VK_F11);
    CHECK(kuro::parseHotkey("F11") == VK_F11);
    CHECK(kuro::parseHotkey("F5") == VK_F5);
    CHECK(kuro::parseHotkey("F6") == VK_F6);
    CHECK(kuro::loadHotkey(std::filesystem::path(L"nonexistent_kuro_hotkey_check_404.ini")) == VK_F11);
    CHECK(!mm::shouldSuppressGameVk(VK_F11, true));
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
    // Criminal Profile and Restricted Areas are commented out (redundant with VISE): 7 active Home rows.
    CHECK(model.rows.size() == 7);
    CHECK(model.rows[0].label == "Focus");
    CHECK(model.rows[1].label == "PlayerControl");
    CHECK(model.rows[2].label == "No Forced Cam");
    CHECK(std::string(kuro::MenuModel::pageName(kuro::Page::CameraFix)) == "No Forced Cam");
    CHECK(model.rows[3].label == "Saved Vehicles");
    CHECK(model.rows[4].label == "Tools & Unlocks");
    CHECK(model.rows[5].label == "Story Lock");
    CHECK(model.rows[6].label == "Reload Config");

    // Disabled (redundant with VISE): Criminal & RestrictedAreas bounce cleanly back to Home.
    model.page = kuro::Page::Criminal;
    model.rebuild(availableView());
    CHECK(model.page == kuro::Page::Home);
    model.page = kuro::Page::RestrictedAreas;
    model.rebuild(availableView());
    CHECK(model.page == kuro::Page::Home);

    // Esc / Backspace back from subpage returns to Home, then closes from Home.
    model.open = true;
    model.page = kuro::Page::Focus;
    model.rebuild(availableView());
    auto action = model.handle({false, true, false, false, false, false, false});
    CHECK(model.open && model.page == kuro::Page::Home && action.type == kuro::ActionType::None);
    action = model.handle({false, true, false, false, false, false, false});
    CHECK(!model.open && action.type == kuro::ActionType::None);
    action = model.handle({false, false, false, false, false, false, true});
    CHECK(action.type == kuro::ActionType::None);

    // Navigate to active pages from Home
    model.open = true;
    model.page = kuro::Page::Home;
    model.rebuild(availableView());
    model.selected = 0;
    action = model.handle({false, false, false, false, false, false, true});
    CHECK(action.type == kuro::ActionType::OpenPage && action.page == static_cast<int>(kuro::Page::Focus));
    model.selected = 1;
    action = model.handle({false, false, false, false, false, false, true});
    CHECK(action.type == kuro::ActionType::OpenPage && action.page == static_cast<int>(kuro::Page::PlayerControl));
    model.selected = 2;
    action = model.handle({false, false, false, false, false, false, true});
    CHECK(action.type == kuro::ActionType::OpenPage && action.page == static_cast<int>(kuro::Page::CameraFix));
    model.selected = 3;
    action = model.handle({false, false, false, false, false, false, true});
    CHECK(action.type == kuro::ActionType::OpenPage && action.page == static_cast<int>(kuro::Page::SavedVehicles));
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

    // Disabled (redundant with VISE): Criminal Profile tick restoration & snapshot reads stay dormant.
    bridge.story = {true, false, false};
    bridge.focusEnabled = true;
    service.apply({kuro::ActionType::ToggleLock, 0, 0, 0, 0.0f}, model);
    bridge.chars[0].score = 10.0f;
    bridge.chars[0].profile = 0;
    const int writesBeforeDisabledTick = bridge.writes;
    service.tick(3.0);
    CHECK(bridge.writes == writesBeforeDisabledTick);
    service.apply({kuro::ActionType::ToggleLock, 0, 0, 0, 0.0f}, model);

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
    CHECK(!view.criminalAvailable); // Criminal Profile snapshot reads disabled while redundant with VISE.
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

// 7b. Automatic persistence of menu toggles: [Focus] parsing, reload merge, the action -> setting map,
//     canonical serialization round trip, and the surgical updater over INI text.

// A user INI with everything the surgical updater must preserve: UTF-8 BOM, CRLF endings, comments,
// blank lines, column alignment, inline comments, alias section/key names, legacy sections, a
// hand-set DevMode, tuned values, workshop IDs, and a hand-written `storyLock = false`.
const char* const kRichUserIni =
    "\xEF\xBB\xBF"
    "; Kuro MDRenu unified settings\r\n"
    "hotkey = F5 ; root copy\r\n"
    "\r\n"
    "[General]\r\n"
    "hotkey        = F7 ; menu key\r\n"
    "hotwireKey    = K ; remapped\r\n"
    "DevMode        = TRUE ; hand-set, must survive\r\n"
    "cameraDumpKey   = P\r\n"
    "paynSprayObsKey = NONE\r\n"
    "cameraAutoGrab  = no\r\n"
    "storyLock = false ; legacy wish, ignored\r\n"
    "\r\n"
    "[Player_Control]\r\n"
    "; alias section name\r\n"
    "enabled = 1\r\n"
    "activate = MMB\r\n"
    "activate_mode = hold ; alias key\r\n"
    "baseForce = 33.5\r\n"
    "\r\n"
    "[Ragdoll]\r\n"
    "releaseMode=blend_after_settle\r\n"
    "settleSpeed = 0.75\r\n"
    "\r\n"
    "[Vehicle]\r\n"
    "enabled = off\r\n"
    "vehicleForceType = 0\r\n"
    "\r\n"
    "[camera_fix]\r\n"
    "enabled                 = 0 ; default off\r\n"
    "suppressVehicleCam      = yes\r\n"
    "suppressCombatCam       = no\r\n"
    "exitActiveCinematics    = ON\r\n"
    "diagnostics             = off ; noisy\r\n"
    "\r\n"
    "[Unlocks]\r\n"
    "workshopIds = 0x1A2B3C4D, 0x5E6F7788\r\n"
    "setVisible  = true\r\n"
    "markPersist = false\r\n";

// Lines with their terminators kept, so line endings are compared too.
std::vector<std::string> splitKeepEnds(const std::string& text) {
    std::vector<std::string> out;
    std::size_t pos = 0u;
    while (pos < text.size()) {
        const std::size_t eol = text.find('\n', pos);
        if (eol == std::string::npos) {
            out.push_back(text.substr(pos));
            break;
        }
        out.push_back(text.substr(pos, eol - pos + 1u));
        pos = eol + 1u;
    }
    return out;
}

// Index of the only line that contains `needle` (CHECKs that it is unique; lines.size() when absent).
std::size_t findOnlyLine(const std::vector<std::string>& lines, const char* needle) {
    std::size_t found = lines.size();
    std::size_t hits  = 0u;
    for (std::size_t i = 0u; i < lines.size(); ++i) {
        if (lines[i].find(needle) == std::string::npos) continue;
        found = i;
        ++hits;
    }
    CHECK(hits == 1u);
    return found;
}

// `line` with its value token swapped: the expected result of a surgical rewrite.
std::string withValue(const std::string& line, const char* oldValue, const char* newValue) {
    const std::size_t at = line.find(oldValue);
    CHECK(at != std::string::npos);
    return line.substr(0u, at) + newValue + line.substr(at + std::strlen(oldValue));
}

// The value of the first line that starts with `key = value` in INI text (inline comment and spacing removed).
std::string iniLineValue(const std::string& text, const char* key) {
    const std::size_t at = text.find(std::string("\n") + key);
    CHECK(at != std::string::npos);
    const std::size_t eol = text.find('\n', at + 1u);
    const std::string line = text.substr(at + 1u, (eol == std::string::npos) ? std::string::npos : eol - at - 1u);
    const std::size_t eq = line.find('=');
    CHECK(eq != std::string::npos);
    std::string value = line.substr(eq + 1u);
    const std::size_t comment = value.find(';');
    if (comment != std::string::npos) value.resize(comment);
    const std::size_t first = value.find_first_not_of(" \t\r");
    if (first == std::string::npos) return std::string();
    const std::size_t last = value.find_last_not_of(" \t\r");
    return value.substr(first, last - first + 1u);
}

// Independent copy of the setting -> field mapping, used as the expected result.
void copyPersistedValue(kuro::KuroConfig& dst, kuro::PersistedSetting setting, const kuro::KuroConfig& src) {
    switch (setting) {
    case kuro::PersistedSetting::CriminalJasonLock:          dst.jasonLock = src.jasonLock; break;
    case kuro::PersistedSetting::CriminalLuciaLock:          dst.luciaLock = src.luciaLock; break;
    case kuro::PersistedSetting::UnlimitedFocus:             dst.unlimitedFocus = src.unlimitedFocus; break;
    case kuro::PersistedSetting::PlayerControlEnabled:       dst.playerControlEnabled = src.playerControlEnabled; break;
    case kuro::PersistedSetting::PlayerControlVehicle:       dst.playerControl.vehicleEnabled = src.playerControl.vehicleEnabled; break;
    case kuro::PersistedSetting::PlayerControlActivateMode:  dst.playerControl.activateMode = src.playerControl.activateMode; break;
    case kuro::PersistedSetting::PlayerControlReleaseMode:   dst.playerControl.releaseMode = src.playerControl.releaseMode; break;
    case kuro::PersistedSetting::NoForcedCamEnabled:         dst.cameraFix.enabled = src.cameraFix.enabled; break;
    case kuro::PersistedSetting::NoForcedCamSuppressVehicle: dst.cameraFix.suppressVehicleCam = src.cameraFix.suppressVehicleCam; break;
    case kuro::PersistedSetting::NoForcedCamSuppressCombat:  dst.cameraFix.suppressCombatCam = src.cameraFix.suppressCombatCam; break;
    case kuro::PersistedSetting::NoForcedCamExitCinematics:  dst.cameraFix.exitActiveCinematics = src.cameraFix.exitActiveCinematics; break;
    case kuro::PersistedSetting::NoForcedCamDiagnostics:     dst.cameraFix.diagnostics = src.cameraFix.diagnostics; break;
    case kuro::PersistedSetting::PhoneDnd:                   dst.phoneDnd = src.phoneDnd; break;
    case kuro::PersistedSetting::RestrictedAreasEnabled:     dst.restrictedAreas.enabled = src.restrictedAreas.enabled; break;
    case kuro::PersistedSetting::RestrictedAreasUseWeapons:  dst.restrictedAreas.useWeapons = src.restrictedAreas.useWeapons; break;
    case kuro::PersistedSetting::RestrictedAreasAttackAnyone:dst.restrictedAreas.attackAnyone = src.restrictedAreas.attackAnyone; break;
    case kuro::PersistedSetting::RestrictedAreasSpareStory:  dst.restrictedAreas.spareStoryCharacters = src.restrictedAreas.spareStoryCharacters; break;
    case kuro::PersistedSetting::RestrictedAreasStealCars:   dst.restrictedAreas.stealCars = src.restrictedAreas.stealCars; break;
    }
}

// Every persisted setting flipped away from its default; everything else left at the defaults on
// purpose, so a test can tell "the toggled setting" from "the rest of the live config".
kuro::KuroConfig allTogglesFlipped() {
    kuro::KuroConfig live{};
    live.jasonLock = live.luciaLock = true;
    live.unlimitedFocus                 = true;
    live.playerControlEnabled           = false;
    live.playerControl.vehicleEnabled   = true;
    live.playerControl.activateMode     = pc2::ActivateMode::Toggle;
    live.playerControl.releaseMode      = pc2::ReleaseMode::Natural;
    live.cameraFix.enabled              = true;
    live.cameraFix.suppressVehicleCam   = false;
    live.cameraFix.suppressCombatCam    = true;
    live.cameraFix.exitActiveCinematics = false;
    live.cameraFix.diagnostics          = true;
    live.phoneDnd                       = true;
    live.restrictedAreas.enabled              = true;
    live.restrictedAreas.useWeapons           = false;
    live.restrictedAreas.attackAnyone         = false;
    live.restrictedAreas.spareStoryCharacters = false;
    live.restrictedAreas.stealCars            = false;
    return live;
}

// Every INI-backed field on a valid non-default value.
kuro::KuroConfig fullyTunedConfig() {
    kuro::KuroConfig tuned{};
    tuned.hotkey               = VK_F9;
    tuned.hotwireKey           = 0;
    tuned.devMode              = true;
    tuned.cameraDumpKey        = 'P';
    tuned.paynSprayObsKey      = 0;
    tuned.cameraAutoGrab       = false;
    tuned.playerControlEnabled = false;
    tuned.jasonLock = true;
    tuned.unlimitedFocus       = true;
    pc2::Config& pc = tuned.playerControl;
    pc.keyActivate             = 0x05;        // XBUTTON1
    pc.activateMode            = pc2::ActivateMode::Toggle;
    pc.keyFreeze               = 0x06;        // XBUTTON2
    pc.keyFast                 = 'A';
    pc.keyTurbo                = 0x7C;        // F13
    pc.keySlow                 = 0x12;        // ALT
    pc.keyUp                   = '9';
    pc.keyDown                 = 0x09;        // TAB
    pc.keyHop                  = 0x1B;        // ESC
    pc.keySpin                 = 0x07;
    pc.keyCut                  = 'M';
    pc.requestClass            = pc2::RagdollClass::Switch;
    pc.releaseMode             = pc2::ReleaseMode::BlendAfterSettle;
    pc.settleSpeed             = 0.1f;
    pc.settleHoldMs            = 50u;
    pc.settleMaxMs             = 30000u;
    pc.pendingTimeoutMs        = 9999u;
    pc.dropCooldownMs          = 1234u;
    pc.maxDropReplacements     = 0u;
    pc.unblockGetupOnSettle    = true;
    pc.engineWaitAfterSettleMs = 15000u;
    pc.naturalObserveMaxMs     = 500u;
    pc.cutRearmMs              = 500u;
    pc.impactProof             = true;
    pc.footForceType           = 5;
    pc.footBaseForce           = 0.3f;
    pc.footVertForce           = 499.9f;
    pc.footHopForce            = 0.0f;
    pc.footHopCooldown         = 5000u;
    pc.footHopMaxH             = 9.87654f;
    pc.footFastScale           = 49.5f;
    pc.footTurboScale          = 0.7f;
    pc.footSlowScale           = 0.05f;
    pc.camRotDegrees           = true;
    pc.vehicleEnabled          = false;
    pc.vehicleForceType        = 3;
    pc.vehicleBaseForce        = 999.5f;
    pc.vehicleVertForce        = 0.1f;
    pc.vehicleHopForce         = 500.0f;
    pc.vehicleHopCooldown      = 50u;
    pc.vehicleSpinScale        = 10.0f;
    pc.vehicleFastScale        = 0.1f;
    pc.vehicleTurboScale       = 33.3f;
    pc.vehicleSlowScale        = 5.5f;
    pc.vehicleImpactProof      = true;
    pc.notifications           = false;
    pc.verboseLog              = false;
    cf::Config& cam = tuned.cameraFix;
    cam.enabled                 = true;
    cam.suppressVehicleCam      = false;
    cam.suppressCombatCam       = false;
    cam.exitActiveCinematics    = false;
    cam.diagnostics             = false;
    cam.exitRetryMs             = 10000u;
    cam.maxExitAttempts         = 32u;
    cam.observeHeadshotRegister = false;
    tuned.unlocks.workshopIds = {1u, 0xFFFFFFFFu, 0x12345678u};
    tuned.unlocks.setVisible  = false;
    tuned.unlocks.markPersist = false;
    return tuned;
}

void testUnifiedConfigPersistenceText() {
    std::string err;

    // [Focus] unlimited: default OFF, strict bool parsing, aliases, fail-closed on typos.
    kuro::KuroConfig cfg{};
    CHECK(!cfg.unlimitedFocus);
    CHECK(kuro::parseUnifiedConfigText("[Focus]\nunlimited = true\n", cfg, &err));
    CHECK(cfg.unlimitedFocus);
    CHECK(kuro::parseUnifiedConfigText("[Focus]\nunlimited_focus = ON\n", cfg, &err));
    CHECK(cfg.unlimitedFocus);
    CHECK(kuro::parseUnifiedConfigText("[Focus]\nunlimitedFocus = 0\n", cfg, &err));
    CHECK(!cfg.unlimitedFocus);
    cfg.unlimitedFocus = true;
    CHECK(!kuro::parseUnifiedConfigText("[Focus]\nunlimited = maybe\n", cfg, &err));
    CHECK(cfg.unlimitedFocus);
    CHECK(!kuro::parseUnifiedConfigText("[Focus]\nunlimted = true\n", cfg, &err));
    CHECK(cfg.unlimitedFocus);
    CHECK(!kuro::parseUnifiedConfigText("[General]\nunlimited = true\n", cfg, &err));
    CHECK(cfg.unlimitedFocus);

    // Reload merge follows the other toggles: unchanged on disk keeps the session value; a disk edit wins.
    kuro::KuroConfig lastDisk{};
    kuro::KuroConfig reloaded = lastDisk;
    kuro::KuroConfig live{};
    live.unlimitedFocus = true;
    CHECK(kuro::mergeUnifiedConfigReload(lastDisk, reloaded, live).unlimitedFocus);
    live.unlimitedFocus     = false;
    reloaded.unlimitedFocus = true;   // the user edited [Focus] in the INI
    CHECK(kuro::mergeUnifiedConfigReload(lastDisk, reloaded, live).unlimitedFocus);

    CHECK(!lastDisk.jasonLock && !lastDisk.luciaLock);
    CHECK(kuro::parseUnifiedConfigText("[CriminalProfile]\njasonLock = ON\nluciaLock = 0\n", cfg, &err));
    CHECK(cfg.jasonLock && !cfg.luciaLock);
    CHECK(!kuro::parseUnifiedConfigText("[CriminalProfile]\nluciaLock = maybe\n", cfg, &err));
    CHECK(!kuro::parseUnifiedConfigText("[CriminalProfile]\njasonLocked = true\n", cfg, &err));
    CHECK(cfg.jasonLock && !cfg.luciaLock);
    live.jasonLock = true;
    reloaded.luciaLock = true;
    const auto both = kuro::mergeUnifiedConfigReload(lastDisk, reloaded, live);
    CHECK(both.jasonLock && both.luciaLock);
    const auto one = kuro::mergeUnifiedConfigReload(both, reloaded, both);
    CHECK(!one.jasonLock && one.luciaLock);
    CHECK(!kuro::mergeUnifiedConfigReload(both, lastDisk, both).luciaLock);

    // ToggleLock needs a character. Other toggles map directly from the action.
    int mappedActions = 0;
    for (int a = 0; a <= static_cast<int>(kuro::ActionType::ReloadConfig); ++a) {
        const auto mapped = kuro::persistedSettingFor(static_cast<kuro::ActionType>(a));
        if (!mapped) continue;
        ++mappedActions;
        std::size_t producers = 0u;
        for (const auto& entry : kuro::kPersistedSettingActions) {
            producers += (entry.setting == *mapped) ? 1u : 0u;
        }
        CHECK(producers == 1u);
    }
    CHECK(!kuro::persistedSettingFor(kuro::ActionType::ToggleLock));
    CHECK(!kuro::persistedSettingFor(kuro::ActionType::ToggleLock, 2));
    CHECK(mappedActions + 2 == static_cast<int>(kuro::kPersistedSettingCount));
    CHECK(kuro::kPersistedSettings.size() == 18u);
    for (const auto& entry : kuro::kPersistedSettingActions) {
        CHECK(kuro::persistedSettingFor(entry.action, entry.character) == entry.setting);
    }
    CHECK(!kuro::persistedSettingFor(kuro::ActionType::ToggleStoryLock).has_value());
    CHECK(!kuro::persistedSettingFor(kuro::ActionType::ReloadConfig).has_value());
    CHECK(!kuro::persistedSettingFor(kuro::ActionType::RefillFocus).has_value());
    CHECK(!kuro::persistedSettingFor(kuro::ActionType::ToggleCameraAutoGrab).has_value());
    CHECK(kuro::persistedSettingFor(kuro::ActionType::ToggleStoryLock) == std::nullopt);

    // Canonical serialization round-trips through the strict parser for defaults and for a fully tuned config.
    const kuro::KuroConfig defaults{};
    const std::string defaultsText = kuro::serializeUnifiedConfigText(defaults);
    kuro::KuroConfig parsed{};
    CHECK(kuro::parseUnifiedConfigText(defaultsText, parsed, &err));
    CHECK(parsed == defaults);
    CHECK(defaultsText.find("storyLock") == std::string::npos);
    CHECK(defaultsText.find("\nDevMode") != std::string::npos);
    CHECK(defaultsText.find("\n[Focus]\n") != std::string::npos);

    const kuro::KuroConfig tuned = fullyTunedConfig();
    const std::string tunedText = kuro::serializeUnifiedConfigText(tuned);
    CHECK(kuro::parseUnifiedConfigText(tunedText, parsed, &err));
    CHECK(parsed == tuned);
    CHECK(tunedText.find("= 0x00000001, 0xFFFFFFFF, 0x12345678") != std::string::npos);
    CHECK(iniLineValue(tunedText, "workshopIds") == "0x00000001, 0xFFFFFFFF, 0x12345678");
    CHECK(iniLineValue(tunedText, "DevMode") == "true");
    CHECK(iniLineValue(defaultsText, "DevMode") == "false");
    CHECK(iniLineValue(defaultsText, "unlimited") == "false");
    CHECK(iniLineValue(tunedText, "unlimited") == "true");
    CHECK(tunedText.find("= 9.87654") != std::string::npos);
    CHECK(tunedText.find("= 33.3") != std::string::npos);
    CHECK(tunedText.find("storyLock") == std::string::npos);
    // A second pass over the parsed result is byte-identical (the text is a fixed point).
    CHECK(kuro::serializeUnifiedConfigText(parsed) == tunedText);

    // Surgical update of the rich user INI: exactly one setting line plus the storyLock line change;
    // every other line (BOM, CRLF, comments, DevMode, hotkeys, tuning, workshopIds) is byte-identical.
    const std::string rich(kRichUserIni);
    kuro::KuroConfig onDisk{};
    CHECK(kuro::parseUnifiedConfigText(rich, onDisk, &err));
    CHECK(onDisk.devMode && onDisk.hotkey == VK_F7 && onDisk.hotwireKey == 'K');
    CHECK(onDisk.unlocks.workshopIds.size() == 2u);
    CHECK(!onDisk.cameraFix.enabled && !onDisk.cameraFix.suppressCombatCam);

    struct SurgicalCase {
        kuro::PersistedSetting setting;
        const char*            needle;    // identifies the line in the fixture
        const char*            oldValue;
        const char*            newValue;
    };
    const SurgicalCase cases[] = {
        {kuro::PersistedSetting::PlayerControlEnabled,       "enabled = 1",           "1",                  "false"},
        {kuro::PersistedSetting::PlayerControlVehicle,       "enabled = off",         "off",                "true"},
        {kuro::PersistedSetting::PlayerControlActivateMode,  "activate_mode",         "hold",               "toggle"},
        {kuro::PersistedSetting::PlayerControlReleaseMode,   "releaseMode",           "blend_after_settle", "natural"},
        {kuro::PersistedSetting::NoForcedCamEnabled,         "= 0 ; default off",     "0",                  "true"},
        {kuro::PersistedSetting::NoForcedCamSuppressVehicle, "suppressVehicleCam",    "yes",                "false"},
        {kuro::PersistedSetting::NoForcedCamSuppressCombat,  "suppressCombatCam",     "no",                 "true"},
        {kuro::PersistedSetting::NoForcedCamExitCinematics,  "exitActiveCinematics",  "ON",                 "false"},
        {kuro::PersistedSetting::NoForcedCamDiagnostics,     "diagnostics",           "off",                "true"},
    };
    const kuro::KuroConfig live2 = allTogglesFlipped();
    const std::vector<std::string> before = splitKeepEnds(rich);
    const std::size_t storyLine = findOnlyLine(before, "storyLock = false");
    const std::string storyRewritten = "storyLock = true ; legacy wish, ignored\r\n";
    for (const SurgicalCase& c : cases) {
        std::string out;
        CHECK(kuro::applyPersistedSettingText(rich, c.setting, live2, out, &err));
        const std::vector<std::string> after = splitKeepEnds(out);
        CHECK(after.size() == before.size());
        const std::size_t changed = findOnlyLine(before, c.needle);
        CHECK(changed < before.size());
        const std::string original = before[changed];
        const std::string expectedChanged = withValue(original, c.oldValue, c.newValue);
        for (std::size_t i = 0u; i < before.size() && i < after.size(); ++i) {
            if (i == changed) {
                CHECK(after[i] == expectedChanged);
            } else if (i == storyLine) {
                CHECK(after[i] == storyRewritten);
            } else {
                CHECK(after[i] == before[i]);
            }
        }
        CHECK(after[0].compare(0u, 3u, "\xEF\xBB\xBF") == 0);  // BOM kept
        CHECK(out.find("storyLock = false") == std::string::npos);
        kuro::KuroConfig expected = onDisk;
        copyPersistedValue(expected, c.setting, live2);
        kuro::KuroConfig afterCfg{};
        CHECK(kuro::parseUnifiedConfigText(out, afterCfg, &err));
        CHECK(afterCfg == expected);
        CHECK(afterCfg.devMode && afterCfg.hotkey == VK_F7 && afterCfg.hotwireKey == 'K' && !afterCfg.cameraAutoGrab);
        CHECK(afterCfg.unlocks.workshopIds.size() == 2u && !afterCfg.unlocks.markPersist);
        CHECK(std::fabs(afterCfg.playerControl.footBaseForce - 33.5f) < 1e-4f && afterCfg.playerControl.vehicleForceType == 0);
    }

    // [Focus] is missing from the user INI: the section is appended at the end with one blank line before it.
    {
        std::string out;
        CHECK(kuro::applyPersistedSettingText(rich, kuro::PersistedSetting::UnlimitedFocus, live2, out, &err));
        const std::vector<std::string> after = splitKeepEnds(out);
        CHECK(after.size() == before.size() + 3u);
        CHECK(after[after.size() - 3u] == "\r\n");
        CHECK(after[after.size() - 2u] == "[Focus]\r\n");
        CHECK(after[after.size() - 1u] == "unlimited = true\r\n");
        for (std::size_t i = 0u; i < before.size() && i < after.size(); ++i) {
            CHECK(after[i] == ((i == storyLine) ? storyRewritten : before[i]));
        }
        kuro::KuroConfig expectedFocus = onDisk;
        copyPersistedValue(expectedFocus, kuro::PersistedSetting::UnlimitedFocus, live2);
        kuro::KuroConfig afterCfg{};
        CHECK(kuro::parseUnifiedConfigText(out, afterCfg, &err));
        CHECK(afterCfg == expectedFocus);
    }

    // Missing lines are added in the right section, with the file's own line endings.
    struct InsertCase {
        kuro::PersistedSetting setting;
        const char*            before;
        const char*            after;
    };
    const InsertCase inserts[] = {
        // v0.1.0-style file: the section is appended after one blank line.
        {kuro::PersistedSetting::NoForcedCamEnabled, "hotkey=F6\n", "hotkey=F6\n\n[NoForcedCam]\nenabled = true\n"},
        // Unterminated last line gets a terminator first.
        {kuro::PersistedSetting::NoForcedCamEnabled, "hotkey=F6", "hotkey=F6\n\n[NoForcedCam]\nenabled = true\n"},
        // Empty (but valid) file: no leading blank line.
        {kuro::PersistedSetting::NoForcedCamEnabled, "", "[NoForcedCam]\nenabled = true\n"},
        // A UTF-8 BOM and LF endings are kept.
        {kuro::PersistedSetting::NoForcedCamEnabled, "\xEF\xBB\xBF" "hotkey=F6\n", "\xEF\xBB\xBF" "hotkey=F6\n\n[NoForcedCam]\nenabled = true\n"},
        // After the last key line of the section, ahead of the blank line and the next section's comment.
        {kuro::PersistedSetting::PlayerControlReleaseMode,
         "hotkey=F6\n[PlayerControl]\n; c\nactivate = MOUSE3\n\n; belongs to the next section\n[Unlocks]\nsetVisible = true\n",
         "hotkey=F6\n[PlayerControl]\n; c\nactivate = MOUSE3\nreleaseMode = natural\n\n; belongs to the next section\n[Unlocks]\nsetVisible = true\n"},
        // A section header without keys: right below the header.
        {kuro::PersistedSetting::NoForcedCamSuppressVehicle,
         "hotkey=F6\r\n[NoForcedCam]\r\n\r\n[Unlocks]\r\nsetVisible = true\r\n",
         "hotkey=F6\r\n[NoForcedCam]\r\nsuppressVehicleCam = false\r\n\r\n[Unlocks]\r\nsetVisible = true\r\n"},
        // Legacy pasted layout: the setting joins its legacy section when there is no [PlayerControl].
        {kuro::PersistedSetting::PlayerControlActivateMode,
         "hotkey=F6\n[Keys]\nactivate = MMB\n[Ragdoll]\nreleaseMode = natural\n",
         "hotkey=F6\n[Keys]\nactivate = MMB\nactivateMode = toggle\n[Ragdoll]\nreleaseMode = natural\n"},
        {kuro::PersistedSetting::PlayerControlVehicle,
         "hotkey=F6\n[Vehicle]\nvehicleForceType = 1\n",
         "hotkey=F6\n[Vehicle]\nvehicleForceType = 1\nvehicleEnabled = true\n"},
        // No matching section at all: [PlayerControl] is created at the end.
        {kuro::PersistedSetting::PlayerControlEnabled,
         "hotkey=F6\n[Unlocks]\nsetVisible = true\n\n",
         "hotkey=F6\n[Unlocks]\nsetVisible = true\n\n[PlayerControl]\nenabled = false\n"},
        // Do Not Disturb inserts into existing [General] or creates [General] when absent.
        {kuro::PersistedSetting::PhoneDnd,
         "[General]\nhotkey = F6\n",
         "[General]\nhotkey = F6\nphoneDnd = true\n"},
        {kuro::PersistedSetting::PhoneDnd,
         "hotkey=F6\n",
         "hotkey=F6\n\n[General]\nphoneDnd = true\n"},
        // Already ending in a blank line: no second blank line is added.
        {kuro::PersistedSetting::PlayerControlEnabled,
         "[NoForcedCam]\nenabled = true\n\n",
         "[NoForcedCam]\nenabled = true\n\n[PlayerControl]\nenabled = false\n"},
    };
    for (const InsertCase& c : inserts) {
        std::string out;
        CHECK(kuro::applyPersistedSettingText(c.before, c.setting, live2, out, &err));
        CHECK(out == c.after);
        kuro::KuroConfig afterCfg{};
        CHECK(kuro::parseUnifiedConfigText(out, afterCfg, &err));
        kuro::KuroConfig expected{};
        CHECK(kuro::parseUnifiedConfigText(c.before, expected, &err));
        copyPersistedValue(expected, c.setting, live2);
        CHECK(afterCfg == expected);
    }

    // Duplicate and alias lines are all rewritten, so a later copy can never win over the new value.
    {
        std::string out;
        CHECK(kuro::applyPersistedSettingText("[PlayerControl]\nenabled = true\nenabled = false\n", kuro::PersistedSetting::PlayerControlEnabled, live2, out, &err));
        CHECK(out == "[PlayerControl]\nenabled = false\nenabled = false\n");
        CHECK(kuro::applyPersistedSettingText("[NoForcedCam]\nenabled = false\n[CameraFix]\nenabled = off\n", kuro::PersistedSetting::NoForcedCamEnabled, live2, out, &err));
        CHECK(out == "[NoForcedCam]\nenabled = true\n[CameraFix]\nenabled = true\n");
    }

    // Story Lock is never persisted OFF: every false spelling is rewritten to true with the key spelling
    // kept, a comment is never touched, and a line that already says ON is left alone.
    {
        std::string out;
        const char* storyIni = "storylock = 0\n[General]\nSTORYLOCK = off\nstoryGuard = no\nDevMode = true\n; storyLock = false in a comment stays\n";
        CHECK(kuro::applyPersistedSettingText(storyIni, kuro::PersistedSetting::NoForcedCamDiagnostics, live2, out, &err));
        CHECK(out == "storylock = true\n[General]\nSTORYLOCK = true\nstoryGuard = true\nDevMode = true\n; storyLock = false in a comment stays\n\n[NoForcedCam]\ndiagnostics = true\n");
        CHECK(kuro::applyPersistedSettingText("[General]\nstoryLock = yes\n", kuro::PersistedSetting::NoForcedCamDiagnostics, live2, out, &err));
        CHECK(out == "[General]\nstoryLock = yes\n\n[NoForcedCam]\ndiagnostics = true\n");
    }

    // DevMode is INI-only and workshopIds is user data: no save ever rewrites those lines, whatever their
    // spelling, and an emptied workshopIds stays empty.
    {
        std::string out;
        const char* guarded =
            "[General]\n"
            "DevMode = 1\n"
            "dev_mode = yes\n"
            " DevMode\t=  TRUE  ; keep exactly as written\n"
            "cameraDumpKey = NONE\n"
            "[Unlocks]\n"
            "workshopIds =\n"
            "workshop_ids =\n"
            "setVisible = false\n"
            "\n"
            "[NoForcedCam]\n"
            "enabled = false\n";
        CHECK(kuro::applyPersistedSettingText(guarded, kuro::PersistedSetting::NoForcedCamEnabled, live2, out, &err));
        // The one changed line is the setting itself (`enabled = false` already exists in [NoForcedCam]).
        std::string expected = guarded;
        const std::size_t at = expected.rfind("enabled = false\n");
        CHECK(at != std::string::npos);
        expected.replace(at, std::strlen("enabled = false\n"), "enabled = true\n");
        CHECK(out == expected);
        CHECK(out.find("DevMode = 1\n") != std::string::npos && out.find("dev_mode = yes\n") != std::string::npos);
        CHECK(out.find("workshopIds =\n") != std::string::npos && out.find("workshop_ids =\n") != std::string::npos);
        kuro::KuroConfig afterCfg{};
        CHECK(kuro::parseUnifiedConfigText(out, afterCfg, &err));
        CHECK(afterCfg.devMode && afterCfg.cameraDumpKey == 0 && afterCfg.unlocks.workshopIds.empty() && !afterCfg.unlocks.setVisible);
    }

    // The save view takes only the menu toggles from the live session; everything else (DevMode, hotkeys,
    // tuning, workshopIds) is the last state read from disk.
    {
        kuro::KuroConfig diskState = fullyTunedConfig();
        const kuro::KuroConfig session = allTogglesFlipped();
        const kuro::KuroConfig saveView = kuro::configForSave(diskState, session);
        CHECK(saveView.devMode && saveView.hotkey == VK_F9 && saveView.hotwireKey == 0 && !saveView.cameraAutoGrab);
        CHECK(saveView.unlocks.workshopIds.size() == 3u && !saveView.unlocks.markPersist);
        CHECK(std::fabs(saveView.playerControl.footBaseForce - 0.3f) < 1e-6f && saveView.playerControl.vehicleForceType == 3);
        CHECK(saveView.jasonLock && saveView.luciaLock);
        CHECK(saveView.unlimitedFocus && !saveView.playerControlEnabled && saveView.playerControl.vehicleEnabled);
        CHECK(saveView.playerControl.activateMode == pc2::ActivateMode::Toggle && saveView.cameraFix.enabled);
        CHECK(!saveView.cameraFix.suppressVehicleCam && saveView.cameraFix.diagnostics);
        // An emptied workshopIds on disk is written back empty when a file has to be created.
        diskState.unlocks.workshopIds.clear();
        const std::string created = kuro::serializeUnifiedConfigText(kuro::configForSave(diskState, session));
        CHECK(iniLineValue(created, "workshopIds").empty());
        CHECK(iniLineValue(created, "DevMode") == "true");
        kuro::KuroConfig createdCfg{};
        CHECK(kuro::parseUnifiedConfigText(created, createdCfg, &err));
        CHECK(createdCfg.unlocks.workshopIds.empty() && createdCfg.devMode);
    }

    // Fail closed: text the strict parser rejects is refused and textOut is left untouched.
    {
        std::string out = "SENTINEL";
        CHECK(!kuro::applyPersistedSettingText("[PlayerControl]\nenabled = maybe\n", kuro::PersistedSetting::NoForcedCamDiagnostics, live2, out, &err));
        CHECK(out == "SENTINEL" && !err.empty());
        CHECK(!kuro::applyPersistedSettingText("[NoForcedCam]\ndiagnostis = true\n", kuro::PersistedSetting::NoForcedCamDiagnostics, live2, out, &err));
        CHECK(!kuro::applyPersistedSettingText(rich, static_cast<kuro::PersistedSetting>(99), live2, out, &err));
        CHECK(out == "SENTINEL");
    }
}

std::filesystem::path makeScratchDir(const char* tag) {
    std::error_code ec;
    const auto dir = std::filesystem::temp_directory_path() /
                     ("kuro_persist_" + std::string(tag) + "_" + std::to_string(::GetCurrentProcessId()));
    (void)std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    return dir;
}

void writeText(const std::filesystem::path& path, const std::string& text) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
}

std::string readText(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream ss;
    ss << file.rdbuf();
    return ss.str();
}

kuro::UnifiedConfigStamp fileStamp(const std::filesystem::path& path) {
    kuro::UnifiedConfigStamp stamp{};
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return stamp;
    ULARGE_INTEGER write{};
    write.LowPart  = data.ftLastWriteTime.dwLowDateTime;
    write.HighPart = data.ftLastWriteTime.dwHighDateTime;
    ULARGE_INTEGER size{};
    size.LowPart  = data.nFileSizeLow;
    size.HighPart = data.nFileSizeHigh;
    stamp.writeTime = write.QuadPart;
    stamp.size      = size.QuadPart;
    return stamp;
}

// Moves a file's last-write time forward, the way an editor save does (deterministic; no sleeping).
void bumpWriteTime(const std::filesystem::path& path, uint64_t delta100ns) {
    const uint64_t now = fileStamp(path).writeTime;
    CHECK(now != 0u);
    const HANDLE file = ::CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES,
                                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(file != INVALID_HANDLE_VALUE);
    FILETIME write{};
    write.dwLowDateTime  = static_cast<DWORD>(now + delta100ns);
    write.dwHighDateTime = static_cast<DWORD>((now + delta100ns) >> 32);
    CHECK(::SetFileTime(file, nullptr, nullptr, &write) != FALSE);
    CHECK(::CloseHandle(file) != FALSE);
}

// Puts a file's last-write time back to an exact earlier value (a coarse file system not moving the timestamp).
void restoreWriteTime(const std::filesystem::path& path, uint64_t writeTime100ns) {
    const HANDLE file = ::CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES,
                                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(file != INVALID_HANDLE_VALUE);
    FILETIME write{};
    write.dwLowDateTime  = static_cast<DWORD>(writeTime100ns);
    write.dwHighDateTime = static_cast<DWORD>(writeTime100ns >> 32);
    CHECK(::SetFileTime(file, nullptr, nullptr, &write) != FALSE);
    CHECK(::CloseHandle(file) != FALSE);
}

// 7c. Persistence on disk: atomic replace, failure safety, file creation.
void testUnifiedConfigPersistenceFiles() {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = makeScratchDir("files");
    const fs::path ini = dir / "KuroMDRenu.ini";
    const fs::path tmp = dir / "KuroMDRenu.ini.tmp";
    std::string err;
    kuro::UnifiedConfigSave save{};

    // Existing INI: the file changes exactly as the pure text updater says, and nothing else is left behind.
    const std::string rich(kRichUserIni);
    writeText(ini, rich);
    kuro::KuroConfig live{};
    live.cameraFix.enabled = true;
    CHECK(kuro::saveUnifiedConfigSetting(ini, kuro::PersistedSetting::NoForcedCamEnabled, live, &save, &err));
    std::string expectedText;
    CHECK(kuro::applyPersistedSettingText(rich, kuro::PersistedSetting::NoForcedCamEnabled, live, expectedText, &err));
    CHECK(readText(ini) == expectedText);
    CHECK(!fs::exists(tmp, ec));
    CHECK(save.onDisk.cameraFix.enabled && save.onDisk.devMode && save.stamp.writeTime != 0u);
    CHECK(save.stamp.writeTime == fileStamp(ini).writeTime && save.stamp.size == readText(ini).size());
    CHECK(readText(ini).find("storyLock = false") == std::string::npos);
    CHECK(readText(ini).find("= TRUE ; hand-set, must survive\r\n") != std::string::npos);

    // An older INI gains only the selected key. A second save preserves comments and the other lock.
    writeText(ini, "hotkey=F6\n");
    live.jasonLock = live.luciaLock = true;
    CHECK(kuro::saveUnifiedConfigSetting(ini, kuro::PersistedSetting::CriminalLuciaLock, live, &save, &err));
    CHECK(readText(ini) == "hotkey=F6\n\n[CriminalProfile]\nluciaLock = true\n");
    CHECK(!save.onDisk.jasonLock && save.onDisk.luciaLock);
    writeText(ini, "[CriminalProfile]\r\nJasonLock = off ; keep\r\nluciaLock = true\r\n");
    live.luciaLock = false;
    CHECK(kuro::saveUnifiedConfigSetting(ini, kuro::PersistedSetting::CriminalJasonLock, live, &save, &err));
    CHECK(readText(ini) == "[CriminalProfile]\r\nJasonLock = true ; keep\r\nluciaLock = true\r\n");
    CHECK(save.onDisk.jasonLock && save.onDisk.luciaLock);
    CHECK(kuro::saveUnifiedConfigSetting(ini, kuro::PersistedSetting::CriminalLuciaLock, live, &save, &err));
    CHECK(readText(ini) == "[CriminalProfile]\r\nJasonLock = true ; keep\r\nluciaLock = false\r\n");
    live.jasonLock = false;

    // Malformed INI: refused before anything is written; the user's file is byte for byte untouched.
    const std::string broken = "[PlayerControl]\nenabled = maybe\n";
    writeText(ini, broken);
    CHECK(!kuro::saveUnifiedConfigSetting(ini, kuro::PersistedSetting::NoForcedCamEnabled, live, &save, &err));
    CHECK(!err.empty() && err.find("parse") != std::string::npos);
    CHECK(readText(ini) == broken && !fs::exists(tmp, ec));

    // Read-only INI: the replace is refused, the file keeps its bytes, and no temp file is left behind.
    const std::string plain = "hotkey = F6\n[NoForcedCam]\nenabled = false\n";
    writeText(ini, plain);
    CHECK(::SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_READONLY) != FALSE);
    CHECK(!kuro::saveUnifiedConfigSetting(ini, kuro::PersistedSetting::NoForcedCamEnabled, live, &save, &err));
    CHECK(!err.empty());
    CHECK(!kuro::saveUnifiedConfigSetting(ini, kuro::PersistedSetting::NoForcedCamEnabled, live, nullptr, nullptr));
    CHECK(readText(ini) == plain && !fs::exists(tmp, ec));
    CHECK(::SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_NORMAL) != FALSE);

    // INI held open by another program without share-delete: refused cleanly, then recovers once released.
    const HANDLE hold = ::CreateFileW(ini.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(hold != INVALID_HANDLE_VALUE);
    CHECK(!kuro::saveUnifiedConfigSetting(ini, kuro::PersistedSetting::NoForcedCamEnabled, live, nullptr, &err));
    CHECK(!err.empty());
    CHECK(readText(ini) == plain && !fs::exists(tmp, ec));
    CHECK(::CloseHandle(hold) != FALSE);
    CHECK(kuro::saveUnifiedConfigSetting(ini, kuro::PersistedSetting::NoForcedCamEnabled, live, &save, &err));
    CHECK(readText(ini) == "hotkey = F6\n[NoForcedCam]\nenabled = true\n" && !fs::exists(tmp, ec));
    CHECK(save.onDisk.cameraFix.enabled && save.onDisk.hotkey == VK_F6);

    // No INI at all: a complete file is created from the live settings and round-trips through the strict parser.
    CHECK(::DeleteFileW(ini.c_str()) != FALSE);
    const kuro::KuroConfig tuned = fullyTunedConfig();
    CHECK(kuro::saveUnifiedConfigSetting(ini, kuro::PersistedSetting::UnlimitedFocus, tuned, &save, &err));
    CHECK(readText(ini) == kuro::serializeUnifiedConfigText(tuned));
    kuro::KuroConfig reloaded{};
    CHECK(kuro::loadUnifiedConfigFile(ini, reloaded, &err));
    CHECK(reloaded == tuned && save.onDisk == tuned && !fs::exists(tmp, ec));

    // The created file is a normal INI afterwards: the next toggle rewrites exactly one of its lines.
    kuro::KuroConfig next = tuned;
    next.cameraFix.diagnostics = true;
    CHECK(kuro::saveUnifiedConfigSetting(ini, kuro::PersistedSetting::NoForcedCamDiagnostics, next, &save, &err));
    expectedText.clear();
    CHECK(kuro::applyPersistedSettingText(kuro::serializeUnifiedConfigText(tuned), kuro::PersistedSetting::NoForcedCamDiagnostics, next, expectedText, &err));
    CHECK(readText(ini) == expectedText && save.onDisk == next && !fs::exists(tmp, ec));

    (void)fs::remove_all(dir, ec);
}

// 7d. The 1 Hz INI watcher never hot-reloads Kuro's own save, but still sees external edits.
void testUnifiedConfigWatcher() {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = makeScratchDir("watch");
    const fs::path ini  = dir / "KuroMDRenu.ini";
    const fs::path gone = dir / "Missing.ini";
    const uint64_t twoSeconds = 20000000ull;  // FILETIME units
    writeText(ini, "hotkey = F6\n");

    // External edits are reported once each, at most once per second.
    kuro::UnifiedConfigWatcher watcher;
    watcher.observe(ini);
    CHECK(!watcher.poll(ini, 1000u));
    writeText(ini, "hotkey = F7\n");
    bumpWriteTime(ini, twoSeconds);
    CHECK(watcher.poll(ini, 2000u));
    CHECK(!watcher.poll(ini, 2050u));   // throttled
    bumpWriteTime(ini, twoSeconds);
    CHECK(!watcher.poll(ini, 2999u));   // still inside the same second
    CHECK(watcher.poll(ini, 3000u));    // the new edit, once
    CHECK(!watcher.poll(ini, 5000u));
    // What reloadUnifiedConfig does after a reload: re-observe, so the same edit is never handled twice.
    bumpWriteTime(ini, twoSeconds);
    CHECK(watcher.poll(ini, 6000u));
    watcher.observe(ini);
    CHECK(!watcher.poll(ini, 9000u));
    // A missing file is never a change.
    watcher.observe(gone);
    CHECK(!watcher.poll(gone, 10000u));

    // Kuro's own save: accept() hands the watcher the file's new identity, so no reload follows...
    writeText(ini, "hotkey = F6\n[NoForcedCam]\nenabled = false\n");
    bumpWriteTime(ini, 10u * twoSeconds);   // the pre-save time cannot collide with the save's own timestamp
    kuro::UnifiedConfigWatcher synced;
    synced.observe(ini);
    kuro::UnifiedConfigWatcher blind;
    blind.observe(ini);
    kuro::UnifiedConfigSave save{};
    std::string err;
    kuro::KuroConfig live{};
    live.cameraFix.enabled = true;
    CHECK(!synced.pending(ini) && !blind.pending(ini));
    CHECK(kuro::saveUnifiedConfigSetting(ini, kuro::PersistedSetting::NoForcedCamEnabled, live, &save, &err));
    CHECK(save.stamp.writeTime != 0u && save.stamp == fileStamp(ini));
    CHECK(save.stamp.writeTime != synced.lastStamp().writeTime);
    CHECK(synced.pending(ini) && blind.pending(ini));   // not announced yet: looks like an external edit
    synced.accept(save);
    CHECK(!synced.pending(ini));
    CHECK(!synced.poll(ini, 20000u));
    CHECK(synced.lastStamp() == fileStamp(ini));
    // ...while the very same write, not announced, is reported exactly like an external edit.
    CHECK(blind.poll(ini, 20000u));
    CHECK(!blind.pending(ini));
    // A later real edit is still seen after an accepted save.
    bumpWriteTime(ini, twoSeconds);
    CHECK(synced.pending(ini));
    CHECK(synced.poll(ini, 21000u));

    // An edit that lands on the same timestamp (coarse file systems) is still caught by the size.
    const kuro::UnifiedConfigStamp seen = synced.lastStamp();
    writeText(ini, "hotkey = F6 ; edited\n");
    restoreWriteTime(ini, seen.writeTime);
    CHECK(fileStamp(ini).writeTime == seen.writeTime && fileStamp(ini).size != seen.size);
    CHECK(synced.pending(ini));
    CHECK(synced.poll(ini, 31000u));
    // Same bytes again with the time moved: caught by the time.
    bumpWriteTime(ini, twoSeconds);
    CHECK(synced.pending(ini));
    CHECK(synced.poll(ini, 41000u));
    // observe() (what a reload does) clears the pending state; a missing file is never pending.
    CHECK(!synced.pending(ini));
    CHECK(!synced.pending(gone));

    (void)fs::remove_all(dir, ec);
}

// Disabled (redundant with VISE): uncomment testCriminalLockCapture when restoring Criminal Profile.
/*
// A persisted lock captures from the live save before any restoration.
void testCriminalLockCapture() {
    FakeBridge bridge;
    FakeSubmodules subs;
    kuro::FeatureService service(bridge, &subs);
    service.setCharacterLock(1, true);
    service.tick(0.0); // character unavailable
    bridge.story = {true, false, true};
    bridge.chars[1] = {true, 4, -77.0f, 3, false};
    service.tick(0.1); // first readable tick, capture even during a cutscene
    bridge.chars[1] = {true, 1, -20.0f, 0, false};
    service.tick(1.1);
    CHECK(bridge.writes == 0);
    bridge.story = {true, false, false};
    service.tick(2.2);
    CHECK(bridge.writes == 1 && bridge.chars[1].score == -77.0f && bridge.chars[1].condition == 3);

    service.setCharacterLock(1, true); // reload with the same switch, different save
    bridge.chars[1] = {true, 1, -21.0f, 0, false};
    service.tick(3.3);
    CHECK(bridge.writes == 1);
    bridge.chars[1].score = -10.0f;
    service.tick(4.4);
    CHECK(bridge.writes == 2 && bridge.chars[1].score == -21.0f && bridge.chars[1].condition == 0);
    bridge.chars[1].available = false;
    service.tick(4.5); // brief loss between restoration checks
    bridge.chars[1] = {true, 0, 5.0f, 0, false};
    service.tick(5.5);
    CHECK(bridge.writes == 2 && bridge.chars[1].score == 5.0f);
    service.tick(5.6, false); // loading, old records still readable
    bridge.chars[1].score = -19.0f;
    service.tick(6.6);
    CHECK(bridge.writes == 2 && bridge.chars[1].score == -19.0f);
    bridge.chars[1].score = -28.0f;
    service.tick(10.0); // script ticks suspended through a load
    CHECK(bridge.writes == 2 && bridge.chars[1].score == -28.0f);
    bridge.chars[1].score = -12.0f;
    service.tick(11.1);
    CHECK(bridge.writes == 3 && bridge.chars[1].score == -28.0f);
    service.setCharacterLock(1, false);
    bridge.chars[1].score = -30.0f;
    service.tick(12.2);
    CHECK(bridge.writes == 3 && subs.persisted.empty());
}
*/

// 7e. FeatureService saves each persisted toggle once and reports failed saves.
void testMenuTogglePersistence() {
    FakeBridge bridge;
    FakeSubmodules subs;
    kuro::FeatureService service(bridge, &subs);
    kuro::MenuModel model;
    const auto apply = [&](kuro::ActionType type) { service.apply({type, 0, -1, 0, 0.0f}, model); };

    struct ToggleCase {
        kuro::ActionType    type;
        kuro::PersistedSetting setting;
    };
    const ToggleCase toggles[] = {
        {kuro::ActionType::ToggleUnlimitedFocus,            kuro::PersistedSetting::UnlimitedFocus},
        {kuro::ActionType::TogglePlayerControl,             kuro::PersistedSetting::PlayerControlEnabled},
        {kuro::ActionType::TogglePlayerControlVehicle,      kuro::PersistedSetting::PlayerControlVehicle},
        {kuro::ActionType::TogglePlayerControlActivateMode, kuro::PersistedSetting::PlayerControlActivateMode},
        {kuro::ActionType::TogglePlayerControlReleaseMode,  kuro::PersistedSetting::PlayerControlReleaseMode},
        {kuro::ActionType::ToggleCameraFix,                 kuro::PersistedSetting::NoForcedCamEnabled},
        {kuro::ActionType::ToggleCameraFixSuppressVehicle,  kuro::PersistedSetting::NoForcedCamSuppressVehicle},
        {kuro::ActionType::ToggleCameraFixSuppressCombat,   kuro::PersistedSetting::NoForcedCamSuppressCombat},
        {kuro::ActionType::ToggleCameraFixExitCinematics,   kuro::PersistedSetting::NoForcedCamExitCinematics},
        {kuro::ActionType::ToggleCameraFixDiagnostics,      kuro::PersistedSetting::NoForcedCamDiagnostics},
        {kuro::ActionType::TogglePhoneDnd,                  kuro::PersistedSetting::PhoneDnd},
    };
    // Each persisted toggle saves exactly once, with its own setting, and keeps its normal feedback.
    for (const ToggleCase& c : toggles) {
        subs.persistCalls = 0;
        subs.persisted.clear();
        apply(c.type);
        CHECK(subs.persistCalls == 1);
        CHECK(subs.persisted.size() == 1u && subs.persisted[0] == c.setting);
        CHECK(model.feedback.find("not saved") == std::string::npos);
    }

    for (int i = 0; i < 2; ++i) {
        const auto key = i == 0 ? kuro::PersistedSetting::CriminalJasonLock : kuro::PersistedSetting::CriminalLuciaLock;
        subs.persisted.clear();
        const kuro::MenuAction toggle{kuro::ActionType::ToggleLock, 0, i, 0, 0.0f};
        bridge.story = {true, true, false};
        service.apply(toggle, model);
        CHECK(!service.characterLock(i) && subs.persisted.empty());
        bridge.story = {true, false, false};
        service.apply(toggle, model);
        CHECK(service.characterLock(i) && !service.characterLock(1 - i));
        CHECK(subs.persisted.size() == 1u && subs.persisted.front() == key);
        service.apply(toggle, model);
        CHECK(!service.characterLock(i) && subs.persisted.size() == 2u && subs.persisted.back() == key);
    }

    // Story Lock, Reload Config, Refill Focus, unlocks, and the DevMode tools are never saved.
    subs.devMode = true;
    subs.persistCalls = 0;
    const kuro::ActionType neverSaved[] = {
        kuro::ActionType::ToggleStoryLock,
        kuro::ActionType::ReloadConfig,
        kuro::ActionType::RefillFocus,
        kuro::ActionType::BypassVehicleHotwire,
        kuro::ActionType::UnlockBankAccount,
        kuro::ActionType::UnlockWorkshops,
        kuro::ActionType::ToggleUnlockPollRecord,
        kuro::ActionType::DumpUnlockSnapshot,
        kuro::ActionType::DumpVehicleInfo,
        kuro::ActionType::RegisterCurrentVehiclePnsDev,
        kuro::ActionType::TogglePaynSprayObserver,
        kuro::ActionType::TriggerPhoneTraceGrab,
        kuro::ActionType::TogglePhoneAutoGrab,
        kuro::ActionType::DumpCameraSnapshot,
        kuro::ActionType::ToggleCameraTraceRecord,
        kuro::ActionType::ToggleCameraAutoGrab,
        kuro::ActionType::SetProfile,
    };
    for (const kuro::ActionType type : neverSaved) apply(type);
    CHECK(subs.persistCalls == 0);
    subs.devMode = false;

    // A toggle the host refuses (no live natives, no detour) changes nothing and saves nothing.
    subs.persistCalls = 0;
    subs.pcLive = false;
    apply(kuro::ActionType::TogglePlayerControl);
    CHECK(subs.persistCalls == 0 && model.feedback == "PlayerControl unavailable");
    subs.pcLive = true;
    subs.cfDetour = false;
    apply(kuro::ActionType::ToggleCameraFix);
    CHECK(subs.persistCalls == 0 && model.feedback == "CameraFix unavailable");
    subs.cfDetour = true;

    // A failed save keeps the toggle for the session and says so in the feedback.
    subs.persistShouldSucceed = false;
    const bool focusBefore = service.snapshot().unlimitedFocus;
    apply(kuro::ActionType::ToggleUnlimitedFocus);
    CHECK(service.snapshot().unlimitedFocus == !focusBefore);
    CHECK(subs.persistCalls == 1);
    CHECK(model.feedback.find("Unlimited Focus") != std::string::npos);
    CHECK(model.feedback.find("not saved to KuroMDRenu.ini") != std::string::npos);
    subs.persistShouldSucceed = true;

    // Unlimited Focus boots from the INI (setUnlimitedFocus) and keeps charging on tick while ON.
    service.setUnlimitedFocus(true);
    CHECK(service.snapshot().unlimitedFocus);
    bridge.meter = 0.0f;
    bridge.focusEnabled = true;
    bridge.chargeCalls = 0;
    service.tick(100.0);
    CHECK(bridge.chargeCalls > 0);
    service.setUnlimitedFocus(false);
    CHECK(!service.snapshot().unlimitedFocus);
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

    // Enable DevMode alone: individual traces still fail closed until opted in via INI
    subs.devMode = true;
    service.apply({kuro::ActionType::DumpUnlockSnapshot, 0, -1, 0, 0.0f}, model);
    CHECK(subs.dumpSnapshotCalls == 0);
    CHECK(model.feedback.find("unlockTraceEnabled") != std::string::npos);

    service.apply({kuro::ActionType::ToggleUnlockPollRecord, 0, -1, 0, 0.0f}, model);
    CHECK(subs.pollToggleCalls == 0 && !subs.pollRecording);

    // Enable unlockTraceEnabled: read-only snapshot & poll observer run even during mission; bank & workshop writes stay Story-Lock blocked
    subs.unlockTraceEnabled = true;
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

    // Tools & Unlocks menu page renders only individually enabled traces when DevMode = true
    subs.vehicleDiagEnabled = true;
    model.open = true;
    model.page = kuro::Page::ToolsUnlocks;
    const auto view = service.snapshot();
    model.rebuild(view);
    CHECK(model.rows.size() == 11u); // 6 standard + 2 unlock trace + 1 vehicle diag + 2 footer
    CHECK(model.rows.size() <= static_cast<size_t>(kuro::kMaxRows));
    CHECK(model.rows[0].label == "Bypass Vehicle Hotwire");
    CHECK(model.rows[1].label == "Unlock Bank Account");
    CHECK(model.rows[1].value == "Active ($1)");
    CHECK(model.rows[2].label == "Unlock Workshops");
    CHECK(model.rows[2].value == "9 / 9 unlocked");
    CHECK(model.rows[3].label == "Register Current Car");
    CHECK(model.rows[3].value == "Ready");
    CHECK(model.rows[3].enabled);
    CHECK(model.rows[3].detail.find(kuro::kDevModeWarning) == std::string::npos);
    const std::size_t regPnsDevIdx = 4u;
    const std::size_t dndIdx       = 5u;
    CHECK(model.rows[6].label == "Record Unlock Polls");
    CHECK(model.rows[6].value == "Recording (12s)");
    CHECK(model.rows[7].label == "Dump Unlock Snapshot");
    CHECK(model.rows[dndIdx].label == "Do Not Disturb");
    CHECK(model.rows[dndIdx].detail.find(kuro::kDevModeWarning) == std::string::npos);
    CHECK(model.rows[8].label == "Dump Vehicle Info");
    CHECK(model.rows[8].value == "Write .txt");
    CHECK(model.rows[8].detail.find(kuro::kDevModeWarning) != std::string::npos);
    CHECK(model.rows[regPnsDevIdx].label == "Register High-End Car");
    CHECK(model.rows[regPnsDevIdx].value == "Ready");
    CHECK(model.rows[regPnsDevIdx].enabled);
    CHECK(model.rows[regPnsDevIdx].detail.find(kuro::kDevModeWarning) == std::string::npos);
    for (const auto& row : model.rows) {
        CHECK(row.label != "Register Car - Forced (Exp)");
        CHECK(row.label != "Pay 'n' Spray Observer");
        CHECK(row.label != "Grab Phone Trace");
        CHECK(row.label != "Grab Combat Trace V2");
    }

    service.apply({kuro::ActionType::DumpVehicleInfo, 0, -1, 0, 0.0f}, model);
    CHECK(subs.dumpVehicleCalls == 1);
    CHECK(model.feedback.find("KuroVehicleInfo") != std::string::npos);

    // Turning vehicleDiagEnabled OFF hides Dump Vehicle Info and refuses its action even while DevMode stays ON
    subs.vehicleDiagEnabled = false;
    model.rebuild(service.snapshot());
    CHECK(model.rows.size() == 10u);
    service.apply({kuro::ActionType::DumpVehicleInfo, 0, -1, 0, 0.0f}, model);
    CHECK(subs.dumpVehicleCalls == 1);
    CHECK(model.feedback.find("vehicleDiagEnabled") != std::string::npos);

    // Turning DevMode OFF hides all traces regardless of individual opt-in flags
    subs.vehicleDiagEnabled = true;
    subs.devMode = false;
    model.rebuild(service.snapshot());
    CHECK(model.rows.size() == 8u);
    CHECK(model.rows[3].label == "Register Current Car");
    CHECK(model.rows[4].label == "Register High-End Car");
    CHECK(model.rows[5].label == "Do Not Disturb");
    CHECK(model.rows[6].label == "Unlock Engine");
    CHECK(model.rows[7].label == "Reload Config");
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

    // 3-tier split target identity: core Unlock/BankTx mismatch (16/17) disables UnlockMgr ONLY while keeping core & CameraFix matched
    mm::PeIdentity goodPe{true, 0x8664u, mm::kExpectedCoffStamp, mm::kExpectedPeImageSize};
    const auto partialUnlock = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u, 16u);
    CHECK(partialUnlock.coreMatched && partialUnlock.cameraDetourMatched && !partialUnlock.unlockMatched && !partialUnlock.unlockPollMatched);
    CHECK(partialUnlock.unlockVa(mm::kRvaUnlockMgrPtr) == 0u);
    // Optional UNLOCK_IS_UNLOCKED (0x01500390) host-hooked decouples cleanly from the 17 core unlock/bank/tx anchors
    const auto pollHookedOnly = mm::evaluateSplitTargetIdentity(
        goodPe, 0x140000000ull, 8u, 6u, 17u, 5u, 5u, 8u, 4u, 2u, 5u,
        /*allowExpandedMappedImage=*/false, /*unlockPollVerified=*/false, /*unlockPollHostHooked=*/true, /*itemDbHostHooked=*/false);
    CHECK(pollHookedOnly.unlockMatched && !pollHookedOnly.unlockPollMatched && pollHookedOnly.unlockPollHookedByHost);
    CHECK(pollHookedOnly.unlockVa(mm::kRvaUnlockMgrPtr) == 0x14A922F90ull);
    CHECK(pollHookedOnly.unlockPollVa(mm::kRvaUnlockIsUnlocked) == 0u);
    const auto fullMatch = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u, 17u);
    CHECK(fullMatch.unlockMatched && fullMatch.unlockPollMatched && fullMatch.unlockVa(mm::kRvaUnlockMgrPtr) == 0x14A922F90ull);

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

// 13. DevMode + per-trace INI gating, WIP page, CameraFix diagnostics dump/trace, 4-tier anchors, and near-relay-only patchLen fix
void testDevModeAndCameraDiagnostics() {
    // Defaults: DevMode = false, all per-trace enables = false, cameraDumpKey = NONE (0)
    kuro::KuroConfig defCfg{};
    CHECK(!defCfg.devMode);
    CHECK(!defCfg.cameraTraceEnabled);
    CHECK(!defCfg.paynSprayTraceEnabled);
    CHECK(!defCfg.phoneTraceEnabled);
    CHECK(!defCfg.combatTraceEnabled);
    CHECK(!defCfg.unlockTraceEnabled);
    CHECK(!defCfg.vehicleDiagEnabled);
    CHECK(defCfg.cameraDumpKey == 0);
    CHECK(defCfg.paynSprayObsKey == 0);
    CHECK(defCfg.phoneTraceKey == 0);
    CHECK(defCfg.combatTraceKey == 'O');

    // Valid INI parsing + reload propagation
    std::string err;
    kuro::KuroConfig cfg{};
    CHECK(kuro::parseUnifiedConfigText(
        "[General]\nDevMode = true\ncameraTraceEnabled = true\ncameraDumpKey = P\n"
        "paynSprayTraceEnabled = true\nunlockTraceEnabled = true\nvehicleDiagEnabled = true\n",
        cfg, &err));
    CHECK(cfg.devMode);
    CHECK(cfg.cameraTraceEnabled && cfg.cameraDumpKey == 'P');
    CHECK(cfg.paynSprayTraceEnabled && cfg.unlockTraceEnabled && cfg.vehicleDiagEnabled);

    // Alias key parsing
    CHECK(kuro::parseUnifiedConfigText(
        "[General]\ncamera_trace_enabled = true\npaynspray_obs_enabled = true\n"
        "unlock_poll_enabled = true\nvehicle_trace_enabled = true\n",
        cfg, &err));
    CHECK(cfg.cameraTraceEnabled && cfg.paynSprayTraceEnabled && cfg.unlockTraceEnabled && cfg.vehicleDiagEnabled);

    CHECK(kuro::parseUnifiedConfigText("[General]\nDevMode = false\ncameraDumpKey = NONE\n", cfg, &err));
    CHECK(!cfg.devMode);
    CHECK(cfg.cameraDumpKey == 0);

    // Malformed DevMode / cameraTraceEnabled / cameraDumpKey fail closed without mutating cfg
    cfg.devMode            = true;
    cfg.cameraTraceEnabled = true;
    cfg.cameraDumpKey      = 'O';
    CHECK(!kuro::parseUnifiedConfigText("[General]\nDevMode = maybe\n", cfg, &err));
    CHECK(cfg.devMode && cfg.cameraTraceEnabled && cfg.cameraDumpKey == 'O');
    CHECK(!kuro::parseUnifiedConfigText("[General]\ncameraTraceEnabled = maybe\n", cfg, &err));
    CHECK(!kuro::parseUnifiedConfigText("[General]\npaynSprayTraceEnabled = maybe\n", cfg, &err));
    CHECK(!kuro::parseUnifiedConfigText("[General]\nunlockTraceEnabled = maybe\n", cfg, &err));
    CHECK(!kuro::parseUnifiedConfigText("[General]\nvehicleDiagEnabled = maybe\n", cfg, &err));
    CHECK(!kuro::parseUnifiedConfigText("[General]\ncameraDumpKey = BADKEY\n", cfg, &err));
    CHECK(cfg.devMode && cfg.cameraTraceEnabled && cfg.cameraDumpKey == 'O');

    // Canonical serializer round-trips all per-trace enables and new key defaults (combatTraceKey = O, others = NONE)
    {
        kuro::KuroConfig custom{};
        custom.devMode               = true;
        custom.combatTraceEnabled    = true;
        custom.cameraTraceEnabled    = false;
        custom.paynSprayTraceEnabled = true;
        custom.unlockTraceEnabled    = true;
        custom.vehicleDiagEnabled    = false;
        const std::string text = kuro::serializeUnifiedConfigText(custom);
        CHECK(text.find("combatTraceKey       = O") != std::string::npos ||
              text.find("combatTraceKey        = O") != std::string::npos);
        CHECK(text.find("cameraDumpKey        = NONE") != std::string::npos ||
              text.find("cameraDumpKey         = NONE") != std::string::npos);
        CHECK(text.find("paynSprayObsKey      = NONE") != std::string::npos ||
              text.find("paynSprayObsKey       = NONE") != std::string::npos);
        CHECK(text.find("phoneTraceKey        = NONE") != std::string::npos ||
              text.find("phoneTraceKey         = NONE") != std::string::npos);
        kuro::KuroConfig rt{};
        CHECK(kuro::parseUnifiedConfigText(text, rt, &err));
        CHECK(rt == custom);
    }

    // Menu visibility gating: DevMode=false hides Cyberpunk (WIP) and all trace rows
    FakeBridge bridge;
    FakeSubmodules subs;
    kuro::FeatureService service(bridge, &subs);
    kuro::MenuModel model;
    model.open = true;

    subs.devMode = false;
    model.page = kuro::Page::Home;
    model.rebuild(service.snapshot());
    CHECK(model.rows.size() == 7u);
    CHECK(model.rows[3].label == "Saved Vehicles");
    for (const auto& row : model.rows) {
        CHECK(row.label != "Criminal Profile");
        CHECK(row.label != "Restricted Areas");
        CHECK(row.label != "Cyberpunk (WIP)");
    }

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
    CHECK(subs.camAutoGrabToggleCalls == 0 && !subs.camAutoGrab);

    // DevMode ON with all individual trace flags OFF: ZERO trace rows shown on ToolsUnlocks or CameraFix, and all actions fail closed!
    CHECK(kuro::kEnableDevCameraGrab);
    CHECK(!kuro::kEnableLegacyDevDumps);
    subs.devMode = true;
    model.page = kuro::Page::Home;
    model.rebuild(service.snapshot());
    CHECK(model.rows.size() == 7u);
    CHECK(model.rows[3].label == "Saved Vehicles");
    for (const auto& row : model.rows) {
        CHECK(row.label != "Criminal Profile");
        CHECK(row.label != "Restricted Areas");
        CHECK(row.label != "Cyberpunk (WIP)");
    }
    model.page = kuro::Page::CyberpunkWip;
    model.rebuild(service.snapshot());
    CHECK(model.page == kuro::Page::Home);

    model.page = kuro::Page::ToolsUnlocks;
    model.rebuild(service.snapshot());
    CHECK(model.rows.size() == 8u);
    for (const auto& row : model.rows) {
        CHECK(row.action != kuro::ActionType::ToggleUnlockPollRecord);
        CHECK(row.action != kuro::ActionType::DumpUnlockSnapshot);
        CHECK(row.action != kuro::ActionType::DumpVehicleInfo);
        CHECK(row.action != kuro::ActionType::TogglePaynSprayObserver);
        CHECK(row.action != kuro::ActionType::TriggerPhoneTraceGrab);
        CHECK(row.action != kuro::ActionType::TriggerCombatTraceGrab);
    }

    model.page = kuro::Page::CameraFix;
    model.rebuild(service.snapshot());
    CHECK(model.rows.size() == 7u);
    service.apply({kuro::ActionType::DumpCameraSnapshot, 0, -1, 0, 0.0f}, model);
    CHECK(subs.dumpCamCalls == 0 && model.feedback.find("cameraTraceEnabled") != std::string::npos);

    // Enabling cameraTraceEnabled reveals Camera Trace rows only (with default Write .txt when key is NONE)
    subs.cameraTraceEnabled = true;
    model.rebuild(service.snapshot());
    CHECK(model.rows.size() == 10u);
    CHECK(model.rows[6].label == "Dump Camera State");
    CHECK(model.rows[6].value == "Write .txt");
    CHECK(model.rows[6].detail.find(kuro::kDevModeWarning) != std::string::npos);
    CHECK(model.rows[6].action == kuro::ActionType::DumpCameraSnapshot);
    CHECK(model.rows[7].label == "Camera Auto-Grab");
    CHECK(model.rows[7].value == "OFF");
    CHECK(model.rows[7].action == kuro::ActionType::ToggleCameraAutoGrab);
    CHECK(model.rows[8].label == "Record Camera Trace");
    CHECK(model.rows[8].value == "Trigger -10s..+10s");
    CHECK(model.rows[8].action == kuro::ActionType::ToggleCameraTraceRecord);

    // Binding cameraDumpKey displays Key: <label>
    subs.cameraDumpKeyLabel = "P";
    model.rebuild(service.snapshot());
    CHECK(model.rows[6].value == "Key: P");

    service.apply({model.rows[6].action, 0, -1, 0, 0.0f}, model);
    CHECK(subs.dumpCamCalls == 1);
    service.apply({model.rows[8].action, 0, -1, 0, 0.0f}, model);
    CHECK(subs.camTraceToggleCalls == 1 && subs.camTraceRecording);
    model.rebuild(service.snapshot());
    CHECK(model.rows[7].value == "OFF");
    CHECK(model.rows[8].value == "Capturing (11s)");
    service.apply({model.rows[7].action, 0, -1, 0, 0.0f}, model);
    CHECK(subs.camAutoGrabToggleCalls == 1 && subs.camAutoGrab);
    model.rebuild(service.snapshot());
    CHECK(model.rows[7].value == "ON (Armed)");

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
    CHECK(!defCfg.cameraAutoGrab);
    std::string err;
    kuro::KuroConfig cfg{};
    CHECK(kuro::parseUnifiedConfigText("[General]\nDevMode = true\n", cfg, &err));
    CHECK(cfg.devMode && !cfg.cameraTraceEnabled && !cfg.cameraAutoGrab && cfg.cameraDumpKey == 0);
    CHECK(kuro::parseUnifiedConfigText("[General]\nDevMode = true\ncameraAutoGrab = true\n", cfg, &err));
    CHECK(cfg.cameraAutoGrab);
    CHECK(!kuro::parseUnifiedConfigText("[General]\ncameraAutoGrab = bogus\n", cfg, &err));
    CHECK(cfg.cameraAutoGrab);

    kuro::KuroConfig lastDisk{};
    kuro::KuroConfig reloaded{};
    kuro::KuroConfig live{};
    live.cameraAutoGrab = true;
    CHECK(kuro::mergeUnifiedConfigReload(lastDisk, reloaded, live).cameraAutoGrab);
    lastDisk.cameraAutoGrab = true;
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
    // The same cinematic must leave the slot free and pre-roll warm by default.
    {
        kuro::CameraRollingCapture manual;
        CHECK(manual.pushTick(makeSnap(10000u), defCfg.cameraAutoGrab) == kuro::CameraRollingEvent::None);
        CHECK(manual.pushTick(t0, defCfg.cameraAutoGrab) == kuro::CameraRollingEvent::None);
        CHECK(!manual.capturing());
        CHECK(manual.triggerManual(t0));
        CHECK(manual.pushTick(makeSnap(30000u), false) == kuro::CameraRollingEvent::ReadyToFlush);
        kuro::CameraRollingReportBundle report{};
        CHECK(manual.takeReadyReport(report));
        CHECK(!report.isAuto && report.preTickCount == 2u);
        CHECK(report.windowStartMs == 10000u && report.windowEndMs == 30000u);
    }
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

void testCameraContextCensus() {
    std::array<uint8_t, 0x2D0> mgr{};
    std::array<uint8_t, 0x35> ctx{};
    std::array<uint8_t, 0x27> meta{};
    uint8_t provider = 3u;
    std::array<uintptr_t, 64> entries{};
    auto put = [](auto& bytes, std::size_t offset, auto value) {
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    };
    put(mgr, 0x2C0, uintptr_t{0x1234});
    put(mgr, 0x2C8, &provider);
    put(mgr, 0x27C, 64u);
    put(mgr, 0x280, entries.data());
    entries[0] = 1u; // unreadable, next is null, last is valid
    entries.back() = reinterpret_cast<uintptr_t>(ctx.data());
    put(ctx, 0, meta.data());
    ctx[0x34] = 0x19u;
    put(meta, 0, cf::kCamBehavHashJumpCandidate);
    put(meta, 0x10, 10u);
    put(meta, 0x14, 20u);
    put(meta, 0x18, 30u);
    meta[0x26] = 0x81u;

    kuro::CameraDiagSnapshot snap{};
    snap.mem.baseValid = snap.mem.hasCamMgrPtr = true;
    snap.mem.camMgrPtr = reinterpret_cast<uintptr_t>(mgr.data());
    CHECK(kuro::captureCameraContextCensus(snap).empty());
    snap.devMode = true;
    CHECK(kuro::captureCameraContextCensus(snap).find("unavailable") != std::string::npos);
    snap.cameraAnchorsMatched = true;
    const auto before = mgr;
    snap.contextCensus = kuro::captureCameraContextCensus(snap);
    const auto state = kuro::formatCameraStateReport(snap, {});
    CHECK(state.find("mgr+0x2C0=0x1234 mgr+0x2C8=0x") != std::string::npos);
    CHECK(state.find("*(mgr+0x2C8)=0x3") != std::string::npos);
    CHECK(state.find("ctx[0] unavailable") != std::string::npos);
    CHECK(state.find("ctx[1] unavailable") != std::string::npos);
    CHECK(state.find("ctx[63] key=0xC413746F metadata+0x10=0x0000000A +0x14=0x00000014 +0x18=0x0000001E") != std::string::npos);
    CHECK(state.find("+0x26=0x81 bit0=1 ctx+0x34=0x19") != std::string::npos);
    CHECK(mgr == before && provider == 3u && ctx[0x34] == 0x19u);
    snap.contextCensus.clear();
    kuro::CameraRollingCapture rolling{};
    CHECK(rolling.triggerManual(snap));
    meta[0x26] = 0x80u;
    put(mgr, 0x2C8, uintptr_t{1});
    kuro::CameraRollingReportBundle bundle{};
    snap.timestampMs = 10;
    CHECK(rolling.forceFinishNow(snap, bundle));
    const auto trace = kuro::formatCameraRollingReport(bundle, {}, 0u, {});
    CHECK(trace.find("+0x26=0x81 bit0=1") < trace.find("+0x26=0x80 bit0=0"));
    CHECK(trace.find("+0x26=0x80 bit0=0") != std::string::npos);
    CHECK(trace.find("*(mgr+0x2C8)=N/A") != std::string::npos);
    put(mgr, 0x27C, 65u);
    CHECK(kuro::captureCameraContextCensus(snap).find("exceeds limit, skipped") != std::string::npos);
    put(mgr, 0x280, uintptr_t{0});
    put(mgr, 0x27C, 1u);
    CHECK(kuro::captureCameraContextCensus(snap).find("array(+0x280) unavailable") != std::string::npos);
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

    auto edge = wrapped.back();
    edge.argU32 = cf::kCamBehavHashJumpCandidate;
    edge.argU32_2 = static_cast<uint32_t>(cf::ContextGateAction::PassThroughDisabled);
    edge.forwarded = 0;
    edge.forceFlag = 256;
    edge.allowStop = 1;
    edge.swap = cf::GuardState::Inactive;
    edge.jumpStory = {cf::GuardState::Inactive, false, true, true};
    snap.mem.imageBase = 0x140000000ull;
    edge.returnAddress = 0x1450697FFull;
    const auto report = kuro::formatCameraStateReport(snap, {edge});
    CHECK(report.find("0xC413746F(jump_candidate) action=pass_disabled") != std::string::npos);
    CHECK(report.find("forceFlag=256 allowStop=1 swap=inactive") != std::string::npos);
    CHECK(report.find("storyFresh=1 storyBlocked=0 sampledCutscene=inactive inVehicle=1") != std::string::npos);
    CHECK(report.find("base+0x050697FF") != std::string::npos);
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
    // 1. 6th split target identity tier: VehicleReg (8/8 anchors) degrades independently
    mm::PeIdentity goodPe{true, 0x8664u, mm::kExpectedCoffStamp, mm::kExpectedPeImageSize};
    const auto partialReg = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u, 18u, 5u, 5u, 7u);
    CHECK(partialReg.coreMatched && partialReg.cameraDetourMatched && partialReg.unlockMatched &&
          partialReg.cameraDiagMatched && partialReg.vehicleDiagMatched && !partialReg.vehicleRegMatched);
    CHECK(partialReg.vehicleRegVa(mm::kRvaVehIdToInvComp) == 0u);
    CHECK(partialReg.vehicleRegVa(mm::kRvaInvRemoveItem) == 0u);
    CHECK(partialReg.vehicleRegVa(mm::kRvaItemDbFind) == 0u);
    CHECK(partialReg.vehicleRegVa(mm::kRvaKeysSetEntitled) == 0u);
    CHECK(partialReg.vehicleRegVa(mm::kRvaKeysEntitledSet) == 0u);
    CHECK(partialReg.vehicleRegVa(mm::kRvaVehIdToBindComp) == 0u);
    CHECK(partialReg.vehicleRegVa(mm::kRvaVehBindSetter) == 0u);

    const auto fullReg = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u, 18u, 5u, 5u, 8u);
    CHECK(fullReg.vehicleRegMatched);
    CHECK(fullReg.vehicleRegVa(mm::kRvaVehIdToInvComp) == 0x144E68150ull);
    CHECK(fullReg.vehicleRegVa(mm::kRvaModelItemKeysImpl) == 0x144AAFC20ull);
    CHECK(fullReg.vehicleRegVa(mm::kRvaInvRemoveItem) == 0x142EC0D10ull);
    CHECK(fullReg.vehicleRegVa(mm::kRvaItemDbFind) == 0x140B1ED80ull);
    CHECK(fullReg.vehicleRegVa(mm::kRvaKeysSetEntitled) == 0x140767D60ull);
    CHECK(fullReg.vehicleRegVa(mm::kRvaKeysEntitledSet) == 0x1456F0CD0ull);
    CHECK(fullReg.vehicleRegVa(mm::kRvaVehIdToBindComp) == 0x1450DA490ull);
    CHECK(fullReg.vehicleRegVa(mm::kRvaVehBindSetter) == 0x145DE4A50ull);

    // 2. Both registration actions respect Story Lock regardless of DevMode.
    FakeBridge bridge;
    FakeSubmodules subs;
    kuro::FeatureService service(bridge, &subs);
    kuro::MenuModel model;
    model.open = true;
    model.page = kuro::Page::ToolsUnlocks;

    // Standard menu: registration actions and live Do Not Disturb are visible and callable in free roam.
    subs.devMode = false;
    bridge.story = {true, false, false};
    model.rebuild(service.snapshot());
    CHECK(model.rows.size() == 8u);
    CHECK(model.rows[3].label == "Register Current Car" && model.rows[3].value == "Ready" && model.rows[3].enabled);
    CHECK(model.rows[4].label == "Register High-End Car" && model.rows[4].value == "Ready" && model.rows[4].enabled);
    CHECK(model.rows[5].label == "Do Not Disturb");
    CHECK(model.rows[4].action == kuro::ActionType::RegisterCurrentVehiclePnsDev);
    CHECK(model.rows[4].detail.find("locked trackers") != std::string::npos);
    CHECK(model.rows[4].detail.find("slot 0") != std::string::npos);
    service.apply({model.rows[4].action, 0, -1, 0, 0.0f}, model);
    CHECK(subs.registerVehPnsDevCalls == 1);
    CHECK(model.feedback.find("High-End") != std::string::npos);
    service.apply({kuro::ActionType::RegisterCurrentVehiclePns, 0, -1, 0, 0.0f}, model);
    CHECK(subs.registerVehPnsCalls == 1);
    CHECK(model.feedback.find("Car registered (Game PnS)") != std::string::npos);

    // DevMode OFF + Story Lock active (mission): promoted Register Current Car shows Blocked & refused
    bridge.story = {true, true, false};
    model.rebuild(service.snapshot());
    CHECK(model.rows[3].label == "Register Current Car" && model.rows[3].value == "Blocked" && !model.rows[3].enabled);
    service.apply({kuro::ActionType::RegisterCurrentVehiclePns, 0, -1, 0, 0.0f}, model);
    CHECK(subs.registerVehPnsCalls == 1);
    CHECK(model.feedback.find("Story Lock blocked") != std::string::npos);

    CHECK(model.rows[4].value == "Blocked" && !model.rows[4].enabled);
    service.apply({kuro::ActionType::RegisterCurrentVehiclePnsDev, 0, -1, 0, 0.0f}, model);
    CHECK(subs.registerVehPnsDevCalls == 1);
    CHECK(model.feedback.find("Story Lock blocked Register High-End Car") != std::string::npos);

    // DevMode ON + Story Lock active (mission): both registration rows show Blocked & disabled; Forced row is retired
    subs.devMode = true;
    bridge.story = {true, true, false};
    model.rebuild(service.snapshot());
    const std::size_t regPnsIdx    = 3u;
    const std::size_t regPnsDevIdx = 4u;
    CHECK(model.rows.size() == 8u); // All individual traces default OFF -> hidden even in DevMode
    CHECK(model.rows[regPnsDevIdx].label == "Register High-End Car");
    CHECK(model.rows[regPnsDevIdx].value == "Blocked");
    CHECK(!model.rows[regPnsDevIdx].enabled);
    CHECK(model.rows[regPnsIdx].label == "Register Current Car");
    CHECK(model.rows[regPnsIdx].value == "Blocked");
    CHECK(!model.rows[regPnsIdx].enabled);
    service.apply({kuro::ActionType::RegisterCurrentVehiclePns, 0, -1, 0, 0.0f}, model);
    CHECK(subs.registerVehPnsCalls == 1);
    CHECK(model.feedback.find("Story Lock blocked") != std::string::npos);
    service.apply({kuro::ActionType::RegisterCurrentVehiclePnsDev, 0, -1, 0, 0.0f}, model);
    CHECK(subs.registerVehPnsDevCalls == 1);
    CHECK(model.feedback.find("Story Lock blocked") != std::string::npos);

    // DevMode ON + Busy / Mutual Exclusion / Faulted / Unavailable states disable rows cleanly
    bridge.story = {true, false, false};
    subs.vehicleRegPnsBusy = true;
    model.rebuild(service.snapshot());
    CHECK(model.rows[regPnsIdx].value == "Running..." && !model.rows[regPnsIdx].enabled);
    CHECK(model.rows[regPnsDevIdx].value == "Locked" && !model.rows[regPnsDevIdx].enabled);
    subs.vehicleRegPnsBusy = false;
    subs.vehicleRegPnsDevBusy = true;
    model.rebuild(service.snapshot());
    CHECK(model.rows[regPnsIdx].value == "Locked" && !model.rows[regPnsIdx].enabled);
    CHECK(model.rows[regPnsDevIdx].value == "Running..." && !model.rows[regPnsDevIdx].enabled);
    subs.vehicleRegPnsDevBusy = false;
    subs.vehicleRegPnsFaulted = true;
    subs.vehicleRegPnsDevFaulted = true;
    model.rebuild(service.snapshot());
    CHECK(model.rows[regPnsIdx].value == "Faulted" && !model.rows[regPnsIdx].enabled);
    CHECK(model.rows[regPnsDevIdx].value == "Faulted" && !model.rows[regPnsDevIdx].enabled);
    subs.vehicleRegPnsFaulted = false;
    subs.vehicleRegPnsDevFaulted = false;
    subs.vehicleRegPnsReady = false;
    subs.vehicleRegPnsDevReady = false;
    model.rebuild(service.snapshot());
    CHECK(model.rows[regPnsIdx].value == "Unavailable" && !model.rows[regPnsIdx].enabled);
    CHECK(model.rows[regPnsDevIdx].value == "Unavailable" && !model.rows[regPnsDevIdx].enabled);

    // DevMode ON + free roam + ready: both buttons execute cleanly
    subs.vehicleRegPnsReady = true;
    subs.vehicleRegPnsDevReady = true;
    model.rebuild(service.snapshot());
    CHECK(model.rows[regPnsIdx].value == "Ready" && model.rows[regPnsIdx].enabled);
    CHECK(model.rows[regPnsDevIdx].value == "Ready" && model.rows[regPnsDevIdx].enabled);
    service.apply({kuro::ActionType::RegisterCurrentVehiclePns, 0, -1, 0, 0.0f}, model);
    CHECK(subs.registerVehPnsCalls == 2);
    CHECK(model.feedback.find("Car registered (Game PnS)") != std::string::npos);
    service.apply({kuro::ActionType::RegisterCurrentVehiclePnsDev, 0, -1, 0, 0.0f}, model);
    CHECK(subs.registerVehPnsDevCalls == 2);
    CHECK(model.feedback.find("Car registered (High-End)") != std::string::npos);

    // 3. Road vehicle class filter (civilian road only; rejects boats/aircraft/trains/emergency/military)
    CHECK(kuro::isSupportedRoadVehicleClass(0));    // Compacts
    CHECK(kuro::isSupportedRoadVehicleClass(6));    // Sports
    CHECK(kuro::isSupportedRoadVehicleClass(8));    // Motorcycles
    CHECK(!kuro::isSupportedRoadVehicleClass(18));  // Emergency/Police excluded
    CHECK(!kuro::isSupportedRoadVehicleClass(19));  // Military excluded
    CHECK(!kuro::isSupportedRoadVehicleClass(-1));
    CHECK(!kuro::isSupportedRoadVehicleClass(14));  // Boats
    CHECK(!kuro::isSupportedRoadVehicleClass(15));  // Helicopters
    CHECK(!kuro::isSupportedRoadVehicleClass(16));  // Planes
    CHECK(!kuro::isSupportedRoadVehicleClass(21));  // Trains
    CHECK(kuro::isExclusiveStoryInstId(0xFBC312FDu));
    CHECK(kuro::isExclusiveStoryInstId(0xFDC63D86u));
    CHECK(kuro::isExclusiveStoryInstId(0x58AA0CBEu));
    CHECK(!kuro::isExclusiveStoryInstId(0x55456CD8u));
    CHECK(kuro::isLockedTrackerMod(kuro::kTrackerModLockedA));
    CHECK(kuro::isLockedTrackerMod(kuro::kTrackerModLockedB));
    CHECK(!kuro::isLockedTrackerMod(0x3A402C7Eu));
    CHECK(kuro::isSupportedOwnerCharHash(kuro::kCharHashJason));
    CHECK(kuro::isSupportedOwnerCharHash(kuro::kCharHashLucia));
    CHECK(!kuro::isSupportedOwnerCharHash(0u));
    CHECK(!kuro::isSupportedOwnerCharHash(0xDEADBEEFu));

    // 3b. ItemDB 0x68-stride liveKey (+0x30) -> storageItem (+0x00) resolver strictly filtered by class 0xDD245B9C (+0x18)
    {
        struct TestRow {
            uint32_t storageItem;
            uint32_t classHash;
            uint32_t liveKey;
        };
        const std::vector<TestRow> fixtures = {
            // Decoy non-vehicle row with matching liveKey MUST be rejected!
            {0xBAD00001u, 0x11223344u, 0xD558906Au},
            // Verified 1.0.2.1 vehicle mappings from live captures + catalog_sp
            {0x3262A68Du, kuro::kItemClassVehicle, 0x31064503u},  // PreOwnedSUV
            {0xCAC34113u, kuro::kItemClassVehicle, 0xD558906Au},  // SmallRed
            {0x0D9C71B0u, kuro::kItemClassVehicle, 0xAB64413Bu},  // SmallBlack
            {0x34F0C579u, kuro::kItemClassVehicle, 0xAFA90497u},  // bogan
            {0x2D22FA8Du, kuro::kItemClassVehicle, 0x55A7A961u},  // truck
            {0x92ED7092u, kuro::kItemClassVehicle, 0xFC517ACCu},  // Lucia
            {0x207709B7u, kuro::kItemClassVehicle, 0xE9AC8678u},  // starter
        };
        std::vector<uint8_t> table(fixtures.size() * kuro::kItemDbRowStride, 0u);
        for (size_t i = 0u; i < fixtures.size(); ++i) {
            uint8_t* row = table.data() + i * kuro::kItemDbRowStride;
            std::memcpy(row + kuro::kItemDbRowOffItemHash,  &fixtures[i].storageItem, 4u);
            std::memcpy(row + kuro::kItemDbRowOffClassHash, &fixtures[i].classHash,   4u);
            std::memcpy(row + kuro::kItemDbRowOffLiveKey,   &fixtures[i].liveKey,     4u);
        }
        CHECK(kuro::resolveVehicleStorageItemFromRows(nullptr, 8u, 0xD558906Au) == 0u);
        CHECK(kuro::resolveVehicleStorageItemFromRows(table.data(), 0u, 0xD558906Au) == 0u);
        CHECK(kuro::resolveVehicleStorageItemFromRows(table.data(), 70000u, 0xD558906Au) == 0u);
        CHECK(kuro::resolveVehicleStorageItemFromRows(table.data(), static_cast<uint32_t>(fixtures.size()), 0u) == 0u);
        // Must skip decoy row 0 and return true storage item 0xCAC34113
        CHECK(kuro::resolveVehicleStorageItemFromRows(table.data(), static_cast<uint32_t>(fixtures.size()), 0xD558906Au) == 0xCAC34113u);
        CHECK(kuro::resolveVehicleStorageItemFromRows(table.data(), static_cast<uint32_t>(fixtures.size()), 0x31064503u) == 0x3262A68Du);
        CHECK(kuro::resolveVehicleStorageItemFromRows(table.data(), static_cast<uint32_t>(fixtures.size()), 0xAB64413Bu) == 0x0D9C71B0u);
        CHECK(kuro::resolveVehicleStorageItemFromRows(table.data(), static_cast<uint32_t>(fixtures.size()), 0xAFA90497u) == 0x34F0C579u);
        CHECK(kuro::resolveVehicleStorageItemFromRows(table.data(), static_cast<uint32_t>(fixtures.size()), 0x55A7A961u) == 0x2D22FA8Du);
        CHECK(kuro::resolveVehicleStorageItemFromRows(table.data(), static_cast<uint32_t>(fixtures.size()), 0xFC517ACCu) == 0x92ED7092u);
        CHECK(kuro::resolveVehicleStorageItemFromRows(table.data(), static_cast<uint32_t>(fixtures.size()), 0xE9AC8678u) == 0x207709B7u);
        CHECK(kuro::resolveVehicleStorageItemFromRows(table.data(), static_cast<uint32_t>(fixtures.size()), 0xDEADBEEFu) == 0u);
    }

    // 3c. Personal vehicle slot protection & non-destructive v4 slot selection (NEVER evicts, NEVER touches Lucia/garage/exclusive)
    {
        CHECK(kuro::isModifiablePersonalVehicleSlot(kuro::kSlotIdVehicle0));
        CHECK(!kuro::isModifiablePersonalVehicleSlot(kuro::kSlotIdVehicle1));
        CHECK(kuro::isModifiablePersonalVehicleSlot(kuro::kSlotIdVehicle2));
        CHECK(kuro::isModifiablePersonalVehicleSlot(kuro::kSlotIdVehicle3));
        CHECK(kuro::isModifiablePersonalVehicleSlot(kuro::kSlotIdVehicle4));
        CHECK(kuro::isModifiablePersonalVehicleSlot(kuro::kSlotIdVehicle13));
        CHECK(!kuro::isModifiablePersonalVehicleSlot(kuro::kSlotVehicleStorageGarage));
        CHECK(!kuro::isModifiablePersonalVehicleSlot(kuro::kSlotVehicleStorageExclusive));
        CHECK(!kuro::isModifiablePersonalVehicleSlot(0u));

        auto makeEntry = [](uint32_t slot, uint32_t item, uint32_t instId, uint32_t stateId, uint8_t b38) {
            kuro::PersonalVehicleSlotEntry e{};
            e.slotHash         = slot;
            e.found            = true;
            e.itemHash         = item;
            e.guidLo           = 0x1000ull + slot;
            e.guidHi           = 0x2000ull;
            e.hasVehMeta       = true;
            e.vehMetaWords[3u] = instId;
            e.vehMetaWords[6u] = stateId;
            e.vehMetaWords[12u] = b38;
            return e;
        };

        kuro::PersonalVehicleSlotState tree{};
        tree.inventoryLoaded = true;
        tree.personalFound   = true;
        tree.personalGuidLo  = 0x1111ull;
        tree.personalGuidHi  = 0x2222ull;
        tree.slots.push_back(makeEntry(kuro::kSlotIdVehicle1, 0x92ED7092u, 0xFDADCF0Eu, 0xF851126Bu, 1u));
        tree.slots.push_back(makeEntry(kuro::kSlotIdVehicle3, 0x3262A68Du, 0xD7D1FB9Eu, 0x4444BB6Bu, 1u));
        tree.otherContainerInstIds = {0xFDADCF0Eu, 0x437C95CCu};  // Lucia + garage car

        const std::vector<uint32_t> declared5 = {
            kuro::kSlotIdVehicle0, kuro::kSlotIdVehicle1, kuro::kSlotIdVehicle2,
            kuro::kSlotIdVehicle3, kuro::kSlotIdVehicle4
        };

        // Empty or protected-only declared-slot list MUST fail closed (no hardcoded fallback!)
        kuro::SlotSelectionResult sel{};
        CHECK(kuro::choosePersonalVehicleTargetSlotV4(tree, {}, 0x55456CD8u, sel) == 0u && sel.noDeclaredSlots);
        CHECK(kuro::choosePersonalVehicleTargetSlotV4(tree, {kuro::kSlotIdVehicle1}, 0x55456CD8u, sel) == 0u && sel.noDeclaredSlots);

        // Exclusive story instId -> blocked fail-closed
        CHECK(kuro::choosePersonalVehicleTargetSlotV4(tree, declared5, 0xFBC312FDu, sel) == 0u && sel.blockedExclusive);
        // Car already stored in garage/Lucia -> blocked fail-closed
        CHECK(kuro::choosePersonalVehicleTargetSlotV4(tree, declared5, 0x437C95CCu, sel) == 0u && sel.blockedOtherContainer);
        CHECK(kuro::choosePersonalVehicleTargetSlotV4(tree, declared5, 0xFDADCF0Eu, sel) == 0u && sel.blockedOtherContainer);

        // Fresh car -> picks free slot 0
        CHECK(kuro::choosePersonalVehicleTargetSlotV4(tree, declared5, 0x55456CD8u, sel) == kuro::kSlotIdVehicle0 && !sel.reusedExisting);
        // Exact instId match -> reuses slot 3 idempotently
        CHECK(kuro::choosePersonalVehicleTargetSlotV4(tree, declared5, 0xD7D1FB9Eu, sel) == kuro::kSlotIdVehicle3 && sel.reusedExisting);

        // Occupy slots 0 (dead v3 leftover), 2 (dead v3 leftover), 4 (real car) -> ALL 4 modifiable slots full!
        tree.slots.push_back(makeEntry(kuro::kSlotIdVehicle0, 0x55CA9055u, 0u, 0u, 0u));
        tree.slots.push_back(makeEntry(kuro::kSlotIdVehicle2, 0x5D8D764Du, 0u, 0u, 0u));
        tree.slots.push_back(makeEntry(kuro::kSlotIdVehicle4, 0x6F433A91u, 0x55456CD8u, 0x59567482u, 1u));
        // MUST FAIL CLOSED (returns 0, allSlotsFull=true, reports 2 dead zero-meta leftovers, NEVER evicts slot 0!)
        CHECK(kuro::choosePersonalVehicleTargetSlotV4(tree, declared5, 0x99887766u, sel) == 0u &&
              sel.allSlotsFull && sel.occupiedSlotCount == 4u && sel.deadZeroMetaCount == 2u);

        // If container dynamically declares extra slot (e.g. slotid_vehicle_5) -> selects it without hardcoding 4 slots!
        std::vector<uint32_t> declared6 = declared5;
        declared6.push_back(kuro::kSlotIdVehicle5);
        CHECK(kuro::choosePersonalVehicleTargetSlotV4(tree, declared6, 0x99887766u, sel) == kuro::kSlotIdVehicle5 && !sel.allSlotsFull);
    }

    // 4. pickVehicleCatalogItem: prefers verified currentVehItem, falls back to verified ItemDB candidate
    auto fakeModelLookup = [](uint32_t itemKey, uint64_t& modelOut) -> bool {
        if (itemKey == 0x207709B7u) { modelOut = 0x1122334455667788ull; return true; }
        if (itemKey == 0x1C50690Bu) { modelOut = 0xAABBCCDDEEFF0011ull; return true; }
        return false;
    };
    CHECK(kuro::pickVehicleCatalogItem(0x207709B7u, {0x1C50690Bu}, 0x1122334455667788ull, fakeModelLookup) == 0x207709B7u);
    CHECK(kuro::pickVehicleCatalogItem(0u, {0xDEADBEEFu, 0x1C50690Bu}, 0xAABBCCDDEEFF0011ull, fakeModelLookup) == 0x1C50690Bu);
    CHECK(kuro::pickVehicleCatalogItem(0x1C50690Bu, {0xDEADBEEFu}, 0x1122334455667788ull, fakeModelLookup) == 0u);

    // 5. planVehicleRegStep v4 non-destructive + inline vehMeta state machine
    kuro::VehicleRegSession sess{};
    sess.targetItemHash = 0xCAC34113u;
    sess.targetSlotHash = kuro::kSlotIdVehicle0;
    sess.vehInstanceId  = 0x55456CD8u;
    sess.storedStateId  = 0x59567482u;
    sess.mods.push_back({0xAAA10001u, 0x11110001u, false, 0xFFFFFFFFu});
    sess.mods.push_back({0xAAA20002u, 0x22220002u, false, 0xFFFFFFFFu});

    // 5a. Missing personal container -> fail closed
    {
        kuro::PersonalVehicleSlotState tree{};
        const auto p = kuro::planVehicleRegStep(tree, sess);
        CHECK(p.failed && !p.finished);
    }

    // 5a2. Protected slotid_vehicle_1 or zero instId/stateId -> strictly fails closed!
    {
        kuro::PersonalVehicleSlotState tree{};
        tree.inventoryLoaded = true;
        tree.personalFound   = true;
        tree.personalGuidLo  = 0x1111ull;
        tree.personalGuidHi  = 0x2222ull;
        kuro::VehicleRegSession badSlotSess = sess;
        badSlotSess.targetSlotHash = kuro::kSlotIdVehicle1;
        CHECK(kuro::planVehicleRegStep(tree, badSlotSess).failed);

        kuro::VehicleRegSession zeroInstSess = sess;
        zeroInstSess.vehInstanceId = 0u;
        CHECK(kuro::planVehicleRegStep(tree, zeroInstSess).failed);

        kuro::VehicleRegSession zeroStateSess = sess;
        zeroStateSess.storedStateId = 0u;
        CHECK(kuro::planVehicleRegStep(tree, zeroStateSess).failed);
    }

    // 5b. Occupied slot 0 with different car OR different instId -> STRICTLY FAILS CLOSED (never removes!)
    {
        kuro::PersonalVehicleSlotState tree{};
        tree.inventoryLoaded = true;
        tree.personalFound   = true;
        tree.personalGuidLo  = 0x1111ull;
        tree.personalGuidHi  = 0x2222ull;
        kuro::PersonalVehicleSlotEntry s0{};
        s0.slotHash = kuro::kSlotIdVehicle0;
        s0.found    = true;
        s0.itemHash = 0xD5F56270u; // different car
        s0.guidLo   = 0x3333ull;
        s0.guidHi   = 0x4444ull;
        tree.slots.push_back(s0);

        const auto p1 = kuro::planVehicleRegStep(tree, sess);
        CHECK(p1.failed && !p1.finished && !p1.submitAddVehicle && !p1.writeVehMeta);

        // Same model itemHash but DIFFERENT non-zero instId -> also fails closed!
        tree.slots[0].itemHash         = 0xCAC34113u;
        tree.slots[0].hasVehMeta       = true;
        tree.slots[0].vehMetaWords[3u] = 0xDEADBEEFu;
        const auto p2 = kuro::planVehicleRegStep(tree, sess);
        CHECK(p2.failed && !p2.finished && !p2.writeVehMeta);
    }

    // 5c. Empty slot 2 -> submit add vehicle once, then wait
    {
        sess.targetSlotHash  = kuro::kSlotIdVehicle2;
        kuro::PersonalVehicleSlotState tree{};
        tree.inventoryLoaded = true;
        tree.personalFound   = true;
        tree.personalGuidLo  = 0x1111ull;
        tree.personalGuidHi  = 0x2222ull;

        const auto p1 = kuro::planVehicleRegStep(tree, sess);
        CHECK(!p1.failed && !p1.finished && p1.submitAddVehicle && p1.targetSlotHash == kuro::kSlotIdVehicle2);

        sess.addVehSubmitted = true;
        const auto p2 = kuro::planVehicleRegStep(tree, sess);
        CHECK(!p2.failed && !p2.finished && !p2.submitAddVehicle);
    }

    // 5d. Materialized target vehicle in slot 2 -> MUST write inline vehMeta BEFORE adding children!
    {
        kuro::PersonalVehicleSlotState tree{};
        tree.inventoryLoaded = true;
        tree.personalFound   = true;
        tree.personalGuidLo  = 0x1111ull;
        tree.personalGuidHi  = 0x2222ull;
        kuro::PersonalVehicleSlotEntry s2{};
        s2.slotHash = kuro::kSlotIdVehicle2;
        s2.found    = true;
        s2.itemHash = 0xCAC34113u;
        s2.guidLo   = 0x5555ull;
        s2.guidHi   = 0x6666ull;
        tree.slots.push_back(s2);

        const auto pMeta = kuro::planVehicleRegStep(tree, sess);
        CHECK(!pMeta.failed && !pMeta.finished && pMeta.writeVehMeta && !pMeta.submitAddTrunk && pMeta.submitModIndices.empty());

        sess.vehMetaWritten = true;
        const auto p1 = kuro::planVehicleRegStep(tree, sess);
        CHECK(!p1.failed && !p1.finished && !p1.writeVehMeta && p1.submitAddTrunk && p1.submitModIndices.size() == 2u);

        // Idempotent partial state: trunk + mod 0 present, mod 1 still missing
        tree.slots[0].childSlots = {kuro::kSlotIdTrunk, 0x11110001u};
        sess.trunkSubmitted = true;
        sess.mods[0].submitted = true;
        sess.modsSubmittedCount = 1u;
        const auto p2 = kuro::planVehicleRegStep(tree, sess);
        CHECK(!p2.failed && !p2.finished && !p2.submitAddTrunk &&
              p2.submitModIndices.size() == 1u && p2.submitModIndices[0] == 1u);

        // All children present -> finished
        tree.slots[0].childSlots.push_back(0x22220002u);
        const auto p3 = kuro::planVehicleRegStep(tree, sess);
        CHECK(!p3.failed && p3.finished);
    }

    // 6. Fake-host native ABI cell-layout test for VehicleReg natives
    struct RegMockState {
        kuro::EntityHandle16 veh{0x5005ull, 0x6006ull};
        bool stolenOk     = false;
        bool ownedOk      = false;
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
    uint32_t stateId = 0u;
    CHECK(ctrl.callAddVehicleToStoredStates(g_regMock.veh, true, stateId) && g_regMock.storedOk && stateId == 0x91FBB2B0u);
    uint64_t modelOut = 0u;
    CHECK(ctrl.callGetVehicleModelFromItem(0x207709B7u, modelOut) && g_regMock.modelFromOk && modelOut == 0xAABBCCDDull);
    uint32_t slotOut = 0u;
    CHECK(ctrl.callGetVehicleModItemSlot(0xAAA10001u, slotOut) && g_regMock.modSlotOk && slotOut == 0x11110001u);
    uint32_t curItemOut = 0u;
    CHECK(ctrl.callGetCurrentVehicleItem(g_regMock.veh, curItemOut) && g_regMock.curVehItemOk && curItemOut == 0x207709B7u);

    // 7. Report formatter smoke test
    sess.phase               = kuro::VehicleRegPhase::Completed;
    sess.entityId            = 0x00001234u;
    sess.activeCharHash      = kuro::kCharHashJason;
    sess.liveVehicleKey      = 0xD558906Au;
    sess.itemDbRowCount      = 27112u;
    sess.storedStateId       = 0x91FBB2B0u;
    sess.setStolenOk         = true;
    sess.setOwnedOk          = true;
    sess.keysEntitledApplied = true;
    sess.keysFlagsBefore     = 0x00000001u;
    sess.keysFlagsAfter      = 0x00400001u;
    sess.summary             = "Car registered (Exp v4): slotid_vehicle_2 item=0xCAC34113";
    const std::string regRep = kuro::formatVehicleRegReport(sess);
    CHECK(regRep.find("phase=Completed") != std::string::npos);
    CHECK(regRep.find("liveVehicleKey=0xD558906A") != std::string::npos);
    CHECK(regRep.find("resolvedStorageItem=0xCAC34113") != std::string::npos);
    CHECK(regRep.find("activeChar=0x072B3FF4(player_jason)") != std::string::npos);
    CHECK(regRep.find("targetSlot=0xA772847C(slotid_vehicle_2,reused=0)") != std::string::npos);
    CHECK(regRep.find("keysEntitled=1 keysFlags=0x00000001->0x00400001") != std::string::npos);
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
    CHECK(kuro::lookupKuroRowBlurb(kuro::Page::ToolsUnlocks, "Register Current Car", "fallback").find("personal") != std::string::npos);
    CHECK(kuro::lookupKuroRowBlurb(kuro::Page::ToolsUnlocks, "Register High-End Car", "fallback").find("locked trackers") != std::string::npos);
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

    // Disabled (redundant with VISE): uncomment live UI assertions below when restoring Criminal Profile.
    /*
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
    */
}

void testVise05VehicleDiagAndPaynSprayObserver() {
    // 1. 7th split anchor tier (Pay 'n' Spray Observer: 4/4 surgical anchors) fails closed independently of other tiers
    mm::PeIdentity goodPe{};
    goodPe.valid       = true;
    goodPe.machine     = 0x8664u;
    goodPe.coffStamp   = mm::kExpectedCoffStamp;
    goodPe.sizeOfImage = mm::kExpectedPeImageSize;

    const auto missPns = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u, 18u, 5u, 5u, 8u, 3u);
    CHECK(missPns.coreMatched && missPns.unlockMatched && missPns.vehicleRegMatched);
    CHECK(!missPns.paynSprayObsMatched);
    CHECK(missPns.paynSprayObsVa(mm::kRvaInvRemoveWorker) == 0u);
    CHECK(missPns.paynSprayObsVa(mm::kRvaTreeAddEntry) == 0u);
    CHECK(missPns.paynSprayObsVa(mm::kRvaTreeAddRecurse) == 0u);
    CHECK(missPns.paynSprayObsVa(mm::kRvaTreeAddValidate) == 0u);

    const auto fullPns = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u, 18u, 5u, 5u, 8u, 4u);
    CHECK(fullPns.paynSprayObsMatched);
    CHECK(fullPns.paynSprayObsVa(mm::kRvaInvRemoveWorker) == 0x141794D60ull);
    CHECK(fullPns.paynSprayObsVa(mm::kRvaTreeAddEntry) == 0x141113190ull);
    CHECK(fullPns.paynSprayObsVa(mm::kRvaTreeAddRecurse) == 0x142EB6790ull);
    CHECK(fullPns.paynSprayObsVa(mm::kRvaTreeAddValidate) == 0x142EB65C0ull);

    // 1b. Verify all 3 surgical tree-add prologues relocate cleanly AND live-installed sub-8B atomic patches preserve suffix bytes!
    {
        uint8_t relocOut[64]{};
        const auto rEntry = cf::relocateX64Prologue(
            mm::kBytesTreeAddEntry.data(), 7u,
            mm::kPreferredImageBase + mm::kRvaTreeAddEntry, relocOut, sizeof(relocOut));
        CHECK(rEntry.ok && rEntry.outBytes == 7u && rEntry.relocCount == 0u);

        const auto rRecurse = cf::relocateX64Prologue(
            mm::kBytesTreeAddRecurse.data(), 8u,
            mm::kPreferredImageBase + mm::kRvaTreeAddRecurse, relocOut, sizeof(relocOut));
        CHECK(rRecurse.ok && rRecurse.outBytes == 8u && rRecurse.relocCount == 0u);

        const auto rVal = cf::relocateX64Prologue(
            mm::kBytesTreeAddValidate.data(), 6u,
            mm::kPreferredImageBase + mm::kRvaTreeAddValidate, relocOut, sizeof(relocOut));
        CHECK(rVal.ok && rVal.outBytes == 6u && rVal.relocCount == 0u);

        // Regression test for sub-8B atomic near-relay install: verify patched target bytes at [nearPatchLen..7]
        // and the full instruction at target + nearPatchLen remain byte-for-byte intact, and trampoline jumps back
        // to target + nearPatchLen cleanly (TreeAddEntry 7B -> `48 83 EC 40`, TreeAddValidate 6B -> `48 83 EC 20`).
        void* synthPage = VirtualAlloc(nullptr, 4096u, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        CHECK(synthPage != nullptr);
        if (synthPage) {
            auto* entrySlot = static_cast<uint8_t*>(synthPage);
            auto* valSlot   = entrySlot + 128u;
            std::memcpy(entrySlot, mm::kBytesTreeAddEntry.data(), mm::kBytesTreeAddEntry.size());
            std::memcpy(valSlot, mm::kBytesTreeAddValidate.data(), mm::kBytesTreeAddValidate.size());

            // 7-byte atomic patch on TreeAddEntry: [0..4]=E9 rel32, [5..6]=90 90, [7..10]=48 83 EC 40 (sub rsp, 0x40)
            cf::X64Detour dEntry;
            std::atomic<void*> origEntry{nullptr};
            std::string err;
            CHECK(dEntry.install(entrySlot, reinterpret_cast<void*>(&testVise05VehicleDiagAndPaynSprayObserver),
                                 mm::kBytesTreeAddEntry, mm::kTreeAddEntryNearPatchLen, mm::kTreeAddEntryNearPatchLen,
                                 &origEntry, &err, false, true));
            CHECK(dEntry.mode() == cf::DetourMode::NearRelayAtomic);
            CHECK(entrySlot[0] == 0xE9u);
            CHECK(entrySlot[5] == 0x90u && entrySlot[6] == 0x90u);
            CHECK(entrySlot[7] == 0x48u && entrySlot[8] == 0x83u && entrySlot[9] == 0xECu && entrySlot[10] == 0x40u);
            const auto* trampEntry = static_cast<const uint8_t*>(origEntry.load(std::memory_order_acquire));
            CHECK(trampEntry != nullptr);
            if (trampEntry) {
                CHECK(std::memcmp(trampEntry, mm::kBytesTreeAddEntry.data(), 7u) == 0);
                CHECK(trampEntry[7] == 0xFFu && trampEntry[8] == 0x25u);
                uint64_t retTarget = 0u;
                std::memcpy(&retTarget, trampEntry + 13u, sizeof(retTarget));
                CHECK(retTarget == reinterpret_cast<uint64_t>(entrySlot + 7u));
            }
            CHECK(dEntry.restoreTargetBytes());
            CHECK(std::memcmp(entrySlot, mm::kBytesTreeAddEntry.data(), mm::kBytesTreeAddEntry.size()) == 0);
            CHECK(dEntry.releaseTrampoline(&origEntry, nullptr));

            // 6-byte atomic patch on TreeAddValidate: [0..4]=E9 rel32, [5]=90, [6..9]=48 83 EC 20 (sub rsp, 0x20)
            cf::X64Detour dVal;
            std::atomic<void*> origVal{nullptr};
            CHECK(dVal.install(valSlot, reinterpret_cast<void*>(&testVise05VehicleDiagAndPaynSprayObserver),
                               mm::kBytesTreeAddValidate, mm::kTreeAddValNearPatchLen, mm::kTreeAddValNearPatchLen,
                               &origVal, &err, false, true));
            CHECK(dVal.mode() == cf::DetourMode::NearRelayAtomic);
            CHECK(valSlot[0] == 0xE9u);
            CHECK(valSlot[5] == 0x90u);
            CHECK(valSlot[6] == 0x48u && valSlot[7] == 0x83u && valSlot[8] == 0xECu && valSlot[9] == 0x20u);
            const auto* trampVal = static_cast<const uint8_t*>(origVal.load(std::memory_order_acquire));
            CHECK(trampVal != nullptr);
            if (trampVal) {
                CHECK(std::memcmp(trampVal, mm::kBytesTreeAddValidate.data(), 6u) == 0);
                CHECK(trampVal[6] == 0xFFu && trampVal[7] == 0x25u);
                uint64_t retTarget = 0u;
                std::memcpy(&retTarget, trampVal + 12u, sizeof(retTarget));
                CHECK(retTarget == reinterpret_cast<uint64_t>(valSlot + 6u));
            }
            CHECK(dVal.restoreTargetBytes());
            CHECK(std::memcmp(valSlot, mm::kBytesTreeAddValidate.data(), mm::kBytesTreeAddValidate.size()) == 0);
            CHECK(dVal.releaseTrampoline(&origVal, nullptr));

            (void)VirtualFree(synthPage, 0u, MEM_RELEASE);
        }
    }

    // 1c. paynSprayObsKey INI default (NONE = 0), parsing, custom key, strict failure, and reload propagation
    {
        kuro::KuroConfig defCfg{};
        CHECK(!defCfg.paynSprayTraceEnabled && defCfg.paynSprayObsKey == 0);

        std::string err;
        kuro::KuroConfig cfg{};
        CHECK(kuro::parseUnifiedConfigText("[General]\nDevMode = true\npaynSprayTraceEnabled = true\npaynSprayObsKey = F9\n", cfg, &err));
        CHECK(cfg.paynSprayTraceEnabled && cfg.paynSprayObsKey == VK_F9);

        const auto merged = kuro::mergeUnifiedConfigReload(defCfg, cfg, defCfg);
        CHECK(merged.paynSprayTraceEnabled && merged.paynSprayObsKey == VK_F9);

        CHECK(kuro::parseUnifiedConfigText("[General]\npaynSprayObsKey = NONE\n", cfg, &err));
        CHECK(cfg.paynSprayObsKey == 0);

        cfg.paynSprayObsKey = VK_F8;
        CHECK(!kuro::parseUnifiedConfigText("[General]\npaynSprayObsKey = BADKEY\n", cfg, &err));
        CHECK(cfg.paynSprayObsKey == VK_F8);
    }

    // 2. Known vehicle storage hash labels, 64-bit model labels, and vehicle-slot filter
    CHECK(std::string(kuro::labelKnownVehicleHash(0x2255FA35u)) == "slotid_vehicle_0");
    CHECK(std::string(kuro::labelKnownVehicleHash(0x3262A68Du)) == "suv_storage_item");
    CHECK(std::string(kuro::labelKnownVehicleHash(0xCAC34113u)) == "small_red_storage_item");
    CHECK(std::string(kuro::labelKnownVehicleHash(0x0D9C71B0u)) == "small_black_storage_item");
    CHECK(std::string(kuro::labelKnownVehicleHash(0x05A6C39Du)) == "reason_mirrored_add");
    CHECK(std::string(kuro::labelKnownVehicleHash(0x82F1E033u)) == "reason_veh_store_add");
    CHECK(std::string(kuro::labelKnownVehicleHash(0xECEB95A9u)) == "reason_veh_store_sub");
    CHECK(std::string(kuro::labelKnownVehicleHash(0xCBE84D67u)) == "slotid_vehicle_4");
    CHECK(std::string(kuro::labelKnownVehicleHash(0xB687229Du)) == "slotid_vehicle_5");
    CHECK(std::string(kuro::labelKnownVehicleHash(0x7A5E4819u)) == "class_vehicle_mod");
    CHECK(std::string(kuro::labelKnownVehicleHash(0x8C570222u)) == "slot_tracker");
    CHECK(kuro::isVehicleStorageSlotHash(0xCBE84D67u));
    CHECK(kuro::isVehicleStorageSlotHash(0xB687229Du));
    CHECK(std::string(kuro::labelKnownVehicleHash(0x1142580Eu)) == "slotid_vehicle_1");
    CHECK(std::string(kuro::labelKnownVehicleHash(0xA772847Cu)) == "slotid_vehicle_2");
    CHECK(std::string(kuro::labelKnownVehicleHash(0xD6AA62EBu)) == "slotid_vehicle_3");
    CHECK(std::string(kuro::labelKnownVehicleHash(0x23C538BEu)) == "slotid_trunk");
    CHECK(std::string(kuro::labelKnownVehicleHash(0x9D966C16u)) == "vehicle_storage_personal");
    CHECK(std::string(kuro::labelKnownVehicleHash(0x34F0C579u)) == "bogan_storage_item");
    CHECK(std::string(kuro::labelKnownVehicleHash(0xAFA90497u)) == "bogan_live_key");
    CHECK(std::string(kuro::labelKnownVehicleHash(0x2D22FA8Du)) == "truck_storage_item");
    CHECK(std::string(kuro::labelKnownVehicleHash(0x55A7A961u)) == "truck_live_key");
    CHECK(std::string(kuro::labelKnownVehicleHash(0xD9F82267u)) == "truck_trunk_item");
    CHECK(std::string(kuro::labelKnownVehicleHash(0xDD245B9Cu)) == "class_vehicle_item");
    CHECK(kuro::labelKnownVehicleHash(0x12345678u) == nullptr);
    CHECK(std::string(kuro::labelKnownVehicleModel64(0xF2AE22B4FF884488ull)) == "bogan");
    CHECK(std::string(kuro::labelKnownVehicleModel64(0xD955DFF62D34D472ull)) == "meritlx");
    CHECK(kuro::labelKnownVehicleModel64(0x0123456789ABCDEFull) == nullptr);
    CHECK(kuro::isVehicleStorageSlotHash(0x2255FA35u));
    CHECK(kuro::isVehicleStorageSlotHash(0xA772847Cu));
    CHECK(kuro::isVehicleStorageSlotHash(0x54952067u));
    CHECK(kuro::isVehicleStorageSlotHash(0x23C538BEu));
    CHECK(!kuro::isVehicleStorageSlotHash(0xA1212100u));
    CHECK(!kuro::isVehicleStorageSlotHash(0xC4DE1C03u));

    // 3. Upgraded VISE 0.5.0 VehicleInfoSnapshot formatting
    kuro::VehicleInfoSnapshot vs{};
    vs.timestampMs         = 12345u;
    vs.hostAbiMajor        = 1u;
    vs.hostAbiMinor        = 5u;
    vs.hasHostTargetInfo   = true;
    vs.hostTargetBuild     = "1.0.2.1";
    vs.hostTargetBase      = 0x140000000ull;
    vs.hostTargetSize      = 184995840ull;
    vs.hostTargetStamp     = 0x6AF783D4u;
    vs.hasStoredCurrentVeh = true;
    vs.storedCurrentVeh    = true;
    vs.targetSource        = "current";
    vs.targetVeh           = {0x1111ull, 0x2222ull};
    vs.hasModelHash        = true;
    vs.modelHash           = 0xF2AE22B4FF884488ull;
    vs.hasParkedUnclaimed  = true;
    vs.parkedUnclaimed     = false;
    vs.hasCurrentVehItem   = true;
    vs.currentVehItem      = 0xAFA90497u;
    vs.hasScriptModItems   = true;
    vs.scriptModItemCount  = 2u;
    vs.scriptModItems      = {0x7C3AA78Fu, 0x1CEE5A42u};
    vs.structs.hasKeys     = true;
    vs.structs.keysPtr     = 0x26CED47B0ull;
    vs.structs.keysFlags10 = 0x00404024u;
    vs.structs.hasInvComp  = true;
    vs.structs.invCompPtr  = 0x269000100ull;
    vs.structs.invCompBoundKey = 0xAFA90497u;
    vs.structs.invCompModCount = 1u;
    vs.structs.invCompModItems = {0x7C3AA78Fu};
    CHECK(vs.structs.entitledBit22());
    CHECK(!vs.structs.bit23());

    kuro::InventorySnapshotNode node{};
    node.depth = 3u;
    node.slotHash = 0xA772847Cu;
    node.itemHash = 0x34F0C579u;
    node.quantity = 1;
    vs.inventoryLoaded = true;
    vs.vehicleStorageNodes.push_back(node);

    const std::string vehTxt = kuro::formatVehicleInfoReport(vs);
    CHECK(vehTxt.find("hostAbi=1.5") != std::string::npos);
    CHECK(vehTxt.find("viseTarget=1.0.2.1") != std::string::npos);
    CHECK(vehTxt.find("hasPlayerStoredCurrentVeh=1") != std::string::npos);
    CHECK(vehTxt.find("parkedUnclaimed=0") != std::string::npos);
    CHECK(vehTxt.find("currentVehItem=0xAFA90497") != std::string::npos);
    CHECK(vehTxt.find("scriptModItems(GET_MOD_ITEMS_ON_VEHICLE total=2, dumped=2)") != std::string::npos);
    CHECK(vehTxt.find("entitledBit22(b22)=1 bit23(b23)=0") != std::string::npos);
    CHECK(vehTxt.find("CVehicleInvComp=0x269000100 boundKey(+0x2E0)=0xAFA90497") != std::string::npos);
    CHECK(vehTxt.find("[slotid_vehicle_2 / bogan_storage_item]") != std::string::npos);

    // 4. Lock-free PaynSprayEventRing + full 5-event report formatting
    kuro::PaynSprayEventRing<8u> ring{};
    for (uint32_t i = 0u; i < 10u; ++i) {
        kuro::PaynSprayEvent e{};
        e.timestampMs = 1000u + i;
        e.kind        = kuro::PaynSprayEventKind::InvTxSubmit;
        e.txIdOrFilter = i;
        ring.push(e);
    }
    uint64_t dropped = 0u;
    const auto snapEvs = ring.snapshot(dropped);
    CHECK(snapEvs.size() == 8u);
    CHECK(dropped == 2u);
    ring.clear();
    CHECK(ring.totalCount() == 0u);

    kuro::PaynSprayCaptureReport rep{};
    rep.startedAtMs         = 10000u;
    rep.stoppedAtMs         = 22500u;
    rep.hostAbiMajor        = 1u;
    rep.hostAbiMinor        = 5u;
    rep.hooksInstalled      = 5u;
    rep.hooksTotal          = 5u;
    rep.viseTracerAvailable = false;
    rep.viseTracerGameHook  = false;
    rep.viseTracerHits      = 0u;
    rep.viseTracerUnique    = 0u;

    kuro::PaynSprayEvent eAdd{};
    eAdd.timestampMs = 11000u;
    eAdd.kind        = kuro::PaynSprayEventKind::InvAddOpInit;
    eAdd.callerRva   = 0x01234567u;
    eAdd.itemHash    = 0x34F0C579u;
    eAdd.slotHash    = 0xA772847Cu;
    eAdd.reason      = 0x2B95CC1Du;
    eAdd.quantity    = 1u;
    rep.events.push_back(eAdd);

    kuro::PaynSprayEvent eRem{};
    eRem.timestampMs = 11500u;
    eRem.kind        = kuro::PaynSprayEventKind::InvRemoveWorker;
    eRem.itemHash    = 0x207709B7u;
    eRem.slotHash    = 0x2255FA35u;
    eRem.reason      = 0x1FD3F26Bu;
    eRem.txIdOrFilter = 0x00010002u;
    rep.events.push_back(eRem);

    kuro::PaynSprayEvent eTreeEntry{};
    eTreeEntry.timestampMs = 12000u;
    eTreeEntry.kind        = kuro::PaynSprayEventKind::TreeAddEntry;
    eTreeEntry.callerRva   = 0x01112E10u;
    eTreeEntry.itemHash    = 0x2D22FA8Du;
    eTreeEntry.slotHash    = 0x2255FA35u;
    eTreeEntry.reason      = 0x2B95CC1Du;
    eTreeEntry.quantity    = 1u;
    eTreeEntry.guidLo      = 0x1111222233334444ull;
    eTreeEntry.guidHi      = 0x5555666677778888ull;
    eTreeEntry.objPtr      = 0x269010000ull;
    eTreeEntry.flagsBefore = 0u;
    eTreeEntry.flagsAfter  = 0u;
    rep.events.push_back(eTreeEntry);

    kuro::PaynSprayEvent eTreeRec{};
    eTreeRec.timestampMs  = 12010u;
    eTreeRec.kind         = kuro::PaynSprayEventKind::TreeAddRecurse;
    eTreeRec.callerRva    = 0x0111329Au;
    eTreeRec.itemHash     = 0x2D22FA8Du;
    eTreeRec.slotHash     = 0x2255FA35u;
    eTreeRec.reason       = 0x2B95CC1Du;
    eTreeRec.quantity     = 1u;
    eTreeRec.entityId     = 19u;
    eTreeRec.txIdOrFilter = 1u;
    eTreeRec.guidLo       = 0x1111222233334444ull;
    eTreeRec.guidHi       = 0x5555666677778888ull;
    eTreeRec.objPtr       = 0x269020000ull;
    eTreeRec.flagsBefore  = 0u;
    eTreeRec.flagsAfter   = 0u;
    rep.events.push_back(eTreeRec);

    kuro::PaynSprayEvent eTreeVal{};
    eTreeVal.timestampMs  = 12020u;
    eTreeVal.kind         = kuro::PaynSprayEventKind::TreeAddValidate;
    eTreeVal.callerRva    = 0x02EB6A04u;
    eTreeVal.itemHash     = 0x2D22FA8Du;
    eTreeVal.slotHash     = 0x2255FA35u;
    eTreeVal.txIdOrFilter = 1u;
    eTreeVal.objPtr       = 0x269020000ull;
    eTreeVal.guidLo       = 0x1111222233334444ull;
    eTreeVal.guidHi       = 0x5555666677778888ull;
    eTreeVal.flagsBefore  = 0u;
    rep.events.push_back(eTreeVal);

    rep.defSample.valid    = true;
    rep.defSample.itemKey  = 0x2D22FA8Du;
    rep.defSample.slotHash = 0x2255FA35u;
    rep.defSample.defPtr   = 0x269020000ull;
    rep.defSample.bodyPtr  = 0x269030000ull;
    rep.defSample.defBytes[0]  = 0x00u;
    rep.defSample.defBytes[1]  = 0x00u;
    rep.defSample.defBytes[2]  = 0x03u;
    rep.defSample.defBytes[3]  = 0x69u;
    rep.defSample.bodyValid = true;
    // Plant truck live key 0x55A7A961 at body +0x50 to verify little-endian dword formatting
    rep.defSample.bodyBytes[0x50] = 0x61u;
    rep.defSample.bodyBytes[0x51] = 0xA9u;
    rep.defSample.bodyBytes[0x52] = 0xA7u;
    rep.defSample.bodyBytes[0x53] = 0x55u;

    const std::string pnsTxt = kuro::formatPaynSprayReport(rep);
    CHECK(pnsTxt.find("hostAbi=1.5") != std::string::npos);
    CHECK(pnsTxt.find("engineHooks=5/5") != std::string::npos);
    CHECK(pnsTxt.find("drainIncomplete=0") != std::string::npos);
    CHECK(pnsTxt.find("viseNativeTracer=OFF (disabled; zero-lag surgical mode)") != std::string::npos);

    // Explicitly verify incomplete-drain warning surfaces in formatted report (never silently complete)
    {
        kuro::PaynSprayCaptureReport incRep = rep;
        incRep.drainIncomplete = true;
        const std::string incTxt = kuro::formatPaynSprayReport(incRep);
        CHECK(incTxt.find("drainIncomplete=1 (WARNING:") != std::string::npos);
    }
    CHECK(pnsTxt.find("item=0x34F0C579(bogan_storage_item)") != std::string::npos);
    CHECK(pnsTxt.find("slot=0xA772847C(slotid_vehicle_2)") != std::string::npos);
    CHECK(pnsTxt.find("reason=0x1FD3F26B(reason_remove_items_plural)") != std::string::npos);
    CHECK(pnsTxt.find("TREE_ADD_ENTRY  (0x01113190)") != std::string::npos);
    CHECK(pnsTxt.find("item=0x2D22FA8D(truck_storage_item)") != std::string::npos);
    CHECK(pnsTxt.find("TREE_ADD_RECUR  (0x02EB6790)") != std::string::npos);
    CHECK(pnsTxt.find("children=19 arg3=0x00000001") != std::string::npos);
    CHECK(pnsTxt.find("TREE_ADD_VALID  (0x02EB65C0)") != std::string::npos);
    CHECK(pnsTxt.find("ok=1 optDef=0x269020000") != std::string::npos);
    CHECK(pnsTxt.find("[Resolved Vehicle Def Sample (Read-Only SEH, 96B)]") != std::string::npos);
    CHECK(pnsTxt.find("optDef[+0x00..+0x5F]:") != std::string::npos);
    CHECK(pnsTxt.find("body(*optDef)[+0x00..+0x5F]:") != std::string::npos);
    CHECK(pnsTxt.find("0x55A7A961") != std::string::npos);

    // 4b. Atomic tuple coalescer: initial (0,0,0), complete 128-bit guidHi sensitivity, reset, and multi-thread concurrency
    {
        kuro::PaynSprayCaptureReport defRep{};
        CHECK(defRep.hooksTotal == 5u);

        kuro::ConsecutiveTupleCoalescer coal{};
        // Initial zero tuple must be recorded, then consecutive duplicate suppressed
        CHECK(coal.shouldRecord(0u, 0u, 0u));
        CHECK(!coal.shouldRecord(0u, 0u, 0u));
        // Distinct guidHi with identical guidLo and key MUST NOT be collapsed
        CHECK(coal.shouldRecord(0x1111ull, 0xAAAAull, 0xAFA90497u));
        CHECK(!coal.shouldRecord(0x1111ull, 0xAAAAull, 0xAFA90497u));
        CHECK(coal.shouldRecord(0x1111ull, 0xBBBBull, 0xAFA90497u));
        CHECK(!coal.shouldRecord(0x1111ull, 0xBBBBull, 0xAFA90497u));
        // Distinct key with same 128-bit handle must be recorded
        CHECK(coal.shouldRecord(0x1111ull, 0xBBBBull, 0xE9AC8678u));
        // Reset allows the same tuple to be recorded again
        coal.reset();
        CHECK(coal.shouldRecord(0x1111ull, 0xBBBBull, 0xE9AC8678u));

        // Multi-threaded concurrency regression: 4 threads hammering 16 unique tuples across 400 rounds.
        // Every unique tuple emitted in every round MUST be recorded at least once (zero lost distinct events).
        kuro::ConsecutiveTupleCoalescer mtCoal{};
        constexpr uint32_t kThreads = 4u;
        constexpr uint32_t kRounds  = 400u;
        std::atomic<uint32_t> ready{0u};
        std::atomic<bool> go{false};
        std::array<std::atomic<uint32_t>, kThreads * kRounds> recordedCounts{};
        for (auto& c : recordedCounts) c.store(0u, std::memory_order_relaxed);

        std::vector<std::thread> workers;
        workers.reserve(kThreads);
        for (uint32_t t = 0u; t < kThreads; ++t) {
            workers.emplace_back([&, t]() {
                ready.fetch_add(1u, std::memory_order_acq_rel);
                while (!go.load(std::memory_order_acquire)) {}
                for (uint32_t r = 0u; r < kRounds; ++r) {
                    const uint32_t id = r * kThreads + t;
                    // Share guidLo across threads in the same round to stress guidHi + key discrimination
                    const uint64_t a = 0xCAFE0000ull | static_cast<uint64_t>(r);
                    const uint64_t b = 0xBEEF0000ull | static_cast<uint64_t>(t);
                    const uint64_t c = static_cast<uint64_t>(0x34F00000u + (id & 0xFFu));
                    if (mtCoal.shouldRecord(a, b, c)) {
                        recordedCounts[id].fetch_add(1u, std::memory_order_relaxed);
                    }
                }
            });
        }
        while (ready.load(std::memory_order_acquire) < kThreads) {}
        go.store(true, std::memory_order_release);
        for (auto& w : workers) w.join();

        uint32_t missedDistinct = 0u;
        for (uint32_t i = 0u; i < kThreads * kRounds; ++i) {
            if (recordedCounts[i].load(std::memory_order_relaxed) == 0u) {
                ++missedDistinct;
            }
        }
        CHECK(missedDistinct == 0u);

        // Also stress colliding-field interleaving: 2 keys x 2 results across 4 threads
        kuro::ConsecutiveTupleCoalescer collideCoal{};
        std::array<std::atomic<uint32_t>, 4u> pairHits{};
        for (auto& h : pairHits) h.store(0u, std::memory_order_relaxed);
        constexpr std::array<std::pair<uint64_t, uint64_t>, 4u> kPairs = {{
            {0x34F0C579ull, 0xF2AE22B4FF884488ull},
            {0x34F0C579ull, 0xD955DFF62D34D472ull},
            {0x207709B7ull, 0xF2AE22B4FF884488ull},
            {0x207709B7ull, 0xD955DFF62D34D472ull},
        }};
        std::atomic<uint32_t> ready2{0u};
        std::atomic<bool> go2{false};
        std::vector<std::thread> workers2;
        workers2.reserve(4u);
        for (uint32_t t = 0u; t < 4u; ++t) {
            workers2.emplace_back([&, t]() {
                ready2.fetch_add(1u, std::memory_order_acq_rel);
                while (!go2.load(std::memory_order_acquire)) {}
                for (uint32_t r = 0u; r < 500u; ++r) {
                    const uint32_t idx = (r + t) & 3u;
                    if (collideCoal.shouldRecord(kPairs[idx].first, kPairs[idx].second, 0u)) {
                        pairHits[idx].fetch_add(1u, std::memory_order_relaxed);
                    }
                }
            });
        }
        while (ready2.load(std::memory_order_acquire) < 4u) {}
        go2.store(true, std::memory_order_release);
        for (auto& w : workers2) w.join();
        for (uint32_t i = 0u; i < 4u; ++i) {
            CHECK(pairHits[i].load(std::memory_order_relaxed) > 0u);
        }
    }

    // 5. DevMode menu row + Story Lock independence (read-only observer must still run during Story Lock!)
    FakeBridge bridge;
    FakeSubmodules subs;
    kuro::FeatureService service(bridge, &subs);
    kuro::MenuModel model;
    model.open = true;
    model.page = kuro::Page::ToolsUnlocks;

    // DevMode OFF: hidden & refused
    subs.devMode = false;
    service.apply({kuro::ActionType::TogglePaynSprayObserver, 0, -1, 0, 0.0f}, model);
    CHECK(subs.pnsToggleCalls == 0);
    CHECK(model.feedback.find("DevMode") != std::string::npos);

    // DevMode ON alone: Pay 'n' Spray Observer stays hidden & refused until paynSprayTraceEnabled = true
    subs.devMode = true;
    bridge.story = {true, true, false};
    model.rebuild(service.snapshot());
    CHECK(model.rows.size() == 8u);
    service.apply({kuro::ActionType::TogglePaynSprayObserver, 0, -1, 0, 0.0f}, model);
    CHECK(subs.pnsToggleCalls == 0);
    CHECK(model.feedback.find("paynSprayTraceEnabled") != std::string::npos);

    // DevMode ON + paynSprayTraceEnabled ON + Story Lock active (mission): read-only observer stays enabled & toggles cleanly
    subs.paynSprayTraceEnabled = true;
    model.rebuild(service.snapshot());
    const std::size_t pnsIdx = 6u;
    CHECK(model.rows[pnsIdx].label == "Pay 'n' Spray Observer");
    CHECK(model.rows[pnsIdx].value == "Start"); // default paynSprayObsKey = NONE
    CHECK(model.rows[pnsIdx].enabled);
    subs.paynSprayObsKeyLabel = "U";
    model.rebuild(service.snapshot());
    CHECK(model.rows[pnsIdx].value == "Start [U]");
    service.apply({kuro::ActionType::TogglePaynSprayObserver, 0, -1, 0, 0.0f}, model);
    CHECK(subs.pnsToggleCalls == 1 && subs.paynSprayObsActive);
    model.rebuild(service.snapshot());
    CHECK(model.rows[pnsIdx].value == "Stop [U] (14s / 7 ev)");
    service.apply({kuro::ActionType::TogglePaynSprayObserver, 0, -1, 0, 0.0f}, model);
    CHECK(subs.pnsToggleCalls == 2 && !subs.paynSprayObsActive);
    subs.paynSprayTraceEnabled = false;

    // 6. Phone Trace V3 + Combat Trace V2 (individual INI opt-ins, main active trace O key, non-active NONE) + Goal-Context Do Not Disturb (v3)
    {
        kuro::KuroConfig defCfg{};
        CHECK(!defCfg.phoneTraceEnabled && defCfg.phoneTraceKey == 0 && defCfg.phoneAutoGrab && !defCfg.phoneDnd);
        CHECK(!defCfg.combatTraceEnabled && defCfg.combatTraceKey == 'O');
        CHECK(!defCfg.cameraTraceEnabled && defCfg.cameraDumpKey == 0);
        CHECK(!defCfg.paynSprayTraceEnabled && defCfg.paynSprayObsKey == 0);
        // Main active trace key (O) must never collide with menu or hotwire keys or non-active keys!
        CHECK(defCfg.combatTraceKey != defCfg.phoneTraceKey);
        CHECK(defCfg.combatTraceKey != defCfg.cameraDumpKey);
        CHECK(defCfg.combatTraceKey != defCfg.paynSprayObsKey);
        CHECK(defCfg.combatTraceKey != defCfg.hotwireKey);
        CHECK(defCfg.combatTraceKey != defCfg.hotkey);

        kuro::KuroConfig cfg{};
        std::string err;
        CHECK(kuro::parseUnifiedConfigText("[General]\nDevMode = true\nphoneTraceEnabled = true\nphoneTraceKey = U\nphoneAutoGrab = false\ncombatTraceEnabled = true\ncombatTraceKey = J\nphoneDnd = true\n", cfg, &err));
        CHECK(cfg.phoneTraceEnabled && cfg.phoneTraceKey == 'U' && !cfg.phoneAutoGrab && cfg.phoneDnd);
        CHECK(cfg.combatTraceEnabled && cfg.combatTraceKey == 'J');

        CHECK(kuro::parseUnifiedConfigText("[General]\nphoneTraceKey = NONE\ncombatTraceKey = NONE\n", cfg, &err));
        CHECK(cfg.phoneTraceKey == 0 && cfg.combatTraceKey == 0);

        cfg.phoneTraceEnabled = false;
        cfg.phoneTraceKey = 0;
        cfg.phoneAutoGrab = true;
        cfg.combatTraceEnabled = false;
        cfg.combatTraceKey = 'O';
        cfg.phoneDnd      = false;
        CHECK(!kuro::parseUnifiedConfigText("[General]\nphoneTraceEnabled = maybe\n", cfg, &err));
        CHECK(!kuro::parseUnifiedConfigText("[General]\nphoneTraceKey = BADKEY\n", cfg, &err));
        CHECK(!kuro::parseUnifiedConfigText("[General]\nphoneAutoGrab = maybe\n", cfg, &err));
        CHECK(!kuro::parseUnifiedConfigText("[General]\ncombatTraceEnabled = maybe\n", cfg, &err));
        CHECK(!kuro::parseUnifiedConfigText("[General]\ncombatTraceKey = BADKEY\n", cfg, &err));
        CHECK(!kuro::parseUnifiedConfigText("[General]\nphoneDnd = maybe\n", cfg, &err));
        CHECK(!cfg.phoneTraceEnabled && cfg.phoneTraceKey == 0 && cfg.phoneAutoGrab &&
              !cfg.combatTraceEnabled && cfg.combatTraceKey == 'O' && !cfg.phoneDnd);

        kuro::KuroConfig lastDisk{};
        kuro::KuroConfig reloaded{};
        kuro::KuroConfig live{};
        live.phoneAutoGrab = false;
        live.phoneDnd      = true;
        CHECK(!kuro::mergeUnifiedConfigReload(lastDisk, reloaded, live).phoneAutoGrab);
        CHECK(kuro::mergeUnifiedConfigReload(lastDisk, reloaded, live).phoneDnd);
        reloaded.phoneAutoGrab = false;
        reloaded.phoneDnd      = true;
        live.phoneAutoGrab     = true;
        live.phoneDnd          = false;
        CHECK(!kuro::mergeUnifiedConfigReload(lastDisk, reloaded, live).phoneAutoGrab);
        CHECK(kuro::mergeUnifiedConfigReload(lastDisk, reloaded, live).phoneDnd);

        // DevMode OFF: PhoneTrace/CombatTrace rows remain hidden & refused, while live Do Not Disturb is visible, toggleable, and persisted!
        subs.devMode       = false;
        subs.phoneDndArmed = true;
        subs.phoneDnd      = false;
        bridge.story       = {true, false, false};
        model.rebuild(service.snapshot());
        CHECK(model.rows[5].label == "Do Not Disturb");
        CHECK(model.rows[5].value == "OFF");
        CHECK(model.rows[5].enabled);
        CHECK(model.rows[5].detail.find("0x61C1B6BF") != std::string::npos);
        CHECK(model.rows[5].detail.find(kuro::kDevModeWarning) == std::string::npos);
        for (const auto& r : model.rows) {
            CHECK(r.label != "Grab Phone Trace" && r.label != "Phone Auto-Grab" &&
                  r.label != "Grab Combat Trace V2" && r.label != "Combat Auto-Grab" &&
                  r.label != "Pay 'n' Spray Observer" && r.label != "Dump Vehicle Info");
        }
        service.apply({kuro::ActionType::TriggerPhoneTraceGrab, 0, -1, 0, 0.0f}, model);
        CHECK(subs.phoneGrabCalls == 0 && model.feedback.find("DevMode") != std::string::npos);
        service.apply({kuro::ActionType::TriggerCombatTraceGrab, 0, -1, 0, 0.0f}, model);
        CHECK(subs.combatGrabCalls == 0 && model.feedback.find("DevMode") != std::string::npos);
        service.apply({kuro::ActionType::TogglePhoneAutoGrab, 0, -1, 0, 0.0f}, model);
        CHECK(subs.phoneAutoGrabToggleCalls == 0 && model.feedback.find("DevMode") != std::string::npos);
        subs.persistCalls = 0;
        subs.persisted.clear();
        service.apply({kuro::ActionType::TogglePhoneDnd, 0, -1, 0, 0.0f}, model);
        CHECK(subs.phoneDndToggleCalls == 1 && subs.phoneDnd);
        CHECK(subs.persistCalls == 1 && subs.persisted.size() == 1u &&
              subs.persisted[0] == kuro::PersistedSetting::PhoneDnd);
        service.apply({kuro::ActionType::TogglePhoneDnd, 0, -1, 0, 0.0f}, model);
        CHECK(subs.phoneDndToggleCalls == 2 && !subs.phoneDnd);

        // DevMode ON with individual opt-ins OFF: all trace rows are hidden, Do Not Disturb shows Standby
        subs.devMode          = true;
        subs.phoneTraceOptIn  = false;
        subs.phoneTraceActive = false;
        subs.combatTraceOptIn = false;
        subs.combatTraceActive = false;
        subs.phoneDndArmed    = false;
        subs.phoneDndActive   = false;
        subs.phoneDndPending  = false;
        subs.phoneDndFaulted  = false;
        bridge.story = {true, false, false};
        model.rebuild(service.snapshot());
        CHECK(model.rows.size() == 8u);
        CHECK(model.rows[5].label == "Do Not Disturb");
        CHECK(model.rows[5].value == "Standby");
        CHECK(!model.rows[5].enabled);

        // Enabling ONLY combatTraceOptIn (before restart): shows ONLY Combat Trace V2 with "Restart required"
        subs.combatTraceOptIn  = true;
        subs.combatTraceActive = false;
        model.rebuild(service.snapshot());
        CHECK(model.rows.size() == 10u);
        CHECK(model.rows[6].label == "Grab Combat Trace V2");
        CHECK(model.rows[6].value == "Restart required");
        CHECK(!model.rows[6].enabled);
        CHECK(model.rows[7].label == "Combat Auto-Grab");
        CHECK(model.rows[7].value == "Restart required");
        CHECK(!model.rows[7].enabled);

        // Once Combat Trace V2 is armed: Grab [O] (10/10) and Combat Auto-Grab ON (Armed)
        subs.combatTraceActive = true;
        model.rebuild(service.snapshot());
        CHECK(model.rows[6].value == "Grab [O] (10/10)");
        CHECK(model.rows[6].enabled);
        CHECK(model.rows[7].value == "ON (Armed)");
        CHECK(model.rows[7].enabled);
        service.apply({kuro::ActionType::TriggerCombatTraceGrab, 0, -1, 0, 0.0f}, model);
        CHECK(subs.combatGrabCalls == 1 && subs.combatTraceCapturing);
        subs.combatTraceOptIn  = false;
        subs.combatTraceActive = false;

        // DevMode ON + phoneTraceOptIn ON + live natives ready + Story Lock active (mission): read-only phone trace stays enabled; Do Not Disturb shows Blocked (Story Lock) when ON
        subs.phoneTraceOptIn    = true;
        subs.phoneTraceActive   = true;
        subs.phoneTraceKeyLabel = ""; // default NONE
        subs.phoneDndArmed      = true;
        bridge.story = {true, true, false};
        model.rebuild(service.snapshot());
        CHECK(model.rows[5].label == "Do Not Disturb");
        CHECK(model.rows[5].value == "OFF");
        CHECK(model.rows[5].detail.find("0x61C1B6BF") != std::string::npos);
        CHECK(model.rows[6].label == "Grab Phone Trace");
        CHECK(model.rows[6].value == "Grab (3/3)");
        CHECK(model.rows[6].detail.find("-10s..+15s") != std::string::npos);
        CHECK(model.rows[6].detail.find("H01/H06/H13") != std::string::npos);
        CHECK(model.rows[6].enabled);
        CHECK(model.rows[7].label == "Phone Auto-Grab");
        CHECK(model.rows[7].value == "ON (Armed)");
        CHECK(model.rows[7].detail.find("decline") == std::string::npos);
        CHECK(model.rows[7].detail.find("-10s..+15s") != std::string::npos);
        service.apply({kuro::ActionType::TriggerPhoneTraceGrab, 0, -1, 0, 0.0f}, model);
        CHECK(subs.phoneGrabCalls == 1 && subs.phoneTraceCapturing);
        model.rebuild(service.snapshot());
        CHECK(model.rows[6].value == "Capturing (9s)");
        service.apply({kuro::ActionType::TogglePhoneAutoGrab, 0, -1, 0, 0.0f}, model);
        CHECK(subs.phoneAutoGrabToggleCalls == 1 && !subs.phoneAutoGrab);
        service.apply({kuro::ActionType::TogglePhoneDnd, 0, -1, 0, 0.0f}, model);
        CHECK(subs.phoneDndToggleCalls == 3 && subs.phoneDnd);
        model.rebuild(service.snapshot());
        CHECK(model.rows[5].value == "Blocked (Story Lock)");
        // Free roam with active goal context shows ON (Active), pending shows ON (Pending), faulted shows Faulted
        bridge.story = {true, false, false};
        subs.phoneDndActive = false;
        model.rebuild(service.snapshot());
        CHECK(model.rows[5].value == "ON (Pending)");
        subs.phoneDndActive = true;
        model.rebuild(service.snapshot());
        CHECK(model.rows[5].value == "ON (Active)");
        subs.phoneDndActive  = false;
        subs.phoneDndFaulted = true;
        subs.phoneDndError   = "native failed";
        model.rebuild(service.snapshot());
        CHECK(model.rows[5].value == "Faulted");
        CHECK(model.rows[5].detail.find("native failed") != std::string::npos);
        subs.phoneDndFaulted = false;
        subs.phoneDndError.clear();
        CHECK(!kuro::persistedSettingFor(kuro::ActionType::TriggerPhoneTraceGrab).has_value());
        CHECK(!kuro::persistedSettingFor(kuro::ActionType::TogglePhoneAutoGrab).has_value());
        CHECK(kuro::persistedSettingFor(kuro::ActionType::TogglePhoneDnd) == kuro::PersistedSetting::PhoneDnd);
    }
}

void testVise052Abi16HooksGating() {
    CHECK(VISE_ABI_MAJOR == 1);
    CHECK(VISE_ABI_MINOR == 11);

    // 1. ABI 1.5 host table (truncated before register_hook) must safely report unsupported without out-of-bounds read
    {
        vise_host_api_v1 host15{};
        host15.abi_major = 1u;
        host15.abi_minor = 5u;
        host15.size      = static_cast<uint32_t>(offsetof(vise_host_api_v1, register_hook));
        vise::Host api(&host15);
        CHECK(!api.has_hooks());
        vise_hook_desc_v1 desc{};
        desc.size = sizeof(desc);
        vise_handle_t h{};
        CHECK(api.register_hook(&desc, &h) == VISE_ERR_NOT_SUPPORTED);
        CHECK(api.unregister_hook(h) == VISE_ERR_NOT_SUPPORTED);
        uint64_t lastSeq = 0u;
        CHECK(api.read_log(0u, nullptr, nullptr, &lastSeq) == VISE_ERR_NOT_SUPPORTED);
    }

    // 1b. ABI 1.6 host table (truncated before read_log) must safely reject ABI 1.7 read_log without OOB read
    {
        vise_host_api_v1 host16Trunc{};
        host16Trunc.abi_major = 1u;
        host16Trunc.abi_minor = 6u;
        host16Trunc.size      = static_cast<uint32_t>(offsetof(vise_host_api_v1, read_log));
        vise::Host api(&host16Trunc);
        uint64_t lastSeq = 0u;
        CHECK(api.read_log(0u, nullptr, nullptr, &lastSeq) == VISE_ERR_NOT_SUPPORTED);
    }

    // 2. ABI 1.7 host with "hooks" + "log_read" forwards register_hook / unregister_hook and read_log cleanly
    struct HookMockState {
        bool     registered   = false;
        bool     unregistered = false;
        uint64_t targetRva    = 0u;
        uint32_t expectedLen  = 0u;
        uint32_t lastHandleId = 0u;
        int      readLogCalls = 0;
    };
    static HookMockState g_hookMock;
    g_hookMock = {};

    auto dummyDetour = +[](int x) -> int { return x + 1; };
    using DummyFn = int(int);

    vise_host_api_v1 host17{};
    host17.abi_major = VISE_ABI_MAJOR;
    host17.abi_minor = VISE_ABI_MINOR;
    host17.size      = static_cast<uint32_t>(sizeof(host17));
    host17.ctx       = &g_hookMock;
    host17.query_capability = +[](void*, vise_str_view_t cap, int32_t* outPresent) -> vise_status_t {
        if (!outPresent) return VISE_ERR_INVALID_ARG;
        const std::string_view sv(cap.data ? cap.data : "", cap.len);
        *outPresent = (sv == "hooks" || sv == "log_read") ? 1 : 0;
        return VISE_OK;
    };
    host17.register_hook = +[](void* ctx, const vise_hook_desc_v1* desc, vise_handle_t* outHandle) -> vise_status_t {
        auto* st = static_cast<HookMockState*>(ctx);
        if (!st || !desc || desc->size != sizeof(vise_hook_desc_v1) || !desc->detour || !outHandle) {
            return VISE_ERR_INVALID_ARG;
        }
        st->registered  = true;
        st->targetRva   = desc->target_rva;
        st->expectedLen = desc->expected_len;
        if (desc->original) *desc->original = desc->detour;
        outHandle->id = 42u;
        return VISE_OK;
    };
    host17.unregister_hook = +[](void* ctx, vise_handle_t handle) -> vise_status_t {
        auto* st = static_cast<HookMockState*>(ctx);
        if (!st) return VISE_ERR_INVALID_ARG;
        st->unregistered = true;
        st->lastHandleId = static_cast<uint32_t>(handle.id);
        return VISE_OK;
    };
    host17.read_log = +[](void* ctx, uint64_t afterSeq, vise_log_line_fn fn, void* user, uint64_t* outLast) -> vise_status_t {
        auto* st = static_cast<HookMockState*>(ctx);
        if (!st || !fn) return VISE_ERR_INVALID_ARG;
        ++st->readLogCalls;
        const char msg[] = "vise 0.6.0 abi 1.7";
        fn(user, afterSeq + 1u, VISE_LOG_INFO, {msg, sizeof(msg) - 1u});
        if (outLast) *outLast = afterSeq + 1u;
        return VISE_OK;
    };

    vise::Host api17(&host17);
    CHECK(api17.has_hooks());
    DummyFn* orig = nullptr;
    vise_handle_t hookHandle{};
    static constexpr std::array<uint8_t, 6> kSampleBytes = {0x56u, 0x57u, 0x48u, 0x83u, 0xECu, 0x28u};
    CHECK(api17.register_hook<DummyFn>(0x00B1ED80ull, dummyDetour, &orig, &hookHandle, kSampleBytes) == VISE_OK);
    CHECK(g_hookMock.registered && g_hookMock.targetRva == 0x00B1ED80ull && g_hookMock.expectedLen == 6u);
    CHECK(orig != nullptr && hookHandle.id == 42u);
    CHECK(api17.unregister_hook(hookHandle) == VISE_OK);
    CHECK(g_hookMock.unregistered && g_hookMock.lastHandleId == 42u);

    std::string capturedLog;
    uint64_t lastSeq = 0u;
    auto onLogLine = +[](void* u, uint64_t seq, vise_log_level_t lvl, vise_str_view_t m) {
        if (seq == 8u && lvl == VISE_LOG_INFO && u && m.data) {
            *static_cast<std::string*>(u) = std::string(m.data, m.len);
        }
    };
    CHECK(api17.read_log(7u, onLogLine, &capturedLog, &lastSeq) == VISE_OK);
    CHECK(g_hookMock.readLogCalls == 1 && lastSeq == 8u && capturedLog == "vise 0.6.0 abi 1.7");
}

void testVehicleRegV3TrackerModsAndDiagUpgrades() {
    // 1. buildStorageModSlotPairs follows shared.cs:602889 (skip 0 / slotid_none / trunk / tracker; first child wins)
    {
        const std::vector<uint32_t> items = {
            0x00000000u,  // zero item -> skipped
            0x164C49D1u,  // real mod 1 -> 0x1096182C
            0x99D6475Au,  // real mod 2 -> 0x30880B5C
            0xAAAAAAAAu,  // duplicate slot 0x1096182C -> first child wins!
            0xBBBBBBBBu,  // resolves to slotid_none (0xA1212100) -> skipped
            0xCCCCCCCCu,  // resolves to slotid_trunk (0x23C538BE) -> skipped
            0x3A402C7Eu,  // resolves to slot_tracker (0x8C570222) -> skipped
            0xDDDDDDDDu,  // lookup returns false -> skipped
        };
        auto resolver = [](uint32_t item, uint32_t& slotOut) -> bool {
            switch (item) {
            case 0x164C49D1u: slotOut = 0x1096182Cu; return true;
            case 0x99D6475Au: slotOut = 0x30880B5Cu; return true;
            case 0xAAAAAAAAu: slotOut = 0x1096182Cu; return true;
            case 0xBBBBBBBBu: slotOut = kuro::kSlotIdNone; return true;
            case 0xCCCCCCCCu: slotOut = kuro::kSlotIdTrunk; return true;
            case 0x3A402C7Eu: slotOut = kuro::kVehSlotTracker; return true;
            default:          return false;
            }
        };
        const auto pairs = kuro::buildStorageModSlotPairs(items, resolver);
        CHECK(pairs.size() == 2u);
        CHECK(pairs[0].itemHash == 0x164C49D1u && pairs[0].slotHash == 0x1096182Cu);
        CHECK(pairs[1].itemHash == 0x99D6475Au && pairs[1].slotHash == 0x30880B5Cu);
    }

    // 2. Offline fake-host ABI tests for all v3 tracker, mod-slot, tracking, transport-flag & decorator wrappers
    {
        struct V3MockState {
            uint64_t lastHash   = 0u;
            uint32_t lastArgc   = 0u;
            uint64_t lastArgs[4]{};
            bool     decorReg   = true;
            bool     decorExist = true;
            bool     decorSetOk = true;
            int      setCalls   = 0;
        };
        static V3MockState g_v3Mock;
        g_v3Mock = {};

        vise_host_api_v1 host{};
        host.abi_major = VISE_ABI_MAJOR;
        host.abi_minor = VISE_ABI_MINOR;
        host.size      = static_cast<uint32_t>(sizeof(host));
        host.ctx       = &g_v3Mock;
        host.query_capability = +[](void*, vise_str_view_t cap, int32_t* out) -> vise_status_t {
            if (!out) return VISE_ERR_INTERNAL;
            const std::string_view sv(cap.data ? cap.data : "", cap.len);
            *out = (sv == "natives") ? 1 : 0;
            return VISE_OK;
        };
        host.resolve_native_name = +[](void*, vise_str_view_t, uint64_t*) -> vise_status_t {
            return VISE_ERR_NOT_FOUND;  // triggers fallback exact-hash verification
        };
        host.invoke_native = +[](void* ctx, uint64_t hash, vise_native_ctx_v1* nctx) -> vise_status_t {
            auto* st = static_cast<V3MockState*>(ctx);
            if (!st || !nctx) return VISE_ERR_INTERNAL;
            st->lastHash = hash;
            st->lastArgc = nctx->arg_count;
            for (uint32_t i = 0u; i < 4u; ++i) st->lastArgs[i] = (i < nctx->arg_count) ? nctx->args[i] : 0u;
            nctx->returns[0]   = 0u;
            nctx->return_count = 1u;

            if (hash == kuro::kNatVehGetItemVariant) {
                nctx->returns[0] = (nctx->args[0] == 0xF5CC1166u) ? 0xA2B0B1D7ull : 0xFFFFFFFFull;
            } else if (hash == kuro::kNatVehGetCurrentModInSlot) {
                nctx->returns[0] = (nctx->args[2] == kuro::kVehSlotTracker) ? 0x3A402C7Eull : 0ull;
            } else if (hash == kuro::kNatItemDbGetDefaultItemSlot) {
                nctx->returns[0] = (nctx->args[0] == 0x164C49D1u && nctx->args[1] == 0xA2B0B1D7u && nctx->args[2] == 0u) ? 0x1096182Cull : 0ull;
            } else if (hash == kuro::kNatDecorIsRegisteredAsType) {
                nctx->returns[0] = st->decorReg ? 1ull : 0ull;
            } else if (hash == kuro::kNatDecorExistOn) {
                nctx->returns[0] = st->decorExist ? 1ull : 0ull;
            } else if (hash == kuro::kNatDecorSetBool) {
                ++st->setCalls;
                nctx->returns[0] = st->decorSetOk ? 1ull : 0ull;
            }
            return VISE_OK;
        };

        kuro::VehicleRegController ctrl(&host);
        ctrl.ensureProbed();
        const kuro::EntityHandle16 veh{0x1122334455667788ull, 0x99AABBCCDDEEFF00ull};

        uint32_t variant = 0u;
        CHECK(ctrl.callGetItemVariant(0xF5CC1166u, variant) && variant == 0xA2B0B1D7u);
        CHECK(!ctrl.callGetItemVariant(0xDEADBEEFu, variant));

        uint32_t trk = 0u;
        CHECK(ctrl.callGetCurrentModItemInSlot(veh, kuro::kVehSlotTracker, trk) && trk == 0x3A402C7Eu);
        CHECK(g_v3Mock.lastArgc == 3u && g_v3Mock.lastArgs[2] == kuro::kVehSlotTracker);

        CHECK(ctrl.callRemoveModItemFromVehicle(veh, 0x3A402C7Eu));
        CHECK(g_v3Mock.lastHash == kuro::kNatVehRemoveModItem && g_v3Mock.lastArgc == 3u && g_v3Mock.lastArgs[2] == 0x3A402C7Eu);

        CHECK(ctrl.callSetVehicleNeedsToBeHotwired(veh, false));
        CHECK(g_v3Mock.lastHash == kuro::kNatVehSetNeedsHotwired && g_v3Mock.lastArgc == 3u && g_v3Mock.lastArgs[2] == 0u);

        uint32_t defSlot = 0u;
        CHECK(ctrl.callItemDbGetDefaultItemSlot(0x164C49D1u, 0xA2B0B1D7u, defSlot) && defSlot == 0x1096182Cu);
        CHECK(g_v3Mock.lastArgc == 3u && g_v3Mock.lastArgs[0] == 0x164C49D1u &&
              g_v3Mock.lastArgs[1] == 0xA2B0B1D7u && g_v3Mock.lastArgs[2] == 0u);

        CHECK(ctrl.callTrackVehiclePosition(veh, true));
        CHECK(g_v3Mock.lastHash == kuro::kNatVehTrackPosition && g_v3Mock.lastArgc == 3u && g_v3Mock.lastArgs[2] == 1u);

        CHECK(ctrl.callSetTransportConfigFlag(veh, 60, true));
        CHECK(g_v3Mock.lastHash == kuro::kNatAiTransportSetConfigFlag && g_v3Mock.lastArgc == 4u &&
              g_v3Mock.lastArgs[2] == 60u && g_v3Mock.lastArgs[3] == 1u);

        // Decor bool guard: fails closed when unregistered or when requireExisting=true and absent
        g_v3Mock.decorReg = false;
        CHECK(!ctrl.callSetDecorBoolIfRegistered(veh, kuro::kDecorVehForceTracker, false, true));
        CHECK(g_v3Mock.setCalls == 0);
        g_v3Mock.decorReg   = true;
        g_v3Mock.decorExist = false;
        CHECK(!ctrl.callSetDecorBoolIfRegistered(veh, kuro::kDecorVehForceTracker, false, true));
        CHECK(g_v3Mock.setCalls == 0);
        CHECK(ctrl.callSetDecorBoolIfRegistered(veh, kuro::kDecorVehRegistered, true, false));
        CHECK(g_v3Mock.setCalls == 1 && g_v3Mock.lastArgs[2] == kuro::kDecorVehRegistered && g_v3Mock.lastArgs[3] == 1u);
        // Must honor DECOR_SET_BOOL false return even when invoke_native returns VISE_OK
        g_v3Mock.decorSetOk = false;
        CHECK(!ctrl.callSetDecorBoolIfRegistered(veh, kuro::kDecorVehRegistered, true, false));
        CHECK(g_v3Mock.setCalls == 2);
        g_v3Mock.decorSetOk = true;

        // Fail-closed storage-item selector: ItemDB miss NEVER falls back to unverified _GET_ITEM_VARIANT
        const char* src = nullptr;
        CHECK(kuro::selectVerifiedVehicleStorageItem(0u, 0xA2B0B1D7u, src) == 0u);
        CHECK(src != nullptr && std::string(src) == "none_failed_closed");
        CHECK(kuro::selectVerifiedVehicleStorageItem(0xA2B0B1D7u, 0xDEADBEEFu, src) == 0xA2B0B1D7u);
        CHECK(src != nullptr && std::string(src) == "itemdb_0x0ABB75A0");
    }

    // 3. VehicleInfoSnapshot formatting covers all new diagnostic fields + vehMeta <-> storedState cross-ref
    {
        kuro::VehicleInfoSnapshot snap{};
        snap.targetSource        = "current";
        snap.targetVeh           = {0x1111ull, 0x2222ull};
        snap.ownedVeh            = {0x1111ull, 0x2222ull};
        snap.ownedVehMatch       = true;
        snap.hasCurrentVehItem   = true;
        snap.currentVehItem      = 0xF5CC1166u;
        snap.hasItemVariant      = true;
        snap.itemVariant         = 0xA2B0B1D7u;
        snap.hasTrackerModItem   = true;
        snap.trackerModItem      = 0x3A402C7Eu;
        snap.hasTransportFlag40  = true; snap.transportFlag40 = true;
        snap.hasTransportFlag48  = true; snap.transportFlag48 = false;
        snap.hasTransportFlag60  = true; snap.transportFlag60 = true;
        snap.decorForceTracker   = {true, true, true, true, true};
        snap.decorRegistered     = {true, true, true, false, false};  // probed && exists && !readOk -> ERR!
        snap.decorUnregistered   = {true, true, false, false, false};
        snap.decorInstanceId     = {true, true, true, true, static_cast<int32_t>(0x12345678u)};
        snap.decorVariant        = {true, true, true, false, 0};      // probed && exists && !readOk -> ERR!
        snap.structs.hasInvComp  = true;
        snap.structs.invCompBoundKey = 0xF5CC1166u;
        snap.structs.invCompModCount = 1u;
        snap.structs.invCompModItems.push_back(0x41D84C72u);
        snap.structs.invCompStorageItems.push_back(0x164C49D1u);

        kuro::StoredVehicleEntryDiag se{};
        se.index   = 0u;
        se.stateId = 0x1582DC8Bu;
        snap.hasStoredRegistry   = true;
        snap.storedRegistryCount = 1u;
        snap.storedEntries.push_back(se);

        kuro::InventorySnapshotNode vn{};
        vn.depth       = 2u;
        vn.slotHash    = kuro::kSlotIdVehicle4;
        vn.itemHash    = 0xA2B0B1D7u;
        vn.quantity    = 1;
        vn.hasVehMeta  = true;
        vn.vehMetaWords[1u]  = kuro::kSlotIdVehicle0;
        vn.vehMetaWords[2u]  = kuro::kCharHashJason;
        vn.vehMetaWords[3u]  = 0x12345678u;
        vn.vehMetaWords[6u]  = 0x1582DC8Bu;
        vn.vehMetaWords[7u]  = 0x00000830u;
        vn.vehMetaWords[10u] = 7u;
        vn.vehMetaWords[11u] = 0x5869FB39u;
        vn.vehMetaWords[12u] = 0x00000001u;
        snap.inventoryLoaded = true;
        snap.vehicleStorageNodes.push_back(vn);

        snap.hasPlayerIndex    = true;
        snap.playerIndex       = 0;
        snap.hasActiveCharHash = true;
        snap.activeCharHash    = kuro::kCharHashJason;
        snap.hasIsBigVehicle   = true;
        snap.isBigVehicle      = false;
        snap.hasRadioIsOn      = true;
        snap.radioIsOn         = true;
        snap.hasRadioStation   = true;
        snap.radioStation      = 0x5869FB39u;
        snap.decorPersonalFlag = {true, true, true, true, true};
        snap.decorIneligible   = {true, true, false, false, false};
        snap.pedOwnedComp      = {true, 0x7FF00010ull, 0x00010002u, true, 0x7FF00090ull, 0x00000005u, 0x1122334455667788ull};
        snap.containerSlots.push_back({kuro::kItemVehicleStoragePersonal, true, 0xABCDEF01u, 5u,
                                       {kuro::kSlotIdVehicle0, kuro::kSlotIdVehicle1, kuro::kSlotIdVehicle2,
                                        kuro::kSlotIdVehicle3, kuro::kSlotIdVehicle4}});

        const std::string rep = kuro::formatVehicleInfoReport(snap);
        CHECK(rep.find("activeChar=0x072B3FF4(player_jason)") != std::string::npos);
        CHECK(rep.find("ownedVehMatch=1") != std::string::npos);
        CHECK(rep.find("ownedVeh(GET_OWNED_ENTITY)=0x0000000000001111:0000000000002222") != std::string::npos);
        CHECK(rep.find("itemVariant=0xA2B0B1D7") != std::string::npos);
        CHECK(rep.find("trackerMod=0x3A402C7E") != std::string::npos);
        CHECK(rep.find("transportFlags: f40=1 f48=0 f60=1 isBigVeh=0 radioOn=1 radioStation=0x5869FB39") != std::string::npos);
        CHECK(rep.find("forceTracker(0x4B4CB035)=1") != std::string::npos);
        CHECK(rep.find("registered(0x2819DF1C)=ERR") != std::string::npos);
        CHECK(rep.find("unregistered(0xEFBEAB71)=ABSENT") != std::string::npos);
        CHECK(rep.find("personalFlag(0x05C88851)=1") != std::string::npos);
        CHECK(rep.find("ineligible(0x34482059)=ABSENT") != std::string::npos);
        CHECK(rep.find("instId(0x45EEBD7D)=0x12345678") != std::string::npos);
        CHECK(rep.find("variant(0x8966D371)=ERR") != std::string::npos);
        CHECK(rep.find("PlayerPedComp511: ped=0x7FF00010 entId=0x00010002 comp=0x7FF00090 owned24=0x00000005 owned28=0x1122334455667788") != std::string::npos);
        CHECK(rep.find("invCompStorageItems([[+0x10]+0x10] CInventory):") != std::string::npos);
        CHECK(rep.find("0x164C49D1") != std::string::npos);
        CHECK(rep.find("<- invSlot=0xCBE84D67(slotid_vehicle_4) item=0xA2B0B1D7") != std::string::npos);
        CHECK(rep.find("vehMeta(+0x48): f8=0x00000000 slot_fC=0x2255FA35 owner_f10=0x072B3FF4(player_jason) instId_f14=0x12345678 "
                       "f18=0x00000000 f1C=0x00000000 stateId_f20=0x1582DC8B flags_f24=0x00000830 f28=0x00000000 dmg_f2C=0x00000000 "
                       "variant_f30=0x00000007 radio_f34=0x5869FB39 b38=0x01") != std::string::npos);
        CHECK(rep.find("[ItemDB Declared Vehicle Container Slots]") != std::string::npos);
        CHECK(rep.find("item=0x9D966C16(vehicle_storage_personal) filloutOk=1 defGroup=0xABCDEF01 declaredCount=5 dumped=5") != std::string::npos);
    }

    // 4. VehicleRegSession report covers v4 tracker/transport/personalFlag/vehMeta fields
    {
        kuro::VehicleRegSession s{};
        s.phase               = kuro::VehicleRegPhase::Completed;
        s.activeCharHash      = kuro::kCharHashJason;
        s.vehInstanceId       = 0x55456CD8u;
        s.storedStateId       = 0x59567482u;
        s.currentVehItem      = 0xF5CC1166u;
        s.itemVariant         = 0xA2B0B1D7u;
        s.liveVehicleKey      = 0xF5CC1166u;
        s.targetItemHash      = 0xA2B0B1D7u;
        s.storageItemSource   = "itemdb_0x0ABB75A0";
        s.targetSlotHash      = kuro::kSlotIdVehicle4;
        s.trackerModBefore    = 0x3A402C7Eu;
        s.trackerModAfter     = 0u;
        s.trackerRemoveCalled = true;
        s.trackerStillPresent = false;
        s.trackerDecorCleared = true;
        s.hotwireCleared      = true;
        s.trackPosOk          = true;
        s.transportFlag48Ok   = true;
        s.personalFlagDecorOk = true;
        s.vehMetaWritten      = true;
        s.dirtyTxAfterMeta    = true;
        s.resolvedTrunkItem   = 0x37055C7Cu;
        s.trunkItemFromVehicle = true;
        s.plannedVehMeta = kuro::buildPersonalVehicleMetaWords(
            kuro::kCharHashJason, 0x55456CD8u, 0x59567482u, 0u, 0x5869FB39u, true, true, false, {});
        s.writtenVehMeta = s.plannedVehMeta;
        const std::string rep = kuro::formatVehicleRegReport(s);
        CHECK(rep.find("itemVariant=0xA2B0B1D7") != std::string::npos);
        CHECK(rep.find("resolvedStorageItem=0xA2B0B1D7(itemdb_0x0ABB75A0)") != std::string::npos);
        CHECK(rep.find("tracker: before=0x3A402C7E after=0x00000000 removeCalled=1 stillPresent=0 decorCleared=1 hotwireCleared=1") != std::string::npos);
        CHECK(rep.find("trackPos=1 transport48=1") != std::string::npos);
        CHECK(rep.find("personalDecor05C88851=1") != std::string::npos);
        CHECK(rep.find("vehMetaWritten=1 dirtyTxAfterMeta=1 trunkItem=0x37055C7C(fromVeh=1)") != std::string::npos);
        CHECK(rep.find("readbackVehMeta(+0x48):") != std::string::npos);
    }

    // 5. v4 helpers: buildPersonalVehicleMetaWords, mintUniqueVehicleInstId, per-model trunk & 256-mod buffer, v4 native ABIs
    {
        // Fresh registration writes zeros in f_18/f_1C, clears 0x400/0x4000/0x40, sets 0x800|0x20|0x10, cross-wires f_34/f_38
        std::array<uint32_t, 13u> zeroPrev{};
        const auto freshMeta = kuro::buildPersonalVehicleMetaWords(
            kuro::kCharHashJason, 0x55456CD8u, 0x59567482u, 0x00000003u, 0x5869FB39u, true, true, false, zeroPrev);
        CHECK(freshMeta[0u] == 0u && freshMeta[1u] == 0u);
        CHECK(freshMeta[2u] == kuro::kCharHashJason);
        CHECK(freshMeta[3u] == 0x55456CD8u);
        CHECK(freshMeta[4u] == 0u && freshMeta[5u] == 0u);
        CHECK(freshMeta[6u] == 0x59567482u);
        CHECK(freshMeta[7u] == (kuro::kVehMetaFlagStoredPersonal | kuro::kVehMetaFlagPersonalDecor | kuro::kVehMetaFlagRadioOn));
        CHECK(freshMeta[10u] == 0x00000003u);
        CHECK(freshMeta[11u] == 0x5869FB39u);
        CHECK((freshMeta[12u] & 0xFFu) == 0x01u);

        // Update path preserves existing f_18/f_1C and clears spawned (0x400) & 0x4000 & radio (when off)
        std::array<uint32_t, 13u> prev{};
        prev[4u] = 0x11112222u;
        prev[5u] = 0x33334444u;
        prev[7u] = kuro::kVehMetaFlagSpawned | kuro::kVehMetaFlagClear16384 | kuro::kVehMetaFlagRadioOn | kuro::kVehMetaFlagTagGate;
        const auto updMeta = kuro::buildPersonalVehicleMetaWords(
            kuro::kCharHashLucia, 0x11223344u, 0x55667788u, 0u, 0u, false, true, true, prev);
        CHECK(updMeta[2u] == kuro::kCharHashLucia);
        CHECK(updMeta[4u] == 0x11112222u && updMeta[5u] == 0x33334444u);
        CHECK(updMeta[7u] == (kuro::kVehMetaFlagStoredPersonal | kuro::kVehMetaFlagPersonalDecor));

        // mintUniqueVehicleInstId avoids collisions & exclusive IDs
        const uint32_t idA = kuro::mintUniqueVehicleInstId(0xD955DFF62D34D472ull, 123456ull, {});
        CHECK(idA != 0u && !kuro::isExclusiveStoryInstId(idA));
        const uint32_t idB = kuro::mintUniqueVehicleInstId(0xD955DFF62D34D472ull, 123456ull, {idA});
        CHECK(idB != 0u && idB != idA && !kuro::isExclusiveStoryInstId(idB));

        // buildStorageModSlotPairs captures per-model trunk & supports >64 mods (cap 256)
        std::vector<uint32_t> manyMods;
        manyMods.push_back(0x37055C7Cu);  // per-model trunk item
        for (uint32_t i = 1u; i <= 150u; ++i) {
            manyMods.push_back(0x50000000u + i);
        }
        uint32_t resolvedTrunk = 0u;
        const auto pairs = kuro::buildStorageModSlotPairs(
            manyMods,
            [](uint32_t item, uint32_t& slotOut) -> bool {
                if (item == 0x37055C7Cu) { slotOut = kuro::kSlotIdTrunk; return true; }
                slotOut = item + 0x10000000u;
                return true;
            },
            &resolvedTrunk);
        CHECK(resolvedTrunk == 0x37055C7Cu);
        CHECK(pairs.size() == 150u);

        // Fake-host ABI check for all new v4 natives (GET_PLAYER_INDEX, _GET_PLAYER_CHARACTER_HASH, IS_BIG_VEHICLE,
        // _GET_ENTITY_RADIO_IS_ON, _GET_ENTITY_RADIO_STATION, DECOR_SET_INT, FILLOUT_ITEM_INFO, GET_HAS_SLOT_COUNT/INFO)
        struct V4MockState {
            bool filloutOk   = false;
            bool slotCountOk = false;
            bool slotInfoOk  = false;
            bool decorIntOk  = false;
        };
        static V4MockState g_v4Mock{};
        g_v4Mock = {};

        vise_host_api_v1 v4Host{};
        v4Host.size      = sizeof(vise_host_api_v1);
        v4Host.abi_major = VISE_ABI_MAJOR;
        v4Host.abi_minor = VISE_ABI_MINOR;
        v4Host.query_capability = [](void*, vise_str_view_t cap, int32_t* out) -> vise_status_t {
            if (!out) return VISE_ERR_INTERNAL;
            *out = (std::string_view(cap.data ? cap.data : "", cap.len) == "natives") ? 1 : 0;
            return VISE_OK;
        };
        v4Host.resolve_native_name = [](void*, vise_str_view_t, uint64_t*) -> vise_status_t {
            return VISE_ERR_NOT_FOUND;
        };
        v4Host.invoke_native = [](void*, uint64_t hash, vise_native_ctx_v1* ctx) -> vise_status_t {
            if (!ctx) return VISE_ERR_INTERNAL;
            ctx->return_count = 1u;
            ctx->returns[0]   = 0ull;
            if (hash == kuro::kNatPlayerGetIndex) {
                ctx->returns[0] = 0ull;
            } else if (hash == kuro::kNatPlayerGetCharHash) {
                ctx->returns[0] = (ctx->arg_count == 1u && ctx->args[0] == 0ull) ? kuro::kCharHashJason : 0ull;
            } else if (hash == kuro::kNatVehIsBigVehicle) {
                ctx->returns[0] = (ctx->arg_count == 2u) ? 1ull : 0ull;
            } else if (hash == kuro::kNatAudioGetEntityRadioIsOn) {
                ctx->returns[0] = (ctx->arg_count == 3u && ctx->args[2] == 1ull) ? 1ull : 0ull;
            } else if (hash == kuro::kNatAudioGetEntityRadioStat) {
                ctx->returns[0] = (ctx->arg_count == 2u) ? 0x5869FB39ull : 0ull;
            } else if (hash == kuro::kNatDecorIsRegisteredAsType) {
                ctx->returns[0] = 1ull;
            } else if (hash == kuro::kNatDecorSetInt) {
                g_v4Mock.decorIntOk = (ctx->arg_count == 4u && ctx->args[2] == kuro::kDecorVehInstanceId &&
                                       static_cast<uint32_t>(ctx->args[3]) == 0x55456CD8u);
                ctx->returns[0] = g_v4Mock.decorIntOk ? 1ull : 0ull;
            } else if (hash == kuro::kNatItemDbFilloutItemInfo) {
                if (ctx->arg_count == 3u && ctx->args[0] == kuro::kItemVehicleStoragePersonal && ctx->args[2] == 0ull) {
                    auto* info = reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(ctx->args[1]));
                    info[1u] = 0x77778888u;
                    g_v4Mock.filloutOk = true;
                    ctx->returns[0] = 1ull;
                }
            } else if (hash == kuro::kNatItemDbGetHasSlotCount) {
                if (ctx->arg_count == 2u && ctx->args[0] == 0x77778888u && ctx->args[1] == 0ull) {
                    g_v4Mock.slotCountOk = true;
                    ctx->returns[0] = 2ull;
                }
            } else if (hash == kuro::kNatItemDbGetHasSlotInfo) {
                if (ctx->arg_count == 4u && ctx->args[0] == 0x77778888u && ctx->args[3] == 0ull) {
                    auto* outInfo = reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(ctx->args[2]));
                    outInfo[0u] = (ctx->args[1] == 0ull) ? kuro::kSlotIdVehicle0 : kuro::kSlotIdVehicle5;
                    g_v4Mock.slotInfoOk = true;
                    ctx->returns[0] = 1ull;
                }
            }
            return VISE_OK;
        };

        kuro::VehicleRegController v4Ctrl(&v4Host);
        v4Ctrl.ensureProbed();
        const kuro::EntityHandle16 veh{0x1111ull, 0x2222ull};
        uint32_t ch = 0u;
        CHECK(v4Ctrl.callGetActiveCharHash(ch) && ch == kuro::kCharHashJason);
        bool isBig = false;
        CHECK(v4Ctrl.callIsBigVehicle(veh, isBig) && isBig);
        bool rOn = false;
        uint32_t rStat = 0u;
        CHECK(v4Ctrl.callGetRadioState(veh, rOn, rStat) && rOn && rStat == 0x5869FB39u);
        CHECK(v4Ctrl.callSetDecorIntIfRegistered(veh, kuro::kDecorVehInstanceId, static_cast<int32_t>(0x55456CD8u)) && g_v4Mock.decorIntOk);
        const auto declSlots = v4Ctrl.enumerateDeclaredItemSlots(kuro::kItemVehicleStoragePersonal);
        CHECK(g_v4Mock.filloutOk && g_v4Mock.slotCountOk && g_v4Mock.slotInfoOk);
        CHECK(declSlots.size() == 2u && declSlots[0] == kuro::kSlotIdVehicle0 && declSlots[1] == kuro::kSlotIdVehicle5);

        // 6. Fake-host fail-closed eligibility regression tests: EVERY missing or failed required probe MUST reject
        // inside beginRegistration BEFORE any mutation or stored-state native is invoked!
        struct FailClosedMock {
            bool failIsBig     = false;
            bool failTracker   = false;
            int  mutationCalls = 0;
        };
        static FailClosedMock g_fcMock{};
        g_fcMock = {};

        vise_host_api_v1 fcHost{};
        fcHost.size      = sizeof(vise_host_api_v1);
        fcHost.abi_major = VISE_ABI_MAJOR;
        fcHost.abi_minor = VISE_ABI_MINOR;
        fcHost.query_capability = [](void*, vise_str_view_t cap, int32_t* out) -> vise_status_t {
            if (!out) return VISE_ERR_INTERNAL;
            *out = (std::string_view(cap.data ? cap.data : "", cap.len) == "natives") ? 1 : 0;
            return VISE_OK;
        };
        fcHost.resolve_native_name = [](void*, vise_str_view_t, uint64_t*) -> vise_status_t {
            return VISE_ERR_NOT_FOUND;
        };
        fcHost.invoke_native = [](void*, uint64_t hash, vise_native_ctx_v1* ctx) -> vise_status_t {
            if (!ctx) return VISE_ERR_INTERNAL;
            ctx->return_count = 1u;
            ctx->returns[0]   = 0ull;
            if (hash == kuro::kNatVehIsBigVehicle) {
                return g_fcMock.failIsBig ? VISE_ERR_INTERNAL : VISE_OK;
            }
            if (hash == kuro::kNatScriptGetIdOfThisThread) {
                ctx->returns[0] = 0x00001234ull;
                return VISE_OK;
            }
            if (hash == kuro::kNatScriptGetHashOfThisScript) {
                ctx->returns[0] = 0x5B5EEFFEull;
                return VISE_OK;
            }
            if (hash == kuro::kNatVehGetCurrentModInSlot) {
                return g_fcMock.failTracker ? VISE_ERR_INTERNAL : VISE_OK;
            }
            if (hash == kuro::kNatVehSetIsStolen || hash == kuro::kNatVehSetHasBeenOwnedByPlayer ||
                hash == kuro::kNatVehAddToStoredStates || hash == kuro::kNatVehRemoveModItem ||
                hash == kuro::kNatVehSetNeedsHotwired || hash == kuro::kNatVehTrackPosition ||
                hash == kuro::kNatAiTransportSetConfigFlag || hash == kuro::kNatDecorSetBool ||
                hash == kuro::kNatDecorSetInt) {
                ++g_fcMock.mutationCalls;
            }
            return VISE_OK;
        };

        mm::TargetImageMatch fakeTarget{};
        fakeTarget.coreMatched        = true;
        fakeTarget.matched            = true;
        fakeTarget.unlockMatched      = true;
        fakeTarget.vehicleDiagMatched = true;
        fakeTarget.vehicleRegMatched  = true;

        auto makeBaseSnap = []() {
            kuro::VehicleInfoSnapshot s{};
            s.inventoryLoaded         = true;
            s.inventoryTruncated      = false;
            s.playerPed               = {0xAAAAull, 0xBBBBull};
            s.hasPlayerInvId          = true;
            s.playerInvId             = 0xC0000003u;
            s.currentVeh              = {0x1111ull, 0x2222ull};
            s.hasModelHash            = true;
            s.modelHash               = 0xD955DFF62D34D472ull;
            s.hasVehClass             = true;
            s.vehClass                = 6;
            s.hasDriveable            = true;
            s.driveable               = true;
            s.hasIsBigVehicle         = true;
            s.isBigVehicle            = false;
            s.decorIneligible         = {true, true, false, false, false};  // probed & absent
            s.decorForceTracker       = {true, true, false, false, false};
            s.decorBlocked50B8        = {true, true, false, false, false};
            s.decorUnregistered       = {true, true, false, false, false};
            s.decorRegistered         = {true, true, false, false, false};
            s.hasTransportFlag60      = true;
            s.transportFlag60         = false;
            s.entityItemBinding.probed = true;
            s.structs.hasBindComp     = false;
            s.structs.bindCompPtr     = 0u;
            s.decorInstanceId         = {true, true, true, true, 0x55456CD8};
            s.hasTrackerModItem       = true;
            s.trackerModItem          = 0u;
            s.hasActiveCharHash       = true;
            s.activeCharHash          = kuro::kCharHashJason;
            return s;
        };

        kuro::VehicleRegController fcCtrl(&fcHost);
        std::string fb;

        // 6a. Missing hasDriveable -> fail closed
        {
            auto s = makeBaseSnap();
            s.hasDriveable = false;
            CHECK(!fcCtrl.beginRegistration(fakeTarget, s, 1000u, fb));
            CHECK(fb.find("driveable") != std::string::npos);
        }
        // 6b. Missing hasIsBigVehicle + IS_BIG_VEHICLE invoke failure -> fail closed
        {
            auto s = makeBaseSnap();
            s.hasIsBigVehicle = false;
            g_fcMock.failIsBig = true;
            CHECK(!fcCtrl.beginRegistration(fakeTarget, s, 1000u, fb));
            CHECK(fb.find("IS_BIG_VEHICLE") != std::string::npos);
            g_fcMock.failIsBig = false;
        }
        // 6c. Unprobed decorIneligible (failed native probe) -> fail closed
        {
            auto s = makeBaseSnap();
            s.decorIneligible = {};  // probed=false
            CHECK(!fcCtrl.beginRegistration(fakeTarget, s, 1000u, fb));
            CHECK(fb.find("0x34482059") != std::string::npos);
        }
        // 6d. Unprobed decorInstanceId (failed native probe) -> fail closed
        {
            auto s = makeBaseSnap();
            s.decorInstanceId = {};  // probed=false
            CHECK(!fcCtrl.beginRegistration(fakeTarget, s, 1000u, fb));
            CHECK(fb.find("0x45EEBD7D") != std::string::npos);
        }
        // 6e. Existing decorInstanceId with readOk=false -> fail closed
        {
            auto s = makeBaseSnap();
            s.decorInstanceId = {true, true, true, false, 0};
            CHECK(!fcCtrl.beginRegistration(fakeTarget, s, 1000u, fb));
            CHECK(fb.find("0x45EEBD7D") != std::string::npos);
        }
        // 6f. Missing hasTrackerModItem + tracker slot native failure -> fail closed
        {
            auto s = makeBaseSnap();
            s.hasTrackerModItem = false;
            g_fcMock.failTracker = true;
            CHECK(!fcCtrl.beginRegistration(fakeTarget, s, 1000u, fb));
            CHECK(fb.find("0x8C570222") != std::string::npos);
            g_fcMock.failTracker = false;
        }
        // 6g. Locked tracker variant -> fail closed
        {
            auto s = makeBaseSnap();
            g_fcMock.failTracker = true;  // fallback to snapshot's trackerModItem
            s.trackerModItem = kuro::kTrackerModLockedA;
            CHECK(!fcCtrl.beginRegistration(fakeTarget, s, 1000u, fb));
            CHECK(fb.find("locked high-end tracker") != std::string::npos);
            g_fcMock.failTracker = false;
        }
        // Zero mutations allowed across every single rejected eligibility check!
        CHECK(g_fcMock.mutationCalls == 0);

        // 7. VehicleDiagCapture::capture distinguishes decorator probe failure (probed=false -> PROBE_ERR)
        // from verified unregistered (probed=true, registered=false -> UNREG)
        {
            struct DiagDecorMock {
                bool failDecorReg = false;
            };
            static DiagDecorMock g_ddMock{};
            g_ddMock = {};

            vise_host_api_v1 ddHost{};
            ddHost.size      = sizeof(vise_host_api_v1);
            ddHost.abi_major = VISE_ABI_MAJOR;
            ddHost.abi_minor = VISE_ABI_MINOR;
            ddHost.query_capability = [](void*, vise_str_view_t cap, int32_t* out) -> vise_status_t {
                if (!out) return VISE_ERR_INTERNAL;
                *out = (std::string_view(cap.data ? cap.data : "", cap.len) == "natives") ? 1 : 0;
                return VISE_OK;
            };
            ddHost.resolve_native_name = [](void*, vise_str_view_t, uint64_t*) -> vise_status_t {
                return VISE_ERR_NOT_FOUND;
            };
            ddHost.invoke_native = [](void*, uint64_t hash, vise_native_ctx_v1* ctx) -> vise_status_t {
                if (!ctx) return VISE_ERR_INTERNAL;
                ctx->return_count = 1u;
                ctx->returns[0]   = 0ull;
                if (hash == kuro::kNatVehPlayerPedId || hash == kuro::kNatVehGetPedVehicleUsing) {
                    ctx->returns[0]   = 0x1111ull;
                    ctx->returns[1]   = 0x2222ull;
                    ctx->return_count = 2u;
                    return VISE_OK;
                }
                if (hash == kuro::kNatVehDoesEntityExist) {
                    ctx->returns[0] = 1ull;
                    return VISE_OK;
                }
                if (hash == kuro::kNatDecorIsRegisteredAsType) {
                    if (g_ddMock.failDecorReg) return VISE_ERR_INTERNAL;
                    ctx->returns[0] = 0ull;  // verified unregistered
                    return VISE_OK;
                }
                return VISE_OK;
            };

            kuro::VehicleDiagCapture cap(&ddHost);
            mm::TargetImageMatch emptyTarget{};
            kuro::StoryState st{};

            g_ddMock.failDecorReg = true;
            const auto snapFail = cap.capture(emptyTarget, true, st, {}, false);
            CHECK(!snapFail.decorIneligible.probed && !snapFail.decorInstanceId.probed);
            CHECK(kuro::formatVehicleInfoReport(snapFail).find("ineligible(0x34482059)=PROBE_ERR") != std::string::npos);

            g_ddMock.failDecorReg = false;
            const auto snapUnreg = cap.capture(emptyTarget, true, st, {}, false);
            CHECK(snapUnreg.decorIneligible.probed && !snapUnreg.decorIneligible.registered);
            CHECK(snapUnreg.decorInstanceId.probed && !snapUnreg.decorInstanceId.registered);
            CHECK(kuro::formatVehicleInfoReport(snapUnreg).find("ineligible(0x34482059)=UNREG") != std::string::npos);
        }
    }
}

void testVehicleDiagV5AndPaynSprayV3() {
    // 1. Property-garage subtree extraction: enumerates BOTH Jason (0xBAD2E902) & Lucia (0xF773FC77)
    //    siblings sharing root slot 0x7802A00F, primary + secondary-only garages, and same-slot stacks.
    std::vector<kuro::InventorySnapshotNode> fullInv;
    auto pushNode = [&](uint32_t depth, uint32_t slot, uint32_t item, uint64_t glo, uint64_t ghi,
                        int32_t parentIdx, uint16_t childIdx, uint8_t b44, bool hasMeta = false,
                        uint32_t instId = 0u, uint32_t stateId = 0u) -> int32_t {
        kuro::InventorySnapshotNode n{};
        n.depth           = depth;
        n.slotHash        = slot;
        n.itemHash        = item;
        n.quantity        = 1;
        n.guidLo          = glo;
        n.guidHi          = ghi;
        n.nodePtr         = 0x7FF00000ull + static_cast<uintptr_t>(fullInv.size()) * 0x80u;
        n.parentIndex     = parentIdx;
        n.childIndex      = childIdx;
        n.committedByte44 = b44;
        n.hasVehMeta      = hasMeta;
        if (hasMeta) {
            n.vehMetaWords[1u]  = slot;
            n.vehMetaWords[2u]  = kuro::kCharHashJason;
            n.vehMetaWords[3u]  = instId;
            n.vehMetaWords[6u]  = stateId;
            n.vehMetaWords[12u] = 1u;
        }
        const int32_t id = static_cast<int32_t>(fullInv.size());
        fullInv.push_back(n);
        return id;
    };

    const int32_t rootId     = pushNode(0u, 0u, 0x00000001u, 1u, 1u, -1, 0u, 1u);
    const int32_t vehStorId  = pushNode(1u, kuro::kSlotIdVehicleStorage, kuro::kItemVehicleStorageRoot, 2u, 2u, rootId, 7u, 1u);
    const int32_t persContId = pushNode(2u, kuro::kSlotVehicleStoragePersonal, kuro::kItemVehicleStoragePersonal, 3u, 3u, vehStorId, 0u, 1u);
    (void)pushNode(3u, kuro::kSlotIdVehicle0, 0x34F0C579u, 0x101u, 0x201u, persContId, 0u, 1u, true, 0x11112222u, 0x55AA0001u);

    // Root slot 8: Jason AND Lucia sibling stores (exact DFS pre-order)
    const int32_t jasonStore = pushNode(1u, kuro::kSlotPropertyStorageRoot, kuro::kItemPropertyStorageJason, 0x800u, 0x801u, rootId, 8u, 1u);
    const int32_t prop1      = pushNode(2u, kuro::kSlotPropertyEntry, 0x40D8AFD4u, 0x810u, 0x811u, jasonStore, 0u, 1u);
    const int32_t primGar    = pushNode(3u, kuro::kSlotGaragePrimary, kuro::kItemPropertyGarageContainer, 0x830u, 0x831u, prop1, 0u, 1u);
    const int32_t garList1   = pushNode(4u, kuro::kSlotGarageVehicleList, 0x94EEF809u, 0x840u, 0x841u, primGar, 0u, 1u);
    // 2 vehicles stacked on the SAME slotid_vehicle_0 under garList1 (anomaly!)
    (void)pushNode(5u, kuro::kSlotIdVehicle0, 0x3262A68Du, 0x901u, 0x902u, garList1, 0u, 1u, true, 0x33334444u, 0x55AA0001u);
    (void)pushNode(5u, kuro::kSlotIdVehicle0, 0xCAC34113u, 0x903u, 0x904u, garList1, 1u, 0u, true, 0x33335555u, 0x55AA0002u);

    // Secondary-only garage on prop2 (no primary garage!)
    const int32_t prop2      = pushNode(2u, kuro::kSlotPropertyEntry, 0x87D55CDEu, 0x820u, 0x821u, jasonStore, 1u, 1u);
    const int32_t secGar     = pushNode(3u, kuro::kSlotGarageSecondary, kuro::kItemPropertyGarageContainer, 0x850u, 0x851u, prop2, 0u, 1u);
    const int32_t garList2   = pushNode(4u, kuro::kSlotGarageVehicleList, 0x94EEF809u, 0x860u, 0x861u, secGar, 0u, 1u);
    (void)pushNode(5u, kuro::kSlotIdVehicle0, 0x0D9C71B0u, 0x905u, 0x906u, garList2, 0u, 1u, true, 0x44445555u, 0x55AA0003u);

    // Lucia store sharing root slot 0x7802A00F
    const int32_t luciaStore = pushNode(1u, kuro::kSlotPropertyStorageRoot, kuro::kItemPropertyStorageLucia, 0x870u, 0x871u, rootId, 9u, 1u);
    (void)pushNode(2u, kuro::kSlotPropertyEntry, 0x1234ABCDu, 0x880u, 0x881u, luciaStore, 0u, 1u);

    const auto propSub = kuro::filterPropertyGarageSubtrees(fullInv);
    CHECK(propSub.size() == 12u);
    CHECK(propSub[0].itemHash == kuro::kItemPropertyStorageJason);
    CHECK(propSub[10].itemHash == kuro::kItemPropertyStorageLucia);
    CHECK(propSub[11].itemHash == 0x1234ABCDu);

    // Parent path formatting walks remapped parentIndex all the way to character store
    const std::string stackedPath = kuro::buildNodeInventoryPath(propSub, 4u);
    CHECK(stackedPath.find("property_storage_jason") != std::string::npos);
    CHECK(stackedPath.find("slot_garage_primary") != std::string::npos);
    CHECK(stackedPath.find("slotid_garage") != std::string::npos);
    CHECK(stackedPath.find("slotid_vehicle_0") != std::string::npos);

    const std::string secPath = kuro::buildNodeInventoryPath(propSub, 9u);
    CHECK(secPath.find("slot_garage_secondary") != std::string::npos);

    // Same-slot anomaly detector catches the 2-car stack on slotid_vehicle_0, and ignores normal 2x 0xE99F1E83 properties
    const auto anoms = kuro::detectSameSlotSiblingAnomalies(propSub);
    CHECK(anoms.size() == 1u);
    CHECK(anoms[0].slotHash == kuro::kSlotIdVehicle0);
    CHECK(anoms[0].childIndices.size() == 2u);

    // 2. Fake-host VehicleDiagCapture v5 test: invokes _INVENTORY_GET_INVENTORY_ID_FROM_PED,
    //    _GET_INFO_FOR_ITEM_ON_ENTITY (zero-init 32B out-params), _ITEMDATABASE_DOES_ITEM_HAVE_TAG, and flag 77.
    struct V5Mock {
        kuro::EntityHandle16 ped{0xA1A1ull, 0xB2B2ull};
        kuro::EntityHandle16 veh{0xC3C3ull, 0xD4D4ull};
        bool failEntityBinding = false;
        int  invIdCalls        = 0;
        int  bindingCalls      = 0;
        int  flag77Calls       = 0;
        int  hasTagCalls       = 0;
    };
    static V5Mock g_v5Mock{};
    g_v5Mock = {};

    vise_host_api_v1 host{};
    host.size      = sizeof(host);
    host.abi_major = 1u;
    host.abi_minor = 6u;
    host.query_capability = [](void*, vise_str_view_t cap, int32_t* out) -> vise_status_t {
        const std::string_view sv(cap.data ? cap.data : "", cap.len);
        *out = (sv == "natives") ? 1 : 0;
        return VISE_OK;
    };
    host.resolve_native_name = [](void*, vise_str_view_t, uint64_t*) -> vise_status_t {
        return VISE_ERR_NOT_FOUND;
    };
    host.invoke_native = [](void*, uint64_t hash, vise_native_ctx_v1* ctx) -> vise_status_t {
        ctx->return_count = 1u;
        ctx->returns[0]   = 0ull;
        if (hash == kuro::kNatVehPlayerPedId) {
            ctx->return_count = 2u;
            ctx->returns[0] = g_v5Mock.ped.lo;
            ctx->returns[1] = g_v5Mock.ped.hi;
            return VISE_OK;
        }
        if (hash == kuro::kNatVehDoesEntityExist) {
            const bool ok = (ctx->args[0] == g_v5Mock.ped.lo && ctx->args[1] == g_v5Mock.ped.hi) ||
                            (ctx->args[0] == g_v5Mock.veh.lo && ctx->args[1] == g_v5Mock.veh.hi);
            ctx->returns[0] = ok ? 1ull : 0ull;
            return VISE_OK;
        }
        if (hash == kuro::kNatVehGetPedVehicleUsing) {
            ctx->return_count = 2u;
            ctx->returns[0] = g_v5Mock.veh.lo;
            ctx->returns[1] = g_v5Mock.veh.hi;
            return VISE_OK;
        }
        if (hash == kuro::kNatInvGetInventoryIdFromPed) {
            ++g_v5Mock.invIdCalls;
            ctx->returns[0] = 0xC0000003ull;
            return VISE_OK;
        }
        if (hash == kuro::kNatAiTransportGetConfigFlag) {
            if (static_cast<int32_t>(ctx->args[2]) == 77) {
                ++g_v5Mock.flag77Calls;
                ctx->returns[0] = 1ull;
            }
            return VISE_OK;
        }
        if (hash == kuro::kNatEntGetInfoForItemOnEntity) {
            ++g_v5Mock.bindingCalls;
            if (g_v5Mock.failEntityBinding) return VISE_ERR_INTERNAL;
            if (ctx->arg_count == 4u && ctx->args[2] != 0ull && ctx->args[3] != 0ull) {
                auto* outInv  = reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(ctx->args[2]));
                auto* outGuid = reinterpret_cast<uint64_t*>(static_cast<uintptr_t>(ctx->args[3]));
                *outInv     = 0xC0000003u;
                outGuid[0]  = 0x1122334455667788ull;
                outGuid[1]  = 0x99AABBCCDDEEFF00ull;
            }
            ctx->return_count = 0u;
            return VISE_OK;
        }
        if (hash == kuro::kNatItemDbDoesItemHaveTag) {
            ++g_v5Mock.hasTagCalls;
            const uint32_t item = static_cast<uint32_t>(ctx->args[0]);
            const uint32_t tag  = static_cast<uint32_t>(ctx->args[1]);
            const bool isCar = (item == 0x34F0C579u || item == 0x3262A68Du || item == 0xCAC34113u || item == 0x0D9C71B0u);
            if (tag == kuro::kItemTagVehicle) {
                ctx->returns[0] = isCar ? 1ull : 0ull;
            } else if (tag == kuro::kItemTagVehicleExclude) {
                ctx->returns[0] = (item == 0xCAC34113u) ? 1ull : 0ull;  // excluded item tests !exclude predicate
            }
            return VISE_OK;
        }
        return VISE_OK;
    };

    kuro::VehicleDiagCapture cap(&host);
    mm::TargetImageMatch emptyTarget{};
    kuro::StoryState st{true, false, false};

    // First capture: _GET_INFO_FOR_ITEM_ON_ENTITY fails -> MUST print UNAVAILABLE, never UNBOUND
    g_v5Mock.failEntityBinding = true;
    const auto snapUnavail = cap.capture(emptyTarget, true, st, fullInv, true, /*inventoryTruncated=*/true);
    CHECK(g_v5Mock.invIdCalls == 1);
    CHECK(g_v5Mock.flag77Calls == 1);
    CHECK(g_v5Mock.bindingCalls == 1);
    CHECK(g_v5Mock.hasTagCalls > 0);
    CHECK(snapUnavail.hasPlayerInvId && snapUnavail.playerInvId == 0xC0000003u);
    CHECK(snapUnavail.hasTransportFlag77 && snapUnavail.transportFlag77);
    CHECK(!snapUnavail.entityItemBinding.probed);
    CHECK(snapUnavail.inventoryTruncated);
    const std::string unavailTxt = kuro::formatVehicleInfoReport(snapUnavail);
    CHECK(unavailTxt.find("Dump v5") != std::string::npos);
    CHECK(unavailTxt.find("playerInvId=0xC0000003") != std::string::npos);
    CHECK(unavailTxt.find("f77=1") != std::string::npos);
    CHECK(unavailTxt.find("entityItemBinding(ENTITY::_GET_INFO_FOR_ITEM_ON_ENTITY, slot0x59 comp+0x1030/+0x1038): UNAVAILABLE") != std::string::npos);
    CHECK(unavailTxt.find("UNBOUND") == std::string::npos);

    // Second capture: bound + StoredVehicleState multi-ref (both personal & property) + twin candidates
    g_v5Mock.failEntityBinding = false;
    auto snapBound = cap.capture(emptyTarget, true, st, fullInv, true, /*inventoryTruncated=*/true);
    CHECK(snapBound.entityItemBinding.probed && snapBound.entityItemBinding.bound());
    CHECK(snapBound.entityItemBinding.invId == 0xC0000003u);
    CHECK(snapBound.entityItemBinding.guidLo == 0x1122334455667788ull);
    CHECK(snapBound.entityItemBinding.guidHi == 0x99AABBCCDDEEFF00ull);

    snapBound.hasStoredRegistry   = true;
    snapBound.storedRegistryCount = 2u;
    kuro::StoredVehicleEntryDiag se0{};
    se0.index = 0u; se0.entryPtr = 0x70010000ull; se0.detailedActive = true; se0.stateId = 0x55AA0001u;
    se0.entityFieldF8 = 0x0042u; se0.itemKey18 = 0xAFA90497u; se0.variantKey1C = 0x11223344u;
    kuro::StoredVehicleEntryDiag se1{};
    se1.index = 1u; se1.entryPtr = 0x70020000ull; se1.detailedActive = true; se1.stateId = 0x55AA0002u;
    se1.entityFieldF8 = 0x0043u; se1.itemKey18 = 0xAFA90497u; se1.variantKey1C = 0x11223344u;
    snapBound.storedEntries.push_back(se0);
    snapBound.storedEntries.push_back(se1);

    const std::string boundTxt = kuro::formatVehicleInfoReport(snapBound);
    CHECK(boundTxt.find("BOUND invId=0xC0000003 guid=0x1122334455667788:99AABBCCDDEEFF00 raw32=[") != std::string::npos);
    CHECK(boundTxt.find("detailedActive=2/50") != std::string::npos);
    CHECK(boundTxt.find("WARNING: inventory snapshot truncated") != std::string::npos);
    CHECK(boundTxt.find("entF8(+0x14)=0x0042 itemKey(+0x18)=0xAFA90497 varKey(+0x1C)=0x11223344") != std::string::npos);
    // Both personal AND property references for stateId 0x55AA0001 must appear (no break;)
    CHECK(boundTxt.find("[personal]") != std::string::npos);
    CHECK(boundTxt.find("[property]") != std::string::npos);
    CHECK(boundTxt.find("[Stored State Twin Candidates (same +0x18/+0x1C, candidates only)]") != std::string::npos);
    CHECK(boundTxt.find("entries=[0, 1]") != std::string::npos);
    CHECK(boundTxt.find("[Inventory Property Garages") != std::string::npos);
    CHECK(boundTxt.find("propTag=1(b=1,x=0)") != std::string::npos);
    CHECK(boundTxt.find("propTag=0(b=1,x=1)") != std::string::npos);
    CHECK(boundTxt.find("persistentVehCount=") != std::string::npos);
    CHECK(boundTxt.find("blocked50B8(0x50B8B193)=") != std::string::npos);
    CHECK(boundTxt.find("BindComp59=") != std::string::npos);
    CHECK(boundTxt.find("byte44=0x01") != std::string::npos);
    CHECK(boundTxt.find("byte44=0x00") != std::string::npos);
    CHECK(boundTxt.find("[Same-Slot Sibling Anomalies") != std::string::npos);
    CHECK(boundTxt.find("[property] count=2 slot=0x2255FA35(slotid_vehicle_0)") != std::string::npos);

    // 3. Pay 'n' Spray Observer v3 report enrichment: captureComplete, caller counts, resolvedParent, Before->After moves
    kuro::PaynSprayCaptureReport pns{};
    pns.startedAtMs     = 1000u;
    pns.stoppedAtMs     = 5000u;
    pns.hooksInstalled  = 5u;
    pns.hooksTotal      = 5u;
    pns.droppedEvents   = 0u;
    pns.drainIncomplete = false;
    pns.hasBeforeSnap   = true;
    pns.beforeSnap      = snapBound;
    pns.hasAfterSnap    = true;
    pns.afterSnap       = snapBound;
    // Simulate moving the personal car (0x101:0x201) into property garage in afterSnap
    if (!pns.afterSnap.vehicleStorageNodes.empty()) {
        auto movedCar = pns.afterSnap.vehicleStorageNodes.back();
        pns.afterSnap.vehicleStorageNodes.pop_back();
        movedCar.parentIndex = 3;  // under garList1 in propSub (0=jasonStore,1=prop1,2=primGar,3=garList1)
        movedCar.slotHash    = kuro::kSlotIdVehicle2;
        pns.afterSnap.propertyGarageNodes.push_back(movedCar);
    }

    kuro::PaynSprayEvent ev{};
    ev.timestampMs = 2000u;
    ev.kind        = kuro::PaynSprayEventKind::InvAddOpInit;
    ev.callerRva   = 0x02ED6A01u;
    ev.itemHash    = 0x34F0C579u;
    ev.slotHash    = kuro::kSlotIdVehicle2;
    ev.reason      = 0xDFADCFB3u;
    ev.quantity    = 1u;
    ev.guidLo      = 0x840u;
    ev.guidHi      = 0x841u;  // garList1 parent GUID in property tree
    pns.events.push_back(ev);

    const std::string pnsTxt = kuro::formatPaynSprayReport(pns);
    CHECK(pnsTxt.find("captureComplete=1") != std::string::npos);
    CHECK(pnsTxt.find("[Event Counts by Kind & Caller]") != std::string::npos);
    CHECK(pnsTxt.find("caller=base+0x02ED6A01") != std::string::npos);
    CHECK(pnsTxt.find("[eviction/move caller]") != std::string::npos);
    CHECK(pnsTxt.find("reason=0xDFADCFB3(reason_move_item)") != std::string::npos);
    CHECK(pnsTxt.find("resolvedParent=[before:property:") != std::string::npos);
    CHECK(pnsTxt.find("[Observed Vehicle Moves (Before -> After)]") != std::string::npos);
    CHECK(pnsTxt.find("MOVED (same GUID 0x0000000000000101:0000000000000201") != std::string::npos);

    pns.droppedEvents = 3u;
    CHECK(kuro::formatPaynSprayReport(pns).find("captureComplete=0") != std::string::npos);
}

void testVehicleRegV5DeepTraceParity() {
    // 1. unrotateScriptGuidHalf matches all 4 live V5.7z bound vehicles (rotl64/rotr64 per 64-bit half)
    CHECK(kuro::unrotateScriptGuidHalf(0x0000000080000000ull) == 0x8000000000000000ull);
    CHECK(kuro::unrotateScriptGuidHalf(0x3F1BABAF40D8AFD4ull) == 0x40D8AFD43F1BABAFull);  // PreOwnedSUV
    CHECK(kuro::unrotateScriptGuidHalf(0x32110C5DCD2E02DCull) == 0xCD2E02DC32110C5Dull);  // SilverCar
    CHECK(kuro::unrotateScriptGuidHalf(0x565EBB4275DDE79Cull) == 0x75DDE79C565EBB42ull);  // BlackCar
    CHECK(kuro::unrotateScriptGuidHalf(0x904C3404DEF55234ull) == 0xDEF55234904C3404ull);  // RedCar

    // 2. resolveLiveStoredVehicleStateV5: RedCar same-model twin distinction, ambiguous fail-closed, 0-match cap count
    {
        kuro::VehicleInfoSnapshot snap{};
        snap.structs.hasEntity        = true;
        snap.structs.hasEntityFieldF8 = true;
        snap.structs.entityFieldF8    = 0x062Cu;
        snap.hasCurrentVehItem        = true;
        snap.currentVehItem           = 0xAFA90497u;

        // Property garage references twin [6] (0x7D5FA026, entF8=0x16B2); live RedCar is unreferenced [18] (0x2814E858, entF8=0x062C).
        kuro::InventorySnapshotNode ownedTwin{};
        ownedTwin.hasVehMeta        = true;
        ownedTwin.vehMetaWords[3u]  = 0x11111111u;
        ownedTwin.vehMetaWords[6u]  = 0x7D5FA026u;
        snap.propertyGarageNodes.push_back(ownedTwin);

        kuro::StoredVehicleEntryDiag eTwin{};
        eTwin.index = 6u; eTwin.stateId = 0x7D5FA026u; eTwin.detailedActive = false;
        eTwin.entityFieldF8 = 0x16B2u; eTwin.itemKey18 = 0xAFA90497u;
        kuro::StoredVehicleEntryDiag eLive{};
        eLive.index = 18u; eLive.stateId = 0x2814E858u; eLive.detailedActive = true;
        eLive.entityFieldF8 = 0x062Cu; eLive.itemKey18 = 0xAFA90497u;
        snap.storedEntries.push_back(eTwin);
        snap.storedEntries.push_back(eLive);

        const auto dOk = kuro::resolveLiveStoredVehicleStateV5(snap, 0xAFA90497u);
        CHECK(dOk.reused && !dOk.ambiguous && dOk.matchCount == 1u && dOk.stateId == 0x2814E858u && dOk.detailedActiveCount == 1u);

        // LIVE TARGET MATCH tag in Dump v5 report
        const std::string dumpTxt = kuro::formatVehicleInfoReport(snap);
        CHECK(dumpTxt.find("entityFieldF8(+0xF8)=0x062C") != std::string::npos);

        // Duplicate unreferenced entry matching same +0xF8/+0x18 -> fail closed (ambiguous)
        kuro::StoredVehicleEntryDiag eDup = eLive;
        eDup.index = 19u; eDup.stateId = 0x2814E859u;
        snap.storedEntries.push_back(eDup);
        const auto dAmb = kuro::resolveLiveStoredVehicleStateV5(snap, 0xAFA90497u);
        CHECK(!dAmb.reused && dAmb.ambiguous && dAmb.matchCount == 2u && dAmb.stateId == 0u && dAmb.detailedActiveCount == 2u);

        // 0 matches -> reused=false, ambiguous=false, alreadyReferenced=false
        snap.structs.entityFieldF8 = 0x9999u;
        const auto dNone = kuro::resolveLiveStoredVehicleStateV5(snap, 0xAFA90497u);
        CHECK(!dNone.reused && !dNone.ambiguous && !dNone.alreadyReferenced && dNone.matchCount == 0u && dNone.detailedActiveCount == 2u);

        // Matches an ALREADY-REFERENCED StoredVehicleState (twin [6], entF8=0x16B2) -> alreadyReferenced=true (fail closed!)
        snap.structs.entityFieldF8 = 0x16B2u;
        const auto dRef = kuro::resolveLiveStoredVehicleStateV5(snap, 0xAFA90497u);
        CHECK(!dRef.reused && !dRef.ambiguous && dRef.alreadyReferenced && dRef.referencedStateId == 0x7D5FA026u);
    }

    // 3. checkActivePersonalOccupancyV5: park-first no-eviction rule + Lucia isolation + idempotent same-instId allow
    {
        kuro::PersonalVehicleSlotState tree{};
        kuro::PersonalVehicleSlotEntry lucia{};
        lucia.slotHash = kuro::kSlotIdVehicle1; lucia.found = true; lucia.hasVehMeta = true;
        lucia.vehMetaWords[2u] = kuro::kCharHashLucia;
        lucia.vehMetaWords[3u] = 0xAAAAAAAAu;
        tree.slots.push_back(lucia);

        std::string reason;
        // Only Lucia present -> Jason is free to register!
        CHECK(kuro::checkActivePersonalOccupancyV5(tree, kuro::kCharHashJason, 0x12345678u, reason));

        // Add Jason's active personal car in slotid_vehicle_0 -> DIFFERENT instId MUST fail closed!
        kuro::PersonalVehicleSlotEntry jasonCar{};
        jasonCar.slotHash = kuro::kSlotIdVehicle0; jasonCar.found = true; jasonCar.hasVehMeta = true;
        jasonCar.vehMetaWords[2u] = kuro::kCharHashJason;
        jasonCar.vehMetaWords[3u] = 0xDEADBEEFu;
        tree.slots.push_back(jasonCar);

        CHECK(!kuro::checkActivePersonalOccupancyV5(tree, kuro::kCharHashJason, 0x12345678u, reason));
        CHECK(reason.find("Park your current personal car in a garage first") != std::string::npos);

        // Same instId (idempotent re-register) -> allowed!
        CHECK(kuro::checkActivePersonalOccupancyV5(tree, kuro::kCharHashJason, 0xDEADBEEFu, reason));
    }

    // 4. countPersistentOwnedVehicles + hasInstIdInPropertyTree (excludes exclusive & 0x2000/0x10000 flags)
    {
        kuro::VehicleInfoSnapshot snap{};
        // 2 normal property vehicles + 1 excluded flag (0x2000) + 1 excluded flag (0x10000)
        auto addPropCar = [&](uint32_t instId, uint32_t flags) {
            kuro::InventorySnapshotNode n{};
            n.hasVehMeta = true; n.vehMetaWords[3u] = instId; n.vehMetaWords[7u] = flags;
            snap.propertyGarageNodes.push_back(n);
        };
        addPropCar(0x1001u, 0x00000020u);
        addPropCar(0x1002u, 0x00000030u);
        addPropCar(0x1003u, 0x00002020u);  // excluded by 0x2000
        addPropCar(0x1004u, 0x00010020u);  // excluded by 0x10000

        // vehicleStorageNodes: 1 personal + 1 exclusive (excluded!)
        kuro::InventorySnapshotNode persCont{};
        persCont.slotHash = kuro::kSlotVehicleStoragePersonal; persCont.itemHash = kuro::kItemVehicleStoragePersonal; persCont.parentIndex = -1;
        kuro::InventorySnapshotNode persCar{};
        persCar.parentIndex = 0; persCar.hasVehMeta = true; persCar.vehMetaWords[3u] = 0x2001u; persCar.vehMetaWords[7u] = 0x00000830u;
        kuro::InventorySnapshotNode exclCont{};
        exclCont.slotHash = kuro::kSlotVehicleStorageExclusive; exclCont.itemHash = kuro::kItemVehicleStorageExclusive; exclCont.parentIndex = -1;
        kuro::InventorySnapshotNode exclCar{};
        exclCar.parentIndex = 2; exclCar.hasVehMeta = true; exclCar.vehMetaWords[3u] = 0x3001u; exclCar.vehMetaWords[7u] = 0x00000820u;
        snap.vehicleStorageNodes = {persCont, persCar, exclCont, exclCar};

        CHECK(kuro::countPersistentOwnedVehicles(snap) == 3u);
        CHECK(kuro::hasInstIdInPropertyTree(snap, 0x1002u));
        CHECK(!kuro::hasInstIdInPropertyTree(snap, 0x9999u));
    }

    // 5. Fake-host ABI verification for v5.1 natives: _SET_ENTITY_OWNER (0x38 struct ptr), _SET_DETAILED_STORED_VEHICLE_STATE,
    //    INVENTORY::_SET_ITEM_FOR_ENTITY (0x1410FF7B0 dword-swap -> verbatim raw GUID), and _GET_INFO_FOR_ITEM_ON_ENTITY round-trip.
    {
        struct V5NativeMock {
            bool     ownerAbiOk       = false;
            bool     detailedAbiOk    = false;
            bool     setItemAbiOk     = false;
            bool     bindingAbiOk     = false;
            bool     tagAbiOk         = false;
            bool     failDetailed     = false;
            bool     failOwner        = false;
            bool     failSetItem      = false;
            bool     failCharHash     = false;
            bool     failTag          = false;
            bool     tagExcludeA      = false;
            bool     tagCondB         = false;
            bool     tagCondKeepB     = false;
            uint32_t boundInvId       = 0xC0000003u;
            uint64_t boundRawLo       = 0x8000000000000000ull;
            uint64_t boundRawHi       = 0xDEF55234904C3404ull;
            int      mutationCalls    = 0;
        };
        static V5NativeMock g_m{};
        g_m = {};

        vise_host_api_v1 host{};
        host.size      = sizeof(host);
        host.abi_major = VISE_ABI_MAJOR;
        host.abi_minor = VISE_ABI_MINOR;
        host.query_capability = [](void*, vise_str_view_t cap, int32_t* out) -> vise_status_t {
            *out = (std::string_view(cap.data ? cap.data : "", cap.len) == "natives") ? 1 : 0;
            return VISE_OK;
        };
        host.resolve_native_name = [](void*, vise_str_view_t, uint64_t*) -> vise_status_t {
            return VISE_ERR_NOT_FOUND;
        };
        host.invoke_native = [](void*, uint64_t hash, vise_native_ctx_v1* ctx) -> vise_status_t {
            ctx->return_count = 1u;
            ctx->returns[0]   = 0ull;
            if (hash == kuro::kNatPlayerGetCharHash) {
                if (g_m.failCharHash) return VISE_ERR_INTERNAL;
                ctx->returns[0] = kuro::kCharHashJason;
                return VISE_OK;
            }
            if (hash == kuro::kNatVehDoesHaveAnyTag) {
                if (g_m.failTag) return VISE_ERR_INTERNAL;
                if (ctx->arg_count == 3u && ctx->args[0] == 0x1111ull && ctx->args[1] == 0x2222ull && ctx->args[2] != 0ull) {
                    const auto* arr = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(ctx->args[2]));
                    uint32_t cnt = 0u, elemSz = 0u, tag = 0u;
                    std::memcpy(&cnt,    arr + 0x08u, 4u);
                    std::memcpy(&elemSz, arr + 0x10u, 4u);
                    std::memcpy(&tag,    arr + 0x28u, 4u);
                    if (cnt == 1u && elemSz == 4u) {
                        g_m.tagAbiOk = true;
                        if (tag == kuro::kVehTagFlag64ExcludeA)     ctx->returns[0] = g_m.tagExcludeA ? 1ull : 0ull;
                        else if (tag == kuro::kVehTagFlag64CondB)   ctx->returns[0] = g_m.tagCondB ? 1ull : 0ull;
                        else if (tag == kuro::kVehTagFlag64CondKeepB) ctx->returns[0] = g_m.tagCondKeepB ? 1ull : 0ull;
                    }
                }
                return VISE_OK;
            }
            if (hash == kuro::kNatEntSetEntityOwner) {
                if (g_m.failOwner) return VISE_ERR_INTERNAL;
                if (ctx->arg_count == 3u && ctx->args[0] == 0x1111ull && ctx->args[1] == 0x2222ull && ctx->args[2] != 0ull) {
                    const auto* d = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(ctx->args[2]));
                    uint64_t f0 = 0u, pedLo = 0u, pedHi = 0u;
                    uint32_t f18 = 0u, f1C = 0u;
                    std::memcpy(&f0,    d + 0x00u, 8u);
                    std::memcpy(&pedLo, d + 0x08u, 8u);
                    std::memcpy(&pedHi, d + 0x10u, 8u);
                    std::memcpy(&f18,   d + 0x18u, 4u);
                    std::memcpy(&f1C,   d + 0x1Cu, 4u);
                    bool tailZero = true;
                    for (std::size_t i = 0x20u; i < 0x38u; ++i) {
                        if (d[i] != 0u) tailZero = false;
                    }
                    g_m.ownerAbiOk = (f0 == 0ull && pedLo == 0xAAAAull && pedHi == 0xBBBBull &&
                                      f18 == 1u && f1C == 2u && tailZero);
                }
                ++g_m.mutationCalls;
                return VISE_OK;
            }
            if (hash == kuro::kNatVehSetDetailedStoredState) {
                g_m.detailedAbiOk = (ctx->arg_count == 2u && ctx->args[0] == 0x2814E858ull && ctx->args[1] == 1ull);
                ctx->returns[0]   = (!g_m.failDetailed && g_m.detailedAbiOk) ? 1ull : 0ull;
                ++g_m.mutationCalls;
                return VISE_OK;
            }
            if (hash == kuro::kNatInvSetItemForEntity) {
                ++g_m.mutationCalls;
                if (g_m.failSetItem) return VISE_ERR_INTERNAL;
                if (ctx->arg_count == 4u && ctx->args[1] == 0x1111ull && ctx->args[2] == 0x2222ull && ctx->args[3] != 0ull) {
                    // Emulate exact 1.0.2.1 0x1410FF7B0 dword-swap -> 0x1405F0FF0 raw GUID storage!
                    const auto* d = reinterpret_cast<const uint32_t*>(static_cast<uintptr_t>(ctx->args[3]));
                    g_m.boundInvId   = static_cast<uint32_t>(ctx->args[0] & 0xFFFFFFFFull);
                    g_m.boundRawLo   = (static_cast<uint64_t>(d[0]) << 32u) | static_cast<uint64_t>(d[1]);
                    g_m.boundRawHi   = (static_cast<uint64_t>(d[2]) << 32u) | static_cast<uint64_t>(d[3]);
                    g_m.setItemAbiOk = (g_m.boundInvId != 0u && g_m.boundRawLo != 0u && g_m.boundRawHi != 0u);
                }
                ctx->return_count = 0u;
                return VISE_OK;
            }
            if (hash == kuro::kNatEntGetInfoForItemOnEntity) {
                if (ctx->arg_count == 4u && ctx->args[2] != 0ull && ctx->args[3] != 0ull) {
                    auto* invOut  = reinterpret_cast<uint32_t*>(static_cast<uintptr_t>(ctx->args[2]));
                    auto* guidOut = reinterpret_cast<uint64_t*>(static_cast<uintptr_t>(ctx->args[3]));
                    *invOut    = g_m.boundInvId;
                    guidOut[0] = kuro::rotateScriptGuidHalf(g_m.boundRawLo);
                    guidOut[1] = kuro::rotateScriptGuidHalf(g_m.boundRawHi);
                    g_m.bindingAbiOk = true;
                }
                ctx->return_count = 0u;
                return VISE_OK;
            }
            if (hash == kuro::kNatVehSetIsStolen || hash == kuro::kNatVehSetHasBeenOwnedByPlayer ||
                hash == kuro::kNatVehAddToStoredStates || hash == kuro::kNatVehRemoveModItem ||
                hash == kuro::kNatAiTransportSetConfigFlag || hash == kuro::kNatDecorSetBool ||
                hash == kuro::kNatDecorSetInt) {
                ++g_m.mutationCalls;
            }
            return VISE_OK;
        };

        kuro::VehicleRegController ctrl(&host);
        ctrl.ensureProbed();
        const kuro::EntityHandle16 veh{0x1111ull, 0x2222ull};
        const kuro::EntityHandle16 ped{0xAAAAull, 0xBBBBull};

        // INVENTORY::_SET_ITEM_FOR_ENTITY ABI + 0x1410FF7B0 round-trip across live V5.7z GUIDs + fail-closed guards
        {
            const std::array<std::pair<uint64_t, uint64_t>, 3> kLiveGuids = {{
                {0x8000000000000000ull, 0xDEF55234904C3404ull},
                {0x8000000000000000ull, 0x5AFAA44E914C3404ull},
                {0x8000000000000000ull, 0xC616B27411541161ull},
            }};
            for (const auto& [rawLoIn, rawHiIn] : kLiveGuids) {
                g_m.setItemAbiOk = false;
                CHECK(ctrl.callSetItemForEntity(0xC0000003u, veh, rawLoIn, rawHiIn) && g_m.setItemAbiOk);
                CHECK(g_m.boundInvId == 0xC0000003u && g_m.boundRawLo == rawLoIn && g_m.boundRawHi == rawHiIn);
                uint32_t readInv = 0u;
                uint64_t readLo = 0u, readHi = 0u;
                CHECK(ctrl.callGetEntityItemBinding(veh, readInv, readLo, readHi) && g_m.bindingAbiOk);
                CHECK(readInv == 0xC0000003u && readLo == rawLoIn && readHi == rawHiIn);
            }
            // Reject zero invId or EITHER zero GUID half (would enter 0x143E9617E unbind path!) with zero invoke
            const int beforeMuts = g_m.mutationCalls;
            CHECK(!ctrl.callSetItemForEntity(0u, veh, 0x8000000000000000ull, 0xDEF55234904C3404ull));
            CHECK(!ctrl.callSetItemForEntity(0xC0000003u, veh, 0ull, 0xDEF55234904C3404ull));
            CHECK(!ctrl.callSetItemForEntity(0xC0000003u, veh, 0x8000000000000000ull, 0ull));
            CHECK(!ctrl.callSetItemForEntity(0xC0000003u, {}, 0x8000000000000000ull, 0xDEF55234904C3404ull));
            CHECK(g_m.mutationCalls == beforeMuts);
            g_m.failSetItem = true;
            CHECK(!ctrl.callSetItemForEntity(0xC0000003u, veh, 0x8000000000000000ull, 0xDEF55234904C3404ull));
            g_m.failSetItem = false;
            // Restore baseline bound values for the downstream readback check
            CHECK(ctrl.callSetItemForEntity(0xC0000003u, veh, 0x8000000000000000ull, 0xDEF55234904C3404ull));
        }

        CHECK(ctrl.callSetEntityOwner(veh, ped) && g_m.ownerAbiOk);
        g_m.failOwner = true;
        CHECK(!ctrl.callSetEntityOwner(veh, ped));
        g_m.failOwner = false;

        CHECK(ctrl.callSetDetailedStoredState(0x2814E858u, true) && g_m.detailedAbiOk);
        g_m.failDetailed = true;
        CHECK(!ctrl.callSetDetailedStoredState(0x2814E858u, true));
        g_m.failDetailed = false;

        // Test all 4 branches of gamemodes.story000.cs:150526-150552 tag gate + invoke failure
        bool flag64 = true;
        CHECK(ctrl.callComputeVehMetaTagGateFlag64(veh, flag64) && g_m.tagAbiOk && !flag64);
        g_m.tagExcludeA = true;
        CHECK(ctrl.callComputeVehMetaTagGateFlag64(veh, flag64) && flag64);
        g_m.tagExcludeA = false; g_m.tagCondB = true; g_m.tagCondKeepB = false;
        CHECK(ctrl.callComputeVehMetaTagGateFlag64(veh, flag64) && flag64);
        g_m.tagCondKeepB = true;
        CHECK(ctrl.callComputeVehMetaTagGateFlag64(veh, flag64) && !flag64);
        g_m.tagCondB = false; g_m.tagCondKeepB = false; g_m.failTag = true;
        CHECK(!ctrl.callComputeVehMetaTagGateFlag64(veh, flag64));
        g_m.failTag = false;

        // buildPersonalVehicleMetaWords honors setTagGateFlag64=true (e.g. Lucia 0x860) and false (0x820/0x830)
        {
            const auto metaTagged = kuro::buildPersonalVehicleMetaWords(
                kuro::kCharHashLucia, 0x11223344u, 0x55667788u, 0u, 0u, false, true, false, {}, true);
            CHECK(metaTagged[7u] == (kuro::kVehMetaFlagStoredPersonal | kuro::kVehMetaFlagPersonalDecor | kuro::kVehMetaFlagTagGate));
            const auto metaUntagged = kuro::buildPersonalVehicleMetaWords(
                kuro::kCharHashJason, 0x11223344u, 0x55667788u, 0u, 0u, true, true, false, {}, false);
            CHECK(metaUntagged[7u] == (kuro::kVehMetaFlagStoredPersonal | kuro::kVehMetaFlagPersonalDecor | kuro::kVehMetaFlagRadioOn));
        }

        // Mid-flight character query failure + post-bind / owner / detailed-upgrade fail-closed gate tests
        {
            uint32_t liveCh = 0u;
            g_m.failCharHash = true;
            const bool qFail = ctrl.callGetActiveCharHash(liveCh);
            g_m.failCharHash = false;
            std::string err;
            CHECK(!qFail);
            CHECK(!kuro::verifyMidFlightCharHashV5(qFail, liveCh, kuro::kCharHashJason, err) &&
                  err.find("Could not reconfirm") != std::string::npos);
            CHECK(!kuro::verifyMidFlightCharHashV5(true, 0u, kuro::kCharHashJason, err));
            CHECK(!kuro::verifyMidFlightCharHashV5(true, kuro::kCharHashLucia, kuro::kCharHashJason, err) &&
                  err.find("changed mid-registration") != std::string::npos);
            CHECK(kuro::verifyMidFlightCharHashV5(true, kuro::kCharHashJason, kuro::kCharHashJason, err));

            CHECK(!kuro::evaluateReusedStoredStateUpgradeV5(0x2814E858u, false, err) &&
                  err.find("_SET_DETAILED_STORED_VEHICLE_STATE") != std::string::npos);
            CHECK(kuro::evaluateReusedStoredStateUpgradeV5(0x2814E858u, true, err));

            bool ver = false;
            // Readback invoke failure -> fail closed
            CHECK(!kuro::evaluatePostBindAndOwnerGateV5(true, false, 0xC0000003u, 1ull, 2ull, 0u, 0ull, 0ull, true, ver, err) && !ver);
            // Readback GUID mismatch -> fail closed
            CHECK(!kuro::evaluatePostBindAndOwnerGateV5(true, true, 0xC0000003u, 1ull, 2ull, 0xC0000003u, 1ull, 999ull, true, ver, err) && !ver &&
                  err.find("mismatch") != std::string::npos);
            // Readback OK, _SET_ENTITY_OWNER failed -> fail closed
            CHECK(!kuro::evaluatePostBindAndOwnerGateV5(true, true, 0xC0000003u, 1ull, 2ull, 0xC0000003u, 1ull, 2ull, false, ver, err) && ver &&
                  err.find("_SET_ENTITY_OWNER") != std::string::npos);
            // All OK -> passes!
            CHECK(kuro::evaluatePostBindAndOwnerGateV5(true, true, 0xC0000003u, 1ull, 2ull, 0xC0000003u, 1ull, 2ull, true, ver, err) && ver);

            // canCompleteVehicleRegV5 strictly requires ALL 4 flags
            kuro::VehicleRegSession gateSess{};
            gateSess.vehMetaWritten     = true;
            gateSess.entityBindApplied  = true;
            gateSess.entityBindVerified = false;
            gateSess.setEntityOwnerOk   = true;
            CHECK(!kuro::canCompleteVehicleRegV5(gateSess));
            gateSess.entityBindVerified = true;
            gateSess.setEntityOwnerOk   = false;
            CHECK(!kuro::canCompleteVehicleRegV5(gateSess));
            gateSess.setEntityOwnerOk   = true;
            CHECK(kuro::canCompleteVehicleRegV5(gateSess));
        }

        uint32_t readInv = 0u;
        uint64_t rawLo = 0u, rawHi = 0u;
        CHECK(ctrl.callGetEntityItemBinding(veh, readInv, rawLo, rawHi) && g_m.bindingAbiOk);
        CHECK(readInv == 0xC0000003u);
        CHECK(rawLo == 0x8000000000000000ull && rawHi == 0xDEF55234904C3404ull);

        // 6. v5 fail-closed preflight regression matrix (zero mutations across EVERY refusal!)
        g_m.mutationCalls = 0;
        mm::TargetImageMatch fakeTarget{};
        fakeTarget.coreMatched = fakeTarget.matched = fakeTarget.unlockMatched =
            fakeTarget.vehicleDiagMatched = fakeTarget.vehicleRegMatched = true;

        auto makeV5Snap = [&]() {
            kuro::VehicleInfoSnapshot s{};
            s.inventoryLoaded          = true;
            s.inventoryTruncated       = false;
            s.playerPed                = ped;
            s.hasPlayerInvId           = true;
            s.playerInvId              = 0xC0000003u;
            s.currentVeh               = veh;
            s.hasModelHash             = true;
            s.modelHash                = 0xD955DFF62D34D472ull;
            s.hasVehClass              = true;
            s.vehClass                 = 6;
            s.hasDriveable             = true;
            s.driveable                = true;
            s.hasIsBigVehicle          = true;
            s.isBigVehicle             = false;
            s.decorIneligible          = {true, true, false, false, false};
            s.decorForceTracker        = {true, true, false, false, false};
            s.decorBlocked50B8         = {true, true, false, false, false};
            s.decorUnregistered        = {true, true, false, false, false};
            s.decorRegistered          = {true, true, false, false, false};
            s.hasTransportFlag60       = true;
            s.transportFlag60          = false;
            s.entityItemBinding.probed = true;
            s.structs.hasBindComp      = false;  // fresh unbound street cars have BindComp59=N/A until _SET_ITEM_FOR_ENTITY allocates comp 0x21
            s.structs.bindCompPtr      = 0u;
            s.decorInstanceId          = {true, true, true, true, 0x55456CD8};
            s.hasTrackerModItem        = true;
            s.trackerModItem           = 0u;
            s.hasActiveCharHash        = true;
            s.activeCharHash           = kuro::kCharHashJason;
            return s;
        };

        std::string fb;
        auto checkPreflightReportRecorded = [&]() {
            CHECK(ctrl.session().hasBeforeSnap);
            CHECK(ctrl.session().phase == kuro::VehicleRegPhase::Failed);
            CHECK(ctrl.session().summary == fb);
        };
        {
            auto s = makeV5Snap(); s.inventoryTruncated = true;
            CHECK(!ctrl.beginRegistration(fakeTarget, s, 1000u, fb) && fb.find("truncated") != std::string::npos);
            checkPreflightReportRecorded();
        }
        {
            auto s = makeV5Snap(); s.hasPlayerInvId = false;
            CHECK(!ctrl.beginRegistration(fakeTarget, s, 1000u, fb) && fb.find("inventory ID") != std::string::npos);
            checkPreflightReportRecorded();
        }
        {
            auto s = makeV5Snap(); s.decorForceTracker = {true, true, true, true, true};
            CHECK(!ctrl.beginRegistration(fakeTarget, s, 1000u, fb) && fb.find("0x4B4CB035") != std::string::npos);
            checkPreflightReportRecorded();
        }
        {
            auto s = makeV5Snap(); s.decorBlocked50B8 = {true, true, true, true, true};
            CHECK(!ctrl.beginRegistration(fakeTarget, s, 1000u, fb) && fb.find("0x50B8B193") != std::string::npos);
            checkPreflightReportRecorded();
        }
        {
            auto s = makeV5Snap(); s.decorUnregistered = {true, true, true, true, false};
            CHECK(!ctrl.beginRegistration(fakeTarget, s, 1000u, fb) && fb.find("0xEFBEAB71") != std::string::npos);
            checkPreflightReportRecorded();
        }
        {
            auto s = makeV5Snap(); s.decorRegistered = {true, true, true, true, true};
            CHECK(!ctrl.beginRegistration(fakeTarget, s, 1000u, fb) && fb.find("0x2819DF1C") != std::string::npos);
            checkPreflightReportRecorded();
        }
        {
            auto s = makeV5Snap(); s.transportFlag60 = true;
            CHECK(!ctrl.beginRegistration(fakeTarget, s, 1000u, fb) && fb.find("flag 60") != std::string::npos);
            checkPreflightReportRecorded();
        }
        {
            auto s = makeV5Snap(); s.entityItemBinding.probed = false;
            CHECK(!ctrl.beginRegistration(fakeTarget, s, 1000u, fb) && fb.find("_GET_INFO_FOR_ITEM_ON_ENTITY") != std::string::npos);
            checkPreflightReportRecorded();
        }
        {
            // Fresh street car with BindComp59=N/A MUST NOT fail on slot-0x59 preflight (reaches inventory lookup cleanly!)
            auto s = makeV5Snap(); s.structs.hasBindComp = false; s.structs.bindCompPtr = 0u;
            CHECK(!ctrl.beginRegistration(fakeTarget, s, 1000u, fb) &&
                  fb.find("vehicle_storage_personal container not found") != std::string::npos);
            checkPreflightReportRecorded();
        }
        {
            auto s = makeV5Snap(); g_m.failTag = true;
            CHECK(!ctrl.beginRegistration(fakeTarget, s, 1000u, fb) && fb.find("_DOES_VEHICLE_HAVE_ANY_TAG") != std::string::npos);
            checkPreflightReportRecorded();
            g_m.failTag = false;
        }
        {
            auto s = makeV5Snap(); s.activeCharHash = kuro::kCharHashLucia;
            CHECK(!ctrl.beginRegistration(fakeTarget, s, 1000u, fb) && fb.find("Jason only") != std::string::npos);
            checkPreflightReportRecorded();
        }
        // Missing INVENTORY::_SET_ITEM_FOR_ENTITY cap -> fail closed preflight with 0 mutations and recorded report
        {
            vise_host_api_v1 badCapHost = host;
            badCapHost.resolve_native_name = [](void*, vise_str_view_t name, uint64_t* out) -> vise_status_t {
                if (name.data && std::string_view(name.data, name.len) == "INVENTORY::_SET_ITEM_FOR_ENTITY") {
                    if (out) *out = 0xDEADBEEFull;  // hash mismatch -> cap false
                    return VISE_OK;
                }
                return VISE_ERR_NOT_FOUND;
            };
            kuro::VehicleRegController badCapCtrl(&badCapHost);
            auto s = makeV5Snap();
            CHECK(!badCapCtrl.beginRegistration(fakeTarget, s, 1000u, fb) &&
                  fb.find("INVENTORY::_SET_ITEM_FOR_ENTITY") != std::string::npos);
            CHECK(badCapCtrl.session().hasBeforeSnap && badCapCtrl.session().phase == kuro::VehicleRegPhase::Failed);
        }
        CHECK(g_m.mutationCalls == 0);
    }

    // 7. v5.1 registration report + Observer v3 nested-pairs annotation
    {
        kuro::VehicleRegSession s{};
        s.phase                 = kuro::VehicleRegPhase::Completed;
        s.playerPed             = {0xAAAAull, 0xBBBBull};
        s.playerInvId           = 0xC0000003u;
        s.persistentVehCount    = 14u;
        s.detailedActiveCount   = 5u;
        s.storedStateId         = 0x2814E858u;
        s.storedStateReused     = true;
        s.setDetailedStateOk    = true;
        s.transportFlag77WasSet = false;
        s.transportFlag77Ok     = true;
        s.setEntityOwnerOk      = true;
        s.committedByte44       = 0x01u;
        s.entityBindAttempted   = true;
        s.entityBindApplied     = true;
        s.entityBindVerified    = true;
        s.bindCompPtr           = 0x7FF12340000ull;
        s.bindReadbackInvId     = 0xC0000003u;
        s.bindReadbackRawLo     = 0x8000000000000000ull;
        s.bindReadbackRawHi     = 0xDEF55234904C3404ull;
        const std::string rep   = kuro::formatVehicleRegReport(s);
        CHECK(rep.find("DevMode, v5.1") != std::string::npos);
        CHECK(rep.find("playerInvId=0xC0000003") != std::string::npos);
        CHECK(rep.find("persistentVehCount=14 detailedActiveCount=5/50") != std::string::npos);
        CHECK(rep.find("storedStateId=0x2814E858(reused=1,setDetailed=1)") != std::string::npos);
        CHECK(rep.find("transport77=1(wasSet=0)") != std::string::npos);
        CHECK(rep.find("setEntityOwner=1") != std::string::npos);
        CHECK(rep.find("entityBind(INVENTORY::_SET_ITEM_FOR_ENTITY 0x9B10D2F10DC7C11E): attempted=1 applied=1 verified=1") != std::string::npos);
        CHECK(rep.find("committedByte44=0x01") != std::string::npos);

        kuro::PaynSprayCaptureReport pns{};
        kuro::PaynSprayEvent ev{};
        ev.kind = kuro::PaynSprayEventKind::TreeAddValidate;
        ev.callerRva = 0x02ED6A01u;
        pns.events.push_back(ev);
        CHECK(kuro::formatPaynSprayReport(pns).find("[eviction/move caller; nested pairs]") != std::string::npos);
    }
}

void testVehicleRegGamePnsAlt() {
    // 1. Split target identity ScriptVM tier (2/2 anchors around 0x03DE1F10 TLS load)
    {
        mm::PeIdentity goodPe{};
        goodPe.valid       = true;
        goodPe.machine     = 0x8664u;
        goodPe.coffStamp   = mm::kExpectedCoffStamp;
        goodPe.sizeOfImage = mm::kExpectedPeImageSize;

        const auto missVm = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u, 18u, 5u, 5u, 8u, 4u, 1u);
        CHECK(missVm.coreMatched && missVm.vehicleRegMatched && !missVm.scriptVmMatched);
        CHECK(missVm.scriptVmVa(mm::kRvaScriptCall) == 0u);
        const auto fullVm = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u, 18u, 5u, 5u, 8u, 4u, 2u);
        CHECK(fullVm.scriptVmMatched);
        CHECK(fullVm.scriptVmVa(mm::kRvaScriptCall) == 0x143DE1F10ull);
        CHECK(fullVm.scriptVmVa(mm::kRvaScriptCallSuffix) == 0x143DE1F2Eull);
    }

    // 2. Exact 14-qword Method_155 // func_3B079C argument layout (shared.cs:536188 + 0x143DE1F10 ABI)
    {
        const kuro::EntityHandle16 veh{0x1111222233334444ull, 0x5555666677778888ull};
        const auto args = kuro::buildGamePnsMethod155Args(0x7FF001234560ull, veh);
        CHECK(args[0]  == 0x7FF001234560ull);
        CHECK(args[1]  == veh.lo);
        CHECK(args[2]  == veh.hi);
        CHECK(args[3]  == 0ull && args[4] == 0ull && args[5] == 0ull);
        CHECK(args[6]  == 1ull);  // bGrabFromOtherScript = true
        CHECK(args[7]  == 0ull && args[8] == 0ull);  // p8=0 single-char generic store
        CHECK(args[9]  == 1ull);  // p9=1 official game HUD toast
        CHECK(args[10] == 0ull);  // p10=0 free / 0x82F1E033
        CHECK(args[11] == 0ull && args[12] == 0ull);
        CHECK(args[13] == 0x59F0B5B9ull);
    }

    // 3. Destination preflight (park-first for initial verification):
    //    no active car + <15 -> ALLOW; no active car + 15/15 -> REFUSE;
    //    active car (even with Jason garage) -> REFUSE park-first; same-instId idempotent -> ALLOW
    {
        kuro::VehicleInfoSnapshot snap{};
        kuro::PersonalVehicleSlotState tree{};
        tree.inventoryLoaded = true;
        tree.personalFound   = true;
        tree.personalGuidLo  = 1ull;
        tree.personalGuidHi  = 2ull;

        bool hadActive = false, hasGarage = false;
        uint32_t oldInst = 0u;
        std::string reason;
        CHECK(kuro::checkGamePnsDestinationPreflight(snap, tree, kuro::kCharHashJason, 0u,
                                                     hadActive, oldInst, hasGarage, reason));
        CHECK(!hadActive && !hasGarage);

        kuro::PersonalVehicleSlotEntry suv{};
        suv.slotHash        = kuro::kSlotIdVehicle3;
        suv.found           = true;
        suv.hasVehMeta      = true;
        suv.vehMetaWords[2] = kuro::kCharHashJason;
        suv.vehMetaWords[3] = 0xD7D1FB9Eu;
        tree.slots.push_back(suv);

        // Idempotent re-register of same active personal car is still allowed.
        CHECK(kuro::checkGamePnsDestinationPreflight(snap, tree, kuro::kCharHashJason, 0xD7D1FB9Eu,
                                                     hadActive, oldInst, hasGarage, reason));
        CHECK(!hadActive);

        // Different car while Jason's SUV is out -> refused park-first (even with garage present).
        CHECK(!kuro::checkGamePnsDestinationPreflight(snap, tree, kuro::kCharHashJason, 0x12345678u,
                                                      hadActive, oldInst, hasGarage, reason));
        CHECK(hadActive && oldInst == 0xD7D1FB9Eu && !hasGarage);
        CHECK(reason.find("Park your current personal car") != std::string::npos);

        kuro::InventorySnapshotNode propRoot{};
        propRoot.depth    = 1u;
        propRoot.itemHash = kuro::kItemPropertyStorageJason;
        kuro::InventorySnapshotNode garageNode{};
        garageNode.depth    = 3u;
        garageNode.slotHash = kuro::kSlotGaragePrimary;
        garageNode.itemHash = kuro::kItemPropertyGarageContainer;
        snap.propertyGarageNodes.push_back(propRoot);
        snap.propertyGarageNodes.push_back(garageNode);
        CHECK(!kuro::checkGamePnsDestinationPreflight(snap, tree, kuro::kCharHashJason, 0x12345678u,
                                                      hadActive, oldInst, hasGarage, reason));
        CHECK(hadActive && hasGarage);
        CHECK(reason.find("Park your current personal car") != std::string::npos);

        // With empty personal slot and 15/15 cars in garages -> refused at cap.
        tree.slots.clear();
        for (int i = 0; i < 15; ++i) {
            kuro::InventorySnapshotNode car{};
            car.depth            = 4u;
            car.slotHash         = kuro::kSlotGarageVehicleList;
            car.itemHash         = 0x20000000u + static_cast<uint32_t>(i);
            car.hasVehMeta       = true;
            car.vehMetaWords[3u] = 0xA0000001u + static_cast<uint32_t>(i);
            snap.propertyGarageNodes.push_back(car);
        }
        CHECK(!kuro::checkGamePnsDestinationPreflight(snap, tree, kuro::kCharHashJason, 0x12345678u,
                                                      hadActive, oldInst, hasGarage, reason));
        CHECK(reason.find("15/15") != std::string::npos);
    }

    // 4. Observed-state completion evaluator (never completes on VM return alone; requires instId + slot + bind match)
    {
        kuro::PersonalVehicleSlotState tree{};
        tree.inventoryLoaded = true;
        tree.personalFound   = true;
        kuro::PersonalVehicleSlotEntry sl{};
        sl.slotHash        = kuro::kSlotIdVehicle2;
        sl.found           = true;
        sl.itemHash        = 0x207709B7u;
        sl.guidLo          = 0x8000000000000000ull;
        sl.guidHi          = 0xDEF55234904C3404ull;
        sl.hasVehMeta      = true;
        sl.vehMetaWords[2] = kuro::kCharHashJason;
        sl.vehMetaWords[3] = 0x55456CD8u;
        sl.vehMetaWords[6] = 0x2814E858u;
        tree.slots.push_back(sl);

        uint32_t sHash = 0u, iHash = 0u, stId = 0u;
        uint64_t gLo = 0u, gHi = 0u;
        CHECK(!kuro::evaluateGamePnsCompletion(tree, kuro::kCharHashJason, 0xC0000003u, 0x55456CD8u,
                                               false, 0u, 0ull, 0ull, sHash, iHash, stId, gLo, gHi));
        CHECK(!kuro::evaluateGamePnsCompletion(tree, kuro::kCharHashJason, 0xC0000003u, 0x55456CD8u,
                                               true, 0xC0000003u, sl.guidLo, 999ull, sHash, iHash, stId, gLo, gHi));
        CHECK(kuro::evaluateGamePnsCompletion(tree, kuro::kCharHashJason, 0xC0000003u, 0x55456CD8u,
                                              true, 0xC0000003u, sl.guidLo, sl.guidHi, sHash, iHash, stId, gLo, gHi));
        CHECK(sHash == kuro::kSlotIdVehicle2 && iHash == 0x207709B7u && stId == 0x2814E858u);

        // Blocker 1 regression: half-zero GUIDs ({0, hi} or {lo, 0}) MUST be rejected even if bind readback matches!
        tree.slots[0].guidLo = 0ull;
        tree.slots[0].guidHi = 0xDEF55234904C3404ull;
        CHECK(!kuro::evaluateGamePnsCompletion(tree, kuro::kCharHashJason, 0xC0000003u, 0x55456CD8u,
                                               true, 0xC0000003u, 0ull, 0xDEF55234904C3404ull, sHash, iHash, stId, gLo, gHi));
        tree.slots[0].guidLo = 0x8000000000000000ull;
        tree.slots[0].guidHi = 0ull;
        CHECK(!kuro::evaluateGamePnsCompletion(tree, kuro::kCharHashJason, 0xC0000003u, 0x55456CD8u,
                                               true, 0xC0000003u, 0x8000000000000000ull, 0ull, sHash, iHash, stId, gLo, gHi));
    }

    // 5. Full fake-host + fake-VM controller tests (preflight gates, tracker strip, VM args, fault latch, separation)
    {
        struct PnsHostMock {
            bool     saveInProgress     = false;
            bool     failSaveNative     = false;
            uint32_t threadId           = 0x00001234u;
            uint32_t scriptHash         = 0x5B5EEFFEu;
            uint32_t trackerMod         = 0x11223344u;
            bool     failTrackerRemove  = false;
            int      trackerRemoveCalls = 0;
            int      hotwireClearCalls  = 0;
            uint32_t liveChar           = kuro::kCharHashJason;
        };
        static PnsHostMock g_pm{};
        g_pm = {};

        vise_host_api_v1 host{};
        host.size      = sizeof(host);
        host.abi_major = VISE_ABI_MAJOR;
        host.abi_minor = VISE_ABI_MINOR;
        host.query_capability = [](void*, vise_str_view_t cap, int32_t* out) -> vise_status_t {
            *out = (std::string_view(cap.data ? cap.data : "", cap.len) == "natives") ? 1 : 0;
            return VISE_OK;
        };
        host.resolve_native_name = [](void*, vise_str_view_t, uint64_t*) -> vise_status_t {
            return VISE_ERR_NOT_FOUND;
        };
        host.invoke_native = [](void*, uint64_t hash, vise_native_ctx_v1* ctx) -> vise_status_t {
            ctx->return_count = 1u;
            ctx->returns[0]   = 0ull;
            if (hash == kuro::kNatMiscIsSaveInProgress) {
                if (g_pm.failSaveNative) return VISE_ERR_INTERNAL;
                ctx->returns[0] = g_pm.saveInProgress ? 1ull : 0ull;
                return VISE_OK;
            }
            if (hash == kuro::kNatScriptGetIdOfThisThread) {
                ctx->returns[0] = g_pm.threadId;
                return VISE_OK;
            }
            if (hash == kuro::kNatScriptGetHashOfThisScript) {
                ctx->returns[0] = g_pm.scriptHash;
                return VISE_OK;
            }
            if (hash == kuro::kNatScriptGetIdOfThisThread) {
                ctx->returns[0] = 0x00001234ull;
                return VISE_OK;
            }
            if (hash == kuro::kNatScriptGetHashOfThisScript) {
                ctx->returns[0] = 0x5B5EEFFEull;
                return VISE_OK;
            }
            if (hash == kuro::kNatVehGetCurrentModInSlot) {
                ctx->returns[0] = g_pm.trackerMod;
                return VISE_OK;
            }
            if (hash == kuro::kNatVehRemoveModItem) {
                ++g_pm.trackerRemoveCalls;
                if (!g_pm.failTrackerRemove) g_pm.trackerMod = 0u;
                return VISE_OK;
            }
            if (hash == kuro::kNatVehSetNeedsHotwired) {
                ++g_pm.hotwireClearCalls;
                return VISE_OK;
            }
            if (hash == kuro::kNatPlayerGetCharHash) {
                ctx->returns[0] = g_pm.liveChar;
                return VISE_OK;
            }
            return VISE_OK;
        };

        class FakeVm final : public kuro::IScriptVmInvoker {
        public:
            kuro::ScriptVmProbeResult nextProbe{};
            kuro::ScriptVmInvokeResult nextInvoke{};
            int probeCalls = 0;
            int invokeCalls = 0;
            std::array<uint64_t, 14u> lastArgs{};

            FakeVm() {
                nextProbe.failStage          = kuro::ScriptVmProbeStage::Ready;
                nextProbe.tlsOk              = true;
                nextProbe.tlsIdxReadOk       = true;
                nextProbe.tlsSlotUsed        = 16u;
                nextProbe.validCtxMatches    = 1u;
                nextProbe.slotsScanned       = 128u;
                nextProbe.ctxAddr               = 0x7FF00010000ull;
                nextProbe.ctxStateBefore        = 1u;
                nextProbe.frameHeadroomOk       = true;
                nextProbe.argStackOk            = true;
                nextProbe.ownerThreadId         = 0x00001234u;
                nextProbe.ownerScriptHash       = 0x5B5EEFFEu;
                nextProbe.expectedThreadId      = 0x00001234u;
                nextProbe.expectedScriptHash    = 0x5B5EEFFEu;
                nextProbe.threadIdentityMatched = true;
                nextProbe.rootProgram           = 0x7FF00020000ull;
                nextProbe.storyModesProgram  = 0x7FF00030000ull;
                nextProbe.codeSize           = 0x0044C5CFu;
                nextProbe.bytecodeMatched    = true;
                nextProbe.managerTypeMatched = true;
                nextProbe.managerTypePtr     = 0x7FF00040000ull;
                nextProbe.heapScanComplete   = true;
                nextProbe.heapScanBytes      = 0x00400000ull;
                nextProbe.managerMatchCount  = 1u;
                nextProbe.managerObjPtr      = 0x7FF00050000ull;
                nextProbe.managerActiveChar  = kuro::kCharHashJason;
                nextProbe.inFlightCount      = 0;
                nextProbe.detail             = "fake ready";

                nextInvoke.entered     = true;
                nextInvoke.faulted     = false;
                nextInvoke.stateBefore = 1u;
                nextInvoke.stateAfter  = 2u;
                nextInvoke.detail      = "fake ok";
            }

            kuro::ScriptVmProbeResult probeManager(const mm::TargetImageMatch&,
                                                   uint32_t,
                                                   uint32_t expectedThreadId,
                                                   uint32_t expectedScriptHash) noexcept override {
                ++probeCalls;
                auto res = nextProbe;
                res.expectedThreadId      = expectedThreadId;
                res.expectedScriptHash    = expectedScriptHash;
                res.threadIdentityMatched = (expectedThreadId != 0u && res.ownerThreadId == expectedThreadId &&
                                             expectedScriptHash != 0u && res.ownerScriptHash == expectedScriptHash);
                return res;
            }
            kuro::ScriptVmInvokeResult invokeMethod155(const mm::TargetImageMatch&,
                                                       const kuro::ScriptVmProbeResult&,
                                                       const std::array<uint64_t, 14u>& args) noexcept override {
                ++invokeCalls;
                lastArgs = args;
                return nextInvoke;
            }
        };

        FakeVm fakeVm;
        kuro::GamePnsRegController ctrl(&host, &fakeVm);

        mm::TargetImageMatch tgt{};
        tgt.coreMatched = tgt.matched = tgt.unlockMatched = tgt.vehicleDiagMatched = tgt.vehicleRegMatched = tgt.scriptVmMatched = true;
        tgt.imageBase   = 0x140000000ull;
        tgt.sizeOfImage = mm::kExpectedPeImageSize;

        kuro::PersonalVehicleSlotState inv{};
        inv.inventoryLoaded = true;
        inv.personalFound   = true;
        inv.personalGuidLo  = 1ull;
        inv.personalGuidHi  = 2ull;

        auto makeSnap = [&]() {
            kuro::VehicleInfoSnapshot s{};
            s.inventoryLoaded          = true;
            s.playerPed                = {0xAAAAull, 0xBBBBull};
            s.hasPlayerInvId           = true;
            s.playerInvId              = 0xC0000003u;
            s.currentVeh               = {0x1111ull, 0x2222ull};
            s.hasModelHash             = true;
            s.modelHash                = 0xD955DFF62D34D472ull;
            s.hasVehClass              = true;
            s.vehClass                 = 6;
            s.hasDriveable             = true;
            s.driveable                = true;
            s.hasIsBigVehicle          = true;
            s.isBigVehicle             = false;
            s.decorIneligible          = {true, true, false, false, false};
            s.decorForceTracker        = {true, true, false, false, false};
            s.decorBlocked50B8         = {true, true, false, false, false};
            s.decorUnregistered        = {true, true, false, false, false};
            s.decorRegistered          = {true, true, false, false, false};
            s.hasTransportFlag60       = true;
            s.transportFlag60          = false;
            s.entityItemBinding.probed = true;
            s.decorInstanceId          = {true, true, false, false, 0};
            s.hasTrackerModItem        = true;
            s.trackerModItem           = 0x11223344u;
            s.hasActiveCharHash        = true;
            s.activeCharHash           = kuro::kCharHashJason;
            s.hasStoredRegistry        = true;
            return s;
        };

        std::string fb;
        CHECK(!ctrl.beginRegistration(tgt, makeSnap(), &inv, false, true, 1000u, fb));
        CHECK(fb.find("Register High-End Car") != std::string::npos && fakeVm.invokeCalls == 0 && ctrl.session().hasBeforeSnap);

        g_pm.saveInProgress = true;
        CHECK(!ctrl.beginRegistration(tgt, makeSnap(), &inv, false, false, 1000u, fb));
        CHECK(fb.find("save is currently in progress") != std::string::npos && fakeVm.invokeCalls == 0);
        g_pm.saveInProgress = false;

        // Street registration must refuse a stale slot before any tracker or VM work.
        auto staleSnap = makeSnap();
        staleSnap.hasStoredRegistry = true;
        staleSnap.storedRegistryCount = 1u;
        staleSnap.storedEntries.resize(1u);
        staleSnap.storedEntries.front().hasRawBytes = true;
        staleSnap.storedEntries.front().stateId = 0x88888888u;
        auto staleInv = inv;
        auto& staleSlot = staleInv.slots.emplace_back();
        staleSlot.slotHash = kuro::kSlotIdVehicle0;
        staleSlot.found = staleSlot.hasVehMeta = true;
        staleSlot.itemHash = 0x11223344u;
        staleSlot.guidLo = 12u;
        staleSlot.guidHi = 34u;
        staleSlot.vehMetaWords[2] = kuro::kCharHashJason;
        staleSlot.vehMetaWords[3] = 0x44445555u;
        staleSlot.vehMetaWords[6] = 0x12345678u;
        CHECK(!ctrl.beginRegistration(tgt, staleSnap, &staleInv, false, false, 1000u, fb));
        CHECK(kuro::shortRegRefusalToast(fb, true) == "Stale slot? Use clean save");
        CHECK(g_pm.trackerRemoveCalls == 0 && fakeVm.probeCalls == 0 && fakeVm.invokeCalls == 0);
        CHECK(!kuro::shouldWriteGamePnsRegReport(false, ctrl.session().hasBeforeSnap));
        CHECK(kuro::shouldWriteGamePnsRegReport(true, ctrl.session().hasBeforeSnap));
        {
            const auto dir = std::filesystem::temp_directory_path();
            std::string name;
            CHECK(!kuro::writeGamePnsRegFile(dir, false, ctrl.session(), name));
            CHECK(name.empty());
            CHECK(kuro::writeGamePnsRegFile(dir, true, ctrl.session(), name));
            CHECK(name.rfind("KuroVehicleReg_GamePns_", 0u) == 0u);
            CHECK(std::filesystem::remove(dir / name));
        }

        fakeVm.nextProbe.inFlightCount = 1;
        CHECK(!ctrl.beginRegistration(tgt, makeSnap(), &inv, false, false, 1000u, fb));
        CHECK(fb.find("script VM preflight") != std::string::npos && g_pm.trackerRemoveCalls == 0 && fakeVm.invokeCalls == 0);
        fakeVm.nextProbe.inFlightCount = 0;

        // Async tracker removal (PR #29): if tracker stays present synchronously, controller enters StrippingTracker,
        // waits without invoking Method_155, then invokes Method_155 automatically once the tracker clears on a later tick!
        g_pm.failTrackerRemove = true;
        CHECK(ctrl.beginRegistration(tgt, makeSnap(), &inv, false, false, 1000u, fb));
        CHECK(ctrl.isBusy() && ctrl.session().phase == kuro::GamePnsRegPhase::StrippingTracker && fakeVm.invokeCalls == 0);
        bool doneStrip = true;
        // Still present at +200ms -> stays in StrippingTracker, zero VM calls
        CHECK(!ctrl.tickFollowUp(tgt, 1200u, false, doneStrip, fb));
        CHECK(ctrl.session().phase == kuro::GamePnsRegPhase::StrippingTracker && fakeVm.invokeCalls == 0);
        // Never clears by timeout (1000 + 2500ms) -> aborts cleanly BEFORE VM call!
        CHECK(ctrl.tickFollowUp(tgt, 3600u, false, doneStrip, fb) && !doneStrip && !ctrl.isBusy());
        CHECK(fb.find("aborted before VM call") != std::string::npos && fakeVm.invokeCalls == 0);

        // Async tracker clears on next poll (+150ms) -> transitions seamlessly to Method_155 + Polling in ONE press!
        g_pm.trackerMod = 0x11223344u;
        CHECK(ctrl.beginRegistration(tgt, makeSnap(), &inv, false, false, 1500u, fb));
        CHECK(ctrl.session().phase == kuro::GamePnsRegPhase::StrippingTracker && fakeVm.invokeCalls == 0);
        g_pm.trackerMod = 0u;  // simulates async inventory removal landing on next tick
        CHECK(!ctrl.tickFollowUp(tgt, 1650u, false, doneStrip, fb));
        CHECK(ctrl.session().phase == kuro::GamePnsRegPhase::Polling && fakeVm.invokeCalls == 1);
        ctrl.cancel("reset after async tracker test");

        g_pm.failTrackerRemove = false;
        g_pm.trackerMod = 0x11223344u;

        CHECK(ctrl.beginRegistration(tgt, makeSnap(), &inv, false, false, 2000u, fb));
        CHECK(ctrl.isBusy() && fakeVm.invokeCalls == 2 && g_pm.trackerMod == 0u);
        CHECK(fakeVm.lastArgs[0] == 0x7FF00050000ull && fakeVm.lastArgs[1] == 0x1111ull &&
              fakeVm.lastArgs[2] == 0x2222ull && fakeVm.lastArgs[13] == 0x59F0B5B9ull);

        const std::string rep = kuro::formatGamePnsRegReport(ctrl.session());
        CHECK(rep.find("path=GamePns_Method155") != std::string::npos);
        CHECK(rep.find("vmProbe: stage=ready recheck=1 tlsOk=1(slot=16 validCtx=1 scanned=128") != std::string::npos);
        CHECK(rep.find("vmProbeRaw: tlsBlock=") != std::string::npos);
        CHECK(rep.find("tid=0x00001234[exp=0x00001234]") != std::string::npos);
        CHECK(rep.find("scriptHash=0x5B5EEFFE[exp=0x5B5EEFFE] idMatch=1") != std::string::npos);
        CHECK(rep.find("vmCall(0x03DE1F10 -> 0x0E8E47D1:0x3B079C): attempted=1 entered=1 faulted=0 state=1->2") != std::string::npos);
        CHECK(rep.find("[13]=0x59F0B5B9") != std::string::npos);

        bool doneOk = true;
        CHECK(ctrl.tickFollowUp(tgt, 2300u, true, doneOk, fb) && !doneOk && !ctrl.isBusy());
        CHECK(fb.find("Story Lock") != std::string::npos && fb.find("reload backup save") != std::string::npos);

        // Blocker 4 regression: mid-flight character change after Method_155 MUST warn to reload backup save!
        g_pm.trackerMod = 0x11223344u;
        CHECK(ctrl.beginRegistration(tgt, makeSnap(), &inv, false, false, 2500u, fb) && ctrl.isBusy());
        g_pm.liveChar = kuro::kCharHashLucia;
        CHECK(ctrl.tickFollowUp(tgt, 2800u, false, doneOk, fb) && !doneOk && !ctrl.isBusy());
        CHECK(fb.find("Method_155 already invoked; reload backup save") != std::string::npos);
        g_pm.liveChar = kuro::kCharHashJason;

        // Blocker 2 regression: missing thread identity native fails closed BEFORE any tracker removal or VM call
        g_pm.trackerMod         = 0x11223344u;
        const int remBeforeTid  = g_pm.trackerRemoveCalls;
        const int invBeforeTid  = fakeVm.invokeCalls;
        g_pm.threadId           = 0u;
        CHECK(!ctrl.beginRegistration(tgt, makeSnap(), &inv, false, false, 2900u, fb));
        CHECK(fb.find("thread identity") != std::string::npos &&
              g_pm.trackerRemoveCalls == remBeforeTid && fakeVm.invokeCalls == invBeforeTid);
        g_pm.threadId           = 0x00001234u;

        fakeVm.nextInvoke.stateAfter = 1u;
        fakeVm.nextInvoke.detail     = "state != 2";
        CHECK(!ctrl.beginRegistration(tgt, makeSnap(), &inv, false, false, 3000u, fb));
        CHECK(ctrl.isVmFaultLatched() && fb.find("do NOT save") != std::string::npos);
        const int callsBeforeLatch = fakeVm.invokeCalls;
        CHECK(!ctrl.beginRegistration(tgt, makeSnap(), &inv, false, false, 4000u, fb));
        CHECK(fb.find("latched OFF") != std::string::npos && fakeVm.invokeCalls == callsBeforeLatch);
    }
}

void testPr28BindingClassifierVmGuardsAndToastFix() {
    // 1. Four-state EntityItemBindingDiag classifier matrix (all 7 combinations)
    {
        kuro::EntityItemBindingDiag b{};
        CHECK(b.state() == kuro::EntityItemBindState::Unavailable && !b.bound() && !b.isSentinelUnbound());
        CHECK(std::string(kuro::entityItemBindStateLabel(b)) == "UNAVAILABLE");

        // All-zero unbound
        b.probed = true;
        CHECK(b.state() == kuro::EntityItemBindState::Unbound && !b.bound() && !b.isSentinelUnbound());
        CHECK(std::string(kuro::entityItemBindStateLabel(b)) == "UNBOUND");

        // Engine unbound sentinel {0xFFFFFFFF, 0, 0}
        b.invId = 0xFFFFFFFFu;
        CHECK(b.state() == kuro::EntityItemBindState::Unbound && !b.bound() && b.isSentinelUnbound());
        CHECK(std::string(kuro::entityItemBindStateLabel(b)) == "UNBOUND (sentinel)");

        // Valid bound (invId != 0 && != 0xFFFFFFFF && BOTH GUID halves nonzero)
        b.invId  = 0xC0000003u;
        b.guidLo = 0x0000000080000000ull;
        b.guidHi = 0x9C738CEFEBC7E966ull;
        CHECK(b.state() == kuro::EntityItemBindState::Bound && b.bound() && !b.isSentinelUnbound());
        CHECK(std::string(kuro::entityItemBindStateLabel(b)) == "BOUND");

        // Malformed: valid invId + zero guidLo
        b.guidLo = 0ull;
        CHECK(b.state() == kuro::EntityItemBindState::Malformed && !b.bound());
        CHECK(std::string(kuro::entityItemBindStateLabel(b)) == "MALFORMED");

        // Malformed: valid invId + zero guidHi
        b.guidLo = 0x0000000080000000ull;
        b.guidHi = 0ull;
        CHECK(b.state() == kuro::EntityItemBindState::Malformed && !b.bound());

        // Malformed: invId == 0 with nonzero GUID
        b.invId  = 0u;
        b.guidHi = 0x1234ull;
        CHECK(b.state() == kuro::EntityItemBindState::Malformed && !b.bound());

        // Malformed: sentinel invId == 0xFFFFFFFF with nonzero GUID
        b.invId = 0xFFFFFFFFu;
        CHECK(b.state() == kuro::EntityItemBindState::Malformed && !b.bound());

        // Dump v5 formatting prints UNBOUND (sentinel) and MALFORMED explicitly
        kuro::VehicleInfoSnapshot snapSent{};
        snapSent.targetVeh                = {1ull, 2ull};
        snapSent.entityItemBinding.probed = true;
        snapSent.entityItemBinding.invId  = 0xFFFFFFFFu;
        const std::string sentDump = kuro::formatVehicleInfoReport(snapSent);
        CHECK(sentDump.find("UNBOUND (sentinel) invId=0xFFFFFFFF") != std::string::npos);

        kuro::VehicleInfoSnapshot snapMal = snapSent;
        snapMal.entityItemBinding.guidHi  = 0xBEEFull;
        const std::string malDump = kuro::formatVehicleInfoReport(snapMal);
        CHECK(malDump.find("MALFORMED invId=0xFFFFFFFF") != std::string::npos);
    }

    // 2. Controller enforcement: sentinel passes binding gate; malformed & playerInvId=0xFFFFFFFF refuse zero-mutation;
    //    partial-mutation warning fires if same-tick recheck fails after tracker strip
    {
        struct BindMock {
            uint32_t trackerMod = 0x3A402C7Eu;
            int trackerRemoveCalls = 0;
        };
        static BindMock g_bm{};
        g_bm = {};

        vise_host_api_v1 host{};
        host.size      = sizeof(host);
        host.abi_major = VISE_ABI_MAJOR;
        host.abi_minor = VISE_ABI_MINOR;
        host.query_capability = [](void*, vise_str_view_t cap, int32_t* out) -> vise_status_t {
            *out = (std::string_view(cap.data ? cap.data : "", cap.len) == "natives") ? 1 : 0;
            return VISE_OK;
        };
        host.resolve_native_name = [](void*, vise_str_view_t, uint64_t*) -> vise_status_t {
            return VISE_ERR_NOT_FOUND;
        };
        host.invoke_native = [](void*, uint64_t hash, vise_native_ctx_v1* ctx) -> vise_status_t {
            ctx->return_count = 1u;
            ctx->returns[0]   = 0ull;
            if (hash == kuro::kNatScriptGetIdOfThisThread) {
                ctx->returns[0] = 0x00001234ull;
                return VISE_OK;
            }
            if (hash == kuro::kNatScriptGetHashOfThisScript) {
                ctx->returns[0] = 0x5B5EEFFEull;
                return VISE_OK;
            }
            if (hash == kuro::kNatVehGetCurrentModInSlot) {
                ctx->returns[0] = g_bm.trackerMod;
                return VISE_OK;
            }
            if (hash == kuro::kNatVehRemoveModItem) {
                ++g_bm.trackerRemoveCalls;
                g_bm.trackerMod = 0u;
                return VISE_OK;
            }
            if (hash == kuro::kNatPlayerGetCharHash) {
                ctx->returns[0] = kuro::kCharHashJason;
                return VISE_OK;
            }
            return VISE_OK;
        };

        class SequenceVm final : public kuro::IScriptVmInvoker {
        public:
            kuro::ScriptVmProbeResult firstProbe{};
            kuro::ScriptVmProbeResult secondProbe{};
            bool useSecond = false;
            int probeCalls = 0;
            int invokeCalls = 0;

            SequenceVm() {
                firstProbe.failStage          = kuro::ScriptVmProbeStage::Ready;
                firstProbe.tlsOk              = true;
                firstProbe.validCtxMatches    = 1u;
                firstProbe.ctxAddr               = 0x7FF00010000ull;
                firstProbe.ctxStateBefore        = 1u;
                firstProbe.frameHeadroomOk       = true;
                firstProbe.argStackOk            = true;
                firstProbe.ownerThreadId         = 0x00001234u;
                firstProbe.ownerScriptHash       = 0x5B5EEFFEu;
                firstProbe.expectedThreadId      = 0x00001234u;
                firstProbe.expectedScriptHash    = 0x5B5EEFFEu;
                firstProbe.threadIdentityMatched = true;
                firstProbe.storyModesProgram     = 0x7FF00030000ull;
                firstProbe.bytecodeMatched    = true;
                firstProbe.managerTypeMatched = true;
                firstProbe.heapScanComplete   = true;
                firstProbe.managerMatchCount  = 1u;
                firstProbe.managerObjPtr      = 0x7FF00050000ull;
                firstProbe.managerActiveChar  = kuro::kCharHashJason;
                firstProbe.inFlightCount      = 0;
                firstProbe.detail             = "ok";
                secondProbe = firstProbe;
            }

            kuro::ScriptVmProbeResult probeManager(const mm::TargetImageMatch&,
                                                   uint32_t,
                                                   uint32_t,
                                                   uint32_t) noexcept override {
                ++probeCalls;
                return (useSecond && probeCalls % 2 == 0) ? secondProbe : firstProbe;
            }
            kuro::ScriptVmInvokeResult invokeMethod155(const mm::TargetImageMatch&,
                                                       const kuro::ScriptVmProbeResult&,
                                                       const std::array<uint64_t, 14u>&) noexcept override {
                ++invokeCalls;
                kuro::ScriptVmInvokeResult r{};
                r.entered = true; r.stateBefore = 1u; r.stateAfter = 2u; r.detail = "ok";
                return r;
            }
        };

        SequenceVm vm;
        kuro::GamePnsRegController pns(&host, &vm);
        kuro::VehicleRegController v51(&host);

        mm::TargetImageMatch tgt{};
        tgt.coreMatched = tgt.matched = tgt.unlockMatched = tgt.vehicleDiagMatched = tgt.vehicleRegMatched = tgt.scriptVmMatched = true;
        tgt.imageBase   = 0x140000000ull;
        tgt.sizeOfImage = mm::kExpectedPeImageSize;
        v51.ensureProbed();

        kuro::PersonalVehicleSlotState inv{};
        inv.inventoryLoaded = true;
        inv.personalFound   = true;
        inv.personalGuidLo  = 1ull;
        inv.personalGuidHi  = 2ull;

        auto makeBaseSnap = [&]() {
            kuro::VehicleInfoSnapshot s{};
            s.inventoryLoaded          = true;
            s.playerPed                = {0xAAAAull, 0xBBBBull};
            s.hasPlayerInvId           = true;
            s.playerInvId              = 0xC0000003u;
            s.currentVeh               = {0x1111ull, 0x2222ull};
            s.hasModelHash             = true;
            s.modelHash                = 0x4BAA0F622BBAB2ADull;
            s.hasVehClass              = true;
            s.vehClass                 = 2;
            s.hasDriveable             = true;
            s.driveable                = true;
            s.hasIsBigVehicle          = true;
            s.isBigVehicle             = false;
            s.decorIneligible          = {true, true, false, false, false};
            s.decorForceTracker        = {true, true, false, false, false};
            s.decorBlocked50B8         = {true, true, false, false, false};
            s.decorUnregistered        = {true, true, false, false, false};
            s.decorRegistered          = {true, true, false, false, false};
            s.hasTransportFlag60       = true;
            s.transportFlag60          = false;
            s.entityItemBinding.probed = true;
            s.decorInstanceId          = {true, true, false, false, 0};
            s.hasTrackerModItem        = true;
            s.trackerModItem           = 0x3A402C7Eu;
            s.hasActiveCharHash        = true;
            s.activeCharHash           = kuro::kCharHashJason;
            s.hasStoredRegistry        = true;
            return s;
        };

        std::string fb;

        // playerInvId == 0xFFFFFFFF refused fail-closed on BOTH Native v5.1 and Game PnS
        auto badInvSnap = makeBaseSnap();
        badInvSnap.playerInvId = 0xFFFFFFFFu;
        CHECK(!v51.beginRegistration(tgt, badInvSnap, 100u, fb));
        CHECK(fb.find("player inventory ID") != std::string::npos && g_bm.trackerRemoveCalls == 0);
        CHECK(!pns.beginRegistration(tgt, badInvSnap, &inv, false, false, 100u, fb));
        CHECK(fb.find("player inventory ID") != std::string::npos && g_bm.trackerRemoveCalls == 0 && vm.invokeCalls == 0);

        // Malformed binding tuple refused fail-closed with ZERO mutations on BOTH controllers
        auto malSnap = makeBaseSnap();
        malSnap.entityItemBinding.invId  = 0xC0000003u;
        malSnap.entityItemBinding.guidLo = 0ull;
        malSnap.entityItemBinding.guidHi = 0x12345678ull;
        CHECK(!v51.beginRegistration(tgt, malSnap, 200u, fb));
        CHECK(fb.find("malformed entity item binding") != std::string::npos && g_bm.trackerRemoveCalls == 0);
        CHECK(!pns.beginRegistration(tgt, malSnap, &inv, false, false, 200u, fb));
        CHECK(fb.find("malformed entity item binding") != std::string::npos && g_bm.trackerRemoveCalls == 0 && vm.invokeCalls == 0);

        // Engine unbound sentinel {0xFFFFFFFF, 0, 0} PASSES binding gate on BOTH Native v5.1 and Game PnS!
        auto sentSnap = makeBaseSnap();
        sentSnap.entityItemBinding.invId  = 0xFFFFFFFFu;
        sentSnap.entityItemBinding.guidLo = 0ull;
        sentSnap.entityItemBinding.guidHi = 0ull;
        CHECK(!v51.beginRegistration(tgt, sentSnap, 250u, fb));
        CHECK(fb.find("vehicle_storage_personal container not found") != std::string::npos &&
              fb.find("already bound") == std::string::npos && g_bm.trackerRemoveCalls == 0);
        CHECK(pns.beginRegistration(tgt, sentSnap, &inv, false, false, 300u, fb));
        CHECK(pns.isBusy() && vm.invokeCalls == 1 && g_bm.trackerRemoveCalls == 1);
        pns.cancel("test reset");

        // Same-tick re-check failure after tracker removal emits explicit partial-mutation WARNING
        g_bm.trackerMod         = 0x3A402C7Eu;
        g_bm.trackerRemoveCalls = 0;
        vm.probeCalls           = 0;
        vm.useSecond            = true;
        vm.secondProbe.frameHeadroomOk = false;
        vm.secondProbe.failStage       = kuro::ScriptVmProbeStage::FrameHeadroomInsufficient;
        vm.secondProbe.detail          = "frame headroom low";
        CHECK(!pns.beginRegistration(tgt, sentSnap, &inv, false, false, 400u, fb));
        CHECK(g_bm.trackerRemoveCalls == 1 && vm.invokeCalls == 1);
        CHECK(fb.find("WARNING: tracker/decor/hotwire already mutated") != std::string::npos);
        CHECK(pns.session().vmProbe.isRecheck);

        // ScriptVmProbeResult::readyForCall rejects every new safety guard individually
        kuro::ScriptVmProbeResult p = vm.firstProbe;
        CHECK(p.readyForCall(kuro::kCharHashJason));
        p.validCtxMatches = 2u; CHECK(!p.readyForCall(kuro::kCharHashJason)); p.validCtxMatches = 1u;
        p.threadIdentityMatched = false; CHECK(!p.readyForCall(kuro::kCharHashJason)); p.threadIdentityMatched = true;
        p.ownerThreadId = 0x9999u; CHECK(!p.readyForCall(kuro::kCharHashJason)); p.ownerThreadId = 0x00001234u;
        p.ownerScriptHash = 0x1111u; CHECK(!p.readyForCall(kuro::kCharHashJason)); p.ownerScriptHash = 0x5B5EEFFEu;
        p.frameHeadroomOk = false; CHECK(!p.readyForCall(kuro::kCharHashJason)); p.frameHeadroomOk = true;
        p.argStackOk = false; CHECK(!p.readyForCall(kuro::kCharHashJason)); p.argStackOk = true;
        p.heapScanComplete = false; CHECK(!p.readyForCall(kuro::kCharHashJason)); p.heapScanComplete = true;
        CHECK(p.readyForCall(kuro::kCharHashJason));

        // Blocker 3 regression: inner-loop VirtualQuery failure after 1 candidate MUST set complete=false!
        {
            alignas(8) uint8_t fakeHeap[1024]{};
            alignas(8) uint8_t fakeF18[0x20]{};
            alignas(8) uint8_t fakeF20[0x20]{};
            const uintptr_t fakeTypePtr = 0x00007FF012345600ull;
            const uintptr_t heapBase    = reinterpret_cast<uintptr_t>(fakeHeap);
            const uintptr_t objAddr     = heapBase + 16u;
            const uintptr_t f18Addr     = reinterpret_cast<uintptr_t>(fakeF18);
            const uintptr_t f20Addr     = reinterpret_cast<uintptr_t>(fakeF20);
            std::memcpy(fakeHeap + 16u, &fakeTypePtr, sizeof(uintptr_t));
            std::memcpy(fakeHeap + 16u + kuro::kScriptManagerOffRecordMap, &f18Addr, sizeof(uintptr_t));
            std::memcpy(fakeHeap + 16u + kuro::kScriptManagerOffInFlight,  &f20Addr, sizeof(uintptr_t));

            struct HeapQueryCfg {
                uintptr_t base        = 0u;
                bool      failInitial = false;
                bool      failSecond  = false;
            };
            static HeapQueryCfg g_hq{};

            auto fakeQuery = [](uintptr_t addr, kuro::HeapRegionInfo& out) noexcept -> bool {
                out = {};
                if (g_hq.failInitial) return false;
                if (addr == g_hq.base) {
                    out.baseAddress    = g_hq.base;
                    out.allocationBase = g_hq.base;
                    out.regionSize     = 512u;
                    out.readableRw     = true;
                    return true;
                }
                if (addr == g_hq.base + 512u) {
                    if (g_hq.failSecond) return false;
                    // Distinct next allocation ends walk cleanly
                    out.baseAddress    = g_hq.base + 512u;
                    out.allocationBase = g_hq.base + 512u;
                    out.regionSize     = 512u;
                    out.readableRw     = true;
                    return true;
                }
                return false;
            };

            // Case A: clean end of allocation (next region has different allocationBase) -> matchCount=1, complete=true
            g_hq = {heapBase, false, false};
            kuro::HeapScanResult cleanScan{};
            uintptr_t budget = 2048u;
            kuro::scanHeapForManagerWithQuery(heapBase, fakeTypePtr, budget, fakeQuery, cleanScan);
            CHECK(cleanScan.complete && cleanScan.matchCount == 1u && cleanScan.firstObj == objAddr);

            // Case B: inner-loop VirtualQuery failure AFTER finding 1 candidate -> complete=false (NEVER falsely unique!)
            g_hq = {heapBase, false, true};
            kuro::HeapScanResult partialScan{};
            budget = 2048u;
            kuro::scanHeapForManagerWithQuery(heapBase, fakeTypePtr, budget, fakeQuery, partialScan);
            CHECK(!partialScan.complete && partialScan.matchCount == 1u);

            // Case C: initial VirtualQuery failure -> complete=false
            g_hq = {heapBase, true, false};
            kuro::HeapScanResult initFailScan{};
            budget = 2048u;
            kuro::scanHeapForManagerWithQuery(heapBase, fakeTypePtr, budget, fakeQuery, initFailScan);
            CHECK(!initFailScan.complete && initFailScan.matchCount == 0u);

            // Case D: budget exhausted mid-region after 1 candidate -> complete=false
            g_hq = {heapBase, false, false};
            kuro::HeapScanResult budgetScan{};
            budget = 500u;
            kuro::scanHeapForManagerWithQuery(heapBase, fakeTypePtr, budget, fakeQuery, budgetScan);
            CHECK(!budgetScan.complete && budgetScan.matchCount == 1u);
        }
    }

    // 3. BackbufferSyncState blank-first-toast regression test (gen 0 pre-paint -> gen 1 first toast MUST redraw)
    {
        kuro::BackbufferSyncState bb{};
        CHECK(kuro::shouldRedrawBackbuffer(bb, 0u));
        kuro::markBackbufferRendered(bb, 0u);
        CHECK(!kuro::shouldRedrawBackbuffer(bb, 0u));   // repeated empty paint skips redraw
        CHECK(kuro::shouldRedrawBackbuffer(bb, 1u));    // FIRST real toast (gen 1) MUST redraw (no gen0->1 collision!)
        kuro::markBackbufferRendered(bb, 1u);
        CHECK(!kuro::shouldRedrawBackbuffer(bb, 1u));   // repeated gen 1 paint skips redraw
        kuro::invalidateBackbuffer(bb);
        CHECK(kuro::shouldRedrawBackbuffer(bb, 1u));    // released backbuffer redraws even at same gen
    }

    // 4. Actionable short refusal toast mapping (all concise enough for 280px toast pill)
    {
        const std::pair<const char*, const char*> cases[] = {
            {"Refused: active character already has a personal car in slotid_vehicle_3", "Park personal car first"},
            {"Refused: vehicle entity is already bound to another inventory item", "Car already bound"},
            {"Refused: malformed entity item binding tuple (invId=0xC0000003)", "Bad vehicle bind state"},
            {"Refused (script VM preflight): No active game script VM context found across TLS slots 0..127", "Game script unavailable"},
            {"Refused: a game save is currently in progress", "Wait for save to finish"},
            {"Story Lock blocked Register Current Car", "Story Lock active"},
            {"Enable DevMode = true in KuroMDRenu.ini", "DevMode required"},
            {"Vehicle registration already in progress", "Register busy - wait"},
            {"Refused: persistent vehicle storage is at cap (15/15)", "Garage cap full (15/15)"},
            {"Game PnS poll timed out after 12000ms", "Poll timeout - reload save"},
            {"Story Lock interrupted Game PnS registration poll [WARNING: Method_155 already invoked; reload backup save]", "Partial change - reload save"},
            {"Refused (same-tick VM re-check): frame headroom low [WARNING: tracker/decor/hotwire already mutated; reload backup save]", "Partial change - reload save"},
            {"script_call(0x03DE1F10) failed — Game PnS path latched OFF; do NOT save", "VM fault - do NOT save"},
            {"Refused (script VM preflight): could not read active script thread identity", "Game script unavailable"},
            {"Refused: vehicle has a locked high-end tracker (0xBCD8A25F)", "High-end locked tracker"},
            {"Refused: vehicle has a protected story/exclusive instance ID (0xFBC312FD)", "Protected story vehicle"},
        };
        for (const auto& kv : cases) {
            const std::string got = kuro::shortRegRefusalToast(kv.first, true);
            CHECK(got == kv.second);
            CHECK(got.size() <= 28u);
        }
    }
}

void testForcedManagerWitnesses() {
    using namespace kuro;
    VehicleRegSession p{};
    p.vehHandle = {1, 2};
    p.playerPed = {3, 4};
    p.playerInvId = 7;
    p.modelHash = 8;
    p.liveVehicleKey = 9;
    p.targetItemHash = 10;
    p.targetSlotHash = kSlotIdVehicle0;
    p.declaredPersonalSlots = {kSlotIdVehicle1, kSlotIdVehicle0};
    p.vehInstanceId = 11;
    p.storedStateId = 12;
    auto& s = p.beforeSnap;
    s.storyKnown = s.hasCharSwapFlag = s.hasActiveCharHash = s.hasPlayerInvId = true;
    s.activeCharHash = kCharHashJason;
    s.playerInvId = p.playerInvId;
    s.currentVeh = s.targetVeh = p.vehHandle;
    s.playerPed = p.playerPed;
    s.hasModelHash = s.hasCurrentVehItem = s.structs.hasEntityFieldF8 = true;
    s.modelHash = p.modelHash;
    s.currentVehItem = p.liveVehicleKey;
    s.structs.entityFieldF8 = 13;
    s.hasDriveable = s.driveable = s.hasTransportFlag60 = s.hasTrackerModItem = true;
    s.entityItemBinding.probed = true;
    s.decorInstanceId = {true, true, true, true, 11};
    s.hasStoredRegistry = s.inventoryLoaded = true;
    s.storedRegistryCount = 1;
    auto& state = s.storedEntries.emplace_back();
    state.hasRawBytes = state.detailedActive = true;
    state.entityFieldF8 = 13;
    state.itemKey18 = 9;
    state.stateId = 12;
    s.vehicleStorageNodes.resize(2);
    auto& container = s.vehicleStorageNodes[0];
    container.itemHash = kItemVehicleStoragePersonal;
    container.slotHash = kSlotVehicleStoragePersonal;
    container.guidLo = 1;
    container.guidHi = 2;
    container.childCount = 1;
    auto& other = s.vehicleStorageNodes[1];
    other.parentIndex = 0;
    other.slotHash = kSlotIdVehicle1;
    other.guidLo = 3;
    other.guidHi = 4;
    other.itemHash = 5;
    other.hasVehMeta = true;
    other.quantity = other.committedByte44 = 1;
    other.vehMetaWords[2] = kCharHashLucia;
    other.vehMetaWords[3] = 20;
    other.vehMetaWords[6] = 21;
    CHECK(checkForcedDestination(p, s).empty());
    auto refuse = [&](auto change) {
        auto copy = s;
        change(copy);
        CHECK(!checkForcedDestination(p, copy).empty());
    };
    refuse([](auto& v) { v.vehicleStorageNodes.clear(); });
    refuse([](auto& v) { v.vehicleStorageNodes[1].guidHi++; });
    refuse([](auto& v) { v.vehicleStorageNodes[1].vehMetaWords[2] = kCharHashJason; });
    refuse([](auto& v) { v.vehicleStorageNodes[1].committedByte44 = 0; });
    refuse([](auto& v) { v.inventoryTruncated = true; });
    refuse([](auto& v) { v.currentVeh.hi++; });
    refuse([](auto& v) { v.activeCharHash = kCharHashLucia; });
    refuse([](auto& v) { v.missionFlag = true; });
    refuse([](auto& v) { v.decorInstanceId.value++; });
    refuse([](auto& v) { v.trackerModItem = 0xBCD8A25Fu; });
    refuse([](auto& v) { v.storedEntries.clear(); });
    refuse([](auto& v) { v.propertyGarageNodes.assign(14, v.vehicleStorageNodes[1]); });
    std::swap(p.declaredPersonalSlots[0], p.declaredPersonalSlots[1]);
    CHECK(!checkForcedDestination(p, s).empty());
    std::swap(p.declaredPersonalSlots[0], p.declaredPersonalSlots[1]);

    auto live = s;
    live.vehicleStorageNodes.resize(4);
    live.vehicleStorageNodes[0].childCount++;
    auto& car = live.vehicleStorageNodes[2];
    car = other;
    car.slotHash = kSlotIdVehicle0;
    car.guidLo = 6;
    car.guidHi = 7;
    car.itemHash = 10;
    car.vehMetaWords[2] = kCharHashJason;
    car.vehMetaWords[3] = 11;
    car.vehMetaWords[6] = 12;
    car.vehMetaWords[12] = 1;
    car.childCount = 1;
    auto& trunk = live.vehicleStorageNodes[3];
    trunk.parentIndex = 2;
    trunk.slotHash = kSlotIdTrunk;
    trunk.itemHash = kItemVehicleTrunkDefault;
    trunk.quantity = 1;
    live.entityItemBinding = {true, 7, rotateScriptGuidHalf(6), rotateScriptGuidHalf(7)};
    live.ownedVehMatch = true;
    live.ownedVeh = p.vehHandle;
    live.structs.hasBindComp = true;
    live.structs.bindCompInvId = 7;
    live.structs.bindCompGuidLo = 6;
    live.structs.bindCompGuidHi = 7;
    GamePnsRegSession m{};
    m.phase = GamePnsRegPhase::Completed;
    m.vmInvoke.entered = true;
    m.vmInvoke.stateAfter = 2;
    m.observedBindMatch = true;
    m.vehHandle = p.vehHandle;
    m.observedSlotHash = kSlotIdVehicle0;
    m.observedItemHash = 10;
    m.observedGuidLo = 6;
    m.observedGuidHi = 7;
    m.observedInstId = 11;
    m.observedStateId = 12;
    CHECK(!checkForcedDestination(p, live).empty());
    CHECK(checkForcedCommit(p, m, live).empty());
    auto reject = [&](auto change) {
        auto copy = live;
        change(copy);
        CHECK(!checkForcedCommit(p, m, copy).empty());
    };
    reject([](auto& v) { v.vehicleStorageNodes[2].committedByte44 = 0; });
    reject([](auto& v) { v.vehicleStorageNodes[1].guidLo++; });
    reject([](auto& v) { v.vehicleStorageNodes[2].vehMetaWords[6]++; });
    reject([](auto& v) { v.vehicleStorageNodes[2].vehMetaWords[12] = 0; });
    reject([](auto& v) { v.vehicleStorageNodes[3].parentIndex = 1; });
    reject([](auto& v) { v.structs.invCompStorageItems.push_back(123); });
    reject([](auto& v) { v.ownedVehMatch = false; });
    reject([](auto& v) { v.structs.bindCompGuidHi++; });
    reject([](auto& v) { v.entityItemBinding.guidLo++; });
    reject([](auto& v) { v.storedEntries[0].entityFieldF8++; });
    reject([](auto& v) { v.storedEntries[0].itemKey18++; });
    reject([](auto& v) { v.storedEntries[0].detailedActive = false; });
    reject([](auto& v) { v.storedEntries.clear(); v.storedRegistryCount = 0; });
    reject([](auto& v) { v.storedEntries.push_back(v.storedEntries[0]); ++v.storedRegistryCount; });
    reject([](auto& v) { v.decorInstanceId.value++; });
    m.vmInvoke.faulted = true;
    CHECK(!checkForcedCommit(p, m, live).empty());
    p.managerStarted = true;
    p.phase = VehicleRegPhase::ManagerCommit;
    CHECK(p.active());
    p.phase = VehicleRegPhase::Verifying;
    CHECK(p.active());
    p.phase = VehicleRegPhase::Failed;
    CHECK(!p.active());
    p.summary = "unconfirmed";
    p.managerReport = "manager evidence";
    const auto report = formatVehicleRegReport(p);
    CHECK(report.find("NativeV51") != std::string::npos);
    CHECK(report.find("unconfirmed") != std::string::npos);
    CHECK(report.find("manager evidence") != std::string::npos);
}

void testNativeDevRegSandbox() {
    using namespace kuro;
    using namespace kuro::pns_dev;

    // 1. Independent arg builder matches official Method_155 contract
    const EntityHandle16 veh{0x1122334455667788ull, 0x99AABBCCDDEEFF01ull};
    const auto args = buildDevMethod155Args(0x269012340ull, veh);
    CHECK(args[0] == 0x269012340ull);
    CHECK(args[1] == veh.lo && args[2] == veh.hi);
    CHECK(args[5] == 0ull && args[6] == 1ull && args[8] == 0ull && args[9] == 1ull && args[10] == 0ull);
    CHECK(args[13] == static_cast<uint64_t>(kScriptPnsReasonHash));

    // 2. Independent destination preflight (park-first + 15/15 cap + free pass)
    VehicleInfoSnapshot snap{};
    snap.inventoryLoaded = true;
    snap.currentVeh      = veh;
    snap.playerPed       = {0xAAull, 0xBBull};
    snap.hasPlayerInvId  = true;
    snap.playerInvId     = 0xC0000003u;
    snap.hasModelHash    = true;
    snap.modelHash       = 0xD955DFF62D34D472ull;
    snap.hasVehClass     = true;
    snap.vehClass        = 6;
    snap.hasDriveable    = true;
    snap.driveable       = true;
    snap.hasIsBigVehicle = true;
    snap.isBigVehicle    = false;
    snap.decorIneligible   = {true, true, false, false, false};
    snap.decorForceTracker = {true, true, false, false, false};
    snap.decorBlocked50B8  = {true, true, false, false, false};
    snap.decorUnregistered = {true, true, false, false, false};
    snap.decorRegistered   = {true, true, false, false, false};
    snap.hasTransportFlag60 = true;
    snap.transportFlag60    = false;
    snap.entityItemBinding  = {true, 0xFFFFFFFFu, 0ull, 0ull};
    snap.decorInstanceId    = {true, true, false, false, 0};
    snap.hasTrackerModItem  = true;
    snap.trackerModItem     = 0xA8C8D702u;  // removable street tracker
    snap.hasActiveCharHash  = true;
    snap.activeCharHash     = kCharHashJason;

    PersonalVehicleSlotState inv{};
    inv.inventoryLoaded = true;
    inv.personalFound   = true;
    inv.personalGuidLo  = 0x1001ull;
    inv.personalGuidHi  = 0x2002ull;
    inv.slots.resize(2u);
    inv.slots[0].slotHash = kSlotIdVehicle0;
    inv.slots[1].slotHash = kSlotIdVehicle1;
    inv.slots[1].found    = true;
    inv.slots[1].hasVehMeta = true;
    inv.slots[1].vehMetaWords[2] = kCharHashLucia;
    inv.slots[1].vehMetaWords[3] = 0x22222222u;
    inv.slots[1].vehMetaWords[6] = 0x33333333u;

    bool hadActive = false, hasGarage = false;
    uint32_t oldInst = 0u;
    std::string destErr;
    CHECK(checkGamePnsDestinationPreflight(snap, inv, kCharHashJason, 0u, hadActive, oldInst, hasGarage, destErr));
    CHECK(!hadActive && oldInst == 0u && destErr.empty());

    // Active Jason personal car triggers park-first refusal
    inv.slots[0].found = true;
    inv.slots[0].hasVehMeta = true;
    inv.slots[0].vehMetaWords[2] = kCharHashJason;
    inv.slots[0].vehMetaWords[3] = 0x44445555u;
    CHECK(!checkGamePnsDestinationPreflight(snap, inv, kCharHashJason, 0u, hadActive, oldInst, hasGarage, destErr));
    CHECK(hadActive && oldInst == 0x44445555u && destErr.find("Park your current personal car") != std::string::npos);
    inv.slots[0].found = false;
    inv.slots[0].hasVehMeta = false;

    // A retired direct-add can leave a real child with no stored state.
    auto staleTree = inv;
    auto& orphan = staleTree.slots[0];
    orphan.found = orphan.hasVehMeta = true;
    orphan.itemHash = 0x11223344u;
    orphan.guidLo = 12u;
    orphan.guidHi = 34u;
    orphan.vehMetaWords[6] = 0x12345678u;
    orphan.vehMetaWords[7] = 0x830u;
    auto missingState = snap;
    missingState.hasStoredRegistry = true;
    missingState.storedRegistryCount = 1u;
    missingState.storedEntries.resize(1u);
    missingState.storedEntries[0].hasRawBytes = true;
    missingState.storedEntries[0].stateId = 0x88888888u;
    auto checkBlocked = [&](const VehicleInfoSnapshot& v, bool stale, uint32_t targetId = 0u) {
        CHECK(!checkGamePnsDestinationPreflight(v, staleTree, kCharHashJason, targetId,
                                            hadActive, oldInst, hasGarage, destErr));
        CHECK(hadActive == !stale);
        CHECK(shortRegRefusalToast(destErr, true) ==
              (stale ? "Stale slot? Use clean save" : "Park personal car first"));
    };
    checkBlocked(missingState, true);
    orphan.vehMetaWords[7] = 0x30u;
    checkBlocked(missingState, true, orphan.vehInstId());
    orphan.committedByte44 = 1u;
    checkBlocked(missingState, false);
    orphan.committedByte44 = 0u;
    auto incomplete = missingState;
    incomplete.storedEntries[0].stateId = orphan.vehStateId();
    checkBlocked(incomplete, false);
    incomplete.storedEntries[0].stateId = 0u;
    checkBlocked(incomplete, false);
    incomplete = missingState;
    incomplete.storedEntries[0].hasRawBytes = false;
    checkBlocked(incomplete, false);
    incomplete = missingState;
    ++incomplete.storedRegistryCount;
    checkBlocked(incomplete, false);
    checkBlocked(snap, false);
    auto suv = orphan;
    suv.slotHash = kSlotIdVehicle2;
    suv.committedByte44 = 1u;
    suv.vehMetaWords[3] = 0xD7D1FB9Eu;
    suv.vehMetaWords[6] = missingState.storedEntries[0].stateId;
    staleTree.slots.push_back(suv);
    checkBlocked(missingState, false);
    CHECK(oldInst == suv.vehInstId());
    staleTree.slots.pop_back();
    checkBlocked(missingState, true);

    // 3. Independent completion evaluator
    inv.slots[0].found = true;
    inv.slots[0].hasVehMeta = true;
    inv.slots[0].itemHash = 0x207709B7u;
    inv.slots[0].guidLo = 0x8000000000000011ull;
    inv.slots[0].guidHi = 0x123456789ABCDEF0ull;
    inv.slots[0].vehMetaWords[2] = kCharHashJason;
    inv.slots[0].vehMetaWords[3] = 0x55AA1234u;
    inv.slots[0].vehMetaWords[6] = 0x77BB5678u;
    uint32_t outSlot = 0u, outItem = 0u, outState = 0u;
    uint64_t outLo = 0ull, outHi = 0ull;
    CHECK(evaluateDevCompletion(inv, kCharHashJason, 0xC0000003u, 0x55AA1234u, true,
                                0xC0000003u, inv.slots[0].guidLo, inv.slots[0].guidHi,
                                outSlot, outItem, outState, outLo, outHi));
    CHECK(outSlot == kSlotIdVehicle0 && outItem == 0x207709B7u && outState == 0x77BB5678u);
    CHECK(!evaluateDevCompletion(inv, kCharHashJason, 0xC0000003u, 0x55AA1234u, true,
                                 0xC0000003u, 0ull, inv.slots[0].guidHi,
                                 outSlot, outItem, outState, outLo, outHi));
    inv.slots[0].found = false;
    inv.slots[0].hasVehMeta = false;
    snap.hasStoredRegistry = true;

    // 4. Fake host + fake VM invoker exercising async StrippingTracker -> Method_155 -> Fault latch + report file
    struct DevMockState {
        uint32_t trackerMod = 0xA8C8D702u;
        bool     noSlotReturn = false;
        bool     saving = false;
        bool     removeError = false;
        uint64_t removedHash = 0u;
        int      removeCalls = 0;
        int      probeCalls = 0;
        int      invokeCalls = 0;
        bool     faultOnInvoke = false;
    };
    static DevMockState g_devMock{};
    g_devMock = {};

    struct DevFakeInvoker final : public IScriptVmInvoker {
        ScriptVmProbeResult probeManager(const mm::TargetImageMatch&,
                                         uint32_t expectedCharHash,
                                         uint32_t expectedThreadId,
                                         uint32_t expectedScriptHash) noexcept override {
            ++g_devMock.probeCalls;
            ScriptVmProbeResult r{};
            r.failStage             = ScriptVmProbeStage::Ready;
            r.tlsOk                 = true;
            r.validCtxMatches       = 1u;
            r.threadIdentityMatched = true;
            r.expectedThreadId      = expectedThreadId;
            r.ownerThreadId         = expectedThreadId;
            r.expectedScriptHash    = expectedScriptHash;
            r.ownerScriptHash       = expectedScriptHash;
            r.ctxAddr               = 0x10000000ull;
            r.ctxStateBefore        = 1u;
            r.frameHeadroomOk       = true;
            r.argStackOk            = true;
            r.storyModesProgram     = 0x20000000ull;
            r.bytecodeMatched       = true;
            r.managerTypeMatched    = true;
            r.heapScanComplete      = true;
            r.managerMatchCount     = 1u;
            r.managerObjPtr         = 0x30000000ull;
            r.managerActiveChar     = expectedCharHash;
            r.inFlightCount         = 0;
            r.detail                = "ok";
            return r;
        }
        ScriptVmInvokeResult invokeMethod155(const mm::TargetImageMatch&,
                                             const ScriptVmProbeResult&,
                                             const std::array<uint64_t, 14u>&) noexcept override {
            ++g_devMock.invokeCalls;
            ScriptVmInvokeResult res{};
            res.entered     = true;
            res.stateBefore = 1u;
            res.faulted     = g_devMock.faultOnInvoke;
            res.stateAfter  = g_devMock.faultOnInvoke ? 1u : 2u;
            res.detail      = g_devMock.faultOnInvoke
                ? "SEH fault inside script_call(0x03DE1F10) — High-End path latched OFF; do NOT save"
                : "ok";
            return res;
        }
    };

    vise_host_api_v1 fakeHost{};
    fakeHost.size      = sizeof(fakeHost);
    fakeHost.abi_major = VISE_ABI_MAJOR;
    fakeHost.abi_minor = VISE_ABI_MINOR;
    fakeHost.query_capability = [](void*, vise_str_view_t cap, int32_t* out) -> vise_status_t {
        *out = (std::string_view(cap.data ? cap.data : "", cap.len) == "natives") ? 1 : 0;
        return VISE_OK;
    };
    fakeHost.resolve_native_name = [](void*, vise_str_view_t, uint64_t*) -> vise_status_t {
        return VISE_ERR_NOT_FOUND;
    };
    fakeHost.invoke_native = [](void*, uint64_t nativeId, vise_native_ctx_v1* ctx) -> vise_status_t {
        if (!ctx) return VISE_ERR_INVALID_ARG;
        ctx->return_count = 1u;
        ctx->returns[0] = 0ull;
        if (nativeId == kNatMiscIsSaveInProgress) {
            ctx->returns[0] = g_devMock.saving;
        } else if (nativeId == kNatScriptGetIdOfThisThread) {
            ctx->returns[0] = 0x6ull;
        } else if (nativeId == kNatScriptGetHashOfThisScript) {
            ctx->returns[0] = 0x5B5EEFFEull;
        } else if (nativeId == kNatVehGetCurrentModInSlot) {
            if (g_devMock.noSlotReturn) ctx->return_count = 0u;
            ctx->returns[0] = g_devMock.trackerMod;
        } else if (nativeId == kNatVehRemoveModItem) {
            ++g_devMock.removeCalls;
            g_devMock.removedHash = ctx->arg_count == 3u ? ctx->args[2] : 0u;
            if (g_devMock.removeError) return VISE_ERR_NOT_FOUND;
            // Remain non-zero on synchronous read so StrippingTracker async phase is exercised
        } else if (nativeId == kNatPlayerGetCharHash) {
            ctx->returns[0] = kCharHashJason;
        } else if (nativeId == kNatVehIsBigVehicle) {
            ctx->returns[0] = 0ull;
        } else if (nativeId == kNatVehIsVehicleStolen) {
            ctx->returns[0] = 0ull;
        } else if (nativeId == kNatVehUpdateKeptState) {
            ctx->returns[0] = 1ull;
        }
        return VISE_OK;
    };

    mm::TargetImageMatch fakeTarget{};
    fakeTarget.coreMatched = fakeTarget.matched = fakeTarget.unlockMatched =
        fakeTarget.vehicleDiagMatched = fakeTarget.vehicleRegMatched = fakeTarget.scriptVmMatched = true;

    DevFakeInvoker invoker{};
    GamePnsDevRegController devCtrl(&fakeHost, &invoker);
    std::string fb;

    // Touched by another path refused before any mutation
    CHECK(!devCtrl.beginRegistration(fakeTarget, snap, &inv, false, /*touchedByOtherPath=*/true, 1000u, fb));
    CHECK(fb.find("already touched") != std::string::npos && g_devMock.removeCalls == 0);

    // The hybrid path must remove exactly one fitted runtime key. Storage
    // hashes are sparse and never used as the removal argument.
    static VehicleInfoSnapshot mid;
    static PersonalVehicleSlotState midTree;
    auto reader = [](VehicleInfoSnapshot& fresh, PersonalVehicleSlotState& tree) {
        fresh = mid;
        tree = midTree;
    };
    for (uint32_t key : {kTrackerModLockedA, kTrackerModLockedB}) {
        auto locked = snap;
        locked.storyKnown = locked.hasCharSwapFlag = true;
        locked.targetVeh = veh;
        locked.hasCurrentVehItem = true;
        locked.currentVehItem = 0xC26DB349u;
        locked.trackerModItem = key;
        locked.hasScriptModItems = true;
        locked.structs.anchorsMatched = locked.structs.hasInvComp = true;
        locked.structs.invCompBoundKey = locked.currentVehItem;
        locked.scriptModItemCount = locked.structs.invCompModCount = 3u;
        locked.scriptModItems = locked.structs.invCompModItems = {1u, key, 2u};
        const uint32_t storageKey = key == kTrackerModLockedA ? 0x2650B00Fu : 0xAC17B5F3u;
        locked.structs.invCompStorageItems = {storageKey, 0x51520363u};
        GamePnsDevRegController hybrid(&fakeHost, &invoker, reader);
        g_devMock = {};
        g_devMock.trackerMod = key;
        auto reject = [&](const VehicleInfoSnapshot& v) {
            CHECK(!hybrid.beginRegistration(fakeTarget, v, &inv, false, false, 1000u, fb));
            CHECK(g_devMock.removeCalls == 0 && g_devMock.invokeCalls == 0);
        };
        reject(snap);
        auto bad = locked;
        bad.structs.invCompStorageItems.erase(bad.structs.invCompStorageItems.begin());
        reject(bad);
        bad = locked;
        bad.structs.invCompModItems.pop_back();
        reject(bad);
        bad = locked;
        bad.scriptModItems[0] = bad.structs.invCompModItems[0] = key;
        reject(bad);
        bad = locked;
        bad.decorIneligible = {true, true, true, true, true};
        reject(bad);
        bad = locked;
        bad.missionFlag = true;
        reject(bad);
        inv.slots[0].found = true;
        reject(locked);
        inv.slots[0].found = false;
        auto staleLocked = locked;
        staleLocked.hasStoredRegistry = true;
        staleLocked.storedRegistryCount = missingState.storedRegistryCount;
        staleLocked.storedEntries = missingState.storedEntries;
        CHECK(!hybrid.beginRegistration(fakeTarget, staleLocked, &staleTree, false, false, 1000u, fb));
        CHECK(fb.find("possible stale personal slot 0") != std::string::npos);
        CHECK(shortRegRefusalToast(fb, true) == "Stale slot? Use clean save");
        CHECK(!shouldWriteGamePnsRegReport(false, hybrid.session().hasBeforeSnap));
        CHECK(shouldWriteGamePnsRegReport(true, hybrid.session().hasBeforeSnap));
        CHECK(g_devMock.removeCalls == 0 && g_devMock.invokeCalls == 0 && g_devMock.probeCalls == 0);
        g_devMock.removeError = true;
        CHECK(!hybrid.beginRegistration(fakeTarget, locked, &inv, false, false, 1000u, fb));
        CHECK(g_devMock.removeCalls == 1 && g_devMock.invokeCalls == 0);

        auto start = [&]() {
            g_devMock = {};
            g_devMock.trackerMod = key;
            midTree = inv;
            mid = locked;
            mid.trackerModItem = 0u;
            mid.structs.invCompStorageItems = {0x51520363u};
            mid.scriptModItemCount = mid.structs.invCompModCount = 2u;
            mid.scriptModItems = mid.structs.invCompModItems = {2u, 1u};
            CHECK(hybrid.beginRegistration(fakeTarget, locked, &inv, false, false, 1000u, fb));
            CHECK(g_devMock.removeCalls == 1 && g_devMock.removedHash == key);
            CHECK(hybrid.session().phase == GamePnsDevRegPhase::StrippingTracker);
            CHECK(g_devMock.invokeCalls == 0);
            g_devMock.trackerMod = 0u;
        };
        bool ok = false;
        auto stopped = [&](uint64_t when, bool blocked = false) {
            CHECK(hybrid.tickFollowUp(fakeTarget, when, blocked, ok, fb));
            CHECK(!ok && !hybrid.isBusy() && !hybrid.session().vmCallAttempted);
            CHECK(g_devMock.removeCalls == 1 && g_devMock.invokeCalls == 0);
        };
        start();
        stopped(1200u, true);
        start();
        g_devMock.noSlotReturn = true;
        stopped(1200u);
        start();
        g_devMock.trackerMod = 123u;
        stopped(1200u);
        start();
        g_devMock.trackerMod = key;
        stopped(3500u);
        start();
        mid.structs.invCompStorageItems.push_back(storageKey);
        stopped(1200u);
        start();
        mid.structs.invCompStorageItems.clear();
        stopped(1200u);
        start();
        mid.currentVeh.hi ^= 1u;
        stopped(1200u);
        start();
        mid.scriptModItems[0] = mid.structs.invCompModItems[0] = 3u;
        stopped(1200u);
        start();
        midTree.slots[0].found = true;
        stopped(1200u);
        start();
        g_devMock.saving = true;
        stopped(1200u);
        start();
        g_devMock.trackerMod = key;
        CHECK(!hybrid.tickFollowUp(fakeTarget, 1200u, false, ok, fb));
        CHECK(g_devMock.invokeCalls == 0);
        g_devMock.trackerMod = 0u;
        CHECK(!hybrid.tickFollowUp(fakeTarget, 1400u, false, ok, fb));
        CHECK(hybrid.session().midVerified && hybrid.session().phase == GamePnsDevRegPhase::Polling);
        CHECK(g_devMock.invokeCalls == 1 && g_devMock.removeCalls == 1);
        CHECK(formatDevRegReport(hybrid.session()).find("MID SNAPSHOT") != std::string::npos);
        hybrid.cancel("offline fixture");
    }
    g_devMock = {};

    // The high-end row requires empty slot 0 even without a locked tracker.
    inv.slots[0].found = true;
    CHECK(!devCtrl.beginRegistration(fakeTarget, snap, &inv, false, false, 1950u, fb));
    CHECK(shortRegRefusalToast(fb, true) == "Park personal car first");
    CHECK(g_devMock.removeCalls == 0 && g_devMock.invokeCalls == 0);
    inv.slots[0].found = false;

    // Async tracker strip -> clears on poll -> invokes Method_155 -> enters Polling -> cancel works cleanly
    CHECK(devCtrl.beginRegistration(fakeTarget, snap, &inv, false, false, 2000u, fb));
    CHECK(devCtrl.isBusy() && devCtrl.session().phase == GamePnsDevRegPhase::StrippingTracker);
    CHECK(g_devMock.removeCalls == 1 && g_devMock.invokeCalls == 0);
    g_devMock.trackerMod = 0u;
    bool doneOk = false;
    std::string tickFb;
    CHECK(!devCtrl.tickFollowUp(fakeTarget, 2150u, false, doneOk, tickFb));
    CHECK(g_devMock.invokeCalls == 1 && devCtrl.session().phase == GamePnsDevRegPhase::Polling);
    devCtrl.cancel("Plugin unloading");
    CHECK(!devCtrl.isBusy() && devCtrl.session().phase == GamePnsDevRegPhase::Failed);

    // Report formatter + NativeDev file prefix
    const std::string devRep = formatDevRegReport(devCtrl.session());
    CHECK(devRep.find("High-End") != std::string::npos);
    CHECK(devRep.find("path=NativeDev_Method155") != std::string::npos);
    const std::filesystem::path tmpDir = std::filesystem::temp_directory_path();
    std::string writtenName;
    CHECK(!writeDevRegFile(tmpDir, false, devCtrl.session(), writtenName));
    CHECK(writtenName.empty());
    CHECK(writeDevRegFile(tmpDir, true, devCtrl.session(), writtenName));
    CHECK(writtenName.rfind("KuroVehicleReg_NativeDev_", 0u) == 0u);
    std::error_code ec;
    (void)std::filesystem::remove(tmpDir / writtenName, ec);

    // VM fault permanently latches High-End controller OFF for the session
    g_devMock.trackerMod = 0u;
    g_devMock.faultOnInvoke = true;
    auto cleanSnap = snap;
    cleanSnap.trackerModItem = 0u;
    CHECK(!devCtrl.beginRegistration(fakeTarget, cleanSnap, &inv, false, false, 3000u, fb));
    CHECK(devCtrl.isVmFaultLatched() && fb.find("do NOT save") != std::string::npos);
    CHECK(!devCtrl.beginRegistration(fakeTarget, cleanSnap, &inv, false, false, 3100u, fb));
    CHECK(fb.find("latched OFF") != std::string::npos);

    // 5. Vehicle registration report file dumps are strictly DevMode-only (never written for regular users, even on failure or DevMode-off reload cancel)
    CHECK(!kuro::shouldWriteGamePnsRegReport(false, false));
    CHECK(!kuro::shouldWriteGamePnsRegReport(false, true));
    CHECK(!kuro::shouldWriteGamePnsRegReport(true, false));
    CHECK(kuro::shouldWriteGamePnsRegReport(true, true));
    CHECK(devCtrl.session().hasBeforeSnap);
    CHECK(!kuro::shouldWriteGamePnsRegReport(/*devMode=*/false, devCtrl.session().hasBeforeSnap));
}

void testVise122AndLiquorWormNativeCompat() {
    // 1. Expanded mapped PE SizeOfImage (e.g. liquor worm Native PC Renderer with appended sections)
    //    must FAIL CLOSED when uncorroborated, and SUCCEED ONLY when corroborated (host target_image or HUSTLER2 .pcdata).
    mm::PeIdentity expandedPe{true, 0x8664u, mm::kExpectedCoffStamp, 0x0B073000u};
    CHECK(!mm::matchesExpectedPeIdentity(expandedPe, /*allowExpandedMappedImage=*/false));
    CHECK(mm::matchesExpectedPeIdentity(expandedPe, /*allowExpandedMappedImage=*/true));

    // Reject wild oversized image (> kMaxExpandedPeImageSize) or smaller-than-stock image even with allowExpanded=true
    mm::PeIdentity tooSmallPe{true, 0x8664u, mm::kExpectedCoffStamp, mm::kExpectedPeImageSize - 0x1000u};
    mm::PeIdentity tooBigPe{true, 0x8664u, mm::kExpectedCoffStamp, mm::kMaxExpandedPeImageSize + 0x1000u};
    mm::PeIdentity wrongStampPe{true, 0x8664u, mm::kExpectedCoffStamp + 1u, 0x0B073000u};
    CHECK(!mm::matchesExpectedPeIdentity(tooSmallPe, true));
    CHECK(!mm::matchesExpectedPeIdentity(tooBigPe, true));
    CHECK(!mm::matchesExpectedPeIdentity(wrongStampPe, true));

    // 2. Shared evaluator + isValidatedTargetImage() policy
    const auto rejectedExpanded = mm::evaluateSplitTargetIdentity(
        expandedPe, 0x7FF77D170000ull, 8u, 6u, 17u, 5u, 5u, 8u, 4u, 2u, 5u,
        /*allowExpandedMappedImage=*/false);
    CHECK(!rejectedExpanded.coreMatched && !mm::isValidatedTargetImage(rejectedExpanded));

    const auto acceptedExpanded = mm::evaluateSplitTargetIdentity(
        expandedPe, 0x7FF77D170000ull, 8u, 6u, 17u, 5u, 5u, 8u, 4u, 2u, 5u,
        /*allowExpandedMappedImage=*/true, /*unlockPollVerified=*/false,
        /*unlockPollHostHooked=*/true, /*itemDbHostHooked=*/true);
    CHECK(acceptedExpanded.coreMatched && acceptedExpanded.cameraDetourMatched &&
          acceptedExpanded.unlockMatched && !acceptedExpanded.unlockPollMatched &&
          acceptedExpanded.unlockPollHookedByHost && acceptedExpanded.vehicleRegMatched &&
          acceptedExpanded.itemDbHookedByHost && acceptedExpanded.expandedMappedImage);
    CHECK(acceptedExpanded.sizeOfImage == 0x0B073000u);
    CHECK(acceptedExpanded.originalImageSize == mm::kExpectedPeImageSize);
    CHECK(mm::isValidatedTargetImage(acceptedExpanded));

    // Uncorroborated expanded flag on a synthetic TargetImageMatch must be rejected by isValidatedTargetImage
    mm::TargetImageMatch forgedExpanded = acceptedExpanded;
    forgedExpanded.expandedMappedImage = false;
    CHECK(!mm::isValidatedTargetImage(forgedExpanded));

    // 3. Entry-jump recognition for host/VISE-owned detours (0x00B1ED80 / 0x01500390)
    const std::array<uint8_t, 6> nearJmp = {0xE9u, 0x11u, 0x22u, 0x33u, 0x44u, 0x90u};
    const std::array<uint8_t, 6> absJmp  = {0xFFu, 0x25u, 0x00u, 0x00u, 0x00u, 0x00u};
    const std::array<uint8_t, 6> stock   = {0x56u, 0x57u, 0x48u, 0x83u, 0xECu, 0x28u};
    CHECK(mm::isEntryJumpBytes(nearJmp));
    CHECK(mm::isEntryJumpBytes(absJmp));
    CHECK(!mm::isEntryJumpBytes(stock));

    // 4. Synthetic mapped HUSTLER2 `.pcdata` original-size metadata verification
    {
        std::vector<uint8_t> synth(0x3000u, 0u);
        synth[0] = 'M'; synth[1] = 'Z';
        const uint32_t peOff = 0x80u;
        std::memcpy(synth.data() + 0x3Cu, &peOff, sizeof(peOff));
        synth[peOff + 0] = 'P'; synth[peOff + 1] = 'E';
        const uint16_t mach = 0x8664u;
        const uint16_t numSec = 1u;
        const uint16_t optSz = sizeof(IMAGE_OPTIONAL_HEADER64);
        std::memcpy(synth.data() + peOff + 4u, &mach, sizeof(mach));
        std::memcpy(synth.data() + peOff + 6u, &numSec, sizeof(numSec));
        std::memcpy(synth.data() + peOff + 8u, &mm::kExpectedCoffStamp, sizeof(mm::kExpectedCoffStamp));
        std::memcpy(synth.data() + peOff + 20u, &optSz, sizeof(optSz));
        const uint16_t optMagic = 0x020Bu;
        const uint32_t mappedSz = 0x0B073000u;
        std::memcpy(synth.data() + peOff + 24u, &optMagic, sizeof(optMagic));
        std::memcpy(synth.data() + peOff + 24u + 56u, &mappedSz, sizeof(mappedSz));
        const std::size_t secOff = peOff + 24u + optSz;
        IMAGE_SECTION_HEADER sec{};
        std::memcpy(sec.Name, ".pcdata", 7u);
        sec.VirtualAddress = 0x2000u;
        sec.Misc.VirtualSize = 0x1000u;
        std::memcpy(synth.data() + secOff, &sec, sizeof(sec));
        std::memcpy(synth.data() + 0x2000u, "HUSTLER2", 8u);
        std::memcpy(synth.data() + 0x2000u + 48u, &mm::kExpectedPeImageSize, sizeof(mm::kExpectedPeImageSize));

        uint32_t origSz = 0u;
        CHECK(mm::tryReadHustler2OriginalImageSize(
            reinterpret_cast<uintptr_t>(synth.data()),
            {synth.data(), 0x1000u}, mappedSz, origSz));
        CHECK(origSz == mm::kExpectedPeImageSize);

        // Corrupt HUSTLER2 magic -> fails closed
        synth[0x2000u] = 'X';
        origSz = 0u;
        CHECK(!mm::tryReadHustler2OriginalImageSize(
            reinterpret_cast<uintptr_t>(synth.data()),
            {synth.data(), 0x1000u}, mappedSz, origSz));
    }

    // 5. MenuModel surfaces VISE-hooked Unlock Poll state separately from core Bank/Workshop Unlocks
    {
        kuro::FeatureView fv{};
        fv.devMode = true;
        fv.toolsUnlocks.unlockTraceEnabled   = true;
        fv.toolsUnlocks.unlockEngineReady    = true;
        fv.toolsUnlocks.unlockPollReady      = false;
        fv.toolsUnlocks.unlockPollHostHooked = true;
        fv.toolsUnlocks.unlockPollDetail     = "occupied by host/VISE hook";
        kuro::MenuModel m;
        m.page = kuro::Page::ToolsUnlocks;
        m.rebuild(fv);
        bool sawPollHooked = false;
        bool sawSnapReady  = false;
        for (const auto& r : m.rows) {
            if (r.label == "Record Unlock Polls" && r.value == "Hooked (VISE)" && !r.enabled) {
                sawPollHooked = true;
            }
            if (r.label == "Dump Unlock Snapshot" && r.enabled) {
                sawSnapReady = true;
            }
        }
        CHECK(sawPollHooked && sawSnapReady);
    }

    // 6. VISE ABI 1.11 host API target_image() forwarding
    {
        vise_host_api_v1 host11{};
        host11.abi_major = VISE_ABI_MAJOR;
        host11.abi_minor = VISE_ABI_MINOR;
        host11.size      = static_cast<uint32_t>(sizeof(host11));
        host11.target_image = +[](void*, vise_target_image_info_v1* out) -> vise_status_t {
            if (!out || out->size < sizeof(vise_target_image_info_v1)) return VISE_ERR_INVALID_ARG;
            out->coff_timestamp = mm::kExpectedCoffStamp;
            out->base_address   = 0x7FF77D170000ull;
            out->image_size     = 0x0B073000ull;
            out->build          = {"1.0.2.1", 7u};
            return VISE_OK;
        };
        vise::Host api11(&host11);
        CHECK(api11.check() == VISE_OK);
        vise_target_image_info_v1 info{};
        CHECK(api11.target_image(&info) == VISE_OK);
        CHECK(info.base_address == 0x7FF77D170000ull && info.image_size == 0x0B073000ull &&
              info.coff_timestamp == mm::kExpectedCoffStamp);
    }
}

void testStoredVehicleStateRefreshAndPersistence() {
    using namespace kuro;

    // 1. Pre-mutation detailed stored-state preflight (fail-closed on missing/truncated registry or 50/50 non-detailed cap)
    {
        std::string err;
        VehicleInfoSnapshot s{};
        CHECK(!checkDetailedStoredStatePreflight(s, err));
        CHECK(err.find("unreadable") != std::string::npos);

        s.hasStoredRegistry   = true;
        s.storedRegistryCount = 2u;
        s.storedEntries.resize(1u);
        CHECK(!checkDetailedStoredStatePreflight(s, err));
        CHECK(err.find("incomplete/truncated") != std::string::npos);

        // 50/50 detailed entries, live car NOT detailed -> refuse promotion before mutating
        s.storedRegistryCount = kMaxDetailedStoredVehicleStates;
        s.storedEntries.assign(kMaxDetailedStoredVehicleStates, StoredVehicleEntryDiag{});
        for (uint32_t i = 0u; i < kMaxDetailedStoredVehicleStates; ++i) {
            s.storedEntries[i].index          = i;
            s.storedEntries[i].stateId        = 0x1000u + i;
            s.storedEntries[i].detailedActive = true;
            s.storedEntries[i].entityFieldF8  = static_cast<uint16_t>(0x2000u + i);
            s.storedEntries[i].itemKey18      = 0x8D3F20DCu;
        }
        s.hasCurrentVehItem        = true;
        s.currentVehItem           = 0x8D3F20DCu;
        s.structs.hasEntityFieldF8 = true;
        s.structs.entityFieldF8    = 0x73F5u;  // not matched among the 50 detailed rows
        CHECK(!checkDetailedStoredStatePreflight(s, err));
        CHECK(err.find("50/50") != std::string::npos);

        // Live car ALREADY matches a detailed entry at 50/50 -> allowed
        s.storedEntries[0].entityFieldF8 = 0x73F5u;
        CHECK(checkDetailedStoredStatePreflight(s, err));
        CHECK(err.empty());
    }

    // Helper to build a clean bound post-Method_155 snapshot + tree matching a class-6/7 road vehicle
    const EntityHandle16 kVeh{0x3C7F6BA320AB85AFull, 0x000201936B35A7CAull};
    constexpr uint32_t kInvId    = 0xC0000003u;
    constexpr uint32_t kInstId   = 0x1E555039u;
    constexpr uint32_t kStateId  = 0x6EA6DAD9u;
    constexpr uint64_t kRawLo    = 0x8000000000000000ull;
    constexpr uint64_t kRawHi    = 0xC72EF2425A3AEB40ull;

    auto makeBoundTree = [&]() {
        PersonalVehicleSlotState t{};
        t.inventoryLoaded = true;
        t.personalFound   = true;
        t.personalGuidLo  = 0x11ull;
        t.personalGuidHi  = 0x22ull;
        PersonalVehicleSlotEntry e{};
        e.slotHash        = kSlotIdVehicle0;
        e.found           = true;
        e.itemHash        = 0xFC4E8C1Au;
        e.guidLo          = kRawLo;
        e.guidHi          = kRawHi;
        e.committedByte44 = 1u;
        e.hasVehMeta      = true;
        e.vehMetaWords[2] = kCharHashJason;
        e.vehMetaWords[3] = kInstId;
        e.vehMetaWords[6] = kStateId;
        e.childSlots      = {0x3A33415Du, 0x39F4AD64u};
        e.childItems      = {0x4B1FCFDAu, 0xE7481C10u};
        t.slots.push_back(e);
        return t;
    };

    auto makeBoundSnap = [&](bool refreshed) {
        VehicleInfoSnapshot s{};
        s.inventoryLoaded           = true;
        s.inventoryTruncated        = false;
        s.currentVeh                = kVeh;
        s.targetVeh                 = kVeh;
        s.playerPed                 = {0xAAAAull, 0xBBBBull};
        s.hasPlayerInvId            = true;
        s.playerInvId               = kInvId;
        s.hasActiveCharHash         = true;
        s.activeCharHash            = kCharHashJason;
        s.hasCurrentVehItem         = true;
        s.currentVehItem            = 0x8D3F20DCu;
        s.hasTrackerModItem         = true;
        s.trackerModItem            = 0u;
        s.hasIsStolen               = true;
        s.isStolen                  = false;
        s.entityItemBinding.probed  = true;
        s.entityItemBinding.invId   = kInvId;
        s.entityItemBinding.guidLo  = rotateScriptGuidHalf(kRawLo);
        s.entityItemBinding.guidHi  = rotateScriptGuidHalf(kRawHi);
        s.hasScriptModItems         = true;
        s.scriptModItemCount        = 4u;
        s.scriptModItems            = {0x1111u, 0x2222u, 0x2222u, 0x3333u};
        s.structs.anchorsMatched    = true;
        s.structs.hasInvComp        = true;
        s.structs.invCompBoundKey   = 0x8D3F20DCu;
        s.structs.invCompModCount   = 4u;
        s.structs.invCompModItems   = {0x1111u, 0x2222u, 0x2222u, 0x3333u};
        s.structs.invCompStorageItems = {0x9B13BCEBu, 0x164C49D1u};
        s.hasStoredRegistry         = true;
        s.storedRegistryCount       = 1u;
        StoredVehicleEntryDiag sv{};
        sv.index          = 0u;
        sv.stateId        = kStateId;
        sv.detailedActive = true;
        sv.byte8          = 0xFFu;
        sv.hasRawBytes    = true;
        sv.hasModList     = true;
        // Capacity legitimately stays 6 (pre-strip capacity) while refreshed count drops to 4!
        sv.modCap         = 6u;
        if (refreshed) {
            sv.modCount = 4u;
            sv.modItems = {0x3333u, 0x2222u, 0x1111u, 0x2222u};  // same multiset, different order
        } else {
            sv.modCount = 6u;
            sv.modItems = {0x1111u, 0x2222u, 0x2222u, 0x3333u, kTrackerModLockedA, 0xD1DC22EFu};
        }
        s.storedEntries.push_back(sv);
        InventorySnapshotNode ownNode{};
        ownNode.slotHash        = kSlotIdVehicle0;
        ownNode.itemHash        = 0xFC4E8C1Au;
        ownNode.guidLo          = kRawLo;
        ownNode.guidHi          = kRawHi;
        ownNode.hasVehMeta      = true;
        ownNode.vehMetaWords[6] = kStateId;
        s.vehicleStorageNodes.push_back(ownNode);
        return s;
    };

    // 2. evaluatePreRefreshStoredState: Ready, RetryPending (stolen / unsettled mods), and FailClosed cases
    {
        bool alreadyDetailed = false;
        std::string reason;
        auto pre = makeBoundSnap(/*refreshed=*/false);
        auto tree = makeBoundTree();
        CHECK(evaluatePreRefreshStoredState(pre, tree, kVeh, kInstId, kSlotIdVehicle0, kStateId,
                                            kRawLo, kRawHi, kTrackerModLockedA, alreadyDetailed, reason) ==
              PreRefreshVerdict::Ready);
        CHECK(alreadyDetailed);

        auto stillStolen = pre;
        stillStolen.isStolen = true;
        CHECK(evaluatePreRefreshStoredState(stillStolen, tree, kVeh, kInstId, kSlotIdVehicle0, kStateId,
                                            kRawLo, kRawHi, kTrackerModLockedA, alreadyDetailed, reason) ==
              PreRefreshVerdict::RetryPending);

        auto unsettledMods = pre;
        unsettledMods.scriptModItems.push_back(0xD1DC22EFu);
        unsettledMods.scriptModItemCount = 5u;
        CHECK(evaluatePreRefreshStoredState(unsettledMods, tree, kVeh, kInstId, kSlotIdVehicle0, kStateId,
                                            kRawLo, kRawHi, kTrackerModLockedA, alreadyDetailed, reason) ==
              PreRefreshVerdict::RetryPending);

        auto dupState = pre;
        dupState.storedEntries.push_back(dupState.storedEntries[0]);
        dupState.storedRegistryCount = 2u;
        CHECK(evaluatePreRefreshStoredState(dupState, tree, kVeh, kInstId, kSlotIdVehicle0, kStateId,
                                            kRawLo, kRawHi, kTrackerModLockedA, alreadyDetailed, reason) ==
              PreRefreshVerdict::FailClosed);

        auto conflictRef = pre;
        InventorySnapshotNode other{};
        other.guidLo          = 0x999ull;
        other.guidHi          = 0x888ull;
        other.hasVehMeta      = true;
        other.vehMetaWords[6] = kStateId;
        conflictRef.propertyGarageNodes.push_back(other);
        CHECK(evaluatePreRefreshStoredState(conflictRef, tree, kVeh, kInstId, kSlotIdVehicle0, kStateId,
                                            kRawLo, kRawHi, kTrackerModLockedA, alreadyDetailed, reason) ==
              PreRefreshVerdict::FailClosed);

        auto childTrackerTree = tree;
        childTrackerTree.slots[0].childItems.push_back(kTrackerStorageLockedA);
        CHECK(evaluatePreRefreshStoredState(pre, childTrackerTree, kVeh, kInstId, kSlotIdVehicle0, kStateId,
                                            kRawLo, kRawHi, kTrackerModLockedA, alreadyDetailed, reason) ==
              PreRefreshVerdict::FailClosed);

        // Undetailed state at 50/50 detailed pool -> FailClosed before calling update native
        auto fullPool = pre;
        fullPool.storedEntries[0].detailedActive = false;
        for (uint32_t i = 0u; i < kMaxDetailedStoredVehicleStates; ++i) {
            StoredVehicleEntryDiag d{};
            d.index          = i + 1u;
            d.stateId        = 0x5000u + i;
            d.detailedActive = true;
            fullPool.storedEntries.push_back(d);
        }
        fullPool.storedRegistryCount = static_cast<uint32_t>(fullPool.storedEntries.size());
        CHECK(evaluatePreRefreshStoredState(fullPool, tree, kVeh, kInstId, kSlotIdVehicle0, kStateId,
                                            kRawLo, kRawHi, kTrackerModLockedA, alreadyDetailed, reason) ==
              PreRefreshVerdict::FailClosed);
        CHECK(!alreadyDetailed && reason.find("50/50") != std::string::npos);
    }

    // 3. verifyStoredStatePersistence: pass + every fail-closed negative branch
    {
        auto post = makeBoundSnap(/*refreshed=*/true);
        auto tree = makeBoundTree();
        StoredStatePersistenceCheck chk{};
        CHECK(verifyStoredStatePersistence(post, tree, kVeh, kCharHashJason, kInvId,
                                           kInstId, kSlotIdVehicle0, kStateId, kRawLo, kRawHi,
                                           kTrackerModLockedA, chk));
        CHECK(chk.ok && chk.stateFound && chk.detailedActive &&
              chk.storedModCap == 6u && chk.storedModCount == 4u && chk.liveModCount == 4u);

        // Stale stored list (tracker 0xBCD8A25F still present) -> FAIL
        auto stale = makeBoundSnap(/*refreshed=*/false);
        CHECK(!verifyStoredStatePersistence(stale, tree, kVeh, kCharHashJason, kInvId,
                                            kInstId, kSlotIdVehicle0, kStateId, kRawLo, kRawHi,
                                            kTrackerModLockedA, chk));
        CHECK(!chk.ok && chk.detail.find("tracker") != std::string::npos);

        // Removed street tracker still in stored list -> FAIL
        auto streetStale = post;
        streetStale.storedEntries[0].modItems[0] = 0x3A402C7Eu;
        CHECK(!verifyStoredStatePersistence(streetStale, tree, kVeh, kCharHashJason, kInvId,
                                            kInstId, kSlotIdVehicle0, kStateId, kRawLo, kRawHi,
                                            0x3A402C7Eu, chk));

        // Detailed bit 2 cleared -> FAIL
        auto notDetailed = post;
        notDetailed.storedEntries[0].detailedActive = false;
        CHECK(!verifyStoredStatePersistence(notDetailed, tree, kVeh, kCharHashJason, kInvId,
                                            kInstId, kSlotIdVehicle0, kStateId, kRawLo, kRawHi,
                                            kTrackerModLockedA, chk));

        // Unreadable stored mod list -> FAIL
        auto unreadMods = post;
        unreadMods.storedEntries[0].hasModList = false;
        CHECK(!verifyStoredStatePersistence(unreadMods, tree, kVeh, kCharHashJason, kInvId,
                                            kInstId, kSlotIdVehicle0, kStateId, kRawLo, kRawHi,
                                            kTrackerModLockedA, chk));

        // Same count (4) but different multiplicity ({1,1,2,3} vs {1,2,2,3}) -> FAIL
        auto badMultiset = post;
        badMultiset.storedEntries[0].modItems = {0x1111u, 0x1111u, 0x2222u, 0x3333u};
        CHECK(!verifyStoredStatePersistence(badMultiset, tree, kVeh, kCharHashJason, kInvId,
                                            kInstId, kSlotIdVehicle0, kStateId, kRawLo, kRawHi,
                                            kTrackerModLockedA, chk));

        // Locked storage key still in live invCompStorageItems -> FAIL
        auto badStorage = post;
        badStorage.structs.invCompStorageItems.push_back(kTrackerStorageLockedA);
        CHECK(!verifyStoredStatePersistence(badStorage, tree, kVeh, kCharHashJason, kInvId,
                                            kInstId, kSlotIdVehicle0, kStateId, kRawLo, kRawHi,
                                            kTrackerModLockedA, chk));

        // Locked storage key B still in inventory slot children -> FAIL
        auto badChildTree = tree;
        badChildTree.slots[0].childItems.push_back(kTrackerStorageLockedB);
        CHECK(!verifyStoredStatePersistence(post, badChildTree, kVeh, kCharHashJason, kInvId,
                                            kInstId, kSlotIdVehicle0, kStateId, kRawLo, kRawHi,
                                            kTrackerModLockedB, chk));

        // isStolen still true after refresh -> FAIL
        auto badStolen = post;
        badStolen.isStolen = true;
        CHECK(!verifyStoredStatePersistence(badStolen, tree, kVeh, kCharHashJason, kInvId,
                                            kInstId, kSlotIdVehicle0, kStateId, kRawLo, kRawHi,
                                            kTrackerModLockedA, chk));

        // Binding changed after refresh -> FAIL
        auto badBind = post;
        badBind.entityItemBinding.guidHi ^= 1ull;
        CHECK(!verifyStoredStatePersistence(badBind, tree, kVeh, kCharHashJason, kInvId,
                                            kInstId, kSlotIdVehicle0, kStateId, kRawLo, kRawHi,
                                            kTrackerModLockedA, chk));
    }

    // 4. Toast mapping & report formatting for persistence failures
    CHECK(shortRegRefusalToast("Registration bound but persistence unverified (stale). Do NOT save. Reload backup.", true) ==
          "Do NOT save - reload backup");
    {
        pns_dev::GamePnsDevRegSession ds{};
        ds.storedStateRefreshCalled = true;
        ds.storedStateRefreshOk     = true;
        ds.storedStateVerified      = true;
        ds.storedStateDetailedAfter = true;
        ds.storedStateModCap        = 155u;
        ds.storedStateModCount      = 153u;
        ds.storedStateLiveModCount  = 153u;
        ds.storedStateDetail        = "ok";
        const std::string rep = pns_dev::formatDevRegReport(ds);
        CHECK(rep.find("storedStateRefresh: called=1 ok=1 verified=1 detailed=1 storedMods=153/155 liveMods=153") !=
              std::string::npos);
    }

    // 5. Verify exact 4-cell native ABI of VEHICLE::_UPDATE_KEPT_VEHICLE_STATE (0x2D38D84FA78DE555)
    //    and preflight refusal when VEHICLE::_UPDATE_KEPT_VEHICLE_STATE fails resolution
    {
        struct AbiCap {
            bool rejectUpdateResolve = false;
            int  updateCalls         = 0;
            uint32_t lastArgc        = 0u;
            uint64_t lastArgs[4]{};
        };
        static AbiCap g_cap{};
        g_cap = {};

        vise_host_api_v1 h{};
        h.size      = sizeof(h);
        h.abi_major = VISE_ABI_MAJOR;
        h.abi_minor = VISE_ABI_MINOR;
        h.query_capability = [](void*, vise_str_view_t cap, int32_t* out) -> vise_status_t {
            *out = (std::string_view(cap.data ? cap.data : "", cap.len) == "natives") ? 1 : 0;
            return VISE_OK;
        };
        h.resolve_native_name = [](void*, vise_str_view_t name, uint64_t* out) -> vise_status_t {
            const std::string_view sv(name.data ? name.data : "", name.len);
            if (sv == "VEHICLE::_UPDATE_KEPT_VEHICLE_STATE") {
                if (g_cap.rejectUpdateResolve) {
                    *out = 0xDEADBEEFull;  // mismatch forces resolveExact() false
                    return VISE_OK;
                }
                *out = kNatVehUpdateKeptState;
                return VISE_OK;
            }
            return VISE_ERR_NOT_FOUND;
        };
        h.invoke_native = [](void*, uint64_t nativeId, vise_native_ctx_v1* ctx) -> vise_status_t {
            ctx->return_count = 1u;
            ctx->returns[0]   = 0ull;
            if (nativeId == kNatVehUpdateKeptState) {
                ++g_cap.updateCalls;
                g_cap.lastArgc = ctx->arg_count;
                for (uint32_t i = 0u; i < 4u && i < ctx->arg_count; ++i) {
                    g_cap.lastArgs[i] = ctx->args[i];
                }
                ctx->returns[0] = 1ull;
            }
            return VISE_OK;
        };

        // When VEHICLE::_UPDATE_KEPT_VEHICLE_STATE mismatches, BOTH controllers refuse pre-mutation!
        g_cap.rejectUpdateResolve = true;
        mm::TargetImageMatch tgt{};
        tgt.coreMatched = tgt.matched = tgt.unlockMatched =
            tgt.vehicleDiagMatched = tgt.vehicleRegMatched = tgt.scriptVmMatched = true;
        auto snap = makeBoundSnap(/*refreshed=*/false);
        auto tree = makeBoundTree();
        tree.slots[0].found = false;
        std::string fb;

        GamePnsRegController pnsCtrl(&h);
        CHECK(!pnsCtrl.beginRegistration(tgt, snap, &tree, false, false, 1000u, fb));
        CHECK(fb.find("persistence natives unavailable") != std::string::npos);

        pns_dev::GamePnsDevRegController devCtrl(&h);
        CHECK(!devCtrl.beginRegistration(tgt, snap, &tree, false, false, 1000u, fb));
        CHECK(fb.find("persistence natives unavailable") != std::string::npos);

        // When resolved cleanly, callUpdateKeptVehicleState sends exact 4-cell ABI args [veh.lo, veh.hi, stateId, 1]
        g_cap.rejectUpdateResolve = false;
        GamePnsRegController okCtrl(&h);
        okCtrl.ensureProbed();
        bool updated = false;
        CHECK(okCtrl.callUpdateKeptVehicleState(kVeh, kStateId, true, updated) && updated);
        CHECK(g_cap.updateCalls == 1 && g_cap.lastArgc == 4u &&
              g_cap.lastArgs[0] == kVeh.lo && g_cap.lastArgs[1] == kVeh.hi &&
              g_cap.lastArgs[2] == static_cast<uint64_t>(kStateId) && g_cap.lastArgs[3] == 1ull);
    }
}

} // namespace

int main(int argc, char** argv) {
    // `kuro_tests --check-ini <file>`: strict-parse one INI file. The build runs it on the shipped
    // KuroMDRenu.ini, because menu toggles are saved into that file and a typo there would turn every
    // save into a refusal.
    if (argc == 3 && std::strcmp(argv[1], "--check-ini") == 0) {
        kuro::KuroConfig cfg{};
        std::string err;
        if (kuro::loadUnifiedConfigFile(std::filesystem::path(argv[2]), cfg, &err)) {
            std::cout << "INI PASS " << argv[2] << '\n';
            return EXIT_SUCCESS;
        }
        std::cerr << "INI FAIL " << argv[2] << ": " << err << '\n';
        return EXIT_FAILURE;
    }

    testForcedManagerWitnesses();
    testNativeDevRegSandbox();
    testMenuActionGuard();
    testMenuInputRelease();
    testModel();
    testServiceAndRevisedStoryLockScope();
    testPlayerControlMenuGatingAndSafeToggle();
    testLazyProbeAndCutsceneFailClosed();
    testSplitTargetIdentity();
    testLegacyCoexistence();
    testUnifiedConfig();
    testReloadMergePreservesLiveToggles();
    testUnifiedConfigPersistenceText();
    testUnifiedConfigPersistenceFiles();
    testUnifiedConfigWatcher();
    // Disabled (redundant with VISE): uncomment when restoring Criminal Profile.
    // testCriminalLockCapture();
    testMenuTogglePersistence();
    testOverlayPolicyAndTopLeftGeometry();
    testNearRelayOnlyDetourPolicy();
    testCameraFixRequiresInstalledDetour();
    testHotwireAndUnlocks();
    testPlayerControlVehiclePrioritySemantics();
    testDevModeAndCameraDiagnostics();
    testPlayerControlActivateHoldAndToggle();
    testRollingCameraAutoGrab();
    testCameraContextCensus();
    testCameraFixV02ConfigRingAndContextFormat();
    testVehicleInfoDumpAndSplitTier();
    testExperimentalVehicleRegistration();
    testWin98UiOverhaulHelpers();
    testCriminalProfileSyncAndClarity();
    testVise05VehicleDiagAndPaynSprayObserver();
    testVise052Abi16HooksGating();
    testVehicleRegV3TrackerModsAndDiagUpgrades();
    testVehicleDiagV5AndPaynSprayV3();
    testVehicleRegV5DeepTraceParity();
    testVehicleRegGamePnsAlt();
    testPr28BindingClassifierVmGuardsAndToastFix();
    testVise122AndLiquorWormNativeCompat();
    testStoredVehicleStateRefreshAndPersistence();
    std::cout << checks << " checks, " << failures << " failures\n";
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
