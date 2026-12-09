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
};

// Optional submodule host interface used by FeatureService so integrated PlayerControl,
// CameraFix, and unified config reload are fully testable without a live game host.
class IIntegratedSubmodules {
public:
    virtual ~IIntegratedSubmodules() = default;

    virtual PlayerControlView queryPlayerControlView() = 0;
    virtual bool togglePlayerControl(std::string& feedbackOut) = 0;
    virtual bool togglePlayerControlVehicle(std::string& feedbackOut) = 0;
    virtual bool togglePlayerControlReleaseMode(std::string& feedbackOut) = 0;

    virtual CameraFixView queryCameraFixView(bool storyLock, bool storyBlocked) = 0;
    virtual bool toggleCameraFix(std::string& feedbackOut) = 0;
    virtual bool toggleCameraFixSuppressVehicle(std::string& feedbackOut) = 0;
    virtual bool toggleCameraFixExitCinematics(std::string& feedbackOut) = 0;
    virtual bool toggleCameraFixDiagnostics(std::string& feedbackOut) = 0;

    virtual void onStoryLockChanged(bool storyLock) = 0;
    virtual bool reloadUnifiedConfig(std::string& feedbackOut) = 0;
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
