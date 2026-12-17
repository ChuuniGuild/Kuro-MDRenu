#pragma once

// Kuro MDRenu Saved Vehicles subsystem — separate mod-side vehicle garage store and async spawner.
// Data schema and batched appearance-restore pattern adapted from VISE v0.6.2
// (plugins/vise-menu/src/garage_store.* and garage_menu.cpp), Copyright (c) 2026 letilav0,
// under the MIT License (see LICENSE-VISE.txt).
//
// Invariant: NEVER touches game registration, stored-state registry, ownership, GUIDs, or save files.

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "../../sdk/vise/vise.hpp"
#include "../target_image.h"
#include "../vehicle_diag.h"

namespace kuro::saved_veh {

// 22 verified Americas 1.0.2.1 stock native hashes (from profiles/natives.1.0.2.1.json):
inline constexpr uint64_t kNatEntGetHeading               = 0x91D0AAF83DCF226Aull;  // ENTITY::GET_ENTITY_HEADING
inline constexpr uint64_t kNatEntSetAsMissionEntity       = 0xF7D1A79123E63D77ull;  // ENTITY::SET_ENTITY_AS_MISSION_ENTITY
inline constexpr uint64_t kNatEntDeleteDeferred           = 0x18DF83E9A16B15F6ull;  // ENTITY::_DELETE_ENTITY_DEFERRED
inline constexpr uint64_t kNatStreamRequestModel          = 0x9DB903CF05D701C5ull;  // STREAMING::REQUEST_MODEL
inline constexpr uint64_t kNatStreamHasModelLoaded        = 0x622A2E49ED7C4747ull;  // STREAMING::HAS_MODEL_LOADED
inline constexpr uint64_t kNatStreamSetModelNoLongerNeed  = 0xD742B065B5269106ull;  // STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED
inline constexpr uint64_t kNatStreamIsModelValid          = 0xF848F103C6D37271ull;  // STREAMING::IS_MODEL_VALID
inline constexpr uint64_t kNatStreamIsModelAVehicle       = 0xD21824F5CAB09D98ull;  // STREAMING::IS_MODEL_A_VEHICLE
inline constexpr uint64_t kNatStreamRequestCollisionCoord = 0x9D5FCC36F5C8DF0Eull;  // STREAMING::REQUEST_COLLISION_AT_COORD
inline constexpr uint64_t kNatVehAddModItem               = 0xF8D9720AB9633C40ull;  // VEHICLE::_ADD_MOD_ITEM_TO_VEHICLE
inline constexpr uint64_t kNatVehIsModInstalled           = 0x2A3EF9B7C56C783Aull;  // VEHICLE::_IS_MOD_INSTALLED_ON_VEHICLE
inline constexpr uint64_t kNatVehGetDirtLevel             = 0x08DEC77710F86AAAull;  // VEHICLE::GET_VEHICLE_DIRT_LEVEL
inline constexpr uint64_t kNatVehSetDirtLevel             = 0x116EA2F58A73CB9Full;  // VEHICLE::SET_VEHICLE_DIRT_LEVEL
inline constexpr uint64_t kNatVehGetInteriorDirtLevel     = 0x5F025CB9FDEB6D7Dull;  // VEHICLE::_GET_INTERIOR_DIRT_LEVEL
inline constexpr uint64_t kNatVehSetInteriorDirtLevel     = 0x5575CDEB38C8B5A0ull;  // VEHICLE::_SET_INTERIOR_DIRT_LEVEL
inline constexpr uint64_t kNatVehGetPetrolTankHealth      = 0x92AF6741E1A564CAull;  // VEHICLE::GET_VEHICLE_PETROL_TANK_HEALTH
inline constexpr uint64_t kNatVehSetPetrolTankHealth      = 0x1C4136B3954D6E71ull;  // VEHICLE::SET_VEHICLE_PETROL_TANK_HEALTH
inline constexpr uint64_t kNatVehSetEngineHealth          = 0x74B9AB107423A466ull;  // VEHICLE::SET_VEHICLE_ENGINE_HEALTH
inline constexpr uint64_t kNatVehSetBodyHealth            = 0x0D73985FAA33551Bull;  // VEHICLE::SET_VEHICLE_BODY_HEALTH
inline constexpr uint64_t kNatVehGetLightsState           = 0x67AB7A0838693A63ull;  // VEHICLE::_GET_LIGHTS_STATE
inline constexpr uint64_t kNatVehGetLightsFlag            = 0x4D649D5A69C1BD17ull;  // VEHICLE::_GET_LIGHTS_FLAG
inline constexpr uint64_t kNatVehSetLightsState           = 0x322DBCF7D628E999ull;  // VEHICLE::_SET_LIGHTS_STATE

// Dynamically registered VISE host native (resolved by name "VISE::_CREATE_VEHICLE" with expected hash):
inline constexpr uint64_t kNatViseCreateVehicle           = 0x5649534543525631ull;

// Paint slot hashes (ItemDB / shop-item paint slots):
inline constexpr uint32_t kSlotPaintPrimary               = 0xFDB508CBu;
inline constexpr uint32_t kSlotPaintSecondary             = 0x96853611u;
inline constexpr uint32_t kSlotPaintPearlescent           = 0x32A87BF6u;
inline constexpr uint32_t kSlotPaintTertiary              = 0x5A3D8325u;

// Verified cosmetic light groups (brake & indicators intentionally excluded):
inline constexpr std::array<uint32_t, 5u> kCosmeticLightGroups = {
    0xC6A2C4F2u,  // Headlights
    0xE3A0BAC9u,  // Fullbeam
    0x3EDD8F5Cu,  // Aux / DRL
    0xBD3F844Bu,  // Interior
    0x5D24F2B3u,  // Taxi
};

inline constexpr std::size_t kMaxSavedVehicles    = 64u;
inline constexpr std::size_t kMaxSavedNameLen     = 64u;
inline constexpr std::size_t kMaxSavedMods        = 256u;
inline constexpr std::size_t kMaxSavedLights      = 64u;
inline constexpr std::size_t kMaxStoreFileBytes   = 2u * 1024u * 1024u;
inline constexpr std::size_t kModsPerTickBatch    = 8u;
inline constexpr uint32_t    kModkitSettleTicks   = 4u;
inline constexpr uint64_t    kModelTimeoutMs      = 20000u;
inline constexpr uint64_t    kModelReRequestMs    = 1000u;
inline constexpr uint64_t    kCreateRetryMinMs    = 150u;
inline constexpr uint64_t    kCreateRetryMaxMs    = 500u;
inline constexpr uint64_t    kRecoverTimeoutMs    = 20000u;
inline constexpr uint64_t    kRecoverPollMs       = 100u;
inline constexpr uint64_t    kRemovalDeadlineMs   = 3000u;
inline constexpr uint64_t    kVerifyDeadlineMs    = 4000u;
inline constexpr float       kSpawnOffsetInCarM   = 9.0f;
inline constexpr float       kSpawnOffsetOnFootM  = 6.0f;
inline constexpr float       kSpawnOffsetZM       = 1.0f;
inline constexpr float       kPreCheckRadiusM     = 8.0f;
inline constexpr float       kRecoverRadiusM      = 12.0f;
inline constexpr float       kRecoverMaxDistM     = 6.0f;

struct SavedLightState {
    uint32_t group = 0u;
    bool     on    = false;

    bool operator==(const SavedLightState&) const = default;
};

struct SavedVehicleEntry {
    std::string                  name{};
    uint64_t                     modelHash        = 0u;
    std::string                  modelName{};
    uint32_t                     primaryPaint     = 0u;
    uint32_t                     secondaryPaint   = 0u;
    uint32_t                     pearlescentPaint = 0u;
    uint32_t                     tertiaryPaint    = 0u;
    std::string                  plateText{};
    int32_t                      plateType        = 0;
    uint32_t                     plateStyle       = 0u;
    std::vector<uint32_t>        mods{};
    std::vector<SavedLightState> lights{};
    float                        dirt             = 0.0f;
    float                        interiorDirt     = 0.0f;
    float                        engineHealth     = 1.0f;
    float                        bodyHealth       = 1.0f;
    float                        tankHealth       = 1.0f;
};

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

// Pure helpers (unit-tested offline).
std::string sanitizeSavedName(std::string_view raw);
std::string formatModelHash64(uint64_t hash);
bool        parseModelHash64Hex(std::string_view text, uint64_t& hashOut) noexcept;
std::string toLowerAscii(std::string_view s);
float       clampUnitFloat(float v, float fallback) noexcept;
bool        validateSavedVehicleEntry(const SavedVehicleEntry& entry, std::string& errorOut);
Vec3f       computeSpawnPosition(Vec3f anchorPos, float anchorHeadingRad, bool inVehicle) noexcept;

// Separate Kuro vehicle store at <pluginDir>\KuroSavedVehicles\vehicles.json.
class SavedVehicleStore {
public:
    static std::filesystem::path storeFilePath(const std::filesystem::path& pluginDir);

    bool loadFromPluginDir(const std::filesystem::path& pluginDir, std::string& errorOut);
    bool loadFromFile(const std::filesystem::path& filePath, std::string& errorOut);

    bool isLoaded() const noexcept { return loaded_; }
    bool isWritable() const noexcept { return writable_; }
    const std::string& lastError() const noexcept { return lastError_; }
    const std::filesystem::path& filePath() const noexcept { return filePath_; }
    const std::vector<SavedVehicleEntry>& entries() const noexcept { return entries_; }

    const SavedVehicleEntry* findByNameInsensitive(std::string_view name) const noexcept;
    std::string              generateUniqueAutoName(std::string_view baseLabel) const;

    bool put(SavedVehicleEntry entry, bool overwrite, std::string& errorOut);
    bool rename(std::string_view oldName, std::string_view newName, std::string& errorOut);
    bool remove(std::string_view name, std::string& errorOut);

    static bool encodeJson(const std::vector<SavedVehicleEntry>& entries, std::string& outJson);
    static bool decodeJson(std::string_view jsonText,
                           std::vector<SavedVehicleEntry>& outEntries,
                           std::string& errorOut);

private:
    bool commitAtomic(const std::vector<SavedVehicleEntry>& candidate, std::string& errorOut);

    std::filesystem::path          filePath_{};
    bool                           loaded_   = false;
    bool                           writable_ = true;
    std::string                    lastError_{};
    std::vector<SavedVehicleEntry> entries_{};
};

// Narrow mockable interface for live native / plate operations.
class ISavedVehicleOps {
public:
    virtual ~ISavedVehicleOps() = default;

    virtual void ensureProbed() noexcept = 0;
    virtual bool canCapture() const noexcept = 0;
    virtual bool canSpawn() const noexcept = 0;
    virtual bool plateTextSupported() const noexcept = 0;

    virtual bool getPlayerPed(EntityHandle16& pedOut) = 0;
    virtual bool getPedVehicle(const EntityHandle16& ped, EntityHandle16& vehOut) = 0;
    virtual bool doesEntityExist(const EntityHandle16& ent) = 0;
    virtual bool getEntityModel(const EntityHandle16& ent, uint64_t& modelOut) = 0;
    virtual bool getEntityCoords(const EntityHandle16& ent, Vec3f& coordsOut) = 0;
    virtual bool getEntityHeading(const EntityHandle16& ent, float& headingRadOut) = 0;
    virtual bool setEntityAsMissionEntity(const EntityHandle16& ent, bool p1, bool p2) = 0;
    virtual bool deleteEntityDeferred(const EntityHandle16& ent) = 0;

    virtual bool isModelValidVehicle(uint64_t modelHash) = 0;
    virtual bool requestModel(uint64_t modelHash) = 0;
    virtual bool hasModelLoaded(uint64_t modelHash) = 0;
    virtual bool setModelAsNoLongerNeeded(uint64_t modelHash) = 0;
    virtual bool requestCollisionAtCoord(Vec3f pos) = 0;

    // Invokes VISE::_CREATE_VEHICLE: returns 1 (accepted), 0 (busy), -1 (refused/error).
    virtual int32_t createVehicleQueued(uint64_t modelHash, Vec3f pos, float headingRad) = 0;
    virtual bool    getClosestVehicle(Vec3f pos, float radius, uint64_t modelHash, int32_t flags, EntityHandle16& vehOut) = 0;

    virtual bool readModItems(const EntityHandle16& veh, std::vector<uint32_t>& modsOut) = 0;
    virtual bool getCurrentModInSlot(const EntityHandle16& veh, uint32_t slotHash, uint32_t& itemOut) = 0;
    virtual bool getModItemSlot(uint32_t itemHash, uint32_t& slotOut) = 0;
    virtual bool isModInstalled(const EntityHandle16& veh, uint32_t itemHash) = 0;
    virtual bool addModItem(const EntityHandle16& veh, uint32_t itemHash) = 0;
    virtual bool removeModItem(const EntityHandle16& veh, uint32_t itemHash) = 0;

    virtual bool getPlateType(const EntityHandle16& veh, int32_t& plateTypeOut) = 0;
    virtual bool readPlateText(const EntityHandle16& veh, std::string& plateTextOut) = 0;
    virtual bool writePlateText(const EntityHandle16& veh, std::string_view plateText) = 0;

    virtual bool getDirtLevel(const EntityHandle16& veh, float& dirtOut) = 0;
    virtual bool setDirtLevel(const EntityHandle16& veh, float dirt) = 0;
    virtual bool getInteriorDirtLevel(const EntityHandle16& veh, float& dirtOut) = 0;
    virtual bool setInteriorDirtLevel(const EntityHandle16& veh, float dirt) = 0;
    virtual bool getEngineHealth(const EntityHandle16& veh, float& healthOut) = 0;
    virtual bool setEngineHealth(const EntityHandle16& veh, float health) = 0;
    virtual bool getBodyHealth(const EntityHandle16& veh, float& healthOut) = 0;
    virtual bool setBodyHealth(const EntityHandle16& veh, float health) = 0;
    virtual bool getPetrolTankHealth(const EntityHandle16& veh, float& healthOut) = 0;
    virtual bool setPetrolTankHealth(const EntityHandle16& veh, float health) = 0;

    virtual bool getLightsState(const EntityHandle16& veh, uint32_t groupHash, bool& onOut) = 0;
    virtual bool getLightsFlag(const EntityHandle16& veh, uint32_t groupHash, bool& flagOut) = 0;
    virtual bool setLightsState(const EntityHandle16& veh, uint32_t groupHash, bool on) = 0;

    virtual bool setVehicleEngineOn(const EntityHandle16& veh, bool value, bool instantly, bool disableAutoStart) = 0;
};

std::unique_ptr<ISavedVehicleOps> makeLiveSavedVehicleOps(const vise_host_api_v1* rawHost,
                                                          const mm::TargetImageMatch& target);

enum class SpawnPhase : uint8_t {
    Idle = 0,
    WaitingModel,
    WaitingCreate,
    RecoveringEntity,
    SettlingModkit,
    RemovingMods,
    AddingMods,
    VerifyingMods,
};

struct SpawnRuntimeState {
    SpawnPhase            phase               = SpawnPhase::Idle;
    SavedVehicleEntry     saved{};
    EntityHandle16        ownerPed{};
    EntityHandle16        anchorVeh{};
    EntityHandle16        preExistingSameModel{};
    EntityHandle16        spawnedVeh{};
    Vec3f                 spawnPos{};
    float                 spawnHeadingRad     = 0.0f;
    uint64_t              phaseStartedAtMs    = 0u;
    uint64_t              lastActionAtMs      = 0u;
    uint64_t              createBackoffMs     = kCreateRetryMinMs;
    uint32_t              settleTicks         = 0u;
    bool                  modelRequested      = false;
    bool                  modelReleased       = false;
    std::vector<uint32_t> removals{};
    std::size_t           modCursor           = 0u;
    bool                  partialFailure      = false;

    bool active() const noexcept { return phase != SpawnPhase::Idle; }
    void reset() noexcept { *this = {}; }
};

class SavedVehicleController {
public:
    SavedVehicleController(SavedVehicleStore& store, ISavedVehicleOps& ops) noexcept
        : store_(store), ops_(ops) {}

    void ensureProbed() noexcept { ops_.ensureProbed(); }
    bool isBusy() const noexcept { return spawn_.active(); }
    SpawnPhase phase() const noexcept { return spawn_.phase; }
    const SpawnRuntimeState& spawnState() const noexcept { return spawn_; }
    bool canCapture() const noexcept { return ops_.canCapture(); }
    bool canSpawn() const noexcept { return ops_.canSpawn(); }
    bool plateTextSupported() const noexcept { return ops_.plateTextSupported(); }

    bool isPlayerInVehicle();
    bool captureCurrentVehicle(std::string_view name, SavedVehicleEntry& outEntry, std::string& errorOut);
    bool saveCurrentVehicleAutoNamed(std::string& savedNameOut, std::string& feedbackOut);
    bool beginCaptureForNamePrompt(std::string& suggestedNameOut, std::string& feedbackOut);
    bool commitPendingCaptureWithName(std::string_view chosenName,
                                      std::string& savedNameOut,
                                      std::string& feedbackOut);
    void cancelPendingCapture() noexcept;
    bool hasPendingCapture() const noexcept { return hasPendingCapture_; }
    bool renameSavedVehicle(std::string_view oldName,
                            std::string_view newName,
                            std::string& finalNameOut,
                            std::string& feedbackOut);
    bool overwriteSavedVehicle(std::string_view existingName, std::string& feedbackOut);
    bool deleteSavedVehicle(std::string_view existingName, std::string& feedbackOut);

    bool startSpawn(std::string_view name, bool storyBlocked, uint64_t nowMs, std::string& feedbackOut);
    // Advances async spawn state machine; returns true when a terminal completion/failure occurs.
    bool tick(uint64_t nowMs, bool storyBlocked, bool& succeededOut, std::string& feedbackOut);
    void cancel(const std::string& reason, bool unloading = false);

private:
    bool hasPreExistingSameModelNearSpawn(const Vec3f& pos,
                                          uint64_t modelHash,
                                          const EntityHandle16& excludeAnchorVeh);
    void releaseModelOnce() noexcept;
    void discardUnfinishedSpawnEntity() noexcept;
    void applyFinalExtras(const EntityHandle16& veh);

    SavedVehicleStore& store_;
    ISavedVehicleOps&  ops_;
    SpawnRuntimeState  spawn_{};
    bool               hasPendingCapture_ = false;
    SavedVehicleEntry  pendingCapture_{};
};

}  // namespace kuro::saved_veh
