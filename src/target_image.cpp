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
                                             uint32_t cameraVerified,
                                             uint32_t unlockVerified,
                                             uint32_t cameraDiagVerified,
                                             uint32_t vehicleDiagVerified,
                                             uint32_t vehicleRegVerified,
                                             uint32_t paynSprayObsVerified,
                                             uint32_t scriptVmVerified,
                                             uint32_t plateCompatVerified) noexcept {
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

    if (!matchesExpectedPeIdentity(id) || imageBase == 0u) {
        out.detail             = "PE identity mismatch; failing closed";
        out.cameraDetail       = "PE identity mismatch; CameraFix disabled";
        out.unlockDetail       = "PE identity mismatch; UnlockMgr disabled";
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
        out.cameraDiagDetail   = "core anchors mismatched; CameraDiag disabled";
        out.vehicleDiagDetail  = "core anchors mismatched; VehicleDiag direct reads disabled";
        out.vehicleRegDetail   = "core anchors mismatched; DevMode VehicleReg disabled";
        out.paynSprayObsDetail = "core anchors mismatched; DevMode Pay 'n' Spray observer disabled";
        out.scriptVmDetail     = "core anchors mismatched; DevMode Game PnS ScriptVM disabled";
        out.plateCompatDetail  = "core anchors mismatched; Saved Vehicles plate text disabled";
        return out;
    }

    out.matched     = true;
    out.coreMatched = true;
    out.imageBase   = imageBase;
    out.sizeOfImage = id.sizeOfImage;
    out.coffStamp   = id.coffStamp;

    if (cameraVerified == out.cameraAnchorsTotal) {
        out.cameraDetourMatched = true;
        out.detail              = "matched Americas 1.0.2.1 PE32+ and all 14 anchors (8 core + 6 camera)";
        out.cameraDetail        = "all 6 CameraFix detour anchors verified";
    } else {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "CameraFix detour tier mismatch (%u/%u); CameraFix disabled while core features remain active",
                      cameraVerified, out.cameraAnchorsTotal);
        out.detail       = "matched Americas 1.0.2.1 PE32+ and 8/8 core anchors (CameraFix tier mismatched)";
        out.cameraDetail = buf;
    }

    if (unlockVerified == out.unlockAnchorsTotal) {
        out.unlockMatched = true;
        out.unlockDetail  = "18/18 Unlock, BankTx & Poll anchors verified";
    } else {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "UnlockMgr anchor tier mismatch (%u/%u); direct unlock actions disabled",
                      unlockVerified, out.unlockAnchorsTotal);
        out.unlockDetail = buf;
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
        out.vehicleRegDetail  = "8/8 DevMode VehicleReg anchors verified";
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
                    if (verifyAnchor(regionBase, kRvaVehicleCamSetter,  kBytesVehicleSetter))    ++camOk;
                    if (verifyAnchor(regionBase, kRvaCamMgrGetter,      kBytesCamMgrGetter))     ++camOk;
                    if (verifyAnchor(regionBase, kRvaHeadshotRegister,  kBytesHeadshotReg))      ++camOk;
                    if (verifyAnchor(regionBase, kRvaVehicleNativeHash, kBytesVehNativeHash))    ++camOk;
                    if (verifyAnchor(regionBase, kRvaTimeScaleImpl,     kBytesTimeScaleImpl))    ++camOk;
                    if (verifyAnchor(regionBase, kRvaCamContextUpdate,  kBytesCamContextUpdate)) ++camOk;

                    uint32_t unlockOk = 0u;
                    if (verifyAnchor(regionBase, kRvaUnlockLookupPtr,      kBytesUnlockLookupPtr))      ++unlockOk;
                    if (verifyAnchor(regionBase, kRvaUnlockReadFlags,      kBytesUnlockReadFlags))      ++unlockOk;
                    if (verifyAnchor(regionBase, kRvaUnlockEnsureEntry,    kBytesUnlockEnsureEntry))    ++unlockOk;
                    if (verifyAnchor(regionBase, kRvaUnlockSetFlags,       kBytesUnlockSetFlags))       ++unlockOk;
                    if (verifyAnchor(regionBase, kRvaUnlockWriteFlagsByte, kBytesUnlockWriteFlagsByte)) ++unlockOk;
                    if (verifyAnchor(regionBase, kRvaUnlockMarkPersist,      kBytesUnlockMarkPersist))      ++unlockOk;
                    if (verifyAnchor(regionBase, kRvaLocalPlayerInventory,   kBytesLocalPlayerInventory))   ++unlockOk;
                    if (verifyAnchor(regionBase, kRvaItemDefLookup,          kBytesItemDefLookup))          ++unlockOk;
                    if (verifyAnchor(regionBase, kRvaPathsetStepLookup,      kBytesPathsetStepLookup))      ++unlockOk;
                    if (verifyAnchor(regionBase, kRvaBankBalance,            kBytesBankBalance))            ++unlockOk;
                    if (verifyAnchor(regionBase, kRvaTotalMoney,             kBytesTotalMoney))             ++unlockOk;
                    if (verifyAnchor(regionBase, kRvaUnlockDispatcherBulk,   kBytesUnlockDispatcherBulk))   ++unlockOk;
                    if (verifyAnchor(regionBase, kRvaInvTxBegin,             kBytesInvTxBegin))             ++unlockOk;
                    if (verifyAnchor(regionBase, kRvaInvAddItemOpInit,       kBytesInvAddItemOpInit))       ++unlockOk;
                    if (verifyAnchor(regionBase, kRvaInvAddItemOpAppend,     kBytesInvAddItemOpAppend))     ++unlockOk;
                    if (verifyAnchor(regionBase, kRvaInvAddItemOpDtor,       kBytesInvAddItemOpDtor))       ++unlockOk;
                    if (verifyAnchor(regionBase, kRvaInvTxSubmit,            kBytesInvTxSubmit))            ++unlockOk;
                    if (verifyAnchor(regionBase, kRvaUnlockIsUnlocked,       kBytesUnlockIsUnlocked))       ++unlockOk;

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

                    uint32_t vehRegOk = 0u;
                    if (verifyAnchor(regionBase, kRvaVehIdToInvComp,         kBytesVehIdToInvComp))         ++vehRegOk;
                    if (verifyAnchor(regionBase, kRvaModelItemKeysImpl,      kBytesModelItemKeysImpl))      ++vehRegOk;
                    if (verifyAnchor(regionBase, kRvaInvRemoveItem,          kBytesInvRemoveItem))          ++vehRegOk;
                    if (verifyAnchor(regionBase, kRvaItemDbFind,             kBytesItemDbFind))             ++vehRegOk;
                    if (verifyAnchor(regionBase, kRvaKeysSetEntitled,        kBytesKeysSetEntitled))        ++vehRegOk;
                    if (verifyAnchor(regionBase, kRvaKeysEntitledSet,        kBytesKeysEntitledSet))        ++vehRegOk;
                    if (verifyAnchor(regionBase, kRvaVehIdToBindComp,        kBytesVehIdToBindComp))        ++vehRegOk;
                    if (verifyAnchor(regionBase, kRvaVehBindSetter,          kBytesVehBindSetter))          ++vehRegOk;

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

                    const TargetImageMatch candidate =
                        evaluateSplitTargetIdentity(id, regionBase, coreOk, camOk, unlockOk, camDiagOk, vehDiagOk,
                                                    vehRegOk, pnsObsOk, scriptVmOk, plateCompatOk);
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
    out.detail           = "no mapped Americas 1.0.2.1 PE image found (offline/unknown host; failing closed)";
    out.cameraDetail     = "no mapped Americas 1.0.2.1 PE image found; CameraFix disabled";
    out.unlockDetail     = "no mapped Americas 1.0.2.1 PE image found; UnlockMgr disabled";
    out.cameraDiagDetail  = "no mapped Americas 1.0.2.1 PE image found; CameraDiag disabled";
    out.vehicleDiagDetail  = "no mapped Americas 1.0.2.1 PE image found; VehicleDiag direct reads disabled";
    out.vehicleRegDetail   = "no mapped Americas 1.0.2.1 PE image found; DevMode VehicleReg disabled";
    out.paynSprayObsDetail = "no mapped Americas 1.0.2.1 PE image found; DevMode Pay 'n' Spray observer disabled";
    out.scriptVmDetail     = "no mapped Americas 1.0.2.1 PE image found; DevMode Game PnS ScriptVM disabled";
    out.plateCompatDetail  = "no mapped Americas 1.0.2.1 PE image found; Saved Vehicles plate text disabled";
    return out;
}

}  // namespace mm
