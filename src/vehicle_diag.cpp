#include "vehicle_diag.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

namespace kuro {

namespace {

template <typename T>
bool readPodGuarded(uintptr_t addr, T& out) noexcept {
    if (addr == 0u) return false;
    __try {
        T tmp{};
        std::memcpy(&tmp, reinterpret_cast<const void*>(addr), sizeof(T));
        out = tmp;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool readBytesGuarded(uintptr_t addr, uint8_t* dst, std::size_t len) noexcept {
    if (addr == 0u || !dst || len == 0u) return false;
    __try {
        std::memcpy(dst, reinterpret_cast<const void*>(addr), len);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

using HandleToEntityFn = void*(__fastcall*)(const EntityHandle16*);
using IdToObjFn        = void*(__fastcall*)(uint32_t);

uintptr_t callHandleToEntityGuarded(uintptr_t fnAddr, const EntityHandle16& handle) noexcept {
    if (fnAddr == 0u || !handle.valid()) return 0u;
    __try {
        auto fn = reinterpret_cast<HandleToEntityFn>(fnAddr);
        EntityHandle16 copy = handle;
        return reinterpret_cast<uintptr_t>(fn(&copy));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0u;
    }
}

uintptr_t callIdToObjGuarded(uintptr_t fnAddr, uint32_t entityId) noexcept {
    if (fnAddr == 0u) return 0u;
    __try {
        auto fn = reinterpret_cast<IdToObjFn>(fnAddr);
        return reinterpret_cast<uintptr_t>(fn(entityId));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0u;
    }
}

void readVehicleStructsGuarded(const mm::TargetImageMatch& target,
                               const EntityHandle16& vehHandle,
                               VehicleStructDiag& out) noexcept {
    out                = {};
    out.anchorsMatched = target.vehicleDiagMatched;
    out.imageBase      = target.coreMatched ? target.imageBase : 0u;
    if (!target.vehicleDiagMatched || !vehHandle.valid()) return;

    const uintptr_t ent = callHandleToEntityGuarded(target.vehicleDiagVa(mm::kRvaVehHandleToEntity), vehHandle);
    if (ent == 0u) return;

    uint32_t packedId = 0u;
    uint32_t flagsE8  = 0u;
    if (!readPodGuarded(ent + kEntityOffPackedId, packedId)) return;
    (void)readPodGuarded(ent + kEntityOffStatusFlags, flagsE8);
    out.hasEntity     = true;
    out.entityPtr     = ent;
    out.entityId      = packedId;
    out.entityFlagsE8 = flagsE8;

    const uintptr_t cveh = callIdToObjGuarded(target.vehicleDiagVa(mm::kRvaVehIdToCVehicle), packedId);
    if (cveh != 0u) {
        uint32_t fE0 = 0u;
        if (readPodGuarded(cveh + kCVehOffStatusFlags, fE0)) {
            out.hasCVeh     = true;
            out.cvehPtr     = cveh;
            out.cvehFlagsE0 = fE0;
            (void)readPodGuarded(cveh, out.cvehVtable);
            out.hasCVehWindow = readBytesGuarded(cveh + kCVehDumpWindowBase, out.cvehWindow.data(), out.cvehWindow.size());
        }
    }

    const uintptr_t keys = callIdToObjGuarded(target.vehicleDiagVa(mm::kRvaVehIdToKeysObj), packedId);
    if (keys != 0u) {
        uint32_t kf10 = 0u;
        uint8_t  kb11 = 0u;
        uint8_t  kb12 = 0u;
        if (readPodGuarded(keys + kKeysOffFlags10, kf10) &&
            readPodGuarded(keys + kKeysOffByte11, kb11) &&
            readPodGuarded(keys + kKeysOffByte12, kb12)) {
            out.hasKeys     = true;
            out.keysPtr     = keys;
            out.keysFlags10 = kf10;
            out.keysByte11  = kb11;
            out.keysByte12  = kb12;
        }
    }

    const uintptr_t events = callIdToObjGuarded(target.vehicleDiagVa(mm::kRvaVehIdToEventsObj), packedId);
    if (events != 0u) {
        uint32_t ef10 = 0u;
        if (readPodGuarded(events + kEventsOffFlags10, ef10)) {
            out.hasEvents     = true;
            out.eventsPtr     = events;
            out.eventsFlags10 = ef10;
        }
    }
}

void readStoredVehicleRegistryGuarded(const mm::TargetImageMatch& target,
                                      bool& hasRegistryOut,
                                      uint32_t& countOut,
                                      std::vector<StoredVehicleEntryDiag>& entriesOut) {
    hasRegistryOut = false;
    countOut       = 0u;
    entriesOut.clear();
    if (!target.vehicleDiagMatched || target.imageBase == 0u) return;

    uint32_t count = 0u;
    if (!readPodGuarded(target.imageBase + mm::kRvaStoredVehCount, count)) return;
    hasRegistryOut = true;
    countOut       = count;
    if (count == 0u) return;

    uintptr_t arrayPtr = 0u;
    if (!readPodGuarded(target.imageBase + mm::kRvaStoredVehArrayPtr, arrayPtr) || arrayPtr == 0u) {
        return;
    }

    const uint32_t limit = std::min<uint32_t>(count, kStoredVehMaxEntries);
    entriesOut.reserve(limit);
    for (uint32_t i = 0u; i < limit; ++i) {
        uintptr_t entryPtr = 0u;
        if (!readPodGuarded(arrayPtr + static_cast<uintptr_t>(i) * sizeof(uintptr_t), entryPtr) || entryPtr == 0u) {
            continue;
        }
        StoredVehicleEntryDiag e{};
        e.index    = i;
        e.entryPtr = entryPtr;
        if (!readPodGuarded(entryPtr, e.qword0)) continue;
        e.bit32 = ((e.qword0 >> 32u) & 1ull) != 0ull;
        (void)readPodGuarded(entryPtr + 0x08u, e.byte8);
        e.detailedActive = ((e.byte8 >> 2u) & 1u) != 0u;
        (void)readPodGuarded(entryPtr + 0x10u, e.stateId);
        e.hasRawBytes = readBytesGuarded(entryPtr, e.rawBytes.data(), e.rawBytes.size());
        entriesOut.push_back(e);
    }
}

std::string formatHandle(const EntityHandle16& h) {
    if (!h.valid()) return "0x0";
    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "0x%016llX:%016llX",
                  static_cast<unsigned long long>(h.lo),
                  static_cast<unsigned long long>(h.hi));
    return buf;
}

std::string formatPtrOrRva(uintptr_t ptr, uintptr_t base) {
    if (ptr == 0u) return "0x0";
    char buf[64]{};
    if (base != 0u && ptr >= base && (ptr - base) < 0x20000000ull) {
        std::snprintf(buf, sizeof(buf), "base+0x%08llX", static_cast<unsigned long long>(ptr - base));
    } else {
        std::snprintf(buf, sizeof(buf), "0x%llX", static_cast<unsigned long long>(ptr));
    }
    return buf;
}

void appendHexDump(std::ostringstream& ss, uint32_t baseOff, const uint8_t* data, std::size_t size) {
    for (std::size_t row = 0u; row < size; row += 16u) {
        char hdr[24]{};
        std::snprintf(hdr, sizeof(hdr), "  +0x%03X:", static_cast<unsigned>(baseOff + row));
        ss << hdr;
        const std::size_t rowEnd = std::min<std::size_t>(row + 16u, size);
        for (std::size_t i = row; i < rowEnd; ++i) {
            char b[6]{};
            std::snprintf(b, sizeof(b), " %02X", static_cast<unsigned>(data[i]));
            ss << b;
        }
        ss << "\n";
    }
}

}  // namespace

std::vector<InventorySnapshotNode> filterVehicleStorageSubtree(
    const std::vector<InventorySnapshotNode>& allNodes) {
    std::vector<InventorySnapshotNode> out;
    bool inSubtree = false;
    uint32_t rootDepth = 0u;
    for (const auto& n : allNodes) {
        if (inSubtree && n.depth <= rootDepth) {
            inSubtree = false;
        }
        if (!inSubtree && (n.slotHash == kSlotIdVehicleStorage ||
                           n.slotHash == kVehStorageChildSlotHash ||
                           n.itemHash == kVehStorageItemTypeHash)) {
            inSubtree = true;
            rootDepth = n.depth;
            out.push_back(n);
            continue;
        }
        if (inSubtree) {
            out.push_back(n);
        }
    }
    return out;
}

std::string formatVehicleInfoReport(const VehicleInfoSnapshot& snap) {
    std::ostringstream ss;
    ss << "Kuro MDRenu Vehicle Info Dump (v0.2.1 DevMode, read-only)\n";
    ss << "timestampMs=" << snap.timestampMs
       << " storyLock=" << (snap.storyLock ? "ON" : "OFF")
       << " storyKnown=" << (snap.storyKnown ? 1 : 0)
       << " missionByte(0x09E40E38)=" << (snap.missionFlag ? 1 : 0)
       << " cutscene=" << (snap.cutsceneActive ? 1 : 0);
    if (snap.hasCharSwapFlag) {
        char sb[32]{};
        std::snprintf(sb, sizeof(sb), " charSwap(0x098F84A8)=0x%02X", static_cast<unsigned>(snap.charSwapFlagByte));
        ss << sb;
    } else {
        ss << " charSwap=N/A";
    }
    ss << "\n";

    ss << "playerPed=" << formatHandle(snap.playerPed);
    if (snap.hasPlayerCoords) {
        char cb[64]{};
        std::snprintf(cb, sizeof(cb), " playerCoords=(%.2f, %.2f, %.2f)",
                      static_cast<double>(snap.playerCoords[0]),
                      static_cast<double>(snap.playerCoords[1]),
                      static_cast<double>(snap.playerCoords[2]));
        ss << cb;
    }
    if (snap.hasOperatingStolen) {
        ss << " operatingStolenVeh=" << (snap.operatingStolen ? 1 : 0);
    }
    ss << "\n";

    ss << "\n[Vehicle Candidates]\n";
    ss << "targetSource=" << snap.targetSource
       << " targetHandle=" << formatHandle(snap.targetVeh)
       << " lastVehMatch=" << (snap.lastVehMatch ? 1 : 0) << "\n";
    ss << "currentVeh=" << formatHandle(snap.currentVeh) << "\n";
    ss << "playersLastVeh=" << formatHandle(snap.playersLastVeh) << "\n";
    ss << "pedLastVeh=" << formatHandle(snap.pedLastVeh) << "\n";
    ss << "closestVeh=" << formatHandle(snap.closestVeh) << "\n";

    ss << "\n[Target Vehicle Natives]\n";
    if (!snap.targetVeh.valid()) {
        ss << "no target vehicle found (sit in or stand near a vehicle)\n";
    } else {
        if (snap.hasModelHash) {
            char mb[32]{};
            std::snprintf(mb, sizeof(mb), "model=0x%016llX", static_cast<unsigned long long>(snap.modelHash));
            ss << mb;
        } else {
            ss << "model=N/A";
        }
        if (snap.hasVehClass) ss << " class=" << snap.vehClass;
        if (snap.hasPlateType) ss << " plateType=" << snap.plateType;
        if (snap.hasVehCoords) {
            char cb[64]{};
            std::snprintf(cb, sizeof(cb), " coords=(%.2f, %.2f, %.2f)",
                          static_cast<double>(snap.vehCoords[0]),
                          static_cast<double>(snap.vehCoords[1]),
                          static_cast<double>(snap.vehCoords[2]));
            ss << cb;
        }
        ss << "\n";

        ss << "isStolen=" << (snap.hasIsStolen ? (snap.isStolen ? "1" : "0") : "N/A")
           << " isMissionEntity=" << (snap.hasIsMissionEnt ? (snap.isMissionEnt ? "1" : "0") : "N/A")
           << " isTreatedAsMission=" << (snap.hasTreatedMission ? (snap.treatedMission ? "1" : "0") : "N/A")
           << " driveable=" << (snap.hasDriveable ? (snap.driveable ? "1" : "0") : "N/A") << "\n";

        ss << "doorLockStatus=" << (snap.hasDoorLockStatus ? std::to_string(snap.doorLockStatus) : "N/A")
           << " keyLocked=" << (snap.hasKeyLocked ? (snap.keyLocked ? "1" : "0") : "N/A")
           << " supportsKeys=" << (snap.hasSupportsKeys ? (snap.supportsKeys ? "1" : "0") : "N/A");
        if (snap.hasEngineHealth) {
            char hb[32]{};
            std::snprintf(hb, sizeof(hb), " engineHp=%.1f", static_cast<double>(snap.engineHealth));
            ss << hb;
        }
        if (snap.hasBodyHealth) {
            char hb[32]{};
            std::snprintf(hb, sizeof(hb), " bodyHp=%.1f", static_cast<double>(snap.bodyHealth));
            ss << hb;
        }
        ss << "\n";
    }

    ss << "\n[Direct Structs (1.0.2.1 SEH Read-Only)]\n";
    const auto& st = snap.structs;
    ss << "vehicleDiagAnchors=" << (st.anchorsMatched ? "5/5" : "MISMATCH") << "\n";
    if (st.hasEntity) {
        char eb[160]{};
        std::snprintf(eb, sizeof(eb),
                      "CEntity=0x%llX entityId(+0x9C)=0x%08X flagsE8(+0xE8)=0x%08X missionBits=%u(isMission=%u)",
                      static_cast<unsigned long long>(st.entityPtr),
                      st.entityId,
                      st.entityFlagsE8,
                      static_cast<unsigned>((st.entityFlagsE8 & kEntityMissionMask) >> 19u),
                      st.isMissionBits() ? 1u : 0u);
        ss << eb << "\n";
    } else {
        ss << "CEntity=N/A\n";
    }
    if (st.hasCVeh) {
        char vb[192]{};
        std::snprintf(vb, sizeof(vb),
                      "CVehicle=0x%llX vtbl=%s flagsE0(+0xE0)=0x%08X ownedByPlayer(b1)=%u stolen(b3)=%u",
                      static_cast<unsigned long long>(st.cvehPtr),
                      formatPtrOrRva(st.cvehVtable, st.imageBase).c_str(),
                      st.cvehFlagsE0,
                      st.ownedByPlayer() ? 1u : 0u,
                      st.stolenBit() ? 1u : 0u);
        ss << vb << "\n";
        if (st.hasCVehWindow) {
            ss << "CVehicle[+0xC0..+0x13F]:\n";
            appendHexDump(ss, kCVehDumpWindowBase, st.cvehWindow.data(), st.cvehWindow.size());
        }
    } else {
        ss << "CVehicle=N/A\n";
    }
    if (st.hasKeys) {
        char kb[192]{};
        std::snprintf(kb, sizeof(kb),
                      "KeysObj=0x%llX flags10=0x%08X neverUnlocks(b12)=%u needsKeys(b13)=%u byte11=0x%02X(keyLocked=%u) byte12=0x%02X(supportsKeys=%u)",
                      static_cast<unsigned long long>(st.keysPtr),
                      st.keysFlags10,
                      st.neverUnlocksBit() ? 1u : 0u,
                      st.needsKeysBit() ? 1u : 0u,
                      static_cast<unsigned>(st.keysByte11),
                      st.keyLockedBit() ? 1u : 0u,
                      static_cast<unsigned>(st.keysByte12),
                      st.supportsKeysBit() ? 1u : 0u);
        ss << kb << "\n";
    } else {
        ss << "KeysObj=N/A\n";
    }
    if (st.hasEvents) {
        char evb[128]{};
        std::snprintf(evb, sizeof(evb),
                      "EventsObj=0x%llX flags10=0x%08X registeredForEvents(b10)=%u",
                      static_cast<unsigned long long>(st.eventsPtr),
                      st.eventsFlags10,
                      st.registeredEventsBit() ? 1u : 0u);
        ss << evb << "\n";
    } else {
        ss << "EventsObj=N/A\n";
    }

    ss << "\n[Stored Vehicle State Registry (0x0A4B9C2C / 0x0A4B9C30)]\n";
    if (!snap.hasStoredRegistry) {
        ss << "unavailable (anchors mismatched or unreadable)\n";
    } else {
        ss << "storedCount=" << snap.storedRegistryCount
           << " dumpedEntries=" << snap.storedEntries.size() << "\n";
        for (const auto& e : snap.storedEntries) {
            char lb[192]{};
            std::snprintf(lb, sizeof(lb),
                          "  [%u] ptr=0x%llX stateId(+0x10)=0x%08X detailed(b2)=%u byte8=0x%02X qword0=0x%016llX(b32=%u)",
                          e.index,
                          static_cast<unsigned long long>(e.entryPtr),
                          e.stateId,
                          e.detailedActive ? 1u : 0u,
                          static_cast<unsigned>(e.byte8),
                          static_cast<unsigned long long>(e.qword0),
                          e.bit32 ? 1u : 0u);
            ss << lb << "\n";
            if (e.hasRawBytes) {
                appendHexDump(ss, 0x00u, e.rawBytes.data(), e.rawBytes.size());
            }
        }
    }

    ss << "\n[Inventory SLOTID_VEHICLE_STORAGE (0x54952067)]\n";
    ss << "inventoryLoaded=" << (snap.inventoryLoaded ? 1 : 0)
       << " matchingNodes=" << snap.vehicleStorageNodes.size() << "\n";
    for (const auto& n : snap.vehicleStorageNodes) {
        char nb[192]{};
        std::snprintf(nb, sizeof(nb),
                      "  depth=%u slot=0x%08X item=0x%08X qty=%lld guid=0x%016llX:%016llX children=%u",
                      n.depth,
                      n.slotHash,
                      n.itemHash,
                      static_cast<long long>(n.quantity),
                      static_cast<unsigned long long>(n.guidLo),
                      static_cast<unsigned long long>(n.guidHi),
                      static_cast<unsigned>(n.childCount));
        ss << nb << "\n";
    }

    return ss.str();
}

bool writeVehicleInfoFile(const std::filesystem::path& pluginDir,
                          const VehicleInfoSnapshot& snap,
                          std::string& filenameOut) {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char fname[64]{};
    std::snprintf(fname, sizeof(fname),
                  "KuroVehicleInfo_%04u%02u%02u_%02u%02u%02u.txt",
                  static_cast<unsigned>(st.wYear),
                  static_cast<unsigned>(st.wMonth),
                  static_cast<unsigned>(st.wDay),
                  static_cast<unsigned>(st.wHour),
                  static_cast<unsigned>(st.wMinute),
                  static_cast<unsigned>(st.wSecond));
    filenameOut = fname;
    const std::filesystem::path outPath = pluginDir / fname;
    std::ofstream f(outPath, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    const std::string body = formatVehicleInfoReport(snap);
    f.write(body.data(), static_cast<std::streamsize>(body.size()));
    return static_cast<bool>(f);
}

VehicleDiagCapture::VehicleDiagCapture(const vise_host_api_v1* rawHost) noexcept
    : host_(rawHost) {}

bool VehicleDiagCapture::resolveExact(const char* name, uint64_t expectedHash) const noexcept {
    if (!host_.has_natives()) return false;
    uint64_t resolved = 0u;
    const vise_status_t st = host_.resolve_native_name(name, &resolved);
    if (st == VISE_OK) return resolved == expectedHash;
    return st == VISE_ERR_NOT_FOUND;
}

void VehicleDiagCapture::ensureProbed() noexcept {
    if (probed_ || !host_.has_natives()) return;
    probed_ = true;
    caps_.playerPedId        = resolveExact("PLAYER::PLAYER_PED_ID", kNatVehPlayerPedId);
    caps_.doesEntityExist    = resolveExact("ENTITY::DOES_ENTITY_EXIST", kNatVehDoesEntityExist);
    caps_.getEntityModel     = resolveExact("ENTITY::GET_ENTITY_MODEL", kNatVehGetEntityModel);
    caps_.getPedVehUsing     = resolveExact("PED::GET_VEHICLE_PED_IS_USING", kNatVehGetPedVehicleUsing);
    caps_.getPedLastVeh      = resolveExact("PED::_GET_LAST_VEHICLE_PED_WAS_USING", kNatVehGetPedLastVehicle);
    caps_.getPlayersLastVeh  = resolveExact("PLAYER::GET_PLAYERS_LAST_VEHICLE", kNatVehGetPlayersLastVehicle);
    caps_.getClosestVeh      = resolveExact("VEHICLE::GET_CLOSEST_VEHICLE", kNatVehGetClosestVehicle);
    caps_.getEntityCoords    = resolveExact("ENTITY::GET_ENTITY_COORDS", kNatVehGetEntityCoords);
    caps_.isVehStolen        = resolveExact("VEHICLE::IS_VEHICLE_STOLEN", kNatVehIsVehicleStolen);
    caps_.getVehClass        = resolveExact("VEHICLE::GET_VEHICLE_CLASS", kNatVehGetVehicleClass);
    caps_.isVehDriveable     = resolveExact("VEHICLE::IS_VEHICLE_DRIVEABLE", kNatVehIsVehicleDriveable);
    caps_.getEngineHealth    = resolveExact("VEHICLE::GET_VEHICLE_ENGINE_HEALTH", kNatVehGetEngineHealth);
    caps_.getBodyHealth      = resolveExact("VEHICLE::GET_VEHICLE_BODY_HEALTH", kNatVehGetBodyHealth);
    caps_.isKeyLocked        = resolveExact("VEHICLE::_VEHICLE_IS_KEY_LOCKED", kNatVehIsKeyLocked);
    caps_.supportsKeys       = resolveExact("VEHICLE::_SUPPORTS_VEHICLE_KEYS", kNatVehSupportsKeys);
    caps_.getDoorLockStatus  = resolveExact("VEHICLE::GET_VEHICLE_DOOR_LOCK_STATUS", kNatVehGetDoorLockStatus);
    caps_.getPlateType       = resolveExact("VEHICLE::GET_VEHICLE_PLATE_TYPE", kNatVehGetPlateType);
    caps_.isTreatedAsMission = resolveExact("VEHICLE::_IS_VEHICLE_TREATED_AS_MISSION", kNatVehIsTreatedAsMission);
    caps_.isMissionEntity    = resolveExact("ENTITY::IS_ENTITY_A_MISSION_ENTITY", kNatVehIsMissionEntity);
    caps_.isOperatingStolen  = resolveExact("PED::_IS_PED_OPERATING_STOLEN_VEHICLE", kNatVehIsOperatingStolen);
}

bool VehicleDiagCapture::doesEntityExist(const EntityHandle16& h) {
    if (!h.valid() || !host_.has_natives() || !caps_.doesEntityExist) return false;
    vise::NativeCall call;
    call.push_handle({h.lo, h.hi});
    if (host_.invoke_native(kNatVehDoesEntityExist, call) != VISE_OK) return false;
    return (call.return_u64(0u) & 0xFFull) != 0u;
}

bool VehicleDiagCapture::invokeHandleBool(bool cap, uint64_t hash, const EntityHandle16& h, bool& out) {
    if (!cap || !h.valid() || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_handle({h.lo, h.hi});
    if (host_.invoke_native(hash, call) != VISE_OK) return false;
    out = (call.return_u64(0u) & 0xFFull) != 0u;
    return true;
}

bool VehicleDiagCapture::invokeHandleI32(bool cap, uint64_t hash, const EntityHandle16& h, int32_t& out) {
    if (!cap || !h.valid() || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_handle({h.lo, h.hi});
    if (host_.invoke_native(hash, call) != VISE_OK) return false;
    out = call.return_i32(0u);
    return true;
}

bool VehicleDiagCapture::invokeHandleF32(bool cap, uint64_t hash, const EntityHandle16& h, float& out) {
    if (!cap || !h.valid() || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_handle({h.lo, h.hi});
    if (host_.invoke_native(hash, call) != VISE_OK) return false;
    const float v = call.return_f32(0u);
    if (!std::isfinite(v)) return false;
    out = v;
    return true;
}

VehicleInfoSnapshot VehicleDiagCapture::capture(const mm::TargetImageMatch& target,
                                                bool storyLock,
                                                const StoryState& story,
                                                const std::vector<InventorySnapshotNode>& inventoryNodes,
                                                bool inventoryLoaded) {
    ensureProbed();

    VehicleInfoSnapshot snap{};
    snap.timestampMs    = GetTickCount64();
    snap.storyLock      = storyLock;
    snap.storyKnown     = story.known;
    snap.missionFlag    = story.mission;
    snap.cutsceneActive = story.cutscene;
    if (target.coreMatched && target.imageBase != 0u) {
        snap.hasCharSwapFlag = readPodGuarded(target.imageBase + mm::kRvaCharSwapFlagByte, snap.charSwapFlagByte);
    }

    if (host_.has_natives() && caps_.playerPedId) {
        vise::NativeCall pedCall;
        if (host_.invoke_native(kNatVehPlayerPedId, pedCall) == VISE_OK) {
            const auto h = pedCall.return_handle(0u);
            snap.playerPed = {h.lo, h.hi};
        }
    }

    if (snap.playerPed.valid() && doesEntityExist(snap.playerPed)) {
        if (caps_.getEntityCoords) {
            vise::NativeCall c;
            c.push_handle({snap.playerPed.lo, snap.playerPed.hi});
            c.push_bool(true);
            if (host_.invoke_native(kNatVehGetEntityCoords, c) == VISE_OK) {
                const vise::Vec3 v = c.return_vec3(0u);
                if (std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z)) {
                    snap.hasPlayerCoords = true;
                    snap.playerCoords[0] = v.x;
                    snap.playerCoords[1] = v.y;
                    snap.playerCoords[2] = v.z;
                }
            }
        }

        if (caps_.getPedVehUsing) {
            vise::NativeCall c;
            c.push_handle({snap.playerPed.lo, snap.playerPed.hi});
            if (host_.invoke_native(kNatVehGetPedVehicleUsing, c) == VISE_OK) {
                const auto h = c.return_handle(0u);
                EntityHandle16 cand{h.lo, h.hi};
                if (doesEntityExist(cand)) snap.currentVeh = cand;
            }
        }
        if (caps_.getPedLastVeh) {
            vise::NativeCall c;
            c.push_handle({snap.playerPed.lo, snap.playerPed.hi});
            if (host_.invoke_native(kNatVehGetPedLastVehicle, c) == VISE_OK) {
                const auto h = c.return_handle(0u);
                EntityHandle16 cand{h.lo, h.hi};
                if (doesEntityExist(cand)) snap.pedLastVeh = cand;
            }
        }
        if (caps_.getPlayersLastVeh) {
            vise::NativeCall c;
            if (host_.invoke_native(kNatVehGetPlayersLastVehicle, c) == VISE_OK) {
                const auto h = c.return_handle(0u);
                EntityHandle16 cand{h.lo, h.hi};
                if (doesEntityExist(cand)) snap.playersLastVeh = cand;
            }
        }
        if (caps_.getClosestVeh && snap.hasPlayerCoords) {
            // Try standard road/land flags (70) first, then broad mask (127) within 15 m.
            for (const int32_t searchFlags : {70, 127}) {
                vise::NativeCall c;
                c.push_vec3({snap.playerCoords[0], snap.playerCoords[1], snap.playerCoords[2]});
                c.push_f32(15.0f);
                c.push_u64(0ull);
                c.push_i32(searchFlags);
                if (host_.invoke_native(kNatVehGetClosestVehicle, c) == VISE_OK) {
                    const auto h = c.return_handle(0u);
                    EntityHandle16 cand{h.lo, h.hi};
                    if (doesEntityExist(cand)) {
                        snap.closestVeh = cand;
                        break;
                    }
                }
            }
        }
    }

    if (snap.currentVeh.valid()) {
        snap.targetSource = "current";
        snap.targetVeh    = snap.currentVeh;
    } else if (snap.closestVeh.valid()) {
        snap.targetSource = "closest";
        snap.targetVeh    = snap.closestVeh;
    } else if (snap.playersLastVeh.valid()) {
        snap.targetSource = "players_last";
        snap.targetVeh    = snap.playersLastVeh;
    } else if (snap.pedLastVeh.valid()) {
        snap.targetSource = "ped_last";
        snap.targetVeh    = snap.pedLastVeh;
    }

    snap.lastVehMatch = snap.targetVeh.valid() &&
                        ((snap.playersLastVeh.valid() && snap.targetVeh == snap.playersLastVeh) ||
                         (snap.pedLastVeh.valid() && snap.targetVeh == snap.pedLastVeh));

    if (snap.targetVeh.valid()) {
        if (caps_.getEntityModel) {
            vise::NativeCall c;
            c.push_handle({snap.targetVeh.lo, snap.targetVeh.hi});
            if (host_.invoke_native(kNatVehGetEntityModel, c) == VISE_OK) {
                snap.hasModelHash = true;
                snap.modelHash    = c.return_u64(0u);
            }
        }
        if (caps_.getEntityCoords) {
            vise::NativeCall c;
            c.push_handle({snap.targetVeh.lo, snap.targetVeh.hi});
            c.push_bool(true);
            if (host_.invoke_native(kNatVehGetEntityCoords, c) == VISE_OK) {
                const vise::Vec3 v = c.return_vec3(0u);
                if (std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z)) {
                    snap.hasVehCoords = true;
                    snap.vehCoords[0] = v.x;
                    snap.vehCoords[1] = v.y;
                    snap.vehCoords[2] = v.z;
                }
            }
        }
        snap.hasIsStolen       = invokeHandleBool(caps_.isVehStolen, kNatVehIsVehicleStolen, snap.targetVeh, snap.isStolen);
        snap.hasVehClass       = invokeHandleI32(caps_.getVehClass, kNatVehGetVehicleClass, snap.targetVeh, snap.vehClass);
        if (caps_.isVehDriveable) {
            vise::NativeCall c;
            c.push_handle({snap.targetVeh.lo, snap.targetVeh.hi});
            c.push_bool(false);
            c.push_bool(false);
            if (host_.invoke_native(kNatVehIsVehicleDriveable, c) == VISE_OK) {
                snap.hasDriveable = true;
                snap.driveable    = (c.return_u64(0u) & 0xFFull) != 0u;
            }
        }
        snap.hasEngineHealth   = invokeHandleF32(caps_.getEngineHealth, kNatVehGetEngineHealth, snap.targetVeh, snap.engineHealth);
        snap.hasBodyHealth     = invokeHandleF32(caps_.getBodyHealth, kNatVehGetBodyHealth, snap.targetVeh, snap.bodyHealth);
        snap.hasKeyLocked      = invokeHandleBool(caps_.isKeyLocked, kNatVehIsKeyLocked, snap.targetVeh, snap.keyLocked);
        snap.hasSupportsKeys   = invokeHandleBool(caps_.supportsKeys, kNatVehSupportsKeys, snap.targetVeh, snap.supportsKeys);
        snap.hasDoorLockStatus = invokeHandleI32(caps_.getDoorLockStatus, kNatVehGetDoorLockStatus, snap.targetVeh, snap.doorLockStatus);
        snap.hasPlateType      = invokeHandleI32(caps_.getPlateType, kNatVehGetPlateType, snap.targetVeh, snap.plateType);
        snap.hasTreatedMission = invokeHandleBool(caps_.isTreatedAsMission, kNatVehIsTreatedAsMission, snap.targetVeh, snap.treatedMission);
        snap.hasIsMissionEnt   = invokeHandleBool(caps_.isMissionEntity, kNatVehIsMissionEntity, snap.targetVeh, snap.isMissionEnt);
        if (caps_.isOperatingStolen && snap.playerPed.valid()) {
            // Verified 1.0.2.1 handler 0x04BF5D00:
            //   cells 0..1 -> ped resolver (0x14526E340 -> rcx)
            //   cells 2..3 -> vehicle resolver (0x140D35050 -> rdi/rdx -> IdToKeysObj)
            vise::NativeCall c;
            c.push_handle({snap.playerPed.lo, snap.playerPed.hi});
            c.push_handle({snap.targetVeh.lo, snap.targetVeh.hi});
            if (host_.invoke_native(kNatVehIsOperatingStolen, c) == VISE_OK) {
                snap.hasOperatingStolen = true;
                snap.operatingStolen    = (c.return_u64(0u) & 0xFFull) != 0u;
            }
        }
    }

    readVehicleStructsGuarded(target, snap.targetVeh, snap.structs);
    readStoredVehicleRegistryGuarded(target, snap.hasStoredRegistry, snap.storedRegistryCount, snap.storedEntries);

    snap.inventoryLoaded     = inventoryLoaded;
    snap.vehicleStorageNodes = filterVehicleStorageSubtree(inventoryNodes);
    return snap;
}

}  // namespace kuro
