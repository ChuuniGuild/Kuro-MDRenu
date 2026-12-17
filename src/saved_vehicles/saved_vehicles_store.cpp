#include "saved_vehicles.h"

#include "../config.h"
#include "plate_compat.h"

#include <windows.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <set>
#include <unordered_set>

namespace kuro::saved_veh {

namespace {

constexpr std::size_t kMaxJsonDepth        = 8u;
constexpr std::size_t kMaxJsonNodes        = 65536u;
constexpr std::size_t kMaxJsonObjectFields = 64u;

bool isAsciiSpace(char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

bool isHexDigit(char ch) noexcept {
    return (ch >= '0' && ch <= '9') ||
           (ch >= 'A' && ch <= 'F') ||
           (ch >= 'a' && ch <= 'f');
}

uint32_t hexVal(char ch) noexcept {
    if (ch >= '0' && ch <= '9') return static_cast<uint32_t>(ch - '0');
    if (ch >= 'A' && ch <= 'F') return static_cast<uint32_t>(10 + (ch - 'A'));
    if (ch >= 'a' && ch <= 'f') return static_cast<uint32_t>(10 + (ch - 'a'));
    return 0u;
}

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6u)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

void appendJsonEscapedString(std::string& out, std::string_view s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b";  break;
        case '\f': out += "\\f";  break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:
            if (c < 0x20u) {
                char buf[8]{};
                std::snprintf(buf, sizeof(buf), "\\u%04X", static_cast<unsigned>(c));
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    out.push_back('"');
}

void appendClassicFloat(std::string& out, float value) {
    const float v = std::isfinite(value) ? value : 0.0f;
    char buf[64]{};
    auto res = std::to_chars(buf, buf + sizeof(buf), v, std::chars_format::general,
                             std::numeric_limits<float>::max_digits10);
    if (res.ec == std::errc{}) {
        std::string_view sv(buf, static_cast<std::size_t>(res.ptr - buf));
        out.append(sv);
        if (sv.find('.') == std::string_view::npos &&
            sv.find('e') == std::string_view::npos &&
            sv.find('E') == std::string_view::npos) {
            out += ".0";
        }
    } else {
        out += "0.0";
    }
}

void appendUint(std::string& out, uint64_t value) {
    char buf[32]{};
    auto res = std::to_chars(buf, buf + sizeof(buf), value);
    if (res.ec == std::errc{}) {
        out.append(buf, static_cast<std::size_t>(res.ptr - buf));
    } else {
        out += "0";
    }
}

void appendInt(std::string& out, int64_t value) {
    char buf[32]{};
    auto res = std::to_chars(buf, buf + sizeof(buf), value);
    if (res.ec == std::errc{}) {
        out.append(buf, static_cast<std::size_t>(res.ptr - buf));
    } else {
        out += "0";
    }
}

struct JsonValue {
    enum class Kind : uint8_t { Null, Bool, Number, String, Array, Object };

    Kind                                         kind = Kind::Null;
    bool                                         boolVal = false;
    std::string                                  strVal{};    // string text or raw number token
    std::vector<JsonValue>                       arrVal{};
    std::vector<std::pair<std::string, JsonValue>> objVal{};

    const JsonValue* findField(std::string_view key) const noexcept {
        if (kind != Kind::Object) return nullptr;
        for (const auto& kv : objVal) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }
};

class StrictJsonParser {
public:
    explicit StrictJsonParser(std::string_view text) noexcept : text_(text) {}

    bool parse(JsonValue& out, std::string& errorOut) {
        skipWs();
        if (!parseValue(out, 0u, errorOut)) return false;
        skipWs();
        if (pos_ != text_.size()) {
            errorOut = "Unexpected trailing characters in JSON";
            return false;
        }
        return true;
    }

private:
    void skipWs() noexcept {
        while (pos_ < text_.size() && isAsciiSpace(text_[pos_])) ++pos_;
    }

    bool consumeNode(std::string& errorOut) noexcept {
        if (++nodes_ > kMaxJsonNodes) {
            errorOut = "JSON node limit exceeded";
            return false;
        }
        return true;
    }

    bool parseValue(JsonValue& out, std::size_t depth, std::string& errorOut) {
        if (depth > kMaxJsonDepth) {
            errorOut = "JSON nesting depth exceeded";
            return false;
        }
        if (!consumeNode(errorOut)) return false;
        skipWs();
        if (pos_ >= text_.size()) {
            errorOut = "Unexpected end of JSON";
            return false;
        }
        const char ch = text_[pos_];
        if (ch == '{') return parseObject(out, depth, errorOut);
        if (ch == '[') return parseArray(out, depth, errorOut);
        if (ch == '"') {
            out = {};
            out.kind = JsonValue::Kind::String;
            return parseString(out.strVal, errorOut);
        }
        if (ch == 't') {
            if (text_.substr(pos_, 4u) != "true") {
                errorOut = "Invalid JSON literal";
                return false;
            }
            pos_ += 4u;
            out = {};
            out.kind = JsonValue::Kind::Bool;
            out.boolVal = true;
            return true;
        }
        if (ch == 'f') {
            if (text_.substr(pos_, 5u) != "false") {
                errorOut = "Invalid JSON literal";
                return false;
            }
            pos_ += 5u;
            out = {};
            out.kind = JsonValue::Kind::Bool;
            out.boolVal = false;
            return true;
        }
        if (ch == 'n') {
            if (text_.substr(pos_, 4u) != "null") {
                errorOut = "Invalid JSON literal";
                return false;
            }
            pos_ += 4u;
            out = {};
            out.kind = JsonValue::Kind::Null;
            return true;
        }
        if (ch == '-' || (ch >= '0' && ch <= '9')) {
            return parseNumber(out, errorOut);
        }
        errorOut = "Invalid JSON token";
        return false;
    }

    bool parseHex4(uint32_t& out) noexcept {
        if (pos_ + 4u > text_.size()) return false;
        uint32_t v = 0u;
        for (std::size_t i = 0u; i < 4u; ++i) {
            const char c = text_[pos_ + i];
            if (!isHexDigit(c)) return false;
            v = (v << 4u) | hexVal(c);
        }
        pos_ += 4u;
        out = v;
        return true;
    }

    bool parseString(std::string& out, std::string& errorOut) {
        out.clear();
        if (pos_ >= text_.size() || text_[pos_] != '"') {
            errorOut = "Expected JSON string";
            return false;
        }
        ++pos_;
        while (pos_ < text_.size()) {
            const unsigned char c = static_cast<unsigned char>(text_[pos_++]);
            if (c == '"') return true;
            if (c < 0x20u) {
                errorOut = "Unescaped control character in JSON string";
                return false;
            }
            if (c != '\\') {
                out.push_back(static_cast<char>(c));
                continue;
            }
            if (pos_ >= text_.size()) {
                errorOut = "Unterminated escape in JSON string";
                return false;
            }
            const char esc = text_[pos_++];
            switch (esc) {
            case '"':  out.push_back('"');  break;
            case '\\': out.push_back('\\'); break;
            case '/':  out.push_back('/');  break;
            case 'b':  out.push_back('\b'); break;
            case 'f':  out.push_back('\f'); break;
            case 'n':  out.push_back('\n'); break;
            case 'r':  out.push_back('\r'); break;
            case 't':  out.push_back('\t'); break;
            case 'u': {
                uint32_t cp = 0u;
                if (!parseHex4(cp)) {
                    errorOut = "Invalid \\u escape in JSON string";
                    return false;
                }
                if (cp >= 0xD800u && cp <= 0xDBFFu) {
                    if (pos_ + 2u > text_.size() || text_[pos_] != '\\' || text_[pos_ + 1u] != 'u') {
                        errorOut = "Unpaired high surrogate in JSON string";
                        return false;
                    }
                    pos_ += 2u;
                    uint32_t lo = 0u;
                    if (!parseHex4(lo) || lo < 0xDC00u || lo > 0xDFFFu) {
                        errorOut = "Invalid low surrogate in JSON string";
                        return false;
                    }
                    cp = 0x10000u + (((cp - 0xD800u) << 10u) | (lo - 0xDC00u));
                } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                    errorOut = "Unexpected low surrogate in JSON string";
                    return false;
                }
                appendUtf8(out, cp);
                break;
            }
            default:
                errorOut = "Invalid escape sequence in JSON string";
                return false;
            }
        }
        errorOut = "Unterminated JSON string";
        return false;
    }

    bool parseNumber(JsonValue& out, std::string& errorOut) {
        const std::size_t start = pos_;
        if (pos_ < text_.size() && text_[pos_] == '-') ++pos_;
        if (pos_ >= text_.size()) {
            errorOut = "Invalid JSON number";
            return false;
        }
        if (text_[pos_] == '0') {
            ++pos_;
            if (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
                errorOut = "Leading zero in JSON number";
                return false;
            }
        } else if (text_[pos_] >= '1' && text_[pos_] <= '9') {
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        } else {
            errorOut = "Invalid JSON number";
            return false;
        }
        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            if (pos_ >= text_.size() || text_[pos_] < '0' || text_[pos_] > '9') {
                errorOut = "Invalid fractional JSON number";
                return false;
            }
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) ++pos_;
            if (pos_ >= text_.size() || text_[pos_] < '0' || text_[pos_] > '9') {
                errorOut = "Invalid exponent in JSON number";
                return false;
            }
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        out = {};
        out.kind = JsonValue::Kind::Number;
        out.strVal = std::string(text_.substr(start, pos_ - start));
        return true;
    }

    bool parseArray(JsonValue& out, std::size_t depth, std::string& errorOut) {
        out = {};
        out.kind = JsonValue::Kind::Array;
        ++pos_;  // '['
        skipWs();
        if (pos_ < text_.size() && text_[pos_] == ']') {
            ++pos_;
            return true;
        }
        for (;;) {
            JsonValue elem;
            if (!parseValue(elem, depth + 1u, errorOut)) return false;
            out.arrVal.push_back(std::move(elem));
            skipWs();
            if (pos_ >= text_.size()) {
                errorOut = "Unterminated JSON array";
                return false;
            }
            if (text_[pos_] == ']') {
                ++pos_;
                return true;
            }
            if (text_[pos_] != ',') {
                errorOut = "Expected ',' or ']' in JSON array";
                return false;
            }
            ++pos_;
        }
    }

    bool parseObject(JsonValue& out, std::size_t depth, std::string& errorOut) {
        out = {};
        out.kind = JsonValue::Kind::Object;
        ++pos_;  // '{'
        skipWs();
        if (pos_ < text_.size() && text_[pos_] == '}') {
            ++pos_;
            return true;
        }
        std::unordered_set<std::string> seenKeys;
        for (;;) {
            skipWs();
            if (pos_ >= text_.size() || text_[pos_] != '"') {
                errorOut = "Expected string key in JSON object";
                return false;
            }
            std::string key;
            if (!parseString(key, errorOut)) return false;
            if (!seenKeys.insert(key).second) {
                errorOut = "Duplicate key in JSON object: " + key;
                return false;
            }
            if (out.objVal.size() >= kMaxJsonObjectFields) {
                errorOut = "JSON object member limit exceeded";
                return false;
            }
            skipWs();
            if (pos_ >= text_.size() || text_[pos_] != ':') {
                errorOut = "Expected ':' after JSON object key";
                return false;
            }
            ++pos_;
            JsonValue val;
            if (!parseValue(val, depth + 1u, errorOut)) return false;
            out.objVal.emplace_back(std::move(key), std::move(val));
            skipWs();
            if (pos_ >= text_.size()) {
                errorOut = "Unterminated JSON object";
                return false;
            }
            if (text_[pos_] == '}') {
                ++pos_;
                return true;
            }
            if (text_[pos_] != ',') {
                errorOut = "Expected ',' or '}' in JSON object";
                return false;
            }
            ++pos_;
        }
    }

    std::string_view text_;
    std::size_t      pos_   = 0u;
    std::size_t      nodes_ = 0u;
};

bool parseJsonUint32(const JsonValue& v, uint32_t& out) noexcept {
    if (v.kind != JsonValue::Kind::Number || v.strVal.empty()) return false;
    if (v.strVal[0] == '-' || v.strVal.find('.') != std::string::npos ||
        v.strVal.find('e') != std::string::npos || v.strVal.find('E') != std::string::npos) {
        return false;
    }
    uint64_t parsed = 0u;
    const char* begin = v.strVal.data();
    const char* end   = begin + v.strVal.size();
    const auto res = std::from_chars(begin, end, parsed);
    if (res.ec != std::errc{} || res.ptr != end || parsed > 0xFFFFFFFFull) return false;
    out = static_cast<uint32_t>(parsed);
    return true;
}

bool parseJsonInt32(const JsonValue& v, int32_t& out) noexcept {
    if (v.kind != JsonValue::Kind::Number || v.strVal.empty()) return false;
    if (v.strVal.find('.') != std::string::npos ||
        v.strVal.find('e') != std::string::npos || v.strVal.find('E') != std::string::npos) {
        return false;
    }
    int64_t parsed = 0;
    const char* begin = v.strVal.data();
    const char* end   = begin + v.strVal.size();
    const auto res = std::from_chars(begin, end, parsed);
    if (res.ec != std::errc{} || res.ptr != end) return false;
    if (parsed < std::numeric_limits<int32_t>::min() || parsed > std::numeric_limits<int32_t>::max()) {
        return false;
    }
    out = static_cast<int32_t>(parsed);
    return true;
}

bool parseJsonFiniteFloat(const JsonValue& v, float& out) noexcept {
    if (v.kind != JsonValue::Kind::Number || v.strVal.empty()) return false;
    double parsed = 0.0;
    const char* begin = v.strVal.data();
    const char* end   = begin + v.strVal.size();
    const auto res = std::from_chars(begin, end, parsed);
    if (res.ec != std::errc{} || res.ptr != end || !std::isfinite(parsed)) return false;
    const float f = static_cast<float>(parsed);
    if (!std::isfinite(f)) return false;
    out = f;
    return true;
}

bool readFileCappedWin32(const std::filesystem::path& path,
                         std::size_t maxBytes,
                         bool& existsOut,
                         std::string& outBytes,
                         std::string& errorOut) {
    existsOut = false;
    outBytes.clear();

    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            return true;
        }
        errorOut = "Could not open saved vehicle file";
        return false;
    }
    existsOut = true;

    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 ||
        static_cast<uint64_t>(sz.QuadPart) > static_cast<uint64_t>(maxBytes)) {
        CloseHandle(h);
        errorOut = "Saved vehicle file exceeds maximum allowed size";
        return false;
    }

    const std::size_t total = static_cast<std::size_t>(sz.QuadPart);
    outBytes.resize(total);
    std::size_t offset = 0u;
    while (offset < total) {
        const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(total - offset, 1u << 20u));
        DWORD got = 0u;
        if (!ReadFile(h, outBytes.data() + offset, chunk, &got, nullptr)) {
            CloseHandle(h);
            outBytes.clear();
            errorOut = "Failed reading saved vehicle file";
            return false;
        }
        if (got == 0u) break;
        offset += got;
    }
    CloseHandle(h);
    outBytes.resize(offset);
    return true;
}

bool writeAllFlushedWin32(const std::filesystem::path& path,
                          std::string_view data,
                          std::string& errorOut) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0u, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        errorOut = "Could not create temporary saved vehicle file";
        return false;
    }
    std::size_t offset = 0u;
    while (offset < data.size()) {
        const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(data.size() - offset, 1u << 20u));
        DWORD wrote = 0u;
        if (!WriteFile(h, data.data() + offset, chunk, &wrote, nullptr) || wrote != chunk) {
            CloseHandle(h);
            DeleteFileW(path.c_str());
            errorOut = "Failed writing temporary saved vehicle file";
            return false;
        }
        offset += wrote;
    }
    if (!FlushFileBuffers(h)) {
        CloseHandle(h);
        DeleteFileW(path.c_str());
        errorOut = "Failed flushing temporary saved vehicle file";
        return false;
    }
    CloseHandle(h);
    return true;
}

}  // namespace

std::string sanitizeSavedName(std::string_view raw) {
    std::string out;
    out.reserve(std::min(raw.size(), kMaxSavedNameLen));
    bool prevSpace = true;
    for (unsigned char c : raw) {
        if (c < 0x20u || c == 0x7Fu) continue;
        if (c == '/' || c == '\\' || c == '"' || c == '\'' || c == ':' ||
            c == '*' || c == '?' || c == '<' || c == '>' || c == '|') {
            continue;
        }
        if (c == ' ' || c == '\t') {
            if (!prevSpace && out.size() < kMaxSavedNameLen) {
                out.push_back(' ');
                prevSpace = true;
            }
            continue;
        }
        if (out.size() >= kMaxSavedNameLen) break;
        out.push_back(static_cast<char>(c));
        prevSpace = false;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::string formatModelHash64(uint64_t hash) {
    char buf[24]{};
    std::snprintf(buf, sizeof(buf), "0x%016llX", static_cast<unsigned long long>(hash));
    return std::string(buf);
}

bool parseModelHash64Hex(std::string_view text, uint64_t& hashOut) noexcept {
    hashOut = 0u;
    if (text.size() != 18u) return false;
    if (text[0] != '0' || (text[1] != 'x' && text[1] != 'X')) return false;
    uint64_t v = 0u;
    for (std::size_t i = 2u; i < 18u; ++i) {
        if (!isHexDigit(text[i])) return false;
        v = (v << 4u) | static_cast<uint64_t>(hexVal(text[i]));
    }
    if (v == 0u) return false;
    hashOut = v;
    return true;
}

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c + ('a' - 'A')));
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

float clampUnitFloat(float v, float fallback) noexcept {
    if (!std::isfinite(v)) return fallback;
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

bool validateSavedVehicleEntry(const SavedVehicleEntry& entry, std::string& errorOut) {
    const std::string cleanName = sanitizeSavedName(entry.name);
    if (cleanName.empty() || cleanName != entry.name) {
        errorOut = "Invalid saved vehicle name";
        return false;
    }
    if (entry.modelHash == 0u) {
        errorOut = "Saved vehicle model_hash cannot be zero";
        return false;
    }
    if (entry.plateType < 0 || entry.plateType > 3) {
        errorOut = "Saved vehicle plate_type out of range (0..3)";
        return false;
    }
    if (sanitizePlateText(entry.plateText) != entry.plateText) {
        errorOut = "Saved vehicle plate_text is not sanitized";
        return false;
    }
    if (entry.mods.size() > kMaxSavedMods) {
        errorOut = "Saved vehicle exceeds maximum 256 mods";
        return false;
    }
    std::unordered_set<uint32_t> seenMods;
    for (uint32_t m : entry.mods) {
        if (m == 0u) {
            errorOut = "Saved vehicle mod hash cannot be zero";
            return false;
        }
        if (!seenMods.insert(m).second) {
            errorOut = "Duplicate mod hash in saved vehicle";
            return false;
        }
    }
    if (entry.lights.size() > kMaxSavedLights) {
        errorOut = "Saved vehicle exceeds maximum 64 lights";
        return false;
    }
    for (const auto& l : entry.lights) {
        if (l.group == 0u) {
            errorOut = "Saved vehicle light group cannot be zero";
            return false;
        }
    }
    auto checkUnit = [&](float f, const char* label) -> bool {
        if (!std::isfinite(f) || f < 0.0f || f > 1.0f) {
            errorOut = std::string("Saved vehicle ") + label + " out of range (0..1)";
            return false;
        }
        return true;
    };
    if (!checkUnit(entry.dirt, "dirt")) return false;
    if (!checkUnit(entry.interiorDirt, "interior_dirt")) return false;
    if (!checkUnit(entry.engineHealth, "engine_health")) return false;
    if (!checkUnit(entry.bodyHealth, "body_health")) return false;
    if (!checkUnit(entry.tankHealth, "tank_health")) return false;
    return true;
}

Vec3f computeSpawnPosition(Vec3f anchorPos, float anchorHeadingRad, bool inVehicle) noexcept {
    // Matches VISE v0.6.2 non-clone garage spawn placement (trainer.cpp:4414-4419):
    // 9.0 m ahead when in a vehicle, 6.0 m ahead on foot, +1.0 m Z.
    const float dist = inVehicle ? kSpawnOffsetInCarM : kSpawnOffsetOnFootM;
    return {
        anchorPos.x - std::sin(anchorHeadingRad) * dist,
        anchorPos.y + std::cos(anchorHeadingRad) * dist,
        anchorPos.z + kSpawnOffsetZM,
    };
}

std::filesystem::path SavedVehicleStore::storeFilePath(const std::filesystem::path& pluginDir) {
    const std::wstring resolved = kuro::resolvePluginDirectory(pluginDir.wstring());
    return std::filesystem::path(resolved) / L"KuroSavedVehicles" / L"vehicles.json";
}

bool SavedVehicleStore::encodeJson(const std::vector<SavedVehicleEntry>& entries,
                                   std::string& outJson) {
    outJson.clear();
    if (entries.size() > kMaxSavedVehicles) return false;

    std::string buf;
    buf.reserve(entries.size() * 512u + 64u);
    buf += "{\n  \"version\": 1,\n  \"vehicles\": [";
    for (std::size_t i = 0u; i < entries.size(); ++i) {
        const auto& e = entries[i];
        std::string err;
        if (!validateSavedVehicleEntry(e, err)) return false;

        if (i > 0u) buf += ",";
        buf += "\n    {\n";
        buf += "      \"name\": ";
        appendJsonEscapedString(buf, e.name);
        buf += ",\n      \"model_hash\": ";
        appendJsonEscapedString(buf, formatModelHash64(e.modelHash));
        buf += ",\n      \"model_name\": ";
        appendJsonEscapedString(buf, e.modelName.empty() ? formatModelHash64(e.modelHash) : e.modelName);
        buf += ",\n      \"primary_paint\": ";
        appendUint(buf, e.primaryPaint);
        buf += ",\n      \"secondary_paint\": ";
        appendUint(buf, e.secondaryPaint);
        buf += ",\n      \"pearlescent_paint\": ";
        appendUint(buf, e.pearlescentPaint);
        buf += ",\n      \"tertiary_paint\": ";
        appendUint(buf, e.tertiaryPaint);
        buf += ",\n      \"plate_text\": ";
        appendJsonEscapedString(buf, e.plateText);
        buf += ",\n      \"plate_type\": ";
        appendInt(buf, e.plateType);
        buf += ",\n      \"plate_style\": ";
        appendUint(buf, e.plateStyle);
        buf += ",\n      \"mods\": [";
        for (std::size_t m = 0u; m < e.mods.size(); ++m) {
            if (m > 0u) buf += ", ";
            appendUint(buf, e.mods[m]);
        }
        buf += "],\n      \"lights\": [";
        for (std::size_t l = 0u; l < e.lights.size(); ++l) {
            if (l > 0u) buf += ", ";
            buf += "{\"group\": ";
            appendUint(buf, e.lights[l].group);
            buf += ", \"on\": ";
            buf += e.lights[l].on ? "true" : "false";
            buf += "}";
        }
        buf += "],\n      \"dirt\": ";
        appendClassicFloat(buf, e.dirt);
        buf += ",\n      \"interior_dirt\": ";
        appendClassicFloat(buf, e.interiorDirt);
        buf += ",\n      \"engine_health\": ";
        appendClassicFloat(buf, e.engineHealth);
        buf += ",\n      \"body_health\": ";
        appendClassicFloat(buf, e.bodyHealth);
        buf += ",\n      \"tank_health\": ";
        appendClassicFloat(buf, e.tankHealth);
        buf += "\n    }";
    }
    if (!entries.empty()) buf += "\n  ";
    buf += "]\n}\n";
    if (buf.size() > kMaxStoreFileBytes) return false;
    outJson = std::move(buf);
    return true;
}

bool SavedVehicleStore::decodeJson(std::string_view jsonText,
                                   std::vector<SavedVehicleEntry>& outEntries,
                                   std::string& errorOut) {
    outEntries.clear();
    if (jsonText.size() > kMaxStoreFileBytes) {
        errorOut = "Saved vehicle JSON exceeds 2 MiB limit";
        return false;
    }

    // Strip optional UTF-8 BOM
    if (jsonText.size() >= 3u &&
        static_cast<unsigned char>(jsonText[0]) == 0xEFu &&
        static_cast<unsigned char>(jsonText[1]) == 0xBBu &&
        static_cast<unsigned char>(jsonText[2]) == 0xBFu) {
        jsonText.remove_prefix(3u);
    }

    JsonValue root;
    StrictJsonParser parser(jsonText);
    if (!parser.parse(root, errorOut)) return false;
    if (root.kind != JsonValue::Kind::Object) {
        errorOut = "Saved vehicle JSON root must be an object";
        return false;
    }

    const JsonValue* verField = root.findField("version");
    int32_t version = 0;
    if (!verField || !parseJsonInt32(*verField, version) || version != 1) {
        errorOut = "Unsupported or missing saved vehicle schema version";
        return false;
    }

    const JsonValue* vehArr = root.findField("vehicles");
    if (!vehArr || vehArr->kind != JsonValue::Kind::Array) {
        errorOut = "Missing 'vehicles' array in saved vehicle file";
        return false;
    }
    if (vehArr->arrVal.size() > kMaxSavedVehicles) {
        errorOut = "Saved vehicle file exceeds maximum 64 vehicles";
        return false;
    }

    std::vector<SavedVehicleEntry> parsed;
    parsed.reserve(vehArr->arrVal.size());
    std::unordered_set<std::string> seenLowerNames;

    for (const auto& item : vehArr->arrVal) {
        if (item.kind != JsonValue::Kind::Object) {
            errorOut = "Saved vehicle entry must be a JSON object";
            return false;
        }
        SavedVehicleEntry e{};

        const JsonValue* nameVal = item.findField("name");
        if (!nameVal || nameVal->kind != JsonValue::Kind::String) {
            errorOut = "Saved vehicle entry missing string 'name'";
            return false;
        }
        e.name = nameVal->strVal;

        const JsonValue* hashVal = item.findField("model_hash");
        if (!hashVal || hashVal->kind != JsonValue::Kind::String ||
            !parseModelHash64Hex(hashVal->strVal, e.modelHash)) {
            errorOut = "Saved vehicle entry has invalid 64-bit hex 'model_hash'";
            return false;
        }

        if (const JsonValue* mn = item.findField("model_name")) {
            if (mn->kind != JsonValue::Kind::String) {
                errorOut = "Saved vehicle 'model_name' must be a string";
                return false;
            }
            e.modelName = mn->strVal;
        } else {
            e.modelName = formatModelHash64(e.modelHash);
        }

        auto optU32 = [&](const char* field, uint32_t& dst) -> bool {
            if (const JsonValue* fv = item.findField(field)) {
                if (!parseJsonUint32(*fv, dst)) {
                    errorOut = std::string("Invalid uint32 field: ") + field;
                    return false;
                }
            }
            return true;
        };
        if (!optU32("primary_paint", e.primaryPaint)) return false;
        if (!optU32("secondary_paint", e.secondaryPaint)) return false;
        if (!optU32("pearlescent_paint", e.pearlescentPaint)) return false;
        if (!optU32("tertiary_paint", e.tertiaryPaint)) return false;
        if (!optU32("plate_style", e.plateStyle)) return false;

        if (const JsonValue* pt = item.findField("plate_text")) {
            if (pt->kind != JsonValue::Kind::String) {
                errorOut = "Saved vehicle 'plate_text' must be a string";
                return false;
            }
            e.plateText = pt->strVal;
        }
        if (const JsonValue* ptype = item.findField("plate_type")) {
            if (!parseJsonInt32(*ptype, e.plateType)) {
                errorOut = "Invalid 'plate_type'";
                return false;
            }
        }

        const JsonValue* modsVal = item.findField("mods");
        if (!modsVal || modsVal->kind != JsonValue::Kind::Array) {
            errorOut = "Saved vehicle entry missing 'mods' array";
            return false;
        }
        if (modsVal->arrVal.size() > kMaxSavedMods) {
            errorOut = "Saved vehicle entry exceeds 256 mods";
            return false;
        }
        e.mods.reserve(modsVal->arrVal.size());
        for (const auto& mv : modsVal->arrVal) {
            uint32_t mh = 0u;
            if (!parseJsonUint32(mv, mh)) {
                errorOut = "Invalid mod hash in 'mods'";
                return false;
            }
            e.mods.push_back(mh);
        }

        if (const JsonValue* lightsVal = item.findField("lights")) {
            if (lightsVal->kind != JsonValue::Kind::Array) {
                errorOut = "Saved vehicle 'lights' must be an array";
                return false;
            }
            if (lightsVal->arrVal.size() > kMaxSavedLights) {
                errorOut = "Saved vehicle entry exceeds 64 lights";
                return false;
            }
            e.lights.reserve(lightsVal->arrVal.size());
            for (const auto& lv : lightsVal->arrVal) {
                if (lv.kind != JsonValue::Kind::Object) {
                    errorOut = "Saved vehicle light entry must be an object";
                    return false;
                }
                const JsonValue* gf = lv.findField("group");
                const JsonValue* of = lv.findField("on");
                uint32_t grp = 0u;
                if (!gf || !parseJsonUint32(*gf, grp) || !of || of->kind != JsonValue::Kind::Bool) {
                    errorOut = "Invalid light entry in saved vehicle";
                    return false;
                }
                e.lights.push_back({grp, of->boolVal});
            }
        }

        auto optFloat = [&](const char* field, float& dst) -> bool {
            if (const JsonValue* fv = item.findField(field)) {
                if (!parseJsonFiniteFloat(*fv, dst)) {
                    errorOut = std::string("Invalid float field: ") + field;
                    return false;
                }
            }
            return true;
        };
        if (!optFloat("dirt", e.dirt)) return false;
        if (!optFloat("interior_dirt", e.interiorDirt)) return false;
        if (!optFloat("engine_health", e.engineHealth)) return false;
        if (!optFloat("body_health", e.bodyHealth)) return false;
        if (!optFloat("tank_health", e.tankHealth)) return false;

        if (!validateSavedVehicleEntry(e, errorOut)) return false;
        const std::string lower = toLowerAscii(e.name);
        if (!seenLowerNames.insert(lower).second) {
            errorOut = "Duplicate saved vehicle name (case-insensitive): " + e.name;
            return false;
        }
        parsed.push_back(std::move(e));
    }

    outEntries = std::move(parsed);
    return true;
}

bool SavedVehicleStore::loadFromPluginDir(const std::filesystem::path& pluginDir,
                                          std::string& errorOut) {
    return loadFromFile(storeFilePath(pluginDir), errorOut);
}

bool SavedVehicleStore::loadFromFile(const std::filesystem::path& filePath,
                                     std::string& errorOut) {
    filePath_ = filePath;
    entries_.clear();
    lastError_.clear();
    errorOut.clear();

    bool exists = false;
    std::string raw;
    std::string ioErr;
    if (!readFileCappedWin32(filePath_, kMaxStoreFileBytes, exists, raw, ioErr)) {
        loaded_    = false;
        writable_  = false;
        lastError_ = "Saved vehicle file is unreadable; existing file preserved";
        errorOut   = lastError_ + " (" + ioErr + ")";
        return false;
    }

    if (!exists) {
        loaded_   = true;
        writable_ = true;
        return true;
    }

    std::vector<SavedVehicleEntry> parsed;
    std::string parseErr;
    if (!decodeJson(raw, parsed, parseErr)) {
        loaded_    = false;
        writable_  = false;
        lastError_ = "Saved vehicle file is unreadable; existing file preserved";
        errorOut   = lastError_ + " (" + parseErr + ")";
        return false;
    }

    entries_  = std::move(parsed);
    loaded_   = true;
    writable_ = true;
    return true;
}

const SavedVehicleEntry* SavedVehicleStore::findByNameInsensitive(std::string_view name) const noexcept {
    const std::string needle = toLowerAscii(name);
    for (const auto& e : entries_) {
        if (toLowerAscii(e.name) == needle) return &e;
    }
    return nullptr;
}

std::string SavedVehicleStore::generateUniqueAutoName(std::string_view baseLabel) const {
    std::string base = sanitizeSavedName(baseLabel);
    if (base.empty()) base = "Saved Car";
    // Reserve space for " #999" suffix
    if (base.size() > kMaxSavedNameLen - 6u) {
        base.resize(kMaxSavedNameLen - 6u);
        while (!base.empty() && base.back() == ' ') base.pop_back();
    }
    for (uint32_t n = 1u; n <= 999u; ++n) {
        std::string cand = base + " #" + std::to_string(n);
        if (!findByNameInsensitive(cand)) return cand;
    }
    return {};
}

bool SavedVehicleStore::commitAtomic(const std::vector<SavedVehicleEntry>& candidate,
                                     std::string& errorOut) {
    if (!writable_) {
        errorOut = lastError_.empty()
            ? "Saved vehicle file is unreadable; existing file preserved"
            : lastError_;
        return false;
    }
    if (filePath_.empty()) {
        errorOut = "Saved vehicle store path is not configured";
        return false;
    }

    std::string encoded;
    if (!encodeJson(candidate, encoded)) {
        errorOut = "Could not encode saved vehicles JSON";
        return false;
    }

    // Re-parse and validate the exact serialized bytes before touching disk.
    std::vector<SavedVehicleEntry> roundTrip;
    std::string verifyErr;
    if (!decodeJson(encoded, roundTrip, verifyErr) || roundTrip.size() != candidate.size()) {
        errorOut = "Serialized saved vehicle validation failed: " + verifyErr;
        return false;
    }

    std::error_code ec;
    const auto parent = filePath_.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            errorOut = "Could not create KuroSavedVehicles directory";
            return false;
        }
    }

    const auto tmpPath = filePath_.wstring() + L".tmp";
    const auto bakPath = filePath_.wstring() + L".bak";

    if (!writeAllFlushedWin32(tmpPath, encoded, errorOut)) {
        return false;
    }

    if (std::filesystem::exists(filePath_, ec) && !ec) {
        // Best-effort backup of the previous valid file.
        (void)CopyFileW(filePath_.c_str(), bakPath.c_str(), FALSE);
    }

    if (!MoveFileExW(tmpPath.c_str(), filePath_.c_str(),
                     MOVEFILE_WRITE_THROUGH | MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmpPath.c_str());
        errorOut = "Could not atomically replace vehicles.json";
        return false;
    }

    entries_  = candidate;
    loaded_   = true;
    writable_ = true;
    lastError_.clear();
    return true;
}

bool SavedVehicleStore::put(SavedVehicleEntry entry, bool overwrite, std::string& errorOut) {
    if (!writable_) {
        errorOut = lastError_.empty()
            ? "Saved vehicle file is unreadable; existing file preserved"
            : lastError_;
        return false;
    }

    entry.name         = sanitizeSavedName(entry.name);
    entry.plateText    = sanitizePlateText(entry.plateText);
    entry.dirt         = clampUnitFloat(entry.dirt, 0.0f);
    entry.interiorDirt = clampUnitFloat(entry.interiorDirt, 0.0f);
    entry.engineHealth = clampUnitFloat(entry.engineHealth, 1.0f);
    entry.bodyHealth   = clampUnitFloat(entry.bodyHealth, 1.0f);
    entry.tankHealth   = clampUnitFloat(entry.tankHealth, 1.0f);
    if (entry.modelName.empty() && entry.modelHash != 0u) {
        entry.modelName = formatModelHash64(entry.modelHash);
    }

    if (!validateSavedVehicleEntry(entry, errorOut)) return false;

    std::vector<SavedVehicleEntry> candidate = entries_;
    const std::string lower = toLowerAscii(entry.name);
    auto it = std::find_if(candidate.begin(), candidate.end(), [&](const SavedVehicleEntry& e) {
        return toLowerAscii(e.name) == lower;
    });

    if (it != candidate.end()) {
        if (!overwrite) {
            errorOut = "A saved vehicle with that name already exists";
            return false;
        }
        *it = std::move(entry);
    } else {
        if (candidate.size() >= kMaxSavedVehicles) {
            errorOut = "Saved vehicle limit reached (64 max)";
            return false;
        }
        candidate.push_back(std::move(entry));
    }

    return commitAtomic(candidate, errorOut);
}

bool SavedVehicleStore::rename(std::string_view oldName,
                               std::string_view newName,
                               std::string& errorOut) {
    if (!writable_) {
        errorOut = lastError_.empty()
            ? "Saved vehicle file is unreadable; existing file preserved"
            : lastError_;
        return false;
    }

    const std::string cleanNew = sanitizeSavedName(newName);
    if (cleanNew.empty()) {
        errorOut = "New vehicle name cannot be empty";
        return false;
    }

    std::vector<SavedVehicleEntry> candidate = entries_;
    const std::string oldLower = toLowerAscii(oldName);
    const std::string newLower = toLowerAscii(cleanNew);

    auto targetIt = std::find_if(candidate.begin(), candidate.end(), [&](const SavedVehicleEntry& e) {
        return toLowerAscii(e.name) == oldLower;
    });
    if (targetIt == candidate.end()) {
        errorOut = "Saved vehicle not found";
        return false;
    }

    for (auto it = candidate.begin(); it != candidate.end(); ++it) {
        if (it != targetIt && toLowerAscii(it->name) == newLower) {
            errorOut = "Another saved vehicle already has that name";
            return false;
        }
    }

    targetIt->name = cleanNew;
    return commitAtomic(candidate, errorOut);
}

bool SavedVehicleStore::remove(std::string_view name, std::string& errorOut) {
    if (!writable_) {
        errorOut = lastError_.empty()
            ? "Saved vehicle file is unreadable; existing file preserved"
            : lastError_;
        return false;
    }

    std::vector<SavedVehicleEntry> candidate = entries_;
    const std::string lower = toLowerAscii(name);
    const auto oldSize = candidate.size();
    candidate.erase(
        std::remove_if(candidate.begin(), candidate.end(), [&](const SavedVehicleEntry& e) {
            return toLowerAscii(e.name) == lower;
        }),
        candidate.end());
    if (candidate.size() == oldSize) {
        errorOut = "Saved vehicle not found";
        return false;
    }
    return commitAtomic(candidate, errorOut);
}

}  // namespace kuro::saved_veh
