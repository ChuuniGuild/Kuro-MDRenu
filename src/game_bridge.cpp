#include "game_bridge.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>

namespace kuro {

FeatureView FeatureService::snapshot() {
    FeatureView out;
    (void)bridge_.readStory(out.story);
    out.storyLock = storyLock_;
    // Story Lock gates ONLY CameraFix and Criminal Profile writes during mission/cutscene/unknown state.
    out.storyBlocked = storyLock_ && (!out.story.known || out.story.mission || out.story.cutscene);

    out.criminalAvailable = false;
    // Disabled (redundant with VISE): uncomment to restore Criminal Profile live reads.
    /*
    for (int i = 0; i < kCharacterCount; ++i) {
        CharacterView c;
        if (bridge_.readCharacter(i, c)) out.criminalAvailable = true;
        else lockKnown_[i] = false;
        c.locked = locks_[i];
        out.characters[i] = c;
    }
    */
    out.focusAvailable = bridge_.readFocus(out.focusEnabled, out.focusMeter);
    out.unlimitedFocus = unlimitedFocus_;

    if (submodules_) {
        out.devMode         = submodules_->queryDevMode();
        out.playerControl   = submodules_->queryPlayerControlView();
        out.cameraFix       = submodules_->queryCameraFixView(out.storyLock, out.storyBlocked);
        // Disabled (redundant with VISE): uncomment to restore No Restricted Areas view.
        // out.restrictedAreas = submodules_->queryRestrictedAreasView(out.storyBlocked);
        out.savedVehicles   = submodules_->querySavedVehiclesView();
        out.toolsUnlocks    = submodules_->queryToolsUnlocksView(bridge_.hotwireAvailable());
    } else {
        out.toolsUnlocks.hotwireAvailable = bridge_.hotwireAvailable();
    }

    if (out.storyBlocked) {
        out.status = !out.story.known
            ? "Story Lock: story state unknown (No Forced Cam & Unlocks blocked)"
            : (out.story.mission
                   ? "Story Lock: mission active (No Forced Cam & Unlocks blocked)"
                   : "Story Lock: cutscene active (No Forced Cam & Unlocks blocked)");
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
    if (action.type == ActionType::UnlockBankAccount && storyBlocked()) {
        model.setFeedback("Story Lock blocked Bank Unlock: mission/cutscene active or state unknown");
        return;
    }
    if (action.type == ActionType::UnlockWorkshops && storyBlocked()) {
        model.setFeedback("Story Lock blocked Workshop Unlock: mission/cutscene active or state unknown");
        return;
    }

    const bool isDevOnlyAction =
        action.type == ActionType::ToggleUnlockPollRecord ||
        action.type == ActionType::DumpUnlockSnapshot ||
        action.type == ActionType::DumpVehicleInfo ||
        action.type == ActionType::TogglePaynSprayObserver ||
        action.type == ActionType::TriggerPhoneTraceGrab ||
        action.type == ActionType::TogglePhoneAutoGrab ||
        action.type == ActionType::TriggerCombatTraceGrab ||
        action.type == ActionType::ToggleCombatAutoGrab ||
        action.type == ActionType::DumpCameraSnapshot ||
        action.type == ActionType::ToggleCameraTraceRecord ||
        action.type == ActionType::ToggleCameraAutoGrab;
    if (isDevOnlyAction && (!submodules_ || !submodules_->queryDevMode())) {
        model.setFeedback("Enable DevMode = true in KuroMDRenu.ini to use DevMode tools");
        return;
    }
    if ((action.type == ActionType::ToggleUnlockPollRecord ||
         action.type == ActionType::DumpUnlockSnapshot) &&
        !submodules_->queryUnlockTraceEnabled()) {
        model.setFeedback("Enable unlockTraceEnabled = true under [General] in KuroMDRenu.ini");
        return;
    }
    if (action.type == ActionType::DumpVehicleInfo && !submodules_->queryVehicleDiagEnabled()) {
        model.setFeedback("Enable vehicleDiagEnabled = true under [General] in KuroMDRenu.ini");
        return;
    }
    if (action.type == ActionType::TogglePaynSprayObserver && !submodules_->queryPaynSprayTraceEnabled()) {
        model.setFeedback("Enable paynSprayTraceEnabled = true under [General] in KuroMDRenu.ini");
        return;
    }
    if ((action.type == ActionType::TriggerPhoneTraceGrab ||
         action.type == ActionType::TogglePhoneAutoGrab) &&
        !submodules_->queryPhoneTraceEnabled()) {
        model.setFeedback("Enable phoneTraceEnabled = true under [General] in KuroMDRenu.ini and restart");
        return;
    }
    if ((action.type == ActionType::TriggerCombatTraceGrab ||
         action.type == ActionType::ToggleCombatAutoGrab) &&
        !submodules_->queryCombatTraceEnabled()) {
        model.setFeedback("Enable combatTraceEnabled = true under [General] in KuroMDRenu.ini and restart");
        return;
    }
    if ((action.type == ActionType::DumpCameraSnapshot ||
         action.type == ActionType::ToggleCameraTraceRecord ||
         action.type == ActionType::ToggleCameraAutoGrab) &&
        !submodules_->queryCameraTraceEnabled()) {
        model.setFeedback("Enable cameraTraceEnabled = true under [General] in KuroMDRenu.ini");
        return;
    }
    if ((action.type == ActionType::RegisterCurrentVehiclePns ||
         action.type == ActionType::RegisterCurrentVehiclePnsDev) && storyBlocked()) {
        model.setFeedback(action.type == ActionType::RegisterCurrentVehiclePnsDev
            ? "Story Lock blocked Register High-End Car: mission/cutscene active or state unknown"
            : "Story Lock blocked Register Current Car: mission/cutscene active or state unknown");
        return;
    }
    if ((action.type == ActionType::SpawnSavedVehicle ||
         action.type == ActionType::ApplySavedVehicleToCurrent) && storyBlocked()) {
        model.setFeedback(action.type == ActionType::ApplySavedVehicleToCurrent
            ? "Story Lock blocked applying saved vehicle parts: mission/cutscene active or state unknown"
            : "Story Lock blocked Saved Vehicle spawn: mission/cutscene active or state unknown");
        return;
    }

    // Persisted menu settings: when one of these toggles takes effect, the host writes that one setting
    // back to KuroMDRenu.ini right away. Story Lock, Reload Config, Refill Focus, and one-shot tools never save.
    const std::optional<PersistedSetting> persisted = persistedSettingFor(action.type, action.character);
    bool settingChanged = false;

    switch (action.type) {
    case ActionType::SetProfile: {
        if (action.character < 0 || action.character >= kCharacterCount) return;
        const int profile = std::clamp(action.index, 0, kProfileCount - 1);
        const float score = MenuModel::presetScoreForProfile(profile);
        if (bridge_.writeCharacter(action.character, profile, score, true, profile != 4, 0)) {
            CharacterView after{};
            const bool readOk = bridge_.readCharacter(action.character, after);
            if (readOk) {
                model.profilePick[action.character]  = after.profile;
                model.scorePick[action.character]    = MenuModel::clampScore(std::round(after.score));
                model.profileKnown[action.character] = true;
            } else {
                model.profilePick[action.character] = profile;
                if (profile != 4) model.scorePick[action.character] = score;
                model.profileKnown[action.character] = false;
            }
            const int shownScore = static_cast<int>(model.scorePick[action.character]);
            const std::string who = (action.character == 0) ? "Jason" : "Lucia";
            if (profile == 4) {
                model.setFeedback(who + " set to Irredeemable (condition 3 override; score " +
                                  std::to_string(shownScore) + ")");
            } else {
                model.setFeedback(who + " set to " + MenuModel::profileName(profile) +
                                  " (score " + std::to_string(shownScore) + ")");
            }
            captureLock(action.character);
        } else {
            model.setFeedback("The game did not accept that profile change");
        }
        break;
    }
    case ActionType::SetScore: {
        if (action.character < 0 || action.character >= kCharacterCount) return;
        const float score = MenuModel::clampScore(std::round(action.value));
        const int expectedProfile = MenuModel::profileFromScore(score);
        if (bridge_.writeCharacter(action.character, expectedProfile, score, false, true, 0)) {
            CharacterView after{};
            const bool readOk = bridge_.readCharacter(action.character, after);
            const int finalProfile = readOk ? after.profile : expectedProfile;
            const float finalScore = readOk ? MenuModel::clampScore(std::round(after.score)) : score;
            model.profilePick[action.character]  = finalProfile;
            model.scorePick[action.character]    = finalScore;
            model.profileKnown[action.character] = readOk;
            const std::string who = (action.character == 0) ? "Jason" : "Lucia";
            model.setFeedback(who + " score set to " + std::to_string(static_cast<int>(finalScore)) +
                              " (" + MenuModel::profileName(finalProfile) + ")");
            captureLock(action.character);
        } else {
            model.setFeedback("The game did not accept that score change");
        }
        break;
    }
    case ActionType::ToggleLock:
        if (action.character >= 0 && action.character < kCharacterCount) {
            setCharacterLock(action.character, !locks_[action.character]);
            settingChanged = true;
            captureLock(action.character);
            model.setFeedback(locks_[action.character] ? "Profile lock enabled" : "Profile lock disabled");
        }
        break;
    case ActionType::ToggleUnlimitedFocus:
        unlimitedFocus_ = !unlimitedFocus_;
        settingChanged  = true;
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
                              ? "Story Lock ON: No Forced Cam, DnD & Unlocks pause in missions/cutscenes"
                              : "Story Lock OFF (session-only): No Forced Cam, DnD & Unlocks ignore mission/cutscene lock");
        break;
    case ActionType::TogglePlayerControl:
        if (submodules_) {
            std::string fb;
            settingChanged = submodules_->togglePlayerControl(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::TogglePlayerControlVehicle:
        if (submodules_) {
            std::string fb;
            settingChanged = submodules_->togglePlayerControlVehicle(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::TogglePlayerControlActivateMode:
        if (submodules_) {
            std::string fb;
            settingChanged = submodules_->togglePlayerControlActivateMode(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::TogglePlayerControlReleaseMode:
        if (submodules_) {
            std::string fb;
            settingChanged = submodules_->togglePlayerControlReleaseMode(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ToggleCameraFix:
        if (submodules_) {
            std::string fb;
            settingChanged = submodules_->toggleCameraFix(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ToggleCameraFixSuppressVehicle:
        if (submodules_) {
            std::string fb;
            settingChanged = submodules_->toggleCameraFixSuppressVehicle(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ToggleCameraFixSuppressCombat:
        if (submodules_) {
            std::string fb;
            settingChanged = submodules_->toggleCameraFixSuppressCombat(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ToggleCameraFixExitCinematics:
        if (submodules_) {
            std::string fb;
            settingChanged = submodules_->toggleCameraFixExitCinematics(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ToggleCameraFixDiagnostics:
        if (submodules_) {
            std::string fb;
            settingChanged = submodules_->toggleCameraFixDiagnostics(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ToggleRestrictedAreas:
        if (submodules_) {
            std::string fb;
            settingChanged = submodules_->toggleRestrictedAreas(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ToggleRestrictedUseWeapons:
        if (submodules_) {
            std::string fb;
            settingChanged = submodules_->toggleRestrictedUseWeapons(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ToggleRestrictedAttackAnyone:
        if (submodules_) {
            std::string fb;
            settingChanged = submodules_->toggleRestrictedAttackAnyone(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ToggleRestrictedSpareStory:
        if (submodules_) {
            std::string fb;
            settingChanged = submodules_->toggleRestrictedSpareStory(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ToggleRestrictedStealCars:
        if (submodules_) {
            std::string fb;
            settingChanged = submodules_->toggleRestrictedStealCars(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::BypassVehicleHotwire: {
        bool inVehicle = false;
        if (bridge_.bypassVehicleHotwire(inVehicle)) {
            model.setFeedback("Vehicle unlocked & hotwire bypassed");
        } else if (!inVehicle) {
            model.setFeedback("Not in a vehicle");
        } else {
            model.setFeedback("Hotwire bypass unavailable");
        }
        break;
    }
    case ActionType::UnlockBankAccount:
        if (submodules_) {
            std::string fb;
            (void)submodules_->unlockBankAccount(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::UnlockWorkshops:
        if (submodules_) {
            std::string fb;
            (void)submodules_->unlockWorkshops(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ToggleUnlockPollRecord:
        if (submodules_) {
            std::string fb;
            (void)submodules_->toggleUnlockPollRecord(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::DumpUnlockSnapshot:
        if (submodules_) {
            std::string fb;
            (void)submodules_->dumpUnlockSnapshot(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::DumpVehicleInfo:
        if (submodules_) {
            std::string fb;
            (void)submodules_->dumpVehicleInfo(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::RegisterCurrentVehiclePns:
        if (submodules_) {
            std::string fb;
            (void)submodules_->registerCurrentVehiclePns(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::RegisterCurrentVehiclePnsDev:
        if (submodules_) {
            std::string fb;
            (void)submodules_->registerCurrentVehiclePnsDev(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::TogglePaynSprayObserver:
        if (submodules_) {
            std::string fb;
            (void)submodules_->togglePaynSprayObserver(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::TriggerPhoneTraceGrab:
        if (submodules_) {
            std::string fb;
            (void)submodules_->triggerPhoneTraceGrab(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::TogglePhoneAutoGrab:
        if (submodules_) {
            std::string fb;
            (void)submodules_->togglePhoneAutoGrab(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::TriggerCombatTraceGrab:
        if (submodules_) {
            std::string fb;
            (void)submodules_->triggerCombatTraceGrab(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ToggleCombatAutoGrab:
        if (submodules_) {
            std::string fb;
            (void)submodules_->toggleCombatAutoGrab(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::TogglePhoneDnd:
        if (submodules_) {
            std::string fb;
            settingChanged = submodules_->togglePhoneDnd(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::DumpCameraSnapshot:
        if (submodules_) {
            std::string fb;
            (void)submodules_->dumpCameraSnapshot(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ToggleCameraTraceRecord:
        if (submodules_) {
            std::string fb;
            (void)submodules_->toggleCameraTraceRecord(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ToggleCameraAutoGrab:
        if (submodules_) {
            std::string fb;
            (void)submodules_->toggleCameraAutoGrab(fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::SaveCurrentVehicle:
        if (submodules_) {
            std::string suggestedName;
            std::string fb;
            if (submodules_->beginSaveVehicleCapture(suggestedName, fb)) {
                model.namePromptMode         = NamePromptMode::SaveNew;
                model.namePromptOriginalName = suggestedName;
                model.namePromptDraft        = suggestedName;
                model.namePromptPresetIdx    = 0;
                model.namePromptCharIdx      = 0;
                model.page                   = Page::SavedVehicleNamePrompt;
                model.selected               = 1;  // Focus Confirm Save
            }
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::CommitSavedVehicleName:
        if (submodules_) {
            std::string finalName;
            std::string fb;
            if (model.namePromptMode == NamePromptMode::SaveNew) {
                if (submodules_->commitSaveVehicleCapture(action.targetName, finalName, fb)) {
                    model.namePromptMode = NamePromptMode::None;
                    model.namePromptDraft.clear();
                    model.namePromptOriginalName.clear();
                    model.selectedSavedVehicleName = finalName;
                    model.page                     = Page::SavedVehicles;
                    model.selected                 = 0;
                }
            } else if (model.namePromptMode == NamePromptMode::RenameExisting) {
                if (submodules_->renameSavedVehicle(model.namePromptOriginalName, action.targetName, finalName, fb)) {
                    model.namePromptMode = NamePromptMode::None;
                    model.namePromptDraft.clear();
                    model.namePromptOriginalName.clear();
                    model.selectedSavedVehicleName = finalName;
                    model.page                     = Page::SavedVehicleDetail;
                    model.selected                 = 0;
                }
            }
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::CancelSavedVehicleName:
        if (submodules_ && model.namePromptMode == NamePromptMode::SaveNew) {
            submodules_->cancelSaveVehicleCapture();
        }
        {
            const bool wasRename = (model.namePromptMode == NamePromptMode::RenameExisting);
            model.namePromptMode = NamePromptMode::None;
            model.namePromptDraft.clear();
            model.namePromptOriginalName.clear();
            model.page     = wasRename ? Page::SavedVehicleDetail : Page::SavedVehicles;
            model.selected = 0;
        }
        break;
    case ActionType::SpawnSavedVehicle:
        if (submodules_) {
            std::string fb;
            (void)submodules_->spawnSavedVehicle(action.targetName, storyBlocked(), fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ApplySavedVehicleToCurrent:
        if (submodules_) {
            std::string fb;
            (void)submodules_->applySavedVehicleToCurrent(action.targetName, storyBlocked(), fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::OverwriteSavedVehicle:
        if (submodules_) {
            std::string fb;
            (void)submodules_->overwriteSavedVehicle(action.targetName, fb);
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::ConfirmDeleteSavedVehicle:
        if (submodules_) {
            std::string fb;
            if (submodules_->deleteSavedVehicle(action.targetName, fb)) {
                model.selectedSavedVehicleName.clear();
                model.page = Page::SavedVehicles;
                model.selected = 0;
            }
            if (!fb.empty()) model.setFeedback(std::move(fb));
        }
        break;
    case ActionType::AddMoreSavedVehicleSlots:
        if (submodules_) {
            std::string fb;
            (void)submodules_->addMoreSavedVehicleSlots(fb);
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

    if (settingChanged && persisted && submodules_ && !submodules_->persistMenuSetting(*persisted)) {
        // The toggle still applies to this session; say so instead of failing silently.
        model.setFeedback(model.feedback.empty()
                              ? std::string("Changed for this session only: KuroMDRenu.ini could not be saved")
                              : model.feedback + " (not saved to KuroMDRenu.ini)");
    }
}

void FeatureService::captureLock(int index) {
    if (index < 0 || index >= kCharacterCount || !locks_[index]) return;
    lockKnown_[index] = false;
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

void FeatureService::tick(double nowSeconds, bool playerPresent) {
    // Focus is independent of mission/cutscene Story Lock, while ALWAYS keeping its intrinsic
    // IS_SPECIAL_ABILITY_ENABLED guard (requireStoryEnabled = true).
    if (unlimitedFocus_ && nowSeconds >= nextFocusCharge_) {
        nextFocusCharge_ = nowSeconds + 0.25;
        (void)bridge_.chargeFocus(true);
    }

    // Disabled (redundant with VISE): uncomment to restore Criminal Profile lock restoration.
    (void)playerPresent;
    /*
    // Loading can suspend script ticks entirely. Discard pins after two missed
    // one-second checks or a missing player, even if old records remain readable.
    if (!locks_[0] && !locks_[1]) {
        lastLockTick_ = -1.0;
        return;
    }
    if (!playerPresent || (lastLockTick_ >= 0.0 && nowSeconds - lastLockTick_ >= 2.0)) {
        lockKnown_.fill(false);
    }
    lastLockTick_ = nowSeconds;
    if (!playerPresent) return;

    // Capture is read-only, even during Story Lock. Only enforce on a later check.
    const bool checkDue = nowSeconds >= nextLockCheck_;
    if (checkDue) nextLockCheck_ = nowSeconds + 1.0;
    for (int i = 0; i < kCharacterCount; ++i) {
        if (!locks_[i]) continue;
        if (!lockKnown_[i]) {
            captureLock(i);
            continue;
        }
        // Observe brief record losses between the slower restoration checks.
        CharacterView now;
        if (!bridge_.readCharacter(i, now)) {
            // A record can disappear while loading a different save.
            lockKnown_[i] = false;
            continue;
        }
        if (!checkDue || storyBlocked()) continue;
        if (now.condition != lockCondition_[i] || std::fabs(now.score - lockScore_[i]) >= 0.5f) {
            const int profile = lockCondition_[i] == 3 ? 4 : MenuModel::profileFromScore(lockScore_[i]);
            if (bridge_.writeCharacter(i, profile, lockScore_[i], true, true, lockCondition_[i])) {
                CharacterView check;
                lockKnown_[i] = bridge_.readCharacter(i, check) &&
                                check.condition == lockCondition_[i] &&
                                std::fabs(check.score - lockScore_[i]) < 0.5f;
            } else {
                lockKnown_[i] = false;
            }
        }
    }
    */
}

} // namespace kuro
