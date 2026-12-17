#pragma once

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

    virtual void onStoryLockChanged(bool storyLock) = 0;
    virtual bool reloadUnifiedConfig(std::string& feedbackOut) = 0;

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
    virtual bool registerCurrentVehicle(std::string& feedbackOut) {
        feedbackOut = "Experimental vehicle registration unavailable";
        return false;
    }
    virtual bool registerCurrentVehiclePns(std::string& feedbackOut) {
        feedbackOut = "Alternate Game PnS vehicle registration unavailable";
        return false;
    }
    virtual bool togglePaynSprayObserver(std::string& feedbackOut) {
        feedbackOut = "Pay 'n' Spray observer unavailable";
        return false;
    }
    virtual bool queryDevMode() const noexcept { return false; }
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
    void tick(double nowSeconds);

    bool storyLock() const noexcept { return storyLock_; }
    bool isStoryBlocked() { return storyBlocked(); }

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
    double nextLockCheck_ = 0.0;
};

} // namespace kuro
