#include "config.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <sstream>
#include <vector>

namespace kuro {
namespace {

std::string trim(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

void setErr(std::string* out, const std::string& msg) noexcept {
    if (!out) return;
    try {
        *out = msg;
    } catch (...) {
    }
}

bool parseBoolStrict(const std::string& v, bool& out) noexcept {
    const std::string l = lower(trim(v));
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

bool parseFloatStrict(const std::string& v, float& out) noexcept {
    const std::string t = trim(v);
    if (t.empty()) return false;
    errno = 0;
    char* end = nullptr;
    const float f = std::strtof(t.c_str(), &end);
    if (errno == ERANGE || end == t.c_str() || *end != '\0' || !std::isfinite(f)) return false;
    out = f;
    return true;
}

bool parseUintStrict(const std::string& v, uint32_t& out) noexcept {
    const std::string t = trim(v);
    if (t.empty() || t[0] == '-' || t[0] == '+') return false;
    errno = 0;
    char* end = nullptr;
    const unsigned long long u = std::strtoull(t.c_str(), &end, 0);
    if (errno == ERANGE || end == t.c_str() || *end != '\0' ||
        u > static_cast<unsigned long long>(std::numeric_limits<uint32_t>::max())) {
        return false;
    }
    out = static_cast<uint32_t>(u);
    return true;
}

bool parseIntStrict(const std::string& v, int32_t& out) noexcept {
    const std::string t = trim(v);
    if (t.empty()) return false;
    errno = 0;
    char* end = nullptr;
    const long long i = std::strtoll(t.c_str(), &end, 0);
    if (errno == ERANGE || end == t.c_str() || *end != '\0' ||
        i < static_cast<long long>(std::numeric_limits<int32_t>::min()) ||
        i > static_cast<long long>(std::numeric_limits<int32_t>::max())) {
        return false;
    }
    out = static_cast<int32_t>(i);
    return true;
}

bool parseHotkeyStrict(const std::string& value, int& vkOut) noexcept {
    const std::string key = lower(trim(value));
    if (key.empty()) return false;
    if (key.size() > 1 && key.front() == 'f') {
        errno = 0;
        char* end = nullptr;
        const long number = std::strtol(key.c_str() + 1, &end, 10);
        if (errno == 0 && end && *end == '\0' && number >= 1 && number <= 24) {
            vkOut = VK_F1 + static_cast<int>(number) - 1;
            return true;
        }
        return false;
    }
    if (key == "insert" || key == "ins") { vkOut = VK_INSERT; return true; }
    if (key == "home") { vkOut = VK_HOME; return true; }
    if (key == "end") { vkOut = VK_END; return true; }
    if (key == "pageup" || key == "pgup") { vkOut = VK_PRIOR; return true; }
    if (key == "pagedown" || key == "pgdn") { vkOut = VK_NEXT; return true; }
    if (key == "pause") { vkOut = VK_PAUSE; return true; }
    if (key == "scrolllock") { vkOut = VK_SCROLL; return true; }
    if (key.size() == 1 && key[0] >= 'a' && key[0] <= 'z') {
        vkOut = key[0] - 'a' + 'A';
        return true;
    }
    if (key.size() == 1 && key[0] >= '0' && key[0] <= '9') {
        vkOut = key[0];
        return true;
    }
    errno = 0;
    char* end = nullptr;
    const long number = std::strtol(key.c_str(), &end, 0);
    if (errno == 0 && end != key.c_str() && *end == '\0' && number > 0 && number <= 0xFE) {
        vkOut = static_cast<int>(number);
        return true;
    }
    return false;
}

bool applyPlayerControlKey(const std::string& key, const std::string& val, pc2::Config& pc, std::string& err) {
    if (key == "activatemode" || key == "activate_mode") {
        const std::string lv = lower(val);
        if (lv == "hold") {
            pc.activateMode = pc2::ActivateMode::Hold;
            return true;
        }
        if (lv == "toggle") {
            pc.activateMode = pc2::ActivateMode::Toggle;
            return true;
        }
        err = "invalid activateMode (expected hold or toggle)";
        return false;
    }
    if (key == "reload" || key == "reloadkey" || key == "hud" || key == "hudkey") {
        // Retired standalone keys; accept cleanly if valid VK or NONE without activating them.
        int dummy = 0;
        if (!pc2::parseVirtualKey(val, dummy)) {
            err = "invalid virtual key for retired PlayerControl key: " + key;
            return false;
        }
        return true;
    }
    int* target = nullptr;
    if (key == "activate" || key == "activatekey")      target = &pc.keyActivate;
    else if (key == "freeze" || key == "freezekey")     target = &pc.keyFreeze;
    else if (key == "fast" || key == "fastkey")         target = &pc.keyFast;
    else if (key == "turbo" || key == "turbokey" ||
             key == "fast2" || key == "speed2")         target = &pc.keyTurbo;
    else if (key == "slow" || key == "slowkey")         target = &pc.keySlow;
    else if (key == "up" || key == "upkey")             target = &pc.keyUp;
    else if (key == "down" || key == "downkey")         target = &pc.keyDown;
    else if (key == "hop" || key == "hopkey")           target = &pc.keyHop;
    else if (key == "spin" || key == "spinkey" ||
             key == "rotate" || key == "rotatekey")     target = &pc.keySpin;
    else if (key == "cut" || key == "cutkey")           target = &pc.keyCut;
    else {
        err = "unknown PlayerControl key binding: " + key;
        return false;
    }

    int vk = 0;
    if (!pc2::parseVirtualKey(val, vk)) {
        err = "invalid virtual key for PlayerControl." + key;
        return false;
    }
    *target = vk;
    return true;
}

bool applyPlayerControlRagdoll(const std::string& key, const std::string& val, pc2::Config& pc, std::string& err) {
    if (key == "requestclass") {
        const std::string lv = lower(val);
        if (lv == "fallback") pc.requestClass = pc2::RagdollClass::Fallback;
        else if (lv == "switch") pc.requestClass = pc2::RagdollClass::Switch;
        else { err = "invalid requestClass"; return false; }
    } else if (key == "releasemode") {
        const std::string lv = lower(val);
        if (lv == "natural") pc.releaseMode = pc2::ReleaseMode::Natural;
        else if (lv == "blend_after_settle") pc.releaseMode = pc2::ReleaseMode::BlendAfterSettle;
        else { err = "invalid releaseMode"; return false; }
    } else if (key == "settlespeed") {
        float f = 0.0f;
        if (!parseFloatStrict(val, f)) { err = "invalid settleSpeed"; return false; }
        pc.settleSpeed = std::clamp(f, 0.05f, 10.0f);
    } else if (key == "settleholdms") {
        uint32_t u = 0u;
        if (!parseUintStrict(val, u)) { err = "invalid settleHoldMs"; return false; }
        pc.settleHoldMs = std::clamp(u, 50u, 5000u);
    } else if (key == "settlemaxms") {
        uint32_t u = 0u;
        if (!parseUintStrict(val, u)) { err = "invalid settleMaxMs"; return false; }
        pc.settleMaxMs = std::clamp(u, 500u, 30000u);
    } else if (key == "pendingtimeoutms") {
        uint32_t u = 0u;
        if (!parseUintStrict(val, u)) { err = "invalid pendingTimeoutMs"; return false; }
        pc.pendingTimeoutMs = std::clamp(u, 250u, 10000u);
    } else if (key == "dropcooldownms") {
        uint32_t u = 0u;
        if (!parseUintStrict(val, u)) { err = "invalid dropCooldownMs"; return false; }
        pc.dropCooldownMs = std::clamp(u, 100u, 5000u);
    } else if (key == "maxdropreplacements") {
        uint32_t u = 0u;
        if (!parseUintStrict(val, u)) { err = "invalid maxDropReplacements"; return false; }
        pc.maxDropReplacements = std::clamp(u, 0u, 8u);
    } else if (key == "unblockgetuponsettle") {
        if (!parseBoolStrict(val, pc.unblockGetupOnSettle)) { err = "invalid unblockGetupOnSettle"; return false; }
    } else if (key == "enginewaitaftersettlems") {
        uint32_t u = 0u;
        if (!parseUintStrict(val, u)) { err = "invalid engineWaitAfterSettleMs"; return false; }
        pc.engineWaitAfterSettleMs = std::clamp(u, 250u, 15000u);
    } else if (key == "naturalobservemaxms") {
        uint32_t u = 0u;
        if (!parseUintStrict(val, u)) { err = "invalid naturalObserveMaxMs"; return false; }
        pc.naturalObserveMaxMs = std::clamp(u, 500u, 30000u);
    } else if (key == "cutrearmms") {
        uint32_t u = 0u;
        if (!parseUintStrict(val, u)) { err = "invalid cutRearmMs"; return false; }
        pc.cutRearmMs = std::clamp(u, 0u, 500u);
    } else if (key == "impactproof") {
        if (!parseBoolStrict(val, pc.impactProof)) { err = "invalid impactProof"; return false; }
    } else {
        err = "unknown Ragdoll key: " + key;
        return false;
    }
    return true;
}

bool applyPlayerControlOnFoot(const std::string& key, const std::string& val, pc2::Config& pc, std::string& err) {
    if (key == "forcetype" || key == "footforcetype") {
        int32_t i = 0;
        if (!parseIntStrict(val, i)) { err = "invalid forceType"; return false; }
        pc.footForceType = std::clamp(i, 0, 5);
    } else if (key == "baseforce" || key == "footbaseforce") {
        float f = 0.0f;
        if (!parseFloatStrict(val, f)) { err = "invalid baseForce"; return false; }
        pc.footBaseForce = std::clamp(f, 0.1f, 500.0f);
    } else if (key == "verticalforce" || key == "footvertforce" || key == "footverticalforce") {
        float f = 0.0f;
        if (!parseFloatStrict(val, f)) { err = "invalid verticalForce"; return false; }
        pc.footVertForce = std::clamp(f, 0.1f, 500.0f);
    } else if (key == "hopforce" || key == "foothopforce") {
        float f = 0.0f;
        if (!parseFloatStrict(val, f)) { err = "invalid hopForce"; return false; }
        pc.footHopForce = std::clamp(f, 0.0f, 300.0f);
    } else if (key == "hopcooldownms" || key == "foothopcooldownms") {
        uint32_t u = 0u;
        if (!parseUintStrict(val, u)) { err = "invalid hopCooldownMs"; return false; }
        pc.footHopCooldown = std::clamp(u, 50u, 5000u);
    } else if (key == "hopmaxheight" || key == "foothopmaxheight") {
        float f = 0.0f;
        if (!parseFloatStrict(val, f)) { err = "invalid hopMaxHeight"; return false; }
        pc.footHopMaxH = std::clamp(f, 0.1f, 10.0f);
    } else if (key == "fastscale" || key == "footfastscale") {
        float f = 0.0f;
        if (!parseFloatStrict(val, f)) { err = "invalid fastScale"; return false; }
        pc.footFastScale = std::clamp(f, 0.1f, 50.0f);
    } else if (key == "turboscale" || key == "footturboscale" ||
               key == "fast2scale" || key == "speed2scale") {
        float f = 0.0f;
        if (!parseFloatStrict(val, f)) { err = "invalid turboScale"; return false; }
        pc.footTurboScale = std::clamp(f, 0.1f, 50.0f);
    } else if (key == "slowscale" || key == "footslowscale") {
        float f = 0.0f;
        if (!parseFloatStrict(val, f)) { err = "invalid slowScale"; return false; }
        pc.footSlowScale = std::clamp(f, 0.05f, 10.0f);
    } else if (key == "camrotunits") {
        const std::string lv = lower(val);
        if (lv == "radians" || lv == "rad") pc.camRotDegrees = false;
        else if (lv == "degrees" || lv == "deg") pc.camRotDegrees = true;
        else { err = "invalid camRotUnits"; return false; }
    } else {
        err = "unknown OnFootForce key: " + key;
        return false;
    }
    return true;
}

bool applyPlayerControlVehicle(const std::string& key, const std::string& val, pc2::Config& pc, std::string& err) {
    if (key == "enabled" || key == "vehicleenabled") {
        if (!parseBoolStrict(val, pc.vehicleEnabled)) { err = "invalid vehicleEnabled"; return false; }
    } else if (key == "forcetype" || key == "vehicleforcetype") {
        int32_t i = 0;
        if (!parseIntStrict(val, i)) { err = "invalid vehicleForceType"; return false; }
        pc.vehicleForceType = std::clamp(i, 0, 3);
    } else if (key == "baseforce" || key == "vehiclebaseforce") {
        float f = 0.0f;
        if (!parseFloatStrict(val, f)) { err = "invalid vehicleBaseForce"; return false; }
        pc.vehicleBaseForce = std::clamp(f, 0.1f, 1000.0f);
    } else if (key == "verticalforce" || key == "vehicleverticalforce" || key == "vehiclevertforce") {
        float f = 0.0f;
        if (!parseFloatStrict(val, f)) { err = "invalid vehicleVerticalForce"; return false; }
        pc.vehicleVertForce = std::clamp(f, 0.1f, 1000.0f);
    } else if (key == "hopforce" || key == "vehiclehopforce") {
        float f = 0.0f;
        if (!parseFloatStrict(val, f)) { err = "invalid vehicleHopForce"; return false; }
        pc.vehicleHopForce = std::clamp(f, 0.0f, 500.0f);
    } else if (key == "hopcooldownms" || key == "vehiclehopcooldownms") {
        uint32_t u = 0u;
        if (!parseUintStrict(val, u)) { err = "invalid vehicleHopCooldownMs"; return false; }
        pc.vehicleHopCooldown = std::clamp(u, 50u, 5000u);
    } else if (key == "spinscale" || key == "vehiclespinscale") {
        float f = 0.0f;
        if (!parseFloatStrict(val, f)) { err = "invalid vehicleSpinScale"; return false; }
        pc.vehicleSpinScale = std::clamp(f, 0.05f, 10.0f);
    } else if (key == "fastscale" || key == "vehiclefastscale") {
        float f = 0.0f;
        if (!parseFloatStrict(val, f)) { err = "invalid vehicleFastScale"; return false; }
        pc.vehicleFastScale = std::clamp(f, 0.1f, 50.0f);
    } else if (key == "turboscale" || key == "vehicleturboscale" ||
               key == "fast2scale" || key == "speed2scale") {
        float f = 0.0f;
        if (!parseFloatStrict(val, f)) { err = "invalid vehicleTurboScale"; return false; }
        pc.vehicleTurboScale = std::clamp(f, 0.1f, 50.0f);
    } else if (key == "slowscale" || key == "vehicleslowscale") {
        float f = 0.0f;
        if (!parseFloatStrict(val, f)) { err = "invalid vehicleSlowScale"; return false; }
        pc.vehicleSlowScale = std::clamp(f, 0.05f, 10.0f);
    } else if (key == "impactproof" || key == "vehicleimpactproof") {
        if (!parseBoolStrict(val, pc.vehicleImpactProof)) { err = "invalid vehicleImpactProof"; return false; }
    } else {
        err = "unknown Vehicle key: " + key;
        return false;
    }
    return true;
}

bool parseOptionalHotkeyStrict(const std::string& value, int& vkOut) noexcept {
    const std::string key = lower(trim(value));
    if (key == "none" || key == "off" || key == "disabled" || key == "0") {
        vkOut = 0;
        return true;
    }
    return parseHotkeyStrict(value, vkOut);
}

bool parseUnlockIdListStrict(const std::string& value, std::vector<uint32_t>& idsOut) {
    idsOut.clear();
    const std::string t = trim(value);
    if (t.empty()) return true;
    std::size_t pos = 0u;
    while (pos < t.size()) {
        std::size_t comma = t.find(',', pos);
        if (comma == std::string::npos) comma = t.size();
        const std::string item = trim(t.substr(pos, comma - pos));
        pos = (comma < t.size()) ? (comma + 1u) : t.size();
        if (item.empty()) return false;
        uint32_t id = 0u;
        if (!parseUintStrict(item, id) || id == 0u) return false;
        if (std::find(idsOut.begin(), idsOut.end(), id) == idsOut.end()) {
            idsOut.push_back(id);
        }
    }
    return idsOut.size() <= 128u;
}

bool isKnownSection(const std::string& sec) noexcept {
    return sec == "general" ||
           sec == "focus" || sec == "criminalprofile" ||
           sec == "playercontrol" || sec == "player_control" ||
           sec == "noforcedcam" || sec == "no_forced_cam" ||
           sec == "camerafix" || sec == "camera_fix" ||
           sec == "restrictedareas" || sec == "restricted_areas" ||
           sec == "unlocks" ||
           sec == "keys" || sec == "playercontrol.keys" ||
           sec == "ragdoll" || sec == "playercontrol.ragdoll" ||
           sec == "onfootforce" || sec == "playercontrol.onfootforce" ||
           sec == "vehicle" || sec == "playercontrol.vehicle" ||
           sec == "hud" || sec == "playercontrol.hud";
}

} // namespace

int parseHotkey(const std::string& value, int fallback) {
    std::string key = lower(trim(value));
    if (key.rfind("hotkey=", 0) == 0) key = trim(key.substr(7));
    int vk = fallback;
    return parseHotkeyStrict(key, vk) ? vk : fallback;
}

int loadHotkey(const std::filesystem::path& iniPath) {
    std::ifstream file(iniPath);
    if (!file) return VK_F11;
    std::string line;
    std::string section;
    while (std::getline(file, line)) {
        const auto comment = line.find_first_of(";#");
        if (comment != std::string::npos) line.erase(comment);
        line = trim(line);
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            section = lower(trim(line.substr(1, line.size() - 2)));
            continue;
        }
        if (!section.empty() && section != "general") continue;
        const auto equals = line.find('=');
        if (equals == std::string::npos) continue;
        if (lower(trim(line.substr(0, equals))) == "hotkey") return parseHotkey(line.substr(equals + 1));
    }
    return VK_F11;
}

bool parseUnifiedConfigText(std::string_view text,
                            KuroConfig& out,
                            std::string* errorOut) noexcept {
    try {
        setErr(errorOut, {});
        if (text.size() >= 3u &&
            static_cast<unsigned char>(text[0]) == 0xEFu &&
            static_cast<unsigned char>(text[1]) == 0xBBu &&
            static_cast<unsigned char>(text[2]) == 0xBFu) {
            text.remove_prefix(3u);
        }

        KuroConfig fresh{};
        std::string section;
        std::size_t pos = 0u;
        int lineNo = 0;

        while (pos < text.size()) {
            ++lineNo;
            std::size_t eol = text.find('\n', pos);
            if (eol == std::string_view::npos) eol = text.size();
            std::string raw(text.substr(pos, eol - pos));
            pos = (eol < text.size()) ? (eol + 1u) : text.size();

            const auto comment = raw.find_first_of(";#");
            if (comment != std::string::npos) raw.erase(comment);
            const std::string line = trim(raw);
            if (line.empty()) continue;

            if (line.front() == '[') {
                const auto close = line.find(']');
                if (close == std::string::npos || close != line.size() - 1u) {
                    setErr(errorOut, "malformed section header on line " + std::to_string(lineNo));
                    return false;
                }
                section = lower(trim(line.substr(1, close - 1)));
                if (section.empty()) {
                    setErr(errorOut, "empty section header on line " + std::to_string(lineNo));
                    return false;
                }
                if (!isKnownSection(section)) {
                    setErr(errorOut, "unknown section [" + section + "] on line " + std::to_string(lineNo));
                    return false;
                }
                continue;
            }

            const auto eq = line.find('=');
            if (eq == std::string::npos) {
                setErr(errorOut, "missing '=' on line " + std::to_string(lineNo));
                return false;
            }

            const std::string key = lower(trim(line.substr(0, eq)));
            const std::string val = trim(line.substr(eq + 1));
            if (key.empty()) {
                setErr(errorOut, "empty key on line " + std::to_string(lineNo));
                return false;
            }

            if (section.empty() || section == "general") {
                if (key == "hotkey") {
                    int vk = 0;
                    if (!parseHotkeyStrict(val, vk)) {
                        setErr(errorOut, "invalid hotkey on line " + std::to_string(lineNo));
                        return false;
                    }
                    fresh.hotkey = vk;
                } else if (key == "hotwirekey" || key == "hotwire_key") {
                    int vk = 0;
                    if (!parseOptionalHotkeyStrict(val, vk)) {
                        setErr(errorOut, "invalid hotwireKey on line " + std::to_string(lineNo));
                        return false;
                    }
                    fresh.hotwireKey = vk;
                } else if (key == "devmode" || key == "dev_mode") {
                    if (!parseBoolStrict(val, fresh.devMode)) {
                        setErr(errorOut, "invalid boolean for DevMode on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "cameratraceenabled" || key == "camera_trace_enabled") {
                    if (!parseBoolStrict(val, fresh.cameraTraceEnabled)) {
                        setErr(errorOut, "invalid boolean for cameraTraceEnabled on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "cameradumpkey" || key == "camera_dump_key") {
                    int vk = 0;
                    if (!parseOptionalHotkeyStrict(val, vk)) {
                        setErr(errorOut, "invalid cameraDumpKey on line " + std::to_string(lineNo));
                        return false;
                    }
                    fresh.cameraDumpKey = vk;
                } else if (key == "paynspraytraceenabled" || key == "paynspray_trace_enabled" ||
                           key == "paynsprayobsenabled" || key == "paynspray_obs_enabled") {
                    if (!parseBoolStrict(val, fresh.paynSprayTraceEnabled)) {
                        setErr(errorOut, "invalid boolean for paynSprayTraceEnabled on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "paynsprayobskey" || key == "paynspray_obs_key") {
                    int vk = 0;
                    if (!parseOptionalHotkeyStrict(val, vk)) {
                        setErr(errorOut, "invalid paynSprayObsKey on line " + std::to_string(lineNo));
                        return false;
                    }
                    fresh.paynSprayObsKey = vk;
                } else if (key == "cameraautograb" || key == "camera_auto_grab") {
                    if (!parseBoolStrict(val, fresh.cameraAutoGrab)) {
                        setErr(errorOut, "invalid boolean for cameraAutoGrab on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "phonetraceenabled" || key == "phone_trace_enabled") {
                    if (!parseBoolStrict(val, fresh.phoneTraceEnabled)) {
                        setErr(errorOut, "invalid boolean for phoneTraceEnabled on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "phonetracekey" || key == "phone_trace_key") {
                    int vk = 0;
                    if (!parseOptionalHotkeyStrict(val, vk)) {
                        setErr(errorOut, "invalid phoneTraceKey on line " + std::to_string(lineNo));
                        return false;
                    }
                    fresh.phoneTraceKey = vk;
                } else if (key == "phoneautograb" || key == "phone_auto_grab") {
                    if (!parseBoolStrict(val, fresh.phoneAutoGrab)) {
                        setErr(errorOut, "invalid boolean for phoneAutoGrab on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "combattraceenabled" || key == "combat_trace_enabled") {
                    if (!parseBoolStrict(val, fresh.combatTraceEnabled)) {
                        setErr(errorOut, "invalid boolean for combatTraceEnabled on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "combattracekey" || key == "combat_trace_key") {
                    int vk = 0;
                    if (!parseOptionalHotkeyStrict(val, vk)) {
                        setErr(errorOut, "invalid combatTraceKey on line " + std::to_string(lineNo));
                        return false;
                    }
                    fresh.combatTraceKey = vk;
                } else if (key == "combatautograb" || key == "combat_auto_grab") {
                    if (!parseBoolStrict(val, fresh.combatAutoGrab)) {
                        setErr(errorOut, "invalid boolean for combatAutoGrab on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "unlocktraceenabled" || key == "unlock_trace_enabled" ||
                           key == "unlockpollenabled" || key == "unlock_poll_enabled") {
                    if (!parseBoolStrict(val, fresh.unlockTraceEnabled)) {
                        setErr(errorOut, "invalid boolean for unlockTraceEnabled on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "vehiclediagenabled" || key == "vehicle_diag_enabled" ||
                           key == "vehicletraceenabled" || key == "vehicle_trace_enabled") {
                    if (!parseBoolStrict(val, fresh.vehicleDiagEnabled)) {
                        setErr(errorOut, "invalid boolean for vehicleDiagEnabled on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "phonednd" || key == "phone_dnd") {
                    if (!parseBoolStrict(val, fresh.phoneDnd)) {
                        setErr(errorOut, "invalid boolean for phoneDnd on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "storylock" || key == "storyguard") {
                    // Story Lock ALWAYS boots ON and is never persisted OFF. Validate bool syntax only.
                    bool ignored = true;
                    if (!parseBoolStrict(val, ignored)) {
                        setErr(errorOut, "invalid boolean for " + key + " on line " + std::to_string(lineNo));
                        return false;
                    }
                } else {
                    setErr(errorOut, "unknown key '" + key + "' in " +
                                         (section.empty() ? "root" : "[General]") +
                                         " on line " + std::to_string(lineNo));
                    return false;
                }
                continue;
            }

            if (section == "playercontrol" || section == "player_control") {
                std::string err;
                if (key == "enabled") {
                    if (!parseBoolStrict(val, fresh.playerControlEnabled)) {
                        setErr(errorOut, "invalid boolean for PlayerControl.enabled on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "activate" || key == "activatekey" ||
                           key == "activatemode" || key == "activate_mode" ||
                           key == "freeze" || key == "freezekey" ||
                           key == "fast" || key == "fastkey" ||
                           key == "turbo" || key == "turbokey" || key == "fast2" || key == "speed2" ||
                           key == "slow" || key == "slowkey" ||
                           key == "up" || key == "upkey" ||
                           key == "down" || key == "downkey" ||
                           key == "hop" || key == "hopkey" ||
                           key == "spin" || key == "spinkey" || key == "rotate" || key == "rotatekey" ||
                           key == "cut" || key == "cutkey" ||
                           key == "reload" || key == "reloadkey" ||
                           key == "hud" || key == "hudkey") {
                    if (!applyPlayerControlKey(key, val, fresh.playerControl, err)) {
                        setErr(errorOut, err + " on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "requestclass" || key == "releasemode" ||
                           key == "settlespeed" || key == "settleholdms" || key == "settlemaxms" ||
                           key == "pendingtimeoutms" || key == "dropcooldownms" ||
                           key == "maxdropreplacements" || key == "unblockgetuponsettle" ||
                           key == "enginewaitaftersettlems" || key == "naturalobservemaxms" ||
                           key == "cutrearmms" || key == "impactproof") {
                    if (!applyPlayerControlRagdoll(key, val, fresh.playerControl, err)) {
                        setErr(errorOut, err + " on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "forcetype" || key == "footforcetype" ||
                           key == "baseforce" || key == "footbaseforce" ||
                           key == "verticalforce" || key == "footvertforce" || key == "footverticalforce" ||
                           key == "hopforce" || key == "foothopforce" ||
                           key == "hopcooldownms" || key == "foothopcooldownms" ||
                           key == "hopmaxheight" || key == "foothopmaxheight" ||
                           key == "fastscale" || key == "footfastscale" ||
                           key == "turboscale" || key == "footturboscale" ||
                           key == "fast2scale" || key == "speed2scale" ||
                           key == "slowscale" || key == "footslowscale" ||
                           key == "camrotunits") {
                    if (!applyPlayerControlOnFoot(key, val, fresh.playerControl, err)) {
                        setErr(errorOut, err + " on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "vehicleenabled" || key == "vehicleforcetype" ||
                           key == "vehiclebaseforce" || key == "vehicleverticalforce" ||
                           key == "vehiclevertforce" || key == "vehiclehopforce" ||
                           key == "vehiclehopcooldownms" || key == "vehiclespinscale" ||
                           key == "vehiclefastscale" || key == "vehicleturboscale" ||
                           key == "vehicleslowscale" || key == "vehicleimpactproof") {
                    if (!applyPlayerControlVehicle(key, val, fresh.playerControl, err)) {
                        setErr(errorOut, err + " on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "notifications") {
                    if (!parseBoolStrict(val, fresh.playerControl.notifications)) {
                        setErr(errorOut, "invalid boolean for notifications on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "verboselog") {
                    if (!parseBoolStrict(val, fresh.playerControl.verboseLog)) {
                        setErr(errorOut, "invalid boolean for verboseLog on line " + std::to_string(lineNo));
                        return false;
                    }
                } else {
                    setErr(errorOut, "unknown key '" + key + "' in [PlayerControl] on line " + std::to_string(lineNo));
                    return false;
                }
                continue;
            }

            // Optional legacy pasted PlayerControl sections for seamless tuning migration.
            if (section == "keys" || section == "playercontrol.keys") {
                std::string err;
                if (!applyPlayerControlKey(key, val, fresh.playerControl, err)) {
                    setErr(errorOut, err + " on line " + std::to_string(lineNo));
                    return false;
                }
                continue;
            }
            if (section == "ragdoll" || section == "playercontrol.ragdoll") {
                std::string err;
                if (!applyPlayerControlRagdoll(key, val, fresh.playerControl, err)) {
                    setErr(errorOut, err + " on line " + std::to_string(lineNo));
                    return false;
                }
                continue;
            }
            if (section == "onfootforce" || section == "playercontrol.onfootforce") {
                std::string err;
                if (!applyPlayerControlOnFoot(key, val, fresh.playerControl, err)) {
                    setErr(errorOut, err + " on line " + std::to_string(lineNo));
                    return false;
                }
                continue;
            }
            if (section == "vehicle" || section == "playercontrol.vehicle") {
                std::string err;
                if (!applyPlayerControlVehicle(key, val, fresh.playerControl, err)) {
                    setErr(errorOut, err + " on line " + std::to_string(lineNo));
                    return false;
                }
                continue;
            }
            if (section == "hud" || section == "playercontrol.hud") {
                if (key == "notifications") {
                    if (!parseBoolStrict(val, fresh.playerControl.notifications)) {
                        setErr(errorOut, "invalid boolean for Hud.notifications on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "verboselog") {
                    if (!parseBoolStrict(val, fresh.playerControl.verboseLog)) {
                        setErr(errorOut, "invalid boolean for Hud.verboseLog on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "enabled") {
                    bool ignored = false;
                    if (!parseBoolStrict(val, ignored)) {
                        setErr(errorOut, "invalid boolean for Hud.enabled on line " + std::to_string(lineNo));
                        return false;
                    }
                } else {
                    setErr(errorOut, "unknown key '" + key + "' in [Hud] on line " + std::to_string(lineNo));
                    return false;
                }
                continue;
            }

            if (section == "noforcedcam" || section == "no_forced_cam" ||
                section == "camerafix" || section == "camera_fix") {
                if (key == "enabled") {
                    if (!parseBoolStrict(val, fresh.cameraFix.enabled)) {
                        setErr(errorOut, "invalid boolean for NoForcedCam.enabled on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "suppressvehiclecam") {
                    if (!parseBoolStrict(val, fresh.cameraFix.suppressVehicleCam)) {
                        setErr(errorOut, "invalid boolean for NoForcedCam.suppressVehicleCam on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "suppresscombatcam") {
                    if (!parseBoolStrict(val, fresh.cameraFix.suppressCombatCam)) {
                        setErr(errorOut, "invalid boolean for NoForcedCam.suppressCombatCam on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "exitactivecinematics") {
                    if (!parseBoolStrict(val, fresh.cameraFix.exitActiveCinematics)) {
                        setErr(errorOut, "invalid boolean for NoForcedCam.exitActiveCinematics on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "diagnostics") {
                    if (!parseBoolStrict(val, fresh.cameraFix.diagnostics)) {
                        setErr(errorOut, "invalid boolean for NoForcedCam.diagnostics on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "exitretryms") {
                    uint32_t u = 0u;
                    if (!parseUintStrict(val, u)) {
                        setErr(errorOut, "invalid uint for NoForcedCam.exitRetryMs on line " + std::to_string(lineNo));
                        return false;
                    }
                    fresh.cameraFix.exitRetryMs = std::clamp(u, 50u, 10000u);
                } else if (key == "maxexitattempts") {
                    uint32_t u = 0u;
                    if (!parseUintStrict(val, u)) {
                        setErr(errorOut, "invalid uint for NoForcedCam.maxExitAttempts on line " + std::to_string(lineNo));
                        return false;
                    }
                    fresh.cameraFix.maxExitAttempts = std::clamp(u, 1u, 32u);
                } else if (key == "observeheadshotregister") {
                    if (!parseBoolStrict(val, fresh.cameraFix.observeHeadshotRegister)) {
                        setErr(errorOut, "invalid boolean for NoForcedCam.observeHeadshotRegister on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "scope") {
                    // Retired standalone CameraFix key: validate syntax cleanly and ignore (Story Lock owns scope).
                    cf::Scope ignoredScope = cf::Scope::FreeRoam;
                    if (!cf::parseScopeSpec(val, ignoredScope)) {
                        setErr(errorOut, "invalid retired NoForcedCam.scope on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "hotkey") {
                    // Retired standalone CameraFix key: validate syntax cleanly and ignore (menu hotkey owns toggle).
                    int ignoredVk = 0;
                    if (!cf::parseHotkeySpec(val, ignoredVk)) {
                        setErr(errorOut, "invalid retired NoForcedCam.hotkey on line " + std::to_string(lineNo));
                        return false;
                    }
                } else {
                    setErr(errorOut, "unknown key '" + key + "' in [" + section + "] on line " + std::to_string(lineNo));
                    return false;
                }
                continue;
            }

            if (section == "restrictedareas" || section == "restricted_areas") {
                if (key == "enabled") {
                    if (!parseBoolStrict(val, fresh.restrictedAreas.enabled)) {
                        setErr(errorOut, "invalid boolean for RestrictedAreas.enabled on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "useweapons" || key == "use_weapons") {
                    if (!parseBoolStrict(val, fresh.restrictedAreas.useWeapons)) {
                        setErr(errorOut, "invalid boolean for RestrictedAreas.useWeapons on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "attackanyone" || key == "attack_anyone") {
                    if (!parseBoolStrict(val, fresh.restrictedAreas.attackAnyone)) {
                        setErr(errorOut, "invalid boolean for RestrictedAreas.attackAnyone on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "sparestorycharacters" || key == "spare_story_characters") {
                    if (!parseBoolStrict(val, fresh.restrictedAreas.spareStoryCharacters)) {
                        setErr(errorOut, "invalid boolean for RestrictedAreas.spareStoryCharacters on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "stealcars" || key == "steal_cars") {
                    if (!parseBoolStrict(val, fresh.restrictedAreas.stealCars)) {
                        setErr(errorOut, "invalid boolean for RestrictedAreas.stealCars on line " + std::to_string(lineNo));
                        return false;
                    }
                } else {
                    setErr(errorOut, "unknown key '" + key + "' in [RestrictedAreas] on line " + std::to_string(lineNo));
                    return false;
                }
                continue;
            }

            if (section == "criminalprofile") {
                if (key != "jasonlock" && key != "lucialock") {
                    setErr(errorOut, "unknown key '" + key + "' in [CriminalProfile] on line " + std::to_string(lineNo));
                    return false;
                }
                if (!parseBoolStrict(val, key == "jasonlock" ? fresh.jasonLock : fresh.luciaLock)) {
                    setErr(errorOut, "invalid boolean for CriminalProfile." + key + " on line " + std::to_string(lineNo));
                    return false;
                }
                continue;
            }

            if (section == "focus") {
                if (key == "unlimited" || key == "unlimitedfocus" || key == "unlimited_focus") {
                    if (!parseBoolStrict(val, fresh.unlimitedFocus)) {
                        setErr(errorOut, "invalid boolean for Focus.unlimited on line " + std::to_string(lineNo));
                        return false;
                    }
                } else {
                    setErr(errorOut, "unknown key '" + key + "' in [Focus] on line " + std::to_string(lineNo));
                    return false;
                }
                continue;
            }

            if (section == "unlocks") {
                if (key == "workshopids" || key == "workshop_ids") {
                    if (!parseUnlockIdListStrict(val, fresh.unlocks.workshopIds)) {
                        setErr(errorOut, "invalid Unlocks.workshopIds on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "setvisible" || key == "set_visible") {
                    if (!parseBoolStrict(val, fresh.unlocks.setVisible)) {
                        setErr(errorOut, "invalid boolean for Unlocks.setVisible on line " + std::to_string(lineNo));
                        return false;
                    }
                } else if (key == "markpersist" || key == "mark_persist") {
                    if (!parseBoolStrict(val, fresh.unlocks.markPersist)) {
                        setErr(errorOut, "invalid boolean for Unlocks.markPersist on line " + std::to_string(lineNo));
                        return false;
                    }
                } else {
                    setErr(errorOut, "unknown key '" + key + "' in [Unlocks] on line " + std::to_string(lineNo));
                    return false;
                }
                continue;
            }
        }

        // Enforce merged invariants: no dead F10 HUD, no standalone F9 reload, no standalone CameraFix hotkey/scope.
        fresh.playerControl.hudEnabled = false;
        fresh.playerControl.keyHud     = 0;
        fresh.playerControl.keyReload  = 0;
        fresh.cameraFix.hotkeyVk       = 0;
        fresh.cameraFix.scope          = cf::Scope::FreeRoam;

        out = fresh;
        return true;
    } catch (...) {
        setErr(errorOut, "unexpected parser exception");
        return false;
    }
}

KuroConfig mergeUnifiedConfigReload(const KuroConfig& lastDisk,
                                    const KuroConfig& reloaded,
                                    const KuroConfig& live) {
    KuroConfig merged = reloaded;
    if (reloaded.playerControlEnabled == lastDisk.playerControlEnabled) merged.playerControlEnabled = live.playerControlEnabled;
    if (reloaded.jasonLock == lastDisk.jasonLock) merged.jasonLock = live.jasonLock;
    if (reloaded.luciaLock == lastDisk.luciaLock) merged.luciaLock = live.luciaLock;
    if (reloaded.unlimitedFocus == lastDisk.unlimitedFocus) merged.unlimitedFocus = live.unlimitedFocus;
    if (reloaded.playerControl.vehicleEnabled == lastDisk.playerControl.vehicleEnabled) merged.playerControl.vehicleEnabled = live.playerControl.vehicleEnabled;
    if (reloaded.playerControl.activateMode == lastDisk.playerControl.activateMode) merged.playerControl.activateMode = live.playerControl.activateMode;
    if (reloaded.playerControl.releaseMode == lastDisk.playerControl.releaseMode) merged.playerControl.releaseMode = live.playerControl.releaseMode;
    if (reloaded.cameraFix.enabled == lastDisk.cameraFix.enabled) merged.cameraFix.enabled = live.cameraFix.enabled;
    if (reloaded.cameraFix.suppressVehicleCam == lastDisk.cameraFix.suppressVehicleCam) merged.cameraFix.suppressVehicleCam = live.cameraFix.suppressVehicleCam;
    if (reloaded.cameraFix.suppressCombatCam == lastDisk.cameraFix.suppressCombatCam) merged.cameraFix.suppressCombatCam = live.cameraFix.suppressCombatCam;
    if (reloaded.cameraFix.exitActiveCinematics == lastDisk.cameraFix.exitActiveCinematics) merged.cameraFix.exitActiveCinematics = live.cameraFix.exitActiveCinematics;
    if (reloaded.cameraFix.diagnostics == lastDisk.cameraFix.diagnostics) merged.cameraFix.diagnostics = live.cameraFix.diagnostics;
    if (reloaded.cameraAutoGrab == lastDisk.cameraAutoGrab) merged.cameraAutoGrab = live.cameraAutoGrab;
    if (reloaded.phoneAutoGrab == lastDisk.phoneAutoGrab) merged.phoneAutoGrab = live.phoneAutoGrab;
    if (reloaded.combatAutoGrab == lastDisk.combatAutoGrab) merged.combatAutoGrab = live.combatAutoGrab;
    if (reloaded.phoneDnd == lastDisk.phoneDnd) merged.phoneDnd = live.phoneDnd;
    if (reloaded.restrictedAreas.enabled == lastDisk.restrictedAreas.enabled) merged.restrictedAreas.enabled = live.restrictedAreas.enabled;
    if (reloaded.restrictedAreas.useWeapons == lastDisk.restrictedAreas.useWeapons) merged.restrictedAreas.useWeapons = live.restrictedAreas.useWeapons;
    if (reloaded.restrictedAreas.attackAnyone == lastDisk.restrictedAreas.attackAnyone) merged.restrictedAreas.attackAnyone = live.restrictedAreas.attackAnyone;
    if (reloaded.restrictedAreas.spareStoryCharacters == lastDisk.restrictedAreas.spareStoryCharacters) merged.restrictedAreas.spareStoryCharacters = live.restrictedAreas.spareStoryCharacters;
    if (reloaded.restrictedAreas.stealCars == lastDisk.restrictedAreas.stealCars) merged.restrictedAreas.stealCars = live.restrictedAreas.stealCars;
    return merged;
}

bool loadUnifiedConfigFile(const std::filesystem::path& iniPath,
                           KuroConfig& out,
                           std::string* errorOut) {
    std::ifstream file(iniPath, std::ios::binary);
    if (!file) {
        setErr(errorOut, "INI file not found");
        return false;
    }
    std::ostringstream ss;
    ss << file.rdbuf();
    return parseUnifiedConfigText(ss.str(), out, errorOut);
}

// ---------------------------------------------------------------------------
// Automatic persistence of menu toggles (surgical INI updater + canonical serializer)
// ---------------------------------------------------------------------------

namespace {

constexpr std::string_view kUtf8Bom = "\xEF\xBB\xBF";
constexpr std::size_t kMaxIniBytes = 1024u * 1024u;  // the shipped INI is a few KB; refuse anything absurd before reading it

bool isIniSpace(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// `first|second|third`: is `value` one of the '|'-separated names?
bool isInList(std::string_view list, const std::string& value) noexcept {
    std::size_t pos = 0u;
    for (;;) {
        const std::size_t bar = list.find('|', pos);
        const std::size_t end = (bar == std::string_view::npos) ? list.size() : bar;
        if (list.substr(pos, end - pos) == value) return true;
        if (bar == std::string_view::npos) return false;
        pos = bar + 1u;
    }
}

// One place the strict parser reads a persisted setting from: any of the '|'-separated sections,
// under any of the '|'-separated keys (legacy and alias names included).
struct KeySlot {
    std::string_view sections;
    std::string_view keys;
};

// Every place a persisted setting can live in the INI (in preference order for a new line), plus the
// section and key used when the setting has to be added and none of those sections exist.
struct SettingLayout {
    const KeySlot*   slots;
    std::size_t      slotCount;
    std::string_view homeSection;
    std::string_view homeKey;
};

constexpr std::string_view kCamSections = "noforcedcam|no_forced_cam|camerafix|camera_fix";
constexpr KeySlot kJasonSlots[]      = {{"criminalprofile", "jasonlock"}};
constexpr KeySlot kLuciaSlots[]      = {{"criminalprofile", "lucialock"}};
constexpr KeySlot kFocusSlots[]      = {{"focus", "unlimited|unlimitedfocus|unlimited_focus"}};
constexpr KeySlot kPcEnabledSlots[]  = {{"playercontrol|player_control", "enabled"}};
constexpr KeySlot kPcVehicleSlots[]  = {{"playercontrol|player_control", "vehicleenabled"},
                                        {"vehicle|playercontrol.vehicle", "enabled|vehicleenabled"}};
constexpr KeySlot kPcActivateSlots[] = {{"playercontrol|player_control", "activatemode|activate_mode"},
                                        {"keys|playercontrol.keys", "activatemode|activate_mode"}};
constexpr KeySlot kPcReleaseSlots[]  = {{"playercontrol|player_control", "releasemode"},
                                        {"ragdoll|playercontrol.ragdoll", "releasemode"}};
constexpr KeySlot kCamEnabledSlots[] = {{kCamSections, "enabled"}};
constexpr KeySlot kCamVehicleSlots[] = {{kCamSections, "suppressvehiclecam"}};
constexpr KeySlot kCamCombatSlots[]  = {{kCamSections, "suppresscombatcam"}};
constexpr KeySlot kCamExitSlots[]    = {{kCamSections, "exitactivecinematics"}};
constexpr KeySlot kCamDiagSlots[]    = {{kCamSections, "diagnostics"}};
constexpr KeySlot kPhoneDndSlots[]   = {{"general", "phonednd|phone_dnd"},
                                        {"", "phonednd|phone_dnd"}};
constexpr std::string_view kRaSections = "restrictedareas|restricted_areas";
constexpr KeySlot kRaEnabledSlots[]  = {{kRaSections, "enabled"}};
constexpr KeySlot kRaWeaponsSlots[]  = {{kRaSections, "useweapons|use_weapons"}};
constexpr KeySlot kRaAttackSlots[]   = {{kRaSections, "attackanyone|attack_anyone"}};
constexpr KeySlot kRaSpareSlots[]    = {{kRaSections, "sparestorycharacters|spare_story_characters"}};
constexpr KeySlot kRaCarsSlots[]     = {{kRaSections, "stealcars|steal_cars"}};

// Indexed by PersistedSetting.
constexpr SettingLayout kSettingLayouts[]{
    {kFocusSlots,      std::size(kFocusSlots),      "Focus",           "unlimited"},
    {kPcEnabledSlots,  std::size(kPcEnabledSlots),  "PlayerControl",   "enabled"},
    {kPcVehicleSlots,  std::size(kPcVehicleSlots),  "PlayerControl",   "vehicleEnabled"},
    {kPcActivateSlots, std::size(kPcActivateSlots), "PlayerControl",   "activateMode"},
    {kPcReleaseSlots,  std::size(kPcReleaseSlots),  "PlayerControl",   "releaseMode"},
    {kCamEnabledSlots, std::size(kCamEnabledSlots), "NoForcedCam",     "enabled"},
    {kCamVehicleSlots, std::size(kCamVehicleSlots), "NoForcedCam",     "suppressVehicleCam"},
    {kCamCombatSlots,  std::size(kCamCombatSlots),  "NoForcedCam",     "suppressCombatCam"},
    {kCamExitSlots,    std::size(kCamExitSlots),    "NoForcedCam",     "exitActiveCinematics"},
    {kCamDiagSlots,    std::size(kCamDiagSlots),    "NoForcedCam",     "diagnostics"},
    {kJasonSlots,      std::size(kJasonSlots),      "CriminalProfile", "jasonLock"},
    {kLuciaSlots,      std::size(kLuciaSlots),      "CriminalProfile", "luciaLock"},
    {kPhoneDndSlots,   std::size(kPhoneDndSlots),   "General",         "phoneDnd"},
    {kRaEnabledSlots,  std::size(kRaEnabledSlots),  "RestrictedAreas", "enabled"},
    {kRaWeaponsSlots,  std::size(kRaWeaponsSlots),  "RestrictedAreas", "useWeapons"},
    {kRaAttackSlots,   std::size(kRaAttackSlots),   "RestrictedAreas", "attackAnyone"},
    {kRaSpareSlots,    std::size(kRaSpareSlots),    "RestrictedAreas", "spareStoryCharacters"},
    {kRaCarsSlots,     std::size(kRaCarsSlots),     "RestrictedAreas", "stealCars"},
};
static_assert(std::size(kSettingLayouts) == kPersistedSettingCount, "one layout per PersistedSetting");

bool persistedSettingValue(PersistedSetting setting, const KuroConfig& live, std::string& out) {
    switch (setting) {
    case PersistedSetting::CriminalJasonLock:
        out = live.jasonLock ? "true" : "false";
        return true;
    case PersistedSetting::CriminalLuciaLock:
        out = live.luciaLock ? "true" : "false";
        return true;
    case PersistedSetting::UnlimitedFocus:
        out = live.unlimitedFocus ? "true" : "false";
        return true;
    case PersistedSetting::PlayerControlEnabled:
        out = live.playerControlEnabled ? "true" : "false";
        return true;
    case PersistedSetting::PlayerControlVehicle:
        out = live.playerControl.vehicleEnabled ? "true" : "false";
        return true;
    case PersistedSetting::PlayerControlActivateMode:
        out = (live.playerControl.activateMode == pc2::ActivateMode::Toggle) ? "toggle" : "hold";
        return true;
    case PersistedSetting::PlayerControlReleaseMode:
        out = (live.playerControl.releaseMode == pc2::ReleaseMode::BlendAfterSettle) ? "blend_after_settle" : "natural";
        return true;
    case PersistedSetting::NoForcedCamEnabled:
        out = live.cameraFix.enabled ? "true" : "false";
        return true;
    case PersistedSetting::NoForcedCamSuppressVehicle:
        out = live.cameraFix.suppressVehicleCam ? "true" : "false";
        return true;
    case PersistedSetting::NoForcedCamSuppressCombat:
        out = live.cameraFix.suppressCombatCam ? "true" : "false";
        return true;
    case PersistedSetting::NoForcedCamExitCinematics:
        out = live.cameraFix.exitActiveCinematics ? "true" : "false";
        return true;
    case PersistedSetting::NoForcedCamDiagnostics:
        out = live.cameraFix.diagnostics ? "true" : "false";
        return true;
    case PersistedSetting::PhoneDnd:
        out = live.phoneDnd ? "true" : "false";
        return true;
    case PersistedSetting::RestrictedAreasEnabled:
        out = live.restrictedAreas.enabled ? "true" : "false";
        return true;
    case PersistedSetting::RestrictedAreasUseWeapons:
        out = live.restrictedAreas.useWeapons ? "true" : "false";
        return true;
    case PersistedSetting::RestrictedAreasAttackAnyone:
        out = live.restrictedAreas.attackAnyone ? "true" : "false";
        return true;
    case PersistedSetting::RestrictedAreasSpareStory:
        out = live.restrictedAreas.spareStoryCharacters ? "true" : "false";
        return true;
    case PersistedSetting::RestrictedAreasStealCars:
        out = live.restrictedAreas.stealCars ? "true" : "false";
        return true;
    }
    return false;
}

struct IniLine {
    std::string text;  // without its terminator
    std::string term;  // "\r\n" or "\n"; empty only for an unterminated last line
};

std::vector<IniLine> splitIniLines(std::string_view text) {
    std::vector<IniLine> lines;
    std::size_t pos = 0u;
    while (pos < text.size()) {
        const std::size_t eol = text.find('\n', pos);
        const std::size_t end = (eol == std::string_view::npos) ? text.size() : eol + 1u;
        std::string_view chunk = text.substr(pos, end - pos);
        IniLine line;
        if (!chunk.empty() && chunk.back() == '\n') {
            chunk.remove_suffix(1u);
            if (!chunk.empty() && chunk.back() == '\r') {
                chunk.remove_suffix(1u);
                line.term = "\r\n";
            } else {
                line.term = "\n";
            }
        }
        line.text.assign(chunk);
        lines.push_back(std::move(line));
        pos = end;
    }
    return lines;
}

// One `key = value` line, located inside the text of its IniLine.
struct IniKeyLine {
    std::size_t index;    // position in the line vector
    std::string section;  // lower-cased section in effect ("" = before the first header)
    std::string key;      // lower-cased key as written
    std::size_t eq;       // index of '=' inside the line text
    std::size_t comment;  // index where the inline comment starts (text.size() when there is none)
};

struct IniHeader {
    std::size_t index;    // position in the line vector
    std::string section;  // lower-cased
};

struct IniShape {
    std::vector<IniLine>    lines;
    std::vector<IniKeyLine> keys;
    std::vector<IniHeader>  headers;
    std::vector<bool>       isHeader;  // per line
    std::vector<bool>       isKey;     // per line
};

// Splits INI text the same way the strict parser reads it. Callers strict-parse the text first,
// so every non-blank line is a well-formed section header or `key = value`.
IniShape shapeIniText(std::string_view body) {
    IniShape shape;
    shape.lines   = splitIniLines(body);
    shape.isHeader.assign(shape.lines.size(), false);
    shape.isKey.assign(shape.lines.size(), false);
    std::string section;
    for (std::size_t i = 0u; i < shape.lines.size(); ++i) {
        const std::string& raw = shape.lines[i].text;
        const std::size_t comment = raw.find_first_of(";#");
        const std::size_t bodyEnd = (comment == std::string::npos) ? raw.size() : comment;
        std::size_t b = 0u;
        while (b < bodyEnd && isIniSpace(raw[b])) ++b;
        std::size_t e = bodyEnd;
        while (e > b && isIniSpace(raw[e - 1u])) --e;
        if (b == e) continue;  // blank or comment-only
        if (raw[b] == '[') {
            const std::size_t close = raw.find(']', b);
            if (close == std::string::npos) continue;
            section = lower(trim(raw.substr(b + 1u, close - b - 1u)));
            shape.headers.push_back({i, section});
            shape.isHeader[i] = true;
            continue;
        }
        const std::size_t eq = raw.find('=', b);
        if (eq == std::string::npos || eq >= bodyEnd) continue;
        shape.keys.push_back(IniKeyLine{i, section, lower(trim(raw.substr(b, eq - b))), eq, bodyEnd});
        shape.isKey[i] = true;
    }
    return shape;
}

// Replaces only the value of a `key = value` line: key spelling, spacing around the value, and any
// inline comment stay byte for byte.
void rewriteValue(IniLine& line, const IniKeyLine& key, const std::string& value) {
    const std::string& raw = line.text;
    const std::size_t valueStart = key.eq + 1u;
    const std::size_t valueEnd   = key.comment;
    std::size_t lead = valueStart;
    while (lead < valueEnd && isIniSpace(raw[lead])) ++lead;
    std::size_t tail = valueEnd;
    while (tail > lead && isIniSpace(raw[tail - 1u])) --tail;
    std::string next = raw.substr(0u, valueStart);
    next.append(raw, valueStart, lead - valueStart);
    next += value;
    next.append(raw, tail, valueEnd - tail);
    next.append(raw, valueEnd, std::string::npos);
    line.text = std::move(next);
}

bool isBlankLine(const IniLine& line) noexcept {
    return line.text.find_first_not_of(" \t\r") == std::string::npos;
}

std::string formatMenuHotkey(int vk) {
    if (vk >= VK_F1 && vk <= VK_F24) return "F" + std::to_string(vk - VK_F1 + 1);
    if (vk >= 'A' && vk <= 'Z') return std::string(1, static_cast<char>(vk));
    if (vk >= '0' && vk <= '9') return std::string(1, static_cast<char>(vk));
    switch (vk) {
    case VK_INSERT: return "Insert";
    case VK_HOME: return "Home";
    case VK_END: return "End";
    case VK_PRIOR: return "PageUp";
    case VK_NEXT: return "PageDown";
    case VK_PAUSE: return "Pause";
    case VK_SCROLL: return "ScrollLock";
    default: break;
    }
    if (vk <= 0) return "NONE";
    return std::to_string(vk);
}

std::string formatVirtualKey(int vk) {
    switch (vk) {
    case 0x00: return "NONE";
    case 0x01: return "LMB";
    case 0x02: return "RMB";
    case 0x04: return "MOUSE3";
    case 0x05: return "XBUTTON1";
    case 0x06: return "XBUTTON2";
    case 0x09: return "TAB";
    case 0x10: return "SHIFT";
    case 0x11: return "CTRL";
    case 0x12: return "ALT";
    case 0x1B: return "ESC";
    case 0x20: return "SPACE";
    default: break;
    }
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, static_cast<char>(vk));
    if (vk >= 0x70 && vk <= 0x87) return "F" + std::to_string(vk - 0x70 + 1);
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "0x%02X", vk);
    return buffer;
}

// Shortest fixed notation that reads back as the very same float (strtof round trip).
std::string formatFloat(float value) {
    char buffer[128];
    const std::to_chars_result res = std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::fixed);
    std::string text(buffer, res.ptr);
    if (text.find('.') == std::string::npos) text += ".0";
    return text;
}

enum class ReadResult { Missing, Read, Unreadable };

ReadResult readIniFile(const std::filesystem::path& path, std::string& textOut) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || ec) return ReadResult::Missing;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size > kMaxIniBytes) return ReadResult::Unreadable;
    std::ifstream file(path, std::ios::binary);
    if (!file) return ReadResult::Unreadable;
    std::ostringstream ss;
    ss << file.rdbuf();
    if (file.bad()) return ReadResult::Unreadable;
    textOut = ss.str();
    return ReadResult::Read;
}

bool queryStamp(const std::filesystem::path& path, UnifiedConfigStamp& stampOut) noexcept {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return false;
    ULARGE_INTEGER write{};
    write.LowPart  = data.ftLastWriteTime.dwLowDateTime;
    write.HighPart = data.ftLastWriteTime.dwHighDateTime;
    ULARGE_INTEGER size{};
    size.LowPart  = data.nFileSizeLow;
    size.HighPart = data.nFileSizeHigh;
    stampOut.writeTime = write.QuadPart;
    stampOut.size      = size.QuadPart;
    return true;
}

// Writes `content` to <target>.tmp, flushes it to disk, then moves it over <target> in one step.
// KuroMDRenu.ini itself is never truncated or written in place: a crash at any point leaves it either
// untouched or complete. On success reports the file's new identity.
bool atomicWriteText(const std::filesystem::path& target, const std::string& content, UnifiedConfigStamp& stampOut) noexcept {
    try {
        std::filesystem::path tmp = target;
        tmp += L".tmp";

        const HANDLE file = ::CreateFileW(tmp.c_str(), GENERIC_WRITE, 0u, nullptr, CREATE_ALWAYS,
                                          FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        FILETIME tempWrite{};
        bool ok = true;
        if (!content.empty()) {
            DWORD written = 0u;
            ok = ::WriteFile(file, content.data(), static_cast<DWORD>(content.size()), &written, nullptr) != FALSE &&
                 written == static_cast<DWORD>(content.size());
        }
        ok = ok && ::FlushFileBuffers(file) != FALSE && ::GetFileTime(file, nullptr, nullptr, &tempWrite) != FALSE;
        ::CloseHandle(file);
        if (!ok) {
            ::DeleteFileW(tmp.c_str());
            return false;
        }

        // Replace the INI. Retry briefly when another program (editor, indexer, scanner) holds it open
        // without sharing delete; a read-only INI can never be replaced, so do not wait on it.
        bool moved = false;
        for (int attempt = 0; attempt < 8 && !moved; ++attempt) {
            moved = ::MoveFileExW(tmp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
            if (!moved) {
                const DWORD err = ::GetLastError();
                if (err != ERROR_SHARING_VIOLATION && err != ERROR_ACCESS_DENIED) break;
                const DWORD attrs = ::GetFileAttributesW(target.c_str());
                if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY) != 0u) break;
                ::Sleep(attempt < 4 ? 0u : 1u);
            }
        }
        if (!moved) {
            ::DeleteFileW(tmp.c_str());
            return false;
        }
        if (queryStamp(target, stampOut)) return true;
        // The move keeps the temp file's timestamps, so they are the target's write time now.
        ULARGE_INTEGER uli{};
        uli.LowPart  = tempWrite.dwLowDateTime;
        uli.HighPart = tempWrite.dwHighDateTime;
        stampOut.writeTime = uli.QuadPart;
        stampOut.size      = content.size();
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace

std::string serializeUnifiedConfigText(const KuroConfig& cfg) {
    std::string out;
    out.reserve(4096u);
    const auto line = [&out](const std::string& text) { out += text; out += '\n'; };
    // `key<padding>= value ; comment` with the '=' in one column per section, like the shipped INI.
    const auto kv = [&line](const char* key, const std::string& value, const char* comment = nullptr) {
        const std::size_t width = std::max<std::size_t>(21u, std::strlen(key) + 1u);
        std::string text(key);
        text.append(width - std::strlen(key), ' ');
        text += "= ";
        text += value;
        if (comment) {
            text += " ; ";
            text += comment;
        }
        line(text);
    };
    const pc2::Config& pc  = cfg.playerControl;
    const cf::Config&  cam = cfg.cameraFix;

    line("; Kuro MDRenu unified settings (Americas / Sun VIulcan 1.0.2.1, VISE v0.3.2 / v0.4.0)");
    line("; Backward-compatible root menu hotkey (also supported under [General]):");
    line("; F1-F24, Insert, Home, End, PageUp, PageDown, Pause, ScrollLock, A-Z, 0-9, or VK number.");
    kv("hotkey", formatMenuHotkey(cfg.hotkey));
    line("");
    line("; Story Lock ALWAYS boots ON and is never persisted OFF.");
    line("; It gates No Forced Cam, Criminal Profile, and Unlock writes during missions/cutscenes/unknown state.");
    line("; PlayerControl, Focus, and Vehicle Hotwire Bypass stay independent of Story Lock.");
    line("; Toggling Criminal Profile locks, PlayerControl, No Forced Cam, Unlimited Focus, or Do Not Disturb in the menu saves that one line here automatically.");
    line("; Comments, key order, and hand-tuned values are kept. DevMode is changed by hand only.");
    line("");
    line("[General]");
    kv("hotkey", formatMenuHotkey(cfg.hotkey));
    kv("hotwireKey", formatMenuHotkey(cfg.hotwireKey),
       "Press while in/entering a vehicle (menu closed) to unlock doors, clear hotwire, and start engine (NONE disables)");
    kv("phoneDnd", cfg.phoneDnd ? "true" : "false",
       "Do Not Disturb: suppresses incoming calls via native goal context 0x61C1B6BF in free roam; zero hooks; bypassed by Story Lock; saved automatically");
    line("; DevMode reveals diagnostic dump/trace tools and in-progress experimental features (like Cyberpunk QuickHack/Sandevistan).");
    line("; INI-only: the menu never writes this line.");
    line("; WARNING: Don't report issues with this on unless told to do so.");
    kv("DevMode", cfg.devMode ? "true" : "false");
    line("; Individual INI-only trace enables (require DevMode = true; 100% hidden and 0 hooks/overhead when false).");
    line("; Main active trace (Combat Trace V2) defaults to O; non-active traces default to NONE to avoid wrapper F-key conflicts.");
    kv("combatTraceEnabled", cfg.combatTraceEnabled ? "true" : "false",
       "DevMode + INI-only: opt-in for Combat Trace Finder V2 (10 host-managed VISE hooks; restart required)");
    kv("combatTraceKey", formatMenuHotkey(cfg.combatTraceKey),
       "DevMode + combatTraceEnabled: manual -10s..+15s KuroCombatTrace_*.txt grab (press again to flush early; default O; NONE disables)");
    kv("combatAutoGrab", cfg.combatAutoGrab ? "true" : "false",
       "DevMode + combatTraceEnabled: auto-capture -5s..+5s KuroCombatAuto_*_<wpn>_<tgt>.txt on local-player forced-melee triggers");
    kv("cameraTraceEnabled", cfg.cameraTraceEnabled ? "true" : "false",
       "DevMode + INI-only: opt-in for camera state dump, rolling -10s..+10s trace & auto-grab (0 hooks/overhead when false)");
    kv("cameraDumpKey", formatMenuHotkey(cfg.cameraDumpKey),
       "DevMode + cameraTraceEnabled: press in-game (menu closed) to dump camera state + trigger -10s..+10s trace (default NONE)");
    kv("cameraAutoGrab", cfg.cameraAutoGrab ? "true" : "false",
       "DevMode + cameraTraceEnabled: auto-capture -10s..+10s KuroCameraAuto_*.txt whenever cinematic/slow-mo triggers");
    kv("paynSprayTraceEnabled", cfg.paynSprayTraceEnabled ? "true" : "false",
       "DevMode + INI-only: opt-in for surgical Pay 'n' Spray observer (0 hooks/overhead when false)");
    kv("paynSprayObsKey", formatMenuHotkey(cfg.paynSprayObsKey),
       "DevMode + paynSprayTraceEnabled: press in-game (menu closed) to start/stop surgical Pay 'n' Spray observer (default NONE)");
    kv("phoneTraceEnabled", cfg.phoneTraceEnabled ? "true" : "false",
       "DevMode + INI-only: opt-in for PhoneTrace V3 (3 host-managed VISE hooks: H01/H06/H13; restart required)");
    kv("phoneTraceKey", formatMenuHotkey(cfg.phoneTraceKey),
       "DevMode + phoneTraceEnabled: press in-game (menu closed) to grab -10s..+15s phone trace into KuroPhoneTrace_*.txt (default NONE)");
    kv("phoneAutoGrab", cfg.phoneAutoGrab ? "true" : "false",
       "DevMode + phoneTraceEnabled: auto-capture -10s..+15s KuroPhoneAuto_*.txt on player call ring or DnD block");
    kv("unlockTraceEnabled", cfg.unlockTraceEnabled ? "true" : "false",
       "DevMode + INI-only: opt-in for Record Unlock Polls & Dump Unlock Snapshot (0 hooks/overhead when false)");
    kv("vehicleDiagEnabled", cfg.vehicleDiagEnabled ? "true" : "false",
       "DevMode + INI-only: opt-in for Dump Vehicle Info menu action (hidden when false)");
    line("");
    line("[PlayerControl]");
    line("; Default ON so PlayerControl is ready immediately; disable here or in-menu if needed (saved automatically).");
    kv("enabled", cfg.playerControlEnabled ? "true" : "false");
    line("");
    line("; Gen-5 control bindings (dead standalone F10 HUD and F9 reload are retired; use Reload Config or save INI)");
    kv("activate", formatVirtualKey(pc.keyActivate));
    kv("activateMode", pc.activateMode == pc2::ActivateMode::Toggle ? "toggle" : "hold",
       "hold (default) or toggle (press activate key to latch ON/OFF); saved automatically");
    kv("freeze", formatVirtualKey(pc.keyFreeze));
    kv("fast", formatVirtualKey(pc.keyFast));
    kv("turbo", formatVirtualKey(pc.keyTurbo));
    kv("slow", formatVirtualKey(pc.keySlow));
    kv("up", formatVirtualKey(pc.keyUp));
    kv("down", formatVirtualKey(pc.keyDown));
    kv("spin", formatVirtualKey(pc.keySpin));
    kv("hop", formatVirtualKey(pc.keyHop));
    kv("cut", formatVirtualKey(pc.keyCut));
    line("");
    line("; Gen-4 underlying ragdoll & settle behavior");
    kv("requestClass", pc.requestClass == pc2::RagdollClass::Switch ? "switch" : "fallback");
    kv("releaseMode", pc.releaseMode == pc2::ReleaseMode::BlendAfterSettle ? "blend_after_settle" : "natural",
       "saved automatically");
    kv("settleSpeed", formatFloat(pc.settleSpeed));
    kv("settleHoldMs", std::to_string(pc.settleHoldMs));
    kv("settleMaxMs", std::to_string(pc.settleMaxMs));
    kv("pendingTimeoutMs", std::to_string(pc.pendingTimeoutMs));
    kv("dropCooldownMs", std::to_string(pc.dropCooldownMs));
    kv("maxDropReplacements", std::to_string(pc.maxDropReplacements));
    kv("unblockGetupOnSettle", pc.unblockGetupOnSettle ? "true" : "false");
    kv("engineWaitAfterSettleMs", std::to_string(pc.engineWaitAfterSettleMs));
    kv("naturalObserveMaxMs", std::to_string(pc.naturalObserveMaxMs));
    kv("cutRearmMs", std::to_string(pc.cutRearmMs));
    kv("impactProof", pc.impactProof ? "true" : "false");
    line("");
    line("; On-foot force tuning");
    kv("forceType", std::to_string(pc.footForceType));
    kv("baseForce", formatFloat(pc.footBaseForce));
    kv("verticalForce", formatFloat(pc.footVertForce));
    kv("hopForce", formatFloat(pc.footHopForce));
    kv("hopCooldownMs", std::to_string(pc.footHopCooldown));
    kv("hopMaxHeight", formatFloat(pc.footHopMaxH));
    kv("fastScale", formatFloat(pc.footFastScale));
    kv("turboScale", formatFloat(pc.footTurboScale));
    kv("slowScale", formatFloat(pc.footSlowScale));
    kv("camRotUnits", pc.camRotDegrees ? "degrees" : "radians");
    line("");
    line("; Vehicle physics object tuning (seated peds are NEVER ragdolled even if vehicleEnabled = false)");
    kv("vehicleEnabled", pc.vehicleEnabled ? "true" : "false", "saved automatically");
    kv("vehicleForceType", std::to_string(pc.vehicleForceType));
    kv("vehicleBaseForce", formatFloat(pc.vehicleBaseForce));
    kv("vehicleVerticalForce", formatFloat(pc.vehicleVertForce));
    kv("vehicleHopForce", formatFloat(pc.vehicleHopForce));
    kv("vehicleHopCooldownMs", std::to_string(pc.vehicleHopCooldown));
    kv("vehicleSpinScale", formatFloat(pc.vehicleSpinScale));
    kv("vehicleFastScale", formatFloat(pc.vehicleFastScale));
    kv("vehicleTurboScale", formatFloat(pc.vehicleTurboScale));
    kv("vehicleSlowScale", formatFloat(pc.vehicleSlowScale));
    kv("vehicleImpactProof", pc.vehicleImpactProof ? "true" : "false");
    line("");
    kv("notifications", pc.notifications ? "true" : "false");
    kv("verboseLog", pc.verboseLog ? "true" : "false");
    line("");
    line("[NoForcedCam]");
    line("; Default OFF. Legacy [CameraFix] sections remain supported for backward compatibility.");
    line("; Standalone F7 hotkey and Scope are retired; Story Lock controls mission/cutscene gating.");
    kv("enabled", cam.enabled ? "true" : "false", "saved automatically");
    kv("suppressVehicleCam", cam.suppressVehicleCam ? "true" : "false", "saved automatically");
    kv("suppressCombatCam", cam.suppressCombatCam ? "true" : "false", "saved automatically");
    kv("exitActiveCinematics", cam.exitActiveCinematics ? "true" : "false", "saved automatically");
    kv("diagnostics", cam.diagnostics ? "true" : "false", "saved automatically");
    kv("exitRetryMs", std::to_string(cam.exitRetryMs));
    kv("maxExitAttempts", std::to_string(cam.maxExitAttempts));
    kv("observeHeadshotRegister", cam.observeHeadshotRegister ? "true" : "false");
    line("");
    line("[RestrictedAreas]");
    line("; Upstream Kerosene v0.14.0 No Restricted Areas (47 checks; default OFF; gated by Story Lock).");
    kv("enabled", cfg.restrictedAreas.enabled ? "true" : "false", "saved automatically");
    kv("useWeapons", cfg.restrictedAreas.useWeapons ? "true" : "false", "saved automatically");
    kv("attackAnyone", cfg.restrictedAreas.attackAnyone ? "true" : "false", "saved automatically");
    kv("spareStoryCharacters", cfg.restrictedAreas.spareStoryCharacters ? "true" : "false", "saved automatically");
    kv("stealCars", cfg.restrictedAreas.stealCars ? "true" : "false", "saved automatically");
    line("");
    line("[Unlocks]");
    line("; Comma-separated 32-bit hex unlock IDs for vehicle customization workshops (leave empty until captured via Dump Unlock Snapshot).");
    {
        std::string ids;
        for (std::uint32_t id : cfg.unlocks.workshopIds) {
            if (!ids.empty()) ids += ", ";
            char hex[16];
            std::snprintf(hex, sizeof(hex), "0x%08X", id);
            ids += hex;
        }
        kv("workshopIds", ids);
    }
    kv("setVisible", cfg.unlocks.setVisible ? "true" : "false");
    kv("markPersist", cfg.unlocks.markPersist ? "true" : "false");
    line("");
    line("[CriminalProfile]");
    line("; Only the switches are saved. Each lock captures the current score and condition in game.");
    kv("jasonLock", cfg.jasonLock ? "true" : "false");
    kv("luciaLock", cfg.luciaLock ? "true" : "false");
    line("");
    line("[Focus]");
    line("; Unlimited Focus (Focus page): tops up the Focus meter four times a second. Default OFF.");
    kv("unlimited", cfg.unlimitedFocus ? "true" : "false", "saved automatically");
    return out;
}

bool applyPersistedSettingText(std::string_view diskText,
                               PersistedSetting setting,
                               const KuroConfig& live,
                               std::string& textOut,
                               std::string* errorOut) {
    try {
        const auto settingIndex = static_cast<std::size_t>(setting);
        if (settingIndex >= std::size(kSettingLayouts)) {
            setErr(errorOut, "unknown persisted setting");
            return false;
        }
        const SettingLayout& layout = kSettingLayouts[settingIndex];
        std::string value;
        if (!persistedSettingValue(setting, live, value)) {
            setErr(errorOut, "setting has no INI value");
            return false;
        }
        {
            KuroConfig onDisk{};
            std::string parseErr;
            if (!parseUnifiedConfigText(diskText, onDisk, &parseErr)) {
                setErr(errorOut, "KuroMDRenu.ini does not parse (" + parseErr + "); nothing was changed");
                return false;
            }
        }

        const std::string_view bom = (diskText.substr(0u, kUtf8Bom.size()) == kUtf8Bom) ? kUtf8Bom : std::string_view{};
        IniShape shape = shapeIniText(diskText.substr(bom.size()));
        const std::string dominantTerm = (diskText.find("\r\n") == std::string_view::npos) ? "\n" : "\r\n";

        bool present = false;
        for (const IniKeyLine& key : shape.keys) {
            // Story Lock boots ON and is never persisted OFF: a hand-written false is ignored by the
            // parser and gets rewritten to the value the menu really boots with.
            if ((key.section.empty() || key.section == "general") && (key.key == "storylock" || key.key == "storyguard")) {
                const std::string& raw = shape.lines[key.index].text;
                const std::string current = lower(trim(raw.substr(key.eq + 1u, key.comment - key.eq - 1u)));
                if (current != "1" && current != "true" && current != "yes" && current != "on") {
                    rewriteValue(shape.lines[key.index], key, "true");
                }
            }
            // Every line the strict parser reads this setting from is rewritten, so a duplicate or
            // alias line further down can never win over the new value.
            for (std::size_t s = 0u; s < layout.slotCount; ++s) {
                if (isInList(layout.slots[s].sections, key.section) && isInList(layout.slots[s].keys, key.key)) {
                    rewriteValue(shape.lines[key.index], key, value);
                    present = true;
                }
            }
        }

        if (!present) {
            const std::string newLine = std::string(layout.homeKey) + " = " + value;
            bool inserted = false;
            for (std::size_t s = 0u; s < layout.slotCount && !inserted; ++s) {
                for (const IniHeader& header : shape.headers) {
                    if (!isInList(layout.slots[s].sections, header.section)) continue;
                    // After the last `key = value` line of that section (right below the header when it has none).
                    std::size_t insertAt = header.index + 1u;
                    for (std::size_t i = header.index + 1u; i < shape.lines.size(); ++i) {
                        if (shape.isHeader[i]) break;
                        if (shape.isKey[i]) insertAt = i + 1u;
                    }
                    IniLine& anchor = shape.lines[insertAt - 1u];
                    if (anchor.term.empty()) anchor.term = dominantTerm;  // unterminated last line
                    const std::string term = anchor.term;
                    shape.lines.insert(shape.lines.begin() + static_cast<std::ptrdiff_t>(insertAt), IniLine{newLine, term});
                    shape.isKey.insert(shape.isKey.begin() + static_cast<std::ptrdiff_t>(insertAt), true);
                    inserted = true;
                    break;
                }
            }
            if (!inserted) {
                if (!shape.lines.empty()) {
                    if (shape.lines.back().term.empty()) shape.lines.back().term = dominantTerm;
                    if (!isBlankLine(shape.lines.back())) shape.lines.push_back(IniLine{"", dominantTerm});
                }
                shape.lines.push_back(IniLine{"[" + std::string(layout.homeSection) + "]", dominantTerm});
                shape.lines.push_back(IniLine{newLine, dominantTerm});
            }
        }

        std::string out;
        out.reserve(diskText.size() + 64u);
        out.append(bom);
        for (const IniLine& line : shape.lines) {
            out += line.text;
            out += line.term;
        }
        textOut = std::move(out);
        setErr(errorOut, {});
        return true;
    } catch (...) {
        setErr(errorOut, "unexpected error while updating the settings text");
        return false;
    }
}

bool saveUnifiedConfigSetting(const std::filesystem::path& iniPath,
                              PersistedSetting setting,
                              const KuroConfig& live,
                              UnifiedConfigSave* saveOut,
                              std::string* errorOut) noexcept {
    try {
        std::string diskText;
        std::string newText;
        switch (readIniFile(iniPath, diskText)) {
        case ReadResult::Missing:
            // No INI yet: create the whole file from the live settings.
            newText = serializeUnifiedConfigText(live);
            break;
        case ReadResult::Read:
            if (!applyPersistedSettingText(diskText, setting, live, newText, errorOut)) return false;
            break;
        case ReadResult::Unreadable:
        default:
            setErr(errorOut, "KuroMDRenu.ini exists but cannot be read; nothing was changed");
            return false;
        }

        // Never write a file our own strict parser would reject.
        UnifiedConfigSave save{};
        {
            std::string parseErr;
            if (!parseUnifiedConfigText(newText, save.onDisk, &parseErr)) {
                setErr(errorOut, "internal error: the generated settings failed the strict parse (" + parseErr + "); nothing was written");
                return false;
            }
        }
        if (!atomicWriteText(iniPath, newText, save.stamp)) {
            setErr(errorOut, "KuroMDRenu.ini could not be replaced (read-only, locked, or the folder is not writable); nothing was changed");
            return false;
        }
        setErr(errorOut, {});
        if (saveOut) *saveOut = std::move(save);
        return true;
    } catch (...) {
        setErr(errorOut, "unexpected error while saving KuroMDRenu.ini");
        return false;
    }
}

KuroConfig configForSave(const KuroConfig& lastDisk, const KuroConfig& live) {
    KuroConfig out                         = lastDisk;
    out.jasonLock                          = live.jasonLock;
    out.luciaLock                          = live.luciaLock;
    out.unlimitedFocus                     = live.unlimitedFocus;
    out.playerControlEnabled               = live.playerControlEnabled;
    out.playerControl.vehicleEnabled       = live.playerControl.vehicleEnabled;
    out.playerControl.activateMode         = live.playerControl.activateMode;
    out.playerControl.releaseMode          = live.playerControl.releaseMode;
    out.cameraFix.enabled                  = live.cameraFix.enabled;
    out.cameraFix.suppressVehicleCam       = live.cameraFix.suppressVehicleCam;
    out.cameraFix.suppressCombatCam        = live.cameraFix.suppressCombatCam;
    out.cameraFix.exitActiveCinematics     = live.cameraFix.exitActiveCinematics;
    out.cameraFix.diagnostics              = live.cameraFix.diagnostics;
    out.phoneDnd                           = live.phoneDnd;
    out.restrictedAreas                    = live.restrictedAreas;
    return out;
}

void UnifiedConfigWatcher::observe(const std::filesystem::path& iniPath) noexcept {
    UnifiedConfigStamp now{};
    if (queryStamp(iniPath, now)) last_ = now;
}

bool UnifiedConfigWatcher::poll(const std::filesystem::path& iniPath, uint64_t nowMs) noexcept {
    if (nowMs < nextCheckMs_) return false;
    nextCheckMs_ = nowMs + 1000u;
    UnifiedConfigStamp now{};
    if (!queryStamp(iniPath, now) || now == last_) return false;
    // Remember the new file even if the reload that follows fails, so a malformed file is not retried every second.
    last_ = now;
    return true;
}

bool UnifiedConfigWatcher::pending(const std::filesystem::path& iniPath) const noexcept {
    UnifiedConfigStamp now{};
    return queryStamp(iniPath, now) && !(now == last_);
}

std::wstring resolvePluginDirectory(std::wstring moduleDir) {
    while (moduleDir.size() > 1u && (moduleDir.back() == L'\\' || moduleDir.back() == L'/')) {
        moduleDir.pop_back();
    }
    const auto slash = moduleDir.find_last_of(L"\\/");
    const std::wstring leaf = (slash == std::wstring::npos) ? moduleDir : moduleDir.substr(slash + 1u);
    std::wstring leafLower = leaf;
    for (wchar_t& ch : leafLower) {
        if (ch >= L'A' && ch <= L'Z') ch = static_cast<wchar_t>(ch - L'A' + L'a');
    }
    if (leafLower == L".vise-hot" && slash != std::wstring::npos && slash > 0u) {
        return moduleDir.substr(0u, slash);
    }
    return moduleDir;
}

} // namespace kuro
