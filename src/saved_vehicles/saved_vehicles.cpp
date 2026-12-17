#include "saved_vehicles.h"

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

bool containsMod(const std::vector<uint32_t>& mods, uint32_t hash) noexcept {
    return std::find(mods.begin(), mods.end(), hash) != mods.end();
}

bool isCosmeticLightGroup(uint32_t group) noexcept {
    return std::find(kCosmeticLightGroups.begin(), kCosmeticLightGroups.end(), group) !=
           kCosmeticLightGroups.end();
}

// POD-only SEH helper for reading VEHICLE::_GET_MOD_ITEMS_ON_VEHICLE script-array result.
// Verified 1.0.2.1 script-array layout: +0x08 u32 count, +0x10 u32 elemSize, +0x28 elements (low u32 = hash).
struct ScriptModArrayCopy {
    bool     ok       = false;
    bool     overflow = false;
    uint32_t count    = 0u;
    uint32_t items[kMaxSavedMods]{};
};

void readScriptModArrayPod(uintptr_t arrPtr, ScriptModArrayCopy& out) noexcept {
    out = {};
    if (arrPtr < 0x10000u) return;
    __try {
        uint32_t rawCount = 0u;
        uint32_t elemSize = 0u;
        std::memcpy(&rawCount, reinterpret_cast<const void*>(arrPtr + 0x08u), sizeof(rawCount));
        std::memcpy(&elemSize, reinterpret_cast<const void*>(arrPtr + 0x10u), sizeof(elemSize));
        if (elemSize < 4u || elemSize > 64u) return;
        if (rawCount > kMaxSavedMods) {
            out.overflow = true;
            return;
        }
        for (uint32_t i = 0u; i < rawCount; ++i) {
            uint32_t hash = 0u;
            std::memcpy(&hash,
                        reinterpret_cast<const void*>(arrPtr + 0x28u + static_cast<uintptr_t>(i) * elemSize),
                        sizeof(hash));
            out.items[i] = hash;
        }
        out.count = rawCount;
        out.ok    = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = {};
    }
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

        caps_.getModItems          = resolveExact("VEHICLE::_GET_MOD_ITEMS_ON_VEHICLE", kNatVehGetModItemsOnVehicle);
        caps_.getCurrentModInSlot  = resolveExact("VEHICLE::_GET_CURRENT_MOD_ITEM_IN_SLOT_ON_VEHICLE", kNatVehGetCurrentModInSlot);
        caps_.getModItemSlot       = resolveExact("VEHICLE::_GET_VEHICLE_MOD_ITEM_SLOT", kNatVehGetModItemSlot);
        caps_.isModInstalled       = resolveExact("VEHICLE::_IS_MOD_INSTALLED_ON_VEHICLE", kNatVehIsModInstalled);
        caps_.addModItem           = resolveExact("VEHICLE::_ADD_MOD_ITEM_TO_VEHICLE", kNatVehAddModItem);
        caps_.removeModItem        = resolveExact("VEHICLE::_REMOVE_MOD_ITEM_FROM_VEHICLE", kNatVehRemoveModItem);

        caps_.getPlateType         = resolveExact("VEHICLE::GET_VEHICLE_PLATE_TYPE", kNatVehGetPlateType);
        caps_.getDirtLevel         = resolveExact("VEHICLE::GET_VEHICLE_DIRT_LEVEL", kNatVehGetDirtLevel);
        caps_.setDirtLevel         = resolveExact("VEHICLE::SET_VEHICLE_DIRT_LEVEL", kNatVehSetDirtLevel);
        caps_.getInteriorDirt      = resolveExact("VEHICLE::_GET_INTERIOR_DIRT_LEVEL", kNatVehGetInteriorDirtLevel);
        caps_.setInteriorDirt      = resolveExact("VEHICLE::_SET_INTERIOR_DIRT_LEVEL", kNatVehSetInteriorDirtLevel);
        caps_.getEngineHealth      = resolveExact("VEHICLE::GET_VEHICLE_ENGINE_HEALTH", kNatVehGetEngineHealth);
        caps_.setEngineHealth      = resolveExact("VEHICLE::SET_VEHICLE_ENGINE_HEALTH", kNatVehSetEngineHealth);
        caps_.getBodyHealth        = resolveExact("VEHICLE::GET_VEHICLE_BODY_HEALTH", kNatVehGetBodyHealth);
        caps_.setBodyHealth        = resolveExact("VEHICLE::SET_VEHICLE_BODY_HEALTH", kNatVehSetBodyHealth);
        caps_.getTankHealth        = resolveExact("VEHICLE::GET_VEHICLE_PETROL_TANK_HEALTH", kNatVehGetPetrolTankHealth);
        caps_.setTankHealth        = resolveExact("VEHICLE::SET_VEHICLE_PETROL_TANK_HEALTH", kNatVehSetPetrolTankHealth);

        caps_.getLightsState       = resolveExact("VEHICLE::_GET_LIGHTS_STATE", kNatVehGetLightsState);
        caps_.getLightsFlag        = resolveExact("VEHICLE::_GET_LIGHTS_FLAG", kNatVehGetLightsFlag);
        caps_.setLightsState       = resolveExact("VEHICLE::_SET_LIGHTS_STATE", kNatVehSetLightsState);

        caps_.setVehicleEngineOn   = resolveExact("VEHICLE::SET_VEHICLE_ENGINE_ON", kNatVehSetEngineOn);
    }

    bool canCapture() const noexcept override {
        return probed_ && caps_.playerPedId && caps_.getPedVehUsing && caps_.doesEntityExist &&
               caps_.getEntityModel && caps_.getModItems;
    }

    bool canSpawn() const noexcept override {
        return probed_ && caps_.playerPedId && caps_.doesEntityExist && caps_.getEntityModel &&
               caps_.getEntityCoords && caps_.getEntityHeading && caps_.isModelValid &&
               caps_.isModelAVehicle && caps_.requestModel && caps_.hasModelLoaded &&
               caps_.setModelNoLongerNeed && caps_.viseCreateVehicle && caps_.getClosestVehicle &&
               caps_.setAsMissionEntity && caps_.getModItems && caps_.getModItemSlot &&
               caps_.isModInstalled && caps_.addModItem && caps_.removeModItem;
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

    bool readModItems(const EntityHandle16& veh, std::vector<uint32_t>& modsOut) override {
        modsOut.clear();
        if (!caps_.getModItems || !veh.valid()) return false;
        alignas(16) uint64_t outArrPtr = 0u;
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        c.push_u64(reinterpret_cast<uint64_t>(&outArrPtr));
        if (host_.invoke_native(kNatVehGetModItemsOnVehicle, c) != VISE_OK || outArrPtr == 0u) {
            return false;
        }
        ScriptModArrayCopy copy{};
        readScriptModArrayPod(static_cast<uintptr_t>(outArrPtr), copy);
        if (!copy.ok || copy.overflow) return false;
        std::unordered_set<uint32_t> seen;
        modsOut.reserve(copy.count);
        for (uint32_t i = 0u; i < copy.count; ++i) {
            const uint32_t h = copy.items[i];
            if (h != 0u && seen.insert(h).second) {
                modsOut.push_back(h);
            }
        }
        return true;
    }

    bool getCurrentModInSlot(const EntityHandle16& veh, uint32_t slotHash, uint32_t& itemOut) override {
        itemOut = 0u;
        if (!caps_.getCurrentModInSlot || !veh.valid()) return false;
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        c.push_u64(static_cast<uint64_t>(slotHash));
        if (host_.invoke_native(kNatVehGetCurrentModInSlot, c) != VISE_OK) return false;
        itemOut = static_cast<uint32_t>(c.return_u64(0u) & 0xFFFFFFFFull);
        return true;
    }

    bool getModItemSlot(uint32_t itemHash, uint32_t& slotOut) override {
        slotOut = 0xFFFFFFFFu;
        if (!caps_.getModItemSlot || itemHash == 0u) return false;
        vise::NativeCall c;
        c.push_u64(static_cast<uint64_t>(itemHash));
        if (host_.invoke_native(kNatVehGetModItemSlot, c) != VISE_OK) return false;
        slotOut = static_cast<uint32_t>(c.return_u64(0u) & 0xFFFFFFFFull);
        return true;
    }

    bool isModInstalled(const EntityHandle16& veh, uint32_t itemHash) override {
        if (!caps_.isModInstalled || !veh.valid() || itemHash == 0u) return false;
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        c.push_u64(static_cast<uint64_t>(itemHash));
        if (host_.invoke_native(kNatVehIsModInstalled, c) != VISE_OK) return false;
        return (c.return_u64(0u) & 0xFFull) != 0u;
    }

    bool addModItem(const EntityHandle16& veh, uint32_t itemHash) override {
        if (!caps_.addModItem || !veh.valid() || itemHash == 0u) return false;
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        c.push_u64(static_cast<uint64_t>(itemHash));
        c.push_bool(false);
        return host_.invoke_native(kNatVehAddModItem, c) == VISE_OK;
    }

    bool removeModItem(const EntityHandle16& veh, uint32_t itemHash) override {
        if (!caps_.removeModItem || !veh.valid() || itemHash == 0u) return false;
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        c.push_u64(static_cast<uint64_t>(itemHash));
        return host_.invoke_native(kNatVehRemoveModItem, c) == VISE_OK;
    }

    bool getPlateType(const EntityHandle16& veh, int32_t& plateTypeOut) override {
        plateTypeOut = 0;
        if (!caps_.getPlateType || !veh.valid()) return false;
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        if (host_.invoke_native(kNatVehGetPlateType, c) != VISE_OK) return false;
        plateTypeOut = c.return_i32(0u);
        return true;
    }

    bool readPlateText(const EntityHandle16& veh, std::string& plateTextOut) override {
        return readVehiclePlateText(target_, veh, plateTextOut);
    }

    bool writePlateText(const EntityHandle16& veh, std::string_view plateText) override {
        return writeVehiclePlateText(target_, veh, plateText, nullptr);
    }

    bool getDirtLevel(const EntityHandle16& veh, float& dirtOut) override {
        return invokeGetFloat(caps_.getDirtLevel, kNatVehGetDirtLevel, veh, dirtOut);
    }
    bool setDirtLevel(const EntityHandle16& veh, float dirt) override {
        return invokeSetFloat(caps_.setDirtLevel, kNatVehSetDirtLevel, veh, dirt);
    }
    bool getInteriorDirtLevel(const EntityHandle16& veh, float& dirtOut) override {
        return invokeGetFloat(caps_.getInteriorDirt, kNatVehGetInteriorDirtLevel, veh, dirtOut);
    }
    bool setInteriorDirtLevel(const EntityHandle16& veh, float dirt) override {
        return invokeSetFloat(caps_.setInteriorDirt, kNatVehSetInteriorDirtLevel, veh, dirt);
    }
    bool getEngineHealth(const EntityHandle16& veh, float& healthOut) override {
        return invokeGetFloat(caps_.getEngineHealth, kNatVehGetEngineHealth, veh, healthOut);
    }
    bool setEngineHealth(const EntityHandle16& veh, float health) override {
        return invokeSetFloat(caps_.setEngineHealth, kNatVehSetEngineHealth, veh, health);
    }
    bool getBodyHealth(const EntityHandle16& veh, float& healthOut) override {
        return invokeGetFloat(caps_.getBodyHealth, kNatVehGetBodyHealth, veh, healthOut);
    }
    bool setBodyHealth(const EntityHandle16& veh, float health) override {
        return invokeSetFloat(caps_.setBodyHealth, kNatVehSetBodyHealth, veh, health);
    }
    bool getPetrolTankHealth(const EntityHandle16& veh, float& healthOut) override {
        return invokeGetFloat(caps_.getTankHealth, kNatVehGetPetrolTankHealth, veh, healthOut);
    }
    bool setPetrolTankHealth(const EntityHandle16& veh, float health) override {
        return invokeSetFloat(caps_.setTankHealth, kNatVehSetPetrolTankHealth, veh, health);
    }

    bool getLightsState(const EntityHandle16& veh, uint32_t groupHash, bool& onOut) override {
        onOut = false;
        if (!caps_.getLightsState || !veh.valid()) return false;
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        c.push_u64(static_cast<uint64_t>(groupHash));
        if (host_.invoke_native(kNatVehGetLightsState, c) != VISE_OK) return false;
        onOut = (c.return_u64(0u) & 0xFFull) != 0u;
        return true;
    }

    bool getLightsFlag(const EntityHandle16& veh, uint32_t groupHash, bool& flagOut) override {
        flagOut = false;
        if (!caps_.getLightsFlag || !veh.valid()) return false;
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        c.push_u64(static_cast<uint64_t>(groupHash));
        if (host_.invoke_native(kNatVehGetLightsFlag, c) != VISE_OK) return false;
        flagOut = (c.return_u64(0u) & 0xFFull) != 0u;
        return true;
    }

    bool setLightsState(const EntityHandle16& veh, uint32_t groupHash, bool on) override {
        if (!caps_.setLightsState || !veh.valid()) return false;
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        c.push_u64(static_cast<uint64_t>(groupHash));
        c.push_bool(on);
        c.push_i32(0);
        c.push_i32(0);
        return host_.invoke_native(kNatVehSetLightsState, c) == VISE_OK;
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

    bool invokeGetFloat(bool cap, uint64_t hash, const EntityHandle16& veh, float& out) {
        out = 0.0f;
        if (!cap || !veh.valid()) return false;
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        if (host_.invoke_native(hash, c) != VISE_OK) return false;
        out = c.return_f32(0u);
        return std::isfinite(out);
    }

    bool invokeSetFloat(bool cap, uint64_t hash, const EntityHandle16& veh, float val) {
        if (!cap || !veh.valid() || !std::isfinite(val)) return false;
        vise::NativeCall c;
        c.push_handle({veh.lo, veh.hi});
        c.push_f32(val);
        return host_.invoke_native(hash, c) == VISE_OK;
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
        bool getModItems          = false;
        bool getCurrentModInSlot  = false;
        bool getModItemSlot       = false;
        bool isModInstalled       = false;
        bool addModItem           = false;
        bool removeModItem        = false;
        bool getPlateType         = false;
        bool getDirtLevel         = false;
        bool setDirtLevel         = false;
        bool getInteriorDirt      = false;
        bool setInteriorDirt      = false;
        bool getEngineHealth      = false;
        bool setEngineHealth      = false;
        bool getBodyHealth        = false;
        bool setBodyHealth        = false;
        bool getTankHealth        = false;
        bool setTankHealth        = false;
        bool getLightsState       = false;
        bool getLightsFlag        = false;
        bool setLightsState       = false;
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
        errorOut = "Enter the vehicle you want to save";
        return false;
    }

    uint64_t modelHash = 0u;
    if (!ops_.getEntityModel(veh, modelHash) || modelHash == 0u) {
        errorOut = "Could not read current vehicle model";
        return false;
    }

    std::vector<uint32_t> mods;
    if (!ops_.readModItems(veh, mods)) {
        errorOut = "Could not read current vehicle customization";
        return false;
    }

    SavedVehicleEntry entry{};
    entry.name      = sanitizeSavedName(name);
    entry.modelHash = modelHash;
    entry.modelName = formatModelHash64(modelHash);
    entry.mods      = std::move(mods);

    auto readPaint = [&](uint32_t slotHash) -> uint32_t {
        uint32_t item = 0u;
        if (ops_.getCurrentModInSlot(veh, slotHash, item) && item != 0u && containsMod(entry.mods, item)) {
            return item;
        }
        return 0u;
    };
    entry.primaryPaint     = readPaint(kSlotPaintPrimary);
    entry.secondaryPaint   = readPaint(kSlotPaintSecondary);
    entry.pearlescentPaint = readPaint(kSlotPaintPearlescent);
    entry.tertiaryPaint    = readPaint(kSlotPaintTertiary);

    int32_t plateType = 0;
    if (ops_.getPlateType(veh, plateType) && plateType >= 0 && plateType <= 3) {
        entry.plateType = plateType;
    } else {
        entry.plateType = 0;
    }

    std::string rawPlate;
    if (ops_.plateTextSupported() && ops_.readPlateText(veh, rawPlate)) {
        entry.plateText = sanitizePlateText(rawPlate);
    }

    float fVal = 0.0f;
    entry.dirt         = ops_.getDirtLevel(veh, fVal)        ? clampUnitFloat(fVal, 0.0f) : 0.0f;
    entry.interiorDirt = ops_.getInteriorDirtLevel(veh, fVal)? clampUnitFloat(fVal, 0.0f) : 0.0f;
    entry.engineHealth = ops_.getEngineHealth(veh, fVal)     ? clampUnitFloat(fVal, 1.0f) : 1.0f;
    entry.bodyHealth   = ops_.getBodyHealth(veh, fVal)       ? clampUnitFloat(fVal, 1.0f) : 1.0f;
    entry.tankHealth   = ops_.getPetrolTankHealth(veh, fVal) ? clampUnitFloat(fVal, 1.0f) : 1.0f;

    for (uint32_t group : kCosmeticLightGroups) {
        bool on = false;
        bool flag = false;
        const bool gotState = ops_.getLightsState(veh, group, on);
        const bool gotFlag  = ops_.getLightsFlag(veh, group, flag);
        if (gotState && (on || isCosmeticLightGroup(group) || (gotFlag && flag))) {
            entry.lights.push_back({group, on});
        }
    }

    if (entry.name.empty()) {
        char shortLabel[32]{};
        std::snprintf(shortLabel, sizeof(shortLabel), "Car %08X",
                      static_cast<unsigned>(modelHash & 0xFFFFFFFFull));
        entry.name = store_.generateUniqueAutoName(shortLabel);
    }
    if (!validateSavedVehicleEntry(entry, errorOut)) {
        return false;
    }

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
    if (!store_.put(std::move(entry), false, err)) {
        feedbackOut = err.empty() ? "Could not save vehicle" : err;
        return false;
    }
    savedNameOut = chosenName;
    feedbackOut  = "Saved vehicle: " + chosenName;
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
    if (store_.entries().size() >= kMaxSavedVehicles) {
        feedbackOut = "Saved vehicle limit reached (64 max)";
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
    feedbackOut        = "Vehicle captured; choose a name and press Confirm Save";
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
    std::string err;
    if (!store_.put(std::move(toSave), false, err)) {
        // Keep pendingCapture_ intact so the user can adjust a colliding name without re-capturing.
        feedbackOut = err.empty() ? "Could not save vehicle" : err;
        return false;
    }
    hasPendingCapture_ = false;
    pendingCapture_    = {};
    savedNameOut       = cleanName;
    feedbackOut        = "Saved vehicle: " + cleanName;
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
    if (!store_.put(std::move(entry), true, err)) {
        feedbackOut = err.empty() ? "Could not overwrite saved vehicle" : err;
        return false;
    }
    feedbackOut = "Overwrote saved vehicle: " + canonicalName;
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

void SavedVehicleController::releaseModelOnce() noexcept {
    if (spawn_.modelRequested && !spawn_.modelReleased && spawn_.saved.modelHash != 0u) {
        ops_.setModelAsNoLongerNeeded(spawn_.saved.modelHash);
        spawn_.modelReleased = true;
    }
}

void SavedVehicleController::discardUnfinishedSpawnEntity() noexcept {
    // Only delete a verified newly-spawned vehicle — NEVER a pre-existing or anchor entity.
    if (spawn_.spawnedVeh.valid() &&
        !(spawn_.anchorVeh.valid() && spawn_.spawnedVeh == spawn_.anchorVeh) &&
        !(spawn_.preExistingSameModel.valid() && spawn_.spawnedVeh == spawn_.preExistingSameModel) &&
        ops_.doesEntityExist(spawn_.spawnedVeh)) {
        ops_.setEntityAsMissionEntity(spawn_.spawnedVeh, true, true);
        ops_.deleteEntityDeferred(spawn_.spawnedVeh);
    }
    spawn_.spawnedVeh = {};
}

void SavedVehicleController::applyFinalExtras(const EntityHandle16& veh) {
    const auto& saved = spawn_.saved;
    if (!saved.plateText.empty()) {
        if (!ops_.plateTextSupported() || !ops_.writePlateText(veh, saved.plateText)) {
            spawn_.partialFailure = true;
        }
    }
    if (!ops_.setDirtLevel(veh, clampUnitFloat(saved.dirt, 0.0f))) {
        spawn_.partialFailure = true;
    }
    if (!ops_.setInteriorDirtLevel(veh, clampUnitFloat(saved.interiorDirt, 0.0f))) {
        spawn_.partialFailure = true;
    }
    if (!ops_.setEngineHealth(veh, clampUnitFloat(saved.engineHealth, 1.0f))) {
        spawn_.partialFailure = true;
    }
    if (!ops_.setBodyHealth(veh, clampUnitFloat(saved.bodyHealth, 1.0f))) {
        spawn_.partialFailure = true;
    }
    if (!ops_.setPetrolTankHealth(veh, clampUnitFloat(saved.tankHealth, 1.0f))) {
        spawn_.partialFailure = true;
    }
    for (const auto& light : saved.lights) {
        if (!isCosmeticLightGroup(light.group) || !ops_.setLightsState(veh, light.group, light.on)) {
            spawn_.partialFailure = true;
        }
    }
    // Never call SET_VEHICLE_FIXED or reset-all-dirt after appearance restore.
}

bool SavedVehicleController::hasPreExistingSameModelNearSpawn(const Vec3f& pos,
                                                              uint64_t modelHash,
                                                              const EntityHandle16& excludeAnchorVeh) {
    // Fail closed if ANY same-model vehicle is already inside the 8m pre-check buffer around spawnPos
    // (or inside the 6m recovery radius even if it is the anchor vehicle). Because GET_CLOSEST_VEHICLE
    // returns a match whenever >= 1 same-model car exists in the radius, this rejects 1, 2, or N
    // pre-existing same-model vehicles before VISE::_CREATE_VEHICLE is ever invoked.
    for (const int32_t flags : {70, 127}) {
        EntityHandle16 cand{};
        if (ops_.getClosestVehicle(pos, kPreCheckRadiusM, modelHash, flags, cand) &&
            ops_.doesEntityExist(cand)) {
            if (!(excludeAnchorVeh.valid() && cand == excludeAnchorVeh)) {
                return true;
            }
            // Anchor vehicle itself is within 8m; verify no same-model car sits inside the 6m recovery zone.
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
        feedbackOut = "Vehicle spawn already in progress";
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

    // Fail closed BEFORE spawning if ANY same-model vehicle (1 or multiple) is already near spawnPos.
    if (hasPreExistingSameModelNearSpawn(spawnPos, found->modelHash, anchorVeh)) {
        feedbackOut = "Spawn location ambiguous; move to a clear area and retry";
        return false;
    }

    spawn_.reset();
    spawn_.phase                = SpawnPhase::WaitingModel;
    spawn_.saved                = *found;
    spawn_.ownerPed             = ped;
    spawn_.anchorVeh            = anchorVeh;
    spawn_.preExistingSameModel = {};
    spawn_.spawnPos             = spawnPos;
    spawn_.spawnHeadingRad      = headingRad;
    spawn_.phaseStartedAtMs     = nowMs;
    spawn_.lastActionAtMs       = nowMs;
    spawn_.createBackoffMs      = kCreateRetryMinMs;
    spawn_.modelRequested       = true;
    spawn_.modelReleased        = false;

    ops_.requestModel(spawn_.saved.modelHash);
    ops_.requestCollisionAtCoord(spawn_.spawnPos);
    feedbackOut = "Loading " + spawn_.saved.name + "...";
    return true;
}

void SavedVehicleController::cancel(const std::string&, bool unloading) {
    if (!spawn_.active()) return;
    if (unloading) {
        // VISE disallows invoke_native during VISE_PLUGIN_SHUTDOWN; clear local state only.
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
        return finishFail("Spawn cancelled: Story Lock active", true);
    }

    // Cancel if the owner ped changes or disappears.
    EntityHandle16 currentPed{};
    if (!ops_.getPlayerPed(currentPed) || currentPed != spawn_.ownerPed) {
        return finishFail("Spawn cancelled: player ped changed", true);
    }

    const uint64_t elapsedMs = (nowMs >= spawn_.phaseStartedAtMs) ? (nowMs - spawn_.phaseStartedAtMs) : 0u;

    switch (spawn_.phase) {
    case SpawnPhase::Idle:
        return false;

    case SpawnPhase::WaitingModel: {
        if (ops_.hasModelLoaded(spawn_.saved.modelHash)) {
            spawn_.phase            = SpawnPhase::WaitingCreate;
            spawn_.phaseStartedAtMs = nowMs;
            spawn_.lastActionAtMs   = 0u;  // Submit immediately on next step / same tick
            spawn_.createBackoffMs  = kCreateRetryMinMs;
            // Fall through into immediate submission check on next tick to keep per-tick work bounded.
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
        // Re-verify the spawn area is still free of pre-existing same-model vehicles immediately before
        // queuing VISE::_CREATE_VEHICLE so traffic arriving during model load cannot cause misidentification.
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

        bool sawPreExistingOnly = false;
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
            if ((spawn_.anchorVeh.valid() && cand == spawn_.anchorVeh) ||
                (spawn_.preExistingSameModel.valid() && cand == spawn_.preExistingSameModel)) {
                sawPreExistingOnly = true;
                continue;
            }
            // Verified newly spawned entity!
            spawn_.spawnedVeh       = cand;
            ops_.setEntityAsMissionEntity(cand, true, true);
            spawn_.phase            = SpawnPhase::SettlingModkit;
            spawn_.phaseStartedAtMs = nowMs;
            spawn_.settleTicks      = 0u;
            return false;
        }

        if (elapsedMs >= kRecoverTimeoutMs) {
            if (sawPreExistingOnly) {
                return finishFail("Spawn location ambiguous; move to a clear area and retry", false);
            }
            return finishFail("Timed out locating spawned vehicle", false);
        }
        return false;
    }

    case SpawnPhase::SettlingModkit: {
        if (!ops_.doesEntityExist(spawn_.spawnedVeh)) {
            return finishFail("Spawned vehicle disappeared before customization", false);
        }
        // Wait 4 ticks for the game's default modkit population to settle before diffing/removing mods.
        if (++spawn_.settleTicks < kModkitSettleTicks) {
            return false;
        }
        std::vector<uint32_t> currentMods;
        if (ops_.readModItems(spawn_.spawnedVeh, currentMods)) {
            spawn_.removals.clear();
            for (uint32_t h : currentMods) {
                if (!containsMod(spawn_.saved.mods, h)) {
                    spawn_.removals.push_back(h);
                }
            }
        } else {
            spawn_.partialFailure = true;
        }
        spawn_.modCursor        = 0u;
        spawn_.phase            = SpawnPhase::RemovingMods;
        spawn_.phaseStartedAtMs = nowMs;
        return false;
    }

    case SpawnPhase::RemovingMods: {
        if (!ops_.doesEntityExist(spawn_.spawnedVeh)) {
            return finishFail("Spawned vehicle disappeared during mod cleanup", false);
        }
        if (spawn_.modCursor < spawn_.removals.size()) {
            const std::size_t end = std::min(spawn_.modCursor + kModsPerTickBatch, spawn_.removals.size());
            for (; spawn_.modCursor < end; ++spawn_.modCursor) {
                ops_.removeModItem(spawn_.spawnedVeh, spawn_.removals[spawn_.modCursor]);
            }
            spawn_.phaseStartedAtMs = nowMs;
            return false;
        }
        bool anyStillInstalled = false;
        for (uint32_t h : spawn_.removals) {
            if (ops_.isModInstalled(spawn_.spawnedVeh, h)) {
                anyStillInstalled = true;
                break;
            }
        }
        if (anyStillInstalled && elapsedMs < kRemovalDeadlineMs) {
            return false;
        }
        if (anyStillInstalled) {
            spawn_.partialFailure = true;
        }
        spawn_.modCursor        = 0u;
        spawn_.phase            = SpawnPhase::AddingMods;
        spawn_.phaseStartedAtMs = nowMs;
        return false;
    }

    case SpawnPhase::AddingMods: {
        if (!ops_.doesEntityExist(spawn_.spawnedVeh)) {
            return finishFail("Spawned vehicle disappeared during mod restore", false);
        }
        if (spawn_.modCursor < spawn_.saved.mods.size()) {
            const std::size_t end = std::min(spawn_.modCursor + kModsPerTickBatch, spawn_.saved.mods.size());
            for (; spawn_.modCursor < end; ++spawn_.modCursor) {
                const uint32_t h = spawn_.saved.mods[spawn_.modCursor];
                if (ops_.isModInstalled(spawn_.spawnedVeh, h)) continue;
                uint32_t slot = 0xFFFFFFFFu;
                if (!ops_.getModItemSlot(h, slot) || slot == 0xFFFFFFFFu) {
                    spawn_.partialFailure = true;
                    continue;
                }
                if (!ops_.addModItem(spawn_.spawnedVeh, h)) {
                    spawn_.partialFailure = true;
                }
            }
            spawn_.phaseStartedAtMs = nowMs;
            return false;
        }
        spawn_.phase            = SpawnPhase::VerifyingMods;
        spawn_.phaseStartedAtMs = nowMs;
        return false;
    }

    case SpawnPhase::VerifyingMods: {
        if (!ops_.doesEntityExist(spawn_.spawnedVeh)) {
            return finishFail("Spawned vehicle disappeared during verification", false);
        }
        std::vector<uint32_t> installed;
        bool exactMods = false;
        if (ops_.readModItems(spawn_.spawnedVeh, installed) &&
            installed.size() == spawn_.saved.mods.size()) {
            exactMods = true;
            for (uint32_t h : spawn_.saved.mods) {
                if (!containsMod(installed, h)) {
                    exactMods = false;
                    break;
                }
            }
        }
        if (!exactMods && elapsedMs < kVerifyDeadlineMs) {
            return false;
        }
        int32_t livePlateType = -1;
        const bool plateTypeOk = ops_.getPlateType(spawn_.spawnedVeh, livePlateType) &&
                                 livePlateType == spawn_.saved.plateType;
        if (!exactMods || !plateTypeOk) {
            spawn_.partialFailure = true;
        }

        applyFinalExtras(spawn_.spawnedVeh);
        ops_.setVehicleEngineOn(spawn_.spawnedVeh, true, true, false);

        const std::string vehName = spawn_.saved.name;
        const bool partial        = spawn_.partialFailure;
        releaseModelOnce();
        spawn_.reset();
        succeededOut = true;
        feedbackOut  = partial
            ? ("Spawned " + vehName + " (some customization could not be restored)")
            : ("Spawned " + vehName);
        return true;
    }
    }

    return false;
}

}  // namespace kuro::saved_veh
