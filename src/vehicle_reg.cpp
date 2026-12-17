#include "vehicle_reg.h"
#include "paynspray_diag.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace kuro {
namespace {

using VehHandleToEntityFn = void*(__fastcall*)(const EntityHandle16* handle);
using VehIdToInvCompFn    = void*(__fastcall*)(uint32_t entityId);
using VehIdToKeysObjFn    = void*(__fastcall*)(uint32_t entityId);
using VehIdToBindCompFn   = void*(__fastcall*)(uint32_t entityId);
using KeysEntitledSetFn   = void(__fastcall*)(uint32_t entityId, uint8_t entitled);
using KeysSetEntitledFn   = void(__fastcall*)(void* keysObj, uint32_t entityId);

bool readBindCompPtrSeh(uintptr_t handleFnVa,
                        uintptr_t bindCompFnVa,
                        const EntityHandle16& vehHandle,
                        uintptr_t& compOut) noexcept {
    compOut = 0u;
    __try {
        const auto handleToEnt  = reinterpret_cast<VehHandleToEntityFn>(handleFnVa);
        const auto idToBindComp = reinterpret_cast<VehIdToBindCompFn>(bindCompFnVa);

        EntityHandle16 hCopy = vehHandle;
        void* ent = handleToEnt(&hCopy);
        if (!ent) return false;

        const uint32_t entityId = *reinterpret_cast<const volatile uint32_t*>(
            reinterpret_cast<const uint8_t*>(ent) + kEntityOffPackedId);
        if (entityId == 0u || (entityId & 0x1FFFFu) == 0x1FFFFu) return false;

        void* comp = idToBindComp(entityId);
        if (!comp) return false;
        compOut = reinterpret_cast<uintptr_t>(comp);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        compOut = 0u;
        return false;
    }
}

bool readBindCompPtrGuarded(const mm::TargetImageMatch& target,
                            const EntityHandle16& vehHandle,
                            uintptr_t& compOut) noexcept {
    compOut = 0u;
    if (!target.vehicleDiagMatched || !target.vehicleRegMatched || !vehHandle.valid()) {
        return false;
    }
    const uintptr_t handleFnVa   = target.vehicleDiagVa(mm::kRvaVehHandleToEntity);
    const uintptr_t bindCompFnVa = target.vehicleRegVa(mm::kRvaVehIdToBindComp);
    if (handleFnVa == 0u || bindCompFnVa == 0u) {
        return false;
    }
    return readBindCompPtrSeh(handleFnVa, bindCompFnVa, vehHandle, compOut);
}

bool resolveStorageItemFromItemDbSeh(uintptr_t itemDbMgrGlobalVa,
                                     uint32_t liveKey,
                                     uint32_t& storageItemOut,
                                     uint32_t& rowCountOut) noexcept {
    storageItemOut = 0u;
    rowCountOut    = 0u;
    if (itemDbMgrGlobalVa == 0u || liveKey == 0u) return false;
    __try {
        const auto* mgr = *reinterpret_cast<const uint8_t* const volatile*>(itemDbMgrGlobalVa);
        if (!mgr) return false;
        const auto* rows = *reinterpret_cast<const uint8_t* const volatile*>(mgr + kItemDbMgrOffRowsPtr);
        const uint16_t count = *reinterpret_cast<const volatile uint16_t*>(mgr + kItemDbMgrOffRowCount);
        rowCountOut = static_cast<uint32_t>(count);
        if (!rows || count == 0u) return false;
        const uint32_t resolved = resolveVehicleStorageItemFromRows(rows, static_cast<uint32_t>(count), liveKey);
        storageItemOut = resolved;
        return resolved != 0u;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        storageItemOut = 0u;
        return false;
    }
}

bool resolveVehicleStorageItemFromItemDbGuarded(const mm::TargetImageMatch& target,
                                                uint32_t liveKey,
                                                uint32_t& storageItemOut,
                                                uint32_t& rowCountOut) noexcept {
    storageItemOut = 0u;
    rowCountOut    = 0u;
    if (!target.vehicleRegMatched || liveKey == 0u) return false;
    const uintptr_t mgrGlobalVa = target.vehicleRegVa(mm::kRvaItemDbMgr);
    if (mgrGlobalVa == 0u) return false;
    return resolveStorageItemFromItemDbSeh(mgrGlobalVa, liveKey, storageItemOut, rowCountOut);
}

bool applyDurableKeysEntitlementSeh(uintptr_t handleFnVa,
                                    uintptr_t keysObjFnVa,
                                    uintptr_t keysTblGlobalVa,
                                    uintptr_t keysTblSetFnVa,
                                    uintptr_t keysSetEntitledFnVa,
                                    const EntityHandle16& vehHandle,
                                    uint32_t& entityIdOut,
                                    uint32_t& flagsBeforeOut,
                                    uint32_t& flagsAfterOut) noexcept {
    entityIdOut    = 0u;
    flagsBeforeOut = 0u;
    flagsAfterOut  = 0u;
    __try {
        const auto handleToEnt     = reinterpret_cast<VehHandleToEntityFn>(handleFnVa);
        const auto idToKeysObj     = reinterpret_cast<VehIdToKeysObjFn>(keysObjFnVa);
        const auto keysTblSet      = reinterpret_cast<KeysEntitledSetFn>(keysTblSetFnVa);
        const auto keysSetEntitled = reinterpret_cast<KeysSetEntitledFn>(keysSetEntitledFnVa);

        EntityHandle16 hCopy = vehHandle;
        void* ent = handleToEnt(&hCopy);
        if (!ent) return false;

        const uint32_t entityId = *reinterpret_cast<const volatile uint32_t*>(
            reinterpret_cast<const uint8_t*>(ent) + kEntityOffPackedId);
        entityIdOut = entityId;
        if (entityId == 0u || (entityId & 0x1FFFFu) == 0x1FFFFu) return false;

        void* keysObj = idToKeysObj(entityId);
        if (!keysObj) return false;

        const auto* keysBytes = reinterpret_cast<const uint8_t*>(keysObj);
        flagsBeforeOut = *reinterpret_cast<const volatile uint32_t*>(keysBytes + 0x10u);

        const auto* tbl = *reinterpret_cast<const uint8_t* const volatile*>(keysTblGlobalVa);
        if (!tbl) return false;

        keysTblSet(entityId, 1u);
        keysSetEntitled(keysObj, entityId);

        flagsAfterOut = *reinterpret_cast<const volatile uint32_t*>(keysBytes + 0x10u);
        return (flagsAfterOut & kKeysEntitledBitMask) != 0u;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool applyDurableVehicleKeyEntitlementGuarded(const mm::TargetImageMatch& target,
                                              const EntityHandle16& vehHandle,
                                              uint32_t& entityIdOut,
                                              uint32_t& flagsBeforeOut,
                                              uint32_t& flagsAfterOut) noexcept {
    entityIdOut    = 0u;
    flagsBeforeOut = 0u;
    flagsAfterOut  = 0u;
    if (!target.vehicleDiagMatched || !target.vehicleRegMatched || !vehHandle.valid()) return false;
    const uintptr_t handleFnVa          = target.vehicleDiagVa(mm::kRvaVehHandleToEntity);
    const uintptr_t keysObjFnVa         = target.vehicleDiagVa(mm::kRvaVehIdToKeysObj);
    const uintptr_t keysTblGlobalVa     = target.vehicleRegVa(mm::kRvaKeysEntitledTable);
    const uintptr_t keysTblSetFnVa      = target.vehicleRegVa(mm::kRvaKeysEntitledSet);
    const uintptr_t keysSetEntitledFnVa = target.vehicleRegVa(mm::kRvaKeysSetEntitled);
    if (handleFnVa == 0u || keysObjFnVa == 0u || keysTblGlobalVa == 0u ||
        keysTblSetFnVa == 0u || keysSetEntitledFnVa == 0u) {
        return false;
    }
    return applyDurableKeysEntitlementSeh(handleFnVa, keysObjFnVa, keysTblGlobalVa,
                                          keysTblSetFnVa, keysSetEntitledFnVa, vehHandle,
                                          entityIdOut, flagsBeforeOut, flagsAfterOut);
}

bool queryItemDbRawKeysSeh(uintptr_t mgrGlobalVa,
                           uintptr_t arenaGlobalVa,
                           uint64_t modelHash,
                           uint32_t* rawKeysOut,
                           uint32_t maxKeys,
                           uint32_t& countOut) noexcept {
    countOut = 0u;
    __try {
        const auto* mgr = *reinterpret_cast<const uint8_t* const volatile*>(mgrGlobalVa);
        const uintptr_t arena = *reinterpret_cast<const volatile uintptr_t*>(arenaGlobalVa);
        if (!mgr || arena == 0u) return false;

        const uint32_t entryCount = *reinterpret_cast<const volatile uint32_t*>(mgr + 0x14u);
        const auto* offsets       = *reinterpret_cast<const uint32_t* const volatile*>(mgr + 0x18u);
        if (!offsets || entryCount == 0u || entryCount > 16384u) return false;

        const uint8_t* matchedEntry = nullptr;
        for (uint32_t i = 0u; i < entryCount; ++i) {
            const uint32_t rel = offsets[i];
            if (rel == 0u) continue;
            const uint8_t* entry = reinterpret_cast<const uint8_t*>(arena + static_cast<uintptr_t>(rel));
            const uint64_t key   = *reinterpret_cast<const volatile uint64_t*>(entry + 0x20u);
            if (key == modelHash) {
                matchedEntry = entry;
                break;
            }
        }
        if (!matchedEntry) return false;
        const uint8_t validByte = *reinterpret_cast<const volatile uint8_t*>(matchedEntry + 0x19u);
        if (validByte == 0u) return false;

        const uint32_t groupCount = *reinterpret_cast<const volatile uint32_t*>(matchedEntry + 0x44u);
        const auto* groups        = *reinterpret_cast<const uint8_t* const* const volatile*>(matchedEntry + 0x48u);
        if (!groups || groupCount == 0u) return false;

        const uint32_t gLim = (groupCount < 64u) ? groupCount : 64u;
        for (uint32_t g = 0u; g < gLim; ++g) {
            const uint8_t* grp = groups[g];
            if (!grp) continue;
            const uint32_t kCount = *reinterpret_cast<const volatile uint32_t*>(grp + 0x2Cu);
            const auto* kPtrs     = *reinterpret_cast<const uint8_t* const* const volatile*>(grp + 0x30u);
            if (!kPtrs || kCount == 0u) continue;
            const uint32_t kLim = (kCount < 256u) ? kCount : 256u;
            for (uint32_t k = 0u; k < kLim && countOut < maxKeys; ++k) {
                const uint8_t* kp = kPtrs[k];
                if (!kp) continue;
                const uint32_t itemKey = *reinterpret_cast<const volatile uint32_t*>(kp + 0x20u);
                if (itemKey != 0u) {
                    rawKeysOut[countOut++] = itemKey;
                }
            }
        }
        return countOut > 0u;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        countOut = 0u;
        return false;
    }
}

bool queryItemDbModelItemKeysGuarded(const mm::TargetImageMatch& target,
                                     uint64_t modelHash,
                                     std::vector<uint32_t>& keysOut) noexcept {
    keysOut.clear();
    if (!target.vehicleRegMatched || modelHash == 0u) return false;
    const uintptr_t mgrGlobalVa   = target.vehicleRegVa(mm::kRvaItemDbModelMgr);
    const uintptr_t arenaGlobalVa = target.vehicleRegVa(mm::kRvaItemDbArena);
    if (mgrGlobalVa == 0u || arenaGlobalVa == 0u) return false;

    uint32_t rawKeys[128]{};
    uint32_t rawCount = 0u;
    if (!queryItemDbRawKeysSeh(mgrGlobalVa, arenaGlobalVa, modelHash, rawKeys, 128u, rawCount)) {
        return false;
    }

    try {
        std::unordered_set<uint32_t> seen;
        keysOut.reserve(rawCount);
        for (uint32_t i = 0u; i < rawCount; ++i) {
            if (seen.insert(rawKeys[i]).second) {
                keysOut.push_back(rawKeys[i]);
            }
        }
        return !keysOut.empty();
    } catch (...) {
        keysOut.clear();
        return false;
    }
}

bool readFittedStorageModsRawSeh(uintptr_t handleFnVa,
                                 uintptr_t invCompFnVa,
                                 const EntityHandle16& vehHandle,
                                 uint32_t* rawStorageModsOut,
                                 uint32_t maxMods,
                                 uint32_t& countOut) noexcept {
    countOut = 0u;
    __try {
        const auto handleToEnt = reinterpret_cast<VehHandleToEntityFn>(handleFnVa);
        const auto idToInvComp = reinterpret_cast<VehIdToInvCompFn>(invCompFnVa);
        EntityHandle16 hCopy   = vehHandle;
        void* ent              = handleToEnt(&hCopy);
        if (!ent) return false;
        const uint32_t entityId = *reinterpret_cast<const volatile uint32_t*>(
            reinterpret_cast<const uint8_t*>(ent) + kEntityOffPackedId);
        if (entityId == 0u) return false;

        void* comp = idToInvComp(entityId);
        if (!comp) return false;
        const auto* compBytes = reinterpret_cast<const uint8_t*>(comp);
        const uint32_t count  = *reinterpret_cast<const volatile uint32_t*>(compBytes + 0x304u);
        const auto* ptrArray  = *reinterpret_cast<const uint8_t* const* const volatile*>(compBytes + 0x308u);
        if (!ptrArray || count == 0u) return true;

        // Exact 1.0.2.1 VEHICLE::_GET_INVENTORY_ITEMS_OF_VEHICLE chain (0x144AB1E5A..0x144AB1E65):
        //   desc = *(uint8_t* const*)(itemRec + 0x10), storageItem = *(uint32_t*)(desc + 0x10)
        // Reads the exact CInventory vehicleMod storage hashes directly with zero script-GC allocation.
        const uint32_t lim = (count < maxMods) ? count : maxMods;
        for (uint32_t i = 0u; i < lim; ++i) {
            const uint8_t* itemRec = ptrArray[i];
            if (!itemRec) continue;
            const uint8_t* desc = *reinterpret_cast<const uint8_t* const volatile*>(itemRec + 0x10u);
            if (!desc) continue;
            const uint32_t storKey = *reinterpret_cast<const volatile uint32_t*>(desc + 0x10u);
            if (storKey != 0u) {
                rawStorageModsOut[countOut++] = storKey;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        countOut = 0u;
        return false;
    }
}

bool readFittedVehicleStorageModsGuarded(const mm::TargetImageMatch& target,
                                         const EntityHandle16& vehHandle,
                                         std::vector<uint32_t>& storageModsOut) noexcept {
    storageModsOut.clear();
    if (!target.vehicleDiagMatched || !target.vehicleRegMatched || !vehHandle.valid()) return false;
    const uintptr_t handleFnVa  = target.vehicleDiagVa(mm::kRvaVehHandleToEntity);
    const uintptr_t invCompFnVa = target.vehicleRegVa(mm::kRvaVehIdToInvComp);
    if (handleFnVa == 0u || invCompFnVa == 0u) return false;

    uint32_t rawMods[kVehicleRegMaxMods]{};
    uint32_t rawCount = 0u;
    if (!readFittedStorageModsRawSeh(handleFnVa, invCompFnVa, vehHandle, rawMods,
                                     static_cast<uint32_t>(kVehicleRegMaxMods), rawCount)) {
        return false;
    }

    try {
        std::unordered_set<uint32_t> seen;
        storageModsOut.reserve(rawCount);
        for (uint32_t i = 0u; i < rawCount; ++i) {
            if (seen.insert(rawMods[i]).second) {
                storageModsOut.push_back(rawMods[i]);
            }
        }
        return true;
    } catch (...) {
        storageModsOut.clear();
        return false;
    }
}

const char* phaseName(VehicleRegPhase p) noexcept {
    switch (p) {
    case VehicleRegPhase::Idle:           return "Idle";
    case VehicleRegPhase::AddingVehicle:  return "AddingVehicle";
    case VehicleRegPhase::WritingMeta:    return "WritingMeta";
    case VehicleRegPhase::AddingChildren: return "AddingChildren";
    case VehicleRegPhase::Completed:      return "Completed";
    case VehicleRegPhase::Failed:         return "Failed";
    default:                              return "Unknown";
    }
}

std::string formatMetaWordsLine(const char* label, const std::array<uint32_t, 13u>& w) {
    char buf[384]{};
    const char* ownerLbl = labelKnownVehicleHash(w[2u]);
    std::snprintf(buf, sizeof(buf),
                  "%s: f8=0x%08X slot_fC=0x%08X owner_f10=0x%08X(%s) instId_f14=0x%08X "
                  "f18=0x%08X f1C=0x%08X stateId_f20=0x%08X flags_f24=0x%08X f28=0x%08X dmg_f2C=0x%08X "
                  "variant_f30=0x%08X radio_f34=0x%08X b38=0x%02X",
                  label,
                  w[0u], w[1u], w[2u], ownerLbl ? ownerLbl : "?",
                  w[3u], w[4u], w[5u], w[6u], w[7u], w[8u], w[9u], w[10u], w[11u],
                  static_cast<unsigned>(w[12u] & 0xFFu));
    return buf;
}

}  // namespace

bool isSupportedRoadVehicleClass(int32_t vehClass) noexcept {
    if (vehClass < 0) return false;
    // Reject boats (14), helicopters (15), planes (16), emergency/police (18), military (19), and trains (21).
    if (vehClass == 14 || vehClass == 15 || vehClass == 16 ||
        vehClass == 18 || vehClass == 19 || vehClass == 21) {
        return false;
    }
    return true;
}

bool isExclusiveStoryInstId(uint32_t instId) noexcept {
    if (instId == 0u) return false;
    for (uint32_t id : kExclusiveStoryInstIds) {
        if (id == instId) return true;
    }
    return false;
}

bool isLockedTrackerMod(uint32_t modItemHash) noexcept {
    return modItemHash == kTrackerModLockedA || modItemHash == kTrackerModLockedB;
}

bool isSupportedOwnerCharHash(uint32_t charHash) noexcept {
    return charHash == kCharHashJason || charHash == kCharHashLucia;
}

StoredStateReuseDecision resolveLiveStoredVehicleStateV5(const VehicleInfoSnapshot& snap,
                                                         uint32_t liveVehicleKey) {
    StoredStateReuseDecision out{};
    std::unordered_set<uint32_t> referencedStateIds;
    for (const auto& n : snap.vehicleStorageNodes) {
        if (n.hasVehMeta && n.vehMetaWords[6u] != 0u) {
            referencedStateIds.insert(n.vehMetaWords[6u]);
        }
    }
    for (const auto& n : snap.propertyGarageNodes) {
        if (n.hasVehMeta && n.vehMetaWords[6u] != 0u) {
            referencedStateIds.insert(n.vehMetaWords[6u]);
        }
    }

    uint32_t matchedStateId = 0u;
    for (const auto& e : snap.storedEntries) {
        if (e.detailedActive) {
            ++out.detailedActiveCount;
        }
        if (!snap.structs.hasEntityFieldF8 || snap.structs.entityFieldF8 == 0u || liveVehicleKey == 0u) {
            continue;
        }
        if (e.stateId == 0u) continue;
        if (e.entityFieldF8 != snap.structs.entityFieldF8) continue;
        if (e.itemKey18 != liveVehicleKey) continue;
        if (referencedStateIds.find(e.stateId) != referencedStateIds.end()) {
            out.alreadyReferenced = true;
            if (out.referencedStateId == 0u) out.referencedStateId = e.stateId;
            continue;
        }
        ++out.matchCount;
        matchedStateId = e.stateId;
    }

    if (out.alreadyReferenced) {
        out.stateId = 0u;
        out.reused  = false;
        char buf[192]{};
        std::snprintf(buf, sizeof(buf),
                      "Refused: StoredVehicleState 0x%08X matching entF8=0x%04X itemKey=0x%08X is already referenced by an inventory vehicle",
                      out.referencedStateId, static_cast<unsigned>(snap.structs.entityFieldF8), liveVehicleKey);
        out.detail = buf;
    } else if (out.matchCount == 1u) {
        out.stateId = matchedStateId;
        out.reused  = true;
        char buf[128]{};
        std::snprintf(buf, sizeof(buf),
                      "Reusing unique unreferenced live StoredVehicleState 0x%08X (entF8=0x%04X itemKey=0x%08X)",
                      matchedStateId, static_cast<unsigned>(snap.structs.entityFieldF8), liveVehicleKey);
        out.detail = buf;
    } else if (out.matchCount > 1u) {
        out.ambiguous = true;
        char buf[160]{};
        std::snprintf(buf, sizeof(buf),
                      "Refused: %u unreferenced StoredVehicleState entries matched entF8=0x%04X itemKey=0x%08X (ambiguous twin)",
                      out.matchCount, static_cast<unsigned>(snap.structs.entityFieldF8), liveVehicleKey);
        out.detail = buf;
    } else {
        out.detail = "No unreferenced live StoredVehicleState matched; will call _ADD_VEHICLE_TO_STORED_STATES(veh, true)";
    }
    return out;
}

bool checkActivePersonalOccupancyV5(const PersonalVehicleSlotState& tree,
                                    uint32_t activeCharHash,
                                    uint32_t targetVehInstId,
                                    std::string& reasonOut) {
    reasonOut.clear();
    if (activeCharHash == 0u) {
        reasonOut = "Refused: active character hash is zero";
        return false;
    }
    for (const auto& s : tree.slots) {
        if (!s.found || !s.hasVehMeta) continue;
        if (s.vehOwnerChar() != activeCharHash) continue;
        const uint32_t existingInst = s.vehInstId();
        if (targetVehInstId != 0u && existingInst == targetVehInstId) {
            continue;  // Idempotent re-register of the exact same active personal vehicle
        }
        char buf[256]{};
        std::snprintf(buf, sizeof(buf),
                      "Refused: active character already has a personal car in %s (inst=0x%08X). "
                      "Park your current personal car in a garage first (v5 does not auto-evict), then register",
                      personalVehicleSlotName(s.slotHash), existingInst);
        reasonOut = buf;
        return false;
    }
    return true;
}

bool hasInstIdInPropertyTree(const VehicleInfoSnapshot& snap, uint32_t vehInstId) noexcept {
    if (vehInstId == 0u) return false;
    for (const auto& n : snap.propertyGarageNodes) {
        if (n.hasVehMeta && n.vehMetaWords[3u] == vehInstId) {
            return true;
        }
    }
    return false;
}

bool verifyMidFlightCharHashV5(bool queryOk,
                               uint32_t liveCharHash,
                               uint32_t expectedCharHash,
                               std::string& reasonOut) {
    reasonOut.clear();
    if (!queryOk || liveCharHash == 0u) {
        reasonOut = "Could not reconfirm active character mid-registration — failed closed";
        return false;
    }
    if (liveCharHash != expectedCharHash) {
        reasonOut = "Active character changed mid-registration — failed closed";
        return false;
    }
    return true;
}

bool evaluateReusedStoredStateUpgradeV5(uint32_t stateId,
                                        bool setDetailedOk,
                                        std::string& reasonOut) {
    reasonOut.clear();
    if (stateId == 0u || !setDetailedOk) {
        char buf[160]{};
        std::snprintf(buf, sizeof(buf),
                      "VEHICLE::_SET_DETAILED_STORED_VEHICLE_STATE(0x%08X, true) returned false — failed closed",
                      stateId);
        reasonOut = buf;
        return false;
    }
    return true;
}

bool evaluatePostBindAndOwnerGateV5(bool bindApplied,
                                    bool readbackOk,
                                    uint32_t expectedInvId,
                                    uint64_t expectedRawLo,
                                    uint64_t expectedRawHi,
                                    uint32_t gotInvId,
                                    uint64_t gotRawLo,
                                    uint64_t gotRawHi,
                                    bool setEntityOwnerOk,
                                    bool& verifiedOut,
                                    std::string& reasonOut) {
    verifiedOut = false;
    reasonOut.clear();
    if (!bindApplied) {
        reasonOut = "INVENTORY::_SET_ITEM_FOR_ENTITY failed — failing closed";
        return false;
    }
    if (!readbackOk) {
        reasonOut = "Entity item bind readback (_GET_INFO_FOR_ITEM_ON_ENTITY) failed — failing closed";
        return false;
    }
    verifiedOut = (gotInvId == expectedInvId && gotRawLo == expectedRawLo && gotRawHi == expectedRawHi);
    if (!verifiedOut) {
        char buf[224]{};
        std::snprintf(buf, sizeof(buf),
                      "Entity item bind readback mismatch (got inv=0x%08X guid=0x%016llX:%016llX, expected inv=0x%08X guid=0x%016llX:%016llX) — failing closed",
                      gotInvId,
                      static_cast<unsigned long long>(gotRawLo),
                      static_cast<unsigned long long>(gotRawHi),
                      expectedInvId,
                      static_cast<unsigned long long>(expectedRawLo),
                      static_cast<unsigned long long>(expectedRawHi));
        reasonOut = buf;
        return false;
    }
    if (!setEntityOwnerOk) {
        reasonOut = "ENTITY::_SET_ENTITY_OWNER(veh, playerPed) failed — failing closed";
        return false;
    }
    return true;
}

bool canCompleteVehicleRegV5(const VehicleRegSession& session) noexcept {
    return session.vehMetaWritten &&
           session.entityBindApplied &&
           session.entityBindVerified &&
           session.setEntityOwnerOk;
}

uint32_t mintUniqueVehicleInstId(uint64_t modelHash,
                                 uint64_t seedTick,
                                 const std::vector<uint32_t>& usedInstIds) noexcept {
    // Deterministic 32-bit FNV-1a mix; guarantees non-zero, non-exclusive, and collision-free against usedInstIds.
    uint32_t h = 2166136261u;
    const uint64_t mixA = modelHash ^ 0x9E3779B97F4A7C15ull;
    const uint64_t mixB = seedTick ^ (seedTick >> 17u);
    for (int i = 0; i < 8; ++i) {
        h ^= static_cast<uint32_t>((mixA >> (i * 8)) & 0xFFu);
        h *= 16777619u;
    }
    for (int i = 0; i < 8; ++i) {
        h ^= static_cast<uint32_t>((mixB >> (i * 8)) & 0xFFu);
        h *= 16777619u;
    }
    if (h == 0u) h = 0x10000001u;

    for (uint32_t step = 0u; step < 4096u; ++step) {
        const uint32_t cand = (h + step != 0u) ? (h + step) : 0x10000001u;
        if (isExclusiveStoryInstId(cand)) continue;
        bool collision = false;
        for (uint32_t existing : usedInstIds) {
            if (existing == cand) {
                collision = true;
                break;
            }
        }
        if (!collision) return cand;
    }
    return 0u;
}

std::array<uint32_t, 13u> buildPersonalVehicleMetaWords(
    uint32_t ownerCharHash,
    uint32_t vehInstanceId,
    uint32_t storedStateId,
    uint32_t variantDecor,
    uint32_t radioStationHash,
    bool radioIsOn,
    bool personalDecorFlag32,
    bool hasExistingMeta,
    const std::array<uint32_t, 13u>& existingMetaWords,
    bool setTagGateFlag64) noexcept {
    std::array<uint32_t, 13u> out{};
    out[0u] = 0u;                 // +0x08 f_8
    out[1u] = 0u;                 // +0x0C f_C (0 for personal vehicles; non-zero exclusive only)
    out[2u] = ownerCharHash;      // +0x10 f_10 (player_jason / player_lucia)
    out[3u] = vehInstanceId;      // +0x14 f_14 (paired with decor 0x45EEBD7D)
    // Verified 1.0.2.1 gamemodes.story000.cs:L150490-L150600 & shared.cs:L116632-L116647:
    // fresh registration writes 0 into f_18/f_1C; updates preserve existing node values.
    out[4u] = hasExistingMeta ? existingMetaWords[4u] : 0u;  // +0x18 f_18
    out[5u] = hasExistingMeta ? existingMetaWords[5u] : 0u;  // +0x1C f_1C
    out[6u] = storedStateId;      // +0x20 f_20 (StoredVehicleState ID from _ADD_VEHICLE_TO_STORED_STATES(veh, true))

    uint32_t flags = hasExistingMeta ? existingMetaWords[7u] : 0u;
    flags &= ~(kVehMetaFlagSpawned | kVehMetaFlagClear16384 | kVehMetaFlagTagGate);
    flags |= kVehMetaFlagStoredPersonal;
    if (personalDecorFlag32) flags |= kVehMetaFlagPersonalDecor;
    else                     flags &= ~kVehMetaFlagPersonalDecor;
    if (radioIsOn)           flags |= kVehMetaFlagRadioOn;
    else                     flags &= ~kVehMetaFlagRadioOn;
    if (setTagGateFlag64)    flags |= kVehMetaFlagTagGate;
    else                     flags &= ~kVehMetaFlagTagGate;
    out[7u] = flags;              // +0x24 f_24

    out[8u]  = 0u;                // +0x28 f_28
    out[9u]  = 0u;                // +0x2C f_2C (repair/damage value; 0 when healthy)
    out[10u] = variantDecor;      // +0x30 f_30 (decor 0x8966D371)
    out[11u] = radioStationHash;  // +0x34 (script f_38 cross-wired to native +0x34 via 0x05810190)
    out[12u] = 0x00000001u;       // +0x38 (script f_34 byte 0x01 cross-wired to native +0x38 via 0x05810180)
    return out;
}

uint32_t resolveVehicleStorageItemFromRows(const uint8_t* rows,
                                           uint32_t rowCount,
                                           uint32_t liveKey) noexcept {
    if (!rows || rowCount == 0u || rowCount > 65535u || liveKey == 0u) return 0u;
    for (uint32_t i = 0u; i < rowCount; ++i) {
        const uint8_t* row = rows + static_cast<std::size_t>(i) * kItemDbRowStride;
        const uint32_t classHash = *reinterpret_cast<const uint32_t*>(row + kItemDbRowOffClassHash);
        if (classHash != kItemClassVehicle) continue;
        const uint32_t rowLiveKey = *reinterpret_cast<const uint32_t*>(row + kItemDbRowOffLiveKey);
        if (rowLiveKey != liveKey) continue;
        const uint32_t storageItem = *reinterpret_cast<const uint32_t*>(row + kItemDbRowOffItemHash);
        if (storageItem != 0u) {
            return storageItem;
        }
    }
    return 0u;
}

uint32_t selectVerifiedVehicleStorageItem(uint32_t itemDbStorageItem,
                                          uint32_t diagnosticItemVariant,
                                          const char*& sourceOut) noexcept {
    (void)diagnosticItemVariant;
    if (itemDbStorageItem != 0u) {
        sourceOut = "itemdb_0x0ABB75A0";
        return itemDbStorageItem;
    }
    sourceOut = "none_failed_closed";
    return 0u;
}

uint32_t choosePersonalVehicleTargetSlotV4(const PersonalVehicleSlotState& tree,
                                           const std::vector<uint32_t>& declaredPersonalSlots,
                                           uint32_t vehInstId,
                                           SlotSelectionResult& resultOut) {
    resultOut = {};

    if (vehInstId != 0u && isExclusiveStoryInstId(vehInstId)) {
        resultOut.blockedExclusive = true;
        resultOut.detail           = "Refused: vehicle has a protected story/exclusive instance ID";
        return 0u;
    }

    if (vehInstId != 0u && tree.hasInstIdInOtherContainers(vehInstId)) {
        resultOut.blockedOtherContainer = true;
        resultOut.detail                = "Refused: vehicle is already stored in a garage, exclusive, or Lucia slot";
        return 0u;
    }

    // Build ordered, deduplicated list of modifiable declared slots (strictly excluding slotid_vehicle_1).
    // Strictly fail closed if ItemDB declared-slot enumeration returned no modifiable slots (never hardcode a fallback).
    std::vector<uint32_t> candidates;
    std::unordered_set<uint32_t> seen;
    for (uint32_t s : declaredPersonalSlots) {
        if (isModifiablePersonalVehicleSlot(s) && seen.insert(s).second) {
            candidates.push_back(s);
        }
    }
    if (candidates.empty()) {
        resultOut.noDeclaredSlots = true;
        resultOut.detail = "Refused: ItemDB declared-slot enumeration for vehicle_storage_personal returned no modifiable slots — failing closed";
        return 0u;
    }
    resultOut.candidateSlotCount = static_cast<uint32_t>(candidates.size());

    // Pass 1: reuse an existing modifiable slot ONLY on exact non-zero vehInstId match (never by itemHash alone).
    if (vehInstId != 0u) {
        const PersonalVehicleSlotEntry* existing = tree.findModifiableByInstId(vehInstId);
        if (existing) {
            resultOut.targetSlotHash = existing->slotHash;
            resultOut.reusedExisting = true;
            resultOut.detail         = std::string("Reusing existing personal slot ") +
                                       personalVehicleSlotName(existing->slotHash) + " by matching instId";
            return existing->slotHash;
        }
    }

    // Pass 2: pick the first free declared modifiable slot; never overwrite or evict an occupied slot.
    uint32_t firstFree = 0u;
    for (uint32_t slotHash : candidates) {
        const PersonalVehicleSlotEntry* s = tree.findSlot(slotHash);
        if (!s || !s->found) {
            if (firstFree == 0u) firstFree = slotHash;
        } else {
            ++resultOut.occupiedSlotCount;
            if (s->isDeadZeroMeta()) {
                ++resultOut.deadZeroMetaCount;
            }
        }
    }

    if (firstFree != 0u) {
        resultOut.targetSlotHash = firstFree;
        resultOut.detail         = std::string("Selected free declared slot ") + personalVehicleSlotName(firstFree);
        return firstFree;
    }

    // Pass 3: fail closed — NEVER evict an existing car automatically.
    resultOut.allSlotsFull = true;
    char buf[192]{};
    if (resultOut.deadZeroMetaCount > 0u) {
        std::snprintf(buf, sizeof(buf),
                      "All %u personal vehicle slots are occupied (%u are dead zero-vehMeta leftovers) — failed closed, nothing deleted",
                      resultOut.candidateSlotCount, resultOut.deadZeroMetaCount);
    } else {
        std::snprintf(buf, sizeof(buf),
                      "All %u personal vehicle slots are occupied — failed closed, nothing deleted",
                      resultOut.candidateSlotCount);
    }
    resultOut.detail = buf;
    return 0u;
}

std::vector<VehicleModSlotPair> buildStorageModSlotPairs(
    const std::vector<uint32_t>& storageItems,
    const std::function<bool(uint32_t, uint32_t&)>& resolveDefaultSlot,
    uint32_t* resolvedTrunkItemOut) {
    if (resolvedTrunkItemOut) *resolvedTrunkItemOut = 0u;
    std::vector<VehicleModSlotPair> out;
    if (!resolveDefaultSlot || storageItems.empty()) return out;

    std::unordered_set<uint32_t> usedSlots;
    usedSlots.insert(kVehSlotTracker);

    for (uint32_t itemHash : storageItems) {
        if (itemHash == 0u) continue;
        uint32_t slotHash = 0u;
        if (!resolveDefaultSlot(itemHash, slotHash)) continue;
        if (slotHash == 0u || slotHash == kSlotIdNone) continue;
        if (slotHash == kSlotIdTrunk) {
            if (resolvedTrunkItemOut && *resolvedTrunkItemOut == 0u) {
                *resolvedTrunkItemOut = itemHash;
            }
            continue;
        }
        if (!usedSlots.insert(slotHash).second) continue;
        VehicleModSlotPair pair{};
        pair.itemHash = itemHash;
        pair.slotHash = slotHash;
        out.push_back(pair);
        if (out.size() >= kVehicleRegMaxMods) break;
    }
    return out;
}

uint32_t pickVehicleCatalogItem(uint32_t currentVehItem,
                                const std::vector<uint32_t>& itemDbCandidates,
                                uint64_t expectedModelHash,
                                const std::function<bool(uint32_t, uint64_t&)>& lookupModelFromItem) {
    if (expectedModelHash == 0u || !lookupModelFromItem) return 0u;

    if (currentVehItem != 0u) {
        uint64_t resolvedModel = 0u;
        if (lookupModelFromItem(currentVehItem, resolvedModel) && resolvedModel == expectedModelHash) {
            return currentVehItem;
        }
    }

    for (uint32_t cand : itemDbCandidates) {
        if (cand == 0u) continue;
        uint64_t resolvedModel = 0u;
        if (lookupModelFromItem(cand, resolvedModel) && resolvedModel == expectedModelHash) {
            return cand;
        }
    }
    return 0u;
}

VehicleRegStepPlan planVehicleRegStep(const PersonalVehicleSlotState& tree,
                                      const VehicleRegSession& session) {
    VehicleRegStepPlan plan{};
    plan.targetSlotHash = session.targetSlotHash;
    if (!tree.inventoryLoaded || !tree.personalFound || !tree.personalGuidValid()) {
        plan.failed = true;
        plan.reason = "vehicle_storage_personal container not found in local player inventory";
        return plan;
    }
    if (session.targetItemHash == 0u) {
        plan.failed = true;
        plan.reason = "target vehicle storage item hash is zero";
        return plan;
    }
    if (session.vehInstanceId == 0u || session.storedStateId == 0u) {
        plan.failed = true;
        plan.reason = "vehicle instance ID or stored state ID is zero — refusing to write dead zero-vehMeta record";
        return plan;
    }
    if (!isModifiablePersonalVehicleSlot(session.targetSlotHash)) {
        plan.failed = true;
        plan.reason = "target personal vehicle slot is invalid or protected (slotid_vehicle_1 is never modified)";
        return plan;
    }

    const PersonalVehicleSlotEntry* slot = tree.findSlot(session.targetSlotHash);
    const char* slotName = personalVehicleSlotName(session.targetSlotHash);

    // Phase 1: target slot is empty -> add our resolved ItemDB storage vehicle item.
    if (!slot || !slot->found) {
        if (!session.addVehSubmitted) {
            plan.submitAddVehicle = true;
        }
        return plan;
    }

    // Safety guard: NEVER remove or overwrite a slot occupied by a DIFFERENT car!
    if (slot->itemHash != session.targetItemHash) {
        plan.failed = true;
        plan.reason = std::string(slotName) + " is occupied by a different vehicle item — failed closed, nothing deleted";
        return plan;
    }
    const uint32_t existingInst = slot->vehInstId();
    if (existingInst != 0u && existingInst != session.vehInstanceId) {
        plan.failed = true;
        plan.reason = std::string(slotName) + " holds another vehicle instance of the same model — failed closed";
        return plan;
    }

    if (!slot->guidValid()) {
        return plan;
    }

    // Phase 2: write verified inline CInventoryVehicleItemData (+0x48) BEFORE adding children so the subsequent
    // real CInventory child transaction commits through 0x00DAABA0 -> 0x00DAACB0 and fires the dirty signal.
    if (!session.vehMetaWritten) {
        plan.writeVehMeta = true;
        return plan;
    }

    // Phase 3: ensure slotid_trunk + fitted storage mods exist under the materialized vehicle node.
    const bool hasTrunk = slot->hasChildSlot(kSlotIdTrunk);
    if (!hasTrunk && !session.trunkSubmitted) {
        plan.submitAddTrunk = true;
    }

    bool anyModMissing = false;
    for (size_t i = 0u; i < session.mods.size(); ++i) {
        const auto& m = session.mods[i];
        if (m.itemHash == 0u || m.slotHash == 0u || m.slotHash == kSlotIdTrunk) continue;
        if (slot->hasChildSlot(m.slotHash)) continue;
        anyModMissing = true;
        if (!m.submitted) {
            plan.submitModIndices.push_back(i);
        }
    }

    if (hasTrunk && !anyModMissing) {
        plan.finished = true;
        plan.reason   = std::string(slotName) + " materialized with inline vehMeta, trunk, and fitted mods";
        return plan;
    }

    if (hasTrunk && plan.submitModIndices.empty() && session.modsSubmittedCount >= session.mods.size()) {
        plan.finished = true;
        plan.reason   = std::string(slotName) + " materialized with inline vehMeta and all mod transactions submitted";
    }
    return plan;
}

std::string formatVehicleRegReport(const VehicleRegSession& s) {
    std::ostringstream ss;
    char buf[256];

    ss << "Kuro MDRenu Experimental Vehicle Registration Report (v0.2.1 DevMode, v5.1)\n";
    ss << "path=NativeV51 phase=" << phaseName(s.phase)
       << " startedMs=" << s.startedAtMs
       << " lastStepMs=" << s.lastStepAtMs << "\n";
    ss << "summary=" << s.summary << "\n";

    const char* charLbl = labelKnownVehicleHash(s.activeCharHash);
    std::snprintf(buf, sizeof(buf),
                  "vehHandle=0x%016llX:%016llX playerPed=0x%016llX:%016llX playerInvId=0x%08X entityId=0x%08X model=0x%016llX class=%d\n",
                  static_cast<unsigned long long>(s.vehHandle.lo),
                  static_cast<unsigned long long>(s.vehHandle.hi),
                  static_cast<unsigned long long>(s.playerPed.lo),
                  static_cast<unsigned long long>(s.playerPed.hi),
                  s.playerInvId,
                  s.entityId,
                  static_cast<unsigned long long>(s.modelHash),
                  s.vehClass);
    ss << buf;

    std::snprintf(buf, sizeof(buf),
                  "activeChar=0x%08X(%s) instId=0x%08X(minted=%d) variant=0x%08X radioOn=%d radioStation=0x%08X "
                  "tagFlag64=%d persistentVehCount=%u detailedActiveCount=%u/50\n",
                  s.activeCharHash,
                  charLbl ? charLbl : "unknown",
                  s.vehInstanceId,
                  s.instIdMinted ? 1 : 0,
                  s.variantDecor,
                  s.radioIsOn ? 1 : 0,
                  s.radioStation,
                  s.vehMetaTagFlag64 ? 1 : 0,
                  s.persistentVehCount,
                  s.detailedActiveCount);
    ss << buf;

    std::snprintf(buf, sizeof(buf),
                  "currentVehItem=0x%08X itemVariant=0x%08X liveVehicleKey=0x%08X resolvedStorageItem=0x%08X(%s) "
                  "itemDbRows=%u targetSlot=0x%08X(%s,reused=%d) storedStateId=0x%08X(reused=%d,setDetailed=%d)\n",
                  s.currentVehItem, s.itemVariant, s.liveVehicleKey, s.targetItemHash,
                  s.storageItemSource.empty() ? "none" : s.storageItemSource.c_str(),
                  s.itemDbRowCount, s.targetSlotHash, personalVehicleSlotName(s.targetSlotHash),
                  s.reusedExistingSlot ? 1 : 0,
                  s.storedStateId,
                  s.storedStateReused ? 1 : 0,
                  s.setDetailedStateOk ? 1 : 0);
    ss << buf;

    ss << "declaredPersonalSlots(" << s.declaredPersonalSlots.size() << "):";
    for (uint32_t sl : s.declaredPersonalSlots) {
        std::snprintf(buf, sizeof(buf), " 0x%08X(%s)", sl, personalVehicleSlotName(sl));
        ss << buf;
    }
    ss << "\n";

    ss << "itemDbCandidates(" << s.itemDbCandidates.size() << "):";
    for (uint32_t k : s.itemDbCandidates) {
        std::snprintf(buf, sizeof(buf), " 0x%08X", k);
        ss << buf;
    }
    ss << "\n";

    std::snprintf(buf, sizeof(buf),
                  "tracker: before=0x%08X after=0x%08X removeCalled=%d stillPresent=%d decorCleared=%d hotwireCleared=%d\n",
                  s.trackerModBefore, s.trackerModAfter,
                  s.trackerRemoveCalled ? 1 : 0,
                  s.trackerStillPresent ? 1 : 0,
                  s.trackerDecorCleared ? 1 : 0,
                  s.hotwireCleared ? 1 : 0);
    ss << buf;

    std::snprintf(buf, sizeof(buf),
                  "nativeFlags: setStolen=%d setOwned=%d trackPos=%d transport48=%d transport77=%d(wasSet=%d) "
                  "personalDecor05C88851=%d setEntityOwner=%d keysEntitled=%d keysFlags=0x%08X->0x%08X\n",
                  s.setStolenOk ? 1 : 0,
                  s.setOwnedOk ? 1 : 0,
                  s.trackPosOk ? 1 : 0,
                  s.transportFlag48Ok ? 1 : 0,
                  s.transportFlag77Ok ? 1 : 0,
                  s.transportFlag77WasSet ? 1 : 0,
                  s.personalFlagDecorOk ? 1 : 0,
                  s.setEntityOwnerOk ? 1 : 0,
                  s.keysEntitledApplied ? 1 : 0,
                  s.keysFlagsBefore,
                  s.keysFlagsAfter);
    ss << buf;

    std::snprintf(buf, sizeof(buf),
                  "entityBind(INVENTORY::_SET_ITEM_FOR_ENTITY 0x9B10D2F10DC7C11E): attempted=%d applied=%d verified=%d comp=0x%llX "
                  "readbackInvId=0x%08X readbackRawGuid=0x%016llX:%016llX committedByte44=0x%02X\n",
                  s.entityBindAttempted ? 1 : 0,
                  s.entityBindApplied ? 1 : 0,
                  s.entityBindVerified ? 1 : 0,
                  static_cast<unsigned long long>(s.bindCompPtr),
                  s.bindReadbackInvId,
                  static_cast<unsigned long long>(s.bindReadbackRawLo),
                  static_cast<unsigned long long>(s.bindReadbackRawHi),
                  static_cast<unsigned>(s.committedByte44));
    ss << buf;

    std::snprintf(buf, sizeof(buf),
                  "inventoryTx: addVehSubmitted=%d addVehTx=0x%08X vehMetaWritten=%d dirtyTxAfterMeta=%d "
                  "trunkItem=0x%08X(fromVeh=%d) trunkSubmitted=%d trunkTx=0x%08X "
                  "modsSubmitted=%u/%zu finalGuid=0x%016llX:%016llX\n",
                  s.addVehSubmitted ? 1 : 0, s.addVehTxId,
                  s.vehMetaWritten ? 1 : 0,
                  s.dirtyTxAfterMeta ? 1 : 0,
                  s.resolvedTrunkItem, s.trunkItemFromVehicle ? 1 : 0,
                  s.trunkSubmitted ? 1 : 0, s.trunkTxId,
                  s.modsSubmittedCount, s.mods.size(),
                  static_cast<unsigned long long>(s.finalVehGuidLo),
                  static_cast<unsigned long long>(s.finalVehGuidHi));
    ss << buf;

    ss << formatMetaWordsLine("plannedVehMeta(+0x48)", s.plannedVehMeta) << "\n";
    if (s.vehMetaWritten) {
        ss << formatMetaWordsLine("readbackVehMeta(+0x48)", s.writtenVehMeta) << "\n";
    }

    if (!s.mods.empty()) {
        ss << "\n[Fitted Mods]\n";
        for (const auto& m : s.mods) {
            std::snprintf(buf, sizeof(buf),
                          "  item=0x%08X slot=0x%08X submitted=%d tx=0x%08X\n",
                          m.itemHash, m.slotHash, m.submitted ? 1 : 0, m.txId);
            ss << buf;
        }
    }

    if (s.hasBeforeSnap) {
        ss << "\n================ BEFORE SNAPSHOT ================\n";
        ss << formatVehicleInfoReport(s.beforeSnap);
    }
    if (s.hasAfterSnap) {
        ss << "\n================ AFTER SNAPSHOT ================\n";
        ss << formatVehicleInfoReport(s.afterSnap);
    }
    return ss.str();
}

bool writeVehicleRegFile(const std::filesystem::path& pluginDir,
                         const VehicleRegSession& session,
                         std::string& filenameOut) {
    static std::atomic<uint32_t> g_nativeRegSeq{0u};
    filenameOut.clear();
    SYSTEMTIME st{};
    GetLocalTime(&st);
    const uint32_t seq = g_nativeRegSeq.fetch_add(1u) + 1u;
    char nameBuf[128];
    std::snprintf(nameBuf, sizeof(nameBuf),
                  "KuroVehicleReg_NativeV51_%04u%02u%02u_%02u%02u%02u_%03u_r%u.txt",
                  static_cast<unsigned>(st.wYear),
                  static_cast<unsigned>(st.wMonth),
                  static_cast<unsigned>(st.wDay),
                  static_cast<unsigned>(st.wHour),
                  static_cast<unsigned>(st.wMinute),
                  static_cast<unsigned>(st.wSecond),
                  static_cast<unsigned>(st.wMilliseconds),
                  seq);
    filenameOut = nameBuf;
    const std::filesystem::path outPath = pluginDir / nameBuf;
    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    const std::string body = formatVehicleRegReport(session);
    out.write(body.data(), static_cast<std::streamsize>(body.size()));
    return out.good();
}

VehicleRegController::VehicleRegController(const vise_host_api_v1* rawHost) noexcept
    : host_(rawHost) {}

bool VehicleRegController::resolveExact(const char* name, uint64_t expectedHash) const noexcept {
    if (!host_.has_natives() || !name) return false;
    uint64_t resolved = 0u;
    const vise_status_t st = host_.resolve_native_name(name, &resolved);
    if (st == VISE_OK) return resolved == expectedHash;
    return st == VISE_ERR_NOT_FOUND;
}

void VehicleRegController::ensureProbed() noexcept {
    if (probed_ || !host_.has_natives()) return;
    probed_ = true;

    caps_.setIsStolen         = resolveExact("VEHICLE::SET_VEHICLE_IS_STOLEN",                     kNatVehSetIsStolen);
    caps_.setHasBeenOwned     = resolveExact("VEHICLE::SET_VEHICLE_HAS_BEEN_OWNED_BY_PLAYER",      kNatVehSetHasBeenOwnedByPlayer);
    caps_.addToStoredStates   = resolveExact("VEHICLE::_ADD_VEHICLE_TO_STORED_STATES",             kNatVehAddToStoredStates);
    caps_.getModelFromItem    = resolveExact("VEHICLE::_GET_VEHICLE_MODEL_FROM_ITEM",              kNatVehGetModelFromItem);
    caps_.getModItemSlot      = resolveExact("VEHICLE::_GET_VEHICLE_MOD_ITEM_SLOT",                kNatVehGetModItemSlot);
    caps_.getCurrentVehItem   = resolveExact("VEHICLE::_GET_CURRENT_VEHICLE_ITEM",                 kNatVehGetCurrentVehicleItem);
    caps_.getItemVariant      = resolveExact("VEHICLE::_GET_ITEM_VARIANT",                         kNatVehGetItemVariant);
    caps_.getCurModInSlot     = resolveExact("VEHICLE::_GET_CURRENT_MOD_ITEM_IN_SLOT_ON_VEHICLE",  kNatVehGetCurrentModInSlot);
    caps_.removeModItem       = resolveExact("VEHICLE::_REMOVE_MOD_ITEM_FROM_VEHICLE",             kNatVehRemoveModItem);
    caps_.setNeedsHotwired    = resolveExact("VEHICLE::SET_VEHICLE_NEEDS_TO_BE_HOTWIRED",          kNatVehSetNeedsHotwired);
    caps_.getDefaultItemSlot  = resolveExact("ITEMDATABASE::_ITEMDATABASE_GET_DEFAULT_ITEM_SLOT",  kNatItemDbGetDefaultItemSlot);
    caps_.trackVehPosition    = resolveExact("VEHICLE::_TRACK_VEHICLE_POSITION",                   kNatVehTrackPosition);
    caps_.setTransportFlag    = resolveExact("AITRANSPORT::SET_TRANSPORT_CONFIG_FLAG",             kNatAiTransportSetConfigFlag);
    caps_.decorIsRegistered   = resolveExact("DECORATOR::DECOR_IS_REGISTERED_AS_TYPE",             kNatDecorIsRegisteredAsType);
    caps_.decorExistOn        = resolveExact("DECORATOR::DECOR_EXIST_ON",                          kNatDecorExistOn);
    caps_.decorSetBool        = resolveExact("DECORATOR::DECOR_SET_BOOL",                          kNatDecorSetBool);
    caps_.decorSetInt         = resolveExact("DECORATOR::DECOR_SET_INT",                           kNatDecorSetInt);
    caps_.playerGetIndex      = resolveExact("PLAYER::GET_PLAYER_INDEX",                           kNatPlayerGetIndex);
    caps_.playerGetCharHash   = resolveExact("PLAYER::_GET_PLAYER_CHARACTER_HASH",                 kNatPlayerGetCharHash);
    caps_.audioRadioIsOn      = resolveExact("AUDIO::_GET_ENTITY_RADIO_IS_ON",                     kNatAudioGetEntityRadioIsOn);
    caps_.audioRadioStation   = resolveExact("AUDIO::_GET_ENTITY_RADIO_STATION",                   kNatAudioGetEntityRadioStat);
    caps_.vehIsBigVehicle     = resolveExact("VEHICLE::IS_BIG_VEHICLE",                            kNatVehIsBigVehicle);
    caps_.itemDbFilloutInfo   = resolveExact("ITEMDATABASE::ITEMDATABASE_FILLOUT_ITEM_INFO",       kNatItemDbFilloutItemInfo);
    caps_.itemDbSlotCount        = resolveExact("ITEMDATABASE::_ITEMDATABASE_GET_HAS_SLOT_COUNT",     kNatItemDbGetHasSlotCount);
    caps_.itemDbSlotInfo         = resolveExact("ITEMDATABASE::_ITEMDATABASE_GET_HAS_SLOT_INFO",      kNatItemDbGetHasSlotInfo);
    caps_.setEntityOwner         = resolveExact("ENTITY::_SET_ENTITY_OWNER",                          kNatEntSetEntityOwner);
    caps_.setDetailedStoredState = resolveExact("VEHICLE::_SET_DETAILED_STORED_VEHICLE_STATE",        kNatVehSetDetailedStoredState);
    caps_.setItemForEntity       = resolveExact("INVENTORY::_SET_ITEM_FOR_ENTITY",                    kNatInvSetItemForEntity);
    caps_.getInfoForItemEnt      = resolveExact("ENTITY::_GET_INFO_FOR_ITEM_ON_ENTITY",               kNatEntGetInfoForItemOnEntity);
    caps_.vehDoesHaveAnyTag      = resolveExact("VEHICLE::_DOES_VEHICLE_HAVE_ANY_TAG",                kNatVehDoesHaveAnyTag);
}

bool VehicleRegController::callSetVehicleIsStolen(const EntityHandle16& veh, bool stolen) {
    if (!caps_.setIsStolen || !veh.valid() || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_handle({veh.lo, veh.hi});
    call.push_bool(stolen);
    return host_.invoke_native(kNatVehSetIsStolen, call) == VISE_OK;
}

bool VehicleRegController::callSetVehicleHasBeenOwned(const EntityHandle16& veh, bool owned) {
    if (!caps_.setHasBeenOwned || !veh.valid() || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_handle({veh.lo, veh.hi});
    call.push_bool(owned);
    return host_.invoke_native(kNatVehSetHasBeenOwnedByPlayer, call) == VISE_OK;
}

bool VehicleRegController::callAddVehicleToStoredStates(const EntityHandle16& veh,
                                                        bool detailed,
                                                        uint32_t& stateIdOut) {
    stateIdOut = 0u;
    if (!caps_.addToStoredStates || !veh.valid() || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_handle({veh.lo, veh.hi});
    call.push_bool(detailed);
    if (host_.invoke_native(kNatVehAddToStoredStates, call) != VISE_OK) return false;
    stateIdOut = static_cast<uint32_t>(call.return_u64(0u) & 0xFFFFFFFFull);
    return stateIdOut != 0u;
}

bool VehicleRegController::callGetVehicleModelFromItem(uint32_t itemHash, uint64_t& modelOut) {
    modelOut = 0u;
    if (!caps_.getModelFromItem || itemHash == 0u || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_u64(static_cast<uint64_t>(itemHash));
    if (host_.invoke_native(kNatVehGetModelFromItem, call) != VISE_OK) return false;
    modelOut = call.return_u64(0u);
    return modelOut != 0u;
}

bool VehicleRegController::callGetVehicleModItemSlot(uint32_t modItemHash, uint32_t& slotOut) {
    slotOut = 0u;
    if (!caps_.getModItemSlot || modItemHash == 0u || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_u64(static_cast<uint64_t>(modItemHash));
    if (host_.invoke_native(kNatVehGetModItemSlot, call) != VISE_OK) return false;
    slotOut = static_cast<uint32_t>(call.return_u64(0u) & 0xFFFFFFFFull);
    return slotOut != 0u;
}

bool VehicleRegController::callGetCurrentVehicleItem(const EntityHandle16& veh, uint32_t& itemHashOut) {
    itemHashOut = 0u;
    if (!caps_.getCurrentVehItem || !veh.valid() || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_handle({veh.lo, veh.hi});
    if (host_.invoke_native(kNatVehGetCurrentVehicleItem, call) != VISE_OK) return false;
    itemHashOut = static_cast<uint32_t>(call.return_u64(0u) & 0xFFFFFFFFull);
    return itemHashOut != 0u;
}

bool VehicleRegController::callGetItemVariant(uint32_t vehItemHash, uint32_t& variantOut) {
    variantOut = 0u;
    if (!caps_.getItemVariant || vehItemHash == 0u || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_u64(static_cast<uint64_t>(vehItemHash));
    if (host_.invoke_native(kNatVehGetItemVariant, call) != VISE_OK) return false;
    variantOut = static_cast<uint32_t>(call.return_u64(0u) & 0xFFFFFFFFull);
    return variantOut != 0u && variantOut != 0xFFFFFFFFu;
}

bool VehicleRegController::callGetCurrentModItemInSlot(const EntityHandle16& veh,
                                                       uint32_t slotHash,
                                                       uint32_t& modItemOut) {
    modItemOut = 0u;
    if (!caps_.getCurModInSlot || !veh.valid() || slotHash == 0u || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_handle({veh.lo, veh.hi});
    call.push_u64(static_cast<uint64_t>(slotHash));
    if (host_.invoke_native(kNatVehGetCurrentModInSlot, call) != VISE_OK) return false;
    modItemOut = static_cast<uint32_t>(call.return_u64(0u) & 0xFFFFFFFFull);
    return true;
}

bool VehicleRegController::callRemoveModItemFromVehicle(const EntityHandle16& veh, uint32_t modItemHash) {
    if (!caps_.removeModItem || !veh.valid() || modItemHash == 0u || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_handle({veh.lo, veh.hi});
    call.push_u64(static_cast<uint64_t>(modItemHash));
    return host_.invoke_native(kNatVehRemoveModItem, call) == VISE_OK;
}

bool VehicleRegController::callSetVehicleNeedsToBeHotwired(const EntityHandle16& veh, bool needsHotwire) {
    if (!caps_.setNeedsHotwired || !veh.valid() || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_handle({veh.lo, veh.hi});
    call.push_bool(needsHotwire);
    return host_.invoke_native(kNatVehSetNeedsHotwired, call) == VISE_OK;
}

bool VehicleRegController::callItemDbGetDefaultItemSlot(uint32_t childItemHash,
                                                        uint32_t parentItemHash,
                                                        uint32_t& slotOut) {
    slotOut = 0u;
    if (!caps_.getDefaultItemSlot || childItemHash == 0u || parentItemHash == 0u || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_u64(static_cast<uint64_t>(childItemHash));
    call.push_u64(static_cast<uint64_t>(parentItemHash));
    call.push_u64(0ull);
    if (host_.invoke_native(kNatItemDbGetDefaultItemSlot, call) != VISE_OK) return false;
    slotOut = static_cast<uint32_t>(call.return_u64(0u) & 0xFFFFFFFFull);
    return slotOut != 0u && slotOut != kSlotIdNone;
}

bool VehicleRegController::callTrackVehiclePosition(const EntityHandle16& veh, bool track) {
    if (!caps_.trackVehPosition || !veh.valid() || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_handle({veh.lo, veh.hi});
    call.push_bool(track);
    return host_.invoke_native(kNatVehTrackPosition, call) == VISE_OK;
}

bool VehicleRegController::callSetTransportConfigFlag(const EntityHandle16& veh, int32_t flagId, bool value) {
    if (!caps_.setTransportFlag || !veh.valid() || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_handle({veh.lo, veh.hi});
    call.push_i32(flagId);
    call.push_bool(value);
    return host_.invoke_native(kNatAiTransportSetConfigFlag, call) == VISE_OK;
}

bool VehicleRegController::callSetDecorBoolIfRegistered(const EntityHandle16& veh,
                                                        uint32_t decorHash,
                                                        bool value,
                                                        bool requireExisting) {
    if (!caps_.decorIsRegistered || !caps_.decorSetBool ||
        !veh.valid() || decorHash == 0u || !host_.has_natives()) {
        return false;
    }
    {
        vise::NativeCall regCall;
        regCall.push_u64(static_cast<uint64_t>(decorHash));
        regCall.push_i32(kDecorTypeBool);
        if (host_.invoke_native(kNatDecorIsRegisteredAsType, regCall) != VISE_OK) return false;
        if ((regCall.return_u64(0u) & 0xFFull) == 0u) return false;
    }
    if (requireExisting) {
        if (!caps_.decorExistOn) return false;
        vise::NativeCall exCall;
        exCall.push_handle({veh.lo, veh.hi});
        exCall.push_u64(static_cast<uint64_t>(decorHash));
        if (host_.invoke_native(kNatDecorExistOn, exCall) != VISE_OK) return false;
        if ((exCall.return_u64(0u) & 0xFFull) == 0u) return false;
    }
    vise::NativeCall setCall;
    setCall.push_handle({veh.lo, veh.hi});
    setCall.push_u64(static_cast<uint64_t>(decorHash));
    setCall.push_bool(value);
    if (host_.invoke_native(kNatDecorSetBool, setCall) != VISE_OK) return false;
    return (setCall.return_u64(0u) & 0xFFull) != 0u;
}

bool VehicleRegController::callSetDecorIntIfRegistered(const EntityHandle16& veh,
                                                       uint32_t decorHash,
                                                       int32_t value) {
    if (!caps_.decorIsRegistered || !caps_.decorSetInt ||
        !veh.valid() || decorHash == 0u || !host_.has_natives()) {
        return false;
    }
    {
        vise::NativeCall regCall;
        regCall.push_u64(static_cast<uint64_t>(decorHash));
        regCall.push_i32(kDecorTypeInt);
        if (host_.invoke_native(kNatDecorIsRegisteredAsType, regCall) != VISE_OK) return false;
        if ((regCall.return_u64(0u) & 0xFFull) == 0u) return false;
    }
    vise::NativeCall setCall;
    setCall.push_handle({veh.lo, veh.hi});
    setCall.push_u64(static_cast<uint64_t>(decorHash));
    setCall.push_i32(value);
    if (host_.invoke_native(kNatDecorSetInt, setCall) != VISE_OK) return false;
    return (setCall.return_u64(0u) & 0xFFull) != 0u;
}

bool VehicleRegController::callGetActiveCharHash(uint32_t& charHashOut) {
    charHashOut = 0u;
    if (!caps_.playerGetCharHash || !host_.has_natives()) return false;
    int32_t playerIdx = 0;
    if (caps_.playerGetIndex) {
        vise::NativeCall idxCall;
        if (host_.invoke_native(kNatPlayerGetIndex, idxCall) == VISE_OK) {
            playerIdx = idxCall.return_i32(0u);
        }
    }
    vise::NativeCall chCall;
    chCall.push_i32(playerIdx);
    if (host_.invoke_native(kNatPlayerGetCharHash, chCall) != VISE_OK) return false;
    charHashOut = static_cast<uint32_t>(chCall.return_u64(0u) & 0xFFFFFFFFull);
    return charHashOut != 0u;
}

bool VehicleRegController::callIsBigVehicle(const EntityHandle16& veh, bool& isBigOut) {
    isBigOut = false;
    if (!caps_.vehIsBigVehicle || !veh.valid() || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_handle({veh.lo, veh.hi});
    if (host_.invoke_native(kNatVehIsBigVehicle, call) != VISE_OK) return false;
    isBigOut = (call.return_u64(0u) & 0xFFull) != 0u;
    return true;
}

bool VehicleRegController::callGetRadioState(const EntityHandle16& veh,
                                             bool& isOnOut,
                                             uint32_t& stationHashOut) {
    isOnOut        = false;
    stationHashOut = 0u;
    if (!veh.valid() || !host_.has_natives()) return false;
    bool anyOk = false;
    if (caps_.audioRadioIsOn) {
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        c.push_bool(true);
        if (host_.invoke_native(kNatAudioGetEntityRadioIsOn, c) == VISE_OK) {
            isOnOut = (c.return_u64(0u) & 0xFFull) != 0u;
            anyOk   = true;
        }
    }
    if (caps_.audioRadioStation) {
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        if (host_.invoke_native(kNatAudioGetEntityRadioStat, c) == VISE_OK) {
            stationHashOut = static_cast<uint32_t>(c.return_u64(0u) & 0xFFFFFFFFull);
            anyOk          = true;
        }
    }
    return anyOk;
}

bool VehicleRegController::callSetEntityOwner(const EntityHandle16& veh, const EntityHandle16& ownerPed) {
    if (!caps_.setEntityOwner || !veh.valid() || !ownerPed.valid() || !host_.has_natives()) return false;
    // Verified 1.0.2.1 wrapper RVA 0x03C14A40 (ENTITY::_SET_ENTITY_OWNER):
    //   args[0..1] = vehicle EntityHandle16
    //   args[2]    = pointer to 16-byte-aligned 0x38-byte owner descriptor:
    //                +0x00 u64(0), +0x08 ownerPed16, +0x18 u32(1), +0x1C u32(2), +0x20..+0x37 zeroed.
    alignas(16) std::array<uint8_t, 0x38u> ownerDesc{};
    std::memcpy(&ownerDesc[0x08u], &ownerPed.lo, sizeof(uint64_t));
    std::memcpy(&ownerDesc[0x10u], &ownerPed.hi, sizeof(uint64_t));
    const uint32_t f18 = 1u;
    const uint32_t f1C = 2u;
    std::memcpy(&ownerDesc[0x18u], &f18, sizeof(uint32_t));
    std::memcpy(&ownerDesc[0x1Cu], &f1C, sizeof(uint32_t));

    vise::NativeCall call;
    call.push_handle({veh.lo, veh.hi});
    call.push_u64(reinterpret_cast<uint64_t>(ownerDesc.data()));
    return host_.invoke_native(kNatEntSetEntityOwner, call) == VISE_OK;
}

bool VehicleRegController::callSetDetailedStoredState(uint32_t stateId, bool detailed) {
    if (!caps_.setDetailedStoredState || stateId == 0u || !host_.has_natives()) return false;
    // Verified 1.0.2.1 wrapper RVA 0x04A8EE90 (VEHICLE::_SET_DETAILED_STORED_VEHICLE_STATE):
    //   args[0] = u32 stateId, args[1] = bool detailed -> bool.
    vise::NativeCall call;
    call.push_u64(static_cast<uint64_t>(stateId));
    call.push_bool(detailed);
    if (host_.invoke_native(kNatVehSetDetailedStoredState, call) != VISE_OK) return false;
    return (call.return_u64(0u) & 0xFFull) != 0u;
}

bool VehicleRegController::callSetItemForEntity(uint32_t invId,
                                                const EntityHandle16& veh,
                                                uint64_t rawGuidLo,
                                                uint64_t rawGuidHi) {
    // Verified 1.0.2.1 wrapper RVA 0x03E90980 -> body 0x03E96110 (INVENTORY::_SET_ITEM_FOR_ENTITY):
    //   args[0]    = u32 invId
    //   args[1..2] = vehicle EntityHandle16
    //   args[3]    = pointer to 16-byte script GUID (0x1410FF7B0 swaps each 64-bit half's 32-bit dwords -> raw GUID).
    // Body 0x143E9616E/0x143E96176 treats EITHER 64-bit half == 0 as an unbind request, so reject any zero half
    // fail-closed here. When slot-0x59 (component 0x21) is absent on a fresh street car, 0x143E96213 allocates it
    // via 0x14052A0C0 on the script tick and binds via 0x145DE4A50 (verbatim GUID + slot-0x77 notify).
    if (!caps_.setItemForEntity || invId == 0u || invId == 0xFFFFFFFFu || !veh.valid() ||
        rawGuidLo == 0u || rawGuidHi == 0u || !host_.has_natives()) {
        return false;
    }
    alignas(16) uint64_t scrGuid[2] = {
        rotateScriptGuidHalf(rawGuidLo),
        rotateScriptGuidHalf(rawGuidHi),
    };
    vise::NativeCall call;
    call.push_u64(static_cast<uint64_t>(invId));
    call.push_handle({veh.lo, veh.hi});
    call.push_u64(reinterpret_cast<uint64_t>(scrGuid));
    return host_.invoke_native(kNatInvSetItemForEntity, call) == VISE_OK;
}

bool VehicleRegController::callGetEntityItemBinding(const EntityHandle16& veh,
                                                    uint32_t& invIdOut,
                                                    uint64_t& rawGuidLoOut,
                                                    uint64_t& rawGuidHiOut) {
    invIdOut     = 0u;
    rawGuidLoOut = 0u;
    rawGuidHiOut = 0u;
    if (!caps_.getInfoForItemEnt || !veh.valid() || !host_.has_natives()) return false;
    alignas(16) std::array<uint8_t, 32u> rawBuf{};
    vise::NativeCall call;
    call.push_handle({veh.lo, veh.hi});
    call.push_u64(reinterpret_cast<uint64_t>(&rawBuf[0u]));
    call.push_u64(reinterpret_cast<uint64_t>(&rawBuf[16u]));
    if (host_.invoke_native(kNatEntGetInfoForItemOnEntity, call) != VISE_OK) return false;
    uint32_t invId = 0u;
    uint64_t scrLo = 0u;
    uint64_t scrHi = 0u;
    std::memcpy(&invId, &rawBuf[0u], sizeof(uint32_t));
    std::memcpy(&scrLo, &rawBuf[16u], sizeof(uint64_t));
    std::memcpy(&scrHi, &rawBuf[24u], sizeof(uint64_t));
    invIdOut     = invId;
    rawGuidLoOut = unrotateScriptGuidHalf(scrLo);
    rawGuidHiOut = unrotateScriptGuidHalf(scrHi);
    return true;
}

bool VehicleRegController::callVehicleHasTag(const EntityHandle16& veh, uint32_t tagHash, bool& hasOut) {
    hasOut = false;
    if (!caps_.vehDoesHaveAnyTag || !veh.valid() || tagHash == 0u || !host_.has_natives()) return false;
    // Verified 1.0.2.1 RVA 0x04A80E20 -> body 0x0213D4D0 (zero TLS, pure read):
    //   args[0..1] = vehicle EntityHandle16
    //   args[2]    = pointer to 16-byte-aligned script-array header: +0x08 u32 count=1, +0x10 u32 elemSize=4, +0x28 u32 tagHash.
    alignas(16) std::array<uint8_t, 0x30u> tagArr{};
    const uint32_t count    = 1u;
    const uint32_t elemSize = 4u;
    std::memcpy(&tagArr[0x08u], &count, sizeof(uint32_t));
    std::memcpy(&tagArr[0x10u], &elemSize, sizeof(uint32_t));
    std::memcpy(&tagArr[0x28u], &tagHash, sizeof(uint32_t));

    vise::NativeCall call;
    call.push_handle({veh.lo, veh.hi});
    call.push_u64(reinterpret_cast<uint64_t>(tagArr.data()));
    if (host_.invoke_native(kNatVehDoesHaveAnyTag, call) != VISE_OK) return false;
    hasOut = (call.return_u64(0u) & 0xFFull) != 0u;
    return true;
}

bool VehicleRegController::callComputeVehMetaTagGateFlag64(const EntityHandle16& veh, bool& setFlag64Out) {
    setFlag64Out = false;
    // Exact parity with gamemodes.story000.cs:150526-150552:
    //   if (hasTag(0xAD0E5E09))        stack = false;
    //   else if (hasTag(0x51989E3E))   stack = hasTag(0x966B14FE);
    //   else                           stack = true;
    //   bit 0x40 set iff (!stack).
    bool hasExcludeA = false;
    if (!callVehicleHasTag(veh, kVehTagFlag64ExcludeA, hasExcludeA)) return false;
    if (hasExcludeA) {
        setFlag64Out = true;
        return true;
    }
    bool hasCondB = false;
    if (!callVehicleHasTag(veh, kVehTagFlag64CondB, hasCondB)) return false;
    if (hasCondB) {
        bool hasKeepB = false;
        if (!callVehicleHasTag(veh, kVehTagFlag64CondKeepB, hasKeepB)) return false;
        setFlag64Out = !hasKeepB;
        return true;
    }
    setFlag64Out = false;
    return true;
}

std::vector<uint32_t> VehicleRegController::enumerateDeclaredItemSlots(uint32_t containerItemKey) {
    std::vector<uint32_t> slots;
    if (!host_.has_natives() || !caps_.itemDbFilloutInfo || !caps_.itemDbSlotCount ||
        !caps_.itemDbSlotInfo || containerItemKey == 0u) {
        return slots;
    }
    alignas(16) uint32_t itemInfo[12]{};
    {
        vise::NativeCall c;
        c.push_u64(static_cast<uint64_t>(containerItemKey));
        c.push_u64(reinterpret_cast<uint64_t>(itemInfo));
        c.push_u64(0ull);
        if (host_.invoke_native(kNatItemDbFilloutItemInfo, c) != VISE_OK || (c.return_u64(0u) & 0xFFull) == 0u) {
            return slots;
        }
    }
    const uint32_t defGroup = itemInfo[1u];
    if (defGroup == 0u) return slots;

    uint32_t count = 0u;
    {
        vise::NativeCall c;
        c.push_u64(static_cast<uint64_t>(defGroup));
        c.push_u64(0ull);
        if (host_.invoke_native(kNatItemDbGetHasSlotCount, c) != VISE_OK) return slots;
        count = static_cast<uint32_t>(c.return_u64(0u) & 0xFFFFFFFFull);
    }

    const uint32_t lim = std::min<uint32_t>(count, kVehDiagMaxDeclaredSlots);
    slots.reserve(lim);
    for (uint32_t i = 0u; i < lim; ++i) {
        alignas(16) uint32_t slotInfo[4]{};
        vise::NativeCall c;
        c.push_u64(static_cast<uint64_t>(defGroup));
        c.push_i32(static_cast<int32_t>(i));
        c.push_u64(reinterpret_cast<uint64_t>(slotInfo));
        c.push_u64(0ull);
        if (host_.invoke_native(kNatItemDbGetHasSlotInfo, c) == VISE_OK &&
            (c.return_u64(0u) & 0xFFull) != 0u &&
            slotInfo[0u] != 0u) {
            slots.push_back(slotInfo[0u]);
        }
    }
    return slots;
}

void VehicleRegController::cancel(const std::string& reason) {
    if (!session_.active()) return;
    session_.phase   = VehicleRegPhase::Failed;
    session_.summary = reason;
}

bool VehicleRegController::beginRegistration(const mm::TargetImageMatch& target,
                                             const VehicleInfoSnapshot& beforeSnap,
                                             uint64_t nowMs,
                                             std::string& feedbackOut) {
    ensureProbed();
    if (session_.active()) {
        feedbackOut = "Vehicle registration already in progress";
        return false;
    }

    uint32_t resolvedActiveChar       = beforeSnap.hasActiveCharHash ? beforeSnap.activeCharHash : 0u;
    uint32_t resolvedTrackerModBefore = beforeSnap.hasTrackerModItem ? beforeSnap.trackerModItem : 0u;
    bool     computedTagFlag64        = false;

    auto failPreflight = [&](std::string msg) -> bool {
        session_.reset();
        session_.phase              = VehicleRegPhase::Failed;
        session_.startedAtMs        = nowMs;
        session_.lastStepAtMs       = nowMs;
        session_.vehHandle          = beforeSnap.currentVeh;
        session_.playerPed          = beforeSnap.playerPed;
        session_.playerInvId        = beforeSnap.hasPlayerInvId ? beforeSnap.playerInvId : 0u;
        session_.persistentVehCount = countPersistentOwnedVehicles(beforeSnap);
        session_.modelHash          = beforeSnap.hasModelHash ? beforeSnap.modelHash : 0u;
        session_.vehClass           = beforeSnap.hasVehClass ? beforeSnap.vehClass : -1;
        session_.activeCharHash     = resolvedActiveChar;
        session_.vehMetaTagFlag64   = computedTagFlag64;
        session_.trackerModBefore   = resolvedTrackerModBefore;
        session_.hasBeforeSnap      = true;
        session_.beforeSnap         = beforeSnap;
        session_.summary            = std::move(msg);
        feedbackOut                 = session_.summary;
        return false;
    };

    if (!target.unlockMatched || !target.vehicleDiagMatched || !target.vehicleRegMatched) {
        return failPreflight("Register Current Car unavailable: required 1.0.2.1 anchors did not match");
    }
    if (!host_.has_natives()) {
        return failPreflight("Register Current Car unavailable: live VISE natives not active");
    }
    if (!caps_.setItemForEntity) {
        return failPreflight("Refused: INVENTORY::_SET_ITEM_FOR_ENTITY native unavailable — failing closed");
    }
    if (!caps_.getInfoForItemEnt) {
        return failPreflight("Refused: ENTITY::_GET_INFO_FOR_ITEM_ON_ENTITY native unavailable — failing closed");
    }
    if (!caps_.setEntityOwner) {
        return failPreflight("Refused: ENTITY::_SET_ENTITY_OWNER native unavailable — failing closed");
    }
    if (!caps_.setDetailedStoredState) {
        return failPreflight("Refused: VEHICLE::_SET_DETAILED_STORED_VEHICLE_STATE native unavailable — failing closed");
    }
    if (!beforeSnap.inventoryLoaded || beforeSnap.inventoryTruncated) {
        return failPreflight(beforeSnap.inventoryTruncated
                                 ? "Refused: inventory snapshot was truncated — failing closed"
                                 : "Refused: local player inventory snapshot was not loaded — failing closed");
    }
    if (!beforeSnap.currentVeh.valid()) {
        return failPreflight("Sit inside a road car before registering");
    }
    if (!beforeSnap.playerPed.valid()) {
        return failPreflight("Refused: could not read local player ped handle — failing closed");
    }
    if (!beforeSnap.hasPlayerInvId || beforeSnap.playerInvId == 0u || beforeSnap.playerInvId == 0xFFFFFFFFu) {
        return failPreflight("Refused: could not read valid player inventory ID (_INVENTORY_GET_INVENTORY_ID_FROM_PED) — failing closed");
    }
    if (!beforeSnap.hasModelHash || beforeSnap.modelHash == 0u) {
        return failPreflight("Could not read current vehicle model hash");
    }
    if (!beforeSnap.hasVehClass || !isSupportedRoadVehicleClass(beforeSnap.vehClass)) {
        return failPreflight("Register Current Car supports civilian road vehicles only (boats/aircraft/trains/emergency excluded)");
    }
    if (!beforeSnap.hasDriveable || !beforeSnap.driveable) {
        return failPreflight(beforeSnap.hasDriveable
                                 ? "Refused: vehicle is not driveable"
                                 : "Refused: could not verify vehicle driveable state — failing closed");
    }
    {
        bool isBig = false;
        bool bigOk = beforeSnap.hasIsBigVehicle;
        if (bigOk) {
            isBig = beforeSnap.isBigVehicle;
        } else {
            bigOk = callIsBigVehicle(beforeSnap.currentVeh, isBig);
        }
        if (!bigOk) {
            return failPreflight("Refused: could not verify VEHICLE::IS_BIG_VEHICLE — failing closed");
        }
        if (isBig) {
            return failPreflight("Refused: big/oversized vehicles cannot be registered in personal storage");
        }
    }

    // Fail-closed func_63013F / parked-state decorator & transport-flag gates (zero mutations before all pass).
    if (!beforeSnap.decorIneligible.probed) {
        return failPreflight("Refused: could not probe ineligible decorator (0x34482059) — failing closed");
    }
    if (beforeSnap.decorIneligible.registered && beforeSnap.decorIneligible.exists &&
        (!beforeSnap.decorIneligible.readOk || beforeSnap.decorIneligible.value)) {
        return failPreflight(beforeSnap.decorIneligible.readOk
                                 ? "Refused: vehicle carries the ineligible decorator (0x34482059)"
                                 : "Refused: could not read ineligible decorator (0x34482059) — failing closed");
    }
    if (!beforeSnap.decorForceTracker.probed) {
        return failPreflight("Refused: could not probe forceTracker decorator (0x4B4CB035) — failing closed");
    }
    if (beforeSnap.decorForceTracker.registered && beforeSnap.decorForceTracker.exists &&
        (!beforeSnap.decorForceTracker.readOk || beforeSnap.decorForceTracker.value)) {
        return failPreflight(beforeSnap.decorForceTracker.readOk
                                 ? "Refused: vehicle carries the forceTracker decorator (0x4B4CB035)"
                                 : "Refused: could not read forceTracker decorator (0x4B4CB035) — failing closed");
    }
    if (!beforeSnap.decorBlocked50B8.probed) {
        return failPreflight("Refused: could not probe blocked decorator (0x50B8B193) — failing closed");
    }
    if (beforeSnap.decorBlocked50B8.registered && beforeSnap.decorBlocked50B8.exists &&
        (!beforeSnap.decorBlocked50B8.readOk || beforeSnap.decorBlocked50B8.value)) {
        return failPreflight(beforeSnap.decorBlocked50B8.readOk
                                 ? "Refused: vehicle carries the blocked eligibility decorator (0x50B8B193)"
                                 : "Refused: could not read blocked eligibility decorator (0x50B8B193) — failing closed");
    }
    if (!beforeSnap.decorUnregistered.probed) {
        return failPreflight("Refused: could not probe parked/unregistered decorator (0xEFBEAB71) — failing closed");
    }
    if (beforeSnap.decorUnregistered.registered && beforeSnap.decorUnregistered.exists &&
        (!beforeSnap.decorUnregistered.readOk || !beforeSnap.decorUnregistered.value)) {
        return failPreflight(beforeSnap.decorUnregistered.readOk
                                 ? "Refused: vehicle is parked in a garage (0xEFBEAB71=0); drive it out before registering"
                                 : "Refused: could not read parked decorator (0xEFBEAB71) — failing closed");
    }
    if (!beforeSnap.decorRegistered.probed) {
        return failPreflight("Refused: could not probe parked/registered decorator (0x2819DF1C) — failing closed");
    }
    if (beforeSnap.decorRegistered.registered && beforeSnap.decorRegistered.exists &&
        (!beforeSnap.decorRegistered.readOk || beforeSnap.decorRegistered.value)) {
        return failPreflight(beforeSnap.decorRegistered.readOk
                                 ? "Refused: vehicle carries the parked/registered decorator (0x2819DF1C=1)"
                                 : "Refused: could not read registered decorator (0x2819DF1C) — failing closed");
    }
    if (!beforeSnap.hasTransportFlag60 || beforeSnap.transportFlag60) {
        return failPreflight(beforeSnap.hasTransportFlag60
                                 ? "Refused: vehicle has parked transport flag 60 active; drive it out first"
                                 : "Refused: could not probe transport flag 60 — failing closed");
    }
    if (beforeSnap.entityItemBinding.state() == EntityItemBindState::Unavailable) {
        return failPreflight("Refused: could not probe ENTITY::_GET_INFO_FOR_ITEM_ON_ENTITY — failing closed");
    }
    if (beforeSnap.entityItemBinding.state() == EntityItemBindState::Malformed) {
        char buf[192]{};
        std::snprintf(buf, sizeof(buf),
                      "Refused: malformed entity item binding tuple (invId=0x%08X guid=0x%016llX:%016llX) — failing closed",
                      beforeSnap.entityItemBinding.invId,
                      static_cast<unsigned long long>(beforeSnap.entityItemBinding.guidLo),
                      static_cast<unsigned long long>(beforeSnap.entityItemBinding.guidHi));
        return failPreflight(buf);
    }
    if (!callComputeVehMetaTagGateFlag64(beforeSnap.currentVeh, computedTagFlag64)) {
        return failPreflight("Refused: could not probe VEHICLE::_DOES_VEHICLE_HAVE_ANY_TAG for vehMeta bit 0x40 — failing closed");
    }
    if (!beforeSnap.decorInstanceId.probed) {
        return failPreflight("Refused: could not probe vehicle instance ID decorator (0x45EEBD7D) — failing closed");
    }
    if (beforeSnap.decorInstanceId.registered && beforeSnap.decorInstanceId.exists &&
        !beforeSnap.decorInstanceId.readOk) {
        return failPreflight("Refused: could not read existing vehicle instance ID decorator (0x45EEBD7D) — failing closed");
    }

    uint32_t preTrackerMod = 0u;
    const bool hasPreTracker = callGetCurrentModItemInSlot(beforeSnap.currentVeh, kVehSlotTracker, preTrackerMod);
    if (!hasPreTracker && !beforeSnap.hasTrackerModItem) {
        return failPreflight("Refused: could not probe vehicle tracker slot (0x8C570222) — failing closed");
    }
    const uint32_t effectivePreTracker = hasPreTracker ? preTrackerMod : beforeSnap.trackerModItem;
    resolvedTrackerModBefore           = effectivePreTracker;
    if (isLockedTrackerMod(effectivePreTracker)) {
        char buf[128]{};
        std::snprintf(buf, sizeof(buf),
                      "Refused: vehicle has a locked high-end tracker (0x%08X)", effectivePreTracker);
        return failPreflight(buf);
    }

    uint32_t activeCharHash = resolvedActiveChar;
    if (activeCharHash == 0u) {
        (void)callGetActiveCharHash(activeCharHash);
        resolvedActiveChar = activeCharHash;
    }
    if (activeCharHash != kCharHashJason) {
        if (activeCharHash == kCharHashLucia) {
            return failPreflight("Refused: Register Current Car v5.1 supports Jason only for initial live verification (Lucia slotid_vehicle_1 is protected)");
        }
        char buf[128]{};
        std::snprintf(buf, sizeof(buf),
                      "Refused: active character hash 0x%08X is not player_jason", activeCharHash);
        return failPreflight(buf);
    }

    PersonalVehicleSlotState invBefore{};
    if (!inspectPersonalVehicleSlot(target, invBefore) || !invBefore.inventoryLoaded ||
        !invBefore.personalFound || !invBefore.personalGuidValid()) {
        return failPreflight("vehicle_storage_personal container not found in local player inventory");
    }

    // All read-only resolution, occupancy, binding, and stored-state checks MUST pass BEFORE any mutation!
    session_.reset();
    session_.startedAtMs        = nowMs;
    session_.lastStepAtMs       = nowMs;
    session_.vehHandle          = beforeSnap.currentVeh;
    session_.playerPed          = beforeSnap.playerPed;
    session_.playerInvId        = beforeSnap.playerInvId;
    session_.persistentVehCount = countPersistentOwnedVehicles(beforeSnap);
    session_.modelHash          = beforeSnap.modelHash;
    session_.vehClass           = beforeSnap.vehClass;
    session_.activeCharHash     = activeCharHash;
    session_.vehMetaTagFlag64   = computedTagFlag64;
    session_.hasBeforeSnap      = true;
    session_.beforeSnap         = beforeSnap;
    session_.trackerModBefore   = effectivePreTracker;

    if (beforeSnap.decorInstanceId.registered && beforeSnap.decorInstanceId.exists &&
        beforeSnap.decorInstanceId.readOk) {
        session_.vehInstanceId = static_cast<uint32_t>(beforeSnap.decorInstanceId.value);
    }
    if (beforeSnap.decorVariant.registered && beforeSnap.decorVariant.exists &&
        beforeSnap.decorVariant.readOk) {
        session_.variantDecor = static_cast<uint32_t>(beforeSnap.decorVariant.value);
    }

    if (session_.vehInstanceId != 0u && hasInstIdInPropertyTree(beforeSnap, session_.vehInstanceId)) {
        session_.phase   = VehicleRegPhase::Failed;
        session_.summary = "Refused: vehicle instance ID is already stored in a property garage";
        feedbackOut      = session_.summary;
        return false;
    }

    // Refuse vehicles already bound to an inventory item UNLESS it is an idempotent re-register of our own personal slot.
    if (beforeSnap.entityItemBinding.bound()) {
        const PersonalVehicleSlotEntry* ownSlot =
            (session_.vehInstanceId != 0u) ? invBefore.findModifiableByInstId(session_.vehInstanceId) : nullptr;
        const uint64_t boundRawLo = unrotateScriptGuidHalf(beforeSnap.entityItemBinding.guidLo);
        const uint64_t boundRawHi = unrotateScriptGuidHalf(beforeSnap.entityItemBinding.guidHi);
        const bool samePersonalItem = ownSlot && ownSlot->found &&
                                      ownSlot->vehOwnerChar() == activeCharHash &&
                                      ownSlot->guidLo == boundRawLo &&
                                      ownSlot->guidHi == boundRawHi &&
                                      beforeSnap.entityItemBinding.invId == session_.playerInvId;
        if (!samePersonalItem) {
            session_.phase   = VehicleRegPhase::Failed;
            session_.summary = "Refused: vehicle entity is already bound to another inventory item";
            feedbackOut      = session_.summary;
            return false;
        }
    }

    // Park-first no-eviction rule (v5.0): refuse if active character already has a DIFFERENT active personal car.
    {
        std::string occReason;
        if (!checkActivePersonalOccupancyV5(invBefore, activeCharHash, session_.vehInstanceId, occReason)) {
            session_.phase   = VehicleRegPhase::Failed;
            session_.summary = occReason;
            feedbackOut      = session_.summary;
            return false;
        }
    }

    (void)callGetCurrentVehicleItem(session_.vehHandle, session_.currentVehItem);
    (void)queryItemDbModelItemKeysGuarded(target, session_.modelHash, session_.itemDbCandidates);

    session_.liveVehicleKey = (session_.currentVehItem != 0u)
                                  ? session_.currentVehItem
                                  : beforeSnap.structs.invCompBoundKey;

    if (session_.liveVehicleKey == 0u) {
        session_.phase   = VehicleRegPhase::Failed;
        session_.summary = "Could not read live vehicle key (_GET_CURRENT_VEHICLE_ITEM and CVehicleInvComp+0x2E0 were 0)";
        feedbackOut      = session_.summary;
        return false;
    }

    (void)callGetItemVariant(session_.liveVehicleKey, session_.itemVariant);

    uint32_t itemDbResolved = 0u;
    (void)resolveVehicleStorageItemFromItemDbGuarded(target, session_.liveVehicleKey,
                                                     itemDbResolved, session_.itemDbRowCount);
    const char* resolvedSource = "none";
    session_.targetItemHash    = selectVerifiedVehicleStorageItem(itemDbResolved, session_.itemVariant, resolvedSource);
    session_.storageItemSource = resolvedSource;

    if (session_.targetItemHash == 0u) {
        char buf[224];
        std::snprintf(buf, sizeof(buf),
                      "No ItemDB vehicle storage item (class 0xDD245B9C) matched liveKey=0x%08X "
                      "(scanned %u rows; diagnostic itemVariant=0x%08X not used — failed closed)",
                      session_.liveVehicleKey, session_.itemDbRowCount, session_.itemVariant);
        session_.phase   = VehicleRegPhase::Failed;
        session_.summary = buf;
        feedbackOut      = session_.summary;
        return false;
    }

    session_.declaredPersonalSlots = enumerateDeclaredItemSlots(kItemVehicleStoragePersonal);
    SlotSelectionResult slotSel{};
    session_.targetSlotHash = choosePersonalVehicleTargetSlotV4(
        invBefore, session_.declaredPersonalSlots, session_.vehInstanceId, slotSel);
    session_.reusedExistingSlot = slotSel.reusedExisting;

    if (session_.targetSlotHash == 0u || !isModifiablePersonalVehicleSlot(session_.targetSlotHash)) {
        session_.phase   = VehicleRegPhase::Failed;
        session_.summary = slotSel.detail.empty()
                               ? "Refused to write protected or full personal vehicle slot"
                               : slotSel.detail;
        feedbackOut      = session_.summary;
        return false;
    }

    // Collect existing slot metadata if reusing our own instId slot (so f_18/f_1C/f_20/f_24 can be preserved).
    bool existingHasMeta = false;
    std::array<uint32_t, 13u> existingMetaWords{};
    uint32_t existingStateId = 0u;
    if (session_.reusedExistingSlot) {
        const PersonalVehicleSlotEntry* curSlot = invBefore.findSlot(session_.targetSlotHash);
        if (curSlot && curSlot->found) {
            if (curSlot->itemHash != session_.targetItemHash) {
                session_.phase   = VehicleRegPhase::Failed;
                session_.summary = "Target slot item hash mismatch on existing instId — failed closed";
                feedbackOut      = session_.summary;
                return false;
            }
            existingHasMeta   = curSlot->hasVehMeta;
            existingMetaWords = curSlot->vehMetaWords;
            existingStateId   = curSlot->vehStateId();
        }
    }

    // Pre-resolve StoredVehicleState reuse / cap check BEFORE any mutation (twin-safe via CEntity+0xF8).
    const StoredStateReuseDecision stateDec = resolveLiveStoredVehicleStateV5(beforeSnap, session_.liveVehicleKey);
    session_.detailedActiveCount            = stateDec.detailedActiveCount;
    if (existingStateId == 0u && (stateDec.ambiguous || stateDec.alreadyReferenced)) {
        session_.phase   = VehicleRegPhase::Failed;
        session_.summary = stateDec.detail;
        feedbackOut      = session_.summary;
        return false;
    }
    if (existingStateId == 0u && !stateDec.reused && stateDec.detailedActiveCount >= 50u) {
        session_.phase   = VehicleRegPhase::Failed;
        session_.summary = "Refused: StoredVehicleState detailed pool is full (50/50) and target has no reusable live state";
        feedbackOut      = session_.summary;
        return false;
    }

    // Ensure non-zero vehInstanceId BEFORE mutating anything else (mirrors Method_155 L220373-220386).
    if (session_.vehInstanceId == 0u) {
        std::vector<uint32_t> usedIds = invBefore.otherContainerInstIds;
        for (const auto& sl : invBefore.slots) {
            if (sl.found && sl.vehInstId() != 0u) usedIds.push_back(sl.vehInstId());
        }
        for (const auto& pn : beforeSnap.propertyGarageNodes) {
            if (pn.hasVehMeta && pn.vehMetaWords[3u] != 0u) usedIds.push_back(pn.vehMetaWords[3u]);
        }
        const uint32_t minted = mintUniqueVehicleInstId(session_.modelHash, nowMs, usedIds);
        if (minted == 0u || !callSetDecorIntIfRegistered(session_.vehHandle, kDecorVehInstanceId, static_cast<int32_t>(minted))) {
            session_.phase   = VehicleRegPhase::Failed;
            session_.summary = "Could not mint/write vehicle instance ID decorator (0x45EEBD7D) — failed closed";
            feedbackOut      = session_.summary;
            return false;
        }
        session_.vehInstanceId = minted;
        session_.instIdMinted  = true;
    }

    // === ALL PRE-VALIDATION PASSED — SAFE TO APPLY ENTITY MUTATIONS & INVENTORY COMMIT ===

    // Step 1: Strip any removable street tracker BEFORE reading mods / committing inventory; fail closed if still present.
    if (session_.trackerModBefore != 0u) {
        session_.trackerRemoveCalled = callRemoveModItemFromVehicle(session_.vehHandle, session_.trackerModBefore);
        if (!callGetCurrentModItemInSlot(session_.vehHandle, kVehSlotTracker, session_.trackerModAfter)) {
            session_.trackerModAfter = session_.trackerModBefore;
        }
        session_.trackerStillPresent = (session_.trackerModAfter != 0u);
        if (session_.trackerStillPresent) {
            char buf[160]{};
            std::snprintf(buf, sizeof(buf),
                          "Refused: failed to remove tracker mod 0x%08X (still reads 0x%08X) — aborted before inventory commit",
                          session_.trackerModBefore, session_.trackerModAfter);
            session_.phase   = VehicleRegPhase::Failed;
            session_.summary = buf;
            feedbackOut      = session_.summary;
            return false;
        }
    }
    session_.trackerDecorCleared =
        callSetDecorBoolIfRegistered(session_.vehHandle, kDecorVehForceTracker, false, true);
    session_.hotwireCleared = callSetVehicleNeedsToBeHotwired(session_.vehHandle, false);

    // Step 2: Collect real CInventory vehicleMod storage items (cap 256) and resolve each child's default slot,
    // capturing the vehicle's real per-model trunk item if present.
    std::vector<uint32_t> fittedStorageMods;
    if (readFittedVehicleStorageModsGuarded(target, session_.vehHandle, fittedStorageMods)) {
        uint32_t perModelTrunk = 0u;
        session_.mods = buildStorageModSlotPairs(
            fittedStorageMods,
            [this](uint32_t childItem, uint32_t& slotOut) {
                return callItemDbGetDefaultItemSlot(childItem, session_.targetItemHash, slotOut);
            },
            &perModelTrunk);
        if (perModelTrunk != 0u) {
            session_.resolvedTrunkItem    = perModelTrunk;
            session_.trunkItemFromVehicle = true;
        }
    }

    // Step 3: Reuse existing slot or unique live StoredVehicleState (+ _SET_DETAILED_STORED_VEHICLE_STATE(id, true)),
    // falling back to _ADD_VEHICLE_TO_STORED_STATES(veh, true) only when no unreferenced live state matched.
    if (existingStateId != 0u) {
        session_.storedStateId      = existingStateId;
        session_.storedStateReused  = true;
        session_.setDetailedStateOk = callSetDetailedStoredState(session_.storedStateId, true);
        std::string upgErr;
        if (!evaluateReusedStoredStateUpgradeV5(session_.storedStateId, session_.setDetailedStateOk, upgErr)) {
            session_.phase   = VehicleRegPhase::Failed;
            session_.summary = upgErr;
            feedbackOut      = session_.summary;
            return false;
        }
    } else if (stateDec.reused && stateDec.stateId != 0u) {
        session_.storedStateId      = stateDec.stateId;
        session_.storedStateReused  = true;
        session_.setDetailedStateOk = callSetDetailedStoredState(session_.storedStateId, true);
        std::string upgErr;
        if (!evaluateReusedStoredStateUpgradeV5(session_.storedStateId, session_.setDetailedStateOk, upgErr)) {
            session_.phase   = VehicleRegPhase::Failed;
            session_.summary = upgErr;
            feedbackOut      = session_.summary;
            return false;
        }
    } else {
        if (!callAddVehicleToStoredStates(session_.vehHandle, true, session_.storedStateId) ||
            session_.storedStateId == 0u) {
            session_.phase   = VehicleRegPhase::Failed;
            session_.summary = "VEHICLE::_ADD_VEHICLE_TO_STORED_STATES(veh, true) returned 0 — failed closed";
            feedbackOut      = session_.summary;
            return false;
        }
    }

    // Step 4: Apply ONLY game-verified personal-vehicle entity flags (V5 live capture + func_3A1A82 + func_3A4394 parity).
    // Intentionally omits 0x2819DF1C=1, 0xEFBEAB71=0, transport flags 40/60, and unconditional SET_ENTITY_AS_MISSION_ENTITY.
    session_.setStolenOk         = callSetVehicleIsStolen(session_.vehHandle, false);
    session_.setOwnedOk          = callSetVehicleHasBeenOwned(session_.vehHandle, true);
    session_.keysEntitledApplied = applyDurableVehicleKeyEntitlementGuarded(
        target, session_.vehHandle, session_.entityId,
        session_.keysFlagsBefore, session_.keysFlagsAfter);
    session_.trackPosOk          = callTrackVehiclePosition(session_.vehHandle, true);
    session_.transportFlag48Ok   = callSetTransportConfigFlag(session_.vehHandle, 48, true);
    if (beforeSnap.hasTransportFlag77 && beforeSnap.transportFlag77) {
        session_.transportFlag77WasSet = true;
        session_.transportFlag77Ok     = true;
    } else {
        session_.transportFlag77WasSet = false;
        session_.transportFlag77Ok     = callSetTransportConfigFlag(session_.vehHandle, 77, true);
    }
    session_.personalFlagDecorOk = callSetDecorBoolIfRegistered(session_.vehHandle, kDecorVehPersonalFlag, true, false);

    // Step 5: Read live radio state and build exact 13-word inline vehMeta (+0x48) payload.
    if (beforeSnap.hasRadioIsOn)    session_.radioIsOn    = beforeSnap.radioIsOn;
    if (beforeSnap.hasRadioStation) session_.radioStation = beforeSnap.radioStation;
    (void)callGetRadioState(session_.vehHandle, session_.radioIsOn, session_.radioStation);

    const bool personalFlag32 = session_.personalFlagDecorOk ||
                                (beforeSnap.decorPersonalFlag.registered && beforeSnap.decorPersonalFlag.exists &&
                                 beforeSnap.decorPersonalFlag.readOk && beforeSnap.decorPersonalFlag.value);

    session_.plannedVehMeta = buildPersonalVehicleMetaWords(
        session_.activeCharHash,
        session_.vehInstanceId,
        session_.storedStateId,
        session_.variantDecor,
        session_.radioStation,
        session_.radioIsOn,
        personalFlag32,
        existingHasMeta,
        existingMetaWords,
        session_.vehMetaTagFlag64);

    // Step 6: Run first inventory phase synchronously; async CInventory flush completes in tickFollowUp().
    session_.phase = VehicleRegPhase::AddingVehicle;
    bool completedNow = false;
    executeStep(target, nowMs, completedNow);

    if (session_.phase == VehicleRegPhase::Failed) {
        feedbackOut = session_.summary;
        return false;
    }

    if (completedNow) {
        feedbackOut = session_.summary;
        return true;
    }

    char buf[224];
    std::snprintf(buf, sizeof(buf),
                  "Registering car (v5.1) 0x%08X into %s (inst=0x%08X, state=0x%08X, keys=%d, mods=%zu)...",
                  session_.targetItemHash, personalVehicleSlotName(session_.targetSlotHash),
                  session_.vehInstanceId, session_.storedStateId,
                  session_.keysEntitledApplied ? 1 : 0, session_.mods.size());
    feedbackOut = buf;
    return true;
}

void VehicleRegController::executeStep(const mm::TargetImageMatch& target,
                                       uint64_t nowMs,
                                       bool& completedOut) {
    completedOut = false;
    session_.lastStepAtMs = nowMs;

    // Owner-at-callback race guard: fail closed if active character query fails OR character swapped mid-flight.
    uint32_t liveCharHash = 0u;
    const bool charQueryOk = callGetActiveCharHash(liveCharHash);
    std::string charErr;
    if (!verifyMidFlightCharHashV5(charQueryOk, liveCharHash, session_.activeCharHash, charErr)) {
        session_.phase   = VehicleRegPhase::Failed;
        session_.summary = charErr;
        completedOut     = true;
        return;
    }

    PersonalVehicleSlotState tree{};
    if (!inspectPersonalVehicleSlot(target, tree)) {
        session_.phase   = VehicleRegPhase::Failed;
        session_.summary = "Lost access to local player inventory during vehicle registration";
        completedOut     = true;
        return;
    }

    const VehicleRegStepPlan plan = planVehicleRegStep(tree, session_);
    if (plan.failed) {
        session_.phase   = VehicleRegPhase::Failed;
        session_.summary = plan.reason;
        completedOut     = true;
        return;
    }

    const uint32_t slotHash = session_.targetSlotHash;
    const char* slotName    = personalVehicleSlotName(slotHash);
    const PersonalVehicleSlotEntry* slot = tree.findSlot(slotHash);

    if (plan.finished && slot && slot->found && canCompleteVehicleRegV5(session_)) {
        session_.finalVehGuidLo  = slot->guidLo;
        session_.finalVehGuidHi  = slot->guidHi;
        session_.committedByte44 = slot->committedByte44;
        session_.phase           = VehicleRegPhase::Completed;
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "Car registered (Exp v5.1): %s item=0x%08X inst=0x%08X state=0x%08X(reused=%d) bind=%d/%d owner=%d b44=0x%02X mods=%u/%zu",
                      slotName, session_.targetItemHash,
                      session_.vehInstanceId, session_.storedStateId,
                      session_.storedStateReused ? 1 : 0,
                      session_.entityBindApplied ? 1 : 0,
                      session_.entityBindVerified ? 1 : 0,
                      session_.setEntityOwnerOk ? 1 : 0,
                      static_cast<unsigned>(session_.committedByte44),
                      session_.modsSubmittedCount, session_.mods.size());
        session_.summary = buf;
        completedOut     = true;
        return;
    }

    // Phase 1: add vehicle storage item into free declared slot.
    if (!slot || !slot->found) {
        session_.phase = VehicleRegPhase::AddingVehicle;
        if (!session_.addVehSubmitted) {
            uint32_t txId = 0xFFFFFFFFu;
            if (submitDirectInventoryAdd(target, session_.targetItemHash, 1,
                                         tree.personalGuidLo, tree.personalGuidHi,
                                         slotHash, txId)) {
                session_.addVehSubmitted = true;
                session_.addVehTxId      = txId;
            } else {
                session_.phase   = VehicleRegPhase::Failed;
                session_.summary = std::string("CInventory rejected add of storage item into ") + slotName;
                completedOut     = true;
                return;
            }
        }
        if (!inspectPersonalVehicleSlot(target, tree)) return;
        slot = tree.findSlot(slotHash);
        if (!slot || !slot->found || slot->itemHash != session_.targetItemHash || !slot->guidValid()) {
            return;
        }
    }

    // Guard against another instance occupying the slot before writing inline vehMeta.
    if (slot->itemHash != session_.targetItemHash ||
        (slot->vehInstId() != 0u && slot->vehInstId() != session_.vehInstanceId)) {
        session_.phase   = VehicleRegPhase::Failed;
        session_.summary = std::string(slotName) + " changed owner/item mid-registration — failed closed";
        completedOut     = true;
        return;
    }

    // Phase 2: write inline CInventoryVehicleItemData (+0x48) & verify exact readback.
    // Never poke CInventoryItem+0x44 blindly; read back and report committedByte44 as created by TREE_ADD_ENTRY.
    if (!session_.vehMetaWritten) {
        session_.phase           = VehicleRegPhase::WritingMeta;
        session_.finalVehGuidLo  = slot->guidLo;
        session_.finalVehGuidHi  = slot->guidHi;
        session_.committedByte44 = slot->committedByte44;
        if (!writePersonalVehicleMetaInPlace(target, slotHash, session_.targetItemHash,
                                             slot->guidLo, slot->guidHi,
                                             session_.plannedVehMeta, session_.writtenVehMeta)) {
            session_.phase   = VehicleRegPhase::Failed;
            session_.summary = std::string("Failed writing/verifying inline vehMeta (+0x48) on ") + slotName;
            completedOut     = true;
            return;
        }
        session_.vehMetaWritten = true;
    }

    // Phase 2b: bind live vehicle entity -> committed raw inventory node GUID via official native
    // INVENTORY::_SET_ITEM_FOR_ENTITY (0x9B10D2F10DC7C11E; allocates slot-0x59 component 0x21 on demand via
    // 0x14052A0C0 when absent on fresh street cars, validates GUID in inventory, and calls 0x05DE4A50 + slot-0x77 notify),
    // verify via ENTITY::_GET_INFO_FOR_ITEM_ON_ENTITY, and set owner via ENTITY::_SET_ENTITY_OWNER(veh, playerPed).
    if (session_.vehMetaWritten && !session_.entityBindAttempted) {
        session_.entityBindAttempted = true;
        session_.entityBindApplied   = callSetItemForEntity(
            session_.playerInvId, session_.vehHandle, slot->guidLo, slot->guidHi);
        if (session_.entityBindApplied) {
            (void)readBindCompPtrGuarded(target, session_.vehHandle, session_.bindCompPtr);
        }

        bool readbackOk = false;
        if (session_.entityBindApplied) {
            readbackOk = callGetEntityItemBinding(session_.vehHandle,
                                                  session_.bindReadbackInvId,
                                                  session_.bindReadbackRawLo,
                                                  session_.bindReadbackRawHi);
        }
        const bool bindMatched = session_.entityBindApplied && readbackOk &&
                                 session_.bindReadbackInvId == session_.playerInvId &&
                                 session_.bindReadbackRawLo == slot->guidLo &&
                                 session_.bindReadbackRawHi == slot->guidHi;
        if (bindMatched) {
            session_.setEntityOwnerOk = callSetEntityOwner(session_.vehHandle, session_.playerPed);
        }

        std::string postBindErr;
        if (!evaluatePostBindAndOwnerGateV5(session_.entityBindApplied,
                                            readbackOk,
                                            session_.playerInvId,
                                            slot->guidLo,
                                            slot->guidHi,
                                            session_.bindReadbackInvId,
                                            session_.bindReadbackRawLo,
                                            session_.bindReadbackRawHi,
                                            session_.setEntityOwnerOk,
                                            session_.entityBindVerified,
                                            postBindErr)) {
            session_.phase   = VehicleRegPhase::Failed;
            session_.summary = postBindErr;
            completedOut     = true;
            return;
        }
    }

    // Phase 3: add per-model trunk + fitted storage mods (real CInventory tx commits after vehMeta write,
    // triggering 0x00DAABA0 -> 0x00DAAC10 -> 0x00DAACB0 dirty notification).
    if (slot->found && slot->itemHash == session_.targetItemHash && slot->guidValid() &&
        canCompleteVehicleRegV5(session_)) {
        session_.phase           = VehicleRegPhase::AddingChildren;
        session_.finalVehGuidLo  = slot->guidLo;
        session_.finalVehGuidHi  = slot->guidHi;
        session_.committedByte44 = slot->committedByte44;

        const VehicleRegStepPlan childPlan = planVehicleRegStep(tree, session_);
        if (childPlan.submitAddTrunk) {
            uint32_t txId = 0xFFFFFFFFu;
            if (submitDirectInventoryAdd(target, session_.resolvedTrunkItem, 1,
                                         slot->guidLo, slot->guidHi,
                                         kSlotIdTrunk, txId)) {
                session_.trunkSubmitted   = true;
                session_.trunkTxId        = txId;
                session_.dirtyTxAfterMeta = true;
            }
        }

        for (size_t idx : childPlan.submitModIndices) {
            if (idx >= session_.mods.size()) continue;
            auto& m = session_.mods[idx];
            uint32_t txId = 0xFFFFFFFFu;
            if (submitDirectInventoryAdd(target, m.itemHash, 1,
                                         slot->guidLo, slot->guidHi,
                                         m.slotHash, txId)) {
                m.submitted               = true;
                m.txId                    = txId;
                ++session_.modsSubmittedCount;
                session_.dirtyTxAfterMeta = true;
            }
        }

        if (inspectPersonalVehicleSlot(target, tree)) {
            const PersonalVehicleSlotEntry* postSlot = tree.findSlot(slotHash);
            const VehicleRegStepPlan post = planVehicleRegStep(tree, session_);
            if (post.finished && postSlot) {
                session_.finalVehGuidLo  = postSlot->guidLo;
                session_.finalVehGuidHi  = postSlot->guidHi;
                session_.committedByte44 = postSlot->committedByte44;
                session_.phase           = VehicleRegPhase::Completed;
                char buf[256];
                std::snprintf(buf, sizeof(buf),
                              "Car registered (Exp v5.1): %s item=0x%08X inst=0x%08X state=0x%08X(reused=%d) bind=%d/%d owner=%d b44=0x%02X mods=%u/%zu",
                              slotName, session_.targetItemHash,
                              session_.vehInstanceId, session_.storedStateId,
                              session_.storedStateReused ? 1 : 0,
                              session_.entityBindApplied ? 1 : 0,
                              session_.entityBindVerified ? 1 : 0,
                              session_.setEntityOwnerOk ? 1 : 0,
                              static_cast<unsigned>(session_.committedByte44),
                              session_.modsSubmittedCount, session_.mods.size());
                session_.summary = buf;
                completedOut     = true;
            }
        }
    }
}

bool VehicleRegController::tickFollowUp(const mm::TargetImageMatch& target,
                                        uint64_t nowMs,
                                        bool storyBlocked,
                                        bool& completedOkOut,
                                        std::string& feedbackOut) {
    completedOkOut = false;
    feedbackOut.clear();
    if (!session_.active()) return false;

    if (storyBlocked) {
        session_.phase   = VehicleRegPhase::Failed;
        session_.summary = "Story Lock paused experimental car registration";
        feedbackOut      = session_.summary;
        return true;
    }

    if (nowMs >= session_.lastStepAtMs && (nowMs - session_.lastStepAtMs) < kVehicleRegStepIntervalMs) {
        return false;
    }

    bool doneNow = false;
    executeStep(target, nowMs, doneNow);
    if (doneNow) {
        completedOkOut = (session_.phase == VehicleRegPhase::Completed);
        feedbackOut    = session_.summary;
        return true;
    }

    if (nowMs >= session_.startedAtMs && (nowMs - session_.startedAtMs) >= kVehicleRegTimeoutMs) {
        PersonalVehicleSlotState finalTree{};
        const PersonalVehicleSlotEntry* finalSlot = nullptr;
        const bool materialized = inspectPersonalVehicleSlot(target, finalTree) &&
                                  (finalSlot = finalTree.findSlot(session_.targetSlotHash)) != nullptr &&
                                  finalSlot->found &&
                                  finalSlot->itemHash == session_.targetItemHash;
        const char* slotName = personalVehicleSlotName(session_.targetSlotHash);
        if (materialized && canCompleteVehicleRegV5(session_)) {
            session_.finalVehGuidLo  = finalSlot->guidLo;
            session_.finalVehGuidHi  = finalSlot->guidHi;
            session_.committedByte44 = finalSlot->committedByte44;
            session_.phase           = VehicleRegPhase::Completed;
            completedOkOut           = true;
            char buf[256];
            std::snprintf(buf, sizeof(buf),
                          "Car registered (Exp v5.1, partial children): %s item=0x%08X inst=0x%08X state=0x%08X bind=%d/%d owner=%d mods=%u/%zu",
                          slotName, session_.targetItemHash, session_.vehInstanceId, session_.storedStateId,
                          session_.entityBindApplied ? 1 : 0,
                          session_.entityBindVerified ? 1 : 0,
                          session_.setEntityOwnerOk ? 1 : 0,
                          session_.modsSubmittedCount, session_.mods.size());
            session_.summary = buf;
        } else {
            session_.phase   = VehicleRegPhase::Failed;
            completedOkOut   = false;
            session_.summary = std::string("Timed out waiting for ") + slotName + " CInventory commit/vehMeta/bind";
        }
        feedbackOut = session_.summary;
        return true;
    }
    return false;
}

}  // namespace kuro
