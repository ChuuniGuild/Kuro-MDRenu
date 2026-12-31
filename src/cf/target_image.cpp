#include "target_image.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>

#include "types.h"

namespace cf {

namespace {

constexpr std::size_t kHeaderScanBytes               = 4096u;
constexpr uint32_t    kMaxExpandedPeImageSize        = 0x20000000u;
constexpr std::size_t kHustler2KeptMinBytes          = 52u;
constexpr std::size_t kHustler2KeptSizeOfImageOffset = 48u;

bool isReadableProtect(DWORD protect) noexcept {
    if ((protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0u) return false;
    switch (protect & 0xFFu) {
    case PAGE_READONLY:
    case PAGE_READWRITE:
    case PAGE_WRITECOPY:
    case PAGE_EXECUTE_READ:
    case PAGE_EXECUTE_READWRITE:
    case PAGE_EXECUTE_WRITECOPY:
        return true;
    default:
        return false;
    }
}

bool isExecutableProtect(DWORD protect) noexcept {
    if ((protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0u) return false;
    switch (protect & 0xFFu) {
    case PAGE_EXECUTE:
    case PAGE_EXECUTE_READ:
    case PAGE_EXECUTE_READWRITE:
    case PAGE_EXECUTE_WRITECOPY:
        return true;
    default:
        return false;
    }
}

bool tryCopyHeaderGuarded(const void* base, std::size_t len, uint8_t* out) noexcept {
    if (!base || !out || len < 64u) return false;
    __try {
        const auto* p = static_cast<const uint8_t*>(base);
        if (p[0] != 'M' || p[1] != 'Z') return false;
        std::memcpy(out, p, len);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool tryMemcmpGuarded(const void* addr, const uint8_t* expected, std::size_t len) noexcept {
    if (!addr || !expected || len == 0u) return false;
    __try {
        return std::memcmp(addr, expected, len) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uint16_t readU16(const uint8_t* p) noexcept {
    uint16_t v = 0u;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

uint32_t readU32(const uint8_t* p) noexcept {
    uint32_t v = 0u;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

bool tryReadHustler2OriginalImageSizeLocal(uintptr_t imageBase,
                                           std::span<const uint8_t> headerBytes,
                                           uint32_t mappedImageSize,
                                           uint32_t& outOriginalSize) noexcept {
    outOriginalSize = 0u;
    if (imageBase == 0u || headerBytes.size() < sizeof(IMAGE_DOS_HEADER)) return false;

    IMAGE_DOS_HEADER dos{};
    std::memcpy(&dos, headerBytes.data(), sizeof(dos));
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0) return false;

    const std::size_t ntOff = static_cast<std::size_t>(dos.e_lfanew);
    if (ntOff > headerBytes.size() || headerBytes.size() - ntOff < sizeof(IMAGE_NT_HEADERS64)) return false;

    IMAGE_NT_HEADERS64 nt{};
    std::memcpy(&nt, headerBytes.data() + ntOff, sizeof(nt));
    if (nt.Signature != IMAGE_NT_SIGNATURE ||
        nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        return false;
    }

    const std::size_t secTableOff =
        ntOff + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) +
        static_cast<std::size_t>(nt.FileHeader.SizeOfOptionalHeader);
    if (secTableOff > headerBytes.size()) return false;

    const std::size_t maxSections = (headerBytes.size() - secTableOff) / sizeof(IMAGE_SECTION_HEADER);
    const std::size_t secCount = std::min<std::size_t>(nt.FileHeader.NumberOfSections, maxSections);
    for (std::size_t i = 0u; i < secCount; ++i) {
        IMAGE_SECTION_HEADER sec{};
        std::memcpy(&sec, headerBytes.data() + secTableOff + i * sizeof(IMAGE_SECTION_HEADER), sizeof(sec));
        if (std::memcmp(sec.Name, ".pcdata\0", 8u) != 0) continue;
        if (sec.VirtualAddress == 0u || sec.VirtualAddress >= mappedImageSize ||
            mappedImageSize - sec.VirtualAddress < kHustler2KeptMinBytes) {
            return false;
        }
        if (imageBase > std::numeric_limits<uintptr_t>::max() - sec.VirtualAddress) return false;
        const uintptr_t keptAddr = imageBase + static_cast<uintptr_t>(sec.VirtualAddress);
        if (kHustler2KeptMinBytes > std::numeric_limits<uintptr_t>::max() - keptAddr) return false;

        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(keptAddr), &mbi, sizeof(mbi)) != sizeof(mbi) ||
            mbi.State != MEM_COMMIT || !isReadableProtect(mbi.Protect)) {
            return false;
        }
        const uintptr_t regBase = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        if (keptAddr < regBase || keptAddr - regBase > mbi.RegionSize ||
            mbi.RegionSize - (keptAddr - regBase) < kHustler2KeptMinBytes) {
            return false;
        }

        std::array<uint8_t, kHustler2KeptMinBytes> kept{};
        __try {
            std::memcpy(kept.data(), reinterpret_cast<const void*>(keptAddr), kept.size());
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
        if (std::memcmp(kept.data(), "HUSTLER2", 8u) != 0) return false;
        uint32_t origSize = 0u;
        std::memcpy(&origSize, kept.data() + kHustler2KeptSizeOfImageOffset, sizeof(origSize));
        if (origSize == 0u) return false;
        outOriginalSize = origSize;
        return true;
    }
    return false;
}

}  // namespace

PeIdentity parsePe32PlusHeader(std::span<const uint8_t> headerBytes) noexcept {
    PeIdentity out{};
    if (headerBytes.size() < 0x40u) return out;
    if (headerBytes[0] != 'M' || headerBytes[1] != 'Z') return out;

    const uint32_t peOff = readU32(headerBytes.data() + 0x3Cu);
    if (peOff < 0x40u || peOff > headerBytes.size() - 0x108u) return out;

    const uint8_t* pe = headerBytes.data() + peOff;
    if (pe[0] != 'P' || pe[1] != 'E' || pe[2] != 0u || pe[3] != 0u) return out;

    const uint16_t machine = readU16(pe + 4u);
    if (machine != 0x8664u) return out;  // AMD64 only

    const uint32_t stamp   = readU32(pe + 8u);
    const uint16_t optSize = readU16(pe + 20u);
    if (optSize < 0x70u || peOff + 24u + optSize > headerBytes.size()) return out;

    const uint8_t* opt = pe + 24u;
    const uint16_t optMagic = readU16(opt);
    if (optMagic != 0x020Bu) return out;  // PE32+ only

    out.valid         = true;
    out.coffTimeStamp = stamp;
    out.sizeOfImage   = readU32(opt + 56u);
    return out;
}

bool matchesExpectedPeIdentity(const PeIdentity& id, bool allowExpandedMappedImage) noexcept {
    if (!id.valid || id.coffTimeStamp != kExpectedCoffStamp) return false;
    if (id.sizeOfImage == kExpectedPeImageSize) return true;
    return allowExpandedMappedImage &&
           id.sizeOfImage > kExpectedPeImageSize &&
           id.sizeOfImage <= kMaxExpandedPeImageSize;
}

bool verifyMappedAnchor(uintptr_t imageBase,
                        uint32_t imageSize,
                        uint32_t rva,
                        std::span<const uint8_t> expected) noexcept {
    if (imageBase == 0u || expected.empty()) return false;
    if (rva >= imageSize || expected.size() > static_cast<std::size_t>(imageSize - rva)) {
        return false;
    }
    if (imageBase > std::numeric_limits<uintptr_t>::max() - rva) return false;

    const auto addr = reinterpret_cast<LPCVOID>(imageBase + static_cast<uintptr_t>(rva));
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(addr, &mbi, sizeof(mbi)) != sizeof(mbi)) return false;
    if (mbi.State != MEM_COMMIT || !isExecutableProtect(mbi.Protect)) return false;

    return tryMemcmpGuarded(addr, expected.data(), expected.size());
}

TargetImageMatch locateAmericasImage() noexcept {
    TargetImageMatch result{};
    std::array<uint8_t, kHeaderScanBytes> hdr{};

    uintptr_t addr = 0u;
    MEMORY_BASIC_INFORMATION mbi{};
    bool sawPeCandidate = false;
    std::string lastMismatch;

    while (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == sizeof(mbi)) {
        const uintptr_t regBase = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const std::size_t regSize = static_cast<std::size_t>(mbi.RegionSize);
        if (regSize == 0u) break;

        if (mbi.State == MEM_COMMIT && regSize >= kHeaderScanBytes && isReadableProtect(mbi.Protect)) {
            const std::size_t copyLen = std::min<std::size_t>(regSize, kHeaderScanBytes);
            if (tryCopyHeaderGuarded(mbi.BaseAddress, copyLen, hdr.data())) {
                const PeIdentity id = parsePe32PlusHeader({hdr.data(), copyLen});
                bool allowExpanded = false;
                if (id.valid && id.coffTimeStamp == kExpectedCoffStamp &&
                    id.sizeOfImage > kExpectedPeImageSize &&
                    id.sizeOfImage <= kMaxExpandedPeImageSize) {
                    uint32_t origSize = 0u;
                    if (tryReadHustler2OriginalImageSizeLocal(regBase, {hdr.data(), copyLen}, id.sizeOfImage, origSize) &&
                        origSize == kExpectedPeImageSize) {
                        allowExpanded = true;
                    }
                }
                if (matchesExpectedPeIdentity(id, allowExpanded)) {
                    sawPeCandidate = true;
                    const bool okVehSetter  = verifyMappedAnchor(regBase, id.sizeOfImage, kRvaVehicleCamSetter, kBytesVehicleSetter);
                    const bool okCamGetter  = verifyMappedAnchor(regBase, id.sizeOfImage, kRvaCamMgrGetter, kBytesCamMgrGetter);
                    const bool okMission    = verifyMappedAnchor(regBase, id.sizeOfImage, kRvaMissionFlagSetter, kBytesMissionSetter);
                    const bool okCutscene   = verifyMappedAnchor(regBase, id.sizeOfImage, kRvaCutscenePredicate, kBytesCutscenePred);
                    const bool okHeadshot   = verifyMappedAnchor(regBase, id.sizeOfImage, kRvaHeadshotRegister, kBytesHeadshotReg);
                    const bool okVehHash    = verifyMappedAnchor(regBase, id.sizeOfImage, kRvaVehicleNativeHash, kBytesVehNativeHash);
                    const bool okTimeScale  = verifyMappedAnchor(regBase, id.sizeOfImage, kRvaTimeScaleImpl, kBytesTimeScaleImpl);
                    const bool okCtxUpdate  = verifyMappedAnchor(regBase, id.sizeOfImage, kRvaCamContextUpdate, kBytesCamContextUpdate);

                    if (okVehSetter && okCamGetter && okMission && okCutscene &&
                        okHeadshot && okVehHash && okTimeScale && okCtxUpdate) {
                        result.matched       = true;
                        result.imageBase     = regBase;
                        result.sizeOfImage   = id.sizeOfImage;
                        result.coffTimeStamp = id.coffTimeStamp;
                        try {
                            result.detail = "matched 1.0.2.1 PE identity and all 8 code anchors";
                        } catch (...) {
                        }
                        return result;
                    }

                    try {
                        lastMismatch = "PE header matched 1.0.2.1 but code anchor mismatch: ";
                        if (!okVehSetter) lastMismatch += "vehicle_setter ";
                        if (!okCamGetter) lastMismatch += "cam_mgr_getter ";
                        if (!okMission)   lastMismatch += "mission_setter ";
                        if (!okCutscene)  lastMismatch += "cutscene_pred ";
                        if (!okHeadshot)  lastMismatch += "headshot_reg ";
                        if (!okVehHash)   lastMismatch += "veh_native_hash ";
                        if (!okTimeScale) lastMismatch += "time_scale_impl ";
                        if (!okCtxUpdate) lastMismatch += "cam_ctx_update ";
                    } catch (...) {
                    }
                }
            }
        }

        if (regBase > std::numeric_limits<uintptr_t>::max() - regSize) break;
        const uintptr_t next = regBase + regSize;
        if (next <= addr) break;
        addr = next;
    }

    try {
        result.detail = sawPeCandidate
            ? lastMismatch
            : "no mapped Americas 1.0.2.1 PE image found (offline/unknown host; failing closed)";
    } catch (...) {
    }
    return result;
}

bool tryReadHustler2OriginalImageSizeLocal(uintptr_t imageBase,
                                           std::span<const uint8_t> headerBytes,
                                           uint32_t mappedImageSize,
                                           uint32_t& outOriginalSize) noexcept {
    outOriginalSize = 0u;
    if (imageBase == 0u || headerBytes.size() < sizeof(IMAGE_DOS_HEADER)) return false;

    IMAGE_DOS_HEADER dos{};
    std::memcpy(&dos, headerBytes.data(), sizeof(dos));
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0) return false;

    const std::size_t ntOff = static_cast<std::size_t>(dos.e_lfanew);
    if (ntOff > headerBytes.size() || headerBytes.size() - ntOff < sizeof(IMAGE_NT_HEADERS64)) return false;

    IMAGE_NT_HEADERS64 nt{};
    std::memcpy(&nt, headerBytes.data() + ntOff, sizeof(nt));
    if (nt.Signature != IMAGE_NT_SIGNATURE ||
        nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        return false;
    }

    const std::size_t secTableOff =
        ntOff + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) +
        static_cast<std::size_t>(nt.FileHeader.SizeOfOptionalHeader);
    if (secTableOff > headerBytes.size()) return false;

    const std::size_t maxSections = (headerBytes.size() - secTableOff) / sizeof(IMAGE_SECTION_HEADER);
    const std::size_t secCount = std::min<std::size_t>(nt.FileHeader.NumberOfSections, maxSections);
    for (std::size_t i = 0u; i < secCount; ++i) {
        IMAGE_SECTION_HEADER sec{};
        std::memcpy(&sec, headerBytes.data() + secTableOff + i * sizeof(IMAGE_SECTION_HEADER), sizeof(sec));
        if (std::memcmp(sec.Name, ".pcdata\0", 8u) != 0) continue;
        if (sec.VirtualAddress == 0u || sec.VirtualAddress >= mappedImageSize ||
            mappedImageSize - sec.VirtualAddress < kHustler2KeptMinBytes) {
            return false;
        }
        if (imageBase > std::numeric_limits<uintptr_t>::max() - sec.VirtualAddress) return false;
        const uintptr_t keptAddr = imageBase + static_cast<uintptr_t>(sec.VirtualAddress);
        if (kHustler2KeptMinBytes > std::numeric_limits<uintptr_t>::max() - keptAddr) return false;

        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(keptAddr), &mbi, sizeof(mbi)) != sizeof(mbi) ||
            mbi.State != MEM_COMMIT || !isReadableProtect(mbi.Protect)) {
            return false;
        }
        const uintptr_t regBase = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        if (keptAddr < regBase || keptAddr - regBase > mbi.RegionSize ||
            mbi.RegionSize - (keptAddr - regBase) < kHustler2KeptMinBytes) {
            return false;
        }

        std::array<uint8_t, kHustler2KeptMinBytes> kept{};
        __try {
            std::memcpy(kept.data(), reinterpret_cast<const void*>(keptAddr), kept.size());
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
        if (std::memcmp(kept.data(), "HUSTLER2", 8u) != 0) return false;
        uint32_t origSize = 0u;
        std::memcpy(&origSize, kept.data() + kHustler2KeptSizeOfImageOffset, sizeof(origSize));
        if (origSize == 0u) return false;
        outOriginalSize = origSize;
        return true;
    }
    return false;
}

}  // namespace cf
