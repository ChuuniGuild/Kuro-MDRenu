#include "target_image.h"

#include <windows.h>

#include <array>
#include <cstdio>
#include <cstring>

namespace mm {

namespace {

bool readBytesGuarded(uintptr_t addr, uint8_t* dst, std::size_t len) noexcept {
    if (addr == 0u || !dst || len == 0u) return false;
    __try {
        std::memcpy(dst, reinterpret_cast<const void*>(addr), len);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool isReadableProtection(DWORD protect) noexcept {
    if ((protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0u) return false;
    const DWORD base = protect & 0xFFu;
    return base == PAGE_READONLY || base == PAGE_READWRITE ||
           base == PAGE_WRITECOPY || base == PAGE_EXECUTE_READ ||
           base == PAGE_EXECUTE_READWRITE || base == PAGE_EXECUTE_WRITECOPY;
}

template <std::size_t N>
bool verifyAnchor(uintptr_t imageBase, uint32_t rva, const std::array<uint8_t, N>& expected) noexcept {
    std::array<uint8_t, N> actual{};
    if (!readBytesGuarded(imageBase + static_cast<uintptr_t>(rva), actual.data(), N)) {
        return false;
    }
    return std::memcmp(actual.data(), expected.data(), N) == 0;
}

}  // namespace

PeIdentity parsePe32PlusHeader(std::span<const uint8_t> headerBytes) noexcept {
    PeIdentity id{};
    if (headerBytes.size() < 0x100u) return id;
    if (headerBytes[0] != 'M' || headerBytes[1] != 'Z') return id;

    uint32_t peOff = 0u;
    std::memcpy(&peOff, headerBytes.data() + 0x3Cu, sizeof(peOff));
    if (peOff < 0x40u || peOff > headerBytes.size() - 0x80u) return id;
    if (headerBytes[peOff + 0u] != 'P' || headerBytes[peOff + 1u] != 'E' ||
        headerBytes[peOff + 2u] != 0u  || headerBytes[peOff + 3u] != 0u) {
        return id;
    }

    uint16_t machine = 0u;
    uint32_t stamp   = 0u;
    uint16_t optSize = 0u;
    std::memcpy(&machine, headerBytes.data() + peOff + 4u, sizeof(machine));
    std::memcpy(&stamp,   headerBytes.data() + peOff + 8u, sizeof(stamp));
    std::memcpy(&optSize, headerBytes.data() + peOff + 20u, sizeof(optSize));

    const std::size_t optOff = static_cast<std::size_t>(peOff) + 24u;
    if (optSize < 64u || optOff + 60u > headerBytes.size()) return id;

    uint16_t magic = 0u;
    std::memcpy(&magic, headerBytes.data() + optOff, sizeof(magic));
    if (machine != 0x8664u || magic != 0x020Bu) return id;

    uint32_t sizeOfImage = 0u;
    std::memcpy(&sizeOfImage, headerBytes.data() + optOff + 56u, sizeof(sizeOfImage));

    id.valid       = true;
    id.machine     = machine;
    id.coffStamp   = stamp;
    id.sizeOfImage = sizeOfImage;
    return id;
}

bool matchesExpectedPeIdentity(const PeIdentity& id) noexcept {
    return id.valid &&
           id.machine == 0x8664u &&
           id.coffStamp == kExpectedCoffStamp &&
           id.sizeOfImage == kExpectedPeImageSize;
}

TargetImageMatch evaluateSplitTargetIdentity(const PeIdentity& id,
                                             uintptr_t imageBase,
                                             uint32_t coreVerified,
                                             uint32_t cameraVerified) noexcept {
    TargetImageMatch out{};
    out.anchorsVerified       = coreVerified;
    out.cameraAnchorsVerified = cameraVerified;

    if (!matchesExpectedPeIdentity(id) || imageBase == 0u) {
        out.detail       = "PE identity mismatch; failing closed";
        out.cameraDetail = "PE identity mismatch; CameraFix disabled";
        return out;
    }

    if (coreVerified < out.anchorsTotal) {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "found 1.0.2.1 PE header but core anchor verification failed (%u/%u); failing closed",
                      coreVerified, out.anchorsTotal);
        out.detail       = buf;
        out.cameraDetail = "core anchors mismatched; CameraFix disabled";
        return out;
    }

    out.matched     = true;
    out.coreMatched = true;
    out.imageBase   = imageBase;
    out.sizeOfImage = id.sizeOfImage;
    out.coffStamp   = id.coffStamp;

    if (cameraVerified == out.cameraAnchorsTotal) {
        out.cameraDetourMatched = true;
        out.detail              = "matched Americas 1.0.2.1 PE32+ and all 13 anchors (8 core + 5 camera)";
        out.cameraDetail        = "all 5 CameraFix detour anchors verified";
    } else {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "CameraFix detour tier mismatch (%u/%u); CameraFix disabled while core features remain active",
                      cameraVerified, out.cameraAnchorsTotal);
        out.detail       = "matched Americas 1.0.2.1 PE32+ and 8/8 core anchors (CameraFix tier mismatched)";
        out.cameraDetail = buf;
    }
    return out;
}

TargetImageMatch locateAmericasImage() noexcept {
    TargetImageMatch out{};

    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    uintptr_t addr = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    const uintptr_t maxAddr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);

    std::array<uint8_t, 0x1000> pageBuf{};
    bool sawMatchingPeHeader = false;
    TargetImageMatch bestFailed{};

    while (addr < maxAddr) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) != sizeof(mbi)) {
            break;
        }

        const uintptr_t regionBase = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const uintptr_t regionEnd  = regionBase + mbi.RegionSize;
        if (regionEnd <= addr) break;

        if (mbi.State == MEM_COMMIT &&
            mbi.BaseAddress == mbi.AllocationBase &&
            isReadableProtection(mbi.Protect) &&
            mbi.RegionSize >= 0x1000u) {
            if (readBytesGuarded(regionBase, pageBuf.data(), pageBuf.size())) {
                const PeIdentity id = parsePe32PlusHeader(pageBuf);
                if (matchesExpectedPeIdentity(id)) {
                    sawMatchingPeHeader = true;
                    uint32_t coreOk = 0u;
                    if (verifyAnchor(regionBase, kRvaTempResolver,      kBytesTempResolver))     ++coreOk;
                    if (verifyAnchor(regionBase, kRvaGetValueImpl,      kBytesGetValueImpl))     ++coreOk;
                    if (verifyAnchor(regionBase, kRvaSetValueImpl,      kBytesSetValueImpl))     ++coreOk;
                    if (verifyAnchor(regionBase, kRvaActivePedRecord,   kBytesActivePedRecord))  ++coreOk;
                    if (verifyAnchor(regionBase, kRvaFindRecByPed,      kBytesFindRecByPed))     ++coreOk;
                    if (verifyAnchor(regionBase, kRvaFindRecByPedPool,  kBytesFindRecByPedPool)) ++coreOk;
                    if (verifyAnchor(regionBase, kRvaMissionFlagSetter, kBytesMissionSetter))    ++coreOk;
                    if (verifyAnchor(regionBase, kRvaCutscenePredicate, kBytesCutscenePred))     ++coreOk;

                    uint32_t camOk = 0u;
                    if (verifyAnchor(regionBase, kRvaVehicleCamSetter,  kBytesVehicleSetter)) ++camOk;
                    if (verifyAnchor(regionBase, kRvaCamMgrGetter,      kBytesCamMgrGetter))  ++camOk;
                    if (verifyAnchor(regionBase, kRvaHeadshotRegister,  kBytesHeadshotReg))   ++camOk;
                    if (verifyAnchor(regionBase, kRvaVehicleNativeHash, kBytesVehNativeHash)) ++camOk;
                    if (verifyAnchor(regionBase, kRvaTimeScaleImpl,     kBytesTimeScaleImpl)) ++camOk;

                    const TargetImageMatch candidate =
                        evaluateSplitTargetIdentity(id, regionBase, coreOk, camOk);
                    if (candidate.coreMatched) {
                        return candidate;
                    }
                    bestFailed = candidate;
                }
            }
        }

        addr = regionEnd;
    }

    if (sawMatchingPeHeader) {
        return bestFailed;
    }
    out.detail       = "no mapped Americas 1.0.2.1 PE image found (offline/unknown host; failing closed)";
    out.cameraDetail = "no mapped Americas 1.0.2.1 PE image found; CameraFix disabled";
    return out;
}

}  // namespace mm
