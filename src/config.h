#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#include "cf/config.h"
#include "pc2/config.h"
#include "unlocks.h"

namespace kuro {

struct KuroConfig {
    int hotkey = 0x75;                 // VK_F6
    int hotwireKey = 'L';              // VK 'L' (0 = disabled); vehicle hotwire bypass hotkey
    bool devMode = false;              // Default OFF; gates diagnostic dumps/observers and WIP features
    int cameraDumpKey = 'O';           // VK 'O' (0 = disabled); DevMode-only camera dump + -10s..+10s trace hotkey
    int paynSprayObsKey = 0x77;        // VK_F8 (0 = disabled); DevMode-only Pay 'n' Spray observer start/stop hotkey
    bool cameraAutoGrab = true;        // DevMode only: auto-capture -10s..+10s rolling trace when cinematic/slow-mo triggers
    bool playerControlEnabled = true;  // Default ON
    pc2::Config playerControl{};
    cf::Config cameraFix{};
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
};

// Backward-compatible v0.1.0 hotkey helpers.
int parseHotkey(const std::string& value, int fallback = 0x75); // VK_F6
int loadHotkey(const std::filesystem::path& iniPath);

// Strict unified v0.2.0 INI parser:
// - Supports backward-compatible root hotkey=F6 and sections [General], [PlayerControl], [CameraFix]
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

// Resolves the canonical plugins\ directory from a loaded module's directory.
// Under VISE v0.4.0+ hot-reload (enable_plugin_watch = true), modules load from
// plugins\.vise-hot\<name>.<gen>.<pid>.asi; strip trailing ".vise-hot" so INI,
// assets, and diagnostic dumps always stay in plugins\.
std::wstring resolvePluginDirectory(std::wstring moduleDir);

} // namespace kuro
