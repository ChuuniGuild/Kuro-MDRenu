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
    case Page::CameraFix:     return "No Forced Cam";
    case Page::ToolsUnlocks:  return "Tools & Unlocks";
    case Page::CyberpunkWip:  return "Cyberpunk (WIP)";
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

    // Bounce back to Home if DevMode (or legacy WIP page) is off while viewing Page::CyberpunkWip.
    if ((!view.devMode || !kEnableLegacyDevDumps) && page == Page::CyberpunkWip) {
        page = Page::Home;
        selected = 0;
    }

    if (page == Page::Home) {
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
        {
            const auto& tu = view.toolsUnlocks;
            const std::string tuVal = tu.hotwireKeyLabel.empty() ? "Hotwire / Unlocks"
                                                                 : ("Hotwire: " + tu.hotwireKeyLabel);
            rows.push_back({RowKind::Link, "Tools & Unlocks", tuVal,
                            view.devMode
                                ? ("Vehicle hotwire bypass (hotkey " +
                                   (tu.hotwireKeyLabel.empty() ? std::string("OFF") : tu.hotwireKeyLabel) +
                                   "), bank/workshop unlocks, and DevMode vehicle diagnostic tools.")
                                : ("Vehicle hotwire bypass (hotkey " +
                                   (tu.hotwireKeyLabel.empty() ? std::string("OFF") : tu.hotwireKeyLabel) +
                                   "), bank account unlock, and workshop unlock engine."),
                            true, -1, ActionType::OpenPage, static_cast<int>(Page::ToolsUnlocks)});
        }
        if (view.devMode && kEnableLegacyDevDumps) {
            rows.push_back({RowKind::Link, "Cyberpunk (WIP)", "DevMode / Staging",
                            std::string("In-progress QuickHack & Sandevistan staging (not yet hooked). ") + kDevModeWarning,
                            true, -1, ActionType::OpenPage, static_cast<int>(Page::CyberpunkWip)});
        }
        rows.push_back({RowKind::Toggle, "Story Lock", view.storyLock ? "ON" : "OFF",
                        "ON (default, session-only): blocks No Forced Cam, Criminal Profile & Unlock writes during missions/cutscenes/unknown state. PlayerControl and Focus stay independent.",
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
                            ? ((view.devMode && kEnableLegacyDevDumps)
                                   ? "Add captured workshop IDs to [Unlocks] workshopIds in KuroMDRenu.ini (use Record Unlock Polls below). Gated by Story Lock."
                                   : "Add captured workshop IDs to [Unlocks] workshopIds in KuroMDRenu.ini. Gated by Story Lock.")
                            : (view.storyBlocked
                                   ? "Blocked by Story Lock (mission/cutscene/unknown). Toggle Story Lock OFF or enter free roam."
                                   : "Applies verified g_unlock_mgr flags (0x0E/0x0A) and verifies readback. Persists on save."),
                        canUnlockWorkshops, -1, ActionType::UnlockWorkshops, 0});

        const bool anyRegBusy = tu.vehicleRegBusy || tu.vehicleRegPnsBusy;
        std::string vehRegPnsVal;
        if (tu.vehicleRegPnsFaulted) {
            vehRegPnsVal = "Faulted";
        } else if (tu.vehicleRegPnsBusy) {
            vehRegPnsVal = "Running...";
        } else if (tu.vehicleRegBusy) {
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

        if (view.devMode) {
            if (kEnableLegacyDevDumps) {
                std::string pollVal;
                if (!tu.unlockEngineReady) {
                    pollVal = "Unavailable";
                } else if (tu.pollRecording) {
                    pollVal = "Recording (" + std::to_string(tu.pollRemainingSec) + "s)";
                } else {
                    pollVal = "Start 15s";
                }
                rows.push_back({RowKind::Action, "Record Unlock Polls", pollVal,
                                std::string("DevMode: opt-in read-only observer on UNLOCK_IS_UNLOCKED (0x01500390) for 15s; saves KuroUnlockPolls_*.txt next to INI and unhooks cleanly. ") +
                                    kDevModeWarning,
                                tu.unlockEngineReady, -1, ActionType::ToggleUnlockPollRecord, 0});

                rows.push_back({RowKind::Action, "Dump Unlock Snapshot",
                                tu.unlockEngineReady ? "Write .txt" : "Unavailable",
                                std::string("DevMode: read-only dump of g_unlock_mgr, inventory tree, and diagnostics next to KuroMDRenu.ini. ") +
                                    kDevModeWarning,
                                tu.unlockEngineReady, -1, ActionType::DumpUnlockSnapshot, 0});
            }

            rows.push_back({RowKind::Action, "Dump Vehicle Info",
                            "Write .txt",
                            std::string("DevMode: read-only Dump v5 (property garages 0x7802A00F, vehicle_storage, entity item binding, owner, transport flag 77, item+0x44, StoredVehicleState refs & twin candidates) into KuroVehicleInfo_*.txt. ") +
                                kDevModeWarning,
                            true, -1, ActionType::DumpVehicleInfo, 0});

            std::string vehRegVal;
            if (tu.vehicleRegBusy) {
                vehRegVal = "Running...";
            } else if (tu.vehicleRegPnsBusy) {
                vehRegVal = "Locked";
            } else if (!tu.vehicleRegReady) {
                vehRegVal = "Unavailable";
            } else if (view.storyBlocked) {
                vehRegVal = "Blocked";
            } else {
                vehRegVal = "Auto Slot";
            }
            const bool canVehReg = tu.vehicleRegReady && !anyRegBusy && !view.storyBlocked;
            rows.push_back({RowKind::Action, "Register Car - Forced (Exp)",
                            vehRegVal,
                            view.storyBlocked
                                ? std::string("Blocked by Story Lock (mission/cutscene/unknown). DevMode Forced path: direct C++ engine/native registration (ItemDB storage item, inline vehMeta, INVENTORY::_SET_ITEM_FOR_ENTITY native bind, ENTITY::_SET_ENTITY_OWNER, park-first no-eviction). ") +
                                      kDevModeWarning
                                : std::string("DevMode Forced path (BACKUP SAVE ONLY): direct C++ engine/native registration; resolves ItemDB storage item, writes inline vehMeta, binds via INVENTORY::_SET_ITEM_FOR_ENTITY + ENTITY::_SET_ENTITY_OWNER, park-first no-eviction; writes KuroVehicleReg_NativeV51_*.txt. ") +
                                      kDevModeWarning,
                            canVehReg, -1, ActionType::RegisterCurrentVehicle, 0});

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
    if (view.devMode && kEnableLegacyDevDumps) {
        const std::string dumpKeyVal = cf.cameraDumpKeyLabel.empty() ? "Write .txt" : ("Key: " + cf.cameraDumpKeyLabel);
        rows.push_back({RowKind::Action, "Dump Camera State", dumpKeyVal,
                        std::string("DevMode: writes KuroCameraState_*.txt (camera natives, FOV, CameraManager +0x230..+0x43F, director vtable, time-scale, recent hooks). Hotkey ") +
                            (cf.cameraDumpKeyLabel.empty() ? std::string("OFF") : cf.cameraDumpKeyLabel) +
                            " also triggers -10s..+10s trace. " + kDevModeWarning,
                        true, -1, ActionType::DumpCameraSnapshot, 0});
        rows.push_back({RowKind::Toggle, "Camera Auto-Grab",
                        cf.cameraAutoGrab ? (cf.cameraRollingArmed ? "ON (Armed)" : "ON") : "OFF",
                        std::string("DevMode: keeps a rolling -10s..+10s pre-roll buffer + PlayBehaviour/PushStack observers and auto-writes KuroCameraAuto_*.txt whenever a vehicle/combat cinematic or slot-0 slow-mo triggers. ") +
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
            action = {ActionType::OpenPage, row.targetPage, -1, 0, 0.0f};
        } else if (row.kind == RowKind::Toggle || row.kind == RowKind::Action) {
            action = {row.action, static_cast<int>(page), row.character, 0, 0.0f};
        }
    }
    return action;
}

} // namespace kuro
