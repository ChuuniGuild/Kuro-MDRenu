#include "menu_model.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace kuro {

const char* MenuModel::pageName(Page page) {
    switch (page) {
    case Page::Criminal:      return "Criminal Profile";
    case Page::Focus:         return "Focus";
    case Page::PlayerControl: return "PlayerControl";
    case Page::CameraFix:     return "CameraFix";
    default:                  return "Kuro MDRenu";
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
    // Verified classifier thresholds: boundary belongs to the lower tier.
    if (score > -11.0f) return 0;
    if (score > -41.0f) return 1;
    if (score > -71.0f) return 2;
    return 3;
}

void MenuModel::rebuild(const FeatureView& view) {
    rows.clear();
    selected = std::max(0, selected);
    unlimitedFocus = view.unlimitedFocus;

    if (page == Page::Home) {
        std::string criminalValue = view.criminalAvailable ? "Available" : "Unavailable";
        if (view.criminalAvailable) {
            criminalValue = MenuModel::profileName(view.characters[0].profile);
            criminalValue += " / ";
            criminalValue += MenuModel::profileName(view.characters[1].profile);
        }
        rows.push_back({RowKind::Link, "Criminal Profile", criminalValue,
                        "View or set each character's profile, exact score, and profile lock. Gated by Story Lock.",
                        view.criminalAvailable, 0, ActionType::OpenPage, static_cast<int>(Page::Criminal)});
        rows.push_back({RowKind::Link, "Focus",
                        view.focusAvailable ? (view.unlimitedFocus ? "Unlimited: ON" : "Unlimited: OFF") : "Unavailable",
                        "Keep Focus topped up or refill now. Independent of Story Lock; respects story Focus unlock.",
                        view.focusAvailable, 1, ActionType::OpenPage, static_cast<int>(Page::Focus)});
        rows.push_back({RowKind::Link, "PlayerControl", view.playerControl.status,
                        view.playerControl.detail.empty()
                            ? "On-foot ragdoll & vehicle physics control (default OFF). Independent of Story Lock."
                            : view.playerControl.detail,
                        true, -1, ActionType::OpenPage, static_cast<int>(Page::PlayerControl)});
        rows.push_back({RowKind::Link, "CameraFix", view.cameraFix.status,
                        view.cameraFix.detail.empty()
                            ? "Disable cinematic vehicle/director camera (default OFF). Gated by Story Lock."
                            : view.cameraFix.detail,
                        true, -1, ActionType::OpenPage, static_cast<int>(Page::CameraFix)});
        rows.push_back({RowKind::Toggle, "Story Lock", view.storyLock ? "ON" : "OFF",
                        "ON (default, session-only): blocks CameraFix & Criminal Profile during missions/cutscenes/unknown state. PlayerControl and Focus stay independent.",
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
            if (!profileKnown[i] || !known) {
                profilePick[i] = known ? c.profile : 0;
                profileKnown[i] = known;
            }
            if (!known) scorePick[i] = 0.0f;
            const std::string prefix = names[i];
            rows.push_back({RowKind::Choice, prefix + " - Profile",
                            known ? MenuModel::profileName(profilePick[i]) : "Unknown",
                            known ? "Current: " + std::string(MenuModel::profileName(c.profile)) +
                                        " | Left/Right chooses, Enter applies."
                                  : "This character's profile record is not available yet.",
                            known && !view.storyBlocked, i, ActionType::SetProfile, 0});
            rows.push_back({RowKind::Adjust, prefix + " - Score",
                            known ? (std::to_string(static_cast<int>(scorePick[i])) + "  (current " +
                                     std::to_string(static_cast<int>(c.score)) + ")")
                                  : "Unknown",
                            "Exact temperament score from -100 to +10. Left/Right adjusts, Enter applies.",
                            known && !view.storyBlocked, i, ActionType::SetScore, 0});
            rows.push_back({RowKind::Toggle, prefix + " - Lock Profile", c.locked ? "ON" : "OFF",
                            "Keeps this profile and score fixed while enabled. Gated by Story Lock.",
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
                            ? "Default OFF. Disabling cleanly releases ragdoll (no snap) and unfreezes vehicles. Independent of Story Lock."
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
        rows.push_back({RowKind::Toggle, "Release Mode", pc.blendAfterSettle ? "Blend after settle" : "Natural",
                        "Natural (default): stops forces on release with no auto-snap; press N to cut. Blend after settle: timed fallback cut.",
                        canToggle, -1, ActionType::TogglePlayerControlReleaseMode, 0});
        rows.push_back({RowKind::Action, "Reload Config", "KuroMDRenu.ini",
                        "Reload [PlayerControl] tuning from KuroMDRenu.ini (replaces retired standalone F9 reload).",
                        true, -1, ActionType::ReloadConfig, 0});
        rows.push_back({RowKind::Info, "Controls (Gen-5)", "Mouse3 / WASD / X Z",
                        "Hold Mouse3 | WASD move | X/Z up/down | Shift x3, Ctrl x10, both x30 | RMB freeze | Space spin | Q hop | N cut.",
                        true, -1, ActionType::None, 0});
        selected = std::min(selected, static_cast<int>(rows.size()) - 1);
        return;
    }

    // Page::CameraFix
    const auto& cf = view.cameraFix;
    const bool canToggleCf = cf.available && !cf.standaloneConflict;
    rows.push_back({RowKind::Toggle, "Enable CameraFix", cf.enabled ? "ON" : "OFF",
                    canToggleCf
                        ? "Default OFF. Flips atomic policy only (never installs/removes detours on toggle). Gated by Story Lock."
                        : (cf.detail.empty() ? "CameraFix is unavailable (anchors/detour/conflict)." : cf.detail),
                    canToggleCf, -1, ActionType::ToggleCameraFix, 0});
    rows.push_back({RowKind::Info, "Status", cf.status,
                    cf.detail.empty()
                        ? "Inactive = OFF; Active = suppressing in free roam (or Story Lock OFF); Blocked = paused by Story Lock."
                        : cf.detail,
                    true, -1, ActionType::None, 0});
    rows.push_back({RowKind::Toggle, "Suppress Vehicle Cam", cf.suppressVehicleCam ? "ON" : "OFF",
                    "Intercepts vehicle cinematic setter and forwards original(false) to clear bit 5 while active.",
                    canToggleCf, -1, ActionType::ToggleCameraFixSuppressVehicle, 0});
    rows.push_back({RowKind::Toggle, "Exit Active Cinematics", cf.exitActiveCinematics ? "ON" : "OFF",
                    "Calls _TRIGGER_CINEMATIC_CAM_EXIT when director rendering is active and no script force bits are set.",
                    canToggleCf, -1, ActionType::ToggleCameraFixExitCinematics, 0});
    rows.push_back({RowKind::Toggle, "Diagnostics", cf.diagnostics ? "ON" : "OFF",
                    "Logs hook events, director state changes, and read-only time-scale transitions.",
                    canToggleCf, -1, ActionType::ToggleCameraFixDiagnostics, 0});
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
        }
        return action;
    }
    if (!open) return action;
    if (input.closeEsc) {
        if (page != Page::Home) {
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
            row.value = std::to_string(static_cast<int>(scorePick[row.character]));
        } else if (input.navRight) {
            scorePick[row.character] = clampScore(scorePick[row.character] + 1.0f);
            row.value = std::to_string(static_cast<int>(scorePick[row.character]));
        } else if (input.confirm) {
            action = {ActionType::SetScore, static_cast<int>(page), row.character, 0, scorePick[row.character]};
        }
        return action;
    }

    if (input.confirm) {
        if (row.kind == RowKind::Link) {
            action = {ActionType::OpenPage, row.targetPage, -1, 0, 0.0f};
        } else if (row.kind == RowKind::Toggle || row.kind == RowKind::Action) {
            action = {row.action, static_cast<int>(page), row.character, 0, 0.0f};
        }
    }
    return action;
}

} // namespace kuro
