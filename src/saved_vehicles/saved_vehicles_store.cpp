#include "saved_vehicles.h"

#include "plate_compat.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <sstream>
#include <unordered_set>

namespace kuro::saved_veh {

namespace {

constexpr const char* kStoreIniHeader =
    "# Kuro MDRenu saved vehicles (Kerosene 0.14 1:1 format): slot.N = name|model|key|kit|preset|dirt|slot:part,...|part,...\n"
    "# Hashes in hex. An empty slot is slot:0. count = how many slots the page shows (10 to 200).\n";

std::string trimAscii(std::string_view sv) {
    std::size_t first = 0u;
    while (first < sv.size() && (sv[first] == ' ' || sv[first] == '\t' || sv[first] == '\r' || sv[first] == '\n')) {
        ++first;
    }
    std::size_t last = sv.size();
    while (last > first && (sv[last - 1u] == ' ' || sv[last - 1u] == '\t' || sv[last - 1u] == '\r' || sv[last - 1u] == '\n')) {
        --last;
    }
    return std::string(sv.substr(first, last - first));
}

std::vector<std::string> splitChar(std::string_view sv, char sep) {
    std::vector<std::string> out;
    std::size_t start = 0u;
    while (start <= sv.size()) {
        const std::size_t pos = sv.find(sep, start);
        if (pos == std::string_view::npos) {
            out.emplace_back(sv.substr(start));
            break;
        }
        out.emplace_back(sv.substr(start, pos - start));
        start = pos + 1u;
    }
    return out;
}

bool parseHexU32(std::string_view text, uint32_t& out) noexcept {
    const std::string t = trimAscii(text);
    if (t.empty()) {
        out = 0u;
        return true;
    }
    std::size_t idx = 0u;
    if (t.size() >= 2u && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) idx = 2u;
    if (idx >= t.size() || t.size() - idx > 8u) return false;
    uint32_t v = 0u;
    for (; idx < t.size(); ++idx) {
        const unsigned char c = static_cast<unsigned char>(t[idx]);
        uint32_t nib = 0u;
        if (c >= '0' && c <= '9') nib = static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') nib = static_cast<uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') nib = static_cast<uint32_t>(c - 'A' + 10);
        else return false;
        v = (v << 4u) | nib;
    }
    out = v;
    return true;
}

bool parseFloatField(std::string_view text, float& out) noexcept {
    const std::string t = trimAscii(text);
    if (t.empty()) {
        out = -1.0f;
        return true;
    }
    errno = 0;
    char* end = nullptr;
    const float v = std::strtof(t.c_str(), &end);
    if (errno == ERANGE || end == t.c_str() || !end || *end != '\0' || !std::isfinite(v)) return false;
    out = v;
    return true;
}

bool writeFileAndFlush(const std::filesystem::path& tmpPath, const std::string& payload, std::string& err) {
    HANDLE h = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0u, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        err = "Could not create temporary saved vehicle file";
        return false;
    }
    DWORD written = 0u;
    const BOOL ok = WriteFile(h, payload.data(), static_cast<DWORD>(payload.size()), &written, nullptr);
    const BOOL flushed = ok ? FlushFileBuffers(h) : FALSE;
    CloseHandle(h);
    if (!ok || !flushed || written != static_cast<DWORD>(payload.size())) {
        std::error_code ec;
        std::filesystem::remove(tmpPath, ec);
        err = "Could not write temporary saved vehicle file";
        return false;
    }
    return true;
}

int firstFreeSlot(int slotCount, const std::vector<SavedVehicleEntry>& entries) noexcept {
    std::unordered_set<int> used;
    used.reserve(entries.size());
    for (const auto& e : entries) used.insert(e.slotIndex);
    for (int i = 1; i <= slotCount; ++i) {
        if (!used.count(i)) return i;
    }
    return 0;
}

}  // namespace

std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : static_cast<char>(c));
    }
    return out;
}

std::string sanitizeSavedName(std::string_view raw) {
    std::string out;
    out.reserve(std::min(raw.size(), kMaxSavedNameLen));
    bool prevSpace = true;
    for (unsigned char c : raw) {
        if (c < 0x20u || c == 0x7Fu) continue;
        if (c == '|') c = ' ';  // pipe is the Kerosene INI field delimiter
        if (c == ' ') {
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
    const std::string t = trimAscii(text);
    std::size_t idx = 0u;
    if (t.size() >= 2u && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) idx = 2u;
    if (idx >= t.size() || t.size() - idx > 16u) return false;
    uint64_t v = 0u;
    for (; idx < t.size(); ++idx) {
        const unsigned char c = static_cast<unsigned char>(t[idx]);
        uint64_t nib = 0u;
        if (c >= '0' && c <= '9') nib = static_cast<uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f') nib = static_cast<uint64_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') nib = static_cast<uint64_t>(c - 'A' + 10);
        else return false;
        v = (v << 4u) | nib;
    }
    if (v == 0u) return false;
    hashOut = v;
    return true;
}

float clampUnitFloat(float v, float fallback) noexcept {
    if (!std::isfinite(v)) return fallback;
    return std::clamp(v, 0.0f, 1.0f);
}

bool validateSavedVehicleEntry(const SavedVehicleEntry& entry, std::string& errorOut) {
    errorOut.clear();
    const std::string clean = sanitizeSavedName(entry.name);
    if (clean.empty()) {
        errorOut = "Saved vehicle name cannot be empty";
        return false;
    }
    if (entry.modelHash == 0u) {
        errorOut = "Saved vehicle model hash cannot be zero";
        return false;
    }
    if (entry.slots.size() > kMaxSavedSlotsPerCar) {
        errorOut = "Saved vehicle slot list exceeds limit";
        return false;
    }
    if (entry.parts.size() > kMaxSavedPartsPerCar) {
        errorOut = "Saved vehicle part list exceeds limit";
        return false;
    }
    if (!std::isfinite(entry.dirt)) {
        errorOut = "Saved vehicle dirt must be finite";
        return false;
    }
    return true;
}

Vec3f computeSpawnPosition(Vec3f anchorPos, float anchorHeadingRad, bool inVehicle) noexcept {
    const float dist = inVehicle ? kSpawnOffsetInCarM : kSpawnOffsetOnFootM;
    const float fx = -std::sin(anchorHeadingRad);
    const float fy = std::cos(anchorHeadingRad);
    return {anchorPos.x + fx * dist, anchorPos.y + fy * dist, anchorPos.z + kSpawnOffsetZM};
}

std::string encodeKeroseneSavedLine(const SavedVehicleEntry& s) {
    std::string sl;
    char tmp[32]{};
    for (std::size_t i = 0u; i < s.slots.size(); ++i) {
        if (s.slots[i].slot == 0u) continue;
        std::snprintf(tmp, sizeof(tmp), sl.empty() ? "%X:%X" : ",%X:%X", s.slots[i].slot, s.slots[i].item);
        sl += tmp;
    }
    std::string pa;
    for (uint32_t p : s.parts) {
        if (p == 0u) continue;
        std::snprintf(tmp, sizeof(tmp), pa.empty() ? "%X" : ",%X", p);
        pa += tmp;
    }
    const std::string cleanName  = sanitizeSavedName(s.name);
    const std::string cleanModel = s.modelName.empty() ? formatModelHash64(s.modelHash) : sanitizeSavedName(s.modelName);
    const std::string cleanPlate = sanitizePlateText(s.plateText);
    const float dirtVal = std::isfinite(s.dirt) ? s.dirt : -1.0f;

    char head[256]{};
    std::snprintf(head, sizeof(head), "%s|%s|%016llX|%08X|%08X|%.2f|",
                  cleanName.c_str(), cleanModel.c_str(),
                  static_cast<unsigned long long>(s.modelHash),
                  s.kit, s.preset, dirtVal);
    std::string out(head);
    out += sl;
    out += '|';
    out += pa;
    if (!cleanPlate.empty()) {
        out += '|';
        out += cleanPlate;
    }
    return out;
}

bool decodeKeroseneSavedLine(std::string_view line, SavedVehicleEntry& outEntry, std::string& errorOut) {
    outEntry = {};
    errorOut.clear();
    const auto f = splitChar(line, '|');
    if (f.size() < 3u) {
        errorOut = "Malformed saved vehicle entry (expected at least 3 pipe-separated fields)";
        return false;
    }

    outEntry.name      = sanitizeSavedName(f[0]);
    outEntry.modelName = sanitizeSavedName(f[1]);
    if (!parseModelHash64Hex(f[2], outEntry.modelHash)) {
        errorOut = "Invalid 64-bit model key in saved vehicle entry";
        return false;
    }
    if (outEntry.modelName.empty()) {
        outEntry.modelName = formatModelHash64(outEntry.modelHash);
    }
    if (f.size() > 3u && !parseHexU32(f[3], outEntry.kit)) {
        errorOut = "Invalid kit hash in saved vehicle entry";
        return false;
    }
    if (f.size() > 4u && !parseHexU32(f[4], outEntry.preset)) {
        errorOut = "Invalid preset hash in saved vehicle entry";
        return false;
    }
    if (f.size() > 5u) {
        if (!parseFloatField(f[5], outEntry.dirt)) {
            errorOut = "Invalid dirt value in saved vehicle entry";
            return false;
        }
    } else {
        outEntry.dirt = -1.0f;
    }
    if (f.size() > 6u && !trimAscii(f[6]).empty()) {
        std::unordered_set<uint32_t> seenSlots;
        for (const std::string& kv : splitChar(f[6], ',')) {
            const std::string t = trimAscii(kv);
            if (t.empty()) continue;
            const std::size_t colon = t.find(':');
            if (colon == std::string::npos) {
                errorOut = "Malformed slot:item pair in saved vehicle entry";
                return false;
            }
            uint32_t slot = 0u, item = 0u;
            if (!parseHexU32(std::string_view(t).substr(0u, colon), slot) ||
                !parseHexU32(std::string_view(t).substr(colon + 1u), item) ||
                slot == 0u) {
                errorOut = "Invalid hex in slot:item pair";
                return false;
            }
            if (seenSlots.insert(slot).second) {
                if (outEntry.slots.size() >= kMaxSavedSlotsPerCar) {
                    errorOut = "Too many saved vehicle slots in entry";
                    return false;
                }
                outEntry.slots.push_back({slot, item});
            }
        }
    }
    if (f.size() > 7u && !trimAscii(f[7]).empty()) {
        std::unordered_set<uint32_t> seenParts;
        for (const std::string& h : splitChar(f[7], ',')) {
            const std::string t = trimAscii(h);
            if (t.empty()) continue;
            uint32_t part = 0u;
            if (!parseHexU32(t, part)) {
                errorOut = "Invalid hex in fitted parts list";
                return false;
            }
            if (part != 0u && seenParts.insert(part).second) {
                if (outEntry.parts.size() >= kMaxSavedPartsPerCar) {
                    errorOut = "Too many fitted parts in entry";
                    return false;
                }
                outEntry.parts.push_back(part);
            }
        }
    }
    if (f.size() > 8u) {
        outEntry.plateText = sanitizePlateText(f[8]);
    }
    return validateSavedVehicleEntry(outEntry, errorOut);
}

std::filesystem::path SavedVehicleStore::storeFilePath(const std::filesystem::path& pluginDir) {
    return pluginDir / L"KuroSavedVehicles" / L"vehicles_saved.ini";
}

bool SavedVehicleStore::encodeIni(int slotCount,
                                  const std::vector<SavedVehicleEntry>& entries,
                                  std::string& outIni) {
    const int clampedCount = std::clamp(slotCount, kStartSavedSlots, kMaxSavedSlots);
    std::string out(kStoreIniHeader);
    out += "count = " + std::to_string(clampedCount) + "\n";

    std::vector<const SavedVehicleEntry*> sorted;
    sorted.reserve(entries.size());
    for (const auto& e : entries) sorted.push_back(&e);
    std::sort(sorted.begin(), sorted.end(),
              [](const SavedVehicleEntry* a, const SavedVehicleEntry* b) { return a->slotIndex < b->slotIndex; });

    for (const SavedVehicleEntry* e : sorted) {
        if (e->slotIndex < 1 || e->slotIndex > kMaxSavedSlots) continue;
        out += "slot." + std::to_string(e->slotIndex) + " = " + encodeKeroseneSavedLine(*e) + "\n";
    }
    outIni = std::move(out);
    return true;
}

bool SavedVehicleStore::decodeIni(std::string_view iniText,
                                  int& outSlotCount,
                                  std::vector<SavedVehicleEntry>& outEntries,
                                  std::string& errorOut) {
    outSlotCount = kStartSavedSlots;
    outEntries.clear();
    errorOut.clear();

    if (iniText.size() >= 3u &&
        static_cast<unsigned char>(iniText[0]) == 0xEFu &&
        static_cast<unsigned char>(iniText[1]) == 0xBBu &&
        static_cast<unsigned char>(iniText[2]) == 0xBFu) {
        iniText.remove_prefix(3u);
    }

    int parsedCount = kStartSavedSlots;
    int maxSeenSlot = 0;
    std::unordered_set<int> seenSlotNums;
    std::unordered_set<std::string> seenNames;
    std::vector<SavedVehicleEntry> parsed;

    std::size_t pos = 0u;
    int lineNo = 0;
    while (pos <= iniText.size()) {
        ++lineNo;
        const std::size_t nl = iniText.find('\n', pos);
        const std::string_view rawLine = (nl == std::string_view::npos)
            ? iniText.substr(pos)
            : iniText.substr(pos, nl - pos);
        pos = (nl == std::string_view::npos) ? (iniText.size() + 1u) : (nl + 1u);

        const std::string line = trimAscii(rawLine);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;

        const std::size_t eq = line.find('=');
        if (eq == std::string::npos) {
            errorOut = "Line " + std::to_string(lineNo) + ": missing '=' in vehicles_saved.ini";
            return false;
        }
        const std::string key = toLowerAscii(trimAscii(std::string_view(line).substr(0u, eq)));
        const std::string val = trimAscii(std::string_view(line).substr(eq + 1u));

        if (key == "count") {
            errno = 0;
            char* end = nullptr;
            const long v = std::strtol(val.c_str(), &end, 10);
            if (errno != 0 || end == val.c_str() || !end || *end != '\0' || v < 1 || v > kMaxSavedSlots) {
                errorOut = "Line " + std::to_string(lineNo) + ": invalid count value";
                return false;
            }
            parsedCount = std::clamp(static_cast<int>(v), kStartSavedSlots, kMaxSavedSlots);
            continue;
        }

        if (key.rfind("slot.", 0u) == 0u) {
            const std::string numStr = key.substr(5u);
            errno = 0;
            char* end = nullptr;
            const long slotNum = std::strtol(numStr.c_str(), &end, 10);
            if (errno != 0 || end == numStr.c_str() || !end || *end != '\0' ||
                slotNum < 1 || slotNum > kMaxSavedSlots) {
                errorOut = "Line " + std::to_string(lineNo) + ": invalid slot number";
                return false;
            }
            if (val.empty()) continue;
            if (!seenSlotNums.insert(static_cast<int>(slotNum)).second) {
                errorOut = "Line " + std::to_string(lineNo) + ": duplicate slot." + std::to_string(slotNum);
                return false;
            }
            SavedVehicleEntry entry{};
            std::string lineErr;
            if (!decodeKeroseneSavedLine(val, entry, lineErr)) {
                errorOut = "Line " + std::to_string(lineNo) + ": " + lineErr;
                return false;
            }
            entry.slotIndex = static_cast<int>(slotNum);
            // If an imported Kerosene file has duplicate display names across two slots, disambiguate cleanly.
            std::string lowerName = toLowerAscii(entry.name);
            if (!seenNames.insert(lowerName).second) {
                std::string candidate = sanitizeSavedName(entry.name + " #" + std::to_string(slotNum));
                int suffix = 2;
                while (!seenNames.insert(toLowerAscii(candidate)).second) {
                    candidate = sanitizeSavedName(entry.name + " #" + std::to_string(slotNum) + "_" + std::to_string(suffix++));
                }
                entry.name = std::move(candidate);
            }
            maxSeenSlot = std::max(maxSeenSlot, entry.slotIndex);
            parsed.push_back(std::move(entry));
            continue;
        }

        errorOut = "Line " + std::to_string(lineNo) + ": unknown key '" + key + "' in vehicles_saved.ini";
        return false;
    }

    std::sort(parsed.begin(), parsed.end(),
              [](const SavedVehicleEntry& a, const SavedVehicleEntry& b) { return a.slotIndex < b.slotIndex; });
    outSlotCount = std::clamp(std::max(parsedCount, maxSeenSlot), kStartSavedSlots, kMaxSavedSlots);
    outEntries   = std::move(parsed);
    return true;
}

bool SavedVehicleStore::loadFromPluginDir(const std::filesystem::path& pluginDir, std::string& errorOut) {
    return loadFromFile(storeFilePath(pluginDir), errorOut);
}

bool SavedVehicleStore::loadFromFile(const std::filesystem::path& filePath, std::string& errorOut) {
    errorOut.clear();
    filePath_  = filePath;
    loaded_    = true;
    writable_  = true;
    slotCount_ = kStartSavedSlots;
    lastError_.clear();
    entries_.clear();

    const DWORD attrs = GetFileAttributesW(filePath_.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        const DWORD winErr = GetLastError();
        if (winErr == ERROR_FILE_NOT_FOUND || winErr == ERROR_PATH_NOT_FOUND) {
            return true;
        }
        loaded_    = false;
        writable_  = false;
        lastError_ = "Could not inspect vehicles_saved.ini (error " + std::to_string(winErr) + "); existing file preserved";
        errorOut   = lastError_;
        return false;
    }
    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) != 0u) {
        loaded_    = false;
        writable_  = false;
        lastError_ = "vehicles_saved.ini path is a directory; existing path preserved";
        errorOut   = lastError_;
        return false;
    }
    std::error_code ec;
    const auto sz = std::filesystem::file_size(filePath_, ec);
    if (ec || sz > kMaxStoreFileBytes) {
        writable_  = false;
        lastError_ = "Saved vehicle file is too large or unreadable; existing file preserved";
        errorOut   = lastError_;
        return false;
    }
    std::ifstream in(filePath_, std::ios::binary);
    if (!in) {
        writable_  = false;
        lastError_ = "Could not open vehicles_saved.ini; existing file preserved";
        errorOut   = lastError_;
        return false;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    int parsedCount = kStartSavedSlots;
    std::vector<SavedVehicleEntry> parsed;
    std::string parseErr;
    if (!decodeIni(text, parsedCount, parsed, parseErr)) {
        writable_  = false;
        lastError_ = "Unreadable vehicles_saved.ini (" + parseErr + "); existing file preserved";
        errorOut   = lastError_;
        return false;
    }
    slotCount_ = parsedCount;
    entries_   = std::move(parsed);
    return true;
}

const SavedVehicleEntry* SavedVehicleStore::findByNameInsensitive(std::string_view name) const noexcept {
    const std::string needle = toLowerAscii(sanitizeSavedName(name));
    if (needle.empty()) return nullptr;
    for (const auto& e : entries_) {
        if (toLowerAscii(e.name) == needle) return &e;
    }
    return nullptr;
}

std::string SavedVehicleStore::generateUniqueAutoName(std::string_view baseLabel) const {
    const std::string base = sanitizeSavedName(baseLabel);
    const std::string root = base.empty() ? std::string("Saved Car") : base;
    if (!findByNameInsensitive(root)) return root;
    for (int i = 2; i <= 999; ++i) {
        const std::string cand = sanitizeSavedName(root + " " + std::to_string(i));
        if (!findByNameInsensitive(cand)) return cand;
    }
    return sanitizeSavedName(root + " X");
}

bool SavedVehicleStore::commitAtomic(int candidateCount,
                                     const std::vector<SavedVehicleEntry>& candidateEntries,
                                     std::string& errorOut) {
    errorOut.clear();
    if (!writable_) {
        errorOut = lastError_.empty() ? "Saved vehicle store is read-only" : lastError_;
        return false;
    }
    if (filePath_.empty()) {
        errorOut = "Saved vehicle store path is unset";
        return false;
    }
    std::string payload;
    if (!encodeIni(candidateCount, candidateEntries, payload)) {
        errorOut = "Could not encode vehicles_saved.ini";
        return false;
    }
    int verifyCount = kStartSavedSlots;
    std::vector<SavedVehicleEntry> verifyEntries;
    if (!decodeIni(payload, verifyCount, verifyEntries, errorOut)) {
        errorOut = "Self-check failed for vehicles_saved.ini: " + errorOut;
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

    const std::filesystem::path tmpPath = filePath_.wstring() + L".tmp";
    if (!writeFileAndFlush(tmpPath, payload, errorOut)) {
        return false;
    }
    if (!MoveFileExW(tmpPath.c_str(), filePath_.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::filesystem::remove(tmpPath, ec);
        errorOut = "Could not atomically replace vehicles_saved.ini";
        return false;
    }
    slotCount_ = verifyCount;
    entries_   = std::move(verifyEntries);
    return true;
}

bool SavedVehicleStore::put(SavedVehicleEntry entry, bool overwrite, std::string& errorOut) {
    errorOut.clear();
    if (!writable_) {
        errorOut = lastError_.empty() ? "Saved vehicle store is unreadable" : lastError_;
        return false;
    }
    entry.name = sanitizeSavedName(entry.name);
    if (!validateSavedVehicleEntry(entry, errorOut)) return false;

    const std::string needle = toLowerAscii(entry.name);
    auto candidate = entries_;
    int existingIdx = -1;
    for (std::size_t i = 0u; i < candidate.size(); ++i) {
        if (toLowerAscii(candidate[i].name) == needle) {
            existingIdx = static_cast<int>(i);
            break;
        }
    }

    if (existingIdx >= 0) {
        if (!overwrite) {
            errorOut = "A saved vehicle with that name already exists";
            return false;
        }
        entry.slotIndex = candidate[static_cast<std::size_t>(existingIdx)].slotIndex;
        candidate[static_cast<std::size_t>(existingIdx)] = std::move(entry);
    } else {
        const int freeSlot = firstFreeSlot(slotCount_, candidate);
        if (freeSlot <= 0) {
            errorOut = "All " + std::to_string(slotCount_) + " slots are full (use Add More Slots or delete one)";
            return false;
        }
        entry.slotIndex = freeSlot;
        candidate.push_back(std::move(entry));
    }

    return commitAtomic(slotCount_, candidate, errorOut);
}

bool SavedVehicleStore::rename(std::string_view oldName, std::string_view newName, std::string& errorOut) {
    errorOut.clear();
    if (!writable_) {
        errorOut = lastError_.empty() ? "Saved vehicle store is unreadable" : lastError_;
        return false;
    }
    const std::string cleanNew = sanitizeSavedName(newName);
    if (cleanNew.empty()) {
        errorOut = "New vehicle name cannot be empty";
        return false;
    }
    const std::string oldLower = toLowerAscii(sanitizeSavedName(oldName));
    const std::string newLower = toLowerAscii(cleanNew);

    auto candidate = entries_;
    int foundIdx = -1;
    for (std::size_t i = 0u; i < candidate.size(); ++i) {
        const std::string eLower = toLowerAscii(candidate[i].name);
        if (eLower == oldLower) foundIdx = static_cast<int>(i);
        else if (eLower == newLower) {
            errorOut = "A saved vehicle with that name already exists";
            return false;
        }
    }
    if (foundIdx < 0) {
        errorOut = "Saved vehicle no longer exists";
        return false;
    }
    candidate[static_cast<std::size_t>(foundIdx)].name = cleanNew;
    return commitAtomic(slotCount_, candidate, errorOut);
}

bool SavedVehicleStore::remove(std::string_view name, std::string& errorOut) {
    errorOut.clear();
    if (!writable_) {
        errorOut = lastError_.empty() ? "Saved vehicle store is unreadable" : lastError_;
        return false;
    }
    const std::string needle = toLowerAscii(sanitizeSavedName(name));
    auto candidate = entries_;
    const auto prevSize = candidate.size();
    candidate.erase(
        std::remove_if(candidate.begin(), candidate.end(),
                       [&](const SavedVehicleEntry& e) { return toLowerAscii(e.name) == needle; }),
        candidate.end());
    if (candidate.size() == prevSize) {
        errorOut = "Saved vehicle no longer exists";
        return false;
    }
    return commitAtomic(slotCount_, candidate, errorOut);
}

bool SavedVehicleStore::addMoreSlots(int& newCountOut, std::string& errorOut) {
    errorOut.clear();
    newCountOut = slotCount_;
    if (!writable_) {
        errorOut = lastError_.empty() ? "Saved vehicle store is unreadable" : lastError_;
        return false;
    }
    if (slotCount_ >= kMaxSavedSlots) {
        errorOut = "Maximum saved vehicle slots reached (200)";
        return false;
    }
    const int targetCount = std::min(kMaxSavedSlots, slotCount_ + kSlotStep);
    if (!commitAtomic(targetCount, entries_, errorOut)) return false;
    newCountOut = slotCount_;
    return true;
}

}  // namespace kuro::saved_veh
