#pragma once

#include "config.h"
#include "menu_model.h"
#include "../sdk/vise/vise.h"
#include "target_image.h"

#include <memory>
#include <string>

namespace kuro {

class IGameBridge {
public:
    virtual ~IGameBridge() = default;
    virtual bool ensureProbed() { return true; }
    virtual bool isProbed() const { return true; }
    virtual bool readStory(StoryState& out) = 0;
    virtual bool readCharacter(int index, CharacterView& out) = 0;
    virtual bool writeCharacter(int index, int profile, float score, bool setProfile, bool setScore, int condition) = 0;
    virtual bool readFocus(bool& enabled, float& meter) = 0;
    virtual bool chargeFocus(bool requireStoryEnabled) = 0;
    virtual bool hotwireAvailable() const { return false; }
    virtual bool bypassVehicleHotwire(bool& inVehicleOut) {
        inVehicleOut = false;
        return false;
    }
    virtual void showHint(const std::string&) {}
};

// Optional submodule host interface used by FeatureService so integrated PlayerControl,
// CameraFix, and unified config reload are fully testable without a live game host.
class IIntegratedSubmodules {
public:
    virtual ~IIntegratedSubmodules() = default;

    virtual PlayerControlView queryPlayerControlView() = 0;
    virtual bool togglePlayerControl(std::string& feedbackOut) = 0;
    virtual bool togglePlayerControlVehicle(std::string& feedbackOut) = 0;
    virtual bool togglePlayerControlActivateMode(std::string& feedbackOut) {
        feedbackOut = "PlayerControl activate mode unavailable";
        return false;
    }
    virtual bool togglePlayerControlReleaseMode(std::string& feedbackOut) = 0;

    virtual CameraFixView queryCameraFixView(bool storyLock, bool storyBlocked) = 0;
    virtual bool toggleCameraFix(std::string& feedbackOut) = 0;
    virtual bool toggleCameraFixSuppressVehicle(std::string& feedbackOut) = 0;
    virtual bool toggleCameraFixSuppressCombat(std::string& feedbackOut) {
        feedbackOut = "CameraFix combat killcam toggle unavailable";
        return false;
    }
    virtual bool toggleCameraFixExitCinematics(std::string& feedbackOut) = 0;
    virtual bool toggleCameraFixDiagnostics(std::string& feedbackOut) = 0;

    virtual RestrictedAreasView queryRestrictedAreasView(bool storyBlocked) {
        RestrictedAreasView v{};
        v.blockedByStory = storyBlocked;
        return v;
    }
    virtual bool toggleRestrictedAreas(std::string& feedbackOut) {
        feedbackOut = "Restricted Areas unavailable";
        return false;
    }
    virtual bool toggleRestrictedUseWeapons(std::string& feedbackOut) {
        feedbackOut = "Restricted Areas unavailable";
        return false;
    }
    virtual bool toggleRestrictedAttackAnyone(std::string& feedbackOut) {
        feedbackOut = "Restricted Areas unavailable";
        return false;
    }
    virtual bool toggleRestrictedSpareStory(std::string& feedbackOut) {
        feedbackOut = "Restricted Areas unavailable";
        return false;
    }
    virtual bool toggleRestrictedStealCars(std::string& feedbackOut) {
        feedbackOut = "Restricted Areas unavailable";
        return false;
    }

    virtual void onStoryLockChanged(bool storyLock) = 0;
    virtual bool reloadUnifiedConfig(std::string& feedbackOut) = 0;

    // A persisted menu toggle just changed. The host writes that one setting back to KuroMDRenu.ini
    // (see kuro::saveUnifiedConfigSetting) and returns false when the file could not be saved.
    virtual bool persistMenuSetting(kuro::PersistedSetting) { return true; }

    virtual ToolsUnlocksView queryToolsUnlocksView(bool hotwireAvailable) {
        ToolsUnlocksView v{};
        v.hotwireAvailable = hotwireAvailable;
        return v;
    }
    virtual bool unlockBankAccount(std::string& feedbackOut) {
        feedbackOut = "Bank unlock unavailable";
        return false;
    }
    virtual bool unlockWorkshops(std::string& feedbackOut) {
        feedbackOut = "Unlock manager unavailable";
        return false;
    }
    virtual bool toggleUnlockPollRecord(std::string& feedbackOut) {
        feedbackOut = "Unlock poll observer unavailable";
        return false;
    }
    virtual bool dumpUnlockSnapshot(std::string& feedbackOut) {
        feedbackOut = "Unlock manager unavailable";
        return false;
    }
    virtual bool dumpVehicleInfo(std::string& feedbackOut) {
        feedbackOut = "Vehicle diagnostics unavailable";
        return false;
    }
    virtual bool registerCurrentVehiclePns(std::string& feedbackOut) {
        feedbackOut = "Register Current Car unavailable";
        return false;
    }
    virtual bool registerCurrentVehiclePnsDev(std::string& feedbackOut) {
        feedbackOut = "Register High-End Car unavailable";
        return false;
    }
    virtual bool togglePaynSprayObserver(std::string& feedbackOut) {
        feedbackOut = "Pay 'n' Spray observer unavailable";
        return false;
    }
    virtual bool triggerPhoneTraceGrab(std::string& feedbackOut) {
        feedbackOut = "Phone trace grabber unavailable";
        return false;
    }
    virtual bool togglePhoneAutoGrab(std::string& feedbackOut) {
        feedbackOut = "Phone auto-grab unavailable";
        return false;
    }
    virtual bool triggerCombatTraceGrab(std::string& feedbackOut) {
        feedbackOut = "Combat trace V2 grabber unavailable";
        return false;
    }
    virtual bool toggleCombatAutoGrab(std::string& feedbackOut) {
        feedbackOut = "Combat auto-grab unavailable";
        return false;
    }
    virtual bool togglePhoneDnd(std::string& feedbackOut) {
        feedbackOut = "Do Not Disturb (v3) unavailable";
        return false;
    }
    virtual bool queryDevMode() const noexcept { return false; }
    virtual bool queryCameraTraceEnabled() const noexcept { return false; }
    virtual bool queryPaynSprayTraceEnabled() const noexcept { return false; }
    virtual bool queryPhoneTraceEnabled() const noexcept { return false; }
    virtual bool queryCombatTraceEnabled() const noexcept { return false; }
    virtual bool queryUnlockTraceEnabled() const noexcept { return false; }
    virtual bool queryVehicleDiagEnabled() const noexcept { return false; }
    virtual bool dumpCameraSnapshot(std::string& feedbackOut) {
        feedbackOut = "Camera diagnostics unavailable";
        return false;
    }
    virtual bool toggleCameraTraceRecord(std::string& feedbackOut) {
        feedbackOut = "Camera trace observer unavailable";
        return false;
    }
    virtual bool toggleCameraAutoGrab(std::string& feedbackOut) {
        feedbackOut = "Camera auto-grab unavailable";
        return false;
    }

    virtual SavedVehiclesView querySavedVehiclesView() {
        return SavedVehiclesView{};
    }
    virtual bool beginSaveVehicleCapture(std::string& suggestedNameOut, std::string& feedbackOut) {
        suggestedNameOut.clear();
        feedbackOut = "Saved Vehicles unavailable";
        return false;
    }
    virtual bool commitSaveVehicleCapture(const std::string&, std::string& savedNameOut, std::string& feedbackOut) {
        savedNameOut.clear();
        feedbackOut = "Saved Vehicles unavailable";
        return false;
    }
    virtual void cancelSaveVehicleCapture() {}
    virtual bool renameSavedVehicle(const std::string&, const std::string&, std::string& finalNameOut, std::string& feedbackOut) {
        finalNameOut.clear();
        feedbackOut = "Saved Vehicles unavailable";
        return false;
    }
    virtual bool saveCurrentVehicle(std::string& savedNameOut, std::string& feedbackOut) {
        savedNameOut.clear();
        feedbackOut = "Saved Vehicles unavailable";
        return false;
    }
    virtual bool spawnSavedVehicle(const std::string&, bool, std::string& feedbackOut) {
        feedbackOut = "Saved Vehicles unavailable";
        return false;
    }
    virtual bool applySavedVehicleToCurrent(const std::string&, bool, std::string& feedbackOut) {
        feedbackOut = "Saved Vehicles unavailable";
        return false;
    }
    virtual bool overwriteSavedVehicle(const std::string&, std::string& feedbackOut) {
        feedbackOut = "Saved Vehicles unavailable";
        return false;
    }
    virtual bool deleteSavedVehicle(const std::string&, std::string& feedbackOut) {
        feedbackOut = "Saved Vehicles unavailable";
        return false;
    }
    virtual bool addMoreSavedVehicleSlots(std::string& feedbackOut) {
        feedbackOut = "Saved Vehicles unavailable";
        return false;
    }
};

// Creates a VISE game bridge WITHOUT probing natives eagerly during VISE_PLUGIN_ENTRY.
// Call ensureProbed() on the first live script tick where host.has_natives() is true.
std::unique_ptr<IGameBridge> makeViseGameBridge(const vise_host_api_v1* host, const mm::TargetImageMatch& target);

class FeatureService {
public:
    explicit FeatureService(IGameBridge& bridge, IIntegratedSubmodules* submodules = nullptr)
        : bridge_(bridge), submodules_(submodules) {}

    FeatureView snapshot();
    void apply(const MenuAction& action, MenuModel& model);
    void tick(double nowSeconds, bool playerPresent = true);

    bool storyLock() const noexcept { return storyLock_; }
    bool isStoryBlocked() { return storyBlocked(); }
    [[nodiscard]] bool characterLock(int index) const noexcept {
        return index >= 0 && index < kCharacterCount && locks_[index];
    }
    // Boot and reload seed only the switch. Never carry a pinned value across a reseed.
    void setCharacterLock(int index, bool locked) noexcept {
        if (index < 0 || index >= kCharacterCount) return;
        locks_[index] = locked;
        lockKnown_[index] = false;
    }

    // Unlimited Focus is a persisted menu setting: the host seeds it from KuroMDRenu.ini at boot and
    // on reload; the menu toggle flips it here.
    [[nodiscard]] bool unlimitedFocus() const noexcept { return unlimitedFocus_; }
    void setUnlimitedFocus(bool on) noexcept { unlimitedFocus_ = on; }

private:
    bool storyBlocked();
    void captureLock(int index);

    IGameBridge& bridge_;
    IIntegratedSubmodules* submodules_ = nullptr;
    std::array<bool, kCharacterCount> locks_{};
    std::array<float, kCharacterCount> lockScore_{};
    std::array<int, kCharacterCount> lockCondition_{};
    std::array<bool, kCharacterCount> lockKnown_{};
    bool unlimitedFocus_ = false;
    bool storyLock_ = true; // Default ON, session-only, gates ONLY Criminal Profile & CameraFix
    double nextFocusCharge_ = 0.0;
    double lastLockTick_ = -1.0;
    double nextLockCheck_ = 0.0;
};

} // namespace kuro
