#include "config.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <sstream>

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
           sec == "playercontrol" || sec == "player_control" ||
           sec == "noforcedcam" || sec == "no_forced_cam" ||
           sec == "camerafix" || sec == "camera_fix" ||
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
    if (!file) return VK_F6;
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
    return VK_F6;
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
                } else if (key == "cameradumpkey" || key == "camera_dump_key") {
                    int vk = 0;
                    if (!parseOptionalHotkeyStrict(val, vk)) {
                        setErr(errorOut, "invalid cameraDumpKey on line " + std::to_string(lineNo));
                        return false;
                    }
                    fresh.cameraDumpKey = vk;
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
    if (reloaded.playerControl.vehicleEnabled == lastDisk.playerControl.vehicleEnabled) merged.playerControl.vehicleEnabled = live.playerControl.vehicleEnabled;
    if (reloaded.playerControl.activateMode == lastDisk.playerControl.activateMode) merged.playerControl.activateMode = live.playerControl.activateMode;
    if (reloaded.playerControl.releaseMode == lastDisk.playerControl.releaseMode) merged.playerControl.releaseMode = live.playerControl.releaseMode;
    if (reloaded.cameraFix.enabled == lastDisk.cameraFix.enabled) merged.cameraFix.enabled = live.cameraFix.enabled;
    if (reloaded.cameraFix.suppressVehicleCam == lastDisk.cameraFix.suppressVehicleCam) merged.cameraFix.suppressVehicleCam = live.cameraFix.suppressVehicleCam;
    if (reloaded.cameraFix.suppressCombatCam == lastDisk.cameraFix.suppressCombatCam) merged.cameraFix.suppressCombatCam = live.cameraFix.suppressCombatCam;
    if (reloaded.cameraFix.exitActiveCinematics == lastDisk.cameraFix.exitActiveCinematics) merged.cameraFix.exitActiveCinematics = live.cameraFix.exitActiveCinematics;
    if (reloaded.cameraFix.diagnostics == lastDisk.cameraFix.diagnostics) merged.cameraFix.diagnostics = live.cameraFix.diagnostics;
    if (reloaded.cameraAutoGrab == lastDisk.cameraAutoGrab) merged.cameraAutoGrab = live.cameraAutoGrab;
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
