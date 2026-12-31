#include "menu_model.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace kuro {

namespace {

constexpr int kNamePresetCount = 10;
constexpr const char* kNamePresets[kNamePresetCount] = {
    "",              // 0: original / suggested auto-name
    "Street Racer",
    "Daily Driver",
    "Drift Build",
    "Muscle",
    "Super",
    "Cruiser",
    "Getaway",
    "Classic",
    "Custom",
};

constexpr const char kNameCharPalette[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -_";
constexpr int kNameCharCount = static_cast<int>(sizeof(kNameCharPalette) - 1u);

std::string toLowerAsciiLocal(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : static_cast<char>(c));
    }
    return out;
}

std::string trimDraftNameLocal(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    bool prevSpace = true;
    for (unsigned char c : s) {
        if (c < 0x20u || c == 0x7Fu) continue;
        if (c == ' ') {
            if (!prevSpace && out.size() < 64u) {
                out.push_back(' ');
                prevSpace = true;
            }
            continue;
        }
        if (out.size() >= 64u) break;
        out.push_back(static_cast<char>(c));
        prevSpace = false;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::string presetLabelFor(int idx, const std::string& originalName) {
    const int wrapped = ((idx % kNamePresetCount) + kNamePresetCount) % kNamePresetCount;
    if (wrapped == 0) {
        return originalName.empty() ? std::string("Default") : originalName;
    }
    return kNamePresets[wrapped];
}

std::string charDisplayFor(int idx) {
    const int wrapped = ((idx % kNameCharCount) + kNameCharCount) % kNameCharCount;
    const char ch = kNameCharPalette[wrapped];
    if (ch == ' ') return "[Space]";
    return std::string(1u, ch);
}

} // namespace

const char* MenuModel::pageName(Page page) {
    switch (page) {
    case Page::Criminal:                  return "Criminal Profile";
    case Page::Focus:                     return "Focus";
    case Page::PlayerControl:             return "PlayerControl";
    case Page::CameraFix:                 return "No Forced Cam";
    case Page::RestrictedAreas:           return "Restricted Areas";
    case Page::SavedVehicles:             return "Saved Vehicles";
    case Page::SavedVehicleDetail:        return "Saved Vehicle";
    case Page::SavedVehicleNamePrompt:    return "Name Vehicle";
    case Page::SavedVehicleDeleteConfirm: return "Confirm Delete";
    case Page::ToolsUnlocks:              return "Tools & Unlocks";
    case Page::CyberpunkWip:              return "Cyberpunk (WIP)";
    default:                              return "Kuro MDRenu";
    }
}

const char* MenuModel::profileName(int index) {
    static constexpr const char* names[] = {"Professional", "Hardened", "Violent", "Psycho", "Irredeemable"};
    return index >= 0 && index < kProfileCount ? names[index] : "Unknown";
}

float MenuModel::clampScore(float value) {
    if (!std::isfinite(value)) return 0.0f;
    return std::clamp(value, -100.0f, 10.0f);
}

int MenuModel::profileFromScore(float score) {
    // Verified 1.0.2.1 ScoreToTier (0x051CCC70) thresholds: boundary belongs to the lower tier.
    if (score > -11.0f) return 0;
    if (score > -41.0f) return 1;
    if (score > -71.0f) return 2;
    return 3;
}

float MenuModel::presetScoreForProfile(int profile) {
    static constexpr float kPresets[4] = {0.0f, -26.0f, -56.0f, -85.0f};
    return (profile >= 0 && profile < 4) ? kPresets[profile] : 0.0f;
}

void MenuModel::rebuild(const FeatureView& view) {
    rows.clear();
    selected = std::max(0, selected);
    unlimitedFocus = view.unlimitedFocus;

    // Bounce back to Home if DevMode is off while viewing DevMode-only pages.
    if ((!view.devMode || !kEnableLegacyDevDumps) && page == Page::CyberpunkWip) {
        page = Page::Home;
        selected = 0;
    }
    // Disabled (redundant with VISE): remove bounce below when uncommenting Criminal Profile / Restricted Areas.
    if (page == Page::Criminal || page == Page::RestrictedAreas) {
        page = Page::Home;
        selected = 0;
    }

    if (page == Page::Home) {
        // Disabled (redundant with VISE): uncomment to restore Criminal Profile.
        /*
        std::string criminalValue = view.criminalAvailable ? "Available" : "Unavailable";
        std::string criminalDetail =
            "View or set each character's profile, exact score (-100..+10), and profile lock. Gated by Story Lock.";
        if (view.criminalAvailable) {
            criminalValue = MenuModel::profileName(view.characters[0].profile);
            criminalValue += " / ";
            criminalValue += MenuModel::profileName(view.characters[1].profile);
            criminalDetail = "Live: Jason " + std::string(MenuModel::profileName(view.characters[0].profile)) +
                             " (" + std::to_string(static_cast<int>(std::round(view.characters[0].score))) + "), Lucia " +
                             std::string(MenuModel::profileName(view.characters[1].profile)) +
                             " (" + std::to_string(static_cast<int>(std::round(view.characters[1].score))) +
                             "). View or set profile, exact score (-100..+10), and lock. Gated by Story Lock.";
        }
        rows.push_back({RowKind::Link, "Criminal Profile", criminalValue,
                        criminalDetail,
                        view.criminalAvailable, 0, ActionType::OpenPage, static_cast<int>(Page::Criminal)});
        */
        rows.push_back({RowKind::Link, "Focus",
                        view.focusAvailable ? (view.unlimitedFocus ? "Unlimited: ON" : "Unlimited: OFF") : "Unavailable",
                        "Keep Focus topped up or refill now. Independent of Story Lock; respects story Focus unlock.",
                        view.focusAvailable, 1, ActionType::OpenPage, static_cast<int>(Page::Focus)});
        rows.push_back({RowKind::Link, "PlayerControl", view.playerControl.status,
                        view.playerControl.detail.empty()
                            ? "On-foot ragdoll & vehicle physics control (default ON). Independent of Story Lock."
                            : view.playerControl.detail,
                        true, -1, ActionType::OpenPage, static_cast<int>(Page::PlayerControl)});
        rows.push_back({RowKind::Link, "No Forced Cam", view.cameraFix.status,
                        view.cameraFix.detail.empty()
                            ? "Block forced vehicle slow-mo and combat killcams (default OFF). Gated by Story Lock."
                            : view.cameraFix.detail,
                        true, -1, ActionType::OpenPage, static_cast<int>(Page::CameraFix)});
        // Disabled (redundant with VISE): uncomment to restore No Restricted Areas.
        /*
        {
            const auto& ra = view.restrictedAreas;
            rows.push_back({RowKind::Link, "Restricted Areas", ra.status,
                            "Upstream Kerosene 0.14 No Restricted Areas (47 checks: Use Weapons, Attack Anyone, Spare Story Characters, Steal Cars). Default OFF; gated by Story Lock.",
                            true, -1, ActionType::OpenPage, static_cast<int>(Page::RestrictedAreas)});
        }
        */
        {
            const auto& sv = view.savedVehicles;
            std::string svVal;
            if (!sv.writable) {
                svVal = "File Error";
            } else if (sv.spawnBusy) {
                svVal = "Restoring...";
            } else {
                svVal = std::to_string(sv.entries.size()) + " / " + std::to_string(sv.slotCapacity);
            }
            rows.push_back({RowKind::Link, "Saved Vehicles", svVal,
                            "Kerosene 0.14 1:1 Saved Vehicles (plugins\\KuroSavedVehicles\\vehicles_saved.ini): saves model, kit, every mod/paint/wheel slot, loose parts & plate. Spawn or Put On This Vehicle. Never touches game saves.",
                            true, -1, ActionType::OpenPage, static_cast<int>(Page::SavedVehicles)});
        }
        {
            const auto& tu = view.toolsUnlocks;
            const std::string tuVal = tu.hotwireKeyLabel.empty() ? "Hotwire / Unlocks"
                                                                 : ("Hotwire: " + tu.hotwireKeyLabel);
            rows.push_back({RowKind::Link, "Tools & Unlocks", tuVal,
                            view.devMode
                                ? ("Vehicle hotwire bypass (hotkey " +
                                   (tu.hotwireKeyLabel.empty() ? std::string("OFF") : tu.hotwireKeyLabel) +
                                   "), bank/workshop unlocks, car registration, Do Not Disturb, and DevMode diagnostic tools.")
                                : ("Vehicle hotwire bypass (hotkey " +
                                   (tu.hotwireKeyLabel.empty() ? std::string("OFF") : tu.hotwireKeyLabel) +
                                   "), bank/workshop unlocks, car registration, and Do Not Disturb."),
                            true, -1, ActionType::OpenPage, static_cast<int>(Page::ToolsUnlocks)});
        }
        if (view.devMode && kEnableLegacyDevDumps) {
            rows.push_back({RowKind::Link, "Cyberpunk (WIP)", "DevMode / Staging",
                            std::string("In-progress QuickHack & Sandevistan staging (not yet hooked). ") + kDevModeWarning,
                            true, -1, ActionType::OpenPage, static_cast<int>(Page::CyberpunkWip)});
        }
        rows.push_back({RowKind::Toggle, "Story Lock", view.storyLock ? "ON" : "OFF",
                        "ON (default, session-only): blocks No Forced Cam, Do Not Disturb, Saved Vehicle spawns/applies & Unlock writes during missions/cutscenes/unknown state. PlayerControl and Focus stay independent.",
                        true, -1, ActionType::ToggleStoryLock, 0});
        rows.push_back({RowKind::Action, "Reload Config", "KuroMDRenu.ini",
                        "Reload unified settings from KuroMDRenu.ini. Malformed files fail closed and never silently enable features.",
                        true, -1, ActionType::ReloadConfig, 0});
        selected = std::min(selected, static_cast<int>(rows.size()) - 1);
        return;
    }

    if (page == Page::Criminal) {
        static constexpr const char* names[] = {"Jason", "Lucia"};
        for (int i = 0; i < kCharacterCount; ++i) {
            const auto& c = view.characters[i];
            const bool known = c.available && c.profile >= 0 && c.profile < kProfileCount;
            const float liveScore = known ? clampScore(std::round(c.score)) : 0.0f;
            if (!profileKnown[i] || !known) {
                profilePick[i]  = known ? c.profile : 0;
                scorePick[i]    = liveScore;
                profileKnown[i] = known;
            }
            const int liveInt   = static_cast<int>(liveScore);
            const int pickedInt = static_cast<int>(clampScore(std::round(scorePick[i])));
            const std::string liveName   = MenuModel::profileName(c.profile);
            const std::string pickedTier = MenuModel::profileName(MenuModel::profileFromScore(scorePick[i]));
            const std::string prefix = names[i];

            std::string profVal = "Unknown";
            if (known) {
                profVal = MenuModel::profileName(profilePick[i]);
                if (profilePick[i] != c.profile) {
                    profVal += " (live: " + liveName + ")";
                }
            }
            std::string scoreVal = "Unknown";
            if (known) {
                scoreVal = std::to_string(pickedInt) + " (" + pickedTier + ")";
                if (pickedInt != liveInt) {
                    scoreVal += " | live " + std::to_string(liveInt);
                }
            }

            rows.push_back({RowKind::Choice, prefix + " - Profile",
                            profVal,
                            known
                                ? ("Live: " + liveName + " (score " + std::to_string(liveInt) +
                                   (c.condition == 3 ? ", condition 3 override" : "") +
                                   "). Presets set score (Professional 0, Hardened -26, Violent -56, Psycho -85) or Irredeemable override (condition 3). Left/Right chooses, Enter applies & syncs score.")
                                : "This character's profile record is not available yet.",
                            known && !view.storyBlocked, i, ActionType::SetProfile, 0});
            rows.push_back({RowKind::Adjust, prefix + " - Score",
                            scoreVal,
                            known
                                ? ("Live: " + std::to_string(liveInt) + " (" + liveName +
                                   "). Bands (-100..+10): > -11 Professional, -40..-11 Hardened, -70..-41 Violent, -100..-71 Psycho. Applying clears Irredeemable & syncs Profile. Left/Right adjusts, Enter applies.")
                                : "This character's temperament score is not available yet.",
                            known && !view.storyBlocked, i, ActionType::SetScore, 0});
            rows.push_back({RowKind::Toggle, prefix + " - Lock Profile", c.locked ? "ON" : "OFF",
                            "Locks " + prefix + "'s current profile and score (restores within 1s if gameplay changes them). Gated by Story Lock.",
                            known && !view.storyBlocked, i, ActionType::ToggleLock, 0});
        }
        selected = std::min(selected, static_cast<int>(rows.size()) - 1);
        return;
    }

    if (page == Page::Focus) {
        rows.push_back({RowKind::Toggle, "Unlimited Focus", view.unlimitedFocus ? "ON" : "OFF",
                        "Tops up Focus four times a second. Independent of Story Lock; still respects IS_SPECIAL_ABILITY_ENABLED.",
                        view.focusAvailable, -1, ActionType::ToggleUnlimitedFocus, 0});
        rows.push_back({RowKind::Action, "Refill Focus", "Fill now",
                        "Charges the meter until full. Only runs when the game reports Focus is enabled for the character.",
                        view.focusAvailable && view.focusEnabled, -1, ActionType::RefillFocus, 0});
        char meter[32]{};
        std::snprintf(meter, sizeof(meter), "%.1f", view.focusMeter);
        rows.push_back({RowKind::Info, "Current Focus", view.focusEnabled ? meter : "Off",
                        "The game's own meter value. Focus level changes the full amount.",
                        view.focusAvailable, -1, ActionType::None, 0});
        selected = std::min(selected, static_cast<int>(rows.size()) - 1);
        return;
    }

    if (page == Page::PlayerControl) {
        const auto& pc = view.playerControl;
        const bool canToggle = pc.available && !pc.standaloneConflict;
        rows.push_back({RowKind::Toggle, "Enable PlayerControl", pc.enabled ? "ON" : "OFF",
                        canToggle
                            ? "Default ON. Disabling cleanly releases ragdoll (no snap) and unfreezes vehicles. Independent of Story Lock."
                            : (pc.detail.empty() ? "PlayerControl is unavailable on this host." : pc.detail),
                        canToggle, -1, ActionType::TogglePlayerControl, 0});
        rows.push_back({RowKind::Info, "Status", pc.status,
                        pc.detail.empty()
                            ? ("Phase: " + pc.phase + " | Menu-open automatically feeds all-false input and releases active holds.")
                            : pc.detail,
                        true, -1, ActionType::None, 0});
        rows.push_back({RowKind::Toggle, "Vehicle Control", pc.vehicleEnabled ? "ON" : "OFF",
                        "Control occupied vehicles with Mouse3 (Space rotates). Seated peds are never ragdolled even when OFF.",
                        canToggle, -1, ActionType::TogglePlayerControlVehicle, 0});
        rows.push_back({RowKind::Toggle, "Activate Mode", pc.toggleActivate ? "Toggle" : "Hold",
                        "Hold (default): hold Mouse3 (or [PlayerControl] activate) to engage. Toggle: press once to latch ON, press again (or N / menu / change seat) to release.",
                        canToggle, -1, ActionType::TogglePlayerControlActivateMode, 0});
        rows.push_back({RowKind::Toggle, "Release Mode", pc.blendAfterSettle ? "Blend after settle" : "Natural",
                        "Natural (default): stops forces on release with no auto-snap; press N to cut. Blend after settle: timed fallback cut.",
                        canToggle, -1, ActionType::TogglePlayerControlReleaseMode, 0});
        rows.push_back({RowKind::Action, "Reload Config", "KuroMDRenu.ini",
                        "Reload [PlayerControl] tuning from KuroMDRenu.ini (replaces retired standalone F9 reload).",
                        true, -1, ActionType::ReloadConfig, 0});
        rows.push_back({RowKind::Info, "Controls (Gen-5)", "Mouse3 / WASD / X Z",
                        std::string(pc.toggleActivate ? "Toggle Mouse3" : "Hold Mouse3") +
                            " | WASD move | X/Z up/down | Shift x3, Ctrl x10, both x30 | RMB freeze | Space spin | Q hop | N cut.",
                        true, -1, ActionType::None, 0});
        selected = std::min(selected, static_cast<int>(rows.size()) - 1);
        return;
    }

    if (page == Page::SavedVehicleNamePrompt) {
        const auto& sv = view.savedVehicles;
        if (namePromptMode == NamePromptMode::None) {
            page = Page::SavedVehicles;
            selected = 0;
        } else {
            const bool isRename = (namePromptMode == NamePromptMode::RenameExisting);
            const std::string cleanDraft = trimDraftNameLocal(namePromptDraft);
            const std::string draftLower = toLowerAsciiLocal(cleanDraft);
            const std::string origLower  = toLowerAsciiLocal(namePromptOriginalName);
            bool collides = false;
            if (!cleanDraft.empty()) {
                for (const auto& entry : sv.entries) {
                    const std::string eLower = toLowerAsciiLocal(entry.name);
                    if (eLower == draftLower) {
                        if (!isRename || eLower != origLower) {
                            collides = true;
                            break;
                        }
                    }
                }
            }

            std::string draftVal = namePromptDraft.empty() ? std::string("(empty)") : namePromptDraft;
            std::string draftDet = "Length: " + std::to_string(cleanDraft.size()) + "/64. ";
            if (cleanDraft.empty()) {
                draftDet += "Choose a preset or add characters below (uses suppressed menu keys only — zero gameplay key leak).";
            } else if (collides) {
                draftDet += "Name already exists (case-insensitive); change the name before confirming.";
            } else if (isRename) {
                draftDet += "Press Enter on Confirm Rename to rename '" + namePromptOriginalName + "' atomically.";
            } else {
                draftDet += "Vehicle snapshot is already captured 1:1; press Enter on Confirm Save to write to KuroSavedVehicles\\vehicles_saved.ini.";
            }
            rows.push_back({RowKind::Info, "Vehicle Name", draftVal, draftDet,
                            true, -1, ActionType::None, 0});

            const bool canConfirm = sv.writable && !sv.spawnBusy && !cleanDraft.empty() && !collides;
            const std::string confirmLabel = isRename ? "Confirm Rename" : "Confirm Save";
            std::string confirmVal;
            if (!sv.writable) confirmVal = "Locked";
            else if (cleanDraft.empty()) confirmVal = "Empty";
            else if (collides) confirmVal = "Duplicate";
            else confirmVal = isRename ? "Rename" : "Save";
            rows.push_back({RowKind::Action, confirmLabel, confirmVal,
                            collides
                                ? "A saved vehicle with that name already exists (case-insensitive)."
                                : (isRename
                                       ? "Renames the entry in plugins\\KuroSavedVehicles\\vehicles_saved.ini."
                                       : "Saves the captured 1:1 vehicle snapshot under this name."),
                            canConfirm, -1, ActionType::CommitSavedVehicleName, 0});

            rows.push_back({RowKind::Choice, "Preset Label",
                            presetLabelFor(namePromptPresetIdx, namePromptOriginalName),
                            "Left/Right picks a quick preset name; Enter replaces the draft name.",
                            true, -1, ActionType::SavedVehiclePickPreset, 0});

            rows.push_back({RowKind::Choice, "Add Character",
                            charDisplayFor(namePromptCharIdx),
                            "Left/Right picks a character (A-Z, 0-9, Space, -, _); Enter appends to the draft name.",
                            namePromptDraft.size() < 64u, -1, ActionType::SavedVehiclePickChar, 0});

            rows.push_back({RowKind::Action, "Backspace", "Delete last",
                            "Remove the last character from the draft name.",
                            !namePromptDraft.empty(), -1, ActionType::SavedVehicleNameBackspace, 0});

            rows.push_back({RowKind::Action, "Clear Name", "Empty",
                            "Clear the draft name so you can build a custom label from scratch.",
                            !namePromptDraft.empty(), -1, ActionType::SavedVehicleNameClear, 0});

            rows.push_back({RowKind::Action, "Cancel", isRename ? "Keep old" : "Discard",
                            isRename
                                ? "Return to vehicle details without renaming."
                                : "Cancel saving and discard the captured snapshot.",
                            true, -1, ActionType::CancelSavedVehicleName, 0});

            selected = std::min(selected, static_cast<int>(rows.size()) - 1);
            return;
        }
    }

    if (page == Page::SavedVehicleDetail || page == Page::SavedVehicleDeleteConfirm) {
        const auto& sv = view.savedVehicles;
        const SavedVehicleSummary* found = nullptr;
        for (const auto& entry : sv.entries) {
            if (entry.name == selectedSavedVehicleName) {
                found = &entry;
                break;
            }
        }
        if (!found) {
            page = Page::SavedVehicles;
            selected = 0;
        } else if (page == Page::SavedVehicleDetail) {
            std::string infoVal = std::to_string(found->slotCount) + " slots / " + std::to_string(found->partCount) + " parts";
            std::string infoDet = "Slot #" + std::to_string(found->slotIndex) + " | Model: " + found->modelLabel;
            if (found->kitHash != 0u) {
                char kbuf[24]{};
                std::snprintf(kbuf, sizeof(kbuf), " | Kit: 0x%08X", found->kitHash);
                infoDet += kbuf;
            }
            if (!found->plateText.empty()) {
                infoDet += " | Plate: " + found->plateText;
            }
            infoDet += ". Kerosene 1:1 restore: mod kit, every paint/body/wheel/perf slot (with kit-free addPart fallback), loose parts & dirt.";
            rows.push_back({RowKind::Info, found->name, infoVal, infoDet,
                            true, -1, ActionType::None, 0});

            std::string spawnVal;
            if (view.storyBlocked) {
                spawnVal = "Blocked";
            } else if (sv.spawnBusy) {
                spawnVal = "Restoring...";
            } else if (!sv.spawnReady) {
                spawnVal = "Unavailable";
            } else {
                spawnVal = "Spawn";
            }
            const bool canSpawn = !view.storyBlocked && sv.spawnReady && !sv.spawnBusy;
            rows.push_back({RowKind::Action, "Spawn Vehicle", spawnVal,
                            view.storyBlocked
                                ? "Blocked by Story Lock (mission/cutscene/unknown). Toggle Story Lock OFF or enter free roam."
                                : (!sv.spawnReady
                                       ? "VISE vehicle creator unavailable (requires VISE 0.6+ with vehicle creator active)."
                                       : "Spawns a temporary mission copy ahead of you via VISE::_CREATE_VEHICLE and restores its kit, every slot (paint, livery, wheels, body, performance), loose parts, dirt & plate 1:1. Never touches game saves."),
                            canSpawn, -1, ActionType::SpawnSavedVehicle, 0});

            const bool sameModel = sv.inVehicle && sv.currentVehicleModelHash != 0u &&
                                   sv.currentVehicleModelHash == found->modelHash;
            std::string applyVal;
            if (view.storyBlocked) applyVal = "Blocked";
            else if (sv.spawnBusy) applyVal = "Restoring...";
            else if (!sv.inVehicle) applyVal = "Enter car";
            else if (!sameModel) applyVal = "Other model";
            else applyVal = "Apply 1:1";
            const bool canApply = !view.storyBlocked && !sv.spawnBusy && sameModel;
            rows.push_back({RowKind::Action, "Put On This Vehicle", applyVal,
                            sameModel
                                ? "Applies this saved vehicle's 1:1 kit, paint, slots, loose parts, dirt & plate directly onto the car you are currently sitting in."
                                : "Sit in a vehicle of the same model to apply these saved parts directly onto it without spawning a new car.",
                            canApply, -1, ActionType::ApplySavedVehicleToCurrent, 0});

            const bool canOverwrite = sv.writable && sv.captureReady && !sv.spawnBusy;
            rows.push_back({RowKind::Action, "Overwrite With Current",
                            sv.writable ? (sv.inVehicle ? "Replace" : "Enter car") : "Locked",
                            "Replaces this saved slot with the vehicle you are currently sitting in (writes KuroSavedVehicles\\vehicles_saved.ini only).",
                            canOverwrite, -1, ActionType::OverwriteSavedVehicle, 0});

            const bool canRename = sv.writable && !sv.spawnBusy;
            rows.push_back({RowKind::Action, "Rename",
                            sv.writable ? "Edit..." : "Locked",
                            "Rename this saved vehicle (case-insensitive duplicate names are rejected; uses suppressed menu keys only).",
                            canRename, -1, ActionType::OpenSavedVehicleRename, 0});

            const bool canDelete = sv.writable && !sv.spawnBusy;
            rows.push_back({RowKind::Action, "Delete",
                            sv.writable ? "Confirm..." : "Locked",
                            "Remove this vehicle from plugins\\KuroSavedVehicles\\vehicles_saved.ini (asks confirmation first).",
                            canDelete, -1, ActionType::OpenSavedVehicleDeleteConfirm, 0});

            rows.push_back({RowKind::Link, "Back to Saved Vehicles", "List",
                            "Return to the saved vehicle list.",
                            true, -1, ActionType::OpenPage, static_cast<int>(Page::SavedVehicles)});
            selected = std::min(selected, static_cast<int>(rows.size()) - 1);
            return;
        } else {
            rows.push_back({RowKind::Info, "Delete Saved Car?", found->name,
                            "Removes '" + found->name + "' from Kuro's separate saved vehicle file. Does not affect game saves.",
                            true, -1, ActionType::None, 0});
            rows.push_back({RowKind::Action, "Confirm Delete", "Remove",
                            "Permanently delete '" + found->name + "' from plugins\\KuroSavedVehicles\\vehicles_saved.ini.",
                            sv.writable && !sv.spawnBusy, -1, ActionType::ConfirmDeleteSavedVehicle, 0});
            rows.push_back({RowKind::Link, "Cancel", "Keep car",
                            "Return to vehicle details without deleting.",
                            true, -1, ActionType::OpenPage, static_cast<int>(Page::SavedVehicleDetail)});
            selected = std::min(selected, static_cast<int>(rows.size()) - 1);
            return;
        }
    }

    if (page == Page::SavedVehicles) {
        const auto& sv = view.savedVehicles;
        std::string saveVal;
        if (!sv.writable) {
            saveVal = "Unreadable";
        } else if (sv.spawnBusy) {
            saveVal = "Restoring...";
        } else if (!sv.captureReady) {
            saveVal = "Unavailable";
        } else if (!sv.inVehicle) {
            saveVal = "Enter vehicle";
        } else {
            saveVal = "Save (" + std::to_string(sv.entries.size()) + "/" + std::to_string(sv.slotCapacity) + ")";
        }
        const bool canSave = sv.writable && sv.captureReady && !sv.spawnBusy;
        rows.push_back({RowKind::Action, "Save Current Vehicle", saveVal,
                        sv.writable
                            ? "Captures your current vehicle 1:1 (model, mod kit, every game slot including paint/premix/wheels/body/engine/lights, loose parts, dirt & plate), then opens the name prompt before saving to plugins\\KuroSavedVehicles\\vehicles_saved.ini."
                            : (sv.errorDetail.empty()
                                   ? "Saved vehicle file is unreadable; existing file preserved."
                                   : sv.errorDetail),
                        canSave, -1, ActionType::SaveCurrentVehicle, 0});

        if (!sv.writable) {
            rows.push_back({RowKind::Info, "Garage File Error", "Preserved",
                            sv.errorDetail.empty()
                                ? "Saved vehicle file is unreadable; existing file preserved. Repair or remove plugins\\KuroSavedVehicles\\vehicles_saved.ini."
                                : sv.errorDetail,
                            true, -1, ActionType::None, 0});
        } else if (sv.entries.empty()) {
            rows.push_back({RowKind::Info, "No Saved Vehicles", "0 / " + std::to_string(sv.slotCapacity),
                            "Sit in a vehicle and press Enter on Save Current Vehicle: everything on it is saved 1:1 in plugins\\KuroSavedVehicles\\vehicles_saved.ini.",
                            true, -1, ActionType::None, 0});
        } else {
            constexpr int kPerPage = 7;
            const int totalEntries = static_cast<int>(sv.entries.size());
            const int totalPages   = (totalEntries + kPerPage - 1) / kPerPage;
            savedVehiclesPage = std::clamp(savedVehiclesPage, 0, std::max(0, totalPages - 1));
            const int startIdx = savedVehiclesPage * kPerPage;
            const int endIdx   = std::min(totalEntries, startIdx + kPerPage);
            for (int idx = startIdx; idx < endIdx; ++idx) {
                const auto& e = sv.entries[static_cast<std::size_t>(idx)];
                const std::string val = std::to_string(e.slotCount) + "s/" + std::to_string(e.partCount) + "p";
                rows.push_back({RowKind::Action, e.name, val,
                                "Slot #" + std::to_string(e.slotIndex) + " | Model: " + e.modelLabel +
                                    " | Enter to Spawn, Put On This Vehicle, Overwrite, Rename, or Delete.",
                                true, idx, ActionType::OpenSavedVehicleDetail, 0});
            }
            if (totalPages > 1) {
                if (savedVehiclesPage > 0) {
                    rows.push_back({RowKind::Action, "< Previous Page",
                                    "Page " + std::to_string(savedVehiclesPage) + "/" + std::to_string(totalPages),
                                    "Show previous page of saved vehicles.",
                                    true, -1, ActionType::SavedVehiclesPrevPage, 0});
                }
                if (savedVehiclesPage + 1 < totalPages) {
                    rows.push_back({RowKind::Action, "Next Page >",
                                    "Page " + std::to_string(savedVehiclesPage + 2) + "/" + std::to_string(totalPages),
                                    "Show next page of saved vehicles.",
                                    true, -1, ActionType::SavedVehiclesNextPage, 0});
                }
            }
        }
        if (sv.writable && sv.slotCapacity < 200) {
            rows.push_back({RowKind::Action, "Add More Slots",
                            std::to_string(sv.slotCapacity) + " -> " + std::to_string(std::min(200, sv.slotCapacity + 10)),
                            "Adds 10 more Saved Vehicle slots (up to 200 max), matching Kerosene's vehicles_saved.ini format.",
                            !sv.spawnBusy, -1, ActionType::AddMoreSavedVehicleSlots, 0});
        }
        selected = std::min(selected, static_cast<int>(rows.size()) - 1);
        return;
    }

    if (page == Page::RestrictedAreas) {
        const auto& ra = view.restrictedAreas;
        const bool canToggleRa = !ra.unavailable;
        rows.push_back({RowKind::Toggle, "No Restricted Areas", ra.enabled ? "ON" : "OFF",
                        canToggleRa
                            ? "Lifts neighbourhood/interior limits on the player (47 checks from Kerosene 0.14): guns stay usable, no X crosshair, fight/shoot anyone, throw, steal cars nearby. Zero hooks until enabled; paused automatically by Story Lock."
                            : ("Unavailable: " + (ra.why.empty() ? std::string("Americas 1.0.2.1 only") : ra.why)),
                        canToggleRa, -1, ActionType::ToggleRestrictedAreas, 0});
        rows.push_back({RowKind::Toggle, "Use Weapons", ra.useWeapons ? "ON" : "OFF",
                        "Draw, aim, fire, and throw where the game normally holsters weapons (no forced holster, no X crosshair, quick equip & full-auto work).",
                        canToggleRa, -1, ActionType::ToggleRestrictedUseWeapons, 0});
        rows.push_back({RowKind::Toggle, "Attack Anyone", ra.attackAnyone ? "ON" : "OFF",
                        "Allows shooting, fighting, and killing protected/friendly targets and mutes hurt friendly-scene peds. Off keeps game target protections.",
                        canToggleRa, -1, ActionType::ToggleRestrictedAttackAnyone, 0});
        rows.push_back({RowKind::Toggle, "Spare Story Characters", ra.spareStoryCharacters ? "ON" : "OFF",
                        "Keeps the other protagonist (Jason/Lucia) and your player group protected so the story cannot end in Wasted.",
                        canToggleRa, -1, ActionType::ToggleRestrictedSpareStory, 0});
        rows.push_back({RowKind::Toggle, "Steal Cars", ra.stealCars ? "ON" : "OFF",
                        "Lifts vehicle theft area bans (area bits 0x12 and 0x13) near story neighbourhoods.",
                        canToggleRa, -1, ActionType::ToggleRestrictedStealCars, 0});
        std::string stDetail = ra.unavailable
            ? ("Unavailable: " + ra.why)
            : (ra.blockedByStory
                   ? "Paused by Story Lock (mission/cutscene/unknown); hooks stay pass-through until free roam or Story Lock OFF."
                   : (ra.installed
                          ? ("Hooks in place: " + std::to_string(ra.inPlace) + "/" + std::to_string(ra.total) +
                             " checks, " + std::to_string(ra.lifts) + " answers lifted this session.")
                          : "Dormant (0 hooks installed until No Restricted Areas is turned ON in free roam)."));
        rows.push_back({RowKind::Info, "Status", ra.status, stDetail,
                        true, -1, ActionType::None, 0});
        selected = std::min(selected, static_cast<int>(rows.size()) - 1);
        return;
    }

    if (page == Page::ToolsUnlocks) {
        const auto& tu = view.toolsUnlocks;
        const std::string keyVal = tu.hotwireKeyLabel.empty() ? "Menu only" : ("Key: " + tu.hotwireKeyLabel);
        rows.push_back({RowKind::Action, "Bypass Vehicle Hotwire", keyVal,
                        "Unlocks doors, clears the controller-only R-stick hotwire gate, and starts the engine on your current vehicle. Independent of Story Lock.",
                        tu.hotwireAvailable, -1, ActionType::BypassVehicleHotwire, 0});

        std::string bankVal;
        if (!tu.unlockEngineReady) {
            bankVal = "Unavailable";
        } else if (tu.bankSeeding) {
            bankVal = "Seeding...";
        } else if (!tu.bankInventoryLoaded) {
            bankVal = "Waiting for world";
        } else if (tu.bankReady) {
            bankVal = "Active ($" + std::to_string(tu.bankBalance) + ")";
        } else {
            bankVal = "Locked (Empty)";
        }
        const bool canUnlockBank =
            tu.unlockEngineReady && tu.bankInventoryLoaded && !tu.bankSeeding && !view.storyBlocked;
        rows.push_back({RowKind::Action, "Unlock Bank Account", bankVal,
                        view.storyBlocked
                            ? "Blocked by Story Lock (mission/cutscene/unknown). Toggle Story Lock OFF or enter free roam."
                            : "Unlocks BuckMe checking flags (0x33894998/0x00FC0216) and seeds all 4 official checking tiers (Standard..Black, $2M cap) under BANK_CHECKING.",
                        canUnlockBank, -1, ActionType::UnlockBankAccount, 0});

        std::string workshopVal;
        if (!tu.unlockEngineReady) {
            workshopVal = "Unavailable";
        } else if (tu.workshopsConfigured == 0u) {
            workshopVal = "0 IDs configured";
        } else if (!tu.unlockTableLoaded) {
            workshopVal = "Waiting for world";
        } else {
            workshopVal = std::to_string(tu.workshopsUnlocked) + " / " +
                          std::to_string(tu.workshopsConfigured) + " unlocked";
        }
        const bool canUnlockWorkshops =
            tu.unlockEngineReady && tu.unlockTableLoaded && tu.workshopsConfigured > 0u && !view.storyBlocked;
        rows.push_back({RowKind::Action, "Unlock Workshops", workshopVal,
                        tu.workshopsConfigured == 0u
                            ? ((view.devMode && tu.unlockTraceEnabled)
                                   ? "Add captured workshop IDs to [Unlocks] workshopIds in KuroMDRenu.ini (use Record Unlock Polls below). Gated by Story Lock."
                                   : "Add captured workshop IDs to [Unlocks] workshopIds in KuroMDRenu.ini. Gated by Story Lock.")
                            : (view.storyBlocked
                                   ? "Blocked by Story Lock (mission/cutscene/unknown). Toggle Story Lock OFF or enter free roam."
                                   : "Applies verified g_unlock_mgr flags (0x0E/0x0A) and verifies readback. Persists on save."),
                        canUnlockWorkshops, -1, ActionType::UnlockWorkshops, 0});

        const bool anyRegBusy = tu.vehicleRegPnsBusy || tu.vehicleRegPnsDevBusy;
        std::string vehRegPnsVal;
        if (tu.vehicleRegPnsFaulted) {
            vehRegPnsVal = "Faulted";
        } else if (tu.vehicleRegPnsBusy) {
            vehRegPnsVal = "Running...";
        } else if (tu.vehicleRegPnsDevBusy) {
            vehRegPnsVal = "Locked";
        } else if (!tu.vehicleRegPnsReady) {
            vehRegPnsVal = "Unavailable";
        } else if (view.storyBlocked) {
            vehRegPnsVal = "Blocked";
        } else {
            vehRegPnsVal = "Ready";
        }
        const bool canVehRegPns =
            tu.vehicleRegPnsReady && !tu.vehicleRegPnsFaulted && !anyRegBusy && !view.storyBlocked;
        rows.push_back({RowKind::Action, "Register Current Car",
                        vehRegPnsVal,
                        view.storyBlocked
                            ? "Blocked by Story Lock (mission/cutscene/unknown). Registers your current street car as a personal vehicle using the game's own Pay 'n' Spray storage script (park your current personal car in a garage first)."
                            : "Registers your current street car as Jason's personal vehicle using the game's own Pay 'n' Spray storage script (free; strips removable street trackers automatically; park your current personal car in a garage first).",
                        canVehRegPns, -1, ActionType::RegisterCurrentVehiclePns, 0});

        std::string vehRegPnsDevVal;
        if (tu.vehicleRegPnsDevFaulted) {
            vehRegPnsDevVal = "Faulted";
        } else if (tu.vehicleRegPnsDevBusy) {
            vehRegPnsDevVal = "Running...";
        } else if (tu.vehicleRegPnsBusy) {
            vehRegPnsDevVal = "Locked";
        } else if (!tu.vehicleRegPnsDevReady) {
            vehRegPnsDevVal = "Unavailable";
        } else if (view.storyBlocked) {
            vehRegPnsDevVal = "Blocked";
        } else {
            vehRegPnsDevVal = "Ready";
        }
        const bool canVehRegPnsDev =
            tu.vehicleRegPnsDevReady && !tu.vehicleRegPnsDevFaulted && !anyRegBusy && !view.storyBlocked;
        rows.push_back({RowKind::Action, "Register High-End Car",
                        vehRegPnsDevVal,
                        view.storyBlocked
                            ? "Blocked by Story Lock (mission/cutscene/unknown)."
                            : "Strips locked trackers and registers high-end cars using the game's native storage script. Park Jason's personal car first (slot 0 must be empty).",
                        canVehRegPnsDev, -1, ActionType::RegisterCurrentVehiclePnsDev, 0});

        std::string dndVal;
        if (!tu.phoneDndArmed) {
            dndVal = tu.phoneDndError.empty() ? "Standby" : "Unavailable";
        } else if (!tu.phoneDndEnabled) {
            dndVal = tu.phoneDndPending ? "Disengaging..." : "OFF";
        } else if (view.storyBlocked) {
            dndVal = tu.phoneDndPending ? "Disengaging..." : "Blocked (Story Lock)";
        } else if (tu.phoneDndFaulted) {
            dndVal = "Faulted";
        } else if (tu.phoneDndActive) {
            dndVal = "ON (Active)";
        } else {
            dndVal = "ON (Pending)";
        }
        const std::string dndDesc =
            tu.phoneDndFaulted && !tu.phoneDndError.empty()
                ? std::string("Do Not Disturb faulted: ") + tu.phoneDndError + ". Toggle OFF/ON to retry."
                : (!tu.phoneDndArmed
                       ? std::string("Do Not Disturb: waiting for live VISE goal-context natives (zero binary hooks, no restart needed).")
                       : std::string("Suppresses incoming phone calls in free roam via official goal context 0x61C1B6BF (zero hooks, live toggle, saved automatically). Keeps phone apps, camera, and outgoing calls working, and auto-disengages on Story Lock."));
        rows.push_back({RowKind::Toggle, "Do Not Disturb",
                        dndVal,
                        dndDesc,
                        tu.phoneDndArmed, -1, ActionType::TogglePhoneDnd, 0});

        if (view.devMode) {
            if (tu.unlockTraceEnabled) {
                const bool pollReady = tu.unlockPollReady || (!tu.unlockPollHostHooked && tu.unlockPollDetail.empty() && tu.unlockEngineReady);
                std::string pollVal;
                if (tu.pollRecording) {
                    pollVal = "Recording (" + std::to_string(tu.pollRemainingSec) + "s)";
                } else if (tu.unlockPollHostHooked) {
                    pollVal = "Hooked (VISE)";
                } else if (!pollReady) {
                    pollVal = "Unavailable";
                } else {
                    pollVal = "Start 15s";
                }
                std::string pollDesc = tu.unlockPollHostHooked
                    ? std::string("DevMode: UNLOCK_IS_UNLOCKED (0x01500390) is currently hooked by VISE/host; poll observer stays disabled fail-closed while Bank/Workshop unlocks stay active. ")
                    : std::string("DevMode: opt-in read-only observer on UNLOCK_IS_UNLOCKED (0x01500390) for 15s; saves KuroUnlockPolls_*.txt next to INI and unhooks cleanly. ");
                rows.push_back({RowKind::Action, "Record Unlock Polls", pollVal,
                                pollDesc + kDevModeWarning,
                                pollReady, -1, ActionType::ToggleUnlockPollRecord, 0});

                rows.push_back({RowKind::Action, "Dump Unlock Snapshot",
                                tu.unlockEngineReady ? "Write .txt" : "Unavailable",
                                std::string("DevMode: read-only dump of g_unlock_mgr, inventory tree, and diagnostics next to KuroMDRenu.ini. ") +
                                    kDevModeWarning,
                                tu.unlockEngineReady, -1, ActionType::DumpUnlockSnapshot, 0});
            }

            if (tu.vehicleDiagEnabled) {
                rows.push_back({RowKind::Action, "Dump Vehicle Info",
                                "Write .txt",
                                std::string("DevMode: read-only Dump v5 (property garages 0x7802A00F, vehicle_storage, entity item binding, owner, transport flag 77, item+0x44, StoredVehicleState refs & twin candidates) into KuroVehicleInfo_*.txt. ") +
                                    kDevModeWarning,
                                true, -1, ActionType::DumpVehicleInfo, 0});
            }

            if (tu.paynSprayTraceEnabled) {
                std::string pnsVal;
                const std::string pnsKeyTag = tu.paynSprayObsKeyLabel.empty() ? "" : (" [" + tu.paynSprayObsKeyLabel + "]");
                if (!tu.paynSprayObsReady) {
                    pnsVal = "Unavailable";
                } else if (tu.paynSprayObsActive) {
                    pnsVal = "Stop" + pnsKeyTag + " (" + std::to_string(tu.paynSprayObsElapsedS) + "s / " +
                             std::to_string(tu.paynSprayObsEvents) + " ev)";
                } else {
                    pnsVal = "Start" + pnsKeyTag;
                }
                const bool canPns = tu.paynSprayObsReady;
                rows.push_back({RowKind::Action, "Pay 'n' Spray Observer",
                                pnsVal,
                                std::string("DevMode: 100% read-only surgical observer (zero writes, zero lag; VISE native tracer OFF). Press ") +
                                    (tu.paynSprayObsKeyLabel.empty() ? "Enter" : tu.paynSprayObsKeyLabel) +
                                    " once parked at Pay 'n' Spray to arm 5 tree-add/remove hooks (65k ring + loaded def dump), then press again to save KuroPaynSprayTrace_*.txt. " +
                                    kDevModeWarning,
                                canPns, -1, ActionType::TogglePaynSprayObserver, 0});
            }

            if (tu.phoneTraceOptIn) {
                const std::string ptKeyTag = tu.phoneTraceKeyLabel.empty() ? "" : (" [" + tu.phoneTraceKeyLabel + "]");
                std::string ptGrabVal;
                if (!tu.phoneTraceActive) {
                    ptGrabVal = !tu.phoneTraceError.empty() ? "Unavailable" : "Restart required";
                } else if (tu.phoneTraceCapturing) {
                    ptGrabVal = "Capturing (" + std::to_string(tu.phoneTraceRemSec) + "s)";
                } else {
                    ptGrabVal = "Grab" + ptKeyTag + " (" + std::to_string(tu.phoneTraceSitesOk) + "/" +
                                std::to_string(tu.phoneTraceSitesTotal) + ")";
                }
                const std::string ptDesc =
                    !tu.phoneTraceActive && !tu.phoneTraceError.empty()
                        ? std::string("PhoneTrace V3 failed closed: ") + tu.phoneTraceError + ". " + kDevModeWarning
                        : (!tu.phoneTraceActive
                               ? std::string("DevMode: PhoneTrace V3 is enabled in KuroMDRenu.ini (zero hooks armed yet). Restart the game to arm 3 host-managed VISE hooks (H01/H06/H13). ") +
                                     kDevModeWarning
                               : std::string("DevMode: PhoneTrace V3 (-10s..+15s rolling window, auto-extended to 45s + crash-surviving KuroPhoneTail.txt across 3 host-managed VISE hooks: H01/H06/H13). Press ") +
                                     (tu.phoneTraceKeyLabel.empty() ? "Enter" : tu.phoneTraceKeyLabel) +
                                     " in-game (menu closed) during a call to save KuroPhoneTrace_*.txt next to KuroMDRenu.ini. " +
                                     kDevModeWarning);
                rows.push_back({RowKind::Action, "Grab Phone Trace",
                                ptGrabVal,
                                ptDesc,
                                tu.phoneTraceActive, -1, ActionType::TriggerPhoneTraceGrab, 0});

                rows.push_back({RowKind::Toggle, "Phone Auto-Grab",
                                !tu.phoneTraceActive
                                    ? (!tu.phoneTraceError.empty() ? "Unavailable" : "Restart required")
                                    : (tu.phoneTraceAutoGrab ? "ON (Armed)" : "OFF"),
                                std::string("DevMode: auto-captures -10s..+15s KuroPhoneAuto_*.txt on player incoming ring (CREATE 15 / SET 15) or DnD block (observational only). ") +
                                    kDevModeWarning,
                                tu.phoneTraceActive, -1, ActionType::TogglePhoneAutoGrab, 0});
            }

            if (tu.combatTraceOptIn) {
                const std::string ctKeyTag = tu.combatTraceKeyLabel.empty() ? "" : (" [" + tu.combatTraceKeyLabel + "]");
                std::string ctGrabVal;
                if (!tu.combatTraceActive) {
                    ctGrabVal = !tu.combatTraceError.empty() ? "Unavailable" : "Restart required";
                } else if (tu.combatTraceCapturing) {
                    ctGrabVal = "Capturing (" + std::to_string(tu.combatTraceRemSec) + "s)";
                } else {
                    ctGrabVal = "Grab" + ctKeyTag + " (" + std::to_string(tu.combatTraceSitesOk) + "/" +
                                std::to_string(tu.combatTraceSitesTotal) + ")";
                }
                const std::string ctDesc =
                    !tu.combatTraceActive && !tu.combatTraceError.empty()
                        ? std::string("Combat Trace V2 failed closed: ") + tu.combatTraceError + ". " + kDevModeWarning
                        : (!tu.combatTraceActive
                               ? std::string("DevMode: Combat Trace Finder V2 is enabled in KuroMDRenu.ini (zero hooks armed yet). Restart the game to arm 10 host-managed forced-melee VISE hooks (C01..C10). ") +
                                     kDevModeWarning
                               : std::string("DevMode: Combat Trace Finder V2 (-10s..+15s manual + -5s..+5s auto-grab across 10 forced-melee VISE hooks C01..C10 with gun/melee/unarmed/other + ped/veh/obj/unk tagging). Press ") +
                                     (tu.combatTraceKeyLabel.empty() ? "Enter" : tu.combatTraceKeyLabel) +
                                     " in-game (menu closed) to grab (press again to flush early) into KuroCombatTrace_*.txt. " +
                                     kDevModeWarning);
                rows.push_back({RowKind::Action, "Grab Combat Trace V2",
                                ctGrabVal,
                                ctDesc,
                                tu.combatTraceActive, -1, ActionType::TriggerCombatTraceGrab, 0});

                std::string ctAutoVal = !tu.combatTraceActive
                    ? (!tu.combatTraceError.empty() ? "Unavailable" : "Restart required")
                    : (tu.combatTraceAutoGrab ? "ON (Armed)" : "OFF");
                if (tu.combatTraceActive && tu.combatTraceAutoSaved > 0u) {
                    ctAutoVal += " [" + std::to_string(tu.combatTraceAutoSaved) + "]";
                }
                rows.push_back({RowKind::Toggle, "Combat Auto-Grab",
                                ctAutoVal,
                                std::string("DevMode: automatically captures -5s..+5s KuroCombatAuto_*_<gun|melee|unarmed|other>_<ped|veh|obj|unk>.txt whenever your player triggers forced melee (C06 divert, C02 start, C04 strike, or C10 strike queue). ") +
                                    kDevModeWarning,
                                tu.combatTraceActive, -1, ActionType::ToggleCombatAutoGrab, 0});
            }
        }

        rows.push_back({RowKind::Info, "Unlock Engine",
                        tu.unlockEngineReady ? (tu.unlockTableLoaded ? "18/18 Anchors (Live)" : "18/18 Anchors (Standby)") : "Unavailable",
                        tu.unlockEngineDetail.empty() ? "g_unlock_mgr + CInventory engine (18/18 verified anchors)." : tu.unlockEngineDetail,
                        true, -1, ActionType::None, 0});

        rows.push_back({RowKind::Action, "Reload Config", "KuroMDRenu.ini",
                        "Reload hotwireKey and [Unlocks] workshopIds from KuroMDRenu.ini.",
                        true, -1, ActionType::ReloadConfig, 0});
        selected = std::min(selected, static_cast<int>(rows.size()) - 1);
        return;
    }

    if (page == Page::CyberpunkWip) {
        rows.push_back({RowKind::Info, "Warning", "DevMode Active",
                        kDevModeWarning,
                        true, -1, ActionType::None, 0});
        rows.push_back({RowKind::Info, "QuickHack (WIP)", "Foundation only",
                        std::string("TAB + scroll wheel QuickHack foundation is staged offline; zero runtime hooks installed yet. ") + kDevModeWarning,
                        true, -1, ActionType::None, 0});
        rows.push_back({RowKind::Info, "Sandevistan (WIP)", "Foundation only",
                        std::string("Sandevistan time-dilation arbitration foundation is staged offline; zero runtime hooks installed yet. ") + kDevModeWarning,
                        true, -1, ActionType::None, 0});
        selected = std::min(selected, static_cast<int>(rows.size()) - 1);
        return;
    }

    // Page::CameraFix
    const auto& cf = view.cameraFix;
    const bool canToggleCf = cf.available && !cf.standaloneConflict;
    rows.push_back({RowKind::Toggle, "Enable No Forced Cam", cf.enabled ? "ON" : "OFF",
                    canToggleCf
                        ? "Default OFF. Flips atomic policy only (never installs/removes detours on toggle). Gated by Story Lock."
                        : (cf.detail.empty() ? "No Forced Cam is unavailable (anchors/detour/conflict)." : cf.detail),
                    canToggleCf, -1, ActionType::ToggleCameraFix, 0});
    rows.push_back({RowKind::Info, "Status", cf.status,
                    cf.detail.empty()
                        ? "Inactive = OFF; Active = suppressing in free roam (or Story Lock OFF); Blocked = paused by Story Lock."
                        : cf.detail,
                    true, -1, ActionType::None, 0});
    rows.push_back({RowKind::Toggle, "Suppress Vehicle Cam", cf.suppressVehicleCam ? "ON" : "OFF",
                    "Blocks vehicle slow-mo cinematic activation (0x8EDAEADB) at SM3 ContextUpdate + forces vehicle setter false while active.",
                    canToggleCf, -1, ActionType::ToggleCameraFixSuppressVehicle, 0});
    rows.push_back({RowKind::Toggle, "Suppress Combat Killcam", cf.suppressCombatCam ? "ON" : "OFF",
                    "Blocks combat headshot/execute killcam activation (0xBAEE1CD8) and coupled slot-0 slow-mo at SM3 ContextUpdate while active.",
                    canToggleCf, -1, ActionType::ToggleCameraFixSuppressCombat, 0});
    rows.push_back({RowKind::Toggle, "Exit Active Cinematics", cf.exitActiveCinematics ? "ON" : "OFF",
                    "Calls _TRIGGER_CINEMATIC_CAM_EXIT while in-vehicle (+0x3F7 bit 3) when director rendering is active and no script force bits are set.",
                    canToggleCf, -1, ActionType::ToggleCameraFixExitCinematics, 0});
    rows.push_back({RowKind::Toggle, "Diagnostics", cf.diagnostics ? "ON" : "OFF",
                    "Logs hook events, director state changes, and read-only time-scale transitions.",
                    canToggleCf, -1, ActionType::ToggleCameraFixDiagnostics, 0});
    if (view.devMode && cf.cameraTraceEnabled) {
        const std::string dumpKeyVal = cf.cameraDumpKeyLabel.empty() ? "Write .txt" : ("Key: " + cf.cameraDumpKeyLabel);
        rows.push_back({RowKind::Action, "Dump Camera State", dumpKeyVal,
                        std::string("DevMode: writes KuroCameraState_*.txt (camera natives, FOV, CameraManager +0x230..+0x43F, director vtable, time-scale, recent hooks). ") +
                            (cf.cameraDumpKeyLabel.empty()
                                 ? std::string("Manual hotkey OFF (set cameraDumpKey in KuroMDRenu.ini to bind).")
                                 : ("Hotkey " + cf.cameraDumpKeyLabel + " also triggers -10s..+10s trace.")) +
                            " " + kDevModeWarning,
                        true, -1, ActionType::DumpCameraSnapshot, 0});
        rows.push_back({RowKind::Toggle, "Camera Auto-Grab",
                        cf.cameraAutoGrab ? (cf.cameraRollingArmed ? "ON (Armed)" : "ON") : "OFF",
                        std::string("DevMode: auto-writes KuroCameraAuto_*.txt on cinematic or slow-mo triggers. OFF by default. Manual capture keeps its 10s pre-roll either way. ") +
                            kDevModeWarning,
                        true, -1, ActionType::ToggleCameraAutoGrab, 0});
        std::string traceVal;
        if (cf.cameraTraceRecording) {
            traceVal = "Capturing (" + std::to_string(cf.cameraTraceRemainingSec) + "s)";
        } else {
            traceVal = cf.cameraDiagReady ? "Trigger -10s..+10s" : "State -10s..+10s";
        }
        rows.push_back({RowKind::Action, "Record Camera Trace", traceVal,
                        std::string("DevMode: captures -10s pre-roll + 10s post-roll of PlayBehaviourById/PushBehaviourStack calls + CameraManager/behavHash/FOV/slot-0 transitions into KuroCameraTrace_*.txt. ") +
                            kDevModeWarning,
                        true, -1, ActionType::ToggleCameraTraceRecord, 0});
    }
    rows.push_back({RowKind::Info, "Detour & Guard", cf.detourDetail,
                    "One-shot <=8-byte atomic near-relay detour installed once on first eligible live tick; pass-through when disabled or Story-Lock-blocked.",
                    true, -1, ActionType::None, 0});
    selected = std::min(selected, static_cast<int>(rows.size()) - 1);
}

MenuAction MenuModel::handle(const MenuInput& input) {
    MenuAction action;
    if (input.toggleOpen) {
        open = !open;
        if (open) {
            page = Page::Home;
            selected = 0;
            profileKnown.fill(false);
        } else if (namePromptMode != NamePromptMode::None) {
            namePromptMode = NamePromptMode::None;
            namePromptDraft.clear();
            namePromptOriginalName.clear();
        }
        return action;
    }
    if (!open) return action;
    if (input.closeEsc) {
        if (page == Page::SavedVehicleNamePrompt) {
            action = {ActionType::CancelSavedVehicleName, static_cast<int>(page), -1, 0, 0.0f, {}};
            return action;
        }
        if (page == Page::SavedVehicleDeleteConfirm) {
            page = Page::SavedVehicleDetail;
            selected = 0;
        } else if (page == Page::SavedVehicleDetail) {
            page = Page::SavedVehicles;
            selected = 0;
        } else if (page != Page::Home) {
            page = Page::Home;
            selected = 0;
        } else {
            open = false;
        }
        return action;
    }
    if (rows.empty()) return action;

    if (input.navUp) {
        selected = (selected + static_cast<int>(rows.size()) - 1) % static_cast<int>(rows.size());
        return action;
    }
    if (input.navDown) {
        selected = (selected + 1) % static_cast<int>(rows.size());
        return action;
    }

    Row& row = rows[static_cast<std::size_t>(selected)];
    if (!row.enabled) return action;

    if (row.kind == RowKind::Choice && row.action == ActionType::SavedVehiclePickPreset) {
        if (input.navLeft) {
            namePromptPresetIdx = (namePromptPresetIdx + kNamePresetCount - 1) % kNamePresetCount;
            row.value = presetLabelFor(namePromptPresetIdx, namePromptOriginalName);
        } else if (input.navRight) {
            namePromptPresetIdx = (namePromptPresetIdx + 1) % kNamePresetCount;
            row.value = presetLabelFor(namePromptPresetIdx, namePromptOriginalName);
        } else if (input.confirm) {
            namePromptDraft = presetLabelFor(namePromptPresetIdx, namePromptOriginalName);
        }
        return action;
    }

    if (row.kind == RowKind::Choice && row.action == ActionType::SavedVehiclePickChar) {
        if (input.navLeft) {
            namePromptCharIdx = (namePromptCharIdx + kNameCharCount - 1) % kNameCharCount;
            row.value = charDisplayFor(namePromptCharIdx);
        } else if (input.navRight) {
            namePromptCharIdx = (namePromptCharIdx + 1) % kNameCharCount;
            row.value = charDisplayFor(namePromptCharIdx);
        } else if (input.confirm && namePromptDraft.size() < 64u) {
            const int wrapped = ((namePromptCharIdx % kNameCharCount) + kNameCharCount) % kNameCharCount;
            namePromptDraft.push_back(kNameCharPalette[wrapped]);
        }
        return action;
    }

    if (row.kind == RowKind::Choice) {
        if (input.navLeft) {
            profilePick[row.character] = (profilePick[row.character] + kProfileCount - 1) % kProfileCount;
            row.value = profileName(profilePick[row.character]);
        } else if (input.navRight) {
            profilePick[row.character] = (profilePick[row.character] + 1) % kProfileCount;
            row.value = profileName(profilePick[row.character]);
        } else if (input.confirm) {
            action = {ActionType::SetProfile, static_cast<int>(page), row.character, profilePick[row.character], 0.0f};
        }
        return action;
    }

    if (row.kind == RowKind::Adjust) {
        if (input.navLeft) {
            scorePick[row.character] = clampScore(scorePick[row.character] - 1.0f);
            row.value = std::to_string(static_cast<int>(scorePick[row.character])) + " (" +
                        MenuModel::profileName(MenuModel::profileFromScore(scorePick[row.character])) + ")";
        } else if (input.navRight) {
            scorePick[row.character] = clampScore(scorePick[row.character] + 1.0f);
            row.value = std::to_string(static_cast<int>(scorePick[row.character])) + " (" +
                        MenuModel::profileName(MenuModel::profileFromScore(scorePick[row.character])) + ")";
        } else if (input.confirm) {
            action = {ActionType::SetScore, static_cast<int>(page), row.character, 0, scorePick[row.character]};
        }
        return action;
    }

    if (input.confirm) {
        if (row.kind == RowKind::Link) {
            action = {ActionType::OpenPage, row.targetPage, -1, 0, 0.0f, {}};
        } else if (row.action == ActionType::OpenSavedVehicleDetail) {
            selectedSavedVehicleName = row.label;
            page = Page::SavedVehicleDetail;
            selected = 0;
        } else if (row.action == ActionType::OpenSavedVehicleRename) {
            namePromptMode         = NamePromptMode::RenameExisting;
            namePromptOriginalName = selectedSavedVehicleName;
            namePromptDraft        = selectedSavedVehicleName;
            namePromptPresetIdx    = 0;
            namePromptCharIdx      = 0;
            page = Page::SavedVehicleNamePrompt;
            selected = 1;  // Focus Confirm Rename right away
        } else if (row.action == ActionType::SavedVehicleNameBackspace) {
            if (!namePromptDraft.empty()) namePromptDraft.pop_back();
        } else if (row.action == ActionType::SavedVehicleNameClear) {
            namePromptDraft.clear();
        } else if (row.action == ActionType::OpenSavedVehicleDeleteConfirm) {
            page = Page::SavedVehicleDeleteConfirm;
            selected = 0;
        } else if (row.action == ActionType::SavedVehiclesPrevPage) {
            if (savedVehiclesPage > 0) --savedVehiclesPage;
            selected = 0;
        } else if (row.action == ActionType::SavedVehiclesNextPage) {
            ++savedVehiclesPage;
            selected = 0;
        } else if (row.kind == RowKind::Toggle || row.kind == RowKind::Action) {
            std::string targetName;
            if (row.action == ActionType::SpawnSavedVehicle ||
                row.action == ActionType::ApplySavedVehicleToCurrent ||
                row.action == ActionType::OverwriteSavedVehicle ||
                row.action == ActionType::ConfirmDeleteSavedVehicle) {
                targetName = selectedSavedVehicleName;
            } else if (row.action == ActionType::CommitSavedVehicleName) {
                targetName = namePromptDraft;
            }
            action = {row.action, static_cast<int>(page), row.character, 0, 0.0f, std::move(targetName)};
        }
    }
    return action;
}

} // namespace kuro
