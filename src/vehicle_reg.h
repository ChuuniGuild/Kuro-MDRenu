#pragma once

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
inline constexpr uint64_t kNatEntSetAsMissionEntity       = 0xF7D1A79123E63D77ull;  // ENTITY::SET_ENTITY_AS_MISSION_ENTITY
inline constexpr uint64_t kNatVehAddToStoredStates        = 0xB06B500DCD937238ull;  // VEHICLE::_ADD_VEHICLE_TO_STORED_STATES
inline constexpr uint64_t kNatVehGetModelFromItem         = 0x745232A5EAF4CDBFull;  // VEHICLE::_GET_VEHICLE_MODEL_FROM_ITEM
inline constexpr uint64_t kNatVehGetModItemSlot           = 0xAC7E989CA0303B7Aull;  // VEHICLE::_GET_VEHICLE_MOD_ITEM_SLOT
inline constexpr uint64_t kNatVehGetCurrentVehicleItem    = 0xDE8970004F3DF5DEull;  // VEHICLE::_GET_CURRENT_VEHICLE_ITEM

inline constexpr uint64_t kVehicleRegTimeoutMs      = 6000u;
inline constexpr uint64_t kVehicleRegStepIntervalMs = 200u;
inline constexpr std::size_t kVehicleRegMaxMods     = 64u;

struct VehicleModSlotPair {
    uint32_t itemHash  = 0u;
    uint32_t slotHash  = 0u;
    bool     submitted = false;
    uint32_t txId      = 0xFFFFFFFFu;
};

enum class VehicleRegPhase : uint8_t {
    Idle = 0,
    RemovingOldSlot0,
    AddingVehicle,
    AddingChildren,
    Completed,
    Failed,
};

struct VehicleRegSession {
    VehicleRegPhase                 phase               = VehicleRegPhase::Idle;
    uint64_t                        startedAtMs         = 0u;
    uint64_t                        lastStepAtMs        = 0u;
    EntityHandle16                  vehHandle{};
    uint64_t                        modelHash           = 0u;
    int32_t                         vehClass            = -1;
    uint32_t                        currentVehItem      = 0u;
    std::vector<uint32_t>           itemDbCandidates{};
    uint32_t                        targetItemHash      = 0u;
    uint32_t                        storedStateId       = 0u;
    bool                            setStolenOk         = false;
    bool                            setOwnedOk          = false;
    bool                            setMissionOk        = false;
    bool                            removeSubmitted     = false;
    uint32_t                        removedOldItemHash  = 0u;
    uint32_t                        removeTxId          = 0xFFFFFFFFu;
    bool                            addVehSubmitted     = false;
    uint32_t                        addVehTxId          = 0xFFFFFFFFu;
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

    bool active() const noexcept {
        return phase == VehicleRegPhase::RemovingOldSlot0 ||
               phase == VehicleRegPhase::AddingVehicle ||
               phase == VehicleRegPhase::AddingChildren;
    }

    void reset() noexcept { *this = {}; }
};

struct VehicleRegStepPlan {
    bool                 submitRemoveOldSlot0  = false;
    uint32_t             oldSlot0ItemHash      = 0u;
    bool                 submitAddVehicle      = false;
    bool                 submitAddTrunk        = false;
    std::vector<size_t>  submitModIndices{};
    bool                 finished              = false;
    bool                 failed                = false;
    std::string          reason{};
};

// Pure helpers (host-independent and unit-tested offline).
bool isSupportedRoadVehicleClass(int32_t vehClass) noexcept;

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
class VehicleRegController {
public:
    explicit VehicleRegController(const vise_host_api_v1* rawHost) noexcept;

    void ensureProbed() noexcept;
    bool isProbed() const noexcept { return probed_; }
    bool isBusy() const noexcept { return session_.active(); }
    const VehicleRegSession& session() const noexcept { return session_; }

    // Starts experimental registration for the player's currently occupied road vehicle.
    // Returns true if accepted (completed synchronously or queued for async CInventory follow-up).
    bool beginRegistration(const mm::TargetImageMatch& target,
                           const VehicleInfoSnapshot& beforeSnap,
                           uint64_t nowMs,
                           std::string& feedbackOut);

    // Advances any in-flight multi-phase CInventory registration; returns true once finished (success or failure).
    bool tickFollowUp(const mm::TargetImageMatch& target,
                      uint64_t nowMs,
                      bool storyBlocked,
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
    bool callSetEntityAsMissionEntity(const EntityHandle16& veh, bool scriptHost, bool clearOnUnload);
    bool callAddVehicleToStoredStates(const EntityHandle16& veh, bool detailed, uint32_t& stateIdOut);
    bool callGetVehicleModelFromItem(uint32_t itemHash, uint64_t& modelOut);
    bool callGetVehicleModItemSlot(uint32_t modItemHash, uint32_t& slotOut);
    bool callGetCurrentVehicleItem(const EntityHandle16& veh, uint32_t& itemHashOut);

private:
    bool resolveExact(const char* name, uint64_t expectedHash) const noexcept;
    void executeStep(const mm::TargetImageMatch& target, uint64_t nowMs, bool& completedOut);

    vise::Host        host_;
    bool              probed_ = false;
    VehicleRegSession session_{};

    struct Caps {
        bool setIsStolen        = false;
        bool setHasBeenOwned    = false;
        bool setMissionEntity   = false;
        bool addToStoredStates  = false;
        bool getModelFromItem   = false;
        bool getModItemSlot     = false;
        bool getCurrentVehItem  = false;
    } caps_{};
};

}  // namespace kuro
