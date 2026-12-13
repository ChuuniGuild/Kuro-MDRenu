#include "config.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace cf {

namespace {

std::string_view trimView(std::string_view sv) noexcept {
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front()))) {
        sv.remove_prefix(1u);
    }
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back()))) {
        sv.remove_suffix(1u);
    }
    return sv;
}

std::string toLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const char ch : sv) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

std::string toUpperAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (const char ch : sv) {
        out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
    }
    return out;
}

bool parseBool(std::string_view raw, bool fallback) noexcept {
    const std::string lower = toLowerAscii(trimView(raw));
    if (lower == "1" || lower == "true" || lower == "yes" || lower == "on") return true;
    if (lower == "0" || lower == "false" || lower == "no" || lower == "off") return false;
    return fallback;
}

uint32_t parseUintClamped(std::string_view raw, uint32_t fallback, uint32_t lo, uint32_t hi) noexcept {
    const std::string s(trimView(raw));
    if (s.empty()) return fallback;
    char* end = nullptr;
    const unsigned long v = std::strtoul(s.c_str(), &end, 0);
    if (end == s.c_str() || *end != '\0') return fallback;
    return static_cast<uint32_t>(std::clamp<unsigned long>(v, lo, hi));
}

}  // namespace

bool parseScopeSpec(std::string_view spec, Scope& scopeOut) noexcept {
    const std::string lower = toLowerAscii(trimView(spec));
    if (lower == "off" || lower == "disabled" || lower == "none") {
        scopeOut = Scope::Off;
        return true;
    }
    if (lower == "free_roam" || lower == "freeroam" || lower == "free_roam_only") {
        scopeOut = Scope::FreeRoam;
        return true;
    }
    if (lower == "always" || lower == "all") {
        scopeOut = Scope::Always;
        return true;
    }
    return false;
}

bool parseHotkeySpec(std::string_view spec, int& vkOut) noexcept {
    const std::string upper = toUpperAscii(trimView(spec));
    if (upper.empty()) return false;

    if (upper == "NONE" || upper == "OFF" || upper == "0") {
        vkOut = 0;
        return true;
    }

    // F1..F24 -> 0x70..0x87
    if (upper.size() >= 2u && upper[0] == 'F' &&
        std::isdigit(static_cast<unsigned char>(upper[1]))) {
        char* end = nullptr;
        const long fn = std::strtol(upper.c_str() + 1, &end, 10);
        if (end != upper.c_str() + 1 && *end == '\0' && fn >= 1 && fn <= 24) {
            vkOut = 0x70 + static_cast<int>(fn - 1);
            return true;
        }
    }

    if (upper == "INSERT" || upper == "INS") { vkOut = 0x2D; return true; }
    if (upper == "DELETE" || upper == "DEL") { vkOut = 0x2E; return true; }
    if (upper == "HOME")                     { vkOut = 0x24; return true; }
    if (upper == "END")                      { vkOut = 0x23; return true; }
    if (upper == "PAGEUP" || upper == "PGUP")   { vkOut = 0x21; return true; }
    if (upper == "PAGEDOWN" || upper == "PGDN") { vkOut = 0x22; return true; }
    if (upper == "PAUSE")                    { vkOut = 0x13; return true; }
    if (upper == "SCROLLLOCK")               { vkOut = 0x91; return true; }

    if (upper.size() == 1u) {
        const unsigned char c = static_cast<unsigned char>(upper[0]);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
            vkOut = static_cast<int>(c);
            return true;
        }
    }

    // Numeric VK (hex 0x76 or decimal 118)
    char* end = nullptr;
    const long num = std::strtol(upper.c_str(), &end, 0);
    if (end != upper.c_str() && *end == '\0' && num >= 1 && num <= 0xFE) {
        vkOut = static_cast<int>(num);
        return true;
    }

    return false;
}

void parseConfigText(std::string_view text, Config& out) noexcept {
    // Strip optional UTF-8 BOM
    if (text.size() >= 3u &&
        static_cast<unsigned char>(text[0]) == 0xEFu &&
        static_cast<unsigned char>(text[1]) == 0xBBu &&
        static_cast<unsigned char>(text[2]) == 0xBFu) {
        text.remove_prefix(3u);
    }

    bool inSection = true;
    std::size_t pos = 0u;
    while (pos < text.size()) {
        std::size_t eol = text.find('\n', pos);
        if (eol == std::string_view::npos) eol = text.size();
        std::string_view line = text.substr(pos, eol - pos);
        pos = (eol < text.size()) ? (eol + 1u) : text.size();

        const std::size_t hashPos = line.find('#');
        if (hashPos != std::string_view::npos) line = line.substr(0u, hashPos);
        const std::size_t semiPos = line.find(';');
        if (semiPos != std::string_view::npos) line = line.substr(0u, semiPos);

        line = trimView(line);
        if (line.empty()) continue;

        if (line.front() == '[') {
            const std::size_t close = line.find(']');
            if (close != std::string_view::npos && trimView(line.substr(close + 1u)).empty()) {
                const std::string sec = toLowerAscii(trimView(line.substr(1u, close - 1u)));
                inSection = (sec == "noforcedcam" || sec == "no_forced_cam" ||
                             sec == "camerafix" || sec == "camera_fix");
            } else {
                inSection = false;
            }
            continue;
        }
        if (!inSection) continue;

        const std::size_t eq = line.find('=');
        if (eq == std::string_view::npos) continue;

        const std::string key = toLowerAscii(trimView(line.substr(0u, eq)));
        const std::string_view val = trimView(line.substr(eq + 1u));

        if (key == "enabled") {
            out.enabled = parseBool(val, out.enabled);
        } else if (key == "scope") {
            Scope parsed = out.scope;
            if (parseScopeSpec(val, parsed)) out.scope = parsed;
        } else if (key == "suppressvehiclecam") {
            out.suppressVehicleCam = parseBool(val, out.suppressVehicleCam);
        } else if (key == "suppresscombatcam") {
            out.suppressCombatCam = parseBool(val, out.suppressCombatCam);
        } else if (key == "exitactivecinematics") {
            out.exitActiveCinematics = parseBool(val, out.exitActiveCinematics);
        } else if (key == "diagnostics") {
            out.diagnostics = parseBool(val, out.diagnostics);
        } else if (key == "hotkey") {
            int vk = out.hotkeyVk;
            if (parseHotkeySpec(val, vk)) out.hotkeyVk = vk;
        } else if (key == "exitretryms") {
            out.exitRetryMs = parseUintClamped(val, out.exitRetryMs, 50u, 10000u);
        } else if (key == "maxexitattempts") {
            out.maxExitAttempts = parseUintClamped(val, out.maxExitAttempts, 1u, 32u);
        } else if (key == "observeheadshotregister") {
            out.observeHeadshotRegister = parseBool(val, out.observeHeadshotRegister);
        }
    }
}

bool loadConfigFile(const std::wstring& path, Config& out) {
    Config parsed{};
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        out = parsed;
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    parseConfigText(ss.str(), parsed);
    out = parsed;
    return true;
}

}  // namespace cf
