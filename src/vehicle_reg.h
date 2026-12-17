#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "../sdk/vise/vise.hpp"
#include "target_image.h"
#include "unlocks.h"
#include "vehicle_diag.h"

namespace kuro {

// Verified 1.0.2.1 vehicle registration & catalog native hashes (from natives.1.0.2.1.json)
inline constexpr uint64_t kNatVehSetIsStolen              = 0x200DA36593CD037Eull;  // VEHICLE::SET_VEHICLE_IS_STOLEN
inline constexpr uint64_t kNatVehSetHasBeenOwnedByPlayer  = 0x12C6863A44A5C057ull;  // VEHICLE::SET_VEHICLE_HAS_BEEN_OWNED_BY_PLAYER
inline constexpr uint64_t kNatVehAddToStoredStates        = 0xB06B500DCD937238ull;  // VEHICLE::_ADD_VEHICLE_TO_STORED_STATES
inline constexpr uint64_t kNatVehGetModelFromItem         = 0x745232A5EAF4CDBFull;  // VEHICLE::_GET_VEHICLE_MODEL_FROM_ITEM
inline constexpr uint64_t kNatVehGetModItemSlot           = 0xAC7E989CA0303B7Aull;  // VEHICLE::_GET_VEHICLE_MOD_ITEM_SLOT
inline constexpr uint64_t kNatVehGetCurrentVehicleItem    = 0xDE8970004F3DF5DEull;  // VEHICLE::_GET_CURRENT_VEHICLE_ITEM
inline constexpr uint64_t kNatVehRemoveModItem            = 0xBAF45734DD937C4Eull;  // VEHICLE::_REMOVE_MOD_ITEM_FROM_VEHICLE
inline constexpr uint64_t kNatVehSetNeedsHotwired         = 0xE645C63385285F13ull;  // VEHICLE::SET_VEHICLE_NEEDS_TO_BE_HOTWIRED
inline constexpr uint64_t kNatVehTrackPosition            = 0xB48B18AC6B115480ull;  // VEHICLE::_TRACK_VEHICLE_POSITION
inline constexpr uint64_t kNatItemDbGetDefaultItemSlot    = 0xA827E8BD9BAD4E2Cull;  // ITEMDATABASE::_ITEMDATABASE_GET_DEFAULT_ITEM_SLOT
inline constexpr uint64_t kNatAiTransportSetConfigFlag    = 0xD9CCAFF54577E7DEull;  // AITRANSPORT::SET_TRANSPORT_CONFIG_FLAG
inline constexpr uint64_t kNatDecorSetBool                = 0x64E3C88D01D91B9Full;  // DECORATOR::DECOR_SET_BOOL
inline constexpr uint64_t kNatDecorSetInt                 = 0xAD59F6F01770B280ull;  // DECORATOR::DECOR_SET_INT
inline constexpr uint64_t kNatEntSetEntityOwner           = 0x0E710EB3F36CCAC4ull;  // ENTITY::_SET_ENTITY_OWNER
inline constexpr uint64_t kNatVehSetDetailedStoredState   = 0xBEDBDBFD91A69E2Eull;  // VEHICLE::_SET_DETAILED_STORED_VEHICLE_STATE
inline constexpr uint64_t kNatVehDoesHaveAnyTag           = 0x1A15286F2D390FFAull;  // VEHICLE::_DOES_VEHICLE_HAVE_ANY_TAG
inline constexpr uint64_t kNatInvSetItemForEntity         = 0x9B10D2F10DC7C11Eull;  // INVENTORY::_SET_ITEM_FOR_ENTITY (RVA 0x03E90980)

inline constexpr uint32_t kVehTagFlag64ExcludeA           = 0xAD0E5E09u;  // gamemodes.story000.cs:150527 -> sets f_24 bit 0x40
inline constexpr uint32_t kVehTagFlag64CondB              = 0x51989E3Eu;  // gamemodes.story000.cs:150534 -> sets bit 0x40 unless 0x966B14FE
inline constexpr uint32_t kVehTagFlag64CondKeepB          = 0x966B14FEu;  // gamemodes.story000.cs:150538 -> keeps bit 0x40 clear with 0x51989E3E

inline constexpr uint32_t kSlotIdNone                     = 0xA1212100u;  // joaat("slotid_none")
inline constexpr uint32_t kTrackerModLockedA              = 0xBCD8A25Fu;  // story000 L540866 return 6 locked tracker
inline constexpr uint32_t kTrackerModLockedB              = 0x6CFDDD3Eu;  // story000 L540866 return 6 locked tracker

// Verified 1.0.2.1 exclusive/fixed story vehicle instance IDs (func_3A0656 L149837-149855 & func_3A4394 L216440).
inline constexpr std::array<uint32_t, 3> kExclusiveStoryInstIds = {
    0xFBC312FDu, 0xFDC63D86u, 0x58AA0CBEu
};

// Verified 1.0.2.1 CInventoryVehicleItemData (+0x48) f_24 flags (func_3A1A82 L150504-150552).
inline constexpr uint32_t kVehMetaFlagRadioOn             = 0x00000010u;  // bit 4  (16)
inline constexpr uint32_t kVehMetaFlagPersonalDecor       = 0x00000020u;  // bit 5  (32) from decor 0x05C88851
inline constexpr uint32_t kVehMetaFlagTagGate             = 0x00000040u;  // bit 6  (64)
inline constexpr uint32_t kVehMetaFlagSpawned             = 0x00000400u;  // bit 10 (1024) - cleared on store
inline constexpr uint32_t kVehMetaFlagStoredPersonal      = 0x00000800u;  // bit 11 (2048) - always set on stored personal car
inline constexpr uint32_t kVehMetaFlagClear16384          = 0x00004000u;  // bit 14 (16384) - cleared on store

inline constexpr uint64_t kVehicleRegTimeoutMs      = 6000u;
inline constexpr uint64_t kVehicleRegStepIntervalMs = 200u;
inline constexpr std::size_t kVehicleRegMaxMods     = 256u;

// Verified 1.0.2.1 ItemDB sorted-row layout (0x0ABB75A0 -> +0x58 rows, +0x60 u16 count, stride 0x68).
inline constexpr uint32_t kItemClassVehicle       = 0xDD245B9Cu;  // joaat("vehicle")
inline constexpr uint32_t kItemDbRowStride        = 0x68u;
inline constexpr uint32_t kItemDbRowOffItemHash   = 0x00u;        // storage item hash accepted by CInventory
inline constexpr uint32_t kItemDbRowOffClassHash  = 0x18u;        // MUST match kItemClassVehicle (0xDD245B9C)
inline constexpr uint32_t kItemDbRowOffLiveKey    = 0x30u;        // matches CVehicleInvComp+0x2E0 / _GET_CURRENT_VEHICLE_ITEM
inline constexpr uint32_t kItemDbMgrOffRowsPtr    = 0x58u;
inline constexpr uint32_t kItemDbMgrOffRowCount   = 0x60u;
inline constexpr uint32_t kKeysEntitledBitMask    = 0x00400000u;  // KeysObj+0x10 bit 22

struct VehicleModSlotPair {
    uint32_t itemHash  = 0u;
    uint32_t slotHash  = 0u;
    bool     submitted = false;
    uint32_t txId      = 0xFFFFFFFFu;
};

struct StoredStateReuseDecision {
    uint32_t    stateId             = 0u;
    bool        reused              = false;
    bool        ambiguous           = false;
    bool        alreadyReferenced   = false;
    uint32_t    referencedStateId   = 0u;
    uint32_t    matchCount          = 0u;
    uint32_t    detailedActiveCount = 0u;
    std::string detail{};
};

struct SlotSelectionResult {
    uint32_t    targetSlotHash        = 0u;
    bool        reusedExisting        = false;
    bool        noDeclaredSlots       = false;
    bool        blockedExclusive      = false;
    bool        blockedOtherContainer = false;
    bool        allSlotsFull          = false;
    uint32_t    candidateSlotCount    = 0u;
    uint32_t    occupiedSlotCount     = 0u;
    uint32_t    deadZeroMetaCount     = 0u;
    std::string detail{};
};

enum class VehicleRegPhase : uint8_t {
    Idle = 0,
    ManagerCommit,
    Verifying,
    Completed,
    Failed,
};

struct VehicleRegSession {
    VehicleRegPhase                 phase               = VehicleRegPhase::Idle;
    uint64_t                        startedAtMs         = 0u;
    uint64_t                        lastStepAtMs        = 0u;
    EntityHandle16                  vehHandle{};
    EntityHandle16                  playerPed{};
    uint32_t                        playerInvId         = 0u;
    uint32_t                        persistentVehCount  = 0u;
    uint32_t                        detailedActiveCount = 0u;
    uint64_t                        modelHash           = 0u;
    int32_t                         vehClass            = -1;
    uint32_t                        activeCharHash      = 0u;
    uint32_t                        vehInstanceId       = 0u;  // decor 0x45EEBD7D & vehMeta f_14
    bool                            instIdMinted        = false;
    uint32_t                        variantDecor        = 0u;  // decor 0x8966D371 & vehMeta f_30
    bool                            radioIsOn           = false;
    uint32_t                        radioStation        = 0u;  // AUDIO::_GET_ENTITY_RADIO_STATION -> vehMeta +0x34
    bool                            vehMetaTagFlag64    = false;  // gamemodes.story000.cs:150526-150552 -> vehMeta f_24 bit 0x40
    uint32_t                        currentVehItem      = 0u;
    uint32_t                        itemVariant         = 0u;  // VEHICLE::_GET_ITEM_VARIANT(liveVehicleKey)
    uint32_t                        liveVehicleKey      = 0u;  // _GET_CURRENT_VEHICLE_ITEM or CVehicleInvComp+0x2E0
    uint32_t                        itemDbRowCount      = 0u;  // live 0x0ABB75A0 table row count scanned
    std::vector<uint32_t>           itemDbCandidates{};
    uint32_t                        targetItemHash      = 0u;  // resolved ItemDB storage item hash (class 0xDD245B9C)
    std::string                     storageItemSource   = "none";
    std::vector<uint32_t>           declaredPersonalSlots{};
    uint32_t                        targetSlotHash      = 0u;
    bool                            reusedExistingSlot  = false;
    uint32_t                        storedStateId       = 0u;
    bool                            storedStateReused   = false;
    bool                            setDetailedStateOk  = false;
    uint32_t                        entityId            = 0u;
    uint32_t                        trackerModBefore    = 0u;
    uint32_t                        trackerModAfter     = 0u;
    bool                            trackerRemoveCalled = false;
    bool                            trackerStillPresent = false;
    bool                            trackerDecorCleared = false;
    bool                            hotwireCleared      = false;
    bool                            setStolenOk         = false;
    bool                            setOwnedOk          = false;
    bool                            trackPosOk          = false;
    bool                            transportFlag48Ok   = false;
    bool                            transportFlag77WasSet = false;
    bool                            transportFlag77Ok   = false;
    bool                            personalFlagDecorOk = false;
    bool                            keysEntitledApplied = false;
    uint32_t                        keysFlagsBefore     = 0u;
    uint32_t                        keysFlagsAfter      = 0u;
    uint8_t                         committedByte44     = 0u;
    bool                            entityBindAttempted = false;
    bool                            entityBindApplied   = false;
    bool                            entityBindVerified  = false;
    uintptr_t                       bindCompPtr         = 0u;
    uint32_t                        bindReadbackInvId   = 0u;
    uint64_t                        bindReadbackRawLo   = 0u;
    uint64_t                        bindReadbackRawHi   = 0u;
    bool                            setEntityOwnerOk    = false;
    bool                            addVehSubmitted     = false;
    uint32_t                        addVehTxId          = 0xFFFFFFFFu;
    std::array<uint32_t, 13u>       plannedVehMeta{};
    std::array<uint32_t, 13u>       writtenVehMeta{};
    bool                            vehMetaWritten      = false;
    bool                            dirtyTxAfterMeta    = false;
    uint32_t                        resolvedTrunkItem   = kItemVehicleTrunkDefault;
    bool                            trunkItemFromVehicle = false;
    bool                            trunkSubmitted      = false;
    uint32_t                        trunkTxId           = 0xFFFFFFFFu;
    std::vector<VehicleModSlotPair> mods{};
    uint32_t                        modsSubmittedCount  = 0u;
    uint64_t                        finalVehGuidLo      = 0u;
    uint64_t                        finalVehGuidHi      = 0u;
    bool                            hasBeforeSnap       = false;
    VehicleInfoSnapshot             beforeSnap{};
    bool                            hasAfterSnap        = false;
    VehicleInfoSnapshot             afterSnap{};
    std::string                     summary{};

    bool managerStarted = false;
    bool touched = false;
    uint64_t verifyingSinceMs = 0;
    std::string managerReport{};

    bool active() const noexcept {
        return phase == VehicleRegPhase::ManagerCommit || phase == VehicleRegPhase::Verifying;
    }

    void reset() noexcept { *this = {}; }
};

struct VehicleRegStepPlan {
    uint32_t             targetSlotHash        = 0u;
    bool                 submitAddVehicle      = false;
    bool                 writeVehMeta          = false;
    bool                 submitAddTrunk        = false;
    std::vector<size_t>  submitModIndices{};
    bool                 finished              = false;
    bool                 failed                = false;
    std::string          reason{};
};

// Pure helpers (host-independent and unit-tested offline).
bool isSupportedRoadVehicleClass(int32_t vehClass) noexcept;
bool isExclusiveStoryInstId(uint32_t instId) noexcept;
bool isLockedTrackerMod(uint32_t modItemHash) noexcept;
bool isSupportedOwnerCharHash(uint32_t charHash) noexcept;

// Rotates / un-rotates one 64-bit half between raw CInventoryItem+0x20/+0x28 order and the 32-bit half-swapped
// script GUID order used by ENTITY::_GET_INFO_FOR_ITEM_ON_ENTITY (0x141079700) and INVENTORY::_SET_ITEM_FOR_ENTITY (0x1410FF7B0).
inline constexpr uint64_t unrotateScriptGuidHalf(uint64_t v) noexcept {
    return (v >> 32u) | (v << 32u);
}

inline constexpr uint64_t rotateScriptGuidHalf(uint64_t v) noexcept {
    return (v >> 32u) | (v << 32u);
}

// Resolves whether the target live vehicle already has an unreferenced StoredVehicleState matching
// [CEntity+0xF8] == StoredVehicleState+0x14 and itemKey == StoredVehicleState+0x18 (twin-safe).
// Fails closed (ambiguous=true) if >1 unreferenced entry matches.
StoredStateReuseDecision resolveLiveStoredVehicleStateV5(const VehicleInfoSnapshot& snap,
                                                         uint32_t liveVehicleKey);

// Park-first no-eviction guard for v5.0: fails closed if activeCharHash already owns a DIFFERENT
// active personal vehicle in vehicle_storage_personal (idempotent re-register of same instId is allowed).
bool checkActivePersonalOccupancyV5(const PersonalVehicleSlotState& tree,
                                    uint32_t activeCharHash,
                                    uint32_t targetVehInstId,
                                    std::string& reasonOut);

// Checks whether a non-zero vehicle instance ID already exists anywhere in propertyGarageNodes.
bool hasInstIdInPropertyTree(const VehicleInfoSnapshot& snap, uint32_t vehInstId) noexcept;

// Pure fail-closed v5 gate evaluators (called directly by beginRegistration/executeStep/tickFollowUp and unit-tested).
bool verifyMidFlightCharHashV5(bool queryOk,
                               uint32_t liveCharHash,
                               uint32_t expectedCharHash,
                               std::string& reasonOut);

bool evaluateReusedStoredStateUpgradeV5(uint32_t stateId,
                                        bool setDetailedOk,
                                        std::string& reasonOut);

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
                                    std::string& reasonOut);

bool canCompleteVehicleRegV5(const VehicleRegSession& session) noexcept;

// Mints a non-zero, non-exclusive 32-bit vehicle instance ID guaranteed not to collide with usedInstIds.
uint32_t mintUniqueVehicleInstId(uint64_t modelHash,
                                 uint64_t seedTick,
                                 const std::vector<uint32_t>& usedInstIds) noexcept;

// Builds the verified 13-word inline CInventoryVehicleItemData (+0x48) payload matching func_3A1A82:L150490-L150601
// and the verified native f_34/f_38 cross-wire (+0x34=radioStation, +0x38 byte=0x01).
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
    bool setTagGateFlag64 = false) noexcept;

// Resolves CInventory storage item hash (+0x00) from a 0x68-stride ItemDB row buffer by matching
// liveKey (+0x30) strictly on rows with class (+0x18) == kItemClassVehicle (0xDD245B9C).
uint32_t resolveVehicleStorageItemFromRows(const uint8_t* rows,
                                           uint32_t rowCount,
                                           uint32_t liveKey) noexcept;

// Selects the verified CInventory vehicle storage item hash strictly fail-closed:
// only accepts the class-filtered ItemDB (0x0ABB75A0) match; never falls back to unverified _GET_ITEM_VARIANT.
uint32_t selectVerifiedVehicleStorageItem(uint32_t itemDbStorageItem,
                                          uint32_t diagnosticItemVariant,
                                          const char*& sourceOut) noexcept;

// Non-destructive v4 slot selector (NEVER evicts an occupied slot, NEVER touches slotid_vehicle_1 / exclusive / garage):
// - Fails closed (returns 0, noDeclaredSlots=true) if declaredPersonalSlots has no modifiable slots.
// - Rejects exclusive fixed IDs or cars already stored in garage/exclusive/Lucia slots.
// - Reuses an existing modifiable personal slot ONLY on exact non-zero vehInstId match (never by itemHash alone).
// - Otherwise selects the first free declared modifiable slot.
// - Fails closed (returns 0) when all declared modifiable slots are occupied.
uint32_t choosePersonalVehicleTargetSlotV4(const PersonalVehicleSlotState& tree,
                                           const std::vector<uint32_t>& declaredPersonalSlots,
                                           uint32_t vehInstId,
                                           SlotSelectionResult& resultOut);

// Builds deduplicated (storageItemHash, defaultSlotHash) pairs following shared.cs:602889:
// captures any child resolving to slotid_trunk into resolvedTrunkItemOut (for per-model trunk parity),
// skips 0 / slotid_none (0xA1212100) / tracker slot (0x8C570222); first child per slot wins; cap 256.
std::vector<VehicleModSlotPair> buildStorageModSlotPairs(
    const std::vector<uint32_t>& storageItems,
    const std::function<bool(uint32_t, uint32_t&)>& resolveDefaultSlot,
    uint32_t* resolvedTrunkItemOut = nullptr);

uint32_t pickVehicleCatalogItem(uint32_t currentVehItem,
                                const std::vector<uint32_t>& itemDbCandidates,
                                uint64_t expectedModelHash,
                                const std::function<bool(uint32_t, uint64_t&)>& lookupModelFromItem);

VehicleRegStepPlan planVehicleRegStep(const PersonalVehicleSlotState& tree,
                                      const VehicleRegSession& session);

std::string formatVehicleRegReport(const VehicleRegSession& session);

bool writeVehicleRegFile(const std::filesystem::path& pluginDir,
                         const VehicleRegSession& session,
                         std::string& filenameOut);

// Experimental DevMode vehicle registration controller (strictly DevMode + Story Lock gated; zero hooks).
class GamePnsRegController;
struct GamePnsRegSession;

// Empty result means all witnesses required for this stage agree.
std::string checkForcedDestination(const VehicleRegSession& plan, const VehicleInfoSnapshot& live);
std::string checkForcedCommit(const VehicleRegSession& plan, const GamePnsRegSession& commit,
                              const VehicleInfoSnapshot& live);

class VehicleRegController {
public:
    explicit VehicleRegController(const vise_host_api_v1* rawHost,
                                  GamePnsRegController* manager = nullptr) noexcept;

    void ensureProbed() noexcept;
    bool isProbed() const noexcept { return probed_; }
    bool isBusy() const noexcept { return session_.active(); }
    const VehicleRegSession& session() const noexcept { return session_; }

    // Starts experimental registration for the player's currently occupied road vehicle.
    // Performs all eligibility, character, exclusive, ItemDB, and free-slot checks BEFORE mutating entity state.
    bool beginRegistration(const mm::TargetImageMatch& target,
                           const VehicleInfoSnapshot& beforeSnap,
                           uint64_t nowMs,
                           std::string& feedbackOut);

    // Advances any in-flight manager transaction and readback; returns true once finished (success or failure).
    bool tickFollowUp(const mm::TargetImageMatch& target,
                      uint64_t nowMs,
                      bool storyBlocked,
                      const std::function<VehicleInfoSnapshot()>& capture,
                      bool& completedOkOut,
                      std::string& feedbackOut);

    void attachAfterSnapshot(const VehicleInfoSnapshot& afterSnap) {
        session_.hasAfterSnap = true;
        session_.afterSnap    = afterSnap;
    }

    void cancel(const std::string& reason);

    // Narrow native wrappers (public for offline fake-host ABI tests).
    bool callSetVehicleIsStolen(const EntityHandle16& veh, bool stolen);
    bool callSetVehicleHasBeenOwned(const EntityHandle16& veh, bool owned);
    bool callAddVehicleToStoredStates(const EntityHandle16& veh, bool detailed, uint32_t& stateIdOut);
    bool callGetVehicleModelFromItem(uint32_t itemHash, uint64_t& modelOut);
    bool callGetVehicleModItemSlot(uint32_t modItemHash, uint32_t& slotOut);
    bool callGetCurrentVehicleItem(const EntityHandle16& veh, uint32_t& itemHashOut);
    bool callGetItemVariant(uint32_t vehItemHash, uint32_t& variantOut);
    bool callGetCurrentModItemInSlot(const EntityHandle16& veh, uint32_t slotHash, uint32_t& modItemOut);
    bool callRemoveModItemFromVehicle(const EntityHandle16& veh, uint32_t modItemHash);
    bool callSetVehicleNeedsToBeHotwired(const EntityHandle16& veh, bool needsHotwire);
    bool callItemDbGetDefaultItemSlot(uint32_t childItemHash, uint32_t parentItemHash, uint32_t& slotOut);
    bool callTrackVehiclePosition(const EntityHandle16& veh, bool track);
    bool callSetTransportConfigFlag(const EntityHandle16& veh, int32_t flagId, bool value);
    bool callSetDecorBoolIfRegistered(const EntityHandle16& veh, uint32_t decorHash, bool value, bool requireExisting);
    bool callSetDecorIntIfRegistered(const EntityHandle16& veh, uint32_t decorHash, int32_t value);
    bool callGetActiveCharHash(uint32_t& charHashOut);
    bool callIsBigVehicle(const EntityHandle16& veh, bool& isBigOut);
    bool callGetRadioState(const EntityHandle16& veh, bool& isOnOut, uint32_t& stationHashOut);
    bool callSetEntityOwner(const EntityHandle16& veh, const EntityHandle16& ownerPed);
    bool callSetDetailedStoredState(uint32_t stateId, bool detailed);
    bool callSetItemForEntity(uint32_t invId,
                              const EntityHandle16& veh,
                              uint64_t rawGuidLo,
                              uint64_t rawGuidHi);
    bool callGetEntityItemBinding(const EntityHandle16& veh,
                                  uint32_t& invIdOut,
                                  uint64_t& rawGuidLoOut,
                                  uint64_t& rawGuidHiOut);
    bool callVehicleHasTag(const EntityHandle16& veh, uint32_t tagHash, bool& hasOut);
    bool callComputeVehMetaTagGateFlag64(const EntityHandle16& veh, bool& setFlag64Out);
    std::vector<uint32_t> enumerateDeclaredItemSlots(uint32_t containerItemKey);

private:
    bool resolveExact(const char* name, uint64_t expectedHash) const noexcept;
    // Shared with standard registration so a VM fault latches both paths off.
    GamePnsRegController* manager_;

    vise::Host        host_;
    bool              probed_ = false;
    VehicleRegSession session_{};

    struct Caps {
        bool setIsStolen         = false;
        bool setHasBeenOwned     = false;
        bool addToStoredStates   = false;
        bool getModelFromItem    = false;
        bool getModItemSlot      = false;
        bool getCurrentVehItem   = false;
        bool getItemVariant      = false;
        bool getCurModInSlot     = false;
        bool removeModItem       = false;
        bool setNeedsHotwired    = false;
        bool getDefaultItemSlot  = false;
        bool trackVehPosition    = false;
        bool setTransportFlag    = false;
        bool decorIsRegistered   = false;
        bool decorExistOn        = false;
        bool decorSetBool        = false;
        bool decorSetInt         = false;
        bool playerGetIndex      = false;
        bool playerGetCharHash   = false;
        bool audioRadioIsOn      = false;
        bool audioRadioStation   = false;
        bool vehIsBigVehicle     = false;
        bool itemDbFilloutInfo   = false;
        bool itemDbSlotCount     = false;
        bool itemDbSlotInfo      = false;
        bool setEntityOwner      = false;
        bool setDetailedStoredState = false;
        bool setItemForEntity    = false;
        bool getInfoForItemEnt   = false;
        bool vehDoesHaveAnyTag   = false;
    } caps_{};
};

}  // namespace kuro
