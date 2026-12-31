#include "unlocks.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace kuro {
namespace {

using LookupPtrFn          = uint8_t*(__fastcall*)(void* mgr, uint32_t id);
using ReadFlagsFn          = uint8_t(__fastcall*)(void* mgr, uint32_t id, uint8_t mask);
using EnsureEntryFn        = void*(__fastcall*)(void* mgr, uint32_t id);
using SetFlagsFn           = void(__fastcall*)(void* mgr, uint32_t id, uint8_t* state, uint8_t value);
using MarkPersistFn        = void(__fastcall*)(void* mgr, uint32_t id);
using LocalPlayerInvFn     = void*(__fastcall*)();
using ItemDefLookupFn      = const void*(__fastcall*)(uint32_t hash);
using BalanceGetterFn      = int64_t(__fastcall*)(void* inv);
using InvTxBeginFn         = void*(__fastcall*)(void* inv, uint32_t reason, uint8_t flagByte, uint32_t sourceCtx);
using InvAddItemOpInitFn   = void*(__fastcall*)(void* op,
                                                uint32_t itemHash,
                                                int64_t quantity,
                                                const void* parentGuid16,
                                                uint32_t slotHash,
                                                uint8_t flagA,
                                                uint32_t reason,
                                                const void* invalidGuid16,
                                                uint64_t zero8,
                                                uint8_t flagB);
using InvAddItemOpAppendFn = uint8_t(__fastcall*)(void* tx, const void* op, uint8_t flagByte);
using InvAddItemOpDtorFn   = void(__fastcall*)(void* op);
using InvTxSubmitFn        = void(__fastcall*)(void* inv, uint32_t* outTxId, void** inOutTx);

struct Guid16 {
    uint64_t lo = 0u;
    uint64_t hi = 0u;

    bool valid() const noexcept { return lo != 0u || hi != 0u; }
};

struct RawInventoryItem {
    void* const* childList       = nullptr;
    uint16_t     childCount      = 0u;
    int64_t      quantity        = 0;
    uint64_t     guidLo          = 0u;
    uint64_t     guidHi          = 0u;
    uint32_t     itemHash        = 0u;
    uint32_t     slotHash        = 0u;
    uint8_t      committedByte44 = 0u;
};

bool readLocalInventoryAndRootGuarded(uintptr_t getLocalInvVa, void*& invOut, void*& rootItemOut) noexcept {
    invOut      = nullptr;
    rootItemOut = nullptr;
    if (getLocalInvVa == 0u) return false;
    __try {
        const auto getInv = reinterpret_cast<LocalPlayerInvFn>(getLocalInvVa);
        void* inv = getInv();
        if (!inv) return false;
        void* tree = *reinterpret_cast<void* const volatile*>(reinterpret_cast<const uint8_t*>(inv) + 0x10u);
        if (!tree) return false;
        void* root = *reinterpret_cast<void* const volatile*>(reinterpret_cast<const uint8_t*>(tree) + 0x70u);
        if (!root) return false;
        invOut      = inv;
        rootItemOut = root;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        invOut      = nullptr;
        rootItemOut = nullptr;
        return false;
    }
}

bool readLocalInventoryRootGuarded(uintptr_t getLocalInvVa, void*& rootItemOut) noexcept {
    void* inv = nullptr;
    return readLocalInventoryAndRootGuarded(getLocalInvVa, inv, rootItemOut);
}

bool readInventoryItemGuarded(const void* itemPtr, RawInventoryItem& out) noexcept {
    out = {};
    if (!itemPtr) return false;
    __try {
        const auto* base = reinterpret_cast<const uint8_t*>(itemPtr);
        out.childList    = *reinterpret_cast<void* const* const volatile*>(base + 0x08u);
        out.childCount   = *reinterpret_cast<const volatile uint16_t*>(base + 0x10u);
        out.quantity     = *reinterpret_cast<const volatile int64_t*>(base + 0x18u);
        out.guidLo       = *reinterpret_cast<const volatile uint64_t*>(base + 0x20u);
        out.guidHi       = *reinterpret_cast<const volatile uint64_t*>(base + 0x28u);
        const void* info = *reinterpret_cast<void* const volatile*>(base + 0x38u);
        if (info) {
            out.itemHash = *reinterpret_cast<const volatile uint32_t*>(reinterpret_cast<const uint8_t*>(info) + 0x08u);
        }
        out.slotHash        = *reinterpret_cast<const volatile uint32_t*>(base + 0x40u);
        out.committedByte44 = *reinterpret_cast<const volatile uint8_t*>(base + 0x44u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = {};
        return false;
    }
}

bool readInventoryVehicleMetaGuarded(const void* itemPtr,
                                     uintptr_t expectedItemVtbl,
                                     uintptr_t expectedDataVtbl,
                                     std::array<uint32_t, 13u>& wordsOut) noexcept {
    wordsOut.fill(0u);
    if (!itemPtr || expectedItemVtbl == 0u || expectedDataVtbl == 0u) return false;
    __try {
        const auto* base = reinterpret_cast<const uint8_t*>(itemPtr);
        const uintptr_t itemVtbl = *reinterpret_cast<const volatile uintptr_t*>(base + 0x00u);
        if (itemVtbl != expectedItemVtbl) return false;
        const uintptr_t dataVtbl = *reinterpret_cast<const volatile uintptr_t*>(base + 0x48u);
        if (dataVtbl != expectedDataVtbl) return false;
        for (std::size_t i = 0u; i < wordsOut.size(); ++i) {
            wordsOut[i] = *reinterpret_cast<const volatile uint32_t*>(base + 0x48u + 0x08u + i * sizeof(uint32_t));
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        wordsOut.fill(0u);
        return false;
    }
}

bool writeInventoryVehicleMetaGuarded(void* itemPtr,
                                      uintptr_t expectedItemVtbl,
                                      uintptr_t expectedDataVtbl,
                                      const std::array<uint32_t, 13u>& words,
                                      std::array<uint32_t, 13u>& readbackOut) noexcept {
    readbackOut.fill(0u);
    if (!itemPtr || expectedItemVtbl == 0u || expectedDataVtbl == 0u) return false;
    __try {
        auto* base = reinterpret_cast<uint8_t*>(itemPtr);
        const uintptr_t itemVtbl = *reinterpret_cast<const volatile uintptr_t*>(base + 0x00u);
        if (itemVtbl != expectedItemVtbl) return false;
        const uintptr_t dataVtbl = *reinterpret_cast<const volatile uintptr_t*>(base + 0x48u);
        if (dataVtbl != expectedDataVtbl) return false;
        // Write the 12 verified 32-bit fields (+0x08..+0x34) and single flag byte (+0x38, setter 0x05810180).
        for (std::size_t i = 0u; i < 12u; ++i) {
            *reinterpret_cast<volatile uint32_t*>(base + 0x48u + 0x08u + i * sizeof(uint32_t)) = words[i];
        }
        *reinterpret_cast<volatile uint8_t*>(base + 0x48u + 0x38u) = static_cast<uint8_t>(words[12u] & 0xFFu);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        readbackOut.fill(0u);
        return false;
    }
    if (!readInventoryVehicleMetaGuarded(itemPtr, expectedItemVtbl, expectedDataVtbl, readbackOut)) {
        return false;
    }
    for (std::size_t i = 0u; i < 12u; ++i) {
        if (readbackOut[i] != words[i]) return false;
    }
    return (readbackOut[12u] & 0xFFu) == (words[12u] & 0xFFu);
}

bool readChildPtrGuarded(void* const* childList, uint16_t idx, void*& childOut) noexcept {
    childOut = nullptr;
    if (!childList) return false;
    __try {
        childOut = childList[idx];
        return childOut != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        childOut = nullptr;
        return false;
    }
}

struct MgrHeader {
    void*    mgr            = nullptr;
    uint32_t bucketCapacity = 0u;
    uint32_t entryCount     = 0u;
    uint8_t* buckets        = nullptr;
    uint8_t  state          = 0u;
};

bool readMgrHeaderGuarded(uintptr_t mgrGlobalVa, MgrHeader& out) noexcept {
    out = {};
    if (mgrGlobalVa == 0u) return false;
    __try {
        void* mgr = *reinterpret_cast<void* const volatile*>(mgrGlobalVa);
        if (!mgr) return false;
        const auto* base   = reinterpret_cast<const uint8_t*>(mgr);
        out.mgr            = mgr;
        out.bucketCapacity = *reinterpret_cast<const volatile uint32_t*>(base + 0x00u);
        out.entryCount     = *reinterpret_cast<const volatile uint32_t*>(base + 0x04u);
        out.buckets        = *reinterpret_cast<uint8_t* const volatile*>(base + 0x08u);
        out.state          = *reinterpret_cast<const volatile uint8_t*>(base + 0x48u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = {};
        return false;
    }
}

bool readFlagGuarded(ReadFlagsFn fn, void* mgr, uint32_t id, uint8_t mask, bool& resultOut) noexcept {
    resultOut = false;
    if (!fn || !mgr || id == 0u) return false;
    __try {
        resultOut = (fn(mgr, id, mask) != 0u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        resultOut = false;
        return false;
    }
}

bool readSlotIdGuarded(const uint8_t* buckets, uint32_t slotIdx, uint32_t& idOut) noexcept {
    idOut = 0u;
    if (!buckets) return false;
    __try {
        idOut = *reinterpret_cast<const volatile uint32_t*>(buckets + static_cast<size_t>(slotIdx) * 16u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        idOut = 0u;
        return false;
    }
}

bool lookupStateByteGuarded(LookupPtrFn fn, void* mgr, uint32_t id, uint8_t& flagsOut) noexcept {
    flagsOut = 0u;
    if (!fn || !mgr || id == 0u) return false;
    __try {
        uint8_t* st = fn(mgr, id);
        if (!st) return false;
        flagsOut = *reinterpret_cast<const volatile uint8_t*>(st);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        flagsOut = 0u;
        return false;
    }
}

bool applySingleUnlockGuarded(void* mgr,
                              uint32_t id,
                              uint8_t maskToSet,
                              bool markPersist,
                              LookupPtrFn lookupFn,
                              EnsureEntryFn ensureFn,
                              SetFlagsFn setFn,
                              MarkPersistFn persistFn,
                              ReadFlagsFn readFn,
                              bool& wasAlreadyUnlockedOut,
                              bool& verifiedNowOut) noexcept {
    wasAlreadyUnlockedOut = false;
    verifiedNowOut        = false;
    if (!mgr || id == 0u || !lookupFn || !ensureFn || !setFn || !persistFn || !readFn) return false;
    __try {
        uint8_t* st = lookupFn(mgr, id);
        if (!st) {
            (void)ensureFn(mgr, id);
            st = lookupFn(mgr, id);
            if (!st) return false;
        }
        const uint8_t prev = *reinterpret_cast<const volatile uint8_t*>(st);
        wasAlreadyUnlockedOut = (prev & kUnlockFlagUnlocked) != 0u;
        // 1.0.2.1 setters write the target byte absolutely (story progression emits 0x0E for 0x84 entries).
        // Preserve already-unlocked entries untouched to keep repeated presses idempotent.
        if (!wasAlreadyUnlockedOut && maskToSet != prev) {
            setFn(mgr, id, st, maskToSet);
        }
        if (markPersist) {
            persistFn(mgr, id);
        }
        verifiedNowOut = (readFn(mgr, id, kUnlockFlagUnlocked) != 0u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        wasAlreadyUnlockedOut = false;
        verifiedNowOut        = false;
        return false;
    }
}

}  // namespace

std::string formatUnlockSnapshot(const std::vector<UnlockSnapshotEntry>& entries,
                                 uint32_t bucketCapacity,
                                 uint32_t entryCount,
                                 uint8_t mgrStateByte) {
    std::vector<UnlockSnapshotEntry> sorted = entries;
    std::sort(sorted.begin(), sorted.end(), [](const UnlockSnapshotEntry& a, const UnlockSnapshotEntry& b) {
        return a.id < b.id;
    });

    uint32_t unlocked = 0u;
    uint32_t persist  = 0u;
    for (const auto& e : sorted) {
        if ((e.flags & kUnlockFlagUnlocked) != 0u) ++unlocked;
        if ((e.flags & kUnlockFlagPersist) != 0u) ++persist;
    }

    std::ostringstream ss;
    char hdr[256];
    std::snprintf(hdr, sizeof(hdr),
                  "# Kuro MDRenu Unlock Manager Snapshot (g_unlock_mgr RVA 0x%08X)\n"
                  "# bucket_capacity=%u entry_count=%u dumped=%zu unlocked=%u persist_armed=%u mgr_state=0x%02X\n"
                  "# format: id_hex flags_hex [U=unlocked V=visible P=persist N=new L=lootable]\n",
                  mm::kRvaUnlockMgrPtr,
                  bucketCapacity,
                  entryCount,
                  sorted.size(),
                  unlocked,
                  persist,
                  static_cast<unsigned>(mgrStateByte));
    ss << hdr;

    for (const auto& e : sorted) {
        char line[96];
        std::snprintf(line, sizeof(line), "0x%08X 0x%02X %c%c%c%c%c\n",
                      e.id,
                      static_cast<unsigned>(e.flags),
                      (e.flags & kUnlockFlagUnlocked) ? 'U' : '-',
                      (e.flags & kUnlockFlagVisible)  ? 'V' : '-',
                      (e.flags & kUnlockFlagPersist)  ? 'P' : '-',
                      (e.flags & kUnlockFlagNew)      ? 'N' : '-',
                      (e.flags & kUnlockFlagLootable) ? 'L' : '-');
        ss << line;
    }
    return ss.str();
}

std::string formatInventorySnapshot(const std::vector<InventorySnapshotNode>& nodes) {
    std::ostringstream ss;
    char hdr[192];
    std::snprintf(hdr, sizeof(hdr),
                  "# Kuro MDRenu Local Player Inventory Snapshot (CInventory root walk)\n"
                  "# total_nodes=%zu\n"
                  "# format: [indent]depth slot=0xSLOT item=0xITEM qty=QTY children=N guid=HI:LO\n",
                  nodes.size());
    ss << hdr;
    for (const auto& n : nodes) {
        const uint32_t indent = std::min<uint32_t>(n.depth, 16u);
        for (uint32_t i = 0u; i < indent; ++i) ss << "  ";
        char line[160];
        std::snprintf(line, sizeof(line),
                      "d=%u slot=0x%08X item=0x%08X qty=%lld children=%u guid=%016llX:%016llX\n",
                      n.depth,
                      n.slotHash,
                      n.itemHash,
                      static_cast<long long>(n.quantity),
                      static_cast<unsigned>(n.childCount),
                      static_cast<unsigned long long>(n.guidHi),
                      static_cast<unsigned long long>(n.guidLo));
        ss << line;
    }
    return ss.str();
}

std::string formatUnlockPollReport(std::vector<UnlockPollEntry> entries,
                                   uint32_t overflowCount,
                                   uint64_t durationMs) {
    std::sort(entries.begin(), entries.end(), [](const UnlockPollEntry& a, const UnlockPollEntry& b) {
        if ((a.falseCount > 0u) != (b.falseCount > 0u)) return a.falseCount > b.falseCount;
        if (a.falseCount != b.falseCount) return a.falseCount > b.falseCount;
        if (a.trueCount != b.trueCount) return a.trueCount > b.trueCount;
        return a.id < b.id;
    });

    uint32_t uniqueFalse = 0u;
    for (const auto& e : entries) {
        if (e.falseCount > 0u) ++uniqueFalse;
    }

    std::ostringstream ss;
    char hdr[256];
    std::snprintf(hdr, sizeof(hdr),
                  "# Kuro MDRenu Read-Only UNLOCK_IS_UNLOCKED Poll Capture (RVA 0x%08X)\n"
                  "# duration_ms=%llu unique_ids=%zu unique_returned_false=%u overflow_dropped=%u\n"
                  "# format: id_hex false_polls true_polls mgr_flags\n",
                  mm::kRvaUnlockIsUnlocked,
                  static_cast<unsigned long long>(durationMs),
                  entries.size(),
                  uniqueFalse,
                  overflowCount);
    ss << hdr;
    for (const auto& e : entries) {
        char line[112];
        if (e.hasMgrFlags) {
            std::snprintf(line, sizeof(line), "0x%08X false=%u true=%u mgr=0x%02X\n",
                          e.id, e.falseCount, e.trueCount, static_cast<unsigned>(e.mgrFlags));
        } else {
            std::snprintf(line, sizeof(line), "0x%08X false=%u true=%u mgr=NONE\n",
                          e.id, e.falseCount, e.trueCount);
        }
        ss << line;
    }
    return ss.str();
}

std::vector<UnlockSnapshotEntry> diffNewlyUnlocked(const std::vector<UnlockSnapshotEntry>& before,
                                                   const std::vector<UnlockSnapshotEntry>& after) {
    std::unordered_map<uint32_t, uint8_t> prevFlags;
    prevFlags.reserve(before.size());
    for (const auto& e : before) {
        prevFlags[e.id] = e.flags;
    }

    std::vector<UnlockSnapshotEntry> gained;
    for (const auto& e : after) {
        if ((e.flags & kUnlockFlagUnlocked) == 0u) continue;
        const auto it = prevFlags.find(e.id);
        const bool wasUnlocked = (it != prevFlags.end()) && ((it->second & kUnlockFlagUnlocked) != 0u);
        if (!wasUnlocked) {
            gained.push_back(e);
        }
    }
    std::sort(gained.begin(), gained.end(), [](const UnlockSnapshotEntry& a, const UnlockSnapshotEntry& b) {
        return a.id < b.id;
    });
    return gained;
}

UnlockStatusSummary GameUnlockBackend::queryStatus(const UnlockConfig& cfg) noexcept {
    UnlockStatusSummary out{};
    out.engineReady = target_.unlockMatched;
    out.configured  = static_cast<uint32_t>(cfg.workshopIds.size());
    if (!target_.unlockMatched) return out;

    MgrHeader hdr{};
    if (!readMgrHeaderGuarded(target_.unlockVa(mm::kRvaUnlockMgrPtr), hdr)) return out;
    // Live 1.0.2.1 gameplay reports mgr_state=0x0C (bit 1 clear); table presence is entryCount > 0 && buckets != null.
    if (hdr.entryCount == 0u || hdr.bucketCapacity == 0u || !hdr.buckets) return out;
    out.tableLoaded = true;

    const auto readFn = reinterpret_cast<ReadFlagsFn>(target_.unlockVa(mm::kRvaUnlockReadFlags));
    for (const uint32_t id : cfg.workshopIds) {
        bool unlocked = false;
        if (readFlagGuarded(readFn, hdr.mgr, id, kUnlockFlagUnlocked, unlocked) && unlocked) {
            ++out.unlockedCount;
        }
    }
    return out;
}

UnlockApplyReport GameUnlockBackend::applyUnlocks(const UnlockConfig& cfg) noexcept {
    UnlockApplyReport rep{};
    rep.total = static_cast<uint32_t>(cfg.workshopIds.size());
    if (!target_.unlockMatched) {
        rep.detail = "UnlockMgr anchors not verified on this host";
        return rep;
    }
    if (cfg.workshopIds.empty()) {
        rep.detail = "No workshop IDs configured in [Unlocks] yet — run Dump Unlock Snapshot to capture";
        return rep;
    }

    MgrHeader hdr{};
    if (!readMgrHeaderGuarded(target_.unlockVa(mm::kRvaUnlockMgrPtr), hdr)) {
        rep.detail = "g_unlock_mgr not initialized yet";
        return rep;
    }
    if (hdr.entryCount == 0u || hdr.bucketCapacity == 0u || !hdr.buckets) {
        rep.detail = "Unlock table not loaded yet (wait until world finishes loading)";
        return rep;
    }
    if ((hdr.state & 0x01u) != 0u) {
        rep.detail = "Unlock manager busy (batch update in progress); try again";
        return rep;
    }

    const auto lookupFn  = reinterpret_cast<LookupPtrFn>(target_.unlockVa(mm::kRvaUnlockLookupPtr));
    const auto ensureFn  = reinterpret_cast<EnsureEntryFn>(target_.unlockVa(mm::kRvaUnlockEnsureEntry));
    const auto setFn     = reinterpret_cast<SetFlagsFn>(target_.unlockVa(mm::kRvaUnlockSetFlags));
    const auto persistFn = reinterpret_cast<MarkPersistFn>(target_.unlockVa(mm::kRvaUnlockMarkPersist));
    const auto readFn    = reinterpret_cast<ReadFlagsFn>(target_.unlockVa(mm::kRvaUnlockReadFlags));

    // Story-progression parity target byte: 0x0E (unlocked|visible|mirror) or 0x0A without visible.
    uint8_t targetState = static_cast<uint8_t>(kUnlockFlagUnlocked | kUnlockFlagMirror);
    if (cfg.setVisible) targetState = static_cast<uint8_t>(targetState | kUnlockFlagVisible);

    for (const uint32_t id : cfg.workshopIds) {
        bool already = false;
        bool verified = false;
        if (!applySingleUnlockGuarded(hdr.mgr, id, targetState, cfg.markPersist,
                                      lookupFn, ensureFn, setFn, persistFn, readFn,
                                      already, verified) || !verified) {
            ++rep.failed;
        } else if (already) {
            ++rep.alreadyUnlocked;
        } else {
            ++rep.unlockedNow;
        }
    }

    rep.ok = (rep.failed == 0u);
    char buf[160];
    std::snprintf(buf, sizeof(buf),
                  "Workshops: %u unlocked now, %u already open, %u failed (%u total)",
                  rep.unlockedNow, rep.alreadyUnlocked, rep.failed, rep.total);
    rep.detail = buf;
    return rep;
}

bool GameUnlockBackend::captureSnapshot(std::vector<UnlockSnapshotEntry>& entriesOut,
                                        uint32_t& bucketCapacityOut,
                                        uint32_t& entryCountOut,
                                        uint8_t& mgrStateOut,
                                        std::string& detailOut) noexcept {
    entriesOut.clear();
    bucketCapacityOut = 0u;
    entryCountOut     = 0u;
    mgrStateOut       = 0u;
    if (!target_.unlockMatched) {
        detailOut = "UnlockMgr anchors not verified on this host";
        return false;
    }

    MgrHeader hdr{};
    if (!readMgrHeaderGuarded(target_.unlockVa(mm::kRvaUnlockMgrPtr), hdr)) {
        detailOut = "g_unlock_mgr not initialized yet";
        return false;
    }
    bucketCapacityOut = hdr.bucketCapacity;
    entryCountOut     = hdr.entryCount;
    mgrStateOut       = hdr.state;

    if (hdr.entryCount == 0u || hdr.bucketCapacity == 0u || !hdr.buckets) {
        detailOut = "Unlock table is empty / not loaded yet";
        return false;
    }
    if (hdr.bucketCapacity > 65536u) {
        detailOut = "Unlock bucket capacity exceeded safe walk cap (65536)";
        return false;
    }

    const auto lookupFn = reinterpret_cast<LookupPtrFn>(target_.unlockVa(mm::kRvaUnlockLookupPtr));
    entriesOut.reserve(std::min<uint32_t>(hdr.entryCount, 8192u));
    for (uint32_t i = 0u; i < hdr.bucketCapacity; ++i) {
        uint32_t id = 0u;
        if (!readSlotIdGuarded(hdr.buckets, i, id) || id == 0u) continue;
        uint8_t flags = 0u;
        if (lookupStateByteGuarded(lookupFn, hdr.mgr, id, flags)) {
            entriesOut.push_back({id, flags});
        }
    }
    detailOut = "Captured " + std::to_string(entriesOut.size()) + " unlock entries";
    return true;
}

bool GameUnlockBackend::captureInventorySnapshot(std::vector<InventorySnapshotNode>& nodesOut,
                                                 std::string& detailOut) noexcept {
    bool truncated = false;
    return captureInventorySnapshotEx(nodesOut, truncated, detailOut);
}

bool GameUnlockBackend::captureInventorySnapshotEx(std::vector<InventorySnapshotNode>& nodesOut,
                                                   bool& truncatedOut,
                                                   std::string& detailOut) noexcept {
    nodesOut.clear();
    truncatedOut = false;
    if (!target_.unlockMatched) {
        detailOut = "Inventory anchors not verified on this host";
        return false;
    }

    void* rootItem = nullptr;
    if (!readLocalInventoryRootGuarded(target_.unlockVa(mm::kRvaLocalPlayerInventory), rootItem) || !rootItem) {
        detailOut = "Local player inventory not loaded yet";
        return false;
    }

    try {
        struct StackFrame {
            const void* ptr;
            uint32_t    depth;
            int32_t     parentIndex;
            uint16_t    childIndex;
        };
        std::vector<StackFrame> stack;
        stack.reserve(256u);
        stack.push_back({rootItem, 0u, -1, 0u});

        std::unordered_set<uintptr_t> visited;
        visited.reserve(1024u);

        constexpr std::size_t kMaxNodes = 16384u;
        constexpr uint32_t    kMaxDepth = 16u;
        bool anyChildCapped = false;
        bool anyDepthCapped = false;

        while (!stack.empty() && nodesOut.size() < kMaxNodes) {
            const StackFrame cur = stack.back();
            stack.pop_back();
            const uintptr_t addr = reinterpret_cast<uintptr_t>(cur.ptr);
            if (addr == 0u || !visited.insert(addr).second) continue;

            RawInventoryItem raw{};
            if (!readInventoryItemGuarded(cur.ptr, raw)) continue;

            const int32_t myIndex = static_cast<int32_t>(nodesOut.size());
            InventorySnapshotNode node{};
            node.depth           = cur.depth;
            node.slotHash        = raw.slotHash;
            node.itemHash        = raw.itemHash;
            node.quantity        = raw.quantity;
            node.guidLo          = raw.guidLo;
            node.guidHi          = raw.guidHi;
            node.childCount      = raw.childCount;
            node.nodePtr         = addr;
            node.parentIndex     = cur.parentIndex;
            node.childIndex      = cur.childIndex;
            node.committedByte44 = raw.committedByte44;
            if (target_.imageBase != 0u) {
                const uintptr_t itemVtbl = target_.imageBase + kRvaInvVehicleItemVtable;
                const uintptr_t dataVtbl = target_.imageBase + kRvaInvVehicleDataVtable;
                node.hasVehMeta = readInventoryVehicleMetaGuarded(cur.ptr, itemVtbl, dataVtbl, node.vehMetaWords);
            }
            nodesOut.push_back(node);

            if (raw.childList && raw.childCount > 0u) {
                if (cur.depth >= kMaxDepth) {
                    anyDepthCapped = true;
                } else {
                    if (raw.childCount > 1024u) {
                        anyChildCapped = true;
                    }
                    const uint16_t count = std::min<uint16_t>(raw.childCount, 1024u);
                    // Push in reverse order so DFS output preserves natural child index order.
                    for (int i = static_cast<int>(count) - 1; i >= 0; --i) {
                        void* child = nullptr;
                        if (readChildPtrGuarded(raw.childList, static_cast<uint16_t>(i), child) && child) {
                            stack.push_back({child, cur.depth + 1u, myIndex, static_cast<uint16_t>(i)});
                        }
                    }
                }
            }
        }
        truncatedOut = (!stack.empty() || anyChildCapped || anyDepthCapped);
        detailOut = "Captured " + std::to_string(nodesOut.size()) + " inventory nodes" +
                    (truncatedOut ? " [TRUNCATED]" : "");
        return true;
    } catch (...) {
        truncatedOut = false;
        detailOut = "Inventory snapshot allocation failed";
        return false;
    }
}

namespace {

bool readBalancesGuarded(uintptr_t getInvVa,
                         uintptr_t bankVa,
                         uintptr_t totalVa,
                         bool& hasInvOut,
                         int64_t& bankOut,
                         int64_t& totalOut) noexcept {
    hasInvOut = false;
    bankOut   = 0;
    totalOut  = 0;
    if (getInvVa == 0u || bankVa == 0u || totalVa == 0u) return false;
    __try {
        void* inv = reinterpret_cast<LocalPlayerInvFn>(getInvVa)();
        if (!inv) return true;
        hasInvOut = true;
        bankOut   = reinterpret_cast<BalanceGetterFn>(bankVa)(inv);
        totalOut  = reinterpret_cast<BalanceGetterFn>(totalVa)(inv);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        hasInvOut = false;
        return false;
    }
}

bool readDefArrayGuarded(ItemDefLookupFn lookupFn,
                         uint32_t hash,
                         uint32_t* outBuf,
                         uint32_t maxCount,
                         uint32_t& countOut,
                         bool& foundOut) noexcept {
    countOut = 0u;
    foundOut = false;
    if (!lookupFn || !outBuf || maxCount == 0u) return false;
    __try {
        const void* def = lookupFn(hash);
        if (!def) return true;
        foundOut = true;
        const auto* base = reinterpret_cast<const uint8_t*>(def);
        const uint16_t len = *reinterpret_cast<const volatile uint16_t*>(base + 0x10u);
        const uint32_t* arr = *reinterpret_cast<const uint32_t* const volatile*>(base + 0x08u);
        if (!arr || len == 0u) return true;
        const uint32_t n = std::min<uint32_t>(len, maxCount);
        for (uint32_t i = 0u; i < n; ++i) {
            outBuf[i] = arr[i];
        }
        countOut = n;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        countOut = 0u;
        foundOut = false;
        return false;
    }
}

struct PathTransitionPair {
    uint32_t slotKey  = 0u;
    uint32_t nextSlot = 0u;
};

bool readDefPairsGuarded(ItemDefLookupFn lookupFn,
                         uint32_t hash,
                         PathTransitionPair* outBuf,
                         uint32_t maxPairs,
                         uint32_t& pairCountOut,
                         bool& foundOut) noexcept {
    pairCountOut = 0u;
    foundOut     = false;
    if (!lookupFn || !outBuf || maxPairs == 0u) return false;
    __try {
        const void* def = lookupFn(hash);
        if (!def) return true;
        foundOut = true;
        const auto* base = reinterpret_cast<const uint8_t*>(def);
        const uint16_t len = *reinterpret_cast<const volatile uint16_t*>(base + 0x10u);
        const uint32_t* arr = *reinterpret_cast<const uint32_t* const volatile*>(base + 0x08u);
        if (!arr || len == 0u) return true;
        const uint32_t n = std::min<uint32_t>(len, maxPairs);
        for (uint32_t i = 0u; i < n; ++i) {
            outBuf[i].slotKey  = arr[i * 2u + 0u];
            outBuf[i].nextSlot = arr[i * 2u + 1u];
        }
        pairCountOut = n;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        pairCountOut = 0u;
        foundOut     = false;
        return false;
    }
}

struct RawDispatcherEntry {
    uint32_t        unlockId      = 0u;
    uint32_t        observerCount = 0u;
    const uint32_t* observers     = nullptr;
    uint8_t         cachedState   = 0u;
};

bool readDispatcherHeaderGuarded(uintptr_t ptrVa,
                                 uintptr_t countVa,
                                 const uint8_t*& entriesOut,
                                 uint16_t& countOut) noexcept {
    entriesOut = nullptr;
    countOut   = 0u;
    if (ptrVa == 0u || countVa == 0u) return false;
    __try {
        entriesOut = *reinterpret_cast<const uint8_t* const volatile*>(ptrVa);
        countOut   = *reinterpret_cast<const volatile uint16_t*>(countVa);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        entriesOut = nullptr;
        countOut   = 0u;
        return false;
    }
}

bool readDispatcherEntryGuarded(const uint8_t* entries, uint16_t idx, RawDispatcherEntry& out) noexcept {
    out = {};
    if (!entries) return false;
    __try {
        const uint8_t* e = entries + static_cast<size_t>(idx) * 0x40u;
        out.unlockId      = *reinterpret_cast<const volatile uint32_t*>(e + 0x00u);
        out.observerCount = *reinterpret_cast<const volatile uint32_t*>(e + 0x0Cu);
        out.observers     = *reinterpret_cast<const uint32_t* const volatile*>(e + 0x10u);
        out.cachedState   = *reinterpret_cast<const volatile uint8_t*>(e + 0x3Cu);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = {};
        return false;
    }
}

bool readDwordGuarded(const uint32_t* arr, uint32_t idx, uint32_t& valOut) noexcept {
    valOut = 0u;
    if (!arr) return false;
    __try {
        valOut = arr[idx];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        valOut = 0u;
        return false;
    }
}

bool readU32AtVaGuarded(uintptr_t va, uint32_t& valOut) noexcept {
    valOut = 0u;
    if (va == 0u) return false;
    __try {
        valOut = *reinterpret_cast<const volatile uint32_t*>(va);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        valOut = 0u;
        return false;
    }
}

bool readGuid16AtVaGuarded(uintptr_t va, Guid16& out) noexcept {
    out = {};
    if (va == 0u) return false;
    __try {
        out.lo = *reinterpret_cast<const volatile uint64_t*>(va);
        out.hi = *reinterpret_cast<const volatile uint64_t*>(va + 8u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = {};
        return false;
    }
}

bool readBankBalanceSingleGuarded(uintptr_t bankVa, void* inv, int64_t& bankOut) noexcept {
    bankOut = 0;
    if (bankVa == 0u || !inv) return false;
    __try {
        bankOut = reinterpret_cast<BalanceGetterFn>(bankVa)(inv);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        bankOut = 0;
        return false;
    }
}

struct BankTreeInspection {
    bool                                         checkingFound = false;
    Guid16                                       checkingGuid{};
    std::array<bool, kBankCheckingTierCount>     boxFound{};
    std::array<Guid16, kBankCheckingTierCount>   boxGuid{};
    std::array<bool, kBankCheckingTierCount>     boxHasCash{};
    uint32_t                                     totalCashNodes = 0u;

    uint32_t tierCountFound() const noexcept {
        uint32_t n = 0u;
        for (bool b : boxFound) {
            if (b) ++n;
        }
        return n;
    }

    bool allBoxesFound() const noexcept {
        return tierCountFound() == kBankCheckingTierCount;
    }

    bool allCashPresent() const noexcept {
        for (bool c : boxHasCash) {
            if (!c) return false;
        }
        return true;
    }
};

bool hasCurrencyCashChild(const RawInventoryItem& parent) noexcept {
    if (!parent.childList || parent.childCount == 0u) return false;
    const uint16_t lim = std::min<uint16_t>(parent.childCount, 256u);
    for (uint16_t i = 0u; i < lim; ++i) {
        void* child = nullptr;
        RawInventoryItem c{};
        if (readChildPtrGuarded(parent.childList, i, child) && readInventoryItemGuarded(child, c)) {
            if (c.itemHash == kItemCurrencyCash) return true;
        }
    }
    return false;
}

BankTreeInspection inspectBankChecking(const void* rootItem) noexcept {
    BankTreeInspection info{};
    RawInventoryItem root{};
    if (!readInventoryItemGuarded(rootItem, root) || !root.childList || root.childCount == 0u) return info;

    const uint16_t rootLim = std::min<uint16_t>(root.childCount, 1024u);
    for (uint16_t i = 0u; i < rootLim; ++i) {
        void* child = nullptr;
        RawInventoryItem bankNode{};
        if (!readChildPtrGuarded(root.childList, i, child) || !readInventoryItemGuarded(child, bankNode)) continue;
        if (bankNode.slotHash != kSlotIdBanks || bankNode.itemHash != kItemBankChecking) continue;

        info.checkingFound = true;
        info.checkingGuid  = {bankNode.guidLo, bankNode.guidHi};

        if (bankNode.childList && bankNode.childCount > 0u) {
            const uint16_t acctLim = std::min<uint16_t>(bankNode.childCount, 128u);
            for (uint16_t j = 0u; j < acctLim; ++j) {
                void* acctPtr = nullptr;
                RawInventoryItem acct{};
                if (!readChildPtrGuarded(bankNode.childList, j, acctPtr) || !readInventoryItemGuarded(acctPtr, acct)) continue;
                const bool hasCash = hasCurrencyCashChild(acct);
                if (hasCash) ++info.totalCashNodes;
                for (std::size_t t = 0u; t < kBankCheckingTierCount; ++t) {
                    if (acct.itemHash == kBankCheckingTiers[t].boxItemHash) {
                        info.boxFound[t]   = true;
                        info.boxGuid[t]    = {acct.guidLo, acct.guidHi};
                        info.boxHasCash[t] = hasCash;
                        break;
                    }
                }
            }
        }
        break;
    }
    return info;
}

bool callTxBeginGuarded(InvTxBeginFn txBegin,
                        void* inv,
                        uint32_t reason,
                        void*& txOut) noexcept {
    txOut = nullptr;
    if (!txBegin || !inv) return false;
    __try {
        txOut = txBegin(inv, reason, 0u, 0u);
        return txOut != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        txOut = nullptr;
        return false;
    }
}

bool callOpInitGuarded(InvAddItemOpInitFn opInit,
                       void* opBuf,
                       uint32_t itemHash,
                       int64_t quantity,
                       const Guid16* parentGuid,
                       uint32_t slotHash,
                       uint32_t reason,
                       const Guid16* invalidGuid) noexcept {
    if (!opInit || !opBuf || !parentGuid || !invalidGuid) return false;
    __try {
        (void)opInit(opBuf, itemHash, quantity, parentGuid, slotHash, 0u, reason, invalidGuid, 0ull, 1u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool callOpAppendGuarded(InvAddItemOpAppendFn opAppend,
                         void* tx,
                         const void* opBuf,
                         bool& appendedOut) noexcept {
    appendedOut = false;
    if (!opAppend || !tx || !opBuf) return false;
    __try {
        appendedOut = (opAppend(tx, opBuf, 0u) != 0u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        appendedOut = false;
        return false;
    }
}

void callOpDtorGuarded(InvAddItemOpDtorFn opDtor, void* opBuf) noexcept {
    if (!opDtor || !opBuf) return;
    __try {
        opDtor(opBuf);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool callTxSubmitGuarded(InvTxSubmitFn txSubmit,
                         void* inv,
                         uint32_t& txIdOut,
                         void*& txInOut) noexcept {
    if (!txSubmit || !inv || !txInOut) return false;
    __try {
        txSubmit(inv, &txIdOut, &txInOut);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void releaseTxDirectGuarded(void*& tx) noexcept {
    if (!tx) return;
    __try {
        // Matches 0x00DAABE4..0x00DAAC00 failure cleanup: vtbl+0x48(tx), vtbl+0x18(tx, 1), tx = nullptr.
        using CleanupFn = void(__fastcall*)(void*);
        using FreeFn    = void(__fastcall*)(void*, uint32_t);
        void* const* vtbl = *reinterpret_cast<void* const* const volatile*>(tx);
        if (vtbl) {
            if (vtbl[0x48u / sizeof(void*)]) {
                reinterpret_cast<CleanupFn>(vtbl[0x48u / sizeof(void*)])(tx);
            }
            if (vtbl[0x18u / sizeof(void*)]) {
                reinterpret_cast<FreeFn>(vtbl[0x18u / sizeof(void*)])(tx, 1u);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    tx = nullptr;
}

bool submitDirectInventoryAddGuarded(const mm::TargetImageMatch& target,
                                     void* inv,
                                     uint32_t itemHash,
                                     int64_t quantity,
                                     const Guid16& parentGuid,
                                     uint32_t slotHash,
                                     uint32_t& txIdOut) noexcept {
    txIdOut = 0xFFFFFFFFu;
    if (!target.unlockMatched || !inv || itemHash == 0u || slotHash == 0u || quantity <= 0 || !parentGuid.valid()) {
        return false;
    }
    uint32_t invalidSentinel = 0xFFFFFFFFu;
    (void)readU32AtVaGuarded(target.unlockVa(mm::kRvaInvalidTxSentinel), invalidSentinel);
    txIdOut = invalidSentinel;

    Guid16 invalidGuid{};
    (void)readGuid16AtVaGuarded(target.unlockVa(mm::kRvaInvalidGuid16), invalidGuid);

    const auto txBegin  = reinterpret_cast<InvTxBeginFn>(target.unlockVa(mm::kRvaInvTxBegin));
    const auto opInit   = reinterpret_cast<InvAddItemOpInitFn>(target.unlockVa(mm::kRvaInvAddItemOpInit));
    const auto opAppend = reinterpret_cast<InvAddItemOpAppendFn>(target.unlockVa(mm::kRvaInvAddItemOpAppend));
    const auto opDtor   = reinterpret_cast<InvAddItemOpDtorFn>(target.unlockVa(mm::kRvaInvAddItemOpDtor));
    const auto txSubmit = reinterpret_cast<InvTxSubmitFn>(target.unlockVa(mm::kRvaInvTxSubmit));
    if (!txBegin || !opInit || !opAppend || !opDtor || !txSubmit) return false;

    void* tx = nullptr;
    if (!callTxBeginGuarded(txBegin, inv, kInvReasonAddItem, tx) || !tx) {
        return false;
    }

    alignas(16) uint8_t opBuf[0x200]{};
    const bool opReady = callOpInitGuarded(opInit, opBuf, itemHash, quantity, &parentGuid, slotHash, kInvReasonAddItem, &invalidGuid);
    bool appended = false;
    if (opReady) {
        (void)callOpAppendGuarded(opAppend, tx, opBuf, appended);
        // Always destroy local opBuf after opInit succeeds, even if opAppend faults or returns false.
        callOpDtorGuarded(opDtor, opBuf);
    }

    if (!opReady || !appended) {
        // Release the allocated tx safely on every post-txBegin failure path.
        uint32_t discardId = invalidSentinel;
        if (!callTxSubmitGuarded(txSubmit, inv, discardId, tx) || tx != nullptr) {
            releaseTxDirectGuarded(tx);
        }
        txIdOut = invalidSentinel;
        return false;
    }

    uint32_t submittedId = invalidSentinel;
    const bool submittedOk = callTxSubmitGuarded(txSubmit, inv, submittedId, tx);
    if (!submittedOk) {
        releaseTxDirectGuarded(tx);
        txIdOut = invalidSentinel;
        return false;
    }
    txIdOut = submittedId;
    return submittedId != invalidSentinel;
}

}  // namespace

BankSeedPlan planBankSeedActions(const std::array<bool, kBankCheckingTierCount>& boxFound,
                                 const std::array<bool, kBankCheckingTierCount>& boxHasCash,
                                 const BankSeedTracker& tracker) noexcept {
    BankSeedPlan p{};
    for (std::size_t i = 0u; i < kBankCheckingTierCount; ++i) {
        p.submitBox[i]  = !boxFound[i] && !tracker.boxSubmitted[i];
        p.submitCash[i] = boxFound[i] && !boxHasCash[i] && !tracker.cashSubmitted[i];
    }
    return p;
}

bool GameUnlockBackend::lookupUnlockFlags(uint32_t id, uint8_t& flagsOut) noexcept {
    flagsOut = 0u;
    if (!target_.unlockMatched || id == 0u) return false;
    MgrHeader hdr{};
    if (!readMgrHeaderGuarded(target_.unlockVa(mm::kRvaUnlockMgrPtr), hdr)) return false;
    if (hdr.entryCount == 0u || !hdr.buckets) return false;
    const auto lookupFn = reinterpret_cast<LookupPtrFn>(target_.unlockVa(mm::kRvaUnlockLookupPtr));
    return lookupStateByteGuarded(lookupFn, hdr.mgr, id, flagsOut);
}

BankAccountStatus GameUnlockBackend::queryBankStatus() noexcept {
    BankAccountStatus st{};
    st.engineReady = target_.unlockMatched;
    if (!target_.unlockMatched) return st;

    void* inv      = nullptr;
    void* rootItem = nullptr;
    if (!readLocalInventoryAndRootGuarded(target_.unlockVa(mm::kRvaLocalPlayerInventory), inv, rootItem) || !inv || !rootItem) {
        return st;
    }
    st.inventoryLoaded = true;
    (void)readBankBalanceSingleGuarded(target_.unlockVa(mm::kRvaBankBalance), inv, st.bankBalance);

    const BankTreeInspection tree = inspectBankChecking(rootItem);
    st.checkingFound    = tree.checkingFound;
    st.accountsPresent  = tree.tierCountFound();
    st.cashNodesPresent = tree.totalCashNodes;

    MgrHeader hdr{};
    if (readMgrHeaderGuarded(target_.unlockVa(mm::kRvaUnlockMgrPtr), hdr) && hdr.entryCount > 0u && hdr.buckets) {
        const auto readFn = reinterpret_cast<ReadFlagsFn>(target_.unlockVa(mm::kRvaUnlockReadFlags));
        bool aUnlocked = false;
        bool bUnlocked = false;
        (void)readFlagGuarded(readFn, hdr.mgr, kItemBankAccountA, kUnlockFlagUnlocked, aUnlocked);
        (void)readFlagGuarded(readFn, hdr.mgr, kItemBankAccountB, kUnlockFlagUnlocked, bUnlocked);
        st.unlockFlagsReady = aUnlocked && bUnlocked;
    }
    return st;
}

BankUnlockReport GameUnlockBackend::unlockBankAccountStep(bool markPersist,
                                                          BankSeedTracker& tracker) noexcept {
    BankUnlockReport rep{};
    if (!target_.unlockMatched) {
        rep.detail = "Bank unlock anchors not verified on this host";
        return rep;
    }

    MgrHeader hdr{};
    if (!readMgrHeaderGuarded(target_.unlockVa(mm::kRvaUnlockMgrPtr), hdr) ||
        hdr.entryCount == 0u || hdr.bucketCapacity == 0u || !hdr.buckets) {
        rep.detail = "Unlock table not loaded yet (wait until world finishes loading)";
        return rep;
    }
    if ((hdr.state & 0x01u) != 0u) {
        rep.detail = "Unlock manager busy; try again";
        return rep;
    }

    void* inv      = nullptr;
    void* rootItem = nullptr;
    if (!readLocalInventoryAndRootGuarded(target_.unlockVa(mm::kRvaLocalPlayerInventory), inv, rootItem) || !inv || !rootItem) {
        rep.detail = "Local player inventory not loaded yet";
        return rep;
    }

    BankTreeInspection before = inspectBankChecking(rootItem);
    if (!before.checkingFound || !before.checkingGuid.valid()) {
        rep.detail = "BANK_CHECKING container not found in local player inventory";
        return rep;
    }

    const auto lookupFn  = reinterpret_cast<LookupPtrFn>(target_.unlockVa(mm::kRvaUnlockLookupPtr));
    const auto ensureFn  = reinterpret_cast<EnsureEntryFn>(target_.unlockVa(mm::kRvaUnlockEnsureEntry));
    const auto setFn     = reinterpret_cast<SetFlagsFn>(target_.unlockVa(mm::kRvaUnlockSetFlags));
    const auto persistFn = reinterpret_cast<MarkPersistFn>(target_.unlockVa(mm::kRvaUnlockMarkPersist));
    const auto readFn    = reinterpret_cast<ReadFlagsFn>(target_.unlockVa(mm::kRvaUnlockReadFlags));

    // Exact 70% save parity byte for the two checking tier unlock IDs (SILVER/GOLD): 0x0B (unlocked | new | mirror).
    constexpr uint8_t kBankAccountUnlockByte =
        static_cast<uint8_t>(kUnlockFlagUnlocked | kUnlockFlagNew | kUnlockFlagMirror);
    for (const auto& tier : kBankCheckingTiers) {
        if (!tier.hasUnlockId) continue;
        bool already  = false;
        bool verified = false;
        if (applySingleUnlockGuarded(hdr.mgr, tier.boxItemHash, kBankAccountUnlockByte, markPersist,
                                     lookupFn, ensureFn, setFn, persistFn, readFn,
                                     already, verified) && verified && !already) {
            ++rep.unlockFlagsApplied;
        }
    }

    // Idempotent fast-path: if checking already has all 4 official BuckMe tiers and live cash nodes, do not add duplicates.
    if (before.allBoxesFound() && before.totalCashNodes > 0u) {
        (void)readBankBalanceSingleGuarded(target_.unlockVa(mm::kRvaBankBalance), inv, rep.bankBalance);
        rep.ok           = true;
        rep.alreadyReady = (rep.unlockFlagsApplied == 0u);
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      rep.alreadyReady ? "Bank account already active (4/4 tiers, balance=$%lld)"
                                       : "Bank unlock flags refreshed (4/4 tiers, balance=$%lld)",
                      static_cast<long long>(rep.bankBalance));
        rep.detail = buf;
        return rep;
    }

    // Mark any already-materialized nodes in tracker so only genuinely missing tiers can be queued.
    for (std::size_t t = 0u; t < kBankCheckingTierCount; ++t) {
        if (before.boxFound[t])   tracker.boxSubmitted[t]  = true;
        if (before.boxHasCash[t]) tracker.cashSubmitted[t] = true;
    }

    // Phase 1: submit missing checking tier boxes in exact game fill order (STANDARD -> SILVER -> GOLD -> BLACK).
    const BankSeedPlan acctPlan = planBankSeedActions(before.boxFound, before.boxHasCash, tracker);
    for (std::size_t t = 0u; t < kBankCheckingTierCount; ++t) {
        if (!acctPlan.submitBox[t]) continue;
        uint32_t txId = 0xFFFFFFFFu;
        if (submitDirectInventoryAddGuarded(target_, inv, kBankCheckingTiers[t].boxItemHash, 1,
                                            before.checkingGuid, kSlotBankAccountChild, txId)) {
            tracker.boxSubmitted[t] = true;
            tracker.boxTxId[t]      = txId;
            ++rep.accountTxSubmitted;
        }
    }

    // Phase 2: re-inspect immediately in case CInventory applied box creation synchronously, then seed CURRENCY_CASH.
    BankTreeInspection mid = inspectBankChecking(rootItem);
    for (std::size_t t = 0u; t < kBankCheckingTierCount; ++t) {
        if (mid.boxFound[t])   tracker.boxSubmitted[t]  = true;
        if (mid.boxHasCash[t]) tracker.cashSubmitted[t] = true;
    }

    const BankSeedPlan cashPlan = planBankSeedActions(mid.boxFound, mid.boxHasCash, tracker);
    for (std::size_t t = 0u; t < kBankCheckingTierCount; ++t) {
        if (!cashPlan.submitCash[t] || !mid.boxGuid[t].valid()) continue;
        uint32_t txId = 0xFFFFFFFFu;
        if (submitDirectInventoryAddGuarded(target_, inv, kItemCurrencyCash, 1,
                                            mid.boxGuid[t], kBankCheckingTiers[t].cashSlotHash, txId)) {
            tracker.cashSubmitted[t] = true;
            tracker.cashTxId[t]      = txId;
            ++rep.cashTxSubmitted;
        }
    }

    BankTreeInspection after = inspectBankChecking(rootItem);
    (void)readBankBalanceSingleGuarded(target_.unlockVa(mm::kRvaBankBalance), inv, rep.bankBalance);

    if (after.allBoxesFound() && after.allCashPresent()) {
        rep.ok              = true;
        rep.pendingFollowUp = false;
        char buf[192];
        std::snprintf(buf, sizeof(buf),
                      "Bank account unlocked (4/4 tiers, flags=%u, boxTx=%u, cashTx=%u, balance=$%lld)",
                      rep.unlockFlagsApplied, rep.accountTxSubmitted, rep.cashTxSubmitted,
                      static_cast<long long>(rep.bankBalance));
        rep.detail = buf;
        return rep;
    }

    if (tracker.anySubmitted() || rep.unlockFlagsApplied > 0u) {
        rep.ok              = true;
        rep.pendingFollowUp = true;
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "Bank seed queued (tiers=%u/4, flags=%u, boxTx=%u, cashTx=%u); awaiting CInventory flush",
                      after.tierCountFound(), rep.unlockFlagsApplied,
                      rep.accountTxSubmitted, rep.cashTxSubmitted);
        rep.detail = buf;
        return rep;
    }

    rep.ok = false;
    char buf[192];
    std::snprintf(buf, sizeof(buf),
                  "Bank transaction rejected by CInventory (tiers=%u/4, cashNodes=%u)",
                  after.tierCountFound(), after.totalCashNodes);
    rep.detail = buf;
    return rep;
}

bool GameUnlockBackend::captureRuntimeDiagnostics(std::string& reportOut,
                                                  std::string& detailOut) noexcept {
    reportOut.clear();
    if (!target_.unlockMatched) {
        detailOut = "Diagnostic anchors not verified on this host";
        return false;
    }

    try {
        std::ostringstream ss;
        ss << "# Kuro MDRenu Runtime Diagnostics (read-only)\n";

        // 1. Live currency balances via verified 1.0.2.1 getters
        bool hasInv = false;
        int64_t bankBal = 0;
        int64_t totalBal = 0;
        const bool balOk = readBalancesGuarded(
            target_.unlockVa(mm::kRvaLocalPlayerInventory),
            target_.unlockVa(mm::kRvaBankBalance),
            target_.unlockVa(mm::kRvaTotalMoney),
            hasInv, bankBal, totalBal);
        ss << "\n[Balances]\n";
        if (!balOk) {
            ss << "status=SEH_FAULT\n";
        } else if (!hasInv) {
            ss << "status=NO_INVENTORY\n";
        } else {
            ss << "bank_balance_0xB7C940=" << bankBal << "\n";
            ss << "total_money_0xB7CAA0=" << totalBal << "\n";
        }

        // 2. Live currency pathset resolution (0x3338D40 -> 0x3338DB0 8-byte {slotKey, nextSlot} pairs)
        ss << "\n[CurrencyPathsets]\n";
        const auto defLookup  = reinterpret_cast<ItemDefLookupFn>(target_.unlockVa(mm::kRvaItemDefLookup));
        const auto stepLookup = reinterpret_cast<ItemDefLookupFn>(target_.unlockVa(mm::kRvaPathsetStepLookup));
        struct NamedPathset { uint32_t hash; const char* name; };
        constexpr NamedPathset kPathsets[] = {
            {0x545AA73Au, "PATHSET_PLAYER_CURRENCY_BANK"},
            {0x3CC9BCDCu, "PATHSET_BANK_SECOND_0x3CC9BCDC"},
            {0x96F2DE61u, "PATHSET_PLAYER_CURRENCY_WALLET"},
            {0xA1768710u, "PATHSET_PLAYER_CURRENCY_STASH"},
            {0x060676CBu, "PATHSET_TOTAL_EXTRA_0x060676CB"},
        };
        char lineBuf[160];
        for (const auto& ps : kPathsets) {
            uint32_t pathIds[32]{};
            uint32_t pathCount = 0u;
            bool found = false;
            const bool ok = readDefArrayGuarded(defLookup, ps.hash, pathIds, 32u, pathCount, found);
            std::snprintf(lineBuf, sizeof(lineBuf), "0x%08X", ps.hash);
            ss << "pathset=" << lineBuf << " (" << ps.name << ") ok=" << (ok ? 1 : 0)
               << " found=" << (found ? 1 : 0) << " paths=" << pathCount << "\n";
            for (uint32_t p = 0u; p < pathCount; ++p) {
                PathTransitionPair pairs[32]{};
                uint32_t pairCount = 0u;
                bool stepFound = false;
                const bool sok = readDefPairsGuarded(stepLookup, pathIds[p], pairs, 32u, pairCount, stepFound);
                std::snprintf(lineBuf, sizeof(lineBuf), "0x%08X", pathIds[p]);
                ss << "  path[" << p << "]=" << lineBuf << " ok=" << (sok ? 1 : 0)
                   << " found=" << (stepFound ? 1 : 0) << " pairs=" << pairCount;
                if (pairCount > 0u) {
                    std::snprintf(lineBuf, sizeof(lineBuf), " leaf=0x%08X", pairs[pairCount - 1u].nextSlot);
                    ss << lineBuf;
                }
                ss << " [";
                for (uint32_t s = 0u; s < pairCount; ++s) {
                    if (s > 0u) ss << ", ";
                    std::snprintf(lineBuf, sizeof(lineBuf), "0x%08X->0x%08X", pairs[s].slotKey, pairs[s].nextSlot);
                    ss << lineBuf;
                }
                ss << "]\n";
            }
        }

        // 3. Unlock-key dispatcher registry (0x07BD5A40 / 0x07BD5A48) cross-read against g_unlock_mgr
        MgrHeader hdr{};
        const bool haveMgr = readMgrHeaderGuarded(target_.unlockVa(mm::kRvaUnlockMgrPtr), hdr) &&
                             hdr.entryCount > 0u && hdr.buckets != nullptr;
        const auto lookupFn = reinterpret_cast<LookupPtrFn>(target_.unlockVa(mm::kRvaUnlockLookupPtr));

        ss << "\n[UnlockDispatcher_0x7BD5A40]\n";
        const uint8_t* dispEntries = nullptr;
        uint16_t dispCount = 0u;
        const bool dispOk = readDispatcherHeaderGuarded(
            target_.unlockVa(mm::kRvaUnlockDispatcherPtr),
            target_.unlockVa(mm::kRvaUnlockDispatcherCount),
            dispEntries, dispCount);
        ss << "ok=" << (dispOk ? 1 : 0) << " count=" << dispCount << "\n";
        uint32_t dispLogged = 0u;
        if (dispOk && dispEntries && dispCount > 0u) {
            const uint16_t lim = std::min<uint16_t>(dispCount, 4096u);
            for (uint16_t i = 0u; i < lim; ++i) {
                RawDispatcherEntry entry{};
                if (!readDispatcherEntryGuarded(dispEntries, i, entry)) continue;
                uint8_t mgrFlags = 0u;
                const bool inMgr = haveMgr && lookupStateByteGuarded(lookupFn, hdr.mgr, entry.unlockId, mgrFlags);
                if (inMgr) {
                    std::snprintf(lineBuf, sizeof(lineBuf),
                                  "disp[%u] id=0x%08X obs=%u state=0x%02X mgr=0x%02X",
                                  i, entry.unlockId, entry.observerCount, entry.cachedState, mgrFlags);
                } else {
                    std::snprintf(lineBuf, sizeof(lineBuf),
                                  "disp[%u] id=0x%08X obs=%u state=0x%02X mgr=NONE",
                                  i, entry.unlockId, entry.observerCount, entry.cachedState);
                }
                ss << lineBuf;
                if (entry.observers && entry.observerCount > 0u) {
                    const uint32_t sampleN = std::min<uint32_t>(entry.observerCount, 4u);
                    ss << " [";
                    for (uint32_t k = 0u; k < sampleN; ++k) {
                        uint32_t obsId = 0u;
                        if (readDwordGuarded(entry.observers, k, obsId)) {
                            if (k > 0u) ss << ",";
                            std::snprintf(lineBuf, sizeof(lineBuf), "0x%08X", obsId);
                            ss << lineBuf;
                        }
                    }
                    ss << "]";
                }
                ss << "\n";
                ++dispLogged;
            }
        }
        ss << "# end diagnostics (dispatcher_entries=" << dispLogged << ")\n";

        reportOut = ss.str();
        detailOut = "Diagnostics captured (" + std::to_string(dispLogged) + " unlock dispatcher entries)";
        return true;
    } catch (...) {
        reportOut.clear();
        detailOut = "Runtime diagnostics allocation failed";
        return false;
    }
}

namespace {

bool findPersonalVehicleSlotNode(void* rootItem,
                                 uintptr_t imageBase,
                                 uint32_t wantedSlotHash,
                                 PersonalVehicleSlotState& stateOut,
                                 void*& wantedSlotItemPtrOut) noexcept {
    wantedSlotItemPtrOut = nullptr;
    if (!rootItem) return false;
    RawInventoryItem root{};
    if (!readInventoryItemGuarded(rootItem, root) || !root.childList || root.childCount == 0u) return false;

    const uintptr_t itemVtbl = (imageBase != 0u) ? (imageBase + kRvaInvVehicleItemVtable) : 0u;
    const uintptr_t dataVtbl = (imageBase != 0u) ? (imageBase + kRvaInvVehicleDataVtable) : 0u;

    const uint16_t rootLim = std::min<uint16_t>(root.childCount, 1024u);
    for (uint16_t i = 0u; i < rootLim; ++i) {
        void* storagePtr = nullptr;
        RawInventoryItem storage{};
        if (!readChildPtrGuarded(root.childList, i, storagePtr) || !readInventoryItemGuarded(storagePtr, storage)) {
            continue;
        }
        if (storage.slotHash != kSlotVehicleStorageRoot) continue;
        if (!storage.childList || storage.childCount == 0u) return false;

        const uint16_t contLim = std::min<uint16_t>(storage.childCount, 64u);
        for (uint16_t j = 0u; j < contLim; ++j) {
            void* contPtr = nullptr;
            RawInventoryItem cont{};
            if (!readChildPtrGuarded(storage.childList, j, contPtr) ||
                !readInventoryItemGuarded(contPtr, cont)) {
                continue;
            }

            const bool isPersonal = (cont.slotHash == kSlotVehicleStoragePersonal ||
                                     cont.itemHash == kItemVehicleStoragePersonal);
            if (isPersonal) {
                stateOut.personalFound  = true;
                stateOut.personalGuidLo = cont.guidLo;
                stateOut.personalGuidHi = cont.guidHi;

                if (cont.childList && cont.childCount > 0u) {
                    const uint16_t vehLim = std::min<uint16_t>(cont.childCount, 64u);
                    for (uint16_t k = 0u; k < vehLim; ++k) {
                        void* vehPtr = nullptr;
                        RawInventoryItem veh{};
                        if (!readChildPtrGuarded(cont.childList, k, vehPtr) ||
                            !readInventoryItemGuarded(vehPtr, veh)) {
                            continue;
                        }
                        if (veh.slotHash == 0u) continue;

                        PersonalVehicleSlotEntry entry{};
                        entry.slotHash        = veh.slotHash;
                        entry.found           = true;
                        entry.itemHash        = veh.itemHash;
                        entry.guidLo          = veh.guidLo;
                        entry.guidHi          = veh.guidHi;
                        entry.committedByte44 = veh.committedByte44;
                        if (itemVtbl != 0u && dataVtbl != 0u) {
                            entry.hasVehMeta = readInventoryVehicleMetaGuarded(vehPtr, itemVtbl, dataVtbl, entry.vehMetaWords);
                        }

                        if (wantedSlotHash != 0u && veh.slotHash == wantedSlotHash) {
                            wantedSlotItemPtrOut = vehPtr;
                        }

                        if (veh.childList && veh.childCount > 0u) {
                            const uint16_t partLim = std::min<uint16_t>(veh.childCount, 256u);
                            for (uint16_t m = 0u; m < partLim; ++m) {
                                void* partPtr = nullptr;
                                RawInventoryItem part{};
                                if (!readChildPtrGuarded(veh.childList, m, partPtr) ||
                                    !readInventoryItemGuarded(partPtr, part)) {
                                    continue;
                                }
                                if (part.slotHash != 0u) {
                                    entry.childSlots.push_back(part.slotHash);
                                }
                                if (part.itemHash != 0u) {
                                    entry.childItems.push_back(part.itemHash);
                                }
                            }
                        }

                        if (veh.slotHash == kSlotIdVehicle1 && entry.vehInstId() != 0u) {
                            stateOut.otherContainerInstIds.push_back(entry.vehInstId());
                        }
                        stateOut.slots.push_back(std::move(entry));
                    }
                }
            } else if (cont.childList && cont.childCount > 0u && itemVtbl != 0u && dataVtbl != 0u) {
                // Scan garage (0xF5D60055/0xD74179C5), exclusive (0x6B5ED08C/0xAB5BBF65), and any other sibling
                // containers read-only so registration never duplicates a car already stored elsewhere.
                const uint16_t vehLim = std::min<uint16_t>(cont.childCount, 64u);
                for (uint16_t k = 0u; k < vehLim; ++k) {
                    void* vehPtr = nullptr;
                    if (!readChildPtrGuarded(cont.childList, k, vehPtr) || !vehPtr) continue;
                    std::array<uint32_t, 13u> meta{};
                    if (readInventoryVehicleMetaGuarded(vehPtr, itemVtbl, dataVtbl, meta) && meta[3u] != 0u) {
                        stateOut.otherContainerInstIds.push_back(meta[3u]);
                    }
                }
            }
        }
        return stateOut.personalFound;
    }
    return false;
}

}  // namespace

bool inspectPersonalVehicleSlot(const mm::TargetImageMatch& target,
                                PersonalVehicleSlotState& out) noexcept {
    out = {};
    if (!target.unlockMatched) return false;
    void* inv      = nullptr;
    void* rootItem = nullptr;
    if (!readLocalInventoryAndRootGuarded(target.unlockVa(mm::kRvaLocalPlayerInventory), inv, rootItem) ||
        !inv || !rootItem) {
        return false;
    }
    out.inventoryLoaded = true;
    void* ignoredPtr    = nullptr;
    try {
        (void)findPersonalVehicleSlotNode(rootItem, target.imageBase, 0u, out, ignoredPtr);
    } catch (...) {
        return false;
    }
    return true;
}

bool submitDirectInventoryAdd(const mm::TargetImageMatch& target,
                              uint32_t itemHash,
                              int64_t quantity,
                              uint64_t parentGuidLo,
                              uint64_t parentGuidHi,
                              uint32_t slotHash,
                              uint32_t& txIdOut) noexcept {
    txIdOut = 0xFFFFFFFFu;
    if (!target.unlockMatched) return false;
    void* inv      = nullptr;
    void* rootItem = nullptr;
    if (!readLocalInventoryAndRootGuarded(target.unlockVa(mm::kRvaLocalPlayerInventory), inv, rootItem) || !inv) {
        return false;
    }
    const Guid16 parentGuid{parentGuidLo, parentGuidHi};
    return submitDirectInventoryAddGuarded(target, inv, itemHash, quantity, parentGuid, slotHash, txIdOut);
}

bool writePersonalVehicleMetaInPlace(const mm::TargetImageMatch& target,
                                     uint32_t slotHash,
                                     uint32_t expectedItemHash,
                                     uint64_t expectedGuidLo,
                                     uint64_t expectedGuidHi,
                                     const std::array<uint32_t, 13u>& metaWords,
                                     std::array<uint32_t, 13u>& readbackWordsOut) noexcept {
    readbackWordsOut.fill(0u);
    if (!target.unlockMatched || target.imageBase == 0u ||
        expectedItemHash == 0u || (expectedGuidLo == 0u && expectedGuidHi == 0u) ||
        !isModifiablePersonalVehicleSlot(slotHash)) {
        return false;
    }

    void* inv      = nullptr;
    void* rootItem = nullptr;
    if (!readLocalInventoryAndRootGuarded(target.unlockVa(mm::kRvaLocalPlayerInventory), inv, rootItem) ||
        !inv || !rootItem) {
        return false;
    }

    PersonalVehicleSlotState state{};
    void* slotItemPtr = nullptr;
    try {
        if (!findPersonalVehicleSlotNode(rootItem, target.imageBase, slotHash, state, slotItemPtr)) {
            return false;
        }
    } catch (...) {
        return false;
    }

    const PersonalVehicleSlotEntry* slotEntry = state.findSlot(slotHash);
    if (!slotEntry || !slotEntry->found || !slotItemPtr ||
        slotEntry->itemHash != expectedItemHash ||
        slotEntry->guidLo != expectedGuidLo ||
        slotEntry->guidHi != expectedGuidHi) {
        return false;
    }

    const uintptr_t itemVtbl = target.imageBase + kRvaInvVehicleItemVtable;
    const uintptr_t dataVtbl = target.imageBase + kRvaInvVehicleDataVtable;
    return writeInventoryVehicleMetaGuarded(slotItemPtr, itemVtbl, dataVtbl, metaWords, readbackWordsOut);
}

}  // namespace kuro
