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
inline constexpr uint8_t  kKeysMaskKeyLocked        = 0x30u;
inline constexpr uint8_t  kKeysMaskSupportsKeys     = 0x08u;
inline constexpr uint32_t kEventsOffFlags10         = 0x10u;
inline constexpr uint32_t kEventsFlagRegisteredB10  = 0x00000400u;
inline constexpr uint32_t kStoredVehMaxEntries      = 128u;
inline constexpr std::size_t kStoredVehRawSize      = 0x30u;  // 48 bytes [0x00..0x2F]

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

    bool ownedByPlayer() const noexcept { return hasCVeh && ((cvehFlagsE0 & kCVehFlagOwnedByPlayerB1) != 0u); }
    bool stolenBit() const noexcept { return hasCVeh && ((cvehFlagsE0 & kCVehFlagStolenB3) != 0u); }
    bool isMissionBits() const noexcept { return hasEntity && ((entityFlagsE8 & kEntityMissionMask) == kEntityMissionValue); }
    bool neverUnlocksBit() const noexcept { return hasKeys && ((keysFlags10 & kKeysFlagNeverUnlocksB12) != 0u); }
    bool needsKeysBit() const noexcept { return hasKeys && ((keysFlags10 & kKeysFlagNeedsKeysB13) != 0u); }
    bool keyLockedBit() const noexcept { return hasKeys && ((keysByte11 & kKeysMaskKeyLocked) != 0u); }
    bool supportsKeysBit() const noexcept { return hasKeys && ((keysByte12 & kKeysMaskSupportsKeys) != 0u); }
    bool registeredEventsBit() const noexcept { return hasEvents && ((eventsFlags10 & kEventsFlagRegisteredB10) != 0u); }
};

struct StoredVehicleEntryDiag {
    uint32_t index          = 0u;
    uintptr_t entryPtr      = 0u;
    uint64_t qword0         = 0u;
    bool     bit32          = false;
    uint8_t  byte8          = 0u;
    bool     detailedActive = false;
    uint32_t stateId        = 0u;
    bool     hasRawBytes    = false;
    std::array<uint8_t, kStoredVehRawSize> rawBytes{};
};

struct VehicleInfoSnapshot {
    uint64_t       timestampMs        = 0u;
    bool           storyLock          = true;
    bool           storyKnown         = false;
    bool           missionFlag        = false;
    bool           cutsceneActive     = false;
    bool           hasCharSwapFlag    = false;
    uint8_t        charSwapFlagByte   = 0u;

    EntityHandle16 playerPed{};
    bool           hasPlayerCoords    = false;
    float          playerCoords[3]{};
    bool           hasOperatingStolen = false;
    bool           operatingStolen    = false;

    EntityHandle16 currentVeh{};
    EntityHandle16 playersLastVeh{};
    EntityHandle16 pedLastVeh{};
    EntityHandle16 closestVeh{};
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

    VehicleStructDiag                   structs{};
    bool                                hasStoredRegistry   = false;
    uint32_t                            storedRegistryCount = 0u;
    std::vector<StoredVehicleEntryDiag> storedEntries{};
    bool                                inventoryLoaded     = false;
    std::vector<InventorySnapshotNode>  vehicleStorageNodes{};
};

// Pure helpers (host-independent and unit-tested).
std::vector<InventorySnapshotNode> filterVehicleStorageSubtree(
    const std::vector<InventorySnapshotNode>& allNodes);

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
                                bool inventoryLoaded);

private:
    bool resolveExact(const char* name, uint64_t expectedHash) const noexcept;
    bool doesEntityExist(const EntityHandle16& h);
    bool invokeHandleBool(bool cap, uint64_t hash, const EntityHandle16& h, bool& out);
    bool invokeHandleI32(bool cap, uint64_t hash, const EntityHandle16& h, int32_t& out);
    bool invokeHandleF32(bool cap, uint64_t hash, const EntityHandle16& h, float& out);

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
    } caps_{};
};

}  // namespace kuro
