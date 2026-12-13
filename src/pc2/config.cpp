#include "config.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace pc2 {

namespace {

std::string trim(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string toLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string toUpper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string stripComment(const std::string& line) {
    size_t pos = line.find_first_of(";#");
    return pos == std::string::npos ? line : line.substr(0, pos);
}

bool parseBool(const std::string& v, bool& out) {
    const std::string l = toLower(trim(v));
    if (l == "1" || l == "true" || l == "yes" || l == "on") {
        out = true;
        return true;
    }
    if (l == "0" || l == "false" || l == "no" || l == "off") {
        out = false;
        return true;
    }
    return false;
}

bool parseFloat(const std::string& v, float& out) {
    const std::string t = trim(v);
    if (t.empty()) return false;
    char* end = nullptr;
    const float f = std::strtof(t.c_str(), &end);
    if (end == t.c_str() || *end != '\0' || !std::isfinite(f)) return false;
    out = f;
    return true;
}

bool parseUint(const std::string& v, uint32_t& out) {
    const std::string t = trim(v);
    if (t.empty() || t[0] == '-') return false;
    char* end = nullptr;
    const unsigned long u = std::strtoul(t.c_str(), &end, 0);
    if (end == t.c_str() || *end != '\0') return false;
    out = static_cast<uint32_t>(u);
    return true;
}

bool parseInt(const std::string& v, int32_t& out) {
    const std::string t = trim(v);
    if (t.empty()) return false;
    char* end = nullptr;
    const long i = std::strtol(t.c_str(), &end, 0);
    if (end == t.c_str() || *end != '\0') return false;
    out = static_cast<int32_t>(i);
    return true;
}

}  // namespace

bool parseVirtualKey(const std::string& raw, int& vkOut) {
    const std::string u = toUpper(trim(raw));
    if (u.empty()) return false;

    if (u == "LBUTTON" || u == "MOUSE1" || u == "LMB") { vkOut = 0x01; return true; }
    if (u == "RBUTTON" || u == "MOUSE2" || u == "RMB") { vkOut = 0x02; return true; }
    if (u == "MBUTTON" || u == "MOUSE3" || u == "MMB") { vkOut = 0x04; return true; }
    if (u == "XBUTTON1" || u == "MOUSE4")              { vkOut = 0x05; return true; }
    if (u == "XBUTTON2" || u == "MOUSE5")              { vkOut = 0x06; return true; }
    if (u == "SHIFT" || u == "LSHIFT")                 { vkOut = 0x10; return true; }
    if (u == "CONTROL" || u == "CTRL" || u == "LCTRL") { vkOut = 0x11; return true; }
    if (u == "ALT" || u == "MENU")                     { vkOut = 0x12; return true; }
    if (u == "SPACE")                                  { vkOut = 0x20; return true; }
    if (u == "TAB")                                    { vkOut = 0x09; return true; }
    if (u == "ESC" || u == "ESCAPE")                   { vkOut = 0x1B; return true; }
    if (u == "NONE" || u == "OFF")                     { vkOut = 0;    return true; }

    if (u.size() == 1) {
        const unsigned char ch = static_cast<unsigned char>(u[0]);
        if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) {
            vkOut = static_cast<int>(ch);
            return true;
        }
    }

    if (u.size() >= 2 && u[0] == 'F') {
        uint32_t fnum = 0;
        if (parseUint(u.substr(1), fnum) && fnum >= 1 && fnum <= 24) {
            vkOut = static_cast<int>(0x70 + (fnum - 1));
            return true;
        }
    }

    if (u.size() > 2 && u[0] == '0' && u[1] == 'X') {
        uint32_t hex = 0;
        if (parseUint(u, hex) && hex <= 0xFE) {
            vkOut = static_cast<int>(hex);
            return true;
        }
    }

    return false;
}

void parseConfigText(const std::string& text, Config& out) {
    std::istringstream in(text);
    std::string rawLine;
    std::string section;

    while (std::getline(in, rawLine)) {
        const std::string line = trim(stripComment(rawLine));
        if (line.empty()) continue;

        if (line.front() == '[' && line.back() == ']') {
            section = toLower(trim(line.substr(1, line.size() - 2)));
            continue;
        }

        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;

        const std::string key = toLower(trim(line.substr(0, eq)));
        const std::string val = trim(line.substr(eq + 1));

        if (section == "keys") {
            if (key == "activatemode" || key == "activate_mode") {
                const std::string lv = toLower(val);
                if (lv == "hold") out.activateMode = ActivateMode::Hold;
                else if (lv == "toggle") out.activateMode = ActivateMode::Toggle;
                continue;
            }
            int vk = 0;
            if (!parseVirtualKey(val, vk)) continue;
            if (key == "activate" || key == "activatekey")      out.keyActivate = vk;
            else if (key == "freeze" || key == "freezekey")     out.keyFreeze = vk;
            else if (key == "fast" || key == "fastkey")         out.keyFast = vk;
            else if (key == "turbo" || key == "turbokey" ||
                     key == "fast2" || key == "speed2")         out.keyTurbo = vk;
            else if (key == "slow" || key == "slowkey")         out.keySlow = vk;
            else if (key == "up" || key == "upkey")             out.keyUp = vk;
            else if (key == "down" || key == "downkey")         out.keyDown = vk;
            else if (key == "hop" || key == "hopkey")           out.keyHop = vk;
            else if (key == "spin" || key == "spinkey" ||
                     key == "rotate" || key == "rotatekey")     out.keySpin = vk;
            else if (key == "cut" || key == "cutkey")           out.keyCut = vk;
            else if (key == "reload" || key == "reloadkey")     out.keyReload = vk;
            else if (key == "hud" || key == "hudkey")           out.keyHud = vk;
        } else if (section == "ragdoll") {
            if (key == "requestclass") {
                const std::string lv = toLower(val);
                if (lv == "fallback") out.requestClass = RagdollClass::Fallback;
                else if (lv == "switch") out.requestClass = RagdollClass::Switch;
            } else if (key == "releasemode") {
                const std::string lv = toLower(val);
                if (lv == "natural") out.releaseMode = ReleaseMode::Natural;
                else if (lv == "blend_after_settle") out.releaseMode = ReleaseMode::BlendAfterSettle;
            } else if (key == "settlespeed") {
                float f = 0.0f;
                if (parseFloat(val, f)) out.settleSpeed = std::clamp(f, 0.05f, 10.0f);
            } else if (key == "settleholdms") {
                uint32_t u = 0;
                if (parseUint(val, u)) out.settleHoldMs = std::clamp(u, 50u, 5000u);
            } else if (key == "settlemaxms") {
                uint32_t u = 0;
                if (parseUint(val, u)) out.settleMaxMs = std::clamp(u, 500u, 30000u);
            } else if (key == "pendingtimeoutms") {
                uint32_t u = 0;
                if (parseUint(val, u)) out.pendingTimeoutMs = std::clamp(u, 250u, 10000u);
            } else if (key == "dropcooldownms") {
                uint32_t u = 0;
                if (parseUint(val, u)) out.dropCooldownMs = std::clamp(u, 100u, 5000u);
            } else if (key == "maxdropreplacements") {
                uint32_t u = 0;
                if (parseUint(val, u)) out.maxDropReplacements = std::clamp(u, 0u, 8u);
            } else if (key == "unblockgetuponsettle") {
                parseBool(val, out.unblockGetupOnSettle);
            } else if (key == "enginewaitaftersettlems") {
                uint32_t u = 0;
                if (parseUint(val, u)) out.engineWaitAfterSettleMs = std::clamp(u, 250u, 15000u);
            } else if (key == "naturalobservemaxms") {
                uint32_t u = 0;
                if (parseUint(val, u)) out.naturalObserveMaxMs = std::clamp(u, 500u, 30000u);
            } else if (key == "cutrearmms") {
                uint32_t u = 0;
                if (parseUint(val, u)) out.cutRearmMs = std::clamp(u, 0u, 500u);
            } else if (key == "impactproof") {
                parseBool(val, out.impactProof);
            }
        } else if (section == "onfootforce") {
            if (key == "forcetype") {
                int32_t i = 0;
                // Byte-verified Americas dispatch table accepts 0..5 (6+ is silent no-op).
                if (parseInt(val, i)) out.footForceType = std::clamp(i, 0, 5);
            } else if (key == "baseforce") {
                float f = 0.0f;
                if (parseFloat(val, f)) out.footBaseForce = std::clamp(f, 0.1f, 500.0f);
            } else if (key == "verticalforce") {
                float f = 0.0f;
                if (parseFloat(val, f)) out.footVertForce = std::clamp(f, 0.1f, 500.0f);
            } else if (key == "hopforce") {
                float f = 0.0f;
                if (parseFloat(val, f)) out.footHopForce = std::clamp(f, 0.0f, 300.0f);
            } else if (key == "hopcooldownms") {
                uint32_t u = 0;
                if (parseUint(val, u)) out.footHopCooldown = std::clamp(u, 50u, 5000u);
            } else if (key == "hopmaxheight") {
                float f = 0.0f;
                if (parseFloat(val, f)) out.footHopMaxH = std::clamp(f, 0.1f, 10.0f);
            } else if (key == "fastscale") {
                float f = 0.0f;
                if (parseFloat(val, f)) out.footFastScale = std::clamp(f, 0.1f, 50.0f);
            } else if (key == "turboscale" || key == "fast2scale" || key == "speed2scale") {
                float f = 0.0f;
                if (parseFloat(val, f)) out.footTurboScale = std::clamp(f, 0.1f, 50.0f);
            } else if (key == "slowscale") {
                float f = 0.0f;
                if (parseFloat(val, f)) out.footSlowScale = std::clamp(f, 0.05f, 10.0f);
            } else if (key == "camrotunits") {
                const std::string lv = toLower(val);
                if (lv == "radians" || lv == "rad") out.camRotDegrees = false;
                else if (lv == "degrees" || lv == "deg") out.camRotDegrees = true;
            }
        } else if (section == "vehicle") {
            if (key == "enabled") {
                parseBool(val, out.vehicleEnabled);
            } else if (key == "forcetype") {
                int32_t i = 0;
                // Types 0..3 are torque-capable force-at-offset for vehicle push + spin couples.
                if (parseInt(val, i)) out.vehicleForceType = std::clamp(i, 0, 3);
            } else if (key == "baseforce") {
                float f = 0.0f;
                if (parseFloat(val, f)) out.vehicleBaseForce = std::clamp(f, 0.1f, 1000.0f);
            } else if (key == "verticalforce") {
                float f = 0.0f;
                if (parseFloat(val, f)) out.vehicleVertForce = std::clamp(f, 0.1f, 1000.0f);
            } else if (key == "hopforce") {
                float f = 0.0f;
                if (parseFloat(val, f)) out.vehicleHopForce = std::clamp(f, 0.0f, 500.0f);
            } else if (key == "hopcooldownms") {
                uint32_t u = 0;
                if (parseUint(val, u)) out.vehicleHopCooldown = std::clamp(u, 50u, 5000u);
            } else if (key == "spinscale") {
                float f = 0.0f;
                if (parseFloat(val, f)) out.vehicleSpinScale = std::clamp(f, 0.05f, 10.0f);
            } else if (key == "fastscale") {
                float f = 0.0f;
                if (parseFloat(val, f)) out.vehicleFastScale = std::clamp(f, 0.1f, 50.0f);
            } else if (key == "turboscale" || key == "fast2scale" || key == "speed2scale") {
                float f = 0.0f;
                if (parseFloat(val, f)) out.vehicleTurboScale = std::clamp(f, 0.1f, 50.0f);
            } else if (key == "slowscale") {
                float f = 0.0f;
                if (parseFloat(val, f)) out.vehicleSlowScale = std::clamp(f, 0.05f, 10.0f);
            } else if (key == "impactproof") {
                parseBool(val, out.vehicleImpactProof);
            }
        } else if (section == "hud") {
            if (key == "enabled") parseBool(val, out.hudEnabled);
            else if (key == "notifications") parseBool(val, out.notifications);
            else if (key == "verboselog") parseBool(val, out.verboseLog);
        }
    }
}

bool loadConfigFile(const std::wstring& path, Config& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    Config fresh;
    parseConfigText(ss.str(), fresh);
    out = fresh;
    return true;
}

}  // namespace pc2
