#include "vehicle_diag.h"
#include "paynspray_diag.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <unordered_set>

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

void readPedOwnedCompGuarded(const mm::TargetImageMatch& target,
                             PedOwnedCompDiag& out) noexcept {
    out = {};
    if (!target.coreMatched || !target.vehicleDiagMatched || target.imageBase == 0u) return;
    uintptr_t pedPtr = 0u;
    if (!readPodGuarded(target.imageBase + mm::kRvaActivePlayerPed, pedPtr) || pedPtr == 0u) return;
    uint32_t pedEntId = 0u;
    if (!readPodGuarded(pedPtr + kEntityOffPackedId, pedEntId) || pedEntId == 0u) return;
    out.hasPed   = true;
    out.pedPtr   = pedPtr;
    out.pedEntId = pedEntId;

    // Verified 1.0.2.1 _GET_OWNED_ENTITY inner (0x020847D0): class-0x511 pool lookup via 0x04FC0920(pedEntId),
    // reading [comp+0x24] (u32) and [comp+0x28] (u64).
    const uintptr_t comp = callIdToObjGuarded(target.vehicleDiagVa(mm::kRvaVehIdToCVehicle), pedEntId);
    if (comp == 0u) return;
    uint32_t f24 = 0u;
    uint64_t f28 = 0u;
    if (readPodGuarded(comp + 0x24u, f24) && readPodGuarded(comp + 0x28u, f28)) {
        out.hasComp = true;
        out.compPtr = comp;
        out.owned24 = f24;
        out.owned28 = f28;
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
    uint16_t fieldF8  = 0u;
    if (!readPodGuarded(ent + kEntityOffPackedId, packedId)) return;
    (void)readPodGuarded(ent + kEntityOffStatusFlags, flagsE8);
    out.hasEntity        = true;
    out.entityPtr        = ent;
    out.entityId         = packedId;
    out.entityFlagsE8    = flagsE8;
    out.hasEntityFieldF8 = readPodGuarded(ent + kEntityOffFieldF8, fieldF8);
    out.entityFieldF8    = fieldF8;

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

    if (target.vehicleRegMatched) {
        const uintptr_t invComp = callIdToObjGuarded(target.vehicleRegVa(mm::kRvaVehIdToInvComp), packedId);
        if (invComp != 0u) {
            uint32_t boundKey = 0u;
            uint32_t modCount = 0u;
            uintptr_t modArr  = 0u;
            if (readPodGuarded(invComp + 0x2E0u, boundKey)) {
                out.hasInvComp      = true;
                out.invCompPtr      = invComp;
                out.invCompBoundKey = boundKey;
                if (readPodGuarded(invComp + 0x304u, modCount) &&
                    readPodGuarded(invComp + 0x308u, modArr)) {
                    out.invCompModCount = modCount;
                    if (modArr != 0u && modCount > 0u) {
                        const uint32_t lim = std::min<uint32_t>(modCount, kVehDiagMaxCompMods);
                        out.invCompModItems.reserve(lim);
                        out.invCompStorageItems.reserve(lim);
                        for (uint32_t i = 0u; i < lim; ++i) {
                            uintptr_t itemRec = 0u;
                            if (!readPodGuarded(modArr + static_cast<uintptr_t>(i) * sizeof(uintptr_t), itemRec) ||
                                itemRec == 0u) {
                                continue;
                            }
                            uint32_t modKey = 0u;
                            if (readPodGuarded(itemRec + 0x20u, modKey) && modKey != 0u) {
                                out.invCompModItems.push_back(modKey);
                            }
                            // Exact 1.0.2.1 _GET_INVENTORY_ITEMS_OF_VEHICLE chain (0x144AB1E5A..0x144AB1E65):
                            //   desc = *(uintptr_t*)(itemRec + 0x10), storageItem = *(uint32_t*)(desc + 0x10)
                            uintptr_t descPtr = 0u;
                            uint32_t  storKey = 0u;
                            if (readPodGuarded(itemRec + 0x10u, descPtr) &&
                                descPtr != 0u &&
                                readPodGuarded(descPtr + 0x10u, storKey) &&
                                storKey != 0u) {
                                out.invCompStorageItems.push_back(storKey);
                            }
                        }
                    }
                }
            }
        }

        const uintptr_t bindComp = callIdToObjGuarded(target.vehicleRegVa(mm::kRvaVehIdToBindComp), packedId);
        if (bindComp != 0u) {
            uint32_t bcInv = 0u;
            uint64_t bcLo  = 0u;
            uint64_t bcHi  = 0u;
            if (readPodGuarded(bindComp + 0x1030u, bcInv) &&
                readPodGuarded(bindComp + 0x1038u, bcLo) &&
                readPodGuarded(bindComp + 0x1040u, bcHi)) {
                out.hasBindComp    = true;
                out.bindCompPtr    = bindComp;
                out.bindCompInvId  = bcInv;
                out.bindCompGuidLo = bcLo;
                out.bindCompGuidHi = bcHi;
            }
        }
    }
}

void readScriptModItemsArrayGuarded(uintptr_t scriptArrPtr,
                                    bool& okOut,
                                    uint32_t& totalCountOut,
                                    std::vector<uint32_t>& itemsOut) {
    okOut         = false;
    totalCountOut = 0u;
    itemsOut.clear();
    if (scriptArrPtr == 0u) return;

    // Verified 1.0.2.1 script array layout (VISE v0.5.0 vehicles-driving-traffic-1.0.2.1.md §8):
    //   +0x08 u32 count, +0x10 u32 elemSize, +0x28 elements (item hash in low 4 bytes).
    uint32_t count    = 0u;
    uint32_t elemSize = 0u;
    if (!readPodGuarded(scriptArrPtr + 0x08u, count) ||
        !readPodGuarded(scriptArrPtr + 0x10u, elemSize)) {
        return;
    }
    if (elemSize < 4u || elemSize > 64u || count > 4096u) return;
    okOut         = true;
    totalCountOut = count;
    const uint32_t lim = std::min<uint32_t>(count, kVehDiagMaxScriptMods);
    itemsOut.reserve(lim);
    for (uint32_t i = 0u; i < lim; ++i) {
        uint32_t itemHash = 0u;
        if (readPodGuarded(scriptArrPtr + 0x28u + static_cast<uintptr_t>(i) * elemSize, itemHash)) {
            itemsOut.push_back(itemHash);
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
        (void)readPodGuarded(entryPtr + 0x14u, e.entityFieldF8);
        (void)readPodGuarded(entryPtr + 0x18u, e.itemKey18);
        (void)readPodGuarded(entryPtr + 0x1Cu, e.variantKey1C);
        const bool capOk   = readPodGuarded(entryPtr + 0x20u, e.modCap);
        const bool countOk = readPodGuarded(entryPtr + 0x24u, e.modCount);
        const bool ptrOk   = readPodGuarded(entryPtr + 0x28u, e.modDataPtr);
        if (capOk && countOk && ptrOk &&
            e.modCount <= e.modCap &&
            e.modCap <= 4096u &&
            e.modCount <= kVehDiagMaxScriptMods) {
            if (e.modCount == 0u) {
                e.hasModList = true;
            } else if (e.modDataPtr >= 0x10000u) {
                std::vector<uint32_t> mods(e.modCount, 0u);
                if (readBytesGuarded(e.modDataPtr, reinterpret_cast<uint8_t*>(mods.data()), mods.size() * sizeof(uint32_t))) {
                    e.modItems   = std::move(mods);
                    e.hasModList = true;
                }
            }
        }
        e.hasRawBytes = readBytesGuarded(entryPtr, e.rawBytes.data(), e.rawBytes.size());
        entriesOut.push_back(std::move(e));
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

template <typename Pred>
std::vector<InventorySnapshotNode> filterInventorySubtreesImpl(
    const std::vector<InventorySnapshotNode>& allNodes,
    Pred isSubtreeRoot) {
    std::vector<InventorySnapshotNode> out;
    std::vector<int32_t> origToOut(allNodes.size(), -1);
    std::vector<std::pair<uint32_t, int32_t>> depthStack;
    bool inSubtree = false;
    uint32_t rootDepth = 0u;

    for (std::size_t i = 0u; i < allNodes.size(); ++i) {
        const auto& n = allNodes[i];
        if (inSubtree && n.depth <= rootDepth) {
            inSubtree = false;
            depthStack.clear();
        }
        bool keep = false;
        if (!inSubtree && isSubtreeRoot(n)) {
            inSubtree = true;
            rootDepth = n.depth;
            depthStack.clear();
            keep = true;
        } else if (inSubtree) {
            keep = true;
        }
        if (!keep) continue;

        while (!depthStack.empty() && depthStack.back().first >= n.depth) {
            depthStack.pop_back();
        }
        int32_t mappedParent = -1;
        if (n.parentIndex >= 0 &&
            static_cast<std::size_t>(n.parentIndex) < origToOut.size() &&
            origToOut[static_cast<std::size_t>(n.parentIndex)] >= 0) {
            mappedParent = origToOut[static_cast<std::size_t>(n.parentIndex)];
        } else if (!depthStack.empty()) {
            mappedParent = depthStack.back().second;
        }

        const int32_t outIdx = static_cast<int32_t>(out.size());
        InventorySnapshotNode kept = n;
        kept.parentIndex = mappedParent;
        out.push_back(kept);
        origToOut[i] = outIdx;
        depthStack.push_back({n.depth, outIdx});
    }
    return out;
}

std::string formatHashOrLabel(uint32_t h) {
    if (const char* lbl = labelKnownVehicleHash(h)) {
        return lbl;
    }
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "0x%08X", h);
    return buf;
}

const ItemVehicleTagDiag* findItemVehicleTag(const std::vector<ItemVehicleTagDiag>& tags, uint32_t itemKey) noexcept {
    for (const auto& t : tags) {
        if (t.itemKey == itemKey) return &t;
    }
    return nullptr;
}

void appendInventoryNodeLines(std::ostringstream& ss,
                              const std::vector<InventorySnapshotNode>& nodes,
                              std::size_t idx,
                              const std::vector<ItemVehicleTagDiag>& itemTags) {
    const auto& n = nodes[idx];
    char nb[288]{};
    std::snprintf(nb, sizeof(nb),
                  "  depth=%u slot=0x%08X item=0x%08X qty=%lld guid=0x%016llX:%016llX children=%u "
                  "ptr=0x%llX childIdx=%u byte44=0x%02X",
                  n.depth,
                  n.slotHash,
                  n.itemHash,
                  static_cast<long long>(n.quantity),
                  static_cast<unsigned long long>(n.guidLo),
                  static_cast<unsigned long long>(n.guidHi),
                  static_cast<unsigned>(n.childCount),
                  static_cast<unsigned long long>(n.nodePtr),
                  static_cast<unsigned>(n.childIndex),
                  static_cast<unsigned>(n.committedByte44));
    ss << nb;
    if (const ItemVehicleTagDiag* td = findItemVehicleTag(itemTags, n.itemHash)) {
        ss << " propTag=" << (td->isVehicle() ? 1 : 0)
           << "(b=" << (td->hasVehTag ? 1 : 0)
           << ",x=" << (td->hasExcludeTag ? 1 : 0) << ")";
    }
    const char* slotLbl = labelKnownVehicleHash(n.slotHash);
    const char* itemLbl = labelKnownVehicleHash(n.itemHash);
    if (slotLbl || itemLbl) {
        ss << " [";
        if (slotLbl) ss << slotLbl;
        if (slotLbl && itemLbl) ss << " / ";
        if (itemLbl) ss << itemLbl;
        ss << "]";
    }
    ss << " path=" << buildNodeInventoryPath(nodes, idx) << "\n";
    if (n.hasVehMeta) {
        char mb[384]{};
        const char* ownerLbl = labelKnownVehicleHash(n.vehMetaWords[2u]);
        std::snprintf(mb, sizeof(mb),
                      "    vehMeta(+0x48): f8=0x%08X slot_fC=0x%08X owner_f10=0x%08X(%s) instId_f14=0x%08X "
                      "f18=0x%08X f1C=0x%08X stateId_f20=0x%08X flags_f24=0x%08X f28=0x%08X dmg_f2C=0x%08X "
                      "variant_f30=0x%08X radio_f34=0x%08X b38=0x%02X",
                      n.vehMetaWords[0u],
                      n.vehMetaWords[1u],
                      n.vehMetaWords[2u],
                      ownerLbl ? ownerLbl : "?",
                      n.vehMetaWords[3u],
                      n.vehMetaWords[4u],
                      n.vehMetaWords[5u],
                      n.vehMetaWords[6u],
                      n.vehMetaWords[7u],
                      n.vehMetaWords[8u],
                      n.vehMetaWords[9u],
                      n.vehMetaWords[10u],
                      n.vehMetaWords[11u],
                      static_cast<unsigned>(n.vehMetaWords[12u] & 0xFFu));
        ss << mb << "\n";
    }
}

}  // namespace

std::vector<InventorySnapshotNode> filterVehicleStorageSubtree(
    const std::vector<InventorySnapshotNode>& allNodes) {
    return filterInventorySubtreesImpl(allNodes, [](const InventorySnapshotNode& n) {
        return n.slotHash == kSlotIdVehicleStorage ||
               n.slotHash == kVehStorageChildSlotHash ||
               n.itemHash == kVehStorageItemTypeHash;
    });
}

std::vector<InventorySnapshotNode> filterPropertyGarageSubtrees(
    const std::vector<InventorySnapshotNode>& allNodes) {
    // Enumerate ALL root-slot-8 children (0x7802A00F: both Jason 0xBAD2E902 and Lucia 0xF773FC77),
    // plus any detached property/garage roots (primary 0x8D67A626, secondary 0xBBAA729F, slotid_garage 0x48C26615).
    return filterInventorySubtreesImpl(allNodes, [](const InventorySnapshotNode& n) {
        return n.slotHash == kSlotPropertyStorageRoot ||
               n.itemHash == kItemPropertyStorageJason ||
               n.itemHash == kItemPropertyStorageLucia ||
               n.slotHash == kSlotPropertyEntry ||
               n.slotHash == kSlotGaragePrimary ||
               n.slotHash == kSlotGarageSecondary ||
               n.slotHash == kSlotGarageVehicleList ||
               n.itemHash == kItemPropertyGarageContainer;
    });
}

std::string buildNodeInventoryPath(const std::vector<InventorySnapshotNode>& nodes,
                                   std::size_t idx) {
    if (idx >= nodes.size()) return "<oob>";
    std::vector<std::size_t> chain;
    chain.reserve(8u);
    std::size_t cur = idx;
    for (std::size_t step = 0u; step < 32u && cur < nodes.size(); ++step) {
        chain.push_back(cur);
        const int32_t p = nodes[cur].parentIndex;
        if (p < 0 || static_cast<std::size_t>(p) >= nodes.size() || static_cast<std::size_t>(p) == cur) {
            break;
        }
        bool cycle = false;
        for (std::size_t seen : chain) {
            if (seen == static_cast<std::size_t>(p)) {
                cycle = true;
                break;
            }
        }
        if (cycle) break;
        cur = static_cast<std::size_t>(p);
    }
    std::ostringstream ss;
    for (std::size_t r = chain.size(); r > 0u; --r) {
        if (r < chain.size()) ss << " > ";
        const auto& n = nodes[chain[r - 1u]];
        ss << formatHashOrLabel(n.slotHash) << "(" << formatHashOrLabel(n.itemHash) << ")";
    }
    return ss.str();
}

std::vector<SameSlotSiblingAnomaly> detectSameSlotSiblingAnomalies(
    const std::vector<InventorySnapshotNode>& nodes) {
    std::map<std::pair<int32_t, uint32_t>, std::vector<std::size_t>> groups;
    for (std::size_t i = 0u; i < nodes.size(); ++i) {
        const auto& n = nodes[i];
        if (n.parentIndex < 0 || static_cast<std::size_t>(n.parentIndex) >= nodes.size()) continue;
        if (n.slotHash == 0u) continue;
        groups[{n.parentIndex, n.slotHash}].push_back(i);
    }

    std::vector<SameSlotSiblingAnomaly> out;
    for (const auto& kv : groups) {
        if (kv.second.size() < 2u) continue;
        const int32_t parentIdx  = kv.first.first;
        const uint32_t slotHash  = kv.first.second;
        if (slotHash == kSlotPropertyStorageRoot ||
            slotHash == kSlotPropertyEntry ||
            slotHash == kSlotBankAccountChild) {
            continue;
        }
        const auto& parent = nodes[static_cast<std::size_t>(parentIdx)];
        const bool vehicleContainerParent =
            (parent.slotHash == kSlotGarageVehicleList ||
             parent.slotHash == kSlotVehicleStoragePersonal ||
             parent.slotHash == kSlotVehicleStorageGarage ||
             parent.slotHash == kSlotVehicleStorageExclusive ||
             parent.itemHash == kItemVehicleStoragePersonal ||
             parent.itemHash == kItemVehicleStorageGarage ||
             parent.itemHash == kItemVehicleStorageExclusive);
        bool anyVehicleChild = isVehicleStorageSlotHash(slotHash);
        if (!anyVehicleChild) {
            for (std::size_t ci : kv.second) {
                if (nodes[ci].hasVehMeta) {
                    anyVehicleChild = true;
                    break;
                }
            }
        }
        if (!vehicleContainerParent && !anyVehicleChild) continue;

        SameSlotSiblingAnomaly a{};
        a.parentIndex  = parentIdx;
        a.parentPath   = buildNodeInventoryPath(nodes, static_cast<std::size_t>(parentIdx));
        a.parentGuidLo = parent.guidLo;
        a.parentGuidHi = parent.guidHi;
        a.slotHash     = slotHash;
        a.childIndices = kv.second;
        out.push_back(std::move(a));
    }
    return out;
}

uint32_t countPersistentOwnedVehicles(const VehicleInfoSnapshot& snap) noexcept {
    constexpr uint32_t kExcludedCountFlags = 0x00002000u | 0x00010000u;
    uint32_t count = 0u;
    for (const auto& n : snap.propertyGarageNodes) {
        if (!n.hasVehMeta) continue;
        if (n.vehMetaWords[3u] == 0u) continue;
        if ((n.vehMetaWords[7u] & kExcludedCountFlags) != 0u) continue;
        ++count;
    }
    for (std::size_t i = 0u; i < snap.vehicleStorageNodes.size(); ++i) {
        const auto& n = snap.vehicleStorageNodes[i];
        if (!n.hasVehMeta) continue;
        if (n.vehMetaWords[3u] == 0u) continue;
        if ((n.vehMetaWords[7u] & kExcludedCountFlags) != 0u) continue;
        // Walk ancestors to skip vehicle_storage_exclusive (counted separately by game scripts).
        bool inExclusive = false;
        int32_t p = n.parentIndex;
        for (int step = 0; step < 16 && p >= 0 && static_cast<std::size_t>(p) < snap.vehicleStorageNodes.size(); ++step) {
            const auto& anc = snap.vehicleStorageNodes[static_cast<std::size_t>(p)];
            if (anc.slotHash == kSlotVehicleStorageExclusive || anc.itemHash == kItemVehicleStorageExclusive) {
                inExclusive = true;
                break;
            }
            if (anc.parentIndex == p) break;
            p = anc.parentIndex;
        }
        if (!inExclusive) ++count;
    }
    return count;
}

std::string formatVehicleInfoReport(const VehicleInfoSnapshot& snap) {
    std::ostringstream ss;
    ss << "Kuro MDRenu Vehicle Info Dump (v0.2.4 DevMode, read-only, Dump v5, VISE SDK 1.2.2)\n";
    ss << "timestampMs=" << snap.timestampMs
       << " hostAbi=" << snap.hostAbiMajor << "." << snap.hostAbiMinor;
    if (snap.hasHostTargetInfo) {
        char tb[160]{};
        std::snprintf(tb, sizeof(tb), " viseTarget=%s(base=0x%llX,size=%llu,stamp=0x%08X)",
                      snap.hostTargetBuild.empty() ? "unknown" : snap.hostTargetBuild.c_str(),
                      static_cast<unsigned long long>(snap.hostTargetBase),
                      static_cast<unsigned long long>(snap.hostTargetSize),
                      snap.hostTargetStamp);
        ss << tb;
    }
    ss << " storyLock=" << (snap.storyLock ? "ON" : "OFF")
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
    if (snap.hasPlayerIndex) {
        ss << " playerIdx=" << snap.playerIndex;
    }
    if (snap.hasActiveCharHash) {
        char chb[64]{};
        const char* clbl = labelKnownVehicleHash(snap.activeCharHash);
        std::snprintf(chb, sizeof(chb), " activeChar=0x%08X(%s)",
                      snap.activeCharHash, clbl ? clbl : "unknown");
        ss << chb;
    }
    if (snap.hasPlayerInvId) {
        char invb[32]{};
        std::snprintf(invb, sizeof(invb), " playerInvId=0x%08X", snap.playerInvId);
        ss << invb;
    } else {
        ss << " playerInvId=N/A";
    }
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
    if (snap.hasStoredCurrentVeh) {
        ss << " hasPlayerStoredCurrentVeh=" << (snap.storedCurrentVeh ? 1 : 0);
    }
    ss << "\n";

    ss << "\n[Vehicle Candidates]\n";
    ss << "targetSource=" << snap.targetSource
       << " targetHandle=" << formatHandle(snap.targetVeh)
       << " lastVehMatch=" << (snap.lastVehMatch ? 1 : 0)
       << " ownedVehMatch=" << (snap.ownedVehMatch ? 1 : 0) << "\n";
    ss << "currentVeh=" << formatHandle(snap.currentVeh) << "\n";
    ss << "playersLastVeh=" << formatHandle(snap.playersLastVeh) << "\n";
    ss << "pedLastVeh=" << formatHandle(snap.pedLastVeh) << "\n";
    ss << "closestVeh=" << formatHandle(snap.closestVeh) << "\n";
    ss << "ownedVeh(GET_OWNED_ENTITY)=" << formatHandle(snap.ownedVeh) << "\n";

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
        ss << " parkedUnclaimed=" << (snap.hasParkedUnclaimed ? (snap.parkedUnclaimed ? "1" : "0") : "N/A");
        if (snap.hasCurrentVehItem) {
            char ib[32]{};
            std::snprintf(ib, sizeof(ib), " currentVehItem=0x%08X", snap.currentVehItem);
            ss << ib;
        } else {
            ss << " currentVehItem=N/A";
        }
        if (snap.hasItemVariant) {
            char ib[32]{};
            std::snprintf(ib, sizeof(ib), " itemVariant=0x%08X", snap.itemVariant);
            ss << ib;
        } else {
            ss << " itemVariant=N/A";
        }
        if (snap.hasTrackerModItem) {
            char ib[32]{};
            std::snprintf(ib, sizeof(ib), " trackerMod=0x%08X", snap.trackerModItem);
            ss << ib;
        } else {
            ss << " trackerMod=N/A";
        }
        ss << "\n";

        ss << "transportFlags: f40=" << (snap.hasTransportFlag40 ? (snap.transportFlag40 ? "1" : "0") : "N/A")
           << " f48=" << (snap.hasTransportFlag48 ? (snap.transportFlag48 ? "1" : "0") : "N/A")
           << " f60=" << (snap.hasTransportFlag60 ? (snap.transportFlag60 ? "1" : "0") : "N/A")
           << " isBigVeh=" << (snap.hasIsBigVehicle ? (snap.isBigVehicle ? "1" : "0") : "N/A")
           << " radioOn=" << (snap.hasRadioIsOn ? (snap.radioIsOn ? "1" : "0") : "N/A");
        if (snap.hasRadioStation) {
            char rb[32]{};
            std::snprintf(rb, sizeof(rb), " radioStation=0x%08X", snap.radioStation);
            ss << rb;
        } else {
            ss << " radioStation=N/A";
        }
        ss << " f77=" << (snap.hasTransportFlag77 ? (snap.transportFlag77 ? "1" : "0") : "N/A") << "\n";

        ss << "entityItemBinding(ENTITY::_GET_INFO_FOR_ITEM_ON_ENTITY, slot0x59 comp+0x1030/+0x1038): ";
        if (snap.entityItemBinding.state() == EntityItemBindState::Unavailable) {
            ss << "UNAVAILABLE\n";
        } else {
            char bbuf[144]{};
            std::snprintf(bbuf, sizeof(bbuf), "%s invId=0x%08X guid=0x%016llX:%016llX raw32=[",
                          entityItemBindStateLabel(snap.entityItemBinding),
                          snap.entityItemBinding.invId,
                          static_cast<unsigned long long>(snap.entityItemBinding.guidLo),
                          static_cast<unsigned long long>(snap.entityItemBinding.guidHi));
            ss << bbuf;
            for (std::size_t bi = 0u; bi < snap.entityItemBinding.rawBytes.size(); ++bi) {
                char hx[4]{};
                std::snprintf(hx, sizeof(hx), "%s%02X", (bi > 0u ? " " : ""),
                              static_cast<unsigned>(snap.entityItemBinding.rawBytes[bi]));
                ss << hx;
            }
            ss << "]\n";
        }

        auto fmtDecorBool = [](const char* label, const DecorBoolDiag& d) -> std::string {
            if (!d.probed)     return std::string(label) + "=PROBE_ERR";
            if (!d.registered) return std::string(label) + "=UNREG";
            if (!d.exists)     return std::string(label) + "=ABSENT";
            if (!d.readOk)     return std::string(label) + "=ERR";
            return std::string(label) + (d.value ? "=1" : "=0");
        };
        auto fmtDecorInt = [](const char* label, const DecorIntDiag& d) -> std::string {
            if (!d.probed)     return std::string(label) + "=PROBE_ERR";
            if (!d.registered) return std::string(label) + "=UNREG";
            if (!d.exists)     return std::string(label) + "=ABSENT";
            if (!d.readOk)     return std::string(label) + "=ERR";
            char b[32]{};
            std::snprintf(b, sizeof(b), "%s=0x%08X", label, static_cast<uint32_t>(d.value));
            return b;
        };
        ss << "decorators: "
           << fmtDecorBool("forceTracker(0x4B4CB035)", snap.decorForceTracker) << " "
           << fmtDecorBool("registered(0x2819DF1C)", snap.decorRegistered) << " "
           << fmtDecorBool("unregistered(0xEFBEAB71)", snap.decorUnregistered) << " "
           << fmtDecorBool("personalFlag(0x05C88851)", snap.decorPersonalFlag) << " "
           << fmtDecorBool("ineligible(0x34482059)", snap.decorIneligible) << " "
           << fmtDecorBool("blocked50B8(0x50B8B193)", snap.decorBlocked50B8) << " "
           << fmtDecorInt("instId(0x45EEBD7D)", snap.decorInstanceId) << " "
           << fmtDecorInt("variant(0x8966D371)", snap.decorVariant) << "\n";

        if (snap.hasScriptModItems) {
            ss << "scriptModItems(GET_MOD_ITEMS_ON_VEHICLE total=" << snap.scriptModItemCount
               << ", dumped=" << snap.scriptModItems.size() << "):";
            for (std::size_t i = 0u; i < snap.scriptModItems.size(); ++i) {
                if ((i % 8u) == 0u) ss << "\n ";
                char mb[16]{};
                std::snprintf(mb, sizeof(mb), " 0x%08X", snap.scriptModItems[i]);
                ss << mb;
            }
            ss << "\n";
        }
    }

    ss << "\n[Direct Structs (1.0.2.1 SEH Read-Only)]\n";
    const auto& st = snap.structs;
    ss << "vehicleDiagAnchors=" << (st.anchorsMatched ? "5/5" : "MISMATCH") << "\n";
    if (snap.pedOwnedComp.hasPed) {
        char pb[192]{};
        if (snap.pedOwnedComp.hasComp) {
            std::snprintf(pb, sizeof(pb),
                          "PlayerPedComp511: ped=0x%llX entId=0x%08X comp=0x%llX owned24=0x%08X owned28=0x%016llX [accessor=slot0x56/0x04FC0920]",
                          static_cast<unsigned long long>(snap.pedOwnedComp.pedPtr),
                          snap.pedOwnedComp.pedEntId,
                          static_cast<unsigned long long>(snap.pedOwnedComp.compPtr),
                          snap.pedOwnedComp.owned24,
                          static_cast<unsigned long long>(snap.pedOwnedComp.owned28));
        } else {
            std::snprintf(pb, sizeof(pb),
                          "PlayerPedComp511: ped=0x%llX entId=0x%08X comp=N/A [accessor=slot0x56/0x04FC0920]",
                          static_cast<unsigned long long>(snap.pedOwnedComp.pedPtr),
                          snap.pedOwnedComp.pedEntId);
        }
        ss << pb << "\n";
    }
    if (st.hasEntity) {
        char eb[192]{};
        if (st.hasEntityFieldF8) {
            std::snprintf(eb, sizeof(eb),
                          "CEntity=0x%llX entityId(+0x9C)=0x%08X flagsE8(+0xE8)=0x%08X entityFieldF8(+0xF8)=0x%04X missionBits=%u(isMission=%u)",
                          static_cast<unsigned long long>(st.entityPtr),
                          st.entityId,
                          st.entityFlagsE8,
                          static_cast<unsigned>(st.entityFieldF8),
                          static_cast<unsigned>((st.entityFlagsE8 & kEntityMissionMask) >> 19u),
                          st.isMissionBits() ? 1u : 0u);
        } else {
            std::snprintf(eb, sizeof(eb),
                          "CEntity=0x%llX entityId(+0x9C)=0x%08X flagsE8(+0xE8)=0x%08X missionBits=%u(isMission=%u)",
                          static_cast<unsigned long long>(st.entityPtr),
                          st.entityId,
                          st.entityFlagsE8,
                          static_cast<unsigned>((st.entityFlagsE8 & kEntityMissionMask) >> 19u),
                          st.isMissionBits() ? 1u : 0u);
        }
        ss << eb << "\n";
    } else {
        ss << "CEntity=N/A\n";
    }
    if (st.hasCVeh) {
        char vb[224]{};
        std::snprintf(vb, sizeof(vb),
                      "CVehicle=0x%llX vtbl=%s flagsE0(+0xE0)=0x%08X ownedByPlayer(b1)=%u stolen(b3)=%u [accessor=slot0x56/0x04FC0920]",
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
        char kb[288]{};
        std::snprintf(kb, sizeof(kb),
                      "KeysObj=0x%llX flags10=0x%08X neverUnlocks(b12)=%u needsKeys(b13)=%u entitledBit22(b22)=%u bit23(b23)=%u byte11=0x%02X(keyLocked=%u) byte12=0x%02X(supportsKeys=%u) [accessor=0x050572A0]",
                      static_cast<unsigned long long>(st.keysPtr),
                      st.keysFlags10,
                      st.neverUnlocksBit() ? 1u : 0u,
                      st.needsKeysBit() ? 1u : 0u,
                      st.entitledBit22() ? 1u : 0u,
                      st.bit23() ? 1u : 0u,
                      static_cast<unsigned>(st.keysByte11),
                      st.keyLockedBit() ? 1u : 0u,
                      static_cast<unsigned>(st.keysByte12),
                      st.supportsKeysBit() ? 1u : 0u);
        ss << kb << "\n";
    } else {
        ss << "KeysObj=N/A\n";
    }
    if (st.hasEvents) {
        char evb[160]{};
        std::snprintf(evb, sizeof(evb),
                      "EventsObj=0x%llX flags10=0x%08X registeredForEvents(b10)=%u [accessor=0x008A1820]",
                      static_cast<unsigned long long>(st.eventsPtr),
                      st.eventsFlags10,
                      st.registeredEventsBit() ? 1u : 0u);
        ss << evb << "\n";
    } else {
        ss << "EventsObj=N/A\n";
    }
    if (st.hasInvComp) {
        char icb[192]{};
        std::snprintf(icb, sizeof(icb),
                      "CVehicleInvComp=0x%llX boundKey(+0x2E0)=0x%08X fittedModCount(+0x304)=%u dumped=%zu [accessor=0x04E68150]",
                      static_cast<unsigned long long>(st.invCompPtr),
                      st.invCompBoundKey,
                      st.invCompModCount,
                      st.invCompModItems.size());
        ss << icb << "\n";
        if (!st.invCompModItems.empty()) {
            ss << "  invCompMods(+0x20 runtime):";
            for (std::size_t i = 0u; i < st.invCompModItems.size(); ++i) {
                if ((i % 8u) == 0u) ss << "\n   ";
                char mb[16]{};
                std::snprintf(mb, sizeof(mb), " 0x%08X", st.invCompModItems[i]);
                ss << mb;
            }
            ss << "\n";
        }
        if (!st.invCompStorageItems.empty()) {
            ss << "  invCompStorageItems([[+0x10]+0x10] CInventory):";
            for (std::size_t i = 0u; i < st.invCompStorageItems.size(); ++i) {
                if ((i % 8u) == 0u) ss << "\n   ";
                char mb[16]{};
                std::snprintf(mb, sizeof(mb), " 0x%08X", st.invCompStorageItems[i]);
                ss << mb;
            }
            ss << "\n";
        }
    } else {
        ss << "CVehicleInvComp=N/A\n";
    }
    if (st.hasBindComp) {
        char bcb[224]{};
        std::snprintf(bcb, sizeof(bcb),
                      "BindComp59=0x%llX invId(+0x1030)=0x%08X rawGuid(+0x1038/+0x1040)=0x%016llX:%016llX [accessor=slot0x59/0x050DA490]",
                      static_cast<unsigned long long>(st.bindCompPtr),
                      st.bindCompInvId,
                      static_cast<unsigned long long>(st.bindCompGuidLo),
                      static_cast<unsigned long long>(st.bindCompGuidHi));
        ss << bcb << "\n";
    } else {
        ss << "BindComp59=N/A\n";
    }

    ss << "\n[Stored Vehicle State Registry (0x0A4B9C2C / 0x0A4B9C30)]\n";
    if (!snap.hasStoredRegistry) {
        ss << "unavailable (anchors mismatched or unreadable)\n";
    } else {
        uint32_t detailedCount = 0u;
        std::map<std::pair<uint32_t, uint32_t>, std::vector<uint32_t>> twinGroups;
        for (const auto& e : snap.storedEntries) {
            if (e.detailedActive) ++detailedCount;
            if (e.itemKey18 != 0u) {
                twinGroups[{e.itemKey18, e.variantKey1C}].push_back(e.index);
            }
        }
        ss << "storedCount=" << snap.storedRegistryCount
           << " dumpedEntries=" << snap.storedEntries.size()
           << " detailedActive=" << detailedCount << "/50\n";
        if (snap.inventoryTruncated) {
            ss << "WARNING: inventory snapshot truncated; stored-state cross-references below may be incomplete\n";
        }
        for (const auto& e : snap.storedEntries) {
            char lb[320]{};
            std::snprintf(lb, sizeof(lb),
                          "  [%u] ptr=0x%llX stateId(+0x10)=0x%08X detailed(b2)=%u byte8=0x%02X qword0=0x%016llX(b32=%u) "
                          "entF8(+0x14)=0x%04X itemKey(+0x18)=0x%08X varKey(+0x1C)=0x%08X mods=%u/%u(ok=%u)",
                          e.index,
                          static_cast<unsigned long long>(e.entryPtr),
                          e.stateId,
                          e.detailedActive ? 1u : 0u,
                          static_cast<unsigned>(e.byte8),
                          static_cast<unsigned long long>(e.qword0),
                          e.bit32 ? 1u : 0u,
                          static_cast<unsigned>(e.entityFieldF8),
                          e.itemKey18,
                          e.variantKey1C,
                          e.modCount,
                          e.modCap,
                          e.hasModList ? 1u : 0u);
            ss << lb;
            if (e.stateId != 0u) {
                auto emitRefs = [&](const char* treeName, const std::vector<InventorySnapshotNode>& nodes) {
                    for (std::size_t ni = 0u; ni < nodes.size(); ++ni) {
                        const auto& n = nodes[ni];
                        if (n.hasVehMeta && n.vehMetaWords[6u] == e.stateId) {
                            char mb[160]{};
                            const char* slbl = labelKnownVehicleHash(n.slotHash);
                            std::snprintf(mb, sizeof(mb), " <- invSlot=0x%08X(%s) item=0x%08X [%s]",
                                          n.slotHash, slbl ? slbl : "?", n.itemHash, treeName);
                            ss << mb << " path=" << buildNodeInventoryPath(nodes, ni);
                        }
                    }
                };
                emitRefs("personal", snap.vehicleStorageNodes);
                emitRefs("property", snap.propertyGarageNodes);
            }
            const uint32_t liveKey = snap.hasCurrentVehItem && snap.currentVehItem != 0u
                                         ? snap.currentVehItem
                                         : st.invCompBoundKey;
            if (st.hasEntityFieldF8 && st.entityFieldF8 != 0u && liveKey != 0u &&
                e.entityFieldF8 == st.entityFieldF8 && e.itemKey18 == liveKey) {
                ss << " <- LIVE TARGET MATCH";
            }
            ss << "\n";
            if (e.hasRawBytes) {
                appendHexDump(ss, 0x00u, e.rawBytes.data(), e.rawBytes.size());
            }
        }
        bool anyTwins = false;
        for (const auto& kv : twinGroups) {
            if (kv.second.size() < 2u) continue;
            if (!anyTwins) {
                ss << "  [Stored State Twin Candidates (same +0x18/+0x1C, candidates only)]\n";
                anyTwins = true;
            }
            char tb[128]{};
            std::snprintf(tb, sizeof(tb), "    itemKey=0x%08X varKey=0x%08X entries=[",
                          kv.first.first, kv.first.second);
            ss << tb;
            for (std::size_t ti = 0u; ti < kv.second.size(); ++ti) {
                if (ti > 0u) ss << ", ";
                ss << kv.second[ti];
            }
            ss << "]\n";
        }
    }

    ss << "\n[Inventory SLOTID_VEHICLE_STORAGE (0x54952067)]\n";
    ss << "inventoryLoaded=" << (snap.inventoryLoaded ? 1 : 0)
       << " truncated=" << (snap.inventoryTruncated ? 1 : 0)
       << " totalWalked=" << snap.inventoryTotalNodes
       << " matchingNodes=" << snap.vehicleStorageNodes.size() << "\n";
    for (std::size_t i = 0u; i < snap.vehicleStorageNodes.size(); ++i) {
        appendInventoryNodeLines(ss, snap.vehicleStorageNodes, i, snap.itemVehicleTags);
    }

    ss << "\n[Inventory Property Garages (root slot 0x7802A00F -> 0xE99F1E83 -> 0x8D67A626/0xBBAA729F -> 0x48C26615)]\n";
    ss << "inventoryLoaded=" << (snap.inventoryLoaded ? 1 : 0)
       << " truncated=" << (snap.inventoryTruncated ? 1 : 0)
       << " propertyNodes=" << snap.propertyGarageNodes.size()
       << " persistentVehCount=" << countPersistentOwnedVehicles(snap) << "\n";
    for (std::size_t i = 0u; i < snap.propertyGarageNodes.size(); ++i) {
        appendInventoryNodeLines(ss, snap.propertyGarageNodes, i, snap.itemVehicleTags);
    }

    const auto personalAnom = detectSameSlotSiblingAnomalies(snap.vehicleStorageNodes);
    const auto propertyAnom = detectSameSlotSiblingAnomalies(snap.propertyGarageNodes);
    ss << "\n[Same-Slot Sibling Anomalies (stacked children sharing parent+slotHash)]\n";
    if (personalAnom.empty() && propertyAnom.empty()) {
        ss << "none\n";
    } else {
        auto emitAnomalies = [&](const char* treeName,
                                 const std::vector<InventorySnapshotNode>& nodes,
                                 const std::vector<SameSlotSiblingAnomaly>& anoms) {
            for (const auto& a : anoms) {
                char ab[224]{};
                const char* slbl = labelKnownVehicleHash(a.slotHash);
                std::snprintf(ab, sizeof(ab),
                              "  [%s] count=%zu slot=0x%08X(%s) parentGuid=0x%016llX:%016llX parentPath=%s\n",
                              treeName,
                              a.childIndices.size(),
                              a.slotHash,
                              slbl ? slbl : "?",
                              static_cast<unsigned long long>(a.parentGuidLo),
                              static_cast<unsigned long long>(a.parentGuidHi),
                              a.parentPath.c_str());
                ss << ab;
                for (std::size_t ci : a.childIndices) {
                    const auto& cn = nodes[ci];
                    char cb[192]{};
                    std::snprintf(cb, sizeof(cb),
                                  "    childIdx=%u item=0x%08X guid=0x%016llX:%016llX byte44=0x%02X hasVehMeta=%u instId=0x%08X stateId=0x%08X\n",
                                  static_cast<unsigned>(cn.childIndex),
                                  cn.itemHash,
                                  static_cast<unsigned long long>(cn.guidLo),
                                  static_cast<unsigned long long>(cn.guidHi),
                                  static_cast<unsigned>(cn.committedByte44),
                                  cn.hasVehMeta ? 1u : 0u,
                                  cn.hasVehMeta ? cn.vehMetaWords[3u] : 0u,
                                  cn.hasVehMeta ? cn.vehMetaWords[6u] : 0u);
                    ss << cb;
                }
            }
        };
        emitAnomalies("personal", snap.vehicleStorageNodes, personalAnom);
        emitAnomalies("property", snap.propertyGarageNodes, propertyAnom);
    }

    if (!snap.containerSlots.empty()) {
        ss << "\n[ItemDB Declared Vehicle Container Slots]\n";
        for (const auto& cs : snap.containerSlots) {
            char cb[160]{};
            const char* clbl = labelKnownVehicleHash(cs.itemKey);
            std::snprintf(cb, sizeof(cb),
                          "  item=0x%08X(%s) filloutOk=%d defGroup=0x%08X declaredCount=%u dumped=%zu",
                          cs.itemKey,
                          clbl ? clbl : "?",
                          cs.filloutOk ? 1 : 0,
                          cs.defGroup,
                          cs.declaredCount,
                          cs.slotHashes.size());
            ss << cb << "\n";
            if (!cs.slotHashes.empty()) {
                ss << "    slots:";
                for (std::size_t i = 0u; i < cs.slotHashes.size(); ++i) {
                    if ((i % 4u) == 0u) ss << "\n     ";
                    char sb[64]{};
                    const char* slbl = labelKnownVehicleHash(cs.slotHashes[i]);
                    std::snprintf(sb, sizeof(sb), " 0x%08X(%s)",
                                  cs.slotHashes[i], slbl ? slbl : "?");
                    ss << sb;
                }
                ss << "\n";
            }
        }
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
    caps_.getCurrentVehItem  = resolveExact("VEHICLE::_GET_CURRENT_VEHICLE_ITEM", kNatVehDiagCurrentVehItem);
    caps_.getModItemsOnVeh   = resolveExact("VEHICLE::_GET_MOD_ITEMS_ON_VEHICLE", kNatVehGetModItemsOnVehicle);
    caps_.hasStoredCurrVeh   = resolveExact("PLAYER::_HAS_PLAYER_STORED_CURRENT_VEHICLE", kNatPlayerHasStoredCurrentVeh);
    caps_.isParkedUnclaimed  = resolveExact("VEHICLE::_GET_IS_VEHICLE_PARKED_AND_UNCLAIMED", kNatVehParkedAndUnclaimed);
    caps_.getCurModInSlot    = resolveExact("VEHICLE::_GET_CURRENT_MOD_ITEM_IN_SLOT_ON_VEHICLE", kNatVehGetCurrentModInSlot);
    caps_.getItemVariant     = resolveExact("VEHICLE::_GET_ITEM_VARIANT", kNatVehGetItemVariant);
    caps_.decorIsRegistered  = resolveExact("DECORATOR::DECOR_IS_REGISTERED_AS_TYPE", kNatDecorIsRegisteredAsType);
    caps_.decorExistOn       = resolveExact("DECORATOR::DECOR_EXIST_ON", kNatDecorExistOn);
    caps_.decorGetBool       = resolveExact("DECORATOR::DECOR_GET_BOOL", kNatDecorGetBool);
    caps_.decorGetInt        = resolveExact("DECORATOR::DECOR_GET_INT", kNatDecorGetInt);
    caps_.getTransportFlag   = resolveExact("AITRANSPORT::GET_TRANSPORT_CONFIG_FLAG", kNatAiTransportGetConfigFlag);
    caps_.getOwnedEntity     = resolveExact("ENTITY::_GET_OWNED_ENTITY", kNatEntGetOwnedEntity);
    caps_.playerGetIndex     = resolveExact("PLAYER::GET_PLAYER_INDEX", kNatPlayerGetIndex);
    caps_.playerGetCharHash  = resolveExact("PLAYER::_GET_PLAYER_CHARACTER_HASH", kNatPlayerGetCharHash);
    caps_.audioRadioIsOn     = resolveExact("AUDIO::_GET_ENTITY_RADIO_IS_ON", kNatAudioGetEntityRadioIsOn);
    caps_.audioRadioStation  = resolveExact("AUDIO::_GET_ENTITY_RADIO_STATION", kNatAudioGetEntityRadioStat);
    caps_.vehIsBigVehicle    = resolveExact("VEHICLE::IS_BIG_VEHICLE", kNatVehIsBigVehicle);
    caps_.itemDbFilloutInfo  = resolveExact("ITEMDATABASE::ITEMDATABASE_FILLOUT_ITEM_INFO", kNatItemDbFilloutItemInfo);
    caps_.itemDbSlotCount    = resolveExact("ITEMDATABASE::_ITEMDATABASE_GET_HAS_SLOT_COUNT", kNatItemDbGetHasSlotCount);
    caps_.itemDbSlotInfo     = resolveExact("ITEMDATABASE::_ITEMDATABASE_GET_HAS_SLOT_INFO", kNatItemDbGetHasSlotInfo);
    caps_.itemDbDoesHaveTag  = resolveExact("ITEMDATABASE::_ITEMDATABASE_DOES_ITEM_HAVE_TAG", kNatItemDbDoesItemHaveTag);
    caps_.getInfoForItemEnt  = resolveExact("ENTITY::_GET_INFO_FOR_ITEM_ON_ENTITY", kNatEntGetInfoForItemOnEntity);
    caps_.getInvIdFromPed    = resolveExact("INVENTORY::_INVENTORY_GET_INVENTORY_ID_FROM_PED", kNatInvGetInventoryIdFromPed);
}

bool VehicleDiagCapture::queryItemHasTag(uint32_t itemKey, uint32_t tagHash, bool& hasOut) {
    hasOut = false;
    if (!host_.has_natives() || !caps_.itemDbDoesHaveTag || itemKey == 0u || tagHash == 0u) return false;
    vise::NativeCall c;
    c.push_u64(static_cast<uint64_t>(itemKey));
    c.push_u64(static_cast<uint64_t>(tagHash));
    c.push_u64(0ull);
    if (host_.invoke_native(kNatItemDbDoesItemHaveTag, c) != VISE_OK) return false;
    hasOut = (c.return_u64(0u) & 0xFFull) != 0u;
    return true;
}

ItemDbContainerSlotsDiag VehicleDiagCapture::probeContainerDeclaredSlots(uint32_t containerItemKey) {
    ItemDbContainerSlotsDiag d{};
    d.itemKey = containerItemKey;
    if (!host_.has_natives() || !caps_.itemDbFilloutInfo || !caps_.itemDbSlotCount || !caps_.itemDbSlotInfo ||
        containerItemKey == 0u) {
        return d;
    }
    alignas(16) uint32_t itemInfo[12]{};
    {
        vise::NativeCall c;
        c.push_u64(static_cast<uint64_t>(containerItemKey));
        c.push_u64(reinterpret_cast<uint64_t>(itemInfo));
        c.push_u64(0ull);
        if (host_.invoke_native(kNatItemDbFilloutItemInfo, c) != VISE_OK || (c.return_u64(0u) & 0xFFull) == 0u) {
            return d;
        }
    }
    d.filloutOk = true;
    d.defGroup  = itemInfo[1u];  // verified shared.cs:517204 & 0x020A076B: out+0x04 = defGroup
    if (d.defGroup == 0u) return d;

    {
        vise::NativeCall c;
        c.push_u64(static_cast<uint64_t>(d.defGroup));
        c.push_u64(0ull);
        if (host_.invoke_native(kNatItemDbGetHasSlotCount, c) != VISE_OK) {
            return d;
        }
        d.declaredCount = static_cast<uint32_t>(c.return_u64(0u) & 0xFFFFFFFFull);
    }

    const uint32_t lim = std::min<uint32_t>(d.declaredCount, kVehDiagMaxDeclaredSlots);
    d.slotHashes.reserve(lim);
    for (uint32_t i = 0u; i < lim; ++i) {
        alignas(16) uint32_t slotInfo[4]{};
        vise::NativeCall c;
        c.push_u64(static_cast<uint64_t>(d.defGroup));
        c.push_i32(static_cast<int32_t>(i));
        c.push_u64(reinterpret_cast<uint64_t>(slotInfo));
        c.push_u64(0ull);
        if (host_.invoke_native(kNatItemDbGetHasSlotInfo, c) == VISE_OK &&
            (c.return_u64(0u) & 0xFFull) != 0u &&
            slotInfo[0u] != 0u) {
            d.slotHashes.push_back(slotInfo[0u]);
        }
    }
    return d;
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

bool VehicleDiagCapture::readTransportFlag(const EntityHandle16& h, int32_t flagId, bool& out) {
    if (!caps_.getTransportFlag || !h.valid() || !host_.has_natives()) return false;
    vise::NativeCall call;
    call.push_handle({h.lo, h.hi});
    call.push_i32(flagId);
    if (host_.invoke_native(kNatAiTransportGetConfigFlag, call) != VISE_OK) return false;
    out = (call.return_u64(0u) & 0xFFull) != 0u;
    return true;
}

DecorBoolDiag VehicleDiagCapture::readDecorBool(const EntityHandle16& h, uint32_t decorHash) {
    DecorBoolDiag d{};
    if (!caps_.decorIsRegistered || !caps_.decorExistOn || !caps_.decorGetBool ||
        !h.valid() || decorHash == 0u || !host_.has_natives()) {
        return d;
    }
    {
        vise::NativeCall c;
        c.push_u64(static_cast<uint64_t>(decorHash));
        c.push_i32(kDecorTypeBool);
        if (host_.invoke_native(kNatDecorIsRegisteredAsType, c) != VISE_OK) return d;
        d.registered = (c.return_u64(0u) & 0xFFull) != 0u;
    }
    if (!d.registered) {
        d.probed = true;
        return d;
    }
    {
        vise::NativeCall c;
        c.push_handle({h.lo, h.hi});
        c.push_u64(static_cast<uint64_t>(decorHash));
        if (host_.invoke_native(kNatDecorExistOn, c) != VISE_OK) return d;
        d.exists = (c.return_u64(0u) & 0xFFull) != 0u;
    }
    d.probed = true;
    if (!d.exists) return d;
    {
        vise::NativeCall c;
        c.push_handle({h.lo, h.hi});
        c.push_u64(static_cast<uint64_t>(decorHash));
        if (host_.invoke_native(kNatDecorGetBool, c) == VISE_OK) {
            d.readOk = true;
            d.value  = (c.return_u64(0u) & 0xFFull) != 0u;
        }
    }
    return d;
}

DecorIntDiag VehicleDiagCapture::readDecorInt(const EntityHandle16& h, uint32_t decorHash) {
    DecorIntDiag d{};
    if (!caps_.decorIsRegistered || !caps_.decorExistOn || !caps_.decorGetInt ||
        !h.valid() || decorHash == 0u || !host_.has_natives()) {
        return d;
    }
    {
        vise::NativeCall c;
        c.push_u64(static_cast<uint64_t>(decorHash));
        c.push_i32(kDecorTypeInt);
        if (host_.invoke_native(kNatDecorIsRegisteredAsType, c) != VISE_OK) return d;
        d.registered = (c.return_u64(0u) & 0xFFull) != 0u;
    }
    if (!d.registered) {
        d.probed = true;
        return d;
    }
    {
        vise::NativeCall c;
        c.push_handle({h.lo, h.hi});
        c.push_u64(static_cast<uint64_t>(decorHash));
        if (host_.invoke_native(kNatDecorExistOn, c) != VISE_OK) return d;
        d.exists = (c.return_u64(0u) & 0xFFull) != 0u;
    }
    d.probed = true;
    if (!d.exists) return d;
    {
        vise::NativeCall c;
        c.push_handle({h.lo, h.hi});
        c.push_u64(static_cast<uint64_t>(decorHash));
        if (host_.invoke_native(kNatDecorGetInt, c) == VISE_OK) {
            d.readOk = true;
            d.value  = c.return_i32(0u);
        }
    }
    return d;
}

VehicleInfoSnapshot VehicleDiagCapture::capture(const mm::TargetImageMatch& target,
                                                bool storyLock,
                                                const StoryState& story,
                                                const std::vector<InventorySnapshotNode>& inventoryNodes,
                                                bool inventoryLoaded,
                                                bool inventoryTruncated) {
    ensureProbed();

    VehicleInfoSnapshot snap{};
    snap.timestampMs    = GetTickCount64();
    if (host_.get()) {
        snap.hostAbiMajor = host_.get()->abi_major;
        snap.hostAbiMinor = host_.get()->abi_minor;
        vise_target_image_info_v1 tinfo{};
        if (host_.target_image(&tinfo) == VISE_OK) {
            snap.hasHostTargetInfo = true;
            snap.hostTargetBase    = static_cast<uintptr_t>(tinfo.base_address);
            snap.hostTargetSize    = tinfo.image_size;
            snap.hostTargetStamp   = tinfo.coff_timestamp;
            snap.hostTargetBuild   = std::string(vise::view(tinfo.build));
        }
    }
    snap.storyLock      = storyLock;
    snap.storyKnown     = story.known;
    snap.missionFlag    = story.mission;
    snap.cutsceneActive = story.cutscene;
    if (target.coreMatched && target.imageBase != 0u) {
        snap.hasCharSwapFlag = readPodGuarded(target.imageBase + mm::kRvaCharSwapFlagByte, snap.charSwapFlagByte);
    }

    if (host_.has_natives() && caps_.hasStoredCurrVeh) {
        vise::NativeCall c;
        c.push_bool(false);
        if (host_.invoke_native(kNatPlayerHasStoredCurrentVeh, c) == VISE_OK) {
            snap.hasStoredCurrentVeh = true;
            snap.storedCurrentVeh    = (c.return_u64(0u) & 0xFFull) != 0u;
        }
    }

    if (host_.has_natives() && caps_.playerGetIndex) {
        vise::NativeCall idxCall;
        if (host_.invoke_native(kNatPlayerGetIndex, idxCall) == VISE_OK) {
            snap.hasPlayerIndex = true;
            snap.playerIndex    = idxCall.return_i32(0u);
        }
    }
    if (host_.has_natives() && caps_.playerGetCharHash) {
        vise::NativeCall chCall;
        chCall.push_i32(snap.hasPlayerIndex ? snap.playerIndex : 0);
        if (host_.invoke_native(kNatPlayerGetCharHash, chCall) == VISE_OK) {
            snap.hasActiveCharHash = true;
            snap.activeCharHash    = static_cast<uint32_t>(chCall.return_u64(0u) & 0xFFFFFFFFull);
        }
    }

    if (host_.has_natives() && caps_.playerPedId) {
        vise::NativeCall pedCall;
        if (host_.invoke_native(kNatVehPlayerPedId, pedCall) == VISE_OK) {
            const auto h = pedCall.return_handle(0u);
            snap.playerPed = {h.lo, h.hi};
        }
    }

    if (snap.playerPed.valid() && doesEntityExist(snap.playerPed)) {
        if (caps_.getInvIdFromPed) {
            vise::NativeCall c;
            c.push_handle({snap.playerPed.lo, snap.playerPed.hi});
            if (host_.invoke_native(kNatInvGetInventoryIdFromPed, c) == VISE_OK) {
                snap.hasPlayerInvId = true;
                snap.playerInvId    = static_cast<uint32_t>(c.return_u64(0u) & 0xFFFFFFFFull);
            }
        }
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
        if (caps_.getOwnedEntity) {
            // Verified 1.0.2.1 handler 0x03C0BDE0: (pedHandle[2], entityType=2(vehicle), includeActive=true) -> EntityHandle16
            vise::NativeCall c;
            c.push_handle({snap.playerPed.lo, snap.playerPed.hi});
            c.push_i32(2);
            c.push_bool(true);
            if (host_.invoke_native(kNatEntGetOwnedEntity, c) == VISE_OK) {
                const auto h = c.return_handle(0u);
                EntityHandle16 cand{h.lo, h.hi};
                if (doesEntityExist(cand)) snap.ownedVeh = cand;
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
    snap.ownedVehMatch = snap.targetVeh.valid() && snap.ownedVeh.valid() && (snap.targetVeh == snap.ownedVeh);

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
        snap.hasParkedUnclaimed = invokeHandleBool(caps_.isParkedUnclaimed, kNatVehParkedAndUnclaimed, snap.targetVeh, snap.parkedUnclaimed);
        if (caps_.getCurrentVehItem) {
            vise::NativeCall c;
            c.push_handle({snap.targetVeh.lo, snap.targetVeh.hi});
            if (host_.invoke_native(kNatVehDiagCurrentVehItem, c) == VISE_OK) {
                snap.hasCurrentVehItem = true;
                snap.currentVehItem    = static_cast<uint32_t>(c.return_u64(0u) & 0xFFFFFFFFull);
            }
        }
        if (caps_.getItemVariant && snap.hasCurrentVehItem && snap.currentVehItem != 0u) {
            vise::NativeCall c;
            c.push_u64(static_cast<uint64_t>(snap.currentVehItem));
            if (host_.invoke_native(kNatVehGetItemVariant, c) == VISE_OK) {
                snap.hasItemVariant = true;
                snap.itemVariant    = static_cast<uint32_t>(c.return_u64(0u) & 0xFFFFFFFFull);
            }
        }
        if (caps_.getCurModInSlot) {
            vise::NativeCall c;
            c.push_handle({snap.targetVeh.lo, snap.targetVeh.hi});
            c.push_u64(static_cast<uint64_t>(kVehSlotTracker));
            if (host_.invoke_native(kNatVehGetCurrentModInSlot, c) == VISE_OK) {
                snap.hasTrackerModItem = true;
                snap.trackerModItem    = static_cast<uint32_t>(c.return_u64(0u) & 0xFFFFFFFFull);
            }
        }
        snap.hasTransportFlag40 = readTransportFlag(snap.targetVeh, 40, snap.transportFlag40);
        snap.hasTransportFlag48 = readTransportFlag(snap.targetVeh, 48, snap.transportFlag48);
        snap.hasTransportFlag60 = readTransportFlag(snap.targetVeh, 60, snap.transportFlag60);
        snap.hasTransportFlag77 = readTransportFlag(snap.targetVeh, 77, snap.transportFlag77);
        if (caps_.getInfoForItemEnt) {
            // Verified 1.0.2.1 RVA 0x03E85C80 -> 0x020A1880 (zero TLS):
            //   (entityHandle16, uint32_t* outInvId, guid16* outGuid) -> void.
            // Zero-init a 32-byte 16-byte-aligned buffer: [0..3]=outInvId, [4..15]=guard zeros, [16..31]=outGuid16.
            alignas(16) std::array<uint8_t, 32u> rawBuf{};
            vise::NativeCall c;
            c.push_handle({snap.targetVeh.lo, snap.targetVeh.hi});
            c.push_u64(reinterpret_cast<uint64_t>(&rawBuf[0u]));
            c.push_u64(reinterpret_cast<uint64_t>(&rawBuf[16u]));
            if (host_.invoke_native(kNatEntGetInfoForItemOnEntity, c) == VISE_OK) {
                snap.entityItemBinding.probed   = true;
                snap.entityItemBinding.rawBytes = rawBuf;
                std::memcpy(&snap.entityItemBinding.invId, &rawBuf[0u], sizeof(uint32_t));
                std::memcpy(&snap.entityItemBinding.guidLo, &rawBuf[16u], sizeof(uint64_t));
                std::memcpy(&snap.entityItemBinding.guidHi, &rawBuf[24u], sizeof(uint64_t));
            }
        }
        snap.hasIsBigVehicle    = invokeHandleBool(caps_.vehIsBigVehicle, kNatVehIsBigVehicle, snap.targetVeh, snap.isBigVehicle);
        if (caps_.audioRadioIsOn) {
            vise::NativeCall c;
            c.push_handle({snap.targetVeh.lo, snap.targetVeh.hi});
            c.push_bool(true);
            if (host_.invoke_native(kNatAudioGetEntityRadioIsOn, c) == VISE_OK) {
                snap.hasRadioIsOn = true;
                snap.radioIsOn    = (c.return_u64(0u) & 0xFFull) != 0u;
            }
        }
        if (caps_.audioRadioStation) {
            vise::NativeCall c;
            c.push_handle({snap.targetVeh.lo, snap.targetVeh.hi});
            if (host_.invoke_native(kNatAudioGetEntityRadioStat, c) == VISE_OK) {
                snap.hasRadioStation = true;
                snap.radioStation    = static_cast<uint32_t>(c.return_u64(0u) & 0xFFFFFFFFull);
            }
        }
        snap.decorForceTracker  = readDecorBool(snap.targetVeh, kDecorVehForceTracker);
        snap.decorRegistered    = readDecorBool(snap.targetVeh, kDecorVehRegistered);
        snap.decorUnregistered  = readDecorBool(snap.targetVeh, kDecorVehUnregistered);
        snap.decorPersonalFlag  = readDecorBool(snap.targetVeh, kDecorVehPersonalFlag);
        snap.decorIneligible    = readDecorBool(snap.targetVeh, kDecorVehIneligible);
        snap.decorBlocked50B8   = readDecorBool(snap.targetVeh, kDecorVehBlocked50B8);
        snap.decorInstanceId    = readDecorInt(snap.targetVeh, kDecorVehInstanceId);
        snap.decorVariant       = readDecorInt(snap.targetVeh, kDecorVehVariant);
        if (caps_.getModItemsOnVeh) {
            alignas(16) uint64_t outArrPtr = 0u;
            vise::NativeCall c;
            c.push_handle({snap.targetVeh.lo, snap.targetVeh.hi});
            c.push_u64(reinterpret_cast<uint64_t>(&outArrPtr));
            if (host_.invoke_native(kNatVehGetModItemsOnVehicle, c) == VISE_OK && outArrPtr != 0u) {
                readScriptModItemsArrayGuarded(static_cast<uintptr_t>(outArrPtr),
                                               snap.hasScriptModItems,
                                               snap.scriptModItemCount,
                                               snap.scriptModItems);
            }
        }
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

    readPedOwnedCompGuarded(target, snap.pedOwnedComp);
    readVehicleStructsGuarded(target, snap.targetVeh, snap.structs);
    readStoredVehicleRegistryGuarded(target, snap.hasStoredRegistry, snap.storedRegistryCount, snap.storedEntries);

    if (host_.has_natives() && caps_.itemDbFilloutInfo && caps_.itemDbSlotCount && caps_.itemDbSlotInfo) {
        static constexpr std::array<uint32_t, 4> kContainerKeys = {
            kItemVehicleStorageRoot,
            kItemVehicleStoragePersonal,
            kItemVehicleStorageGarage,
            kItemVehicleStorageExclusive,
        };
        snap.containerSlots.reserve(kContainerKeys.size());
        for (uint32_t key : kContainerKeys) {
            snap.containerSlots.push_back(probeContainerDeclaredSlots(key));
        }
    }

    snap.inventoryLoaded     = inventoryLoaded;
    snap.inventoryTruncated  = inventoryTruncated;
    snap.inventoryTotalNodes = static_cast<uint32_t>(inventoryNodes.size());
    snap.vehicleStorageNodes = filterVehicleStorageSubtree(inventoryNodes);
    snap.propertyGarageNodes = filterPropertyGarageSubtrees(inventoryNodes);

    if (host_.has_natives() && caps_.itemDbDoesHaveTag) {
        std::set<uint32_t> uniqueItems;
        if (snap.hasCurrentVehItem && snap.currentVehItem != 0u) {
            uniqueItems.insert(snap.currentVehItem);
        }
        for (const auto& n : snap.vehicleStorageNodes) {
            if (n.itemHash != 0u) uniqueItems.insert(n.itemHash);
        }
        for (const auto& n : snap.propertyGarageNodes) {
            if (n.itemHash != 0u) uniqueItems.insert(n.itemHash);
        }
        snap.itemVehicleTags.reserve(uniqueItems.size());
        for (uint32_t itemKey : uniqueItems) {
            bool hasVeh = false;
            bool hasExc = false;
            if (queryItemHasTag(itemKey, kItemTagVehicle, hasVeh) &&
                queryItemHasTag(itemKey, kItemTagVehicleExclude, hasExc)) {
                snap.itemVehicleTags.push_back({itemKey, hasVeh, hasExc});
            }
        }
    }
    return snap;
}

}  // namespace kuro
