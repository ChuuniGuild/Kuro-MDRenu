#pragma once

// Kuro MDRenu Saved Vehicles subsystem — upstream Kerosene v0.14.0 1:1 Saved Vehicles
// ported cleanly onto VISE (replaces the earlier VISE garage_store adaptation).
// Based on ACDevkit/Kerosene src/vehsaved.cpp, src/vehmods.cpp, src/vehpresets.cpp,
// and src/vehshop.cpp (MIT License; see LICENSE-KEROSENE.txt).
//
// Invariant: NEVER touches game registration, stored-state registry, ownership, GUIDs, or save files.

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

// Verified Americas 1.0.2.1 stock native hashes (from profiles/natives.1.0.2.1.json):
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
inline constexpr uint64_t kNatVehApplyPresetByHash        = 0x6641A3E95C5A9BCFull;  // VEHICLE::_APPLY_VEHICLE_PRESET_BY_HASH
inline constexpr uint64_t kNatVehGetPossiblePresets       = 0xC16C62D9131B10A7ull;  // VEHICLE::_GET_POSSIBLE_PRESETS_FOR_VEHICLE
inline constexpr uint64_t kNatVehGetDirtLevel             = 0x08DEC77710F86AAAull;  // VEHICLE::GET_VEHICLE_DIRT_LEVEL
inline constexpr uint64_t kNatVehSetDirtLevel             = 0x116EA2F58A73CB9Full;  // VEHICLE::SET_VEHICLE_DIRT_LEVEL

// Dynamically registered VISE host native (resolved by name "VISE::_CREATE_VEHICLE" with expected hash):
inline constexpr uint64_t kNatViseCreateVehicle           = 0x5649534543525631ull;

inline constexpr int         kStartSavedSlots     = 10;
inline constexpr int         kSlotStep            = 10;
inline constexpr int         kMaxSavedSlots       = 200;
inline constexpr std::size_t kMaxSavedNameLen     = 64u;
inline constexpr std::size_t kMaxSavedSlotsPerCar = 512u;
inline constexpr std::size_t kMaxSavedPartsPerCar = 1024u;
inline constexpr std::size_t kMaxStoreFileBytes   = 4u * 1024u * 1024u;
inline constexpr std::size_t kSlotsPerTickBatch   = 8u;
inline constexpr uint32_t    kModkitSettleTicks   = 4u;
inline constexpr uint32_t    kPresetSettleTicks   = 5u;
inline constexpr uint32_t    kBodylessMaxWaitTicks = 30u;
inline constexpr uint64_t    kSlotVerifyDelayMs   = 400u;
inline constexpr uint64_t    kModelTimeoutMs      = 20000u;
inline constexpr uint64_t    kModelReRequestMs    = 1000u;
inline constexpr uint64_t    kCreateRetryMinMs    = 150u;
inline constexpr uint64_t    kCreateRetryMaxMs    = 500u;
inline constexpr uint64_t    kRecoverTimeoutMs    = 20000u;
inline constexpr uint64_t    kRecoverPollMs       = 100u;
inline constexpr float       kSpawnOffsetInCarM   = 9.0f;
inline constexpr float       kSpawnOffsetOnFootM  = 6.0f;
inline constexpr float       kSpawnOffsetZM       = 1.0f;
inline constexpr float       kPreCheckRadiusM     = 8.0f;
inline constexpr float       kRecoverMaxDistM     = 6.0f;

struct SavedSlotPair {
    uint32_t slot = 0u;
    uint32_t item = 0u;  // 0 means slot is explicitly empty

    bool operator==(const SavedSlotPair&) const = default;
};

struct SavedVehicleEntry {
    int                        slotIndex = 0;  // 1..kMaxSavedSlots in vehicles_saved.ini
    std::string                name{};
    std::string                modelName{};    // e.g. "coquette4" or "0x..."
    uint64_t                   modelHash = 0u;
    uint32_t                   kit       = 0u;
    uint32_t                   preset    = 0u;
    float                      dirt      = -1.0f;  // < 0 means unknown/not set
    std::vector<SavedSlotPair> slots{};            // every slot (including slot:0 for empty)
    std::vector<uint32_t>      parts{};            // every fitted item definition hash (loose parts included)
    std::string                plateText{};        // optional 9th pipe field (preserved if supported)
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

// Kerosene 1:1 INI line encoder/decoder:
// slot.N = name|model|key|kit|preset|dirt|slot:part,...|part,...[|plateText]
std::string encodeKeroseneSavedLine(const SavedVehicleEntry& entry);
bool        decodeKeroseneSavedLine(std::string_view line, SavedVehicleEntry& outEntry, std::string& errorOut);

// Separate Kuro vehicle store at <pluginDir>\KuroSavedVehicles\vehicles_saved.ini (Kerosene 1:1 format).
class SavedVehicleStore {
public:
    static std::filesystem::path storeFilePath(const std::filesystem::path& pluginDir);

    bool loadFromPluginDir(const std::filesystem::path& pluginDir, std::string& errorOut);
    bool loadFromFile(const std::filesystem::path& filePath, std::string& errorOut);

    bool isLoaded() const noexcept { return loaded_; }
    bool isWritable() const noexcept { return writable_; }
    int  slotCount() const noexcept { return slotCount_; }
    const std::string& lastError() const noexcept { return lastError_; }
    const std::filesystem::path& filePath() const noexcept { return filePath_; }
    const std::vector<SavedVehicleEntry>& entries() const noexcept { return entries_; }

    const SavedVehicleEntry* findByNameInsensitive(std::string_view name) const noexcept;
    std::string              generateUniqueAutoName(std::string_view baseLabel) const;

    bool put(SavedVehicleEntry entry, bool overwrite, std::string& errorOut);
    bool rename(std::string_view oldName, std::string_view newName, std::string& errorOut);
    bool remove(std::string_view name, std::string& errorOut);
    bool addMoreSlots(int& newCountOut, std::string& errorOut);

    static bool encodeIni(int slotCount, const std::vector<SavedVehicleEntry>& entries, std::string& outIni);
    static bool decodeIni(std::string_view iniText,
                          int& outSlotCount,
                          std::vector<SavedVehicleEntry>& outEntries,
                          std::string& errorOut);

private:
    bool commitAtomic(int candidateCount,
                      const std::vector<SavedVehicleEntry>& candidateEntries,
                      std::string& errorOut);

    std::filesystem::path          filePath_{};
    bool                           loaded_    = false;
    bool                           writable_  = true;
    int                            slotCount_ = kStartSavedSlots;
    std::string                    lastError_{};
    std::vector<SavedVehicleEntry> entries_{};
};

// Narrow mockable interface for live native + Kerosene vmods/plate operations.
class ISavedVehicleOps {
public:
    virtual ~ISavedVehicleOps() = default;

    virtual void ensureProbed() noexcept = 0;
    virtual bool canCapture() const noexcept = 0;
    virtual bool canSpawn() const noexcept = 0;
    virtual bool vmodsSupported() const noexcept = 0;
    virtual bool presetSupported() const noexcept = 0;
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

    // Kerosene 1:1 mod-component inspection & kit-free part addition:
    virtual bool inspectVehicleKitAndSlots(const EntityHandle16& veh,
                                           uint32_t& kitOut,
                                           std::vector<uint32_t>& slotListOut) = 0;
    // Returns >= 0 for the current item hash (0 = empty), or -1 if unknown/unreadable.
    virtual int64_t readSlotItem(const EntityHandle16& veh, uint32_t slotHash) = 0;
    virtual bool readFittedParts(const EntityHandle16& veh, std::vector<uint32_t>& partHashesOut) = 0;
    virtual bool addModItemNative(const EntityHandle16& veh, uint32_t itemHash) = 0;
    virtual bool removeModItemNative(const EntityHandle16& veh, uint32_t itemHash) = 0;
    // Direct kit-check-free game addPart (0x03D1E560) via g_ModItemCatalog lookup.
    virtual int  addPartsGameDirect(const EntityHandle16& veh, const std::vector<uint32_t>& itemHashes) = 0;
    virtual bool applyPresetByHash(const EntityHandle16& veh, uint32_t presetHash) = 0;

    virtual bool readPlateText(const EntityHandle16& veh, std::string& plateTextOut) = 0;
    virtual bool writePlateText(const EntityHandle16& veh, std::string_view plateText) = 0;
    virtual bool getDirtLevel(const EntityHandle16& veh, float& dirtOut) = 0;
    virtual bool setDirtLevel(const EntityHandle16& veh, float dirt) = 0;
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
    ApplyingPreset,
    WaitingBodylessPreset,
    SettlingPreset,
    FittingSlots,
    VerifyingSlots,
    AddingLooseParts,
};

struct PendingSlotFit {
    uint32_t slot      = 0u;
    uint32_t wantItem  = 0u;
    uint64_t checkAtMs = 0u;
    bool     retriedGameAdd = false;
    bool     done      = false;
    bool     took      = false;
};

struct SpawnRuntimeState {
    SpawnPhase                  phase               = SpawnPhase::Idle;
    bool                        applyToExisting     = false;  // true = Put On This Vehicle; false = Spawn Vehicle
    SavedVehicleEntry           saved{};
    EntityHandle16              ownerPed{};
    EntityHandle16              anchorVeh{};
    EntityHandle16              targetVeh{};
    Vec3f                       spawnPos{};
    float                       spawnHeadingRad     = 0.0f;
    uint64_t                    phaseStartedAtMs    = 0u;
    uint64_t                    lastActionAtMs      = 0u;
    uint64_t                    createBackoffMs     = kCreateRetryMinMs;
    uint32_t                    settleTicks         = 0u;
    bool                        modelRequested      = false;
    bool                        modelReleased       = false;
    uint32_t                    appliedPreset       = 0u;
    std::vector<uint32_t>       partsBeforePreset{};
    std::size_t                 slotCursor          = 0u;
    std::vector<PendingSlotFit> pendingFits{};
    int                         slotsAttempted      = 0;
    int                         slotsTook           = 0;
    int                         loosePartsAdded     = 0;
    bool                        partialFailure      = false;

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
    bool vmodsSupported() const noexcept { return ops_.vmodsSupported(); }
    bool plateTextSupported() const noexcept { return ops_.plateTextSupported(); }

    bool isPlayerInVehicle();
    bool currentVehicleModelHash(uint64_t& modelHashOut);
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
    bool addMoreSlots(std::string& feedbackOut);

    bool startSpawn(std::string_view name, bool storyBlocked, uint64_t nowMs, std::string& feedbackOut);
    // Kerosene's "Put On This Vehicle": restores 1:1 kit/slots/loose parts onto the current same-model vehicle.
    bool startApplyToCurrent(std::string_view name, bool storyBlocked, uint64_t nowMs, std::string& feedbackOut);

    // Advances async spawn / restore state machine; returns true when a terminal completion/failure occurs.
    bool tick(uint64_t nowMs, bool storyBlocked, bool& succeededOut, std::string& feedbackOut);
    void cancel(const std::string& reason, bool unloading = false);

private:
    bool hasPreExistingSameModelNearSpawn(const Vec3f& pos,
                                          uint64_t modelHash,
                                          const EntityHandle16& excludeAnchorVeh);
    void releaseModelOnce() noexcept;
    void discardUnfinishedSpawnEntity() noexcept;
    void finalizeAndApplyExtras(const EntityHandle16& veh);

    SavedVehicleStore& store_;
    ISavedVehicleOps&  ops_;
    SpawnRuntimeState  spawn_{};
    bool               hasPendingCapture_ = false;
    SavedVehicleEntry  pendingCapture_{};
};

}  // namespace kuro::saved_veh
