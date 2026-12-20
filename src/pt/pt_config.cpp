// pt_config.cpp -- INI parsing for the PhoneTrace module. See pt_config.h.
#include "pt_config.h"

#include <windows.h>

#include <cstring>

namespace pt {

namespace {

std::string_view trim(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

bool parseBool(std::string_view v, bool dflt) noexcept {
    v = trim(v);
    if (v == "1" || v == "true" || v == "on" || v == "yes") return true;
    if (v == "0" || v == "false" || v == "off" || v == "no") return false;
    return dflt;
}

}  // namespace

void parseConfigText(std::string_view text, Config& out) noexcept {
    bool inSection = false;
    std::size_t pos = 0;
    while (pos <= text.size()) {
        const std::size_t eol = text.find('\n', pos);
        std::string_view line = text.substr(pos, (eol == std::string_view::npos ? text.size() : eol) - pos);
        line = trim(line);
        if (!line.empty() && line.front() != '#' && line.front() != ';') {
            if (line.front() == '[' && line.back() == ']') {
                const std::string_view sec = trim(line.substr(1, line.size() - 2));
                inSection = (sec == "phone_trace");
            } else if (inSection) {
                const std::size_t eq = line.find('=');
                if (eq != std::string_view::npos) {
                    const std::string_view key = trim(line.substr(0, eq));
                    const std::string_view val = trim(line.substr(eq + 1));
                    if (key == "enabled") {
                        out.enabled = parseBool(val, out.enabled);
                    } else if (key == "log_dir") {
                        out.logDir.assign(val);
                    }
                }
            }
        }
        if (eol == std::string_view::npos) break;
        pos = eol + 1;
    }
}

Config loadConfigFile(const std::wstring& moduleDir) {
    Config cfg{};
    std::wstring path = moduleDir;
    if (!path.empty() && path.back() == L'\\') path.pop_back();
    path += L"\\" + std::wstring(kIniFileName, kIniFileName + strlen(kIniFileName));
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return cfg;  // missing INI = default (disabled)
    std::string text;
    char buf[4096];
    DWORD got = 0;
    while (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got) text.append(buf, got);
    CloseHandle(h);
    parseConfigText(text, cfg);
    return cfg;
}

}  // namespace pt
