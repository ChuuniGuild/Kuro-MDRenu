#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "../sdk/vise/vise.hpp"
#include "cf/types.h"
#include "menu_model.h"
#include "target_image.h"
#include "unlocks.h"

namespace kuro {

// Verified 1.0.2.1 inventory vehicle storage slot hash (0x02B22B57 in 1.0.2.1 target binary)
inline constexpr uint32_t kSlotIdVehicleStorage     = 0x54952067u;
inline constexpr uint32_t kVehStorageChildSlotHash  = 0x6B5ED08Cu;
inline constexpr uint32_t kVehStorageItemTypeHash   = 0xDD245B9Cu;

// Verified CVehicle / CEntity / Keys / Events struct offsets (1.0.2.1)
inline constexpr uint32_t kEntityOffPackedId        = 0x9Cu;
inline constexpr uint32_t kEntityOffStatusFlags     = 0xE8u;
inline constexpr uint32_t kEntityOffFieldF8         = 0xF8u;  // uint16_t paired with StoredVehicleState+0x14
inline constexpr uint32_t kEntityMissionMask        = 0x00380000u;
inline constexpr uint32_t kEntityMissionValue       = 0x00180000u;
inline constexpr uint32_t kCVehOffStatusFlags       = 0xE0u;
inline constexpr uint32_t kCVehFlagOwnedByPlayerB1  = 0x00000002u;
inline constexpr uint32_t kCVehFlagStolenB3         = 0x00000008u;
inline constexpr uint32_t kCVehDumpWindowBase       = 0xC0u;
inline constexpr std::size_t kCVehDumpWindowSize    = 0x80u;  // 128 bytes [0xC0..0x13F]
inline constexpr uint32_t kKeysOffFlags10           = 0x10u;
inline constexpr uint32_t kKeysOffByte11            = 0x11u;
inline constexpr uint32_t kKeysOffByte12            = 0x12u;
inline constexpr uint32_t kKeysFlagNeverUnlocksB12  = 0x00001000u;
inline constexpr uint32_t kKeysFlagNeedsKeysB13     = 0x00002000u;
inline constexpr uint32_t kKeysFlagEntitledB22      = 0x00400000u;
inline constexpr uint32_t kKeysFlagBit23            = 0x00800000u;
inline constexpr uint8_t  kKeysMaskKeyLocked        = 0x30u;
inline constexpr uint8_t  kKeysMaskSupportsKeys     = 0x08u;
inline constexpr uint32_t kEventsOffFlags10         = 0x10u;
inline constexpr uint32_t kEventsFlagRegisteredB10  = 0x00000400u;
inline constexpr uint32_t kStoredVehMaxEntries      = 128u;
inline constexpr std::size_t kStoredVehRawSize      = 0x30u;  // 48 bytes [0x00..0x2F]
inline constexpr uint32_t kVehDiagMaxScriptMods     = 256u;
inline constexpr uint32_t kVehDiagMaxCompMods       = 256u;
inline constexpr uint32_t kVehDiagMaxDeclaredSlots  = 64u;

// Verified 1.0.2.1 read-only Vehicle / Entity / Ped native hashes (from natives.1.0.2.1.json)
inline constexpr uint64_t kNatVehPlayerPedId            = 0x6471F11FF69D8A77ull;  // PLAYER::PLAYER_PED_ID
inline constexpr uint64_t kNatVehDoesEntityExist        = 0xD1F0E9882BD42914ull;  // ENTITY::DOES_ENTITY_EXIST
inline constexpr uint64_t kNatVehGetEntityModel         = 0x6DEF2C9A2589560Cull;  // ENTITY::GET_ENTITY_MODEL
inline constexpr uint64_t kNatVehGetPedVehicleUsing     = 0xE5D157829F6B52FEull;  // PED::GET_VEHICLE_PED_IS_USING
inline constexpr uint64_t kNatVehGetPedLastVehicle      = 0x1BAF6545A8D34CFDull;  // PED::_GET_LAST_VEHICLE_PED_WAS_USING
inline constexpr uint64_t kNatVehGetPlayersLastVehicle  = 0xF4F4E615D069188Dull;  // PLAYER::GET_PLAYERS_LAST_VEHICLE
inline constexpr uint64_t kNatVehGetClosestVehicle      = 0xC9BAE7E4AD0BA2FCull;  // VEHICLE::GET_CLOSEST_VEHICLE
inline constexpr uint64_t kNatVehGetEntityCoords        = 0x6C660BB25792A0F9ull;  // ENTITY::GET_ENTITY_COORDS
inline constexpr uint64_t kNatVehIsVehicleStolen        = 0x14E9193CDDCCA2CFull;  // VEHICLE::IS_VEHICLE_STOLEN
inline constexpr uint64_t kNatVehGetVehicleClass        = 0xB9A1D69F41F0839Eull;  // VEHICLE::GET_VEHICLE_CLASS
inline constexpr uint64_t kNatVehIsVehicleDriveable     = 0xF09D8C864792D64Eull;  // VEHICLE::IS_VEHICLE_DRIVEABLE
inline constexpr uint64_t kNatVehGetEngineHealth        = 0xBC4DDF7E6F240053ull;  // VEHICLE::GET_VEHICLE_ENGINE_HEALTH
inline constexpr uint64_t kNatVehGetBodyHealth          = 0x81CC3E91BDEEC47Aull;  // VEHICLE::GET_VEHICLE_BODY_HEALTH
inline constexpr uint64_t kNatVehIsKeyLocked            = 0x4ED3FB8C7EAA94AFull;  // VEHICLE::_VEHICLE_IS_KEY_LOCKED
inline constexpr uint64_t kNatVehSupportsKeys           = 0xD7975CEE62DF45D9ull;  // VEHICLE::_SUPPORTS_VEHICLE_KEYS
inline constexpr uint64_t kNatVehGetDoorLockStatus      = 0xB0DB962C379802EBull;  // VEHICLE::GET_VEHICLE_DOOR_LOCK_STATUS
inline constexpr uint64_t kNatVehGetPlateType           = 0x326D86CE4371B078ull;  // VEHICLE::GET_VEHICLE_PLATE_TYPE
inline constexpr uint64_t kNatVehIsTreatedAsMission     = 0x12AA8DACC19C47DCull;  // VEHICLE::_IS_VEHICLE_TREATED_AS_MISSION
inline constexpr uint64_t kNatVehIsMissionEntity        = 0xB24B442EEC7E6F09ull;  // ENTITY::IS_ENTITY_A_MISSION_ENTITY
inline constexpr uint64_t kNatVehIsOperatingStolen      = 0xEC62D94C3159124Cull;  // PED::_IS_PED_OPERATING_STOLEN_VEHICLE
inline constexpr uint64_t kNatVehDiagCurrentVehItem     = 0xDE8970004F3DF5DEull;  // VEHICLE::_GET_CURRENT_VEHICLE_ITEM
inline constexpr uint64_t kNatVehGetModItemsOnVehicle   = 0xA94B764BC661FD57ull;  // VEHICLE::_GET_MOD_ITEMS_ON_VEHICLE
inline constexpr uint64_t kNatPlayerHasStoredCurrentVeh = 0x822CE9FAF9E9B7DEull;  // PLAYER::_HAS_PLAYER_STORED_CURRENT_VEHICLE
inline constexpr uint64_t kNatVehParkedAndUnclaimed     = 0x55884961C95B8932ull;  // VEHICLE::_GET_IS_VEHICLE_PARKED_AND_UNCLAIMED
inline constexpr uint64_t kNatVehGetCurrentModInSlot    = 0x5F92584040AFFA8Bull;  // VEHICLE::_GET_CURRENT_MOD_ITEM_IN_SLOT_ON_VEHICLE
inline constexpr uint64_t kNatVehGetItemVariant         = 0x3B68CCEB6494CEB8ull;  // VEHICLE::_GET_ITEM_VARIANT
inline constexpr uint64_t kNatDecorIsRegisteredAsType   = 0x3F960D8D8DCAAD87ull;  // DECORATOR::DECOR_IS_REGISTERED_AS_TYPE
inline constexpr uint64_t kNatDecorExistOn              = 0xCB9B2320262E3240ull;  // DECORATOR::DECOR_EXIST_ON
inline constexpr uint64_t kNatDecorGetBool              = 0x8E544E68210C0E4Full;  // DECORATOR::DECOR_GET_BOOL
inline constexpr uint64_t kNatDecorGetInt               = 0x889D0264BB249D8Dull;  // DECORATOR::DECOR_GET_INT
inline constexpr uint64_t kNatAiTransportGetConfigFlag  = 0x33E332430C7D36D3ull;  // AITRANSPORT::GET_TRANSPORT_CONFIG_FLAG
inline constexpr uint64_t kNatEntGetOwnedEntity         = 0x1717D2008BA47666ull;  // ENTITY::_GET_OWNED_ENTITY
inline constexpr uint64_t kNatPlayerGetIndex            = 0x26A8372BB81C7A4Full;  // PLAYER::GET_PLAYER_INDEX
inline constexpr uint64_t kNatPlayerGetCharHash         = 0x6BB683FC651CCE47ull;  // PLAYER::_GET_PLAYER_CHARACTER_HASH
inline constexpr uint64_t kNatAudioGetEntityRadioIsOn   = 0x2D6C7D8A73506B74ull;  // AUDIO::_GET_ENTITY_RADIO_IS_ON
inline constexpr uint64_t kNatAudioGetEntityRadioStat   = 0x383462BD52AD0E50ull;  // AUDIO::_GET_ENTITY_RADIO_STATION
inline constexpr uint64_t kNatVehIsBigVehicle           = 0x3B8DE6D73078E050ull;  // VEHICLE::IS_BIG_VEHICLE
inline constexpr uint64_t kNatItemDbFilloutItemInfo     = 0x4023EC4D016F5443ull;  // ITEMDATABASE::ITEMDATABASE_FILLOUT_ITEM_INFO
inline constexpr uint64_t kNatItemDbGetHasSlotCount     = 0xA86288EFBB6EAF97ull;  // ITEMDATABASE::_ITEMDATABASE_GET_HAS_SLOT_COUNT
inline constexpr uint64_t kNatItemDbGetHasSlotInfo      = 0x817C893075642F24ull;  // ITEMDATABASE::_ITEMDATABASE_GET_HAS_SLOT_INFO
inline constexpr uint64_t kNatItemDbDoesItemHaveTag     = 0xA52A97A900A04A9Full;  // ITEMDATABASE::_ITEMDATABASE_DOES_ITEM_HAVE_TAG
inline constexpr uint64_t kNatEntGetInfoForItemOnEntity = 0x55B7A478431ADA8Full;  // ENTITY::_GET_INFO_FOR_ITEM_ON_ENTITY
inline constexpr uint64_t kNatInvGetInventoryIdFromPed  = 0x5C09919CEC2DCB5Dull;  // INVENTORY::_INVENTORY_GET_INVENTORY_ID_FROM_PED

// Verified 1.0.2.1 vehicle tracker slot & registration decorators (shared.cs / gamemodes.story000.cs)
inline constexpr uint32_t kVehSlotTracker        = 0x8C570222u;  // joaat("tracker")
inline constexpr uint32_t kDecorVehForceTracker  = 0x4B4CB035u;  // bool (type 2): customs shop force-tracker flag
inline constexpr uint32_t kDecorVehRegistered    = 0x2819DF1Cu;  // bool (type 2): stored/evicted personal marker (causes PNS return 2 if id-table entry absent)
inline constexpr uint32_t kDecorVehUnregistered  = 0xEFBEAB71u;  // bool (type 2): unregistered/temp marker
inline constexpr uint32_t kDecorVehPersonalFlag  = 0x05C88851u;  // bool (type 2): set=1 by func_3A4394:L216323, feeds vehMeta f_24 bit 0x20
inline constexpr uint32_t kDecorVehIneligible    = 0x34482059u;  // bool (type 2): hard-ineligible vehicle flag (L540812 -> return 3)
inline constexpr uint32_t kDecorVehBlocked50B8   = 0x50B8B193u;  // bool (type 2): func_63013F eligibility block (shared.cs:291252-291261)
inline constexpr uint32_t kDecorVehInstanceId    = 0x45EEBD7Du;  // int  (type 3): unique vehicle instance id (paired with vehMeta f_14)
inline constexpr uint32_t kDecorVehVariant       = 0x8966D371u;  // int  (type 3): variant id (paired with vehMeta f_30)
inline constexpr int32_t  kDecorTypeBool         = 2;
inline constexpr int32_t  kDecorTypeInt          = 3;

struct ItemDbContainerSlotsDiag {
    uint32_t              itemKey       = 0u;
    bool                  filloutOk     = false;
    uint32_t              defGroup      = 0u;
    uint32_t              declaredCount = 0u;
    std::vector<uint32_t> slotHashes{};
};

struct PedOwnedCompDiag {
    bool      hasPed     = false;
    uintptr_t pedPtr     = 0u;
    uint32_t  pedEntId   = 0u;
    bool      hasComp    = false;
    uintptr_t compPtr    = 0u;
    uint32_t  owned24    = 0u;  // [comp+0x24]
    uint64_t  owned28    = 0u;  // [comp+0x28] raw owned-entity field
};

struct DecorBoolDiag {
    bool probed     = false;
    bool registered = false;
    bool exists     = false;
    bool readOk     = false;
    bool value      = false;
};

struct DecorIntDiag {
    bool    probed     = false;
    bool    registered = false;
    bool    exists     = false;
    bool    readOk     = false;
    int32_t value      = 0;
};

struct EntityHandle16 {
    uint64_t lo = 0u;
    uint64_t hi = 0u;

    bool valid() const noexcept { return lo != 0u || hi != 0u; }
    bool operator==(const EntityHandle16&) const noexcept = default;
};

struct VehicleStructDiag {
    bool      anchorsMatched     = false;
    uintptr_t imageBase          = 0u;

    bool      hasEntity          = false;
    uintptr_t entityPtr          = 0u;
    uint32_t  entityId           = 0u;  // [CEntity+0x9C]
    uint32_t  entityFlagsE8      = 0u;  // [CEntity+0xE8]
    bool      hasEntityFieldF8   = false;
    uint16_t  entityFieldF8      = 0u;  // [CEntity+0xF8] -> matched against StoredVehicleState+0x14

    bool      hasCVeh            = false;
    uintptr_t cvehPtr            = 0u;
    uintptr_t cvehVtable         = 0u;
    uint32_t  cvehFlagsE0        = 0u;  // [CVehicle+0xE0] bit1=ownedByPlayer, bit3=stolen
    bool      hasCVehWindow      = false;
    std::array<uint8_t, kCVehDumpWindowSize> cvehWindow{};

    bool      hasKeys            = false;
    uintptr_t keysPtr            = 0u;
    uint32_t  keysFlags10        = 0u;  // bit12=neverUnlocks, bit13=needsKeys
    uint8_t   keysByte11         = 0u;  // &0x30=keyLocked
    uint8_t   keysByte12         = 0u;  // &0x08=supportsKeys

    bool      hasEvents          = false;
    uintptr_t eventsPtr          = 0u;
    uint32_t  eventsFlags10      = 0u;  // bit10=registeredForEvents

    bool      hasInvComp         = false;
    uintptr_t invCompPtr         = 0u;
    uint32_t  invCompBoundKey    = 0u;  // [CVehicleInventoryComponent+0x2E0]
    uint32_t  invCompModCount    = 0u;  // [CVehicleInventoryComponent+0x304]
    std::vector<uint32_t> invCompModItems{};      // [itemRec+0x20] runtime mod keys
    std::vector<uint32_t> invCompStorageItems{};  // [[itemRec+0x10]+0x10] CInventory storage items (matches _GET_INVENTORY_ITEMS_OF_VEHICLE)

    // Read-only raw slot-0x59 entity-item binding component (accessor 0x050DA490):
    // +0x1030 u32 invId, +0x1038 u64 guidLo (raw CInventoryItem+0x20), +0x1040 u64 guidHi (raw +0x28).
    bool      hasBindComp        = false;
    uintptr_t bindCompPtr        = 0u;
    uint32_t  bindCompInvId      = 0u;
    uint64_t  bindCompGuidLo     = 0u;
    uint64_t  bindCompGuidHi     = 0u;

    bool ownedByPlayer() const noexcept { return hasCVeh && ((cvehFlagsE0 & kCVehFlagOwnedByPlayerB1) != 0u); }
    bool stolenBit() const noexcept { return hasCVeh && ((cvehFlagsE0 & kCVehFlagStolenB3) != 0u); }
    bool isMissionBits() const noexcept { return hasEntity && ((entityFlagsE8 & kEntityMissionMask) == kEntityMissionValue); }
    bool neverUnlocksBit() const noexcept { return hasKeys && ((keysFlags10 & kKeysFlagNeverUnlocksB12) != 0u); }
    bool needsKeysBit() const noexcept { return hasKeys && ((keysFlags10 & kKeysFlagNeedsKeysB13) != 0u); }
    bool entitledBit22() const noexcept { return hasKeys && ((keysFlags10 & kKeysFlagEntitledB22) != 0u); }
    bool bit23() const noexcept { return hasKeys && ((keysFlags10 & kKeysFlagBit23) != 0u); }
    bool keyLockedBit() const noexcept { return hasKeys && ((keysByte11 & kKeysMaskKeyLocked) != 0u); }
    bool supportsKeysBit() const noexcept { return hasKeys && ((keysByte12 & kKeysMaskSupportsKeys) != 0u); }
    bool registeredEventsBit() const noexcept { return hasEvents && ((eventsFlags10 & kEventsFlagRegisteredB10) != 0u); }
};

enum class EntityItemBindState : uint8_t {
    Unavailable = 0,  // ENTITY::_GET_INFO_FOR_ITEM_ON_ENTITY did not succeed
    Unbound,          // {0, 0, 0} (no BindComp59) OR {0xFFFFFFFF, 0, 0} (engine unbound sentinel)
    Bound,            // invId != 0 && invId != 0xFFFFFFFF && guidLo != 0 && guidHi != 0
    Malformed,        // Half-set tuple (zero/sentinel invId with nonzero GUID, or valid invId with zero GUID half)
};

struct EntityItemBindingDiag {
    bool                       probed   = false;  // false -> UNAVAILABLE (never print UNBOUND when !probed)
    uint32_t                   invId    = 0u;     // out-param 1 (u32, bytes [0..3] of rawBytes)
    uint64_t                   guidLo   = 0u;     // out-param 2 lo (bytes [16..23] of rawBytes)
    uint64_t                   guidHi   = 0u;     // out-param 2 hi (bytes [24..31] of rawBytes)
    std::array<uint8_t, 32u>   rawBytes{};

    EntityItemBindState state() const noexcept {
        if (!probed) return EntityItemBindState::Unavailable;
        const bool isUnboundInvId = (invId == 0u || invId == 0xFFFFFFFFu);
        if (isUnboundInvId && guidLo == 0u && guidHi == 0u) {
            return EntityItemBindState::Unbound;
        }
        if (!isUnboundInvId && guidLo != 0u && guidHi != 0u) {
            return EntityItemBindState::Bound;
        }
        return EntityItemBindState::Malformed;
    }

    bool isSentinelUnbound() const noexcept {
        return probed && invId == 0xFFFFFFFFu && guidLo == 0u && guidHi == 0u;
    }

    bool bound() const noexcept { return state() == EntityItemBindState::Bound; }
};

inline const char* entityItemBindStateLabel(const EntityItemBindingDiag& b) noexcept {
    switch (b.state()) {
    case EntityItemBindState::Unavailable: return "UNAVAILABLE";
    case EntityItemBindState::Unbound:     return b.isSentinelUnbound() ? "UNBOUND (sentinel)" : "UNBOUND";
    case EntityItemBindState::Bound:       return "BOUND";
    case EntityItemBindState::Malformed:   return "MALFORMED";
    }
    return "UNAVAILABLE";
}

struct ItemVehicleTagDiag {
    uint32_t itemKey       = 0u;
    bool     hasVehTag     = false;  // 0xBCB1B9BB
    bool     hasExcludeTag = false;  // 0xECD89B78

    bool isVehicle() const noexcept { return hasVehTag && !hasExcludeTag; }
};

struct SameSlotSiblingAnomaly {
    int32_t                  parentIndex  = -1;
    std::string              parentPath{};
    uint64_t                 parentGuidLo = 0u;
    uint64_t                 parentGuidHi = 0u;
    uint32_t                 slotHash     = 0u;
    std::vector<std::size_t> childIndices{};
};

struct StoredVehicleEntryDiag {
    uint32_t              index          = 0u;
    uintptr_t             entryPtr       = 0u;
    uint64_t              qword0         = 0u;
    bool                  bit32          = false;
    uint8_t               byte8          = 0u;
    bool                  detailedActive = false;
    uint32_t              stateId        = 0u;
    uint16_t              entityFieldF8  = 0u;  // +0x14: [CEntity+0xF8]
    uint32_t              itemKey18      = 0u;  // +0x18: [CVehicleInventoryComponent+0x2E0]
    uint32_t              variantKey1C   = 0u;  // +0x1C: [CVehicleInventoryComponent+0x350]
    uint32_t              modCap         = 0u;  // +0x20: StoredVehicleState mod array capacity
    uint32_t              modCount       = 0u;  // +0x24: StoredVehicleState mod array count
    uintptr_t             modDataPtr     = 0u;  // +0x28: StoredVehicleState uint32_t[modCount] pointer
    bool                  hasModList     = false;  // true only when +0x20..+0x2F and all modCount u32s read cleanly
    std::vector<uint32_t> modItems{};
    bool                  hasRawBytes    = false;
    std::array<uint8_t, kStoredVehRawSize> rawBytes{};
};

struct VehicleInfoSnapshot {
    uint64_t       timestampMs        = 0u;
    uint16_t       hostAbiMajor       = 1u;
    uint16_t       hostAbiMinor       = 1u;
    bool           hasHostTargetInfo  = false;
    std::string    hostTargetBuild{};
    uintptr_t      hostTargetBase     = 0u;
    uint64_t       hostTargetSize     = 0u;
    uint32_t       hostTargetStamp    = 0u;
    bool           storyLock          = true;
    bool           storyKnown         = false;
    bool           missionFlag        = false;
    bool           cutsceneActive     = false;
    bool           hasCharSwapFlag    = false;
    uint8_t        charSwapFlagByte   = 0u;

    EntityHandle16 playerPed{};
    bool           hasPlayerIndex     = false;
    int32_t        playerIndex        = 0;
    bool           hasActiveCharHash  = false;
    uint32_t       activeCharHash     = 0u;
    bool           hasPlayerInvId     = false;
    uint32_t       playerInvId        = 0u;
    bool           hasPlayerCoords    = false;
    float          playerCoords[3]{};
    bool           hasOperatingStolen = false;
    bool           operatingStolen    = false;
    bool           hasStoredCurrentVeh = false;
    bool           storedCurrentVeh    = false;

    EntityHandle16 currentVeh{};
    EntityHandle16 playersLastVeh{};
    EntityHandle16 pedLastVeh{};
    EntityHandle16 closestVeh{};
    EntityHandle16 ownedVeh{};
    bool           ownedVehMatch      = false;
    std::string    targetSource       = "none";
    EntityHandle16 targetVeh{};
    bool           lastVehMatch       = false;

    bool           hasModelHash       = false;
    uint64_t       modelHash          = 0u;
    bool           hasVehCoords       = false;
    float          vehCoords[3]{};
    bool           hasVehClass        = false;
    int32_t        vehClass           = -1;
    bool           hasIsStolen        = false;
    bool           isStolen           = false;
    bool           hasIsMissionEnt    = false;
    bool           isMissionEnt       = false;
    bool           hasTreatedMission  = false;
    bool           treatedMission     = false;
    bool           hasDriveable       = false;
    bool           driveable          = false;
    bool           hasEngineHealth    = false;
    float          engineHealth       = 0.0f;
    bool           hasBodyHealth      = false;
    float          bodyHealth         = 0.0f;
    bool           hasDoorLockStatus  = false;
    int32_t        doorLockStatus     = -1;
    bool           hasKeyLocked       = false;
    bool           keyLocked          = false;
    bool           hasSupportsKeys    = false;
    bool           supportsKeys       = false;
    bool           hasPlateType       = false;
    int32_t        plateType          = -1;
    bool           hasParkedUnclaimed = false;
    bool           parkedUnclaimed    = false;
    bool           hasCurrentVehItem  = false;
    uint32_t       currentVehItem     = 0u;
    bool           hasItemVariant     = false;
    uint32_t       itemVariant        = 0u;
    bool           hasTrackerModItem  = false;
    uint32_t       trackerModItem     = 0u;
    bool           hasTransportFlag40 = false;
    bool           transportFlag40    = false;
    bool           hasTransportFlag48 = false;
    bool           transportFlag48    = false;
    bool           hasTransportFlag60 = false;
    bool           transportFlag60    = false;
    bool           hasTransportFlag77 = false;
    bool           transportFlag77    = false;
    EntityItemBindingDiag entityItemBinding{};
    bool           hasIsBigVehicle    = false;
    bool           isBigVehicle       = false;
    bool           hasRadioIsOn       = false;
    bool           radioIsOn          = false;
    bool           hasRadioStation    = false;
    uint32_t       radioStation       = 0u;
    DecorBoolDiag  decorForceTracker{};
    DecorBoolDiag  decorRegistered{};
    DecorBoolDiag  decorUnregistered{};
    DecorBoolDiag  decorPersonalFlag{};
    DecorBoolDiag  decorIneligible{};
    DecorBoolDiag  decorBlocked50B8{};
    DecorIntDiag   decorInstanceId{};
    DecorIntDiag   decorVariant{};
    bool           hasScriptModItems  = false;
    uint32_t       scriptModItemCount = 0u;
    std::vector<uint32_t> scriptModItems{};

    PedOwnedCompDiag                      pedOwnedComp{};
    VehicleStructDiag                     structs{};
    std::vector<ItemDbContainerSlotsDiag> containerSlots{};
    bool                                hasStoredRegistry   = false;
    uint32_t                            storedRegistryCount = 0u;
    std::vector<StoredVehicleEntryDiag> storedEntries{};
    bool                                inventoryLoaded     = false;
    bool                                inventoryTruncated  = false;
    uint32_t                            inventoryTotalNodes = 0u;
    std::vector<InventorySnapshotNode>  vehicleStorageNodes{};
    std::vector<InventorySnapshotNode>  propertyGarageNodes{};
    std::vector<ItemVehicleTagDiag>     itemVehicleTags{};
};

// Pure helpers (host-independent and unit-tested).
std::vector<InventorySnapshotNode> filterVehicleStorageSubtree(
    const std::vector<InventorySnapshotNode>& allNodes);

std::vector<InventorySnapshotNode> filterPropertyGarageSubtrees(
    const std::vector<InventorySnapshotNode>& allNodes);

std::string buildNodeInventoryPath(const std::vector<InventorySnapshotNode>& nodes,
                                   std::size_t idx);

std::vector<SameSlotSiblingAnomaly> detectSameSlotSiblingAnomalies(
    const std::vector<InventorySnapshotNode>& nodes);

// Counts persistent owned vehicles (property garages + personal + garage containers; excludes
// vehicle_storage_exclusive and nodes with flags_f24 bits 0x2000 or 0x10000 per Method_52).
uint32_t countPersistentOwnedVehicles(const VehicleInfoSnapshot& snap) noexcept;

std::string formatVehicleInfoReport(const VehicleInfoSnapshot& snap);

bool writeVehicleInfoFile(const std::filesystem::path& pluginDir,
                          const VehicleInfoSnapshot& snap,
                          std::string& filenameOut);

// Read-only live vehicle state capturer (lazy-probed on script tick; zero hooks/writes).
class VehicleDiagCapture {
public:
    explicit VehicleDiagCapture(const vise_host_api_v1* rawHost) noexcept;

    void ensureProbed() noexcept;
    bool isProbed() const noexcept { return probed_; }

    VehicleInfoSnapshot capture(const mm::TargetImageMatch& target,
                                bool storyLock,
                                const StoryState& story,
                                const std::vector<InventorySnapshotNode>& inventoryNodes,
                                bool inventoryLoaded,
                                bool inventoryTruncated = false);

private:
    bool resolveExact(const char* name, uint64_t expectedHash) const noexcept;
    bool doesEntityExist(const EntityHandle16& h);
    bool invokeHandleBool(bool cap, uint64_t hash, const EntityHandle16& h, bool& out);
    bool invokeHandleI32(bool cap, uint64_t hash, const EntityHandle16& h, int32_t& out);
    bool invokeHandleF32(bool cap, uint64_t hash, const EntityHandle16& h, float& out);
    bool readTransportFlag(const EntityHandle16& h, int32_t flagId, bool& out);
    DecorBoolDiag readDecorBool(const EntityHandle16& h, uint32_t decorHash);
    DecorIntDiag  readDecorInt(const EntityHandle16& h, uint32_t decorHash);

    vise::Host host_;
    bool       probed_ = false;
    struct Caps {
        bool playerPedId        = false;
        bool doesEntityExist    = false;
        bool getEntityModel     = false;
        bool getPedVehUsing     = false;
        bool getPedLastVeh      = false;
        bool getPlayersLastVeh  = false;
        bool getClosestVeh      = false;
        bool getEntityCoords    = false;
        bool isVehStolen        = false;
        bool getVehClass        = false;
        bool isVehDriveable     = false;
        bool getEngineHealth    = false;
        bool getBodyHealth      = false;
        bool isKeyLocked        = false;
        bool supportsKeys       = false;
        bool getDoorLockStatus  = false;
        bool getPlateType       = false;
        bool isTreatedAsMission = false;
        bool isMissionEntity    = false;
        bool isOperatingStolen  = false;
        bool getCurrentVehItem  = false;
        bool getModItemsOnVeh   = false;
        bool hasStoredCurrVeh   = false;
        bool isParkedUnclaimed  = false;
        bool getCurModInSlot    = false;
        bool getItemVariant     = false;
        bool decorIsRegistered  = false;
        bool decorExistOn       = false;
        bool decorGetBool       = false;
        bool decorGetInt        = false;
        bool getTransportFlag   = false;
        bool getOwnedEntity     = false;
        bool playerGetIndex     = false;
        bool playerGetCharHash  = false;
        bool audioRadioIsOn     = false;
        bool audioRadioStation  = false;
        bool vehIsBigVehicle    = false;
        bool itemDbFilloutInfo  = false;
        bool itemDbSlotCount    = false;
        bool itemDbSlotInfo     = false;
        bool itemDbDoesHaveTag  = false;
        bool getInfoForItemEnt  = false;
        bool getInvIdFromPed    = false;
    } caps_{};
    ItemDbContainerSlotsDiag probeContainerDeclaredSlots(uint32_t containerItemKey);
    bool queryItemHasTag(uint32_t itemKey, uint32_t tagHash, bool& hasOut);
};

}  // namespace kuro
