#include "vehicle_reg.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace kuro {
namespace {

using VehHandleToEntityFn = void*(__fastcall*)(const EntityHandle16* handle);
using VehIdToInvCompFn    = void*(__fastcall*)(uint32_t entityId);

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

bool readFittedModsRawSeh(uintptr_t handleFnVa,
                          uintptr_t invCompFnVa,
                          const EntityHandle16& vehHandle,
                          uint32_t* rawModsOut,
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
        const auto* compBytes  = reinterpret_cast<const uint8_t*>(comp);
        const uint32_t count   = *reinterpret_cast<const volatile uint32_t*>(compBytes + 0x304u);
        const auto* ptrArray   = *reinterpret_cast<const uint8_t* const* const volatile*>(compBytes + 0x308u);
        if (!ptrArray || count == 0u) return true;

        const uint32_t lim = (count < maxMods) ? count : maxMods;
        for (uint32_t i = 0u; i < lim; ++i) {
            const uint8_t* itemRec = ptrArray[i];
            if (!itemRec) continue;
            const uint32_t modKey = *reinterpret_cast<const volatile uint32_t*>(itemRec + 0x20u);
            if (modKey != 0u) {
                rawModsOut[countOut++] = modKey;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        countOut = 0u;
        return false;
    }
}

bool readFittedVehicleModsGuarded(const mm::TargetImageMatch& target,
                                  const EntityHandle16& vehHandle,
                                  std::vector<uint32_t>& modItemsOut) noexcept {
    modItemsOut.clear();
    if (!target.vehicleDiagMatched || !target.vehicleRegMatched || !vehHandle.valid()) return false;
    const uintptr_t handleFnVa  = target.vehicleDiagVa(mm::kRvaVehHandleToEntity);
    const uintptr_t invCompFnVa = target.vehicleRegVa(mm::kRvaVehIdToInvComp);
    if (handleFnVa == 0u || invCompFnVa == 0u) return false;

    uint32_t rawMods[kVehicleRegMaxMods]{};
    uint32_t rawCount = 0u;
    if (!readFittedModsRawSeh(handleFnVa, invCompFnVa, vehHandle, rawMods,
                              static_cast<uint32_t>(kVehicleRegMaxMods), rawCount)) {
        return false;
    }

    try {
        std::unordered_set<uint32_t> seen;
        modItemsOut.reserve(rawCount);
        for (uint32_t i = 0u; i < rawCount; ++i) {
            if (seen.insert(rawMods[i]).second) {
                modItemsOut.push_back(rawMods[i]);
            }
        }
        return true;
    } catch (...) {
        modItemsOut.clear();
        return false;
    }
}

const char* phaseName(VehicleRegPhase p) noexcept {
    switch (p) {
    case VehicleRegPhase::Idle:             return "Idle";
    case VehicleRegPhase::RemovingOldSlot0: return "RemovingOldSlot0";
    case VehicleRegPhase::AddingVehicle:    return "AddingVehicle";
    case VehicleRegPhase::AddingChildren:   return "AddingChildren";
    case VehicleRegPhase::Completed:        return "Completed";
    case VehicleRegPhase::Failed:           return "Failed";
    default:                                return "Unknown";
    }
}

}  // namespace

bool isSupportedRoadVehicleClass(int32_t vehClass) noexcept {
    if (vehClass < 0) return false;
    // Reject boats (14), helicopters (15), planes (16), and trains (21).
    if (vehClass == 14 || vehClass == 15 || vehClass == 16 || vehClass == 21) return false;
    return true;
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
    if (!tree.inventoryLoaded || !tree.personalFound || !tree.personalGuidValid()) {
        plan.failed = true;
        plan.reason = "vehicle_storage_personal container not found in local player inventory";
        return plan;
    }
    if (session.targetItemHash == 0u) {
        plan.failed = true;
        plan.reason = "target vehicle catalog item hash is zero";
        return plan;
    }

    // Phase 1: if slotid_vehicle_0 currently holds a DIFFERENT car, remove it cleanly before adding ours.
    if (tree.slot0Found && tree.slot0ItemHash != session.targetItemHash) {
        if (!session.removeSubmitted) {
            plan.submitRemoveOldSlot0 = true;
            plan.oldSlot0ItemHash     = tree.slot0ItemHash;
        }
        return plan;
    }

    // Phase 2: slotid_vehicle_0 is empty -> add our target vehicle item.
    if (!tree.slot0Found) {
        if (!session.addVehSubmitted) {
            plan.submitAddVehicle = true;
        }
        return plan;
    }

    // Phase 3: slotid_vehicle_0 holds targetItemHash! Ensure slotid_trunk + fitted mods exist under it.
    if (!tree.slot0GuidValid()) {
        return plan;
    }

    const bool hasTrunk = tree.slot0HasChildSlot(kSlotIdTrunk);
    if (!hasTrunk && !session.trunkSubmitted) {
        plan.submitAddTrunk = true;
    }

    bool anyModMissing = false;
    for (size_t i = 0u; i < session.mods.size(); ++i) {
        const auto& m = session.mods[i];
        if (m.itemHash == 0u || m.slotHash == 0u || m.slotHash == kSlotIdTrunk) continue;
        if (tree.slot0HasChildSlot(m.slotHash)) continue;
        anyModMissing = true;
        if (!m.submitted) {
            plan.submitModIndices.push_back(i);
        }
    }

    if (hasTrunk && !anyModMissing) {
        plan.finished = true;
        plan.reason   = "slotid_vehicle_0 materialized with trunk and fitted mods";
        return plan;
    }

    // Also finish cleanly once trunk + every pending mod tx has been submitted and trunk is present (or no more txs to submit and trunk arrived).
    if (hasTrunk && plan.submitModIndices.empty() && session.modsSubmittedCount >= session.mods.size()) {
        plan.finished = true;
        plan.reason   = "slotid_vehicle_0 materialized and all mod transactions submitted";
    }
    return plan;
}

std::string formatVehicleRegReport(const VehicleRegSession& s) {
    std::ostringstream ss;
    char buf[256];

    ss << "Kuro MDRenu Experimental Vehicle Registration Report (v0.2.1 DevMode)\n";
    ss << "phase=" << phaseName(s.phase)
       << " startedMs=" << s.startedAtMs
       << " lastStepMs=" << s.lastStepAtMs << "\n";
    ss << "summary=" << s.summary << "\n";

    std::snprintf(buf, sizeof(buf),
                  "vehHandle=0x%016llX:%016llX model=0x%016llX class=%d\n",
                  static_cast<unsigned long long>(s.vehHandle.lo),
                  static_cast<unsigned long long>(s.vehHandle.hi),
                  static_cast<unsigned long long>(s.modelHash),
                  s.vehClass);
    ss << buf;

    std::snprintf(buf, sizeof(buf),
                  "currentVehItem=0x%08X targetCatalogItem=0x%08X storedStateId=0x%08X\n",
                  s.currentVehItem, s.targetItemHash, s.storedStateId);
    ss << buf;

    ss << "itemDbCandidates(" << s.itemDbCandidates.size() << "):";
    for (uint32_t k : s.itemDbCandidates) {
        std::snprintf(buf, sizeof(buf), " 0x%08X", k);
        ss << buf;
    }
    ss << "\n";

    ss << "nativeFlags: setStolen=" << (s.setStolenOk ? 1 : 0)
       << " setOwned=" << (s.setOwnedOk ? 1 : 0)
       << " setMission=" << (s.setMissionOk ? 1 : 0) << "\n";

    std::snprintf(buf, sizeof(buf),
                  "inventoryTx: removeSubmitted=%d oldItem=0x%08X removeTx=0x%08X "
                  "addVehSubmitted=%d addVehTx=0x%08X trunkSubmitted=%d trunkTx=0x%08X "
                  "modsSubmitted=%u/%zu finalGuid=0x%016llX:%016llX\n",
                  s.removeSubmitted ? 1 : 0, s.removedOldItemHash, s.removeTxId,
                  s.addVehSubmitted ? 1 : 0, s.addVehTxId,
                  s.trunkSubmitted ? 1 : 0, s.trunkTxId,
                  s.modsSubmittedCount, s.mods.size(),
                  static_cast<unsigned long long>(s.finalVehGuidLo),
                  static_cast<unsigned long long>(s.finalVehGuidHi));
    ss << buf;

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
    filenameOut.clear();
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char nameBuf[96];
    std::snprintf(nameBuf, sizeof(nameBuf),
                  "KuroVehicleReg_%04u%02u%02u_%02u%02u%02u.txt",
                  static_cast<unsigned>(st.wYear),
                  static_cast<unsigned>(st.wMonth),
                  static_cast<unsigned>(st.wDay),
                  static_cast<unsigned>(st.wHour),
                  static_cast<unsigned>(st.wMinute),
                  static_cast<unsigned>(st.wSecond));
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

    caps_.setIsStolen       = resolveExact("VEHICLE::SET_VEHICLE_IS_STOLEN",                 kNatVehSetIsStolen);
    caps_.setHasBeenOwned   = resolveExact("VEHICLE::SET_VEHICLE_HAS_BEEN_OWNED_BY_PLAYER",  kNatVehSetHasBeenOwnedByPlayer);
    caps_.setMissionEntity  = resolveExact("ENTITY::SET_ENTITY_AS_MISSION_ENTITY",           kNatEntSetAsMissionEntity);
    caps_.addToStoredStates = resolveExact("VEHICLE::_ADD_VEHICLE_TO_STORED_STATES",         kNatVehAddToStoredStates);
    caps_.getModelFromItem  = resolveExact("VEHICLE::_GET_VEHICLE_MODEL_FROM_ITEM",          kNatVehGetModelFromItem);
    caps_.getModItemSlot    = resolveExact("VEHICLE::_GET_VEHICLE_MOD_ITEM_SLOT",            kNatVehGetModItemSlot);
    caps_.getCurrentVehItem = resolveExact("VEHICLE::_GET_CURRENT_VEHICLE_ITEM",             kNatVehGetCurrentVehicleItem);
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

bool VehicleRegController::callSetEntityAsMissionEntity(const EntityHandle16& veh,
                                                        bool scriptHost,
                                                        bool clearOnUnload) {
    if (!caps_.setMissionEntity || !veh.valid() || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_handle({veh.lo, veh.hi});
    call.push_bool(scriptHost);
    call.push_bool(clearOnUnload);
    return host_.invoke_native(kNatEntSetAsMissionEntity, call) == VISE_OK;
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
    if (!target.unlockMatched || !target.vehicleDiagMatched || !target.vehicleRegMatched) {
        feedbackOut = "Register Current Car unavailable: required 1.0.2.1 anchors did not match";
        return false;
    }
    if (!host_.has_natives()) {
        feedbackOut = "Register Current Car unavailable: live VISE natives not active";
        return false;
    }
    if (!beforeSnap.currentVeh.valid()) {
        feedbackOut = "Sit inside a road car before registering";
        return false;
    }
    if (!beforeSnap.hasModelHash || beforeSnap.modelHash == 0u) {
        feedbackOut = "Could not read current vehicle model hash";
        return false;
    }
    if (!beforeSnap.hasVehClass || !isSupportedRoadVehicleClass(beforeSnap.vehClass)) {
        feedbackOut = "Register Current Car supports road vehicles only (boats/aircraft/trains excluded)";
        return false;
    }

    PersonalVehicleSlotState invBefore{};
    if (!inspectPersonalVehicleSlot(target, invBefore) || !invBefore.inventoryLoaded ||
        !invBefore.personalFound || !invBefore.personalGuidValid()) {
        feedbackOut = "vehicle_storage_personal container not found in local player inventory";
        return false;
    }

    session_.reset();
    session_.startedAtMs   = nowMs;
    session_.lastStepAtMs  = nowMs;
    session_.vehHandle     = beforeSnap.currentVeh;
    session_.modelHash     = beforeSnap.modelHash;
    session_.vehClass      = beforeSnap.vehClass;
    session_.hasBeforeSnap = true;
    session_.beforeSnap    = beforeSnap;

    (void)callGetCurrentVehicleItem(session_.vehHandle, session_.currentVehItem);
    (void)queryItemDbModelItemKeysGuarded(target, session_.modelHash, session_.itemDbCandidates);

    session_.targetItemHash = pickVehicleCatalogItem(
        session_.currentVehItem,
        session_.itemDbCandidates,
        session_.modelHash,
        [this](uint32_t itemKey, uint64_t& modelOut) {
            return callGetVehicleModelFromItem(itemKey, modelOut);
        });

    if (session_.targetItemHash == 0u) {
        session_.phase   = VehicleRegPhase::Failed;
        session_.summary = "No verified ItemDB vehicle catalog key matched current model";
        feedbackOut      = session_.summary;
        return false;
    }

    // Collect currently fitted mod items + their inventory slot hashes before mutating anything.
    std::vector<uint32_t> fittedModItems;
    if (readFittedVehicleModsGuarded(target, session_.vehHandle, fittedModItems)) {
        std::unordered_set<uint32_t> usedSlots;
        usedSlots.insert(kSlotIdTrunk);
        for (uint32_t modItem : fittedModItems) {
            uint32_t slotHash = 0u;
            if (!callGetVehicleModItemSlot(modItem, slotHash) || slotHash == 0u) continue;
            if (!usedSlots.insert(slotHash).second) continue;
            VehicleModSlotPair pair{};
            pair.itemHash = modItem;
            pair.slotHash = slotHash;
            session_.mods.push_back(pair);
        }
    }

    // Step 1: Live entity flags & persistent-candidate stored-state snapshot.
    session_.setStolenOk  = callSetVehicleIsStolen(session_.vehHandle, false);
    session_.setOwnedOk   = callSetVehicleHasBeenOwned(session_.vehHandle, true);
    session_.setMissionOk = callSetEntityAsMissionEntity(session_.vehHandle, true, true);
    (void)callAddVehicleToStoredStates(session_.vehHandle, true, session_.storedStateId);

    // Step 2: Run first inventory phase synchronously; any async CInventory flush completes in tickFollowUp().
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

    char buf[192];
    std::snprintf(buf, sizeof(buf),
                  "Registering car 0x%08X into slotid_vehicle_0 (state=0x%08X, mods=%zu)...",
                  session_.targetItemHash, session_.storedStateId, session_.mods.size());
    feedbackOut = buf;
    return true;
}

void VehicleRegController::executeStep(const mm::TargetImageMatch& target,
                                       uint64_t nowMs,
                                       bool& completedOut) {
    completedOut = false;
    session_.lastStepAtMs = nowMs;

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

    if (plan.finished) {
        session_.finalVehGuidLo = tree.slot0GuidLo;
        session_.finalVehGuidHi = tree.slot0GuidHi;
        session_.phase          = VehicleRegPhase::Completed;
        char buf[192];
        std::snprintf(buf, sizeof(buf),
                      "Car registered (Exp): item=0x%08X state=0x%08X mods=%u/%zu",
                      session_.targetItemHash, session_.storedStateId,
                      session_.modsSubmittedCount, session_.mods.size());
        session_.summary = buf;
        completedOut     = true;
        return;
    }

    if (plan.submitRemoveOldSlot0) {
        session_.phase = VehicleRegPhase::RemovingOldSlot0;
        uint32_t txId  = 0xFFFFFFFFu;
        if (submitDirectInventoryRemovePersonalSlot0(target, plan.oldSlot0ItemHash, txId)) {
            session_.removeSubmitted    = true;
            session_.removedOldItemHash = plan.oldSlot0ItemHash;
            session_.removeTxId         = txId;
        } else {
            session_.phase   = VehicleRegPhase::Failed;
            session_.summary = "CInventory rejected removal of existing slotid_vehicle_0 car";
            completedOut     = true;
            return;
        }
        // Re-inspect immediately in case removal applied synchronously.
        if (!inspectPersonalVehicleSlot(target, tree)) return;
        if (tree.slot0Found && tree.slot0ItemHash != session_.targetItemHash) return;
    }

    if (!tree.slot0Found) {
        session_.phase = VehicleRegPhase::AddingVehicle;
        if (!session_.addVehSubmitted) {
            uint32_t txId = 0xFFFFFFFFu;
            if (submitDirectInventoryAdd(target, session_.targetItemHash, 1,
                                         tree.personalGuidLo, tree.personalGuidHi,
                                         kSlotIdVehicle0, txId)) {
                session_.addVehSubmitted = true;
                session_.addVehTxId      = txId;
            } else {
                session_.phase   = VehicleRegPhase::Failed;
                session_.summary = "CInventory rejected add of vehicle item into slotid_vehicle_0";
                completedOut     = true;
                return;
            }
        }
        // Re-inspect immediately in case CInventory applied the add synchronously.
        if (!inspectPersonalVehicleSlot(target, tree) || !tree.slot0Found ||
            tree.slot0ItemHash != session_.targetItemHash || !tree.slot0GuidValid()) {
            return;
        }
    }

    if (tree.slot0Found && tree.slot0ItemHash == session_.targetItemHash && tree.slot0GuidValid()) {
        session_.phase          = VehicleRegPhase::AddingChildren;
        session_.finalVehGuidLo = tree.slot0GuidLo;
        session_.finalVehGuidHi = tree.slot0GuidHi;

        const VehicleRegStepPlan childPlan = planVehicleRegStep(tree, session_);
        if (childPlan.submitAddTrunk) {
            uint32_t txId = 0xFFFFFFFFu;
            if (submitDirectInventoryAdd(target, kItemVehicleTrunkDefault, 1,
                                         tree.slot0GuidLo, tree.slot0GuidHi,
                                         kSlotIdTrunk, txId)) {
                session_.trunkSubmitted = true;
                session_.trunkTxId      = txId;
            }
        }

        for (size_t idx : childPlan.submitModIndices) {
            if (idx >= session_.mods.size()) continue;
            auto& m = session_.mods[idx];
            uint32_t txId = 0xFFFFFFFFu;
            if (submitDirectInventoryAdd(target, m.itemHash, 1,
                                         tree.slot0GuidLo, tree.slot0GuidHi,
                                         m.slotHash, txId)) {
                m.submitted = true;
                m.txId      = txId;
                ++session_.modsSubmittedCount;
            }
        }

        // Re-check completion after synchronous flush.
        if (inspectPersonalVehicleSlot(target, tree)) {
            const VehicleRegStepPlan post = planVehicleRegStep(tree, session_);
            if (post.finished) {
                session_.finalVehGuidLo = tree.slot0GuidLo;
                session_.finalVehGuidHi = tree.slot0GuidHi;
                session_.phase          = VehicleRegPhase::Completed;
                char buf[192];
                std::snprintf(buf, sizeof(buf),
                              "Car registered (Exp): item=0x%08X state=0x%08X mods=%u/%zu",
                              session_.targetItemHash, session_.storedStateId,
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
        const bool materialized = inspectPersonalVehicleSlot(target, finalTree) &&
                                  finalTree.slot0Found &&
                                  finalTree.slot0ItemHash == session_.targetItemHash;
        if (materialized) {
            session_.finalVehGuidLo = finalTree.slot0GuidLo;
            session_.finalVehGuidHi = finalTree.slot0GuidHi;
            session_.phase          = VehicleRegPhase::Completed;
            completedOkOut          = true;
            char buf[192];
            std::snprintf(buf, sizeof(buf),
                          "Car registered (Exp, partial children): item=0x%08X state=0x%08X mods=%u/%zu",
                          session_.targetItemHash, session_.storedStateId,
                          session_.modsSubmittedCount, session_.mods.size());
            session_.summary = buf;
        } else {
            session_.phase   = VehicleRegPhase::Failed;
            completedOkOut   = false;
            session_.summary = "Timed out waiting for slotid_vehicle_0 CInventory commit";
        }
        feedbackOut = session_.summary;
        return true;
    }
    return false;
}

}  // namespace kuro
