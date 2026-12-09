#include "game_bridge.h"

#include <algorithm>
#include <cmath>

namespace kuro {

FeatureView FeatureService::snapshot() {
    FeatureView out;
    (void)bridge_.readStory(out.story);
    out.storyLock = storyLock_;
    // Story Lock gates ONLY CameraFix and Criminal Profile writes during mission/cutscene/unknown state.
    out.storyBlocked = storyLock_ && (!out.story.known || out.story.mission || out.story.cutscene);

    out.criminalAvailable = false;
    for (int i = 0; i < kCharacterCount; ++i) {
        CharacterView c;
        if (bridge_.readCharacter(i, c)) out.criminalAvailable = true;
        c.locked = locks_[i];
        out.characters[i] = c;
    }
    out.focusAvailable = bridge_.readFocus(out.focusEnabled, out.focusMeter);
    out.unlimitedFocus = unlimitedFocus_;

    if (submodules_) {
        out.playerControl = submodules_->queryPlayerControlView();
        out.cameraFix     = submodules_->queryCameraFixView(out.storyLock, out.storyBlocked);
    }

    if (out.storyBlocked) {
        out.status = !out.story.known
            ? "Story Lock: story state unknown (Criminal & CameraFix blocked)"
            : (out.story.mission
                   ? "Story Lock: mission active (Criminal & CameraFix blocked)"
                   : "Story Lock: cutscene active (Criminal & CameraFix blocked)");
    } else if (!out.storyLock) {
        out.status = "Story Lock: OFF (session-only)";
    } else if (!bridge_.isProbed()) {
        out.status = "Standby: waiting for live VISE natives";
    } else {
        out.status = "Story Lock: ON (free roam)";
    }
    return out;
}

void FeatureService::apply(const MenuAction& action, MenuModel& model) {
    // Only Criminal Profile writes are gated by Story Lock here.
    // Focus, PlayerControl, Story Lock toggle, CameraFix policy toggles, and Reload Config are NEVER blocked here
    // (CameraFix enforcement itself obeys Story Lock dynamically via Blocked status / FreeRoam scope).
    const bool isCriminalWrite =
        action.type == ActionType::SetProfile ||
        action.type == ActionType::SetScore ||
        action.type == ActionType::ToggleLock;
    if (isCriminalWrite && storyBlocked()) {
        model.setFeedback("Story Lock blocked Criminal Profile change: mission/cutscene active or state unknown");
        return;
    }

    switch (action.type) {
    case ActionType::SetProfile: {
        if (action.character < 0 || action.character >= kCharacterCount) return;
        const int profile = std::clamp(action.index, 0, kProfileCount - 1);
        const float score = profile == 4 ? 0.0f : (profile == 0 ? 0.0f : profile == 1 ? -26.0f : profile == 2 ? -56.0f : -85.0f);
        if (bridge_.writeCharacter(action.character, profile, score, true, profile != 4, 0)) {
            model.setFeedback(std::string(action.character == 0 ? "Jason" : "Lucia") + " profile set to " + MenuModel::profileName(profile));
            captureLock(action.character);
        } else {
            model.setFeedback("The game did not accept that profile change");
        }
        break;
    }
    case ActionType::SetScore: {
        if (action.character < 0 || action.character >= kCharacterCount) return;
        const float score = MenuModel::clampScore(action.value);
        if (bridge_.writeCharacter(action.character, MenuModel::profileFromScore(score), score, false, true, 0)) {
            model.setFeedback("Score set to " + std::to_string(static_cast<int>(score)));
            captureLock(action.character);
        } else {
            model.setFeedback("The game did not accept that score change");
        }
        break;
    }
    case ActionType::ToggleLock:
        if (action.character >= 0 && action.character < kCharacterCount) {
            locks_[action.character] = !locks_[action.character];
            captureLock(action.character);
            model.setFeedback(locks_[action.character] ? "Profile lock enabled" : "Profile lock disabled");
        }
        break;
    case ActionType::ToggleUnlimitedFocus:
        unlimitedFocus_ = !unlimitedFocus_;
        model.setFeedback(unlimitedFocus_
                              ? "Unlimited Focus enabled (respects story Focus unlock)"
                              : "Unlimited Focus disabled");
        break;
    case ActionType::RefillFocus:
        // Focus is independent of mission/cutscene Story Lock, but ALWAYS keeps its intrinsic
        // IS_SPECIAL_ABILITY_ENABLED guard (requireStoryEnabled = true).
        model.setFeedback(bridge_.chargeFocus(true)
                              ? "Focus refilled"
                              : "Focus is off (story-disabled) or unavailable");
        break;
    case ActionType::ToggleStoryLock:
        storyLock_ = !storyLock_;
        if (submodules_) {
            submodules_->onStoryLockChanged(storyLock_);
        }
        model.setFeedback(storyLock_
                              ? "Story Lock ON: CameraFix & Criminal Profile pause in missions/cutscenes"
                              : "Story Lock OFF (session-only): CameraFix & Criminal Profile ignore mission/cutscene lock");
        break;
    case ActionType::TogglePlayerControl:
        if (submodules_) {
            std::string fb;
            (void)submodules_->togglePlayerControl(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::TogglePlayerControlVehicle:
        if (submodules_) {
            std::string fb;
            (void)submodules_->togglePlayerControlVehicle(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::TogglePlayerControlReleaseMode:
        if (submodules_) {
            std::string fb;
            (void)submodules_->togglePlayerControlReleaseMode(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ToggleCameraFix:
        if (submodules_) {
            std::string fb;
            (void)submodules_->toggleCameraFix(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ToggleCameraFixSuppressVehicle:
        if (submodules_) {
            std::string fb;
            (void)submodules_->toggleCameraFixSuppressVehicle(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ToggleCameraFixExitCinematics:
        if (submodules_) {
            std::string fb;
            (void)submodules_->toggleCameraFixExitCinematics(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ToggleCameraFixDiagnostics:
        if (submodules_) {
            std::string fb;
            (void)submodules_->toggleCameraFixDiagnostics(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ReloadConfig:
        if (submodules_) {
            std::string fb;
            (void)submodules_->reloadUnifiedConfig(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    default:
        break;
    }
}

void FeatureService::captureLock(int index) {
    if (index < 0 || index >= kCharacterCount || !locks_[index]) return;
    CharacterView now;
    if (bridge_.readCharacter(index, now)) {
        lockScore_[index] = now.score;
        lockCondition_[index] = now.condition;
        lockKnown_[index] = true;
    }
}

bool FeatureService::storyBlocked() {
    if (!storyLock_) return false;
    StoryState state;
    if (!bridge_.readStory(state)) return true;
    return !state.known || state.mission || state.cutscene;
}

void FeatureService::tick(double nowSeconds) {
    // Focus is independent of mission/cutscene Story Lock, while ALWAYS keeping its intrinsic
    // IS_SPECIAL_ABILITY_ENABLED guard (requireStoryEnabled = true).
    if (unlimitedFocus_ && nowSeconds >= nextFocusCharge_) {
        nextFocusCharge_ = nowSeconds + 0.25;
        (void)bridge_.chargeFocus(true);
    }

    // Criminal Profile lock enforcement IS gated by Story Lock.
    if (storyBlocked()) return;
    if (nowSeconds < nextLockCheck_) return;
    nextLockCheck_ = nowSeconds + 1.0;
    for (int i = 0; i < kCharacterCount; ++i) {
        if (!locks_[i] || !lockKnown_[i]) continue;
        CharacterView now;
        if (!bridge_.readCharacter(i, now)) continue;
        if (now.condition != lockCondition_[i] || std::fabs(now.score - lockScore_[i]) >= 0.5f) {
            const int profile = lockCondition_[i] == 3 ? 4 : MenuModel::profileFromScore(lockScore_[i]);
            const float score = profile == 4 ? 0.0f : lockScore_[i];
            if (bridge_.writeCharacter(i, profile, score, true, profile != 4, lockCondition_[i])) {
                CharacterView check;
                lockKnown_[i] = bridge_.readCharacter(i, check) &&
                                check.condition == lockCondition_[i] &&
                                std::fabs(check.score - lockScore_[i]) < 0.5f;
            } else {
                lockKnown_[i] = false;
            }
        }
    }
}

} // namespace kuro
