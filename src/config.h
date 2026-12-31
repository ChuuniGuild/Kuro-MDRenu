#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "cf/config.h"
#include "menu_model.h"
#include "pc2/config.h"
#include "ra/ra_engine.h"
#include "unlocks.h"

namespace kuro {

struct KuroConfig {
    int hotkey = 0x7A;                 // VK_F11
    int hotwireKey = 'L';              // VK 'L' (0 = disabled); vehicle hotwire bypass hotkey
    bool devMode = false;              // Default OFF; master gate for diagnostic traces/dumps and WIP features (INI-only; the menu never writes it)
    bool cameraTraceEnabled = false;   // DevMode + INI-only: opt-in for camera state dump, rolling -10s..+10s trace & auto-grab (0 hooks/overhead when false)
    int cameraDumpKey = 0;             // Default NONE (0 = disabled); DevMode + cameraTraceEnabled manual camera dump/trace hotkey
    bool cameraAutoGrab = false;       // DevMode + cameraTraceEnabled: auto-capture -10s..+10s rolling trace when cinematic/slow-mo triggers
    bool paynSprayTraceEnabled = false;// DevMode + INI-only: opt-in for surgical Pay 'n' Spray observer (0 hooks/overhead when false)
    int paynSprayObsKey = 0;           // Default NONE (0 = disabled); DevMode + paynSprayTraceEnabled start/stop hotkey
    bool phoneTraceEnabled = false;    // DevMode + INI-only: opt-in for PhoneTrace V3 (3 host-managed VISE hooks: H01/H06/H13; restart required)
    int phoneTraceKey = 0;             // Default NONE (0 = disabled); DevMode + phoneTraceEnabled -10s..+15s phone trace grab hotkey
    bool phoneAutoGrab = true;         // DevMode + phoneTraceEnabled: auto-capture -10s..+15s KuroPhoneAuto_*.txt on player call ring or DnD block
    bool combatTraceEnabled = false;   // DevMode + INI-only: opt-in for Combat Trace Finder V2 (10 host-managed VISE hooks; restart required)
    int combatTraceKey = 'O';          // VK 'O' (0 = disabled); main active trace manual -10s..+15s combat trace grab (or early-flush) hotkey
    bool combatAutoGrab = true;        // DevMode + combatTraceEnabled: auto-capture -5s..+5s KuroCombatAuto_*_<wpn>_<tgt>.txt on local-player melee triggers
    bool unlockTraceEnabled = false;   // DevMode + INI-only: opt-in for Record Unlock Polls & Dump Unlock Snapshot (0 hooks/overhead when false)
    bool vehicleDiagEnabled = false;   // DevMode + INI-only: opt-in for Dump Vehicle Info menu action (hidden when false)
    bool phoneDnd = false;             // Do Not Disturb (native goal context 0x61C1B6BF incoming-call suppression; zero hooks; default OFF; saved automatically)
    bool playerControlEnabled = true;  // Default ON
    bool unlimitedFocus = false;       // Default OFF; [Focus] unlimited
    bool jasonLock = false;
    bool luciaLock = false;
    pc2::Config playerControl{};
    cf::Config cameraFix{};
    ra::RaConfig restrictedAreas{};
    UnlockConfig unlocks{};

    KuroConfig() noexcept {
        // Retire dead F10 HUD, standalone F9 reload, standalone CameraFix hotkey, and redundant Scope.
        playerControl.hudEnabled = false;
        playerControl.keyHud     = 0;
        playerControl.keyReload  = 0;
        cameraFix.enabled        = false;
        cameraFix.hotkeyVk       = 0;
        cameraFix.scope          = cf::Scope::FreeRoam;
    }

    bool operator==(const KuroConfig&) const = default;
};

// Backward-compatible v0.1.0 hotkey helpers.
int parseHotkey(const std::string& value, int fallback = 0x7A); // VK_F11
int loadHotkey(const std::filesystem::path& iniPath);

// Strict unified v0.2.0 INI parser:
// - Supports backward-compatible root hotkey=F11 and sections [General], [PlayerControl], [NoForcedCam], [Focus], [CriminalProfile], [Unlocks]
//   (plus optional legacy pasted PlayerControl sections [Keys]/[Ragdoll]/[OnFootForce]/[Vehicle]/[Hud]).
// - Story Lock always boots ON and is never loaded/persisted OFF.
// - Malformed syntax or invalid typed values fail closed (returns false and leaves `out` untouched).
bool parseUnifiedConfigText(std::string_view text,
                             KuroConfig& out,
                             std::string* errorOut = nullptr) noexcept;

bool loadUnifiedConfigFile(const std::filesystem::path& iniPath,
                            KuroConfig& out,
                            std::string* errorOut = nullptr);

// Merge a reloaded disk snapshot into live state. Fields changed on disk win;
// unchanged enable/toggle fields keep their in-menu session values.
KuroConfig mergeUnifiedConfigReload(const KuroConfig& lastDisk,
                                     const KuroConfig& reloaded,
                                     const KuroConfig& live);

// --- Automatic persistence of menu toggles ---------------------------------------------
// Menu toggles that are written straight back to KuroMDRenu.ini when they change.
// Story Lock is deliberately absent (it boots ON every launch and is never persisted) and so is
// DevMode (a manual, INI-only switch that the menu neither shows nor writes).
enum class PersistedSetting : std::uint8_t {
    UnlimitedFocus,
    PlayerControlEnabled,
    PlayerControlVehicle,
    PlayerControlActivateMode,
    PlayerControlReleaseMode,
    NoForcedCamEnabled,
    NoForcedCamSuppressVehicle,
    NoForcedCamSuppressCombat,
    NoForcedCamExitCinematics,
    NoForcedCamDiagnostics,
    CriminalJasonLock,
    CriminalLuciaLock,
    PhoneDnd,
    RestrictedAreasEnabled,
    RestrictedAreasUseWeapons,
    RestrictedAreasAttackAnyone,
    RestrictedAreasSpareStory,
    RestrictedAreasStealCars,
};
inline constexpr std::size_t kPersistedSettingCount = 18u;
inline constexpr std::array<PersistedSetting, kPersistedSettingCount> kPersistedSettings{{
    PersistedSetting::UnlimitedFocus,
    PersistedSetting::PlayerControlEnabled,
    PersistedSetting::PlayerControlVehicle,
    PersistedSetting::PlayerControlActivateMode,
    PersistedSetting::PlayerControlReleaseMode,
    PersistedSetting::NoForcedCamEnabled,
    PersistedSetting::NoForcedCamSuppressVehicle,
    PersistedSetting::NoForcedCamSuppressCombat,
    PersistedSetting::NoForcedCamExitCinematics,
    PersistedSetting::NoForcedCamDiagnostics,
    PersistedSetting::CriminalJasonLock,
    PersistedSetting::CriminalLuciaLock,
    PersistedSetting::PhoneDnd,
    PersistedSetting::RestrictedAreasEnabled,
    PersistedSetting::RestrictedAreasUseWeapons,
    PersistedSetting::RestrictedAreasAttackAnyone,
    PersistedSetting::RestrictedAreasSpareStory,
    PersistedSetting::RestrictedAreasStealCars,
}};

struct PersistedSettingAction {
    PersistedSetting setting;
    ActionType      action;
    int             character = -1; // -1 for actions independent of character
};

// The one menu action that flips each persisted setting.
inline constexpr std::array<PersistedSettingAction, kPersistedSettingCount> kPersistedSettingActions{{
    {PersistedSetting::UnlimitedFocus,             ActionType::ToggleUnlimitedFocus},
    {PersistedSetting::PlayerControlEnabled,       ActionType::TogglePlayerControl},
    {PersistedSetting::PlayerControlVehicle,       ActionType::TogglePlayerControlVehicle},
    {PersistedSetting::PlayerControlActivateMode,  ActionType::TogglePlayerControlActivateMode},
    {PersistedSetting::PlayerControlReleaseMode,   ActionType::TogglePlayerControlReleaseMode},
    {PersistedSetting::NoForcedCamEnabled,         ActionType::ToggleCameraFix},
    {PersistedSetting::NoForcedCamSuppressVehicle, ActionType::ToggleCameraFixSuppressVehicle},
    {PersistedSetting::NoForcedCamSuppressCombat,  ActionType::ToggleCameraFixSuppressCombat},
    {PersistedSetting::NoForcedCamExitCinematics,  ActionType::ToggleCameraFixExitCinematics},
    {PersistedSetting::NoForcedCamDiagnostics,     ActionType::ToggleCameraFixDiagnostics},
    {PersistedSetting::CriminalJasonLock,          ActionType::ToggleLock, 0},
    {PersistedSetting::CriminalLuciaLock,          ActionType::ToggleLock, 1},
    {PersistedSetting::PhoneDnd,                   ActionType::TogglePhoneDnd},
    {PersistedSetting::RestrictedAreasEnabled,     ActionType::ToggleRestrictedAreas},
    {PersistedSetting::RestrictedAreasUseWeapons,  ActionType::ToggleRestrictedUseWeapons},
    {PersistedSetting::RestrictedAreasAttackAnyone,ActionType::ToggleRestrictedAttackAnyone},
    {PersistedSetting::RestrictedAreasSpareStory,  ActionType::ToggleRestrictedSpareStory},
    {PersistedSetting::RestrictedAreasStealCars,   ActionType::ToggleRestrictedStealCars},
}};

// The persisted setting a menu action flips, or nullopt for actions that are never saved
// (Story Lock, Reload Config, Refill Focus, one-shot dumps/unlocks, DevMode tools).
[[nodiscard]] constexpr std::optional<PersistedSetting> persistedSettingFor(ActionType action, int character = -1) noexcept {
    for (const auto& entry : kPersistedSettingActions) {
        if (entry.action == action && (entry.character < 0 || entry.character == character)) return entry.setting;
    }
    return std::nullopt;
}

// Section and key of a persisted setting in KuroMDRenu.ini, e.g. "[NoForcedCam] diagnostics" (for logs).
[[nodiscard]] constexpr std::string_view persistedSettingIniName(PersistedSetting setting) noexcept {
    switch (setting) {
    case PersistedSetting::CriminalJasonLock:       return "[CriminalProfile] jasonLock";
    case PersistedSetting::CriminalLuciaLock:       return "[CriminalProfile] luciaLock";
    case PersistedSetting::UnlimitedFocus:             return "[Focus] unlimited";
    case PersistedSetting::PlayerControlEnabled:       return "[PlayerControl] enabled";
    case PersistedSetting::PlayerControlVehicle:       return "[PlayerControl] vehicleEnabled";
    case PersistedSetting::PlayerControlActivateMode:  return "[PlayerControl] activateMode";
    case PersistedSetting::PlayerControlReleaseMode:   return "[PlayerControl] releaseMode";
    case PersistedSetting::NoForcedCamEnabled:         return "[NoForcedCam] enabled";
    case PersistedSetting::NoForcedCamSuppressVehicle: return "[NoForcedCam] suppressVehicleCam";
    case PersistedSetting::NoForcedCamSuppressCombat:  return "[NoForcedCam] suppressCombatCam";
    case PersistedSetting::NoForcedCamExitCinematics:  return "[NoForcedCam] exitActiveCinematics";
    case PersistedSetting::NoForcedCamDiagnostics:     return "[NoForcedCam] diagnostics";
    case PersistedSetting::PhoneDnd:                   return "[General] phoneDnd";
    case PersistedSetting::RestrictedAreasEnabled:     return "[RestrictedAreas] enabled";
    case PersistedSetting::RestrictedAreasUseWeapons:  return "[RestrictedAreas] useWeapons";
    case PersistedSetting::RestrictedAreasAttackAnyone:return "[RestrictedAreas] attackAnyone";
    case PersistedSetting::RestrictedAreasSpareStory:  return "[RestrictedAreas] spareStoryCharacters";
    case PersistedSetting::RestrictedAreasStealCars:   return "[RestrictedAreas] stealCars";
    }
    return "setting";
}

// Canonical, strict-parseable text for a whole KuroConfig, laid out like the shipped KuroMDRenu.ini.
// Used only when the file has to be created. Never emits storyLock or retired keys.
std::string serializeUnifiedConfigText(const KuroConfig& cfg);

// Surgical updater: rewrites exactly one persisted setting inside existing INI text.
// Every other byte is preserved: comments, blank lines, line endings, key order, alias and legacy
// section/key names, inline comments, DevMode, hotkeys, tuning, and workshopIds. A setting without a
// line yet is added to the first of its sections that exists (the section is appended when none do).
// A hand-written `storyLock = false` (ignored by the parser) is rewritten to `true`.
// `diskText` must strict-parse; otherwise returns false and leaves textOut untouched.
bool applyPersistedSettingText(std::string_view diskText,
                               PersistedSetting setting,
                               const KuroConfig& live,
                               std::string& textOut,
                               std::string* errorOut = nullptr);

// The settings a save works from: the last state read from disk, with only the persisted menu toggles
// taken from the live session. DevMode, hotkeys, tuning, and workshopIds can therefore only ever come
// from the file itself, and an emptied workshopIds stays empty.
KuroConfig configForSave(const KuroConfig& lastDisk, const KuroConfig& live);

// Identity of the INI on disk: last-write time plus size. The size catches an edit that lands in the
// same timestamp tick on file systems with coarse write-time granularity.
struct UnifiedConfigStamp {
    uint64_t writeTime = 0u;
    uint64_t size      = 0u;
    [[nodiscard]] constexpr bool operator==(const UnifiedConfigStamp&) const noexcept = default;
};

// What a successful save established on disk.
struct UnifiedConfigSave {
    KuroConfig       onDisk{};  // strict parse of the bytes now in the file
    UnifiedConfigStamp stamp{}; // the file's identity after the replace (hand it to UnifiedConfigWatcher::accept)
};

// Saves one persisted setting to KuroMDRenu.ini:
// - existing file: only that setting's line(s) change (see applyPersistedSettingText)
// - no file yet:   a complete INI is created from `live`
// - a file that does not strict-parse or cannot be read: refused and left untouched
// The result is strict-parsed before anything is written, then written to KuroMDRenu.ini.tmp, flushed
// to disk, and moved over KuroMDRenu.ini in one step, so a crash mid-save never leaves a half-written INI
// and the watcher never reads a half-written file.
bool saveUnifiedConfigSetting(const std::filesystem::path& iniPath,
                              PersistedSetting setting,
                              const KuroConfig& live,
                              UnifiedConfigSave* saveOut = nullptr,
                              std::string* errorOut = nullptr) noexcept;

// 1 Hz KuroMDRenu.ini watcher, polled from the script tick. Kuro's own saves call accept(), so
// they are never mistaken for an external edit and never trigger a reload.
class UnifiedConfigWatcher {
public:
    // Records the file's current identity without reloading (at boot and after every reload).
    void observe(const std::filesystem::path& iniPath) noexcept;
    // Records the identity of Kuro's own save.
    void accept(const UnifiedConfigSave& save) noexcept { last_ = save.stamp; }
    // True at most once per 1000 ms: the file changed since it was last observed (an external edit).
    bool poll(const std::filesystem::path& iniPath, uint64_t nowMs) noexcept;
    // True when the file differs from what was last observed, throttle aside: an edit the poll has not
    // applied yet. Run before a save, so the save's new write time cannot hide that edit.
    [[nodiscard]] bool pending(const std::filesystem::path& iniPath) const noexcept;

    [[nodiscard]] const UnifiedConfigStamp& lastStamp() const noexcept { return last_; }

private:
    UnifiedConfigStamp last_{};
    uint64_t           nextCheckMs_ = 0u;
};

// Resolves the canonical plugins\ directory from a loaded module's directory.
// Under VISE v0.4.0+ hot-reload (enable_plugin_watch = true), modules load from
// plugins\.vise-hot\<name>.<gen>.<pid>.asi; strip trailing ".vise-hot" so INI,
// assets, and diagnostic dumps always stay in plugins\.
std::wstring resolvePluginDirectory(std::wstring moduleDir);

} // namespace kuro
