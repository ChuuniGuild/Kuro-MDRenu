// pt_config.h -- PhoneTrace V3 module-local INI (passive full-session log switch).
// Section [phone_trace]; when enabled=0 (the default) passive logging is off.
// PhoneTrace V3 hooks are NEVER armed automatically by DevMode alone; they require
// explicit opt-in via [General] phoneTraceEnabled = true, [General] phoneDnd = true,
// or [phone_trace] enabled = 1 in KuroMDRenu-PhoneTrace.ini.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace pt {

struct Config {
    bool        enabled = false;  // Default OFF
    std::string logDir;           // empty -> plugin directory (next to KuroMDRenu.ini)

    bool operator==(const Config&) const noexcept = default;
};

// Default empty -> uses the plugin folder (next to KuroMDRenu.ini) when log_dir is omitted.
inline constexpr const char* kDefaultLogDir = "";
inline constexpr const char* kIniFileName = "KuroMDRenu-PhoneTrace.ini";

// Pure text parser (host-independent, unit-tested). Unknown keys/sections are
// tolerated (this INI is module-local and NOT the strict-parsed KuroMDRenu.ini).
void parseConfigText(std::string_view text, Config& out) noexcept;

// Loads <moduleDir>\KuroMDRenu-PhoneTrace.ini. Missing file -> default Config
// (enabled=false). Returns the parsed config.
Config loadConfigFile(const std::wstring& moduleDir);

}  // namespace pt
