#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#include "cf/config.h"
#include "pc2/config.h"

namespace kuro {

struct KuroConfig {
    int hotkey = 0x75;                 // VK_F6
    bool playerControlEnabled = true;  // Default ON
    pc2::Config playerControl{};
    cf::Config cameraFix{};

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

} // namespace kuro
