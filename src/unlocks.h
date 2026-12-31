#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include "target_image.h"

namespace kuro {

inline constexpr uint8_t kUnlockFlagNew      = 0x01u;
inline constexpr uint8_t kUnlockFlagUnlocked = 0x02u;
inline constexpr uint8_t kUnlockFlagVisible  = 0x04u;
inline constexpr uint8_t kUnlockFlagMirror   = 0x08u;
inline constexpr uint8_t kUnlockFlagLootable = 0x10u;
inline constexpr uint8_t kUnlockFlagPersist  = 0x80u;

// Verified 1.0.2.1 bank inventory container/account/slot/item hashes (live UNBNK2 + binary traced).
inline constexpr uint32_t kSlotIdBanks          = 0xC83AE766u;  // SLOTID_BANKS
inline constexpr uint32_t kItemBankChecking     = 0x33D93B8Cu;  // BANK_CHECKING
inline constexpr uint32_t kSlotBankAccountChild = 0x58DD14DAu;  // SLOTID_CURRENCY_CASH_CONTAINER
inline constexpr uint32_t kItemBankBoxStandard  = 0x26457C8Eu;  // STANDARD ($15,000) checking box
inline constexpr uint32_t kSlotBankBoxStandard  = 0x006854CFu;  // Cash leaf slot under 0x26457C8E
inline constexpr uint32_t kItemBankAccountA     = 0x33894998u;  // SILVER ($85,000; unlock 0x33894998 -> 0x0B)
inline constexpr uint32_t kSlotBankAccountACash = 0x81CC2559u;  // Cash leaf slot under 0x33894998
inline constexpr uint32_t kItemBankAccountB     = 0x00FC0216u;  // GOLD ($400,000; unlock 0x00FC0216 -> 0x0B)
inline constexpr uint32_t kSlotBankAccountBCash = 0x9E5F7B71u;  // Cash leaf slot under 0x00FC0216
inline constexpr uint32_t kItemBankBoxBlack     = 0xDB44180Cu;  // BLACK ($1,500,000; $2M combined checking cap)
inline constexpr uint32_t kSlotBankBoxBlack     = 0x33AFF5CFu;  // Cash leaf slot under 0xDB44180C
inline constexpr uint32_t kItemCurrencyCash     = 0x7C407083u;  // CURRENCY_CASH
inline constexpr uint32_t kInvReasonAddItem     = 0xE5191663u;  // Valid CInventory add-item reason hash
inline constexpr uint32_t kInvReasonRemoveItem  = 0x8F86DE4Fu;  // Verified CInventory remove-item reason hash (0x04AA609C)

// Verified 1.0.2.1 personal/garage/exclusive vehicle inventory container & slot hashes (exact JOAAT + live RegTraceV4).
inline constexpr uint32_t kSlotVehicleStorageRoot      = 0x54952067u;  // SLOTID_VEHICLE_STORAGE
inline constexpr uint32_t kItemVehicleStorageRoot      = 0x87C367A9u;  // joaat("vehicle_storage")
inline constexpr uint32_t kSlotVehicleStoragePersonal  = 0x55A21112u;  // container slot under SLOTID_VEHICLE_STORAGE
inline constexpr uint32_t kItemVehicleStoragePersonal  = 0x9D966C16u;  // joaat("vehicle_storage_personal")
inline constexpr uint32_t kSlotVehicleStorageGarage    = 0xF5D60055u;  // statically declared garage container slot
inline constexpr uint32_t kItemVehicleStorageGarage    = 0xD74179C5u;  // statically declared garage container item
inline constexpr uint32_t kSlotVehicleStorageExclusive = 0x6B5ED08Cu;  // exclusive container slot under SLOTID_VEHICLE_STORAGE
inline constexpr uint32_t kItemVehicleStorageExclusive = 0xAB5BBF65u;  // joaat("vehicle_storage_exclusive")
inline constexpr uint32_t kSlotIdVehicle0              = 0x2255FA35u;  // joaat("slotid_vehicle_0")
inline constexpr uint32_t kSlotIdVehicle1              = 0x1142580Eu;  // joaat("slotid_vehicle_1") (Lucia story car - NEVER modify)
inline constexpr uint32_t kSlotIdVehicle2              = 0xA772847Cu;  // joaat("slotid_vehicle_2")
inline constexpr uint32_t kSlotIdVehicle3              = 0xD6AA62EBu;  // joaat("slotid_vehicle_3")
inline constexpr uint32_t kSlotIdVehicle4              = 0xCBE84D67u;  // joaat("slotid_vehicle_4")
inline constexpr uint32_t kSlotIdVehicle5              = 0xB687229Du;  // joaat("slotid_vehicle_5")
inline constexpr uint32_t kSlotIdVehicle6              = 0xA5B88100u;  // joaat("slotid_vehicle_6")
inline constexpr uint32_t kSlotIdVehicle7              = 0xDBFBED86u;  // joaat("slotid_vehicle_7")
inline constexpr uint32_t kSlotIdVehicle8              = 0xC9B648FBu;  // joaat("slotid_vehicle_8")
inline constexpr uint32_t kSlotIdVehicle9              = 0x80CDB72Bu;  // joaat("slotid_vehicle_9")
inline constexpr uint32_t kSlotIdVehicle10             = 0x4B25ABEFu;  // joaat("slotid_vehicle_10")
inline constexpr uint32_t kSlotIdVehicle11             = 0x9A02C9A8u;  // joaat("slotid_vehicle_11")
inline constexpr uint32_t kSlotIdVehicle12             = 0xABB16D05u;  // joaat("slotid_vehicle_12")
inline constexpr uint32_t kSlotIdVehicle13             = 0x080B25D3u;  // joaat("slotid_vehicle_13")
inline constexpr uint32_t kSlotIdVehicle14             = 0x7140F841u;  // joaat("slotid_vehicle_14")
inline constexpr uint32_t kSlotIdVehicle15             = 0x446B1E96u;  // joaat("slotid_vehicle_15")
inline constexpr uint32_t kSlotIdVehicle16             = 0x4DDD317Au;  // joaat("slotid_vehicle_16")
inline constexpr uint32_t kSlotIdVehicle17             = 0xCAF82BAEu;  // joaat("slotid_vehicle_17")
inline constexpr uint32_t kSlotIdVehicle18             = 0x1CA74F0Bu;  // joaat("slotid_vehicle_18")
inline constexpr uint32_t kSlotIdVehicle19             = 0x268462C5u;  // joaat("slotid_vehicle_19")
inline constexpr uint32_t kSlotIdTrunk                 = 0x23C538BEu;  // joaat("slotid_trunk")
inline constexpr uint32_t kItemVehicleTrunkDefault     = 0x53511513u;  // Standard road-car trunk fallback item
inline constexpr uint32_t kSlotPropertyStorageRoot     = 0x7802A00Fu;  // Root slot 8: holds BOTH Jason & Lucia property stores
inline constexpr uint32_t kItemPropertyStorageJason    = 0xBAD2E902u;  // Jason property storage root under slot 0x7802A00F
inline constexpr uint32_t kItemPropertyStorageLucia    = 0xF773FC77u;  // Lucia property storage root under slot 0x7802A00F
inline constexpr uint32_t kSlotPropertyEntry           = 0xE99F1E83u;  // Property entry slot under Jason/Lucia property store
inline constexpr uint32_t kSlotGaragePrimary           = 0x8D67A626u;  // Primary garage slot under property entry
inline constexpr uint32_t kSlotGarageSecondary         = 0xBBAA729Fu;  // Secondary garage slot under property entry
inline constexpr uint32_t kSlotGarageVehicleList       = 0x48C26615u;  // slotid_garage vehicle list container
inline constexpr uint32_t kItemPropertyGarageContainer = 0xB614395Bu;  // Property garage container item
inline constexpr uint32_t kItemTagVehicle              = 0xBCB1B9BBu;  // ItemDB is-vehicle positive tag
inline constexpr uint32_t kItemTagVehicleExclude       = 0xECD89B78u;  // ItemDB is-vehicle exclusion tag
inline constexpr uint32_t kCharHashJason               = 0x072B3FF4u;  // joaat("player_jason")
inline constexpr uint32_t kCharHashLucia               = 0xD058819Fu;  // joaat("player_lucia")
inline constexpr uint32_t kRvaInvVehicleItemVtable     = 0x06396980u;  // CInventoryVehicleItem vtable (1.0.2.1; getItemData -> this+0x48)
inline constexpr uint32_t kRvaInvVehicleDataVtable     = 0x0655D0B0u;  // CInventoryVehicleItemData vtable (1.0.2.1; typeHash 0xDD245B9C)

inline constexpr bool isModifiablePersonalVehicleSlot(uint32_t slotHash) noexcept {
    // Strictly excludes 0, slotid_none, slotid_vehicle_1 (Lucia's story slot), trunk/tracker, and container root slots.
    if (slotHash == 0u ||
        slotHash == 0xA1212100u ||
        slotHash == kSlotIdVehicle1 ||
        slotHash == kSlotIdTrunk ||
        slotHash == 0x8C570222u ||
        slotHash == kSlotVehicleStorageRoot ||
        slotHash == kSlotVehicleStoragePersonal ||
        slotHash == kSlotVehicleStorageGarage ||
        slotHash == kSlotVehicleStorageExclusive) {
        return false;
    }
    return true;
}

inline constexpr const char* personalVehicleSlotName(uint32_t slotHash) noexcept {
    switch (slotHash) {
    case kSlotIdVehicle0:  return "slotid_vehicle_0";
    case kSlotIdVehicle1:  return "slotid_vehicle_1";
    case kSlotIdVehicle2:  return "slotid_vehicle_2";
    case kSlotIdVehicle3:  return "slotid_vehicle_3";
    case kSlotIdVehicle4:  return "slotid_vehicle_4";
    case kSlotIdVehicle5:  return "slotid_vehicle_5";
    case kSlotIdVehicle6:  return "slotid_vehicle_6";
    case kSlotIdVehicle7:  return "slotid_vehicle_7";
    case kSlotIdVehicle8:  return "slotid_vehicle_8";
    case kSlotIdVehicle9:  return "slotid_vehicle_9";
    case kSlotIdVehicle10: return "slotid_vehicle_10";
    case kSlotIdVehicle11: return "slotid_vehicle_11";
    case kSlotIdVehicle12: return "slotid_vehicle_12";
    case kSlotIdVehicle13: return "slotid_vehicle_13";
    case kSlotIdVehicle14: return "slotid_vehicle_14";
    case kSlotIdVehicle15: return "slotid_vehicle_15";
    case kSlotIdVehicle16: return "slotid_vehicle_16";
    case kSlotIdVehicle17: return "slotid_vehicle_17";
    case kSlotIdVehicle18: return "slotid_vehicle_18";
    case kSlotIdVehicle19: return "slotid_vehicle_19";
    default:               return "slot_unknown";
    }
}

struct PersonalVehicleSlotEntry {
    uint32_t                   slotHash = 0u;
    bool                       found    = false;
    uint32_t                   itemHash = 0u;
    uint64_t                   guidLo          = 0u;
    uint64_t                   guidHi          = 0u;
    uint8_t                    committedByte44 = 0u;  // CInventoryItem+0x44 readback
    bool                       hasVehMeta      = false;
    std::array<uint32_t, 13u>  vehMetaWords{};
    std::vector<uint32_t>      childSlots{};
    std::vector<uint32_t>      childItems{};

    bool guidValid() const noexcept { return guidLo != 0u || guidHi != 0u; }
    uint32_t vehOwnerChar() const noexcept { return hasVehMeta ? vehMetaWords[2u] : 0u; }
    uint32_t vehInstId() const noexcept { return hasVehMeta ? vehMetaWords[3u] : 0u; }
    uint32_t vehStateId() const noexcept { return hasVehMeta ? vehMetaWords[6u] : 0u; }
    bool isDeadZeroMeta() const noexcept {
        return found && (!hasVehMeta ||
                         (vehMetaWords[3u] == 0u && vehMetaWords[6u] == 0u &&
                          (vehMetaWords[12u] & 0xFFu) == 0u));
    }
    bool hasChildSlot(uint32_t childSlotHash) const noexcept {
        for (uint32_t s : childSlots) {
            if (s == childSlotHash) return true;
        }
        return false;
    }
    bool hasChildItem(uint32_t childItemHash) const noexcept {
        for (uint32_t h : childItems) {
            if (h == childItemHash) return true;
        }
        return false;
    }
};

struct PersonalVehicleSlotState {
    bool                                 inventoryLoaded = false;
    bool                                 personalFound   = false;
    uint64_t                             personalGuidLo  = 0u;
    uint64_t                             personalGuidHi  = 0u;
    std::vector<PersonalVehicleSlotEntry> slots{};
    // Non-zero vehMeta.f_14 instance IDs found in garage, exclusive, or protected (slotid_vehicle_1) containers.
    std::vector<uint32_t>                otherContainerInstIds{};

    bool personalGuidValid() const noexcept { return personalGuidLo != 0u || personalGuidHi != 0u; }

    const PersonalVehicleSlotEntry* findSlot(uint32_t slotHash) const noexcept {
        for (const auto& s : slots) {
            if (s.slotHash == slotHash) return &s;
        }
        return nullptr;
    }

    PersonalVehicleSlotEntry* findSlot(uint32_t slotHash) noexcept {
        for (auto& s : slots) {
            if (s.slotHash == slotHash) return &s;
        }
        return nullptr;
    }

    const PersonalVehicleSlotEntry* findModifiableByInstId(uint32_t instId) const noexcept {
        if (instId == 0u) return nullptr;
        for (const auto& s : slots) {
            if (s.found && isModifiablePersonalVehicleSlot(s.slotHash) && s.vehInstId() == instId) {
                return &s;
            }
        }
        return nullptr;
    }

    bool hasInstIdInOtherContainers(uint32_t instId) const noexcept {
        if (instId == 0u) return false;
        for (uint32_t id : otherContainerInstIds) {
            if (id == instId) return true;
        }
        return false;
    }
};

// Shared SEH-guarded local player inventory helpers (must be called strictly on the main/script tick thread).
bool inspectPersonalVehicleSlot(const mm::TargetImageMatch& target,
                                PersonalVehicleSlotState& out) noexcept;

bool submitDirectInventoryAdd(const mm::TargetImageMatch& target,
                              uint32_t itemHash,
                              int64_t quantity,
                              uint64_t parentGuidLo,
                              uint64_t parentGuidHi,
                              uint32_t slotHash,
                              uint32_t& txIdOut) noexcept;

// Writes the verified inline CInventoryVehicleItemData (+0x48, vtable 0x0655D0B0) fields on a materialized
// modifiable personal vehicle node (dwords +0x08..+0x34 + single byte +0x38) and verifies exact readback.
bool writePersonalVehicleMetaInPlace(const mm::TargetImageMatch& target,
                                     uint32_t slotHash,
                                     uint32_t expectedItemHash,
                                     uint64_t expectedGuidLo,
                                     uint64_t expectedGuidHi,
                                     const std::array<uint32_t, 13u>& metaWords,
                                     std::array<uint32_t, 13u>& readbackWordsOut) noexcept;

struct BankCheckingTierDef {
    uint32_t boxItemHash  = 0u;
    uint32_t cashSlotHash = 0u;
    bool     hasUnlockId  = false;
};

inline constexpr std::size_t kBankCheckingTierCount = 4u;
// Exact 1.0.2.1 BuckMe checking box fill/spend order (STANDARD -> SILVER -> GOLD -> BLACK).
inline constexpr std::array<BankCheckingTierDef, kBankCheckingTierCount> kBankCheckingTiers = {{
    {kItemBankBoxStandard, kSlotBankBoxStandard,  false},
    {kItemBankAccountA,    kSlotBankAccountACash, true},
    {kItemBankAccountB,    kSlotBankAccountBCash, true},
    {kItemBankBoxBlack,    kSlotBankBoxBlack,     false},
}};

struct UnlockConfig {
    std::vector<uint32_t> workshopIds{};
    bool setVisible  = true;   // OR 0x04 alongside 0x02 when unlocking
    bool markPersist = true;   // OR 0x80 and call mark_persist so saves retain unlocks

    bool operator==(const UnlockConfig&) const = default;
};

struct UnlockSnapshotEntry {
    uint32_t id    = 0u;
    uint8_t  flags = 0u;
    bool operator==(const UnlockSnapshotEntry&) const = default;
};

struct InventorySnapshotNode {
    uint32_t depth      = 0u;
    uint32_t slotHash   = 0u;
    uint32_t itemHash   = 0u;
    int64_t  quantity   = 0;
    uint64_t guidLo     = 0u;
    uint64_t guidHi     = 0u;
    uint16_t childCount = 0u;
    // Optional inline CInventoryVehicleItemData (node+0x48, typeHash 0xDD245B9C -> script type_97D4E296CBEDE33A).
    // Words cover data+0x08..data+0x38 (13 u32s):
    //   [1]=f_C (slotHash), [3]=f_14 (vehInstanceId / decor 0x45EEBD7D),
    //   [6]=f_20 (storedStateId), [10]=f_30 (variant / decor 0x8966D371),
    //   [11]=f_34 (script f_38), [12]=f_38 (low byte -> script f_34).
    bool                       hasVehMeta = false;
    std::array<uint32_t, 13u>  vehMetaWords{};
    uintptr_t nodePtr         = 0u;   // Live CInventoryItem* address (0 in offline tests)
    int32_t   parentIndex     = -1;   // Parent index in the snapshot vector (-1 for root / unlinked)
    uint16_t  childIndex      = 0u;   // Sibling index under parent's child array
    uint8_t   committedByte44 = 0u;   // CInventoryItem+0x44 1-byte committed flag (0x011131D4 / 0x03EA80BB)
    bool operator==(const InventorySnapshotNode&) const = default;
};

struct UnlockApplyReport {
    bool        ok              = false;
    uint32_t    total           = 0u;
    uint32_t    unlockedNow     = 0u;
    uint32_t    alreadyUnlocked = 0u;
    uint32_t    failed          = 0u;
    std::string detail{};
};

struct UnlockStatusSummary {
    bool     engineReady   = false;
    bool     tableLoaded   = false;
    uint32_t configured    = 0u;
    uint32_t unlockedCount = 0u;
};

struct BankAccountStatus {
    bool     engineReady      = false;
    bool     inventoryLoaded  = false;
    bool     checkingFound    = false;
    uint32_t accountsPresent  = 0u;  // 0..4 official BuckMe checking tier boxes present
    uint32_t cashNodesPresent = 0u;  // checking tier boxes holding CURRENCY_CASH
    bool     unlockFlagsReady = false;
    int64_t  bankBalance      = 0;

    bool ready() const noexcept {
        return checkingFound && accountsPresent == kBankCheckingTierCount &&
               cashNodesPresent > 0u && unlockFlagsReady;
    }
};

struct BankSeedTracker {
    std::array<bool, kBankCheckingTierCount>     boxSubmitted{};
    std::array<bool, kBankCheckingTierCount>     cashSubmitted{};
    std::array<uint32_t, kBankCheckingTierCount> boxTxId{0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    std::array<uint32_t, kBankCheckingTierCount> cashTxId{0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};

    void reset() noexcept { *this = {}; }
    bool anySubmitted() const noexcept {
        for (std::size_t i = 0u; i < kBankCheckingTierCount; ++i) {
            if (boxSubmitted[i] || cashSubmitted[i]) return true;
        }
        return false;
    }
};

struct BankSeedPlan {
    std::array<bool, kBankCheckingTierCount> submitBox{};
    std::array<bool, kBankCheckingTierCount> submitCash{};
};

// Pure per-tier retry planner (unit-testable offline): retries ONLY missing items whose own tx has not yet been accepted.
BankSeedPlan planBankSeedActions(const std::array<bool, kBankCheckingTierCount>& boxFound,
                                 const std::array<bool, kBankCheckingTierCount>& boxHasCash,
                                 const BankSeedTracker& tracker) noexcept;

struct BankUnlockReport {
    bool        ok                 = false;
    bool        alreadyReady       = false;
    bool        pendingFollowUp    = false;
    uint32_t    unlockFlagsApplied = 0u;
    uint32_t    accountTxSubmitted = 0u;
    uint32_t    cashTxSubmitted    = 0u;
    int64_t     bankBalance        = 0;
    std::string detail{};
};

struct UnlockPollEntry {
    uint32_t id          = 0u;
    uint32_t falseCount  = 0u;
    uint32_t trueCount   = 0u;
    uint8_t  mgrFlags    = 0u;
    bool     hasMgrFlags = false;
    bool operator==(const UnlockPollEntry&) const = default;
};

// Fixed-capacity, lock-free open-addressed table for read-only UNLOCK_IS_UNLOCKED observation.
// Safe to call record() from any game thread with zero heap allocations and zero locks.
template <std::size_t Capacity = 1024u>
class UnlockPollTable {
    static_assert((Capacity & (Capacity - 1u)) == 0u && Capacity >= 16u, "Capacity must be a power of 2 >= 16");

public:
    void clear() noexcept {
        for (auto& s : slots_) {
            s.id.store(0u, std::memory_order_relaxed);
            s.falseCount.store(0u, std::memory_order_relaxed);
            s.trueCount.store(0u, std::memory_order_relaxed);
        }
        overflow_.store(0u, std::memory_order_release);
    }

    void record(uint32_t id, bool result) noexcept {
        if (id == 0u) return;
        const std::size_t mask = Capacity - 1u;
        std::size_t idx = (static_cast<std::size_t>(id) * 2654435761u) & mask;
        for (std::size_t probe = 0u; probe < Capacity; ++probe) {
            Slot& s = slots_[(idx + probe) & mask];
            uint32_t cur = s.id.load(std::memory_order_acquire);
            if (cur == id) {
                if (result) s.trueCount.fetch_add(1u, std::memory_order_relaxed);
                else        s.falseCount.fetch_add(1u, std::memory_order_relaxed);
                return;
            }
            if (cur == 0u) {
                if (s.id.compare_exchange_strong(cur, id, std::memory_order_acq_rel, std::memory_order_acquire)) {
                    if (result) s.trueCount.fetch_add(1u, std::memory_order_relaxed);
                    else        s.falseCount.fetch_add(1u, std::memory_order_relaxed);
                    return;
                }
                if (cur == id) {
                    if (result) s.trueCount.fetch_add(1u, std::memory_order_relaxed);
                    else        s.falseCount.fetch_add(1u, std::memory_order_relaxed);
                    return;
                }
            }
        }
        overflow_.fetch_add(1u, std::memory_order_relaxed);
    }

    std::vector<UnlockPollEntry> snapshot(uint32_t& overflowOut) const {
        overflowOut = overflow_.load(std::memory_order_acquire);
        std::vector<UnlockPollEntry> out;
        out.reserve(128u);
        for (const auto& s : slots_) {
            const uint32_t id = s.id.load(std::memory_order_acquire);
            if (id == 0u) continue;
            UnlockPollEntry e{};
            e.id         = id;
            e.falseCount = s.falseCount.load(std::memory_order_relaxed);
            e.trueCount  = s.trueCount.load(std::memory_order_relaxed);
            out.push_back(e);
        }
        return out;
    }

private:
    struct Slot {
        std::atomic<uint32_t> id{0u};
        std::atomic<uint32_t> falseCount{0u};
        std::atomic<uint32_t> trueCount{0u};
    };
    std::array<Slot, Capacity> slots_{};
    std::atomic<uint32_t>      overflow_{0u};
};

// Pure helpers (unit-testable offline).
std::string formatUnlockSnapshot(const std::vector<UnlockSnapshotEntry>& entries,
                                 uint32_t bucketCapacity,
                                 uint32_t entryCount,
                                 uint8_t mgrStateByte);

std::string formatInventorySnapshot(const std::vector<InventorySnapshotNode>& nodes);

std::string formatUnlockPollReport(std::vector<UnlockPollEntry> entries,
                                   uint32_t overflowCount,
                                   uint64_t durationMs);

std::vector<UnlockSnapshotEntry> diffNewlyUnlocked(const std::vector<UnlockSnapshotEntry>& before,
                                                   const std::vector<UnlockSnapshotEntry>& after);

// Narrow unlock backend interface for offline testing and live 1.0.2.1 execution.
class IUnlockBackend {
public:
    virtual ~IUnlockBackend() = default;
    virtual bool isEngineReady() const noexcept = 0;
    virtual UnlockStatusSummary queryStatus(const UnlockConfig& cfg) noexcept = 0;
    virtual UnlockApplyReport applyUnlocks(const UnlockConfig& cfg) noexcept = 0;
    virtual BankAccountStatus queryBankStatus() noexcept { return {}; }
    virtual BankUnlockReport unlockBankAccountStep(bool /*markPersist*/,
                                                   BankSeedTracker& /*tracker*/) noexcept {
        BankUnlockReport r{};
        r.detail = "Bank unlock not supported on this backend";
        return r;
    }
    virtual bool lookupUnlockFlags(uint32_t /*id*/, uint8_t& flagsOut) noexcept {
        flagsOut = 0u;
        return false;
    }
    virtual bool captureSnapshot(std::vector<UnlockSnapshotEntry>& entriesOut,
                                 uint32_t& bucketCapacityOut,
                                 uint32_t& entryCountOut,
                                 uint8_t& mgrStateOut,
                                 std::string& detailOut) noexcept = 0;
    virtual bool captureInventorySnapshot(std::vector<InventorySnapshotNode>& nodesOut,
                                          std::string& detailOut) noexcept = 0;
    virtual bool captureInventorySnapshotEx(std::vector<InventorySnapshotNode>& nodesOut,
                                            bool& truncatedOut,
                                            std::string& detailOut) noexcept {
        truncatedOut = false;
        return captureInventorySnapshot(nodesOut, detailOut);
    }
    virtual bool captureRuntimeDiagnostics(std::string& reportOut,
                                           std::string& detailOut) noexcept {
        reportOut.clear();
        detailOut = "Runtime diagnostics not supported on this backend";
        return false;
    }
};

// Guarded 1.0.2.1 g_unlock_mgr + CInventory backend.
// MUST be called strictly from the main/script tick thread.
class GameUnlockBackend final : public IUnlockBackend {
public:
    explicit GameUnlockBackend(const mm::TargetImageMatch& target) noexcept : target_(target) {}

    bool isEngineReady() const noexcept override { return target_.unlockMatched; }
    UnlockStatusSummary queryStatus(const UnlockConfig& cfg) noexcept override;
    UnlockApplyReport applyUnlocks(const UnlockConfig& cfg) noexcept override;
    BankAccountStatus queryBankStatus() noexcept override;
    BankUnlockReport unlockBankAccountStep(bool markPersist,
                                           BankSeedTracker& tracker) noexcept override;
    bool lookupUnlockFlags(uint32_t id, uint8_t& flagsOut) noexcept override;
    bool captureSnapshot(std::vector<UnlockSnapshotEntry>& entriesOut,
                         uint32_t& bucketCapacityOut,
                         uint32_t& entryCountOut,
                         uint8_t& mgrStateOut,
                         std::string& detailOut) noexcept override;
    bool captureInventorySnapshot(std::vector<InventorySnapshotNode>& nodesOut,
                                  std::string& detailOut) noexcept override;
    bool captureInventorySnapshotEx(std::vector<InventorySnapshotNode>& nodesOut,
                                    bool& truncatedOut,
                                    std::string& detailOut) noexcept override;
    bool captureRuntimeDiagnostics(std::string& reportOut,
                                   std::string& detailOut) noexcept override;

private:
    mm::TargetImageMatch target_{};
};

}  // namespace kuro
