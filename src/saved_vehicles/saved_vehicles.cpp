#include "saved_vehicles.h"

#include "kerosene_veh_data.h"
#include "kerosene_vmods.h"
#include "plate_compat.h"
#include "../vehicle_reg.h"

#include <windows.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_set>

namespace kuro::saved_veh {

namespace {

constexpr uint64_t kNatVehSetEngineOn = 0x3465D18749B305EBull;  // VEHICLE::SET_VEHICLE_ENGINE_ON

bool isFiniteVec3(const Vec3f& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

float distance3D(const Vec3f& a, const Vec3f& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

bool containsU32(const std::vector<uint32_t>& list, uint32_t h) noexcept {
    return std::find(list.begin(), list.end(), h) != list.end();
}

class LiveSavedVehicleOps final : public ISavedVehicleOps {
public:
    LiveSavedVehicleOps(const vise_host_api_v1* rawHost, const mm::TargetImageMatch& target) noexcept
        : host_(rawHost), target_(target) {}

    void ensureProbed() noexcept override {
        if (probed_) return;
        if (!host_.has_natives()) return;
        probed_ = true;

        caps_.playerPedId          = resolveExact("PLAYER::PLAYER_PED_ID", kNatVehPlayerPedId);
        caps_.getPedVehUsing       = resolveExact("PED::GET_VEHICLE_PED_IS_USING", kNatVehGetPedVehicleUsing);
        caps_.doesEntityExist      = resolveExact("ENTITY::DOES_ENTITY_EXIST", kNatVehDoesEntityExist);
        caps_.getEntityModel       = resolveExact("ENTITY::GET_ENTITY_MODEL", kNatVehGetEntityModel);
        caps_.getEntityCoords      = resolveExact("ENTITY::GET_ENTITY_COORDS", kNatVehGetEntityCoords);
        caps_.getEntityHeading     = resolveExact("ENTITY::GET_ENTITY_HEADING", kNatEntGetHeading);
        caps_.setAsMissionEntity   = resolveExact("ENTITY::SET_ENTITY_AS_MISSION_ENTITY", kNatEntSetAsMissionEntity);
        caps_.deleteEntityDeferred = resolveExact("ENTITY::_DELETE_ENTITY_DEFERRED", kNatEntDeleteDeferred);

        caps_.isModelValid         = resolveExact("STREAMING::IS_MODEL_VALID", kNatStreamIsModelValid);
        caps_.isModelAVehicle      = resolveExact("STREAMING::IS_MODEL_A_VEHICLE", kNatStreamIsModelAVehicle);
        caps_.requestModel         = resolveExact("STREAMING::REQUEST_MODEL", kNatStreamRequestModel);
        caps_.hasModelLoaded       = resolveExact("STREAMING::HAS_MODEL_LOADED", kNatStreamHasModelLoaded);
        caps_.setModelNoLongerNeed = resolveExact("STREAMING::SET_MODEL_AS_NO_LONGER_NEEDED", kNatStreamSetModelNoLongerNeed);
        caps_.reqCollisionAtCoord  = resolveExact("STREAMING::REQUEST_COLLISION_AT_COORD", kNatStreamRequestCollisionCoord);

        caps_.viseCreateVehicle    = resolveExact("VISE::_CREATE_VEHICLE", kNatViseCreateVehicle);
        caps_.getClosestVehicle    = resolveExact("VEHICLE::GET_CLOSEST_VEHICLE", kNatVehGetClosestVehicle);

        caps_.getCurrentModInSlot  = resolveExact("VEHICLE::_GET_CURRENT_MOD_ITEM_IN_SLOT_ON_VEHICLE", kNatVehGetCurrentModInSlot);
        caps_.addModItem           = resolveExact("VEHICLE::_ADD_MOD_ITEM_TO_VEHICLE", kNatVehAddModItem);
        caps_.removeModItem        = resolveExact("VEHICLE::_REMOVE_MOD_ITEM_FROM_VEHICLE", kNatVehRemoveModItem);
        caps_.applyPreset          = resolveExact("VEHICLE::_APPLY_VEHICLE_PRESET_BY_HASH", kNatVehApplyPresetByHash);
        caps_.possiblePresets      = resolveExact("VEHICLE::_GET_POSSIBLE_PRESETS_FOR_VEHICLE", kNatVehGetPossiblePresets);

        caps_.getDirtLevel         = resolveExact("VEHICLE::GET_VEHICLE_DIRT_LEVEL", kNatVehGetDirtLevel);
        caps_.setDirtLevel         = resolveExact("VEHICLE::SET_VEHICLE_DIRT_LEVEL", kNatVehSetDirtLevel);
        caps_.setVehicleEngineOn   = resolveExact("VEHICLE::SET_VEHICLE_ENGINE_ON", kNatVehSetEngineOn);
    }

    bool canCapture() const noexcept override {
        return probed_ && caps_.playerPedId && caps_.getPedVehUsing && caps_.doesEntityExist &&
               caps_.getEntityModel && (vmodsSupported() || caps_.getCurrentModInSlot);
    }

    bool canSpawn() const noexcept override {
        return probed_ && caps_.playerPedId && caps_.doesEntityExist && caps_.getEntityModel &&
               caps_.getEntityCoords && caps_.getEntityHeading && caps_.isModelValid &&
               caps_.isModelAVehicle && caps_.requestModel && caps_.hasModelLoaded &&
               caps_.setModelNoLongerNeed && caps_.viseCreateVehicle && caps_.getClosestVehicle &&
               caps_.setAsMissionEntity && caps_.addModItem && caps_.removeModItem;
    }

    bool vmodsSupported() const noexcept override {
        return vmodsAvailable(target_);
    }

    bool presetSupported() const noexcept override {
        return probed_ && caps_.applyPreset && caps_.possiblePresets;
    }

    bool plateTextSupported() const noexcept override {
        return plateCompatAvailable(target_);
    }

    bool getPlayerPed(EntityHandle16& pedOut) override {
        pedOut = {};
        if (!caps_.playerPedId) return false;
        vise::NativeCall c;
        if (host_.invoke_native(kNatVehPlayerPedId, c) != VISE_OK) return false;
        const auto h = c.return_handle(0u);
        pedOut = {h.lo, h.hi};
        return pedOut.valid();
    }

    bool getPedVehicle(const EntityHandle16& ped, EntityHandle16& vehOut) override {
        vehOut = {};
        if (!caps_.getPedVehUsing || !ped.valid()) return false;
        vise::NativeCall c;
        c.push_handle({ped.lo, ped.hi});
        c.push_bool(false);
        if (host_.invoke_native(kNatVehGetPedVehicleUsing, c) != VISE_OK) return false;
        const auto h = c.return_handle(0u);
        vehOut = {h.lo, h.hi};
        return vehOut.valid();
    }

    bool doesEntityExist(const EntityHandle16& ent) override {
        if (!caps_.doesEntityExist || !ent.valid()) return false;
        vise::NativeCall c;
        c.push_handle({ent.lo, ent.hi});
        if (host_.invoke_native(kNatVehDoesEntityExist, c) != VISE_OK) return false;
        return (c.return_u64(0u) & 0xFFull) != 0u;
    }

    bool getEntityModel(const EntityHandle16& ent, uint64_t& modelOut) override {
        modelOut = 0u;
        if (!caps_.getEntityModel || !ent.valid()) return false;
        vise::NativeCall c;
        c.push_handle({ent.lo, ent.hi});
        if (host_.invoke_native(kNatVehGetEntityModel, c) != VISE_OK) return false;
        modelOut = c.return_u64(0u);
        return modelOut != 0u;
    }

    bool getEntityCoords(const EntityHandle16& ent, Vec3f& coordsOut) override {
        coordsOut = {};
        if (!caps_.getEntityCoords || !ent.valid()) return false;
        vise::NativeCall c;
        c.push_handle({ent.lo, ent.hi});
        c.push_bool(true);
        if (host_.invoke_native(kNatVehGetEntityCoords, c) != VISE_OK) return false;
        const auto v = c.return_vec3(0u);
        coordsOut = {v.x, v.y, v.z};
        return isFiniteVec3(coordsOut);
    }

    bool getEntityHeading(const EntityHandle16& ent, float& headingRadOut) override {
        headingRadOut = 0.0f;
        if (!caps_.getEntityHeading || !ent.valid()) return false;
        vise::NativeCall c;
        c.push_handle({ent.lo, ent.hi});
        if (host_.invoke_native(kNatEntGetHeading, c) != VISE_OK) return false;
        headingRadOut = c.return_f32(0u);
        return std::isfinite(headingRadOut);
    }

    bool setEntityAsMissionEntity(const EntityHandle16& ent, bool p1, bool p2) override {
        if (!caps_.setAsMissionEntity || !ent.valid()) return false;
        vise::NativeCall c;
        c.push_handle({ent.lo, ent.hi});
        c.push_bool(p1);
        c.push_bool(p2);
        return host_.invoke_native(kNatEntSetAsMissionEntity, c) == VISE_OK;
    }

    bool deleteEntityDeferred(const EntityHandle16& ent) override {
        if (!caps_.deleteEntityDeferred || !ent.valid()) return false;
        vise::NativeCall c;
        c.push_handle({ent.lo, ent.hi});
        return host_.invoke_native(kNatEntDeleteDeferred, c) == VISE_OK;
    }

    bool isModelValidVehicle(uint64_t modelHash) override {
        if (!caps_.isModelValid || !caps_.isModelAVehicle || modelHash == 0u) return false;
        {
            vise::NativeCall c;
            c.push_u64(modelHash);
            if (host_.invoke_native(kNatStreamIsModelValid, c) != VISE_OK ||
                (c.return_u64(0u) & 0xFFull) == 0u) {
                return false;
            }
        }
        {
            vise::NativeCall c;
            c.push_u64(modelHash);
            if (host_.invoke_native(kNatStreamIsModelAVehicle, c) != VISE_OK ||
                (c.return_u64(0u) & 0xFFull) == 0u) {
                return false;
            }
        }
        return true;
    }

    bool requestModel(uint64_t modelHash) override {
        if (!caps_.requestModel || modelHash == 0u) return false;
        vise::NativeCall c;
        c.push_u64(modelHash);
        return host_.invoke_native(kNatStreamRequestModel, c) == VISE_OK;
    }

    bool hasModelLoaded(uint64_t modelHash) override {
        if (!caps_.hasModelLoaded || modelHash == 0u) return false;
        vise::NativeCall c;
        c.push_u64(modelHash);
        if (host_.invoke_native(kNatStreamHasModelLoaded, c) != VISE_OK) return false;
        return (c.return_u64(0u) & 0xFFull) != 0u;
    }

    bool setModelAsNoLongerNeeded(uint64_t modelHash) override {
        if (!caps_.setModelNoLongerNeed || modelHash == 0u) return false;
        vise::NativeCall c;
        c.push_u64(modelHash);
        return host_.invoke_native(kNatStreamSetModelNoLongerNeed, c) == VISE_OK;
    }

    bool requestCollisionAtCoord(Vec3f pos) override {
        if (!caps_.reqCollisionAtCoord || !isFiniteVec3(pos)) return false;
        vise::NativeCall c;
        c.push_vec3({pos.x, pos.y, pos.z});
        return host_.invoke_native(kNatStreamRequestCollisionCoord, c) == VISE_OK;
    }

    int32_t createVehicleQueued(uint64_t modelHash, Vec3f pos, float headingRad) override {
        if (!caps_.viseCreateVehicle || modelHash == 0u || !isFiniteVec3(pos) || !std::isfinite(headingRad)) {
            return -1;
        }
        const uint32_t xBits = std::bit_cast<uint32_t>(pos.x);
        const uint32_t yBits = std::bit_cast<uint32_t>(pos.y);
        const uint32_t zBits = std::bit_cast<uint32_t>(pos.z);
        const uint64_t xy    = static_cast<uint64_t>(xBits) | (static_cast<uint64_t>(yBits) << 32u);

        vise::NativeCall c;
        c.push_u64(modelHash);
        c.push_u64(xy);
        c.push_u64(static_cast<uint64_t>(zBits));
        c.push_f32(headingRad);
        if (host_.invoke_native(kNatViseCreateVehicle, c) != VISE_OK) return -1;
        return c.return_i32(0u);
    }

    bool getClosestVehicle(Vec3f pos, float radius, uint64_t modelHash, int32_t flags, EntityHandle16& vehOut) override {
        vehOut = {};
        if (!caps_.getClosestVehicle || !isFiniteVec3(pos)) return false;
        vise::NativeCall c;
        c.push_vec3({pos.x, pos.y, pos.z});
        c.push_f32(radius);
        c.push_u64(modelHash);
        c.push_i32(flags);
        if (host_.invoke_native(kNatVehGetClosestVehicle, c) != VISE_OK) return false;
        const auto h = c.return_handle(0u);
        vehOut = {h.lo, h.hi};
        return vehOut.valid();
    }

    bool inspectVehicleKitAndSlots(const EntityHandle16& veh,
                                   uint32_t& kitOut,
                                   std::vector<uint32_t>& slotListOut) override {
        kitOut = 0u;
        slotListOut.clear();
        VModInfo info{};
        if (!vmodsInspect(target_, veh, info)) return false;
        kitOut = vmodsReadKit(target_, info);
        return vmodsReadSlotList(target_, info, slotListOut) && !slotListOut.empty();
    }

    int64_t readSlotItem(const EntityHandle16& veh, uint32_t slotHash) override {
        if (!veh.valid() || slotHash == 0u) return -1;
        VModInfo info{};
        uint32_t item = 0u;
        if (vmodsInspect(target_, veh, info) && vmodsReadSlot(target_, info, slotHash, item)) {
            return static_cast<int64_t>(item);
        }
        if (!caps_.getCurrentModInSlot) return -1;
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        c.push_u64(static_cast<uint64_t>(slotHash));
        if (host_.invoke_native(kNatVehGetCurrentModInSlot, c) != VISE_OK) return -1;
        const uint32_t r = static_cast<uint32_t>(c.return_u64(0u) & 0xFFFFFFFFull);
        return r == slotHash ? -1 : static_cast<int64_t>(r);
    }

    bool readFittedParts(const EntityHandle16& veh, std::vector<uint32_t>& partHashesOut) override {
        partHashesOut.clear();
        VModInfo info{};
        std::vector<VModPart> parts;
        if (!vmodsInspect(target_, veh, info) || !vmodsReadParts(target_, info, parts)) return false;
        std::unordered_set<uint32_t> seen;
        partHashesOut.reserve(parts.size());
        for (const VModPart& p : parts) {
            if (p.hash != 0u && seen.insert(p.hash).second) {
                partHashesOut.push_back(p.hash);
            }
        }
        return true;
    }

    bool addModItemNative(const EntityHandle16& veh, uint32_t itemHash) override {
        if (!caps_.addModItem || !veh.valid() || itemHash == 0u) return false;
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        c.push_u64(static_cast<uint64_t>(itemHash));
        c.push_bool(false);
        return host_.invoke_native(kNatVehAddModItem, c) == VISE_OK;
    }

    bool removeModItemNative(const EntityHandle16& veh, uint32_t itemHash) override {
        if (!caps_.removeModItem || !veh.valid() || itemHash == 0u) return false;
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        c.push_u64(static_cast<uint64_t>(itemHash));
        return host_.invoke_native(kNatVehRemoveModItem, c) == VISE_OK;
    }

    int addPartsGameDirect(const EntityHandle16& veh, const std::vector<uint32_t>& itemHashes) override {
        if (!veh.valid() || itemHashes.empty()) return 0;
        VModInfo info{};
        if (!vmodsInspect(target_, veh, info) || info.compC1E == 0u) return 0;
        std::vector<uint64_t> defs(itemHashes.size(), 0u);
        if (!vmodsFindItems(target_, itemHashes.data(), static_cast<int>(itemHashes.size()), defs.data())) {
            return 0;
        }
        int added = 0;
        for (uint64_t d : defs) {
            if (d != 0u && vmodsAddPart(target_, info, d)) ++added;
        }
        return added;
    }

    bool applyPresetByHash(const EntityHandle16& veh, uint32_t presetHash) override {
        if (!caps_.applyPreset || !veh.valid() || presetHash == 0u) return false;
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        c.push_u64(static_cast<uint64_t>(presetHash));
        return host_.invoke_native(kNatVehApplyPresetByHash, c) == VISE_OK;
    }

    bool readPlateText(const EntityHandle16& veh, std::string& plateTextOut) override {
        return readVehiclePlateText(target_, veh, plateTextOut);
    }

    bool writePlateText(const EntityHandle16& veh, std::string_view plateText) override {
        return writeVehiclePlateText(target_, veh, plateText, nullptr);
    }

    bool getDirtLevel(const EntityHandle16& veh, float& dirtOut) override {
        dirtOut = -1.0f;
        if (!caps_.getDirtLevel || !veh.valid()) return false;
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        if (host_.invoke_native(kNatVehGetDirtLevel, c) != VISE_OK) return false;
        const float f = c.return_f32(0u);
        if (!std::isfinite(f)) return false;
        dirtOut = clampUnitFloat(f, 0.0f);
        return true;
    }

    bool setDirtLevel(const EntityHandle16& veh, float dirt) override {
        if (!caps_.setDirtLevel || !veh.valid() || !std::isfinite(dirt)) return false;
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        c.push_f32(dirt);
        return host_.invoke_native(kNatVehSetDirtLevel, c) == VISE_OK;
    }

    bool setVehicleEngineOn(const EntityHandle16& veh, bool value, bool instantly, bool disableAutoStart) override {
        if (!caps_.setVehicleEngineOn || !veh.valid()) return false;
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        c.push_bool(value);
        c.push_bool(instantly);
        c.push_bool(disableAutoStart);
        return host_.invoke_native(kNatVehSetEngineOn, c) == VISE_OK;
    }

private:
    bool resolveExact(const char* name, uint64_t expectedHash) const noexcept {
        uint64_t id = 0u;
        return host_.resolve_native_name(name, &id) == VISE_OK && id == expectedHash;
    }

    vise::Host           host_;
    mm::TargetImageMatch target_{};
    bool                 probed_ = false;
    struct Caps {
        bool playerPedId          = false;
        bool getPedVehUsing       = false;
        bool doesEntityExist      = false;
        bool getEntityModel       = false;
        bool getEntityCoords      = false;
        bool getEntityHeading     = false;
        bool setAsMissionEntity   = false;
        bool deleteEntityDeferred = false;
        bool isModelValid         = false;
        bool isModelAVehicle      = false;
        bool requestModel         = false;
        bool hasModelLoaded       = false;
        bool setModelNoLongerNeed = false;
        bool reqCollisionAtCoord  = false;
        bool viseCreateVehicle    = false;
        bool getClosestVehicle    = false;
        bool getCurrentModInSlot  = false;
        bool addModItem           = false;
        bool removeModItem        = false;
        bool applyPreset          = false;
        bool possiblePresets      = false;
        bool getDirtLevel         = false;
        bool setDirtLevel         = false;
        bool setVehicleEngineOn   = false;
    } caps_{};
};

}  // namespace

std::unique_ptr<ISavedVehicleOps> makeLiveSavedVehicleOps(const vise_host_api_v1* rawHost,
                                                          const mm::TargetImageMatch& target) {
    return std::make_unique<LiveSavedVehicleOps>(rawHost, target);
}

bool SavedVehicleController::isPlayerInVehicle() {
    ops_.ensureProbed();
    if (!ops_.canCapture()) return false;
    EntityHandle16 ped{};
    EntityHandle16 veh{};
    if (!ops_.getPlayerPed(ped) || !ops_.getPedVehicle(ped, veh)) return false;
    return ops_.doesEntityExist(veh);
}

bool SavedVehicleController::currentVehicleModelHash(uint64_t& modelHashOut) {
    modelHashOut = 0u;
    ops_.ensureProbed();
    if (!ops_.canCapture()) return false;
    EntityHandle16 ped{};
    EntityHandle16 veh{};
    if (!ops_.getPlayerPed(ped) || !ops_.getPedVehicle(ped, veh) || !ops_.doesEntityExist(veh)) return false;
    return ops_.getEntityModel(veh, modelHashOut) && modelHashOut != 0u;
}

bool SavedVehicleController::captureCurrentVehicle(std::string_view name,
                                                   SavedVehicleEntry& outEntry,
                                                   std::string& errorOut) {
    outEntry = {};
    errorOut.clear();
    ops_.ensureProbed();
    if (!ops_.canCapture()) {
        errorOut = "Saved vehicle capture natives unavailable";
        return false;
    }

    EntityHandle16 ped{};
    EntityHandle16 veh{};
    if (!ops_.getPlayerPed(ped) || !ops_.getPedVehicle(ped, veh) || !ops_.doesEntityExist(veh)) {
        errorOut = "Get in the vehicle you want to save first";
        return false;
    }

    uint64_t modelHash = 0u;
    if (!ops_.getEntityModel(veh, modelHash) || modelHash == 0u) {
        errorOut = "Could not read current vehicle model";
        return false;
    }

    const VehicleModelInfo* modelInfo = findVehicleModelInfo(modelHash);

    SavedVehicleEntry entry{};
    entry.modelHash = modelHash;
    entry.modelName = modelInfo ? std::string(modelInfo->model) : formatModelHash64(modelHash);
    entry.name      = sanitizeSavedName(name);
    if (entry.name.empty()) {
        const std::string suggestedBase = modelInfo ? std::string(modelInfo->displayName) : entry.modelName;
        entry.name = store_.generateUniqueAutoName(suggestedBase);
    }

    // Kerosene 1:1 capture:
    // 1. Read the car's mod kit and its exact slot list from CVehicleModComponent (0x03816DB0).
    //    Fallback off 1.0.2.1: iterate Kerosene's 196 known slots and keep only filled ones.
    std::vector<uint32_t> slotList;
    const bool fromGame = ops_.inspectVehicleKitAndSlots(veh, entry.kit, slotList) && !slotList.empty();
    if (!fromGame) {
        slotList.assign(kKnownModSlots.begin(), kKnownModSlots.end());
    }
    for (uint32_t s : slotList) {
        if (entry.slots.size() >= kMaxSavedSlotsPerCar) break;
        const int64_t item = ops_.readSlotItem(veh, s);
        if (item < 0) continue;
        if (item == 0 && !fromGame) continue;
        entry.slots.push_back({s, static_cast<uint32_t>(item)});
    }

    // 2. Read every fitted item definition hash (CVehicleModComponent +0x304/+0x308) for loose parts outside slots.
    std::vector<uint32_t> fittedParts;
    if (ops_.readFittedParts(veh, fittedParts)) {
        if (fittedParts.size() > kMaxSavedPartsPerCar) fittedParts.resize(kMaxSavedPartsPerCar);
        entry.parts = std::move(fittedParts);
    }

    // 3. Dirt & optional plate text.
    float dirt = -1.0f;
    entry.dirt = ops_.getDirtLevel(veh, dirt) ? dirt : -1.0f;

    std::string rawPlate;
    if (ops_.plateTextSupported() && ops_.readPlateText(veh, rawPlate)) {
        entry.plateText = sanitizePlateText(rawPlate);
    }

    if (!validateSavedVehicleEntry(entry, errorOut)) return false;

    outEntry = std::move(entry);
    return true;
}

bool SavedVehicleController::saveCurrentVehicleAutoNamed(std::string& savedNameOut,
                                                         std::string& feedbackOut) {
    savedNameOut.clear();
    if (!store_.isWritable()) {
        feedbackOut = store_.lastError().empty()
            ? "Saved vehicle file is unreadable; existing file preserved"
            : store_.lastError();
        return false;
    }
    SavedVehicleEntry entry;
    std::string err;
    if (!captureCurrentVehicle("", entry, err)) {
        feedbackOut = err;
        return false;
    }
    const std::string chosenName = entry.name;
    const std::size_t slotCnt    = entry.slots.size();
    const std::size_t partCnt    = entry.parts.size();
    if (!store_.put(std::move(entry), false, err)) {
        feedbackOut = err.empty() ? "Could not save vehicle" : err;
        return false;
    }
    savedNameOut = chosenName;
    feedbackOut  = "Saved " + chosenName + " (" + std::to_string(slotCnt) + " slots, " +
                   std::to_string(partCnt) + " parts 1:1)";
    return true;
}

bool SavedVehicleController::beginCaptureForNamePrompt(std::string& suggestedNameOut,
                                                       std::string& feedbackOut) {
    suggestedNameOut.clear();
    feedbackOut.clear();
    if (!store_.isWritable()) {
        feedbackOut = store_.lastError().empty()
            ? "Saved vehicle file is unreadable; existing file preserved"
            : store_.lastError();
        return false;
    }
    if (static_cast<int>(store_.entries().size()) >= store_.slotCount()) {
        feedbackOut = "All " + std::to_string(store_.slotCount()) + " slots are full (Add More Slots or delete one)";
        return false;
    }
    SavedVehicleEntry captured;
    std::string err;
    if (!captureCurrentVehicle("", captured, err)) {
        feedbackOut = err;
        return false;
    }
    suggestedNameOut   = captured.name;
    pendingCapture_    = std::move(captured);
    hasPendingCapture_ = true;
    feedbackOut        = "Captured 1:1 (" + std::to_string(pendingCapture_.slots.size()) + " slots, " +
                         std::to_string(pendingCapture_.parts.size()) + " parts); pick a name & Confirm Save";
    return true;
}

bool SavedVehicleController::commitPendingCaptureWithName(std::string_view chosenName,
                                                          std::string& savedNameOut,
                                                          std::string& feedbackOut) {
    savedNameOut.clear();
    feedbackOut.clear();
    if (!hasPendingCapture_) {
        feedbackOut = "No captured vehicle pending save";
        return false;
    }
    if (!store_.isWritable()) {
        feedbackOut = store_.lastError().empty()
            ? "Saved vehicle file is unreadable; existing file preserved"
            : store_.lastError();
        return false;
    }
    const std::string cleanName = sanitizeSavedName(chosenName);
    if (cleanName.empty()) {
        feedbackOut = "Vehicle name cannot be empty";
        return false;
    }
    SavedVehicleEntry toSave = pendingCapture_;
    toSave.name = cleanName;
    const std::size_t slotCnt = toSave.slots.size();
    const std::size_t partCnt = toSave.parts.size();
    std::string err;
    if (!store_.put(std::move(toSave), false, err)) {
        feedbackOut = err.empty() ? "Could not save vehicle" : err;
        return false;
    }
    hasPendingCapture_ = false;
    pendingCapture_    = {};
    savedNameOut       = cleanName;
    feedbackOut        = "Saved " + cleanName + " (" + std::to_string(slotCnt) + " slots, " +
                         std::to_string(partCnt) + " parts 1:1)";
    return true;
}

void SavedVehicleController::cancelPendingCapture() noexcept {
    hasPendingCapture_ = false;
    pendingCapture_    = {};
}

bool SavedVehicleController::renameSavedVehicle(std::string_view oldName,
                                                std::string_view newName,
                                                std::string& finalNameOut,
                                                std::string& feedbackOut) {
    finalNameOut.clear();
    feedbackOut.clear();
    if (!store_.isWritable()) {
        feedbackOut = store_.lastError().empty()
            ? "Saved vehicle file is unreadable; existing file preserved"
            : store_.lastError();
        return false;
    }
    const std::string cleanNew = sanitizeSavedName(newName);
    if (cleanNew.empty()) {
        feedbackOut = "New vehicle name cannot be empty";
        return false;
    }
    std::string err;
    if (!store_.rename(oldName, cleanNew, err)) {
        feedbackOut = err.empty() ? "Could not rename saved vehicle" : err;
        return false;
    }
    finalNameOut = cleanNew;
    feedbackOut  = "Renamed saved vehicle to: " + cleanNew;
    return true;
}

bool SavedVehicleController::overwriteSavedVehicle(std::string_view existingName,
                                                   std::string& feedbackOut) {
    if (!store_.isWritable()) {
        feedbackOut = store_.lastError().empty()
            ? "Saved vehicle file is unreadable; existing file preserved"
            : store_.lastError();
        return false;
    }
    const auto* existing = store_.findByNameInsensitive(existingName);
    if (!existing) {
        feedbackOut = "Saved vehicle no longer exists";
        return false;
    }
    const std::string canonicalName = existing->name;
    SavedVehicleEntry entry;
    std::string err;
    if (!captureCurrentVehicle(canonicalName, entry, err)) {
        feedbackOut = err;
        return false;
    }
    const std::size_t slotCnt = entry.slots.size();
    const std::size_t partCnt = entry.parts.size();
    if (!store_.put(std::move(entry), true, err)) {
        feedbackOut = err.empty() ? "Could not overwrite saved vehicle" : err;
        return false;
    }
    feedbackOut = "Overwrote " + canonicalName + " (" + std::to_string(slotCnt) + " slots, " +
                  std::to_string(partCnt) + " parts 1:1)";
    return true;
}

bool SavedVehicleController::deleteSavedVehicle(std::string_view existingName,
                                                std::string& feedbackOut) {
    if (!store_.isWritable()) {
        feedbackOut = store_.lastError().empty()
            ? "Saved vehicle file is unreadable; existing file preserved"
            : store_.lastError();
        return false;
    }
    std::string err;
    if (!store_.remove(existingName, err)) {
        feedbackOut = err.empty() ? "Could not delete saved vehicle" : err;
        return false;
    }
    feedbackOut = "Deleted saved vehicle: " + std::string(existingName);
    return true;
}

bool SavedVehicleController::addMoreSlots(std::string& feedbackOut) {
    int newCount = store_.slotCount();
    std::string err;
    if (!store_.addMoreSlots(newCount, err)) {
        feedbackOut = err.empty() ? "Could not add more slots" : err;
        return false;
    }
    feedbackOut = std::to_string(newCount) + " Saved Vehicle slots";
    return true;
}

void SavedVehicleController::releaseModelOnce() noexcept {
    if (spawn_.modelRequested && !spawn_.modelReleased && spawn_.saved.modelHash != 0u) {
        ops_.setModelAsNoLongerNeeded(spawn_.saved.modelHash);
        spawn_.modelReleased = true;
    }
}

void SavedVehicleController::discardUnfinishedSpawnEntity() noexcept {
    if (!spawn_.applyToExisting &&
        spawn_.targetVeh.valid() &&
        !(spawn_.anchorVeh.valid() && spawn_.targetVeh == spawn_.anchorVeh) &&
        ops_.doesEntityExist(spawn_.targetVeh)) {
        ops_.setEntityAsMissionEntity(spawn_.targetVeh, true, true);
        ops_.deleteEntityDeferred(spawn_.targetVeh);
    }
    spawn_.targetVeh = {};
}

void SavedVehicleController::finalizeAndApplyExtras(const EntityHandle16& veh) {
    const auto& saved = spawn_.saved;
    if (saved.dirt >= 0.0f && std::isfinite(saved.dirt)) {
        if (!ops_.setDirtLevel(veh, clampUnitFloat(saved.dirt, 0.0f))) {
            spawn_.partialFailure = true;
        }
    }
    if (!saved.plateText.empty()) {
        if (!ops_.plateTextSupported() || !ops_.writePlateText(veh, saved.plateText)) {
            spawn_.partialFailure = true;
        }
    }
    if (!spawn_.applyToExisting) {
        (void)ops_.setVehicleEngineOn(veh, true, true, false);
    }
}

bool SavedVehicleController::hasPreExistingSameModelNearSpawn(const Vec3f& pos,
                                                              uint64_t modelHash,
                                                              const EntityHandle16& excludeAnchorVeh) {
    for (const int32_t flags : {70, 127}) {
        EntityHandle16 cand{};
        if (ops_.getClosestVehicle(pos, kPreCheckRadiusM, modelHash, flags, cand) &&
            ops_.doesEntityExist(cand)) {
            if (!(excludeAnchorVeh.valid() && cand == excludeAnchorVeh)) {
                return true;
            }
            EntityHandle16 inner{};
            if (ops_.getClosestVehicle(pos, kRecoverMaxDistM, modelHash, flags, inner) &&
                ops_.doesEntityExist(inner)) {
                return true;
            }
        }
    }
    return false;
}

bool SavedVehicleController::startSpawn(std::string_view name,
                                        bool storyBlocked,
                                        uint64_t nowMs,
                                        std::string& feedbackOut) {
    ops_.ensureProbed();
    if (storyBlocked) {
        feedbackOut = "Story Lock blocks spawning during missions/cutscenes";
        return false;
    }
    if (spawn_.active()) {
        feedbackOut = "Vehicle spawn/restore already in progress";
        return false;
    }
    if (!ops_.canSpawn()) {
        feedbackOut = "VISE vehicle creator unavailable";
        return false;
    }
    const auto* found = store_.findByNameInsensitive(name);
    if (!found) {
        feedbackOut = "Saved vehicle no longer exists";
        return false;
    }
    if (!ops_.isModelValidVehicle(found->modelHash)) {
        feedbackOut = "Invalid vehicle model: " + found->name;
        return false;
    }

    EntityHandle16 ped{};
    if (!ops_.getPlayerPed(ped) || !ops_.doesEntityExist(ped)) {
        feedbackOut = "Player ped unavailable";
        return false;
    }
    EntityHandle16 curVeh{};
    const bool inVeh = ops_.getPedVehicle(ped, curVeh) && ops_.doesEntityExist(curVeh);
    const EntityHandle16 anchor = inVeh ? curVeh : ped;

    Vec3f anchorPos{};
    float headingRad = 0.0f;
    if (!ops_.getEntityCoords(anchor, anchorPos) || !ops_.getEntityHeading(anchor, headingRad)) {
        feedbackOut = "Could not read spawn position";
        return false;
    }

    const Vec3f spawnPos = computeSpawnPosition(anchorPos, headingRad, inVeh);
    const EntityHandle16 anchorVeh = inVeh ? curVeh : EntityHandle16{};

    if (hasPreExistingSameModelNearSpawn(spawnPos, found->modelHash, anchorVeh)) {
        feedbackOut = "Spawn location ambiguous; move to a clear area and retry";
        return false;
    }

    spawn_.reset();
    spawn_.phase            = SpawnPhase::WaitingModel;
    spawn_.applyToExisting  = false;
    spawn_.saved            = *found;
    spawn_.ownerPed         = ped;
    spawn_.anchorVeh        = anchorVeh;
    spawn_.spawnPos         = spawnPos;
    spawn_.spawnHeadingRad  = headingRad;
    spawn_.phaseStartedAtMs = nowMs;
    spawn_.lastActionAtMs   = nowMs;
    spawn_.createBackoffMs  = kCreateRetryMinMs;
    spawn_.modelRequested   = true;
    spawn_.modelReleased    = false;

    ops_.requestModel(spawn_.saved.modelHash);
    ops_.requestCollisionAtCoord(spawn_.spawnPos);
    feedbackOut = "Loading " + spawn_.saved.name + "...";
    return true;
}

bool SavedVehicleController::startApplyToCurrent(std::string_view name,
                                                 bool storyBlocked,
                                                 uint64_t nowMs,
                                                 std::string& feedbackOut) {
    ops_.ensureProbed();
    if (storyBlocked) {
        feedbackOut = "Story Lock blocks applying saved parts during missions/cutscenes";
        return false;
    }
    if (spawn_.active()) {
        feedbackOut = "Vehicle spawn/restore already in progress";
        return false;
    }
    const auto* found = store_.findByNameInsensitive(name);
    if (!found) {
        feedbackOut = "Saved vehicle no longer exists";
        return false;
    }
    EntityHandle16 ped{};
    EntityHandle16 curVeh{};
    if (!ops_.getPlayerPed(ped) || !ops_.getPedVehicle(ped, curVeh) || !ops_.doesEntityExist(curVeh)) {
        feedbackOut = "Get in a vehicle first";
        return false;
    }
    uint64_t curModel = 0u;
    if (!ops_.getEntityModel(curVeh, curModel) || curModel != found->modelHash) {
        feedbackOut = found->name + " is another model: spawn it instead";
        return false;
    }

    spawn_.reset();
    spawn_.phase            = SpawnPhase::ApplyingPreset;
    spawn_.applyToExisting  = true;
    spawn_.saved            = *found;
    spawn_.ownerPed         = ped;
    spawn_.anchorVeh        = curVeh;
    spawn_.targetVeh        = curVeh;
    spawn_.phaseStartedAtMs = nowMs;
    spawn_.lastActionAtMs   = nowMs;
    feedbackOut             = "Applying " + spawn_.saved.name + " to current vehicle...";
    return true;
}

void SavedVehicleController::cancel(const std::string&, bool unloading) {
    if (!spawn_.active()) return;
    if (unloading) {
        spawn_.reset();
        return;
    }
    discardUnfinishedSpawnEntity();
    releaseModelOnce();
    spawn_.reset();
}

bool SavedVehicleController::tick(uint64_t nowMs,
                                  bool storyBlocked,
                                  bool& succeededOut,
                                  std::string& feedbackOut) {
    succeededOut = false;
    feedbackOut.clear();
    if (!spawn_.active()) return false;

    auto finishFail = [&](std::string msg, bool deleteUnfinished) -> bool {
        if (deleteUnfinished) discardUnfinishedSpawnEntity();
        releaseModelOnce();
        spawn_.reset();
        succeededOut = false;
        feedbackOut  = std::move(msg);
        return true;
    };

    if (storyBlocked) {
        return finishFail(spawn_.applyToExisting ? "Apply cancelled: Story Lock active"
                                                 : "Spawn cancelled: Story Lock active",
                          true);
    }

    EntityHandle16 currentPed{};
    if (!ops_.getPlayerPed(currentPed) || currentPed != spawn_.ownerPed) {
        return finishFail("Vehicle restore cancelled: player ped changed", true);
    }

    const uint64_t elapsedMs = (nowMs >= spawn_.phaseStartedAtMs) ? (nowMs - spawn_.phaseStartedAtMs) : 0u;

    switch (spawn_.phase) {
    case SpawnPhase::Idle:
        return false;

    case SpawnPhase::WaitingModel: {
        if (ops_.hasModelLoaded(spawn_.saved.modelHash)) {
            spawn_.phase            = SpawnPhase::WaitingCreate;
            spawn_.phaseStartedAtMs = nowMs;
            spawn_.lastActionAtMs   = 0u;
            spawn_.createBackoffMs  = kCreateRetryMinMs;
            return false;
        }
        if (elapsedMs >= kModelTimeoutMs) {
            return finishFail("Timed out loading vehicle model: " + spawn_.saved.name, false);
        }
        if (nowMs >= spawn_.lastActionAtMs + kModelReRequestMs) {
            ops_.requestModel(spawn_.saved.modelHash);
            ops_.requestCollisionAtCoord(spawn_.spawnPos);
            spawn_.lastActionAtMs = nowMs;
        }
        return false;
    }

    case SpawnPhase::WaitingCreate: {
        if (spawn_.lastActionAtMs != 0u && nowMs < spawn_.lastActionAtMs + spawn_.createBackoffMs) {
            if (elapsedMs >= kModelTimeoutMs) {
                return finishFail("Timed out waiting for VISE vehicle creator", false);
            }
            return false;
        }
        if (hasPreExistingSameModelNearSpawn(spawn_.spawnPos, spawn_.saved.modelHash, spawn_.anchorVeh)) {
            return finishFail("Spawn location ambiguous; move to a clear area and retry", false);
        }
        const int32_t rc = ops_.createVehicleQueued(spawn_.saved.modelHash, spawn_.spawnPos, spawn_.spawnHeadingRad);
        if (rc == 1) {
            spawn_.phase            = SpawnPhase::RecoveringEntity;
            spawn_.phaseStartedAtMs = nowMs;
            spawn_.lastActionAtMs   = 0u;
            return false;
        }
        if (rc == 0) {
            if (elapsedMs >= kModelTimeoutMs) {
                return finishFail("VISE vehicle creator stayed busy", false);
            }
            spawn_.lastActionAtMs  = nowMs;
            spawn_.createBackoffMs = std::min(spawn_.createBackoffMs * 2u, kCreateRetryMaxMs);
            return false;
        }
        return finishFail("VISE vehicle creator refused spawn", false);
    }

    case SpawnPhase::RecoveringEntity: {
        if (spawn_.lastActionAtMs != 0u && nowMs < spawn_.lastActionAtMs + kRecoverPollMs) {
            return false;
        }
        spawn_.lastActionAtMs = nowMs;

        bool sawAnchorOnly = false;
        for (const int32_t flags : {70, 127}) {
            EntityHandle16 cand{};
            if (!ops_.getClosestVehicle(spawn_.spawnPos, kRecoverMaxDistM, spawn_.saved.modelHash, flags, cand)) {
                continue;
            }
            if (!ops_.doesEntityExist(cand)) continue;
            uint64_t candModel = 0u;
            Vec3f candPos{};
            if (!ops_.getEntityModel(cand, candModel) || candModel != spawn_.saved.modelHash) continue;
            if (!ops_.getEntityCoords(cand, candPos) ||
                distance3D(candPos, spawn_.spawnPos) > kRecoverMaxDistM) {
                continue;
            }
            if (spawn_.anchorVeh.valid() && cand == spawn_.anchorVeh) {
                sawAnchorOnly = true;
                continue;
            }
            spawn_.targetVeh        = cand;
            ops_.setEntityAsMissionEntity(cand, true, true);
            spawn_.phase            = SpawnPhase::SettlingModkit;
            spawn_.phaseStartedAtMs = nowMs;
            spawn_.settleTicks      = 0u;
            return false;
        }

        if (elapsedMs >= kRecoverTimeoutMs) {
            if (sawAnchorOnly) {
                return finishFail("Spawn location ambiguous; move to a clear area and retry", false);
            }
            return finishFail("Timed out locating spawned vehicle", false);
        }
        return false;
    }

    case SpawnPhase::SettlingModkit: {
        if (!ops_.doesEntityExist(spawn_.targetVeh)) {
            return finishFail("Spawned vehicle disappeared before customization", false);
        }
        if (++spawn_.settleTicks < kModkitSettleTicks) {
            return false;
        }
        spawn_.phase            = SpawnPhase::ApplyingPreset;
        spawn_.phaseStartedAtMs = nowMs;
        spawn_.settleTicks      = 0u;
        return false;
    }

    case SpawnPhase::ApplyingPreset: {
        if (!ops_.doesEntityExist(spawn_.targetVeh)) {
            return finishFail("Vehicle disappeared before kit restore", false);
        }
        uint32_t kitNow = 0u;
        std::vector<uint32_t> dummySlots;
        (void)ops_.inspectVehicleKitAndSlots(spawn_.targetVeh, kitNow, dummySlots);

        uint32_t preset = spawn_.saved.preset;
        if (preset == 0u && spawn_.saved.kit != 0u && kitNow != 0u && kitNow != spawn_.saved.kit) {
            preset = findFirstPresetForKit(spawn_.saved.modelHash, spawn_.saved.kit);
        }
        if (preset != 0u && ops_.presetSupported()) {
            spawn_.appliedPreset = preset;
            spawn_.partsBeforePreset.clear();
            const bool bodyless = isBodylessPreset(preset);
            if (bodyless) {
                (void)ops_.readFittedParts(spawn_.targetVeh, spawn_.partsBeforePreset);
            }
            if (ops_.applyPresetByHash(spawn_.targetVeh, preset)) {
                spawn_.settleTicks      = 0u;
                spawn_.phaseStartedAtMs = nowMs;
                spawn_.phase            = (bodyless && !spawn_.partsBeforePreset.empty())
                                              ? SpawnPhase::WaitingBodylessPreset
                                              : SpawnPhase::SettlingPreset;
                return false;
            }
            spawn_.partialFailure = true;
        }
        spawn_.slotCursor       = 0u;
        spawn_.pendingFits.clear();
        spawn_.phase            = SpawnPhase::FittingSlots;
        spawn_.phaseStartedAtMs = nowMs;
        return false;
    }

    case SpawnPhase::WaitingBodylessPreset: {
        if (!ops_.doesEntityExist(spawn_.targetVeh)) {
            return finishFail("Vehicle disappeared during preset apply", false);
        }
        std::vector<uint32_t> nowParts;
        bool changed = false;
        if (ops_.readFittedParts(spawn_.targetVeh, nowParts)) {
            for (uint32_t p : spawn_.partsBeforePreset) {
                if (!containsU32(nowParts, p)) { changed = true; break; }
            }
            if (!changed) {
                for (uint32_t p : nowParts) {
                    if (!containsU32(spawn_.partsBeforePreset, p)) { changed = true; break; }
                }
            }
        }
        if (!changed && ++spawn_.settleTicks < kBodylessMaxWaitTicks) {
            return false;
        }
        if (changed) {
            std::vector<uint32_t> restoreBody;
            for (uint32_t p : spawn_.partsBeforePreset) {
                if (!containsU32(nowParts, p) && shouldKeepBodyPart(spawn_.appliedPreset, p)) {
                    restoreBody.push_back(p);
                }
            }
            if (!restoreBody.empty()) {
                (void)ops_.addPartsGameDirect(spawn_.targetVeh, restoreBody);
            }
        }
        spawn_.settleTicks      = 0u;
        spawn_.phase            = SpawnPhase::SettlingPreset;
        spawn_.phaseStartedAtMs = nowMs;
        return false;
    }

    case SpawnPhase::SettlingPreset: {
        if (!ops_.doesEntityExist(spawn_.targetVeh)) {
            return finishFail("Vehicle disappeared while settling preset", false);
        }
        if (++spawn_.settleTicks < kPresetSettleTicks) {
            return false;
        }
        spawn_.slotCursor       = 0u;
        spawn_.pendingFits.clear();
        spawn_.phase            = SpawnPhase::FittingSlots;
        spawn_.phaseStartedAtMs = nowMs;
        return false;
    }

    case SpawnPhase::FittingSlots: {
        if (!ops_.doesEntityExist(spawn_.targetVeh)) {
            return finishFail("Vehicle disappeared during slot restore", false);
        }
        const std::size_t totalSlots = spawn_.saved.slots.size();
        if (spawn_.slotCursor < totalSlots) {
            const std::size_t end = std::min(spawn_.slotCursor + kSlotsPerTickBatch, totalSlots);
            for (; spawn_.slotCursor < end; ++spawn_.slotCursor) {
                const SavedSlotPair& kv = spawn_.saved.slots[spawn_.slotCursor];
                if (kv.slot == 0u) continue;
                const int64_t cur = ops_.readSlotItem(spawn_.targetVeh, kv.slot);
                if (cur == static_cast<int64_t>(kv.item)) continue;
                if (cur > 0) {
                    (void)ops_.removeModItemNative(spawn_.targetVeh, static_cast<uint32_t>(cur));
                }
                if (kv.item != 0u) {
                    (void)ops_.addModItemNative(spawn_.targetVeh, kv.item);
                }
                ++spawn_.slotsAttempted;
                spawn_.pendingFits.push_back({
                    kv.slot,
                    kv.item,
                    nowMs + kSlotVerifyDelayMs,
                    kv.item == 0u,  // empty removal does not need addPart fallback
                    false,
                    false,
                });
            }
            spawn_.phaseStartedAtMs = nowMs;
            return false;
        }
        spawn_.phase            = SpawnPhase::VerifyingSlots;
        spawn_.phaseStartedAtMs = nowMs;
        return false;
    }

    case SpawnPhase::VerifyingSlots: {
        if (!ops_.doesEntityExist(spawn_.targetVeh)) {
            return finishFail("Vehicle disappeared during slot verification", false);
        }
        bool anyRemaining = false;
        for (PendingSlotFit& pf : spawn_.pendingFits) {
            if (pf.done) continue;
            if (nowMs < pf.checkAtMs) {
                anyRemaining = true;
                continue;
            }
            const int64_t got = ops_.readSlotItem(spawn_.targetVeh, pf.slot);
            const bool took = (pf.wantItem != 0u) ? (got == static_cast<int64_t>(pf.wantItem)) : (got <= 0);
            if (!took && pf.wantItem != 0u && !pf.retriedGameAdd) {
                // Kerosene's vshop::tick fallback: native refused a non-kit/paint part -> use kit-free game addPart!
                pf.retriedGameAdd = true;
                const std::vector<uint32_t> one{pf.wantItem};
                if (ops_.addPartsGameDirect(spawn_.targetVeh, one) > 0) {
                    pf.checkAtMs = nowMs + kSlotVerifyDelayMs;
                    anyRemaining = true;
                    continue;
                }
            }
            pf.done = true;
            pf.took = took;
            if (took) ++spawn_.slotsTook;
            else spawn_.partialFailure = true;
        }
        if (anyRemaining) return false;

        spawn_.phase            = SpawnPhase::AddingLooseParts;
        spawn_.phaseStartedAtMs = nowMs;
        return false;
    }

    case SpawnPhase::AddingLooseParts: {
        if (!ops_.doesEntityExist(spawn_.targetVeh)) {
            return finishFail("Vehicle disappeared during loose parts restore", false);
        }
        // Kerosene Step 3: parts outside slots (e.g., police lightbars) added via vmods::findItems + addPart.
        if (!spawn_.saved.parts.empty()) {
            std::vector<uint32_t> nowParts;
            if (ops_.readFittedParts(spawn_.targetVeh, nowParts)) {
                std::vector<uint32_t> missing;
                for (uint32_t p : spawn_.saved.parts) {
                    if (p == 0u || containsU32(nowParts, p)) continue;
                    bool inSlot = false;
                    for (const SavedSlotPair& kv : spawn_.saved.slots) {
                        if (kv.item == p) { inSlot = true; break; }
                    }
                    if (!inSlot && !containsU32(missing, p)) {
                        missing.push_back(p);
                    }
                }
                if (!missing.empty()) {
                    spawn_.loosePartsAdded = ops_.addPartsGameDirect(spawn_.targetVeh, missing);
                    if (spawn_.loosePartsAdded < static_cast<int>(missing.size())) {
                        spawn_.partialFailure = true;
                    }
                }
            }
        }

        finalizeAndApplyExtras(spawn_.targetVeh);

        const std::string vehName    = spawn_.saved.name;
        const bool        wasApply   = spawn_.applyToExisting;
        const int         attempted  = spawn_.slotsAttempted;
        const int         took       = spawn_.slotsTook;
        const int         looseAdded = spawn_.loosePartsAdded;
        const bool        partial    = spawn_.partialFailure;

        releaseModelOnce();
        spawn_.reset();
        succeededOut = true;

        std::string verb = wasApply ? "Applied " : "Spawned ";
        std::string msg  = verb + vehName;
        if (attempted > 0 || looseAdded > 0) {
            msg += " (" + std::to_string(took) + "/" + std::to_string(attempted) + " slots";
            if (looseAdded > 0) msg += ", +" + std::to_string(looseAdded) + " loose parts";
            if (partial) msg += "; partial restore - some items/extras failed";
            msg += ")";
        } else if (partial) {
            msg += " (partial restore - some items/extras failed)";
        }
        feedbackOut = std::move(msg);
        return true;
    }
    }

    return false;
}

}  // namespace kuro::saved_veh
