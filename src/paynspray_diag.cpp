#include "paynspray_diag.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>

namespace kuro {

namespace {

using GetNativeTracerBridgeFn = int(VISE_CALL*)(void* out, uint32_t size);

const char* eventKindName(PaynSprayEventKind k) noexcept {
    switch (k) {
    case PaynSprayEventKind::InvAddOpInit:      return "INV_ADD_OP_INIT (0x02EBA520)";
    case PaynSprayEventKind::InvTxSubmit:       return "INV_TX_SUBMIT   (0x00DAABA0)";
    case PaynSprayEventKind::InvRemoveWrapper:  return "INV_REMOVE_WRAP (0x02EC0D10)";
    case PaynSprayEventKind::InvRemoveWorker:   return "INV_REMOVE_WORK (0x01794D60)";
    case PaynSprayEventKind::KeysSetEntitled:   return "KEYS_SET_BIT22  (0x00767D60)";
    case PaynSprayEventKind::VehModelFromItem:  return "VEH_MODEL_ITEM  (0x04AAAD00)";
    case PaynSprayEventKind::VehModelSlotItems: return "VEH_SLOT_ITEMS  (0x04AAAB00)";
    case PaynSprayEventKind::ItemFitsSlot:      return "ITEM_FITS_SLOT  (0x0333A220)";
    case PaynSprayEventKind::VehInvKeyReader:   return "VEH_INV_KEY_RD  (0x04AB3520)";
    case PaynSprayEventKind::KeysDeferredJob:   return "KEYS_DEFER_JOB  (0x02093BB0)";
    case PaynSprayEventKind::TreeAddEntry:      return "TREE_ADD_ENTRY  (0x01113190)";
    case PaynSprayEventKind::TreeAddRecurse:    return "TREE_ADD_RECUR  (0x02EB6790)";
    case PaynSprayEventKind::TreeAddValidate:   return "TREE_ADD_VALID  (0x02EB65C0)";
    default:                                    return "UNKNOWN";
    }
}

void appendLabeledHash(std::ostringstream& ss, const char* prefix, uint32_t hash) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%s=0x%08X", prefix, hash);
    ss << buf;
    if (const char* lbl = labelKnownVehicleHash(hash)) {
        ss << "(" << lbl << ")";
    }
}

}  // namespace

bool queryViseNativeTracerBridge(ViseNativeTracerApiV1& out) noexcept {
    out = {};
    const HMODULE coreMod = GetModuleHandleW(L"vise_core.dll");
    if (!coreMod) return false;

    const auto getter = reinterpret_cast<GetNativeTracerBridgeFn>(
        GetProcAddress(coreMod, "vise_core_get_native_tracer_bridge"));
    if (!getter) return false;

    ViseNativeTracerApiV1 api{};
    if (!getter(&api, static_cast<uint32_t>(sizeof(api)))) return false;
    if (api.version != kViseNativeTracerApiVersion || api.size < sizeof(api)) return false;
    if (!api.ctx || !api.set_enabled || !api.set_flags || !api.clear_records || !api.stats || !api.dump_to_file) {
        return false;
    }
    out = api;
    return true;
}

const char* labelKnownVehicleHash(uint32_t hash) noexcept {
    switch (hash) {
    case 0x54952067u: return "slotid_vehicle_storage";
    case 0x87C367A9u: return "vehicle_storage";
    case 0x55A21112u: return "slot_personal_container";
    case 0x9D966C16u: return "vehicle_storage_personal";
    case 0xF5D60055u: return "slot_garage_container";
    case 0xD74179C5u: return "vehicle_storage_garage";
    case 0x6B5ED08Cu: return "slot_exclusive_container";
    case 0xAB5BBF65u: return "vehicle_storage_exclusive";
    case 0x48C26615u: return "slotid_garage";
    case 0x94EEF809u: return "garage_10";
    case 0x7802A00Fu: return "slot_property_storage";
    case 0xBAD2E902u: return "property_storage_jason";
    case 0xF773FC77u: return "property_storage_lucia";
    case 0xE99F1E83u: return "slot_property_entry";
    case 0x8D67A626u: return "slot_garage_primary";
    case 0xBBAA729Fu: return "slot_garage_secondary";
    case 0xB614395Bu: return "property_garage_container";
    case 0x58DD14DAu: return "slot_cash_or_subcontainer";
    case 0xA211D786u: return "non_vehicle_container_a211d786";
    case 0x072B3FF4u: return "player_jason";
    case 0xD058819Fu: return "player_lucia";
    case 0x2255FA35u: return "slotid_vehicle_0";
    case 0x1142580Eu: return "slotid_vehicle_1";
    case 0xA772847Cu: return "slotid_vehicle_2";
    case 0xD6AA62EBu: return "slotid_vehicle_3";
    case 0xCBE84D67u: return "slotid_vehicle_4";
    case 0xB687229Du: return "slotid_vehicle_5";
    case 0xA5B88100u: return "slotid_vehicle_6";
    case 0xDBFBED86u: return "slotid_vehicle_7";
    case 0xC9B648FBu: return "slotid_vehicle_8";
    case 0x80CDB72Bu: return "slotid_vehicle_9";
    case 0x4B25ABEFu: return "slotid_vehicle_10";
    case 0x9A02C9A8u: return "slotid_vehicle_11";
    case 0xABB16D05u: return "slotid_vehicle_12";
    case 0x080B25D3u: return "slotid_vehicle_13";
    case 0x7140F841u: return "slotid_vehicle_14";
    case 0x446B1E96u: return "slotid_vehicle_15";
    case 0x4DDD317Au: return "slotid_vehicle_16";
    case 0xCAF82BAEu: return "slotid_vehicle_17";
    case 0x1CA74F0Bu: return "slotid_vehicle_18";
    case 0x268462C5u: return "slotid_vehicle_19";
    case 0x23C538BEu: return "slotid_trunk";
    case 0x53511513u: return "vehicle_trunk_default";
    case 0xC4DE1C03u: return "slotid_tool";
    case 0xA1212100u: return "slotid_none";
    case 0x8C570222u: return "slot_tracker";
    case 0x2B95CC1Du: return "reason_add_item";
    case 0x05A6C39Du: return "reason_mirrored_add";
    case 0x82F1E033u: return "reason_veh_store_add";
    case 0xECEB95A9u: return "reason_veh_store_sub";
    case 0x8F86DE4Fu: return "reason_remove_item";
    case 0x1FD3F26Bu: return "reason_remove_items_plural";
    case 0x2580F5BBu: return "reason_removed";
    case 0x066532DDu: return "reason_pns_add";
    case 0x7F13EB4Au: return "reason_pns_remove";
    case 0xDFADCFB3u: return "reason_move_item";
    case 0x39F81E9Au: return "reason_script_place";
    case 0xE5191663u: return "reason_direct_add";
    case 0xBCB1B9BBu: return "tag_vehicle";
    case 0xECD89B78u: return "tag_vehicle_exclude";
    case 0x34F0C579u: return "bogan_storage_item";
    case 0xAFA90497u: return "bogan_live_key";
    case 0x207709B7u: return "slot0_starter_storage_item";
    case 0xE9AC8678u: return "slot0_starter_live_key";
    case 0x92ED7092u: return "slot1_lucia_storage_item";
    case 0xFC517ACCu: return "slot1_lucia_live_key";
    case 0x2D22FA8Du: return "truck_storage_item";
    case 0x55A7A961u: return "truck_live_key";
    case 0xD9F82267u: return "truck_trunk_item";
    case 0x3262A68Du: return "suv_storage_item";
    case 0x31064503u: return "suv_live_key";
    case 0xCAC34113u: return "small_red_storage_item";
    case 0xD558906Au: return "small_red_live_key";
    case 0x0D9C71B0u: return "small_black_storage_item";
    case 0xAB64413Bu: return "small_black_live_key";
    case 0xDD245B9Cu: return "class_vehicle_item";
    case 0x7A5E4819u: return "class_vehicle_mod";
    default:          return nullptr;
    }
}

const char* labelKnownVehicleModel64(uint64_t modelHash) noexcept {
    switch (modelHash) {
    case 0xF2AE22B4FF884488ull: return "bogan";
    case 0xD955DFF62D34D472ull: return "meritlx";
    case 0x334A71C4C0F2E29Eull: return "primo";
    case 0x6B51DDE796318472ull: return "chino";
    case 0x6CA96923A869BA29ull: return "arcturus";
    default:                    return nullptr;
    }
}

bool isVehicleStorageSlotHash(uint32_t slotHash) noexcept {
    switch (slotHash) {
    case 0x54952067u:  // slotid_vehicle_storage
    case 0x87C367A9u:  // vehicle_storage
    case 0x55A21112u:  // slot_personal_container
    case 0x9D966C16u:  // vehicle_storage_personal
    case 0x6B5ED08Cu:  // slot_exclusive_container
    case 0xAB5BBF65u:  // vehicle_storage_exclusive
    case 0x2255FA35u:  // slotid_vehicle_0
    case 0x1142580Eu:  // slotid_vehicle_1
    case 0xA772847Cu:  // slotid_vehicle_2
    case 0xD6AA62EBu:  // slotid_vehicle_3
    case 0xCBE84D67u:  // slotid_vehicle_4
    case 0xB687229Du:  // slotid_vehicle_5
    case 0x23C538BEu:  // slotid_trunk
        return true;
    default:
        return false;
    }
}

std::string formatPaynSprayReport(const PaynSprayCaptureReport& r) {
    std::ostringstream ss;
    const uint64_t durationMs = (r.stoppedAtMs >= r.startedAtMs) ? (r.stoppedAtMs - r.startedAtMs) : 0u;

    ss << "Kuro MDRenu Pay 'n' Spray Read-Only Observer Report (v0.2.3 DevMode)\n";
    ss << "startedMs=" << r.startedAtMs
       << " stoppedMs=" << r.stoppedAtMs
       << " durationMs=" << durationMs
       << " hostAbi=" << r.hostAbiMajor << "." << r.hostAbiMinor << "\n";
    const bool captureComplete = (r.droppedEvents == 0u && !r.drainIncomplete);
    ss << "engineHooks=" << r.hooksInstalled << "/" << r.hooksTotal
       << " capturedEvents=" << r.events.size()
       << " droppedEvents=" << r.droppedEvents
       << " drainIncomplete=" << (r.drainIncomplete ? "1 (WARNING: active callback did not drain before snapshot; capture may be incomplete)" : "0")
       << " captureComplete=" << (captureComplete ? 1 : 0)
       << "\n";
    ss << "viseNativeTracer=" << (r.viseTracerAvailable ? "ACTIVE" : "OFF (disabled; zero-lag surgical mode)")
       << " gameHookActive=" << (r.viseTracerGameHook ? 1 : 0)
       << " totalHits=" << r.viseTracerHits
       << " uniqueHashes=" << r.viseTracerUnique
       << " jsonlFile=" << (r.viseTracerJsonlFile.empty() ? "none" : r.viseTracerJsonlFile) << "\n";

    // Build GUID -> resolved inventory path table from Before + After snapshots (personal + property trees).
    using GuidKey = std::pair<uint64_t, uint64_t>;
    std::map<GuidKey, std::string> guidPaths;
    auto indexSnapGuids = [&guidPaths](const char* snapTag, const VehicleInfoSnapshot& snap) {
        auto indexTree = [&](const char* treeTag, const std::vector<InventorySnapshotNode>& nodes) {
            for (std::size_t i = 0u; i < nodes.size(); ++i) {
                const auto& n = nodes[i];
                if (n.guidLo == 0u && n.guidHi == 0u) continue;
                const GuidKey key{n.guidLo, n.guidHi};
                if (guidPaths.find(key) == guidPaths.end()) {
                    guidPaths.emplace(key, std::string(snapTag) + ":" + treeTag + ":" + buildNodeInventoryPath(nodes, i));
                }
            }
        };
        indexTree("personal", snap.vehicleStorageNodes);
        indexTree("property", snap.propertyGarageNodes);
    };
    if (r.hasBeforeSnap) indexSnapGuids("before", r.beforeSnap);
    if (r.hasAfterSnap)  indexSnapGuids("after", r.afterSnap);

    auto appendResolvedParent = [&ss, &guidPaths](uint64_t lo, uint64_t hi) {
        if (lo == 0u && hi == 0u) return;
        const auto it = guidPaths.find({lo, hi});
        if (it != guidPaths.end()) {
            ss << " resolvedParent=[" << it->second << "]";
        }
    };

    ss << "\n[Event Counts by Kind & Caller]\n";
    if (r.events.empty()) {
        ss << "none\n";
    } else {
        std::map<std::pair<uint32_t, uint8_t>, uint32_t> counts;
        for (const auto& e : r.events) {
            ++counts[{e.callerRva, static_cast<uint8_t>(e.kind)}];
        }
        for (const auto& kv : counts) {
            char cbuf[160]{};
            const uint32_t caller = kv.first.first;
            const auto kind = static_cast<PaynSprayEventKind>(kv.first.second);
            const char* callerNote = "";
            if (caller == 0x02ED6A01u) {
                callerNote = (kind == PaynSprayEventKind::TreeAddValidate)
                                 ? " [eviction/move caller; nested pairs]"
                                 : " [eviction/move caller]";
            }
            std::snprintf(cbuf, sizeof(cbuf), "  caller=base+0x%08X %-28s count=%u%s\n",
                          caller,
                          eventKindName(kind),
                          kv.second,
                          callerNote);
            ss << cbuf;
        }
    }

    if (r.hasBeforeSnap && r.hasAfterSnap) {
        struct VehLoc {
            uint64_t    guidLo   = 0u;
            uint64_t    guidHi   = 0u;
            uint32_t    itemHash = 0u;
            uint32_t    slotHash = 0u;
            uint32_t    instId   = 0u;
            uint32_t    stateId  = 0u;
            std::string location{};
        };
        auto collectVehicles = [](const VehicleInfoSnapshot& snap) {
            std::map<GuidKey, VehLoc> out;
            auto walk = [&](const char* treeTag, const std::vector<InventorySnapshotNode>& nodes) {
                for (std::size_t i = 0u; i < nodes.size(); ++i) {
                    const auto& n = nodes[i];
                    if (n.guidLo == 0u && n.guidHi == 0u) continue;
                    const bool isVehNode =
                        n.hasVehMeta ||
                        (n.slotHash == kSlotIdVehicle0 || n.slotHash == kSlotIdVehicle1 ||
                         n.slotHash == kSlotIdVehicle2 || n.slotHash == kSlotIdVehicle3 ||
                         n.slotHash == kSlotIdVehicle4 || n.slotHash == kSlotIdVehicle5);
                    if (!isVehNode) continue;
                    VehLoc loc{};
                    loc.guidLo   = n.guidLo;
                    loc.guidHi   = n.guidHi;
                    loc.itemHash = n.itemHash;
                    loc.slotHash = n.slotHash;
                    loc.instId   = n.hasVehMeta ? n.vehMetaWords[3u] : 0u;
                    loc.stateId  = n.hasVehMeta ? n.vehMetaWords[6u] : 0u;
                    loc.location = std::string(treeTag) + ":" + buildNodeInventoryPath(nodes, i);
                    out[{n.guidLo, n.guidHi}] = std::move(loc);
                }
            };
            walk("personal", snap.vehicleStorageNodes);
            walk("property", snap.propertyGarageNodes);
            return out;
        };
        const auto beforeVehs = collectVehicles(r.beforeSnap);
        const auto afterVehs  = collectVehicles(r.afterSnap);

        std::map<uint32_t, GuidKey> afterByInst;
        for (const auto& kv : afterVehs) {
            if (kv.second.instId != 0u) afterByInst.emplace(kv.second.instId, kv.first);
        }

        ss << "\n[Observed Vehicle Moves (Before -> After)]\n";
        bool anyChange = false;
        std::map<GuidKey, bool> matchedAfter;
        for (const auto& kv : beforeVehs) {
            const auto& b = kv.second;
            const auto ait = afterVehs.find(kv.first);
            if (ait != afterVehs.end()) {
                matchedAfter[ait->first] = true;
                if (ait->second.location != b.location) {
                    anyChange = true;
                    char mb[160]{};
                    std::snprintf(mb, sizeof(mb), "  MOVED (same GUID 0x%016llX:%016llX item=0x%08X instId=0x%08X): ",
                                  static_cast<unsigned long long>(b.guidLo),
                                  static_cast<unsigned long long>(b.guidHi),
                                  b.itemHash, b.instId);
                    ss << mb << b.location << " -> " << ait->second.location << "\n";
                }
            } else if (b.instId != 0u && afterByInst.find(b.instId) != afterByInst.end()) {
                const GuidKey newKey = afterByInst[b.instId];
                const auto& a = afterVehs.at(newKey);
                matchedAfter[newKey] = true;
                anyChange = true;
                char mb[192]{};
                std::snprintf(mb, sizeof(mb),
                              "  MOVED (same instId=0x%08X, GUID 0x%016llX:%016llX -> 0x%016llX:%016llX item=0x%08X): ",
                              b.instId,
                              static_cast<unsigned long long>(b.guidLo),
                              static_cast<unsigned long long>(b.guidHi),
                              static_cast<unsigned long long>(a.guidLo),
                              static_cast<unsigned long long>(a.guidHi),
                              a.itemHash);
                ss << mb << b.location << " -> " << a.location << "\n";
            } else {
                anyChange = true;
                char rb[160]{};
                std::snprintf(rb, sizeof(rb), "  REMOVED (GUID 0x%016llX:%016llX item=0x%08X instId=0x%08X): ",
                              static_cast<unsigned long long>(b.guidLo),
                              static_cast<unsigned long long>(b.guidHi),
                              b.itemHash, b.instId);
                ss << rb << b.location << "\n";
            }
        }
        for (const auto& kv : afterVehs) {
            if (matchedAfter.find(kv.first) != matchedAfter.end()) continue;
            const auto& a = kv.second;
            anyChange = true;
            char ab[160]{};
            std::snprintf(ab, sizeof(ab), "  ADDED (GUID 0x%016llX:%016llX item=0x%08X instId=0x%08X stateId=0x%08X): ",
                          static_cast<unsigned long long>(a.guidLo),
                          static_cast<unsigned long long>(a.guidHi),
                          a.itemHash, a.instId, a.stateId);
            ss << ab << a.location << "\n";
        }
        if (!anyChange) {
            ss << "none (vehicle locations unchanged between Before and After)\n";
        }
    }

    ss << "\n[Engine Call Trace (Read-Only, Zero Mutation)]\n";
    if (r.events.empty()) {
        ss << "no observed CInventory / KeysObj calls during capture window\n";
    } else {
        for (std::size_t i = 0u; i < r.events.size(); ++i) {
            const auto& e = r.events[i];
            const uint64_t relMs = (e.timestampMs >= r.startedAtMs) ? (e.timestampMs - r.startedAtMs) : 0u;
            char hdr[128]{};
            std::snprintf(hdr, sizeof(hdr), "  [%04zu] +%llums %-28s caller=base+0x%08X ",
                          i,
                          static_cast<unsigned long long>(relMs),
                          eventKindName(e.kind),
                          e.callerRva);
            ss << hdr;

            char buf[256]{};
            switch (e.kind) {
            case PaynSprayEventKind::InvAddOpInit:
                appendLabeledHash(ss, "item", e.itemHash);
                ss << " ";
                appendLabeledHash(ss, "slot", e.slotHash);
                ss << " ";
                appendLabeledHash(ss, "reason", e.reason);
                std::snprintf(buf, sizeof(buf), " qty=%llu parentGuid=0x%016llX:%016llX",
                              static_cast<unsigned long long>(e.quantity),
                              static_cast<unsigned long long>(e.guidLo),
                              static_cast<unsigned long long>(e.guidHi));
                ss << buf;
                appendResolvedParent(e.guidLo, e.guidHi);
                break;

            case PaynSprayEventKind::InvTxSubmit:
                std::snprintf(buf, sizeof(buf), "inv=0x%llX outTx=0x%08X",
                              static_cast<unsigned long long>(e.objPtr),
                              e.txIdOrFilter);
                ss << buf;
                break;

            case PaynSprayEventKind::InvRemoveWrapper:
                appendLabeledHash(ss, "item", e.itemHash);
                ss << " ";
                appendLabeledHash(ss, "slot", e.slotHash);
                ss << " ";
                appendLabeledHash(ss, "reason", e.reason);
                std::snprintf(buf, sizeof(buf), " node=0x%llX outTx=0x%08X",
                              static_cast<unsigned long long>(e.objPtr),
                              e.txIdOrFilter);
                ss << buf;
                break;

            case PaynSprayEventKind::InvRemoveWorker:
                appendLabeledHash(ss, "item", e.itemHash);
                ss << " ";
                appendLabeledHash(ss, "slot", e.slotHash);
                ss << " ";
                appendLabeledHash(ss, "reason", e.reason);
                std::snprintf(buf, sizeof(buf), " filter=0x%08X node=0x%llX outTx=0x%08X",
                              e.entityId,
                              static_cast<unsigned long long>(e.objPtr),
                              e.txIdOrFilter);
                ss << buf;
                break;

            case PaynSprayEventKind::KeysSetEntitled:
                std::snprintf(buf, sizeof(buf),
                              "keysObj=0x%llX entityId=0x%08X flags10=0x%08X->0x%08X (b22:%u->%u b23:%u->%u)",
                              static_cast<unsigned long long>(e.objPtr),
                              e.entityId,
                              e.flagsBefore,
                              e.flagsAfter,
                              (e.flagsBefore & kKeysFlagEntitledB22) ? 1u : 0u,
                              (e.flagsAfter & kKeysFlagEntitledB22) ? 1u : 0u,
                              (e.flagsBefore & kKeysFlagBit23) ? 1u : 0u,
                              (e.flagsAfter & kKeysFlagBit23) ? 1u : 0u);
                ss << buf;
                break;

            case PaynSprayEventKind::VehModelFromItem:
                appendLabeledHash(ss, "itemKey", e.itemHash);
                std::snprintf(buf, sizeof(buf), " -> model=0x%016llX",
                              static_cast<unsigned long long>(e.quantity));
                ss << buf;
                if (const char* mlbl = labelKnownVehicleModel64(e.quantity)) {
                    ss << "(" << mlbl << ")";
                }
                break;

            case PaynSprayEventKind::VehModelSlotItems: {
                appendLabeledHash(ss, "key", e.itemHash);
                ss << " ";
                appendLabeledHash(ss, "slot", e.slotHash);
                std::snprintf(buf, sizeof(buf), " ok=%u count=%llu items=[",
                              e.txIdOrFilter ? 1u : 0u,
                              static_cast<unsigned long long>(e.quantity));
                ss << buf;
                const uint32_t packed[4] = {
                    static_cast<uint32_t>(e.guidLo & 0xFFFFFFFFull),
                    static_cast<uint32_t>((e.guidLo >> 32u) & 0xFFFFFFFFull),
                    static_cast<uint32_t>(e.guidHi & 0xFFFFFFFFull),
                    static_cast<uint32_t>((e.guidHi >> 32u) & 0xFFFFFFFFull),
                };
                const std::size_t shown = (e.quantity < 4u) ? static_cast<std::size_t>(e.quantity) : 4u;
                for (std::size_t k = 0u; k < shown; ++k) {
                    if (k > 0u) ss << ", ";
                    char ibuf[24]{};
                    std::snprintf(ibuf, sizeof(ibuf), "0x%08X", packed[k]);
                    ss << ibuf;
                    if (const char* lbl = labelKnownVehicleHash(packed[k])) {
                        ss << "(" << lbl << ")";
                    }
                }
                if (e.quantity > 4u) ss << ", ...";
                ss << "]";
                break;
            }

            case PaynSprayEventKind::ItemFitsSlot:
                appendLabeledHash(ss, "item", e.itemHash);
                ss << " ";
                appendLabeledHash(ss, "slot", e.slotHash);
                std::snprintf(buf, sizeof(buf), " fits=%u optDef=0x%llX",
                              e.txIdOrFilter ? 1u : 0u,
                              static_cast<unsigned long long>(e.objPtr));
                ss << buf;
                break;

            case PaynSprayEventKind::VehInvKeyReader:
                std::snprintf(buf, sizeof(buf), "vehHandle=0x%016llX:%016llX -> ",
                              static_cast<unsigned long long>(e.guidLo),
                              static_cast<unsigned long long>(e.guidHi));
                ss << buf;
                appendLabeledHash(ss, "invKey2E0", e.itemHash);
                break;

            case PaynSprayEventKind::KeysDeferredJob:
                std::snprintf(buf, sizeof(buf), "job=0x%llX obj=0x%llX entityId=0x%08X flags10=0x%08X ret=%u",
                              static_cast<unsigned long long>(e.guidLo),
                              static_cast<unsigned long long>(e.objPtr),
                              e.entityId,
                              e.flagsBefore,
                              e.txIdOrFilter ? 1u : 0u);
                ss << buf;
                break;

            case PaynSprayEventKind::TreeAddEntry:
                appendLabeledHash(ss, "item", e.itemHash);
                ss << " ";
                appendLabeledHash(ss, "slot", e.slotHash);
                ss << " ";
                appendLabeledHash(ss, "reason", e.reason);
                std::snprintf(buf, sizeof(buf),
                              " qty=%llu parentGuid=0x%016llX:%016llX defOrArg3=0x%llX txErr=0x%08X->0x%08X",
                              static_cast<unsigned long long>(e.quantity),
                              static_cast<unsigned long long>(e.guidLo),
                              static_cast<unsigned long long>(e.guidHi),
                              static_cast<unsigned long long>(e.objPtr),
                              e.flagsBefore,
                              e.flagsAfter);
                ss << buf;
                appendResolvedParent(e.guidLo, e.guidHi);
                break;

            case PaynSprayEventKind::TreeAddRecurse:
                appendLabeledHash(ss, "item", e.itemHash);
                ss << " ";
                appendLabeledHash(ss, "slotOrFlags", e.slotHash);
                ss << " ";
                appendLabeledHash(ss, "reason", e.reason);
                std::snprintf(buf, sizeof(buf),
                              " qty=%llu children=%u arg3=0x%08X parentGuid=0x%016llX:%016llX optDef=0x%llX txErr=0x%08X->0x%08X",
                              static_cast<unsigned long long>(e.quantity),
                              e.entityId,
                              e.txIdOrFilter,
                              static_cast<unsigned long long>(e.guidLo),
                              static_cast<unsigned long long>(e.guidHi),
                              static_cast<unsigned long long>(e.objPtr),
                              e.flagsBefore,
                              e.flagsAfter);
                ss << buf;
                appendResolvedParent(e.guidLo, e.guidHi);
                break;

            case PaynSprayEventKind::TreeAddValidate:
                appendLabeledHash(ss, "item", e.itemHash);
                ss << " ";
                appendLabeledHash(ss, "slot", e.slotHash);
                std::snprintf(buf, sizeof(buf),
                              " ok=%u optDef=0x%llX parentGuid=0x%016llX:%016llX txErr=0x%08X",
                              e.txIdOrFilter ? 1u : 0u,
                              static_cast<unsigned long long>(e.objPtr),
                              static_cast<unsigned long long>(e.guidLo),
                              static_cast<unsigned long long>(e.guidHi),
                              e.flagsBefore);
                ss << buf;
                appendResolvedParent(e.guidLo, e.guidHi);
                break;
            }
            ss << "\n";
        }
    }

    if (r.defSample.valid) {
        ss << "\n[Resolved Vehicle Def Sample (Read-Only SEH, 96B)]\n";
        appendLabeledHash(ss, "item", r.defSample.itemKey);
        ss << " ";
        appendLabeledHash(ss, "slot", r.defSample.slotHash);
        char dbuf[128]{};
        std::snprintf(dbuf, sizeof(dbuf), " optDef=0x%llX bodyPtr=0x%llX\n",
                      static_cast<unsigned long long>(r.defSample.defPtr),
                      static_cast<unsigned long long>(r.defSample.bodyPtr));
        ss << dbuf;
        auto dumpHex96 = [&ss](const char* label, const std::array<uint8_t, kPaynSprayDefSampleBytes>& bytes) {
            ss << label << ":\n";
            for (std::size_t off = 0u; off < bytes.size(); off += 16u) {
                char line[160]{};
                int n = std::snprintf(line, sizeof(line), "  +0x%02zX:", off);
                for (std::size_t j = 0u; j < 16u && (off + j) < bytes.size(); ++j) {
                    n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n),
                                       " %02X", static_cast<unsigned>(bytes[off + j]));
                }
                n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), "  |");
                for (std::size_t j = 0u; j + 4u <= 16u && (off + j + 4u) <= bytes.size(); j += 4u) {
                    const uint32_t dw = static_cast<uint32_t>(bytes[off + j]) |
                                        (static_cast<uint32_t>(bytes[off + j + 1u]) << 8u) |
                                        (static_cast<uint32_t>(bytes[off + j + 2u]) << 16u) |
                                        (static_cast<uint32_t>(bytes[off + j + 3u]) << 24u);
                    n += std::snprintf(line + n, sizeof(line) - static_cast<std::size_t>(n), " 0x%08X", dw);
                }
                ss << line << "\n";
            }
        };
        dumpHex96("optDef[+0x00..+0x5F]", r.defSample.defBytes);
        if (r.defSample.bodyValid) {
            dumpHex96("body(*optDef)[+0x00..+0x5F]", r.defSample.bodyBytes);
        }
    }

    if (r.hasBeforeSnap) {
        ss << "\n================ BEFORE SNAPSHOT ================\n";
        ss << formatVehicleInfoReport(r.beforeSnap);
    }
    if (r.hasAfterSnap) {
        ss << "\n================ AFTER SNAPSHOT ================\n";
        ss << formatVehicleInfoReport(r.afterSnap);
    }
    return ss.str();
}

bool writePaynSprayReportFile(const std::filesystem::path& pluginDir,
                              const PaynSprayCaptureReport& report,
                              std::string& filenameOut) {
    filenameOut.clear();
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char fname[64]{};
    std::snprintf(fname, sizeof(fname),
                  "KuroPaynSprayTrace_%04u%02u%02u_%02u%02u%02u.txt",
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
    const std::string body = formatPaynSprayReport(report);
    f.write(body.data(), static_cast<std::streamsize>(body.size()));
    return static_cast<bool>(f);
}

}  // namespace kuro
