#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "types.h"

namespace cf {

struct Config {
    bool     enabled                 = false;            // Default OFF
    Scope    scope                   = Scope::FreeRoam;  // Default free_roam
    bool     suppressVehicleCam      = true;
    bool     suppressCombatCam       = true;
    bool     exitActiveCinematics    = true;
    bool     diagnostics             = true;
    int      hotkeyVk                = 0x76;             // VK_F7
    uint32_t exitRetryMs             = 250u;
    uint32_t maxExitAttempts         = 6u;
    bool     observeHeadshotRegister = true;             // Transparent pass-through diagnostic only

    bool operator==(const Config&) const noexcept = default;
};

// Pure parsers (host-independent and unit-tested).
bool parseHotkeySpec(std::string_view spec, int& vkOut) noexcept;
bool parseScopeSpec(std::string_view spec, Scope& scopeOut) noexcept;
void parseConfigText(std::string_view text, Config& out) noexcept;
bool loadConfigFile(const std::wstring& path, Config& out);

}  // namespace cf
