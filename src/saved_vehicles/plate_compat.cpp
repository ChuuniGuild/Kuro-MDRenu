#include "plate_compat.h"

// Ported/adapted from VISE v0.6.2 (plugins/vise-menu/src/scarlett_runtime.cpp),
// Copyright (c) 2026 letilav0, under the MIT License (see LICENSE-VISE.txt).

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <limits>

namespace kuro::saved_veh {
namespace {

bool isRangeWithProtect(uintptr_t at, std::size_t size, DWORD protectMask) noexcept {
    if (at < 0x10000u || size == 0u || at > (std::numeric_limits<uintptr_t>::max)() - size) {
        return false;
    }
    const uintptr_t end = at + size;
    uintptr_t cur = at;
    for (int hops = 0; cur < end && hops < 8; ++hops) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(cur), &mbi, sizeof(mbi))) return false;
        if (mbi.State != MEM_COMMIT) return false;
        if ((mbi.Protect & PAGE_GUARD) != 0u || (mbi.Protect & protectMask) == 0u) return false;
        const uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        if (mbi.RegionSize == 0u || base > (std::numeric_limits<uintptr_t>::max)() - mbi.RegionSize) {
            return false;
        }
        const uintptr_t regionEnd = base + mbi.RegionSize;
        if (regionEnd <= cur) return false;
        cur = regionEnd;
    }
    return cur >= end;
}

bool isReadable(uintptr_t at, std::size_t size) noexcept {
    return isRangeWithProtect(at, size, 0xEEu);
}

bool isWritable(uintptr_t at, std::size_t size) noexcept {
    return isRangeWithProtect(at, size, 0xCCu);
}

bool isExecutable(uintptr_t at) noexcept {
    return isRangeWithProtect(at, 1u, 0xF0u);
}

template <class T>
bool readPod(uintptr_t at, T& out) noexcept {
    if (!isReadable(at, sizeof(T))) return false;
    std::memcpy(&out, reinterpret_cast<const void*>(at), sizeof(T));
    return true;
}

bool readPlateTextSeh(uintptr_t resolveVehVa,
                      uintptr_t getC16Va,
                      uintptr_t getPlateDataVa,
                      uintptr_t getPlateTextVa,
                      EntityHandle16 vehCopy,
                      char outBuf[9]) noexcept {
    std::memset(outBuf, 0, 9u);
    alignas(16) EntityHandle16 alignedVeh = vehCopy;
    __try {
        const auto resolveVeh = reinterpret_cast<uintptr_t (*)(const EntityHandle16*)>(resolveVehVa);
        const auto getC16 = reinterpret_cast<uintptr_t (*)(uint32_t)>(getC16Va);
        const auto getPlateData = reinterpret_cast<uintptr_t (*)(void*)>(getPlateDataVa);
        const auto getPlateText = reinterpret_cast<const char* (*)(void*)>(getPlateTextVa);

        const uintptr_t vehPtr = resolveVeh(&alignedVeh);
        uint32_t ecsHandle = 0u;
        if (vehPtr == 0u || !readPod(vehPtr + 0x9Cu, ecsHandle) || ecsHandle == 0u) {
            return false;
        }
        const uintptr_t c16 = getC16(ecsHandle);
        uintptr_t taggedOwner = 0u;
        if (c16 == 0u || !readPod(c16 + 0x08u, taggedOwner) || taggedOwner == 0u) {
            return false;
        }
        const uintptr_t plateData = getPlateData(reinterpret_cast<void*>(taggedOwner));
        if (plateData == 0u || !isReadable(plateData, 0x90u)) {
            return false;
        }
        const char* decoded = getPlateText(reinterpret_cast<void*>(plateData));
        if (!decoded || !isReadable(reinterpret_cast<uintptr_t>(decoded), kMaxPlateTextLen)) {
            return false;
        }
        for (std::size_t i = 0u; i < kMaxPlateTextLen; ++i) {
            const char c = decoded[i];
            if (c == '\0') break;
            outBuf[i] = c;
        }
        outBuf[kMaxPlateTextLen] = '\0';
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        std::memset(outBuf, 0, 9u);
        return false;
    }
}

bool writePlateTextSeh(uintptr_t resolveVehVa,
                       uintptr_t getC16Va,
                       uintptr_t getPlateDataVa,
                       uintptr_t setPlateTextVa,
                       uintptr_t applyShaderVa,
                       uintptr_t getPlateTextVa,
                       uintptr_t getModCompVa,
                       EntityHandle16 vehCopy,
                       const char* sanitizedText,
                       char outDecoded[9]) noexcept {
    std::memset(outDecoded, 0, 9u);
    alignas(16) EntityHandle16 alignedVeh = vehCopy;
    __try {
        const auto resolveVeh = reinterpret_cast<uintptr_t (*)(const EntityHandle16*)>(resolveVehVa);
        const auto getC16 = reinterpret_cast<uintptr_t (*)(uint32_t)>(getC16Va);
        const auto getPlateData = reinterpret_cast<uintptr_t (*)(void*)>(getPlateDataVa);
        const auto setPlateText = reinterpret_cast<int (*)(void*, const char*, int, int)>(setPlateTextVa);
        const auto applyShader = reinterpret_cast<void (*)(void*, void*)>(applyShaderVa);
        const auto getPlateText = reinterpret_cast<const char* (*)(void*)>(getPlateTextVa);

        const uintptr_t vehPtr = resolveVeh(&alignedVeh);
        uint32_t ecsHandle = 0u;
        if (vehPtr == 0u || !readPod(vehPtr + 0x9Cu, ecsHandle) || ecsHandle == 0u) {
            return false;
        }
        const uintptr_t c16 = getC16(ecsHandle);
        uintptr_t taggedOwner = 0u;
        if (c16 == 0u || !readPod(c16 + 0x08u, taggedOwner) || taggedOwner == 0u) {
            return false;
        }
        const uintptr_t plateData = getPlateData(reinterpret_cast<void*>(taggedOwner));
        if (plateData == 0u || !isReadable(plateData, 0x90u)) {
            return false;
        }

        (void)setPlateText(reinterpret_cast<void*>(plateData), sanitizedText, 0,
                           static_cast<int>(kMaxPlateTextLen));
        applyShader(reinterpret_cast<void*>(taggedOwner), reinterpret_cast<void*>(plateData));

        const char* decoded = getPlateText(reinterpret_cast<void*>(plateData));
        if (decoded && isReadable(reinterpret_cast<uintptr_t>(decoded), kMaxPlateTextLen)) {
            std::memcpy(outDecoded, decoded, kMaxPlateTextLen);
            outDecoded[kMaxPlateTextLen] = '\0';
            if (getModCompVa != 0u && isExecutable(getModCompVa)) {
                const auto getModComp = reinterpret_cast<uintptr_t (*)(uint32_t)>(getModCompVa);
                const uintptr_t modComp = getModComp(ecsHandle);
                if (modComp != 0u && isWritable(modComp + 0x508u, kMaxPlateTextLen + 1u)) {
                    std::memcpy(reinterpret_cast<void*>(modComp + 0x508u), decoded, kMaxPlateTextLen);
                    uint8_t dirtyFlags = 0u;
                    if (readPod(modComp + 0x510u, dirtyFlags)) {
                        const uint8_t updated = static_cast<uint8_t>(dirtyFlags | 1u);
                        std::memcpy(reinterpret_cast<void*>(modComp + 0x510u), &updated, sizeof(updated));
                    }
                }
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        std::memset(outDecoded, 0, 9u);
        return false;
    }
}

}  // namespace

std::string sanitizePlateText(std::string_view raw) {
    std::string filtered;
    filtered.reserve(std::min(raw.size(), kMaxPlateTextLen));
    for (unsigned char ch : raw) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<unsigned char>(ch - ('a' - 'A'));
        }
        const bool isAlpha = (ch >= 'A' && ch <= 'Z');
        const bool isDigit = (ch >= '0' && ch <= '9');
        const bool isSpace = (ch == ' ');
        if (!isAlpha && !isDigit && !isSpace) continue;
        if (isSpace && filtered.empty()) continue;
        filtered.push_back(static_cast<char>(ch));
        if (filtered.size() >= kMaxPlateTextLen) break;
    }
    while (!filtered.empty() && filtered.back() == ' ') {
        filtered.pop_back();
    }
    return filtered;
}

bool plateCompatAvailable(const mm::TargetImageMatch& target) noexcept {
    if (!target.vehicleDiagMatched || !target.plateCompatMatched || target.imageBase == 0u) {
        return false;
    }
    const uintptr_t resolveVehVa   = target.vehicleDiagVa(mm::kRvaVehHandleToEntity);
    const uintptr_t getC16Va       = target.plateCompatVa(mm::kRvaVehEcsToVisualC16);
    const uintptr_t getPlateDataVa = target.plateCompatVa(mm::kRvaPlateDataFromOwner);
    const uintptr_t setPlateTextVa = target.plateCompatVa(mm::kRvaPlateSetText);
    const uintptr_t getPlateTextVa = target.plateCompatVa(mm::kRvaPlateGetDecodedText);
    const uintptr_t applyShaderVa  = target.plateCompatVa(mm::kRvaPlateApplyShader);
    return isExecutable(resolveVehVa) &&
           isExecutable(getC16Va) &&
           isExecutable(getPlateDataVa) &&
           isExecutable(setPlateTextVa) &&
           isExecutable(getPlateTextVa) &&
           isExecutable(applyShaderVa);
}

bool readVehiclePlateText(const mm::TargetImageMatch& target,
                          const EntityHandle16& vehicle,
                          std::string& outText) noexcept {
    outText.clear();
    if (!vehicle.valid() || !plateCompatAvailable(target)) {
        return false;
    }
    char rawBuf[9]{};
    if (!readPlateTextSeh(target.vehicleDiagVa(mm::kRvaVehHandleToEntity),
                          target.plateCompatVa(mm::kRvaVehEcsToVisualC16),
                          target.plateCompatVa(mm::kRvaPlateDataFromOwner),
                          target.plateCompatVa(mm::kRvaPlateGetDecodedText),
                          vehicle,
                          rawBuf)) {
        return false;
    }
    try {
        outText = sanitizePlateText(rawBuf);
    } catch (...) {
        outText.clear();
        return false;
    }
    return !outText.empty();
}

bool writeVehiclePlateText(const mm::TargetImageMatch& target,
                           const EntityHandle16& vehicle,
                           std::string_view rawText,
                           std::string* outApplied) noexcept {
    if (outApplied) outApplied->clear();
    std::string sanitized;
    try {
        sanitized = sanitizePlateText(rawText);
    } catch (...) {
        return false;
    }
    if (sanitized.empty() || !vehicle.valid() || !plateCompatAvailable(target)) {
        return false;
    }
    char decodedBuf[9]{};
    const uintptr_t modCompVa = target.vehicleRegMatched ? target.vehicleRegVa(mm::kRvaVehIdToInvComp) : 0u;
    if (!writePlateTextSeh(target.vehicleDiagVa(mm::kRvaVehHandleToEntity),
                           target.plateCompatVa(mm::kRvaVehEcsToVisualC16),
                           target.plateCompatVa(mm::kRvaPlateDataFromOwner),
                           target.plateCompatVa(mm::kRvaPlateSetText),
                           target.plateCompatVa(mm::kRvaPlateApplyShader),
                           target.plateCompatVa(mm::kRvaPlateGetDecodedText),
                           modCompVa,
                           vehicle,
                           sanitized.c_str(),
                           decodedBuf)) {
        return false;
    }
    if (outApplied) {
        try {
            std::string trimmed = sanitizePlateText(decodedBuf);
            *outApplied = trimmed.empty() ? sanitized : std::move(trimmed);
        } catch (...) {
            outApplied->clear();
        }
    }
    return true;
}

}  // namespace kuro::saved_veh
