#include "target_image.h"

#include "../sdk/vise/vise.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>

namespace mm {

namespace {

constexpr std::size_t kHustler2KeptMinBytes          = 52u;
constexpr std::size_t kHustler2KeptSizeOfImageOffset = 48u;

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

template <std::size_t N>
bool verifyAnchorOrHostHookedTail(uintptr_t imageBase,
                                  uint32_t rva,
                                  const std::array<uint8_t, N>& expected,
                                  std::size_t tailOffset,
                                  bool& hostHookedOut) noexcept {
    hostHookedOut = false;
    std::array<uint8_t, N> actual{};
    if (!readBytesGuarded(imageBase + static_cast<uintptr_t>(rva), actual.data(), N)) {
        return false;
    }
    if (std::memcmp(actual.data(), expected.data(), N) == 0) {
        return true;
    }
    if (tailOffset < N && isEntryJumpBytes(actual) &&
        std::memcmp(actual.data() + tailOffset, expected.data() + tailOffset, N - tailOffset) == 0) {
        hostHookedOut = true;
        return true;
    }
    return false;
}

void appendName(std::string& dst, const char* name) {
    if (!dst.empty()) dst += ",";
    dst += name;
}

TargetImageMatch verifyMappedCandidate(uintptr_t regionBase,
                                       const PeIdentity& id,
                                       bool allowExpandedMappedImage,
                                       bool hostVerified,
                                       uint32_t hostReportedSize,
                                       const char* sourceName) noexcept {
    std::string failedCore;
    std::string failedCam;
    std::string failedUnlock;
    std::string failedVehReg;

    uint32_t coreOk = 0u;
    if (verifyAnchor(regionBase, kRvaTempResolver,      kBytesTempResolver))     ++coreOk; else appendName(failedCore, "TempResolver");
    if (verifyAnchor(regionBase, kRvaGetValueImpl,      kBytesGetValueImpl))     ++coreOk; else appendName(failedCore, "GetValueImpl");
    if (verifyAnchor(regionBase, kRvaSetValueImpl,      kBytesSetValueImpl))     ++coreOk; else appendName(failedCore, "SetValueImpl");
    if (verifyAnchor(regionBase, kRvaActivePedRecord,   kBytesActivePedRecord))  ++coreOk; else appendName(failedCore, "ActivePedRecord");
    if (verifyAnchor(regionBase, kRvaFindRecByPed,      kBytesFindRecByPed))     ++coreOk; else appendName(failedCore, "FindRecByPed");
    if (verifyAnchor(regionBase, kRvaFindRecByPedPool,  kBytesFindRecByPedPool)) ++coreOk; else appendName(failedCore, "FindRecByPedPool");
    if (verifyAnchor(regionBase, kRvaMissionFlagSetter, kBytesMissionSetter))    ++coreOk; else appendName(failedCore, "MissionFlagSetter");
    if (verifyAnchor(regionBase, kRvaCutscenePredicate, kBytesCutscenePred))     ++coreOk; else appendName(failedCore, "CutscenePredicate");

    uint32_t camOk = 0u;
    if (verifyAnchor(regionBase, kRvaVehicleCamSetter,  kBytesVehicleSetter))    ++camOk; else appendName(failedCam, "VehicleCamSetter");
    if (verifyAnchor(regionBase, kRvaCamMgrGetter,      kBytesCamMgrGetter))     ++camOk; else appendName(failedCam, "CamMgrGetter");
    if (verifyAnchor(regionBase, kRvaHeadshotRegister,  kBytesHeadshotReg))      ++camOk; else appendName(failedCam, "HeadshotRegister");
    if (verifyAnchor(regionBase, kRvaVehicleNativeHash, kBytesVehNativeHash))    ++camOk; else appendName(failedCam, "VehicleNativeHash");
    if (verifyAnchor(regionBase, kRvaTimeScaleImpl,     kBytesTimeScaleImpl))    ++camOk; else appendName(failedCam, "TimeScaleImpl");
    if (verifyAnchor(regionBase, kRvaCamContextUpdate,  kBytesCamContextUpdate)) ++camOk; else appendName(failedCam, "CamContextUpdate");

    uint32_t unlockOk = 0u;
    if (verifyAnchor(regionBase, kRvaUnlockLookupPtr,      kBytesUnlockLookupPtr))      ++unlockOk; else appendName(failedUnlock, "UnlockLookupPtr");
    if (verifyAnchor(regionBase, kRvaUnlockReadFlags,      kBytesUnlockReadFlags))      ++unlockOk; else appendName(failedUnlock, "UnlockReadFlags");
    if (verifyAnchor(regionBase, kRvaUnlockEnsureEntry,    kBytesUnlockEnsureEntry))    ++unlockOk; else appendName(failedUnlock, "UnlockEnsureEntry");
    if (verifyAnchor(regionBase, kRvaUnlockSetFlags,       kBytesUnlockSetFlags))       ++unlockOk; else appendName(failedUnlock, "UnlockSetFlags");
    if (verifyAnchor(regionBase, kRvaUnlockWriteFlagsByte, kBytesUnlockWriteFlagsByte)) ++unlockOk; else appendName(failedUnlock, "UnlockWriteFlagsByte");
    if (verifyAnchor(regionBase, kRvaUnlockMarkPersist,      kBytesUnlockMarkPersist))      ++unlockOk; else appendName(failedUnlock, "UnlockMarkPersist");
    if (verifyAnchor(regionBase, kRvaLocalPlayerInventory,   kBytesLocalPlayerInventory))   ++unlockOk; else appendName(failedUnlock, "LocalPlayerInventory");
    if (verifyAnchor(regionBase, kRvaItemDefLookup,          kBytesItemDefLookup))          ++unlockOk; else appendName(failedUnlock, "ItemDefLookup");
    if (verifyAnchor(regionBase, kRvaPathsetStepLookup,      kBytesPathsetStepLookup))      ++unlockOk; else appendName(failedUnlock, "PathsetStepLookup");
    if (verifyAnchor(regionBase, kRvaBankBalance,            kBytesBankBalance))            ++unlockOk; else appendName(failedUnlock, "BankBalance");
    if (verifyAnchor(regionBase, kRvaTotalMoney,             kBytesTotalMoney))             ++unlockOk; else appendName(failedUnlock, "TotalMoney");
    if (verifyAnchor(regionBase, kRvaUnlockDispatcherBulk,   kBytesUnlockDispatcherBulk))   ++unlockOk; else appendName(failedUnlock, "UnlockDispatcherBulk");
    if (verifyAnchor(regionBase, kRvaInvTxBegin,             kBytesInvTxBegin))             ++unlockOk; else appendName(failedUnlock, "InvTxBegin");
    if (verifyAnchor(regionBase, kRvaInvAddItemOpInit,       kBytesInvAddItemOpInit))       ++unlockOk; else appendName(failedUnlock, "InvAddItemOpInit");
    if (verifyAnchor(regionBase, kRvaInvAddItemOpAppend,     kBytesInvAddItemOpAppend))     ++unlockOk; else appendName(failedUnlock, "InvAddItemOpAppend");
    if (verifyAnchor(regionBase, kRvaInvAddItemOpDtor,       kBytesInvAddItemOpDtor))       ++unlockOk; else appendName(failedUnlock, "InvAddItemOpDtor");
    if (verifyAnchor(regionBase, kRvaInvTxSubmit,            kBytesInvTxSubmit))            ++unlockOk; else appendName(failedUnlock, "InvTxSubmit");

    // Optional DevMode UNLOCK_IS_UNLOCKED (0x01500390) poll observer anchor is decoupled from
    // the 17 core unlock/bank/tx anchors because VISE v1.2.2 native_items can hook 0x01500390.
    bool unlockPollOk         = false;
    bool unlockPollHostHooked = false;
    {
        std::array<uint8_t, 16> pollActual{};
        if (readBytesGuarded(regionBase + static_cast<uintptr_t>(kRvaUnlockIsUnlocked),
                             pollActual.data(), pollActual.size())) {
            if (std::memcmp(pollActual.data(), kBytesUnlockIsUnlocked.data(), pollActual.size()) == 0) {
                unlockPollOk = true;
            } else if (isEntryJumpBytes(pollActual)) {
                unlockPollHostHooked = true;
            }
        }
    }

    uint32_t camDiagOk = 0u;
    if (verifyAnchor(regionBase, kRvaForceCinRenderImpl,     kBytesForceCinRenderImpl))     ++camDiagOk;
    if (verifyAnchor(regionBase, kRvaAudioSlowmoActImpl,     kBytesAudioSlowmoActImpl))     ++camDiagOk;
    if (verifyAnchor(regionBase, kRvaAudioSlowmoDeactImpl,   kBytesAudioSlowmoDeactImpl))   ++camDiagOk;
    if (verifyAnchor(regionBase, kRvaPlayBehaviourById,      kBytesPlayBehaviourById))      ++camDiagOk;
    if (verifyAnchor(regionBase, kRvaPushBehaviourStack,     kBytesPushBehaviourStack))     ++camDiagOk;

    uint32_t vehDiagOk = 0u;
    if (verifyAnchor(regionBase, kRvaVehHandleToEntity,      kBytesVehHandleToEntity))      ++vehDiagOk;
    if (verifyAnchor(regionBase, kRvaVehIdToCVehicle,        kBytesVehIdToCVehicle))        ++vehDiagOk;
    if (verifyAnchor(regionBase, kRvaVehIdToKeysObj,         kBytesVehIdToKeysObj))         ++vehDiagOk;
    if (verifyAnchor(regionBase, kRvaVehIdToEventsObj,       kBytesVehIdToEventsObj))       ++vehDiagOk;
    if (verifyAnchor(regionBase, kRvaStoredVehDetailed,      kBytesStoredVehDetailed))      ++vehDiagOk;

    // kRvaItemDbFind (0x00B1ED80) is read-only build gating for 0x0ABB75A0 (never called or
    // detoured by Kuro). VISE v1.2.2 native_items can place a 6-byte entry jump at +0, leaving
    // +16..+31 intact; accept exact 32B OR recognized entry jump + exact 16B tail.
    bool itemDbHostHooked = false;
    uint32_t vehRegOk = 0u;
    if (verifyAnchor(regionBase, kRvaVehIdToInvComp,         kBytesVehIdToInvComp))         ++vehRegOk; else appendName(failedVehReg, "VehIdToInvComp");
    if (verifyAnchor(regionBase, kRvaModelItemKeysImpl,      kBytesModelItemKeysImpl))      ++vehRegOk; else appendName(failedVehReg, "ModelItemKeysImpl");
    if (verifyAnchor(regionBase, kRvaInvRemoveItem,          kBytesInvRemoveItem))          ++vehRegOk; else appendName(failedVehReg, "InvRemoveItem");
    if (verifyAnchorOrHostHookedTail(regionBase, kRvaItemDbFind, kBytesItemDbFind, 16u, itemDbHostHooked)) {
        ++vehRegOk;
    } else {
        appendName(failedVehReg, "ItemDbFind");
    }
    if (verifyAnchor(regionBase, kRvaKeysSetEntitled,        kBytesKeysSetEntitled))        ++vehRegOk; else appendName(failedVehReg, "KeysSetEntitled");
    if (verifyAnchor(regionBase, kRvaKeysEntitledSet,        kBytesKeysEntitledSet))        ++vehRegOk; else appendName(failedVehReg, "KeysEntitledSet");
    if (verifyAnchor(regionBase, kRvaVehIdToBindComp,        kBytesVehIdToBindComp))        ++vehRegOk; else appendName(failedVehReg, "VehIdToBindComp");
    if (verifyAnchor(regionBase, kRvaVehBindSetter,          kBytesVehBindSetter))          ++vehRegOk; else appendName(failedVehReg, "VehBindSetter");

    uint32_t pnsObsOk = 0u;
    if (verifyAnchor(regionBase, kRvaInvRemoveWorker,        kBytesInvRemoveWorker))        ++pnsObsOk;
    if (verifyAnchor(regionBase, kRvaTreeAddEntry,           kBytesTreeAddEntry))           ++pnsObsOk;
    if (verifyAnchor(regionBase, kRvaTreeAddRecurse,         kBytesTreeAddRecurse))         ++pnsObsOk;
    if (verifyAnchor(regionBase, kRvaTreeAddValidate,        kBytesTreeAddValidate))        ++pnsObsOk;

    uint32_t scriptVmOk = 0u;
    if (verifyAnchor(regionBase, kRvaScriptCall,             kBytesScriptCall))             ++scriptVmOk;
    if (verifyAnchor(regionBase, kRvaScriptCallSuffix,       kBytesScriptCallSuffix))       ++scriptVmOk;

    uint32_t plateCompatOk = 0u;
    if (verifyAnchor(regionBase, kRvaVehEcsToVisualC16,      kBytesVehEcsToVisualC16))      ++plateCompatOk;
    if (verifyAnchor(regionBase, kRvaPlateDataFromOwner,     kBytesPlateDataFromOwner))     ++plateCompatOk;
    if (verifyAnchor(regionBase, kRvaPlateSetText,           kBytesPlateSetText))           ++plateCompatOk;
    if (verifyAnchor(regionBase, kRvaPlateGetDecodedText,    kBytesPlateGetDecodedText))    ++plateCompatOk;
    if (verifyAnchor(regionBase, kRvaPlateApplyShader,       kBytesPlateApplyShader))       ++plateCompatOk;

    TargetImageMatch candidate = evaluateSplitTargetIdentity(
        id, regionBase, coreOk, camOk, unlockOk, camDiagOk, vehDiagOk,
        vehRegOk, pnsObsOk, scriptVmOk, plateCompatOk,
        allowExpandedMappedImage, unlockPollOk, unlockPollHostHooked, itemDbHostHooked);
    candidate.hostVerified          = hostVerified;
    candidate.hostReportedImageSize = hostReportedSize;
    candidate.verificationSource    = sourceName ? sourceName : "";
    if (!failedCore.empty())   candidate.detail += " [failed=" + failedCore + "]";
    if (!failedCam.empty())    candidate.cameraDetail += " [failed=" + failedCam + "]";
    if (!failedUnlock.empty()) candidate.unlockDetail += " [failed=" + failedUnlock + "]";
    if (!failedVehReg.empty()) candidate.vehicleRegDetail += " [failed=" + failedVehReg + "]";
    return candidate;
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

bool matchesExpectedPeIdentity(const PeIdentity& id, bool allowExpandedMappedImage) noexcept {
    if (!id.valid || id.machine != 0x8664u || id.coffStamp != kExpectedCoffStamp) {
        return false;
    }
    if (id.sizeOfImage == kExpectedPeImageSize) {
        return true;
    }
    return allowExpandedMappedImage &&
           id.sizeOfImage > kExpectedPeImageSize &&
           id.sizeOfImage <= kMaxExpandedPeImageSize;
}

bool isEntryJumpBytes(std::span<const uint8_t> bytes) noexcept {
    if (bytes.size() >= 5u && bytes[0] == 0xE9u) return true;
    if (bytes.size() >= 6u && bytes[0] == 0xFFu && bytes[1] == 0x25u) return true;
    return false;
}

bool tryReadHustler2OriginalImageSize(uintptr_t imageBase,
                                      std::span<const uint8_t> headerBytes,
                                      uint32_t mappedImageSize,
                                      uint32_t& outOriginalSize) noexcept {
    outOriginalSize = 0u;
    if (imageBase == 0u || headerBytes.size() < sizeof(IMAGE_DOS_HEADER)) return false;

    IMAGE_DOS_HEADER dos{};
    std::memcpy(&dos, headerBytes.data(), sizeof(dos));
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0) return false;

    const std::size_t ntOff = static_cast<std::size_t>(dos.e_lfanew);
    if (ntOff > headerBytes.size() || headerBytes.size() - ntOff < sizeof(IMAGE_NT_HEADERS64)) {
        return false;
    }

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
            mbi.State != MEM_COMMIT || !isReadableProtection(mbi.Protect)) {
            return false;
        }
        const uintptr_t regBase = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        if (keptAddr < regBase || keptAddr - regBase > mbi.RegionSize ||
            mbi.RegionSize - (keptAddr - regBase) < kHustler2KeptMinBytes) {
            return false;
        }

        std::array<uint8_t, kHustler2KeptMinBytes> kept{};
        if (!readBytesGuarded(keptAddr, kept.data(), kept.size())) return false;
        if (std::memcmp(kept.data(), "HUSTLER2", 8u) != 0) return false;

        uint32_t origSize = 0u;
        std::memcpy(&origSize, kept.data() + kHustler2KeptSizeOfImageOffset, sizeof(origSize));
        if (origSize == 0u) return false;
        outOriginalSize = origSize;
        return true;
    }
    return false;
}

TargetImageMatch evaluateSplitTargetIdentity(const PeIdentity& id,
                                             uintptr_t imageBase,
                                             uint32_t coreVerified,
                                             uint32_t cameraVerified,
                                             uint32_t unlockVerified,
                                             uint32_t cameraDiagVerified,
                                             uint32_t vehicleDiagVerified,
                                             uint32_t vehicleRegVerified,
                                             uint32_t paynSprayObsVerified,
                                             uint32_t scriptVmVerified,
                                             uint32_t plateCompatVerified,
                                             bool allowExpandedMappedImage,
                                             bool unlockPollVerified,
                                             bool unlockPollHostHooked,
                                             bool itemDbHostHooked) noexcept {
    TargetImageMatch out{};
    out.anchorsVerified             = coreVerified;
    out.cameraAnchorsVerified       = cameraVerified;
    out.unlockAnchorsVerified       = unlockVerified;
    out.cameraDiagAnchorsVerified   = cameraDiagVerified;
    out.vehicleDiagAnchorsVerified  = vehicleDiagVerified;
    out.vehicleRegAnchorsVerified   = vehicleRegVerified;
    out.paynSprayObsAnchorsVerified = paynSprayObsVerified;
    out.scriptVmAnchorsVerified     = scriptVmVerified;
    out.plateCompatAnchorsVerified  = plateCompatVerified;

    if (!matchesExpectedPeIdentity(id, allowExpandedMappedImage) || imageBase == 0u) {
        out.detail             = "PE identity mismatch; failing closed";
        out.cameraDetail       = "PE identity mismatch; CameraFix disabled";
        out.unlockDetail       = "PE identity mismatch; UnlockMgr disabled";
        out.unlockPollDetail   = "PE identity mismatch; UnlockPoll observer disabled";
        out.cameraDiagDetail   = "PE identity mismatch; CameraDiag disabled";
        out.vehicleDiagDetail  = "PE identity mismatch; VehicleDiag direct reads disabled";
        out.vehicleRegDetail   = "PE identity mismatch; DevMode VehicleReg disabled";
        out.paynSprayObsDetail = "PE identity mismatch; DevMode Pay 'n' Spray observer disabled";
        out.scriptVmDetail     = "PE identity mismatch; DevMode Game PnS ScriptVM disabled";
        out.plateCompatDetail  = "PE identity mismatch; Saved Vehicles plate text disabled";
        return out;
    }

    if (coreVerified < out.anchorsTotal) {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "found 1.0.2.1 PE header but core anchor verification failed (%u/%u); failing closed",
                      coreVerified, out.anchorsTotal);
        out.detail             = buf;
        out.cameraDetail       = "core anchors mismatched; CameraFix disabled";
        out.unlockDetail       = "core anchors mismatched; UnlockMgr disabled";
        out.unlockPollDetail   = "core anchors mismatched; UnlockPoll observer disabled";
        out.cameraDiagDetail   = "core anchors mismatched; CameraDiag disabled";
        out.vehicleDiagDetail  = "core anchors mismatched; VehicleDiag direct reads disabled";
        out.vehicleRegDetail   = "core anchors mismatched; DevMode VehicleReg disabled";
        out.paynSprayObsDetail = "core anchors mismatched; DevMode Pay 'n' Spray observer disabled";
        out.scriptVmDetail     = "core anchors mismatched; DevMode Game PnS ScriptVM disabled";
        out.plateCompatDetail  = "core anchors mismatched; Saved Vehicles plate text disabled";
        return out;
    }

    out.matched                = true;
    out.coreMatched            = true;
    out.imageBase              = imageBase;
    out.sizeOfImage            = id.sizeOfImage;
    out.originalImageSize      = kExpectedPeImageSize;
    out.expandedMappedImage    = (id.sizeOfImage > kExpectedPeImageSize);
    out.coffStamp              = id.coffStamp;
    out.unlockPollHookedByHost = unlockPollHostHooked;
    out.itemDbHookedByHost     = itemDbHostHooked;

    const char* layoutTag = out.expandedMappedImage ? " (expanded mapped image)" : "";

    if (cameraVerified == out.cameraAnchorsTotal) {
        out.cameraDetourMatched = true;
        out.detail              = std::string("matched Americas 1.0.2.1 PE32+") + layoutTag +
                                  " and all 14 anchors (8 core + 6 camera)";
        out.cameraDetail        = "all 6 CameraFix detour anchors verified";
    } else {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "CameraFix detour tier mismatch (%u/%u); CameraFix disabled while core features remain active",
                      cameraVerified, out.cameraAnchorsTotal);
        out.detail       = std::string("matched Americas 1.0.2.1 PE32+") + layoutTag +
                           " and 8/8 core anchors (CameraFix tier mismatched)";
        out.cameraDetail = buf;
    }

    if (unlockVerified >= out.unlockAnchorsTotal) {
        out.unlockMatched = true;
        out.unlockDetail  = "17/17 core Unlock & BankTx anchors verified";
        if (unlockPollVerified) {
            out.unlockPollMatched = true;
            out.unlockPollDetail  = "UNLOCK_IS_UNLOCKED (0x01500390) poll observer anchor intact";
        } else if (unlockPollHostHooked) {
            out.unlockPollDetail  = "UNLOCK_IS_UNLOCKED (0x01500390) occupied by host/VISE hook; poll observer disabled while core unlocks stay active";
        } else {
            out.unlockPollDetail  = "UNLOCK_IS_UNLOCKED (0x01500390) anchor mismatch; poll observer disabled while core unlocks stay active";
        }
    } else {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "UnlockMgr anchor tier mismatch (%u/%u); direct unlock actions disabled",
                      unlockVerified, out.unlockAnchorsTotal);
        out.unlockDetail     = buf;
        out.unlockPollDetail = "core UnlockMgr anchors mismatched; UnlockPoll observer disabled";
    }

    if (cameraDiagVerified == out.cameraDiagAnchorsTotal) {
        out.cameraDiagMatched = true;
        out.cameraDiagDetail  = "5/5 CameraDiag observer anchors verified";
    } else {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "CameraDiag observer tier mismatch (%u/%u); camera call observers disabled",
                      cameraDiagVerified, out.cameraDiagAnchorsTotal);
        out.cameraDiagDetail = buf;
    }

    if (vehicleDiagVerified == out.vehicleDiagAnchorsTotal) {
        out.vehicleDiagMatched = true;
        out.vehicleDiagDetail  = "5/5 VehicleDiag read-only anchors verified";
    } else {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "VehicleDiag anchor tier mismatch (%u/%u); direct CVehicle/registry reads disabled",
                      vehicleDiagVerified, out.vehicleDiagAnchorsTotal);
        out.vehicleDiagDetail = buf;
    }

    if (vehicleRegVerified == out.vehicleRegAnchorsTotal) {
        out.vehicleRegMatched = true;
        out.vehicleRegDetail  = itemDbHostHooked
            ? "8/8 DevMode VehicleReg anchors verified (0x00B1ED80 host-hooked; +16..+31 tail intact)"
            : "8/8 DevMode VehicleReg anchors verified";
    } else {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "VehicleReg anchor tier mismatch (%u/%u); DevMode Register Current Car disabled",
                      vehicleRegVerified, out.vehicleRegAnchorsTotal);
        out.vehicleRegDetail = buf;
    }

    if (paynSprayObsVerified == out.paynSprayObsAnchorsTotal) {
        out.paynSprayObsMatched = true;
        out.paynSprayObsDetail  = "4/4 DevMode Pay 'n' Spray observer anchors verified";
    } else {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "Pay 'n' Spray observer tier mismatch (%u/%u); DevMode Pay 'n' Spray observer disabled",
                      paynSprayObsVerified, out.paynSprayObsAnchorsTotal);
        out.paynSprayObsDetail = buf;
    }

    if (scriptVmVerified == out.scriptVmAnchorsTotal) {
        out.scriptVmMatched = true;
        out.scriptVmDetail  = "2/2 DevMode Game PnS ScriptVM anchors verified";
    } else {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "ScriptVM tier mismatch (%u/%u); DevMode Game PnS button disabled",
                      scriptVmVerified, out.scriptVmAnchorsTotal);
        out.scriptVmDetail = buf;
    }

    if (plateCompatVerified == out.plateCompatAnchorsTotal) {
        out.plateCompatMatched = true;
        out.plateCompatDetail  = "5/5 Saved Vehicles plate compatibility anchors verified";
    } else {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "PlateCompat tier mismatch (%u/%u); Saved Vehicles plate text disabled",
                      plateCompatVerified, out.plateCompatAnchorsTotal);
        out.plateCompatDetail = buf;
    }
    return out;
}

TargetImageMatch locateAmericasImage(const vise_host_api_v1* host) noexcept {
    TargetImageMatch out{};
    std::array<uint8_t, 0x1000> pageBuf{};
    bool sawMatchingPeHeader = false;
    TargetImageMatch bestFailed{};

    // 1. Preferred path: query VISE host->target_image() (ABI 1.2+).
    // Under liquor worm Native PC Renderer with VISE present, VISE already validates the expanded
    // mapped PE image and reports its base address and mapped SizeOfImage here.
    if (host != nullptr) {
        vise::Host api(host);
        vise_target_image_info_v1 info{};
        info.size = sizeof(info);
        if (api.target_image(&info) == VISE_OK &&
            info.base_address != 0u &&
            info.coff_timestamp == kExpectedCoffStamp &&
            info.image_size >= kExpectedPeImageSize &&
            info.image_size <= kMaxExpandedPeImageSize) {
            const uintptr_t hostBase = static_cast<uintptr_t>(info.base_address);
            if (readBytesGuarded(hostBase, pageBuf.data(), pageBuf.size())) {
                const PeIdentity id = parsePe32PlusHeader(pageBuf);
                const uint32_t reportedSize = static_cast<uint32_t>(info.image_size);
                if (id.valid && id.sizeOfImage == reportedSize &&
                    matchesExpectedPeIdentity(id, /*allowExpandedMappedImage=*/true)) {
                    sawMatchingPeHeader = true;
                    const TargetImageMatch candidate = verifyMappedCandidate(
                        hostBase, id, /*allowExpandedMappedImage=*/true,
                        /*hostVerified=*/true, reportedSize, "vise_host_target_image");
                    if (candidate.coreMatched) {
                        return candidate;
                    }
                    bestFailed = candidate;
                }
            }
        }
    }

    // 2. Fallback scan via VirtualQuery (preserves legacy/offline hosts and standalone tests).
    // Expanded mapped images (> 0x0B06D000) are only accepted during fallback scanning when
    // corroborated by HUSTLER2 `.pcdata` original-size metadata matching 0x0B06D000.
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    uintptr_t addr = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    const uintptr_t maxAddr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);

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
                bool acceptExpanded = false;
                const char* srcName = "legacy_exact_scan";
                if (id.valid && id.machine == 0x8664u && id.coffStamp == kExpectedCoffStamp &&
                    id.sizeOfImage > kExpectedPeImageSize && id.sizeOfImage <= kMaxExpandedPeImageSize) {
                    uint32_t origSize = 0u;
                    if (tryReadHustler2OriginalImageSize(regionBase, pageBuf, id.sizeOfImage, origSize) &&
                        origSize == kExpectedPeImageSize) {
                        acceptExpanded = true;
                        srcName = "hustler2_pcdata_scan";
                    }
                }
                if (matchesExpectedPeIdentity(id, acceptExpanded)) {
                    sawMatchingPeHeader = true;
                    const TargetImageMatch candidate = verifyMappedCandidate(
                        regionBase, id, acceptExpanded, /*hostVerified=*/false, 0u, srcName);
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
    out.verificationSource = "none";
    out.detail           = "no mapped Americas 1.0.2.1 PE image found (offline/unknown host; failing closed)";
    out.cameraDetail     = "no mapped Americas 1.0.2.1 PE image found; CameraFix disabled";
    out.unlockDetail     = "no mapped Americas 1.0.2.1 PE image found; UnlockMgr disabled";
    out.unlockPollDetail = "no mapped Americas 1.0.2.1 PE image found; UnlockPoll observer disabled";
    out.cameraDiagDetail  = "no mapped Americas 1.0.2.1 PE image found; CameraDiag disabled";
    out.vehicleDiagDetail  = "no mapped Americas 1.0.2.1 PE image found; VehicleDiag direct reads disabled";
    out.vehicleRegDetail   = "no mapped Americas 1.0.2.1 PE image found; DevMode VehicleReg disabled";
    out.paynSprayObsDetail = "no mapped Americas 1.0.2.1 PE image found; DevMode Pay 'n' Spray observer disabled";
    out.scriptVmDetail     = "no mapped Americas 1.0.2.1 PE image found; DevMode Game PnS ScriptVM disabled";
    out.plateCompatDetail  = "no mapped Americas 1.0.2.1 PE image found; Saved Vehicles plate text disabled";
    return out;
}

}  // namespace mm
