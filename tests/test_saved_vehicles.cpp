#include "game_bridge.h"
#include "menu_model.h"
#include "saved_vehicles/plate_compat.h"
#include "saved_vehicles/saved_vehicles.h"
#include "target_image.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_passed = 0;
int g_failed = 0;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (cond) {                                                                                \
            ++g_passed;                                                                            \
        } else {                                                                                   \
            ++g_failed;                                                                            \
            std::cerr << "FAIL [" << __FILE__ << ":" << __LINE__ << "] " << #cond << "\n";         \
        }                                                                                          \
    } while (false)

std::filesystem::path makeTempDir(const std::wstring& suffix) {
    wchar_t tmp[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tmp);
    std::filesystem::path dir =
        std::filesystem::path(tmp) / (L"kuro_saved_veh_test_" + suffix + L"_" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);
    return dir;
}

class MockSavedVehicleOps final : public kuro::saved_veh::ISavedVehicleOps {
public:
    bool captureCap      = true;
    bool spawnCap        = true;
    bool plateSupported  = true;

    kuro::EntityHandle16 playerPed{0x1001u, 0x1u};
    kuro::EntityHandle16 currentVeh{0x2001u, 0x2u};
    kuro::EntityHandle16 preExistingVeh{};
    kuro::EntityHandle16 spawnedVeh{0x3001u, 0x3u};

    uint64_t currentVehModel = 0xD5E6F7A812345678ull;
    kuro::saved_veh::Vec3f anchorPos{100.0f, 200.0f, 10.0f};
    float anchorHeading = 0.0f;

    std::vector<uint32_t> currentMods{0x11111111u, 0x22222222u, 0x33333333u};
    uint32_t paintPrimary     = 0x11111111u;
    uint32_t paintSecondary   = 0x22222222u;
    uint32_t paintPearlescent = 0x99999999u;  // Not in currentMods -> must be zeroed!
    uint32_t paintTertiary    = 0u;
    int32_t  currentPlateType = 2;
    std::string currentPlateText = " ku-ro 99 ";
    float currentDirt         = 0.25f;
    float currentInteriorDirt = 0.10f;
    float currentEngineHealth = 0.85f;
    float currentBodyHealth   = 0.90f;
    float currentTankHealth   = 0.95f;

    // Spawn simulation controls
    int  modelLoadAfterPolls    = 2;
    int  modelPolls             = 0;
    int  createBusyCount        = 1;
    int  createCalls            = 0;
    int32_t createRefuseCode    = 1;  // 1=ok, -1=refuse
    bool spawnEntityAppears     = true;
    bool recoverReturnsPreExist = false;
    bool spawnedExists          = false;
    kuro::saved_veh::Vec3f spawnedPos{};
    std::vector<uint32_t> spawnedMods{0xAAAA0001u, 0xAAAA0002u, 0xAAAA0003u, 0xAAAA0004u,
                                      0xAAAA0005u, 0xAAAA0006u, 0xAAAA0007u, 0xAAAA0008u,
                                      0xAAAA0009u, 0xAAAA000Au};
    int32_t spawnedPlateType    = 2;
    uint32_t invalidSlotMod     = 0u;
    bool failSetDirt            = false;
    bool failSetEngineHealth    = false;
    bool failSetLight           = false;
    bool preExistingArrivesLate = false;
    kuro::EntityHandle16 secondPreExistingVeh{};
    bool dropAddMod             = false;

    // Call counters & logs
    int totalNativeCalls        = 0;
    int requestModelCalls       = 0;
    int releaseModelCalls       = 0;
    int deleteEntityCalls       = 0;
    kuro::EntityHandle16 lastDeleted{};
    int removeCallsThisTick     = 0;
    int addCallsThisTick        = 0;
    int maxRemoveInOneTick      = 0;
    int maxAddInOneTick         = 0;
    int totalRemoveCalls        = 0;
    int totalAddCalls           = 0;
    int writePlateCalls         = 0;
    std::string lastWrittenPlate{};
    int engineOnCalls           = 0;
    int setLightsCalls          = 0;

    void resetPerTickCounters() noexcept {
        removeCallsThisTick = 0;
        addCallsThisTick    = 0;
    }

    void ensureProbed() noexcept override {}
    bool canCapture() const noexcept override { return captureCap; }
    bool canSpawn() const noexcept override { return spawnCap; }
    bool plateTextSupported() const noexcept override { return plateSupported; }

    bool getPlayerPed(kuro::EntityHandle16& pedOut) override {
        ++totalNativeCalls;
        pedOut = playerPed;
        return pedOut.valid();
    }
    bool getPedVehicle(const kuro::EntityHandle16& ped, kuro::EntityHandle16& vehOut) override {
        ++totalNativeCalls;
        if (ped != playerPed) return false;
        vehOut = currentVeh;
        return vehOut.valid();
    }
    bool doesEntityExist(const kuro::EntityHandle16& ent) override {
        ++totalNativeCalls;
        if (!ent.valid()) return false;
        if (ent == playerPed) return true;
        if (ent == currentVeh) return true;
        if (preExistingVeh.valid() && ent == preExistingVeh) return true;
        if (secondPreExistingVeh.valid() && ent == secondPreExistingVeh) return true;
        if (spawnedExists && ent == spawnedVeh) return true;
        return false;
    }
    bool getEntityModel(const kuro::EntityHandle16& ent, uint64_t& modelOut) override {
        ++totalNativeCalls;
        if (ent == currentVeh ||
            (preExistingVeh.valid() && ent == preExistingVeh) ||
            (secondPreExistingVeh.valid() && ent == secondPreExistingVeh) ||
            (spawnedExists && ent == spawnedVeh)) {
            modelOut = currentVehModel;
            return true;
        }
        return false;
    }
    bool getEntityCoords(const kuro::EntityHandle16& ent, kuro::saved_veh::Vec3f& coordsOut) override {
        ++totalNativeCalls;
        if (ent == playerPed || ent == currentVeh) {
            coordsOut = anchorPos;
            return true;
        }
        if (preExistingVeh.valid() && ent == preExistingVeh) {
            coordsOut = spawnedPos;
            return true;
        }
        if (secondPreExistingVeh.valid() && ent == secondPreExistingVeh) {
            coordsOut = spawnedPos;
            return true;
        }
        if (spawnedExists && ent == spawnedVeh) {
            coordsOut = spawnedPos;
            return true;
        }
        return false;
    }
    bool getEntityHeading(const kuro::EntityHandle16&, float& headingRadOut) override {
        ++totalNativeCalls;
        headingRadOut = anchorHeading;
        return true;
    }
    bool setEntityAsMissionEntity(const kuro::EntityHandle16&, bool, bool) override {
        ++totalNativeCalls;
        return true;
    }
    bool deleteEntityDeferred(const kuro::EntityHandle16& ent) override {
        ++totalNativeCalls;
        ++deleteEntityCalls;
        lastDeleted = ent;
        if (ent == spawnedVeh) spawnedExists = false;
        return true;
    }

    bool isModelValidVehicle(uint64_t modelHash) override {
        ++totalNativeCalls;
        return modelHash != 0u;
    }
    bool requestModel(uint64_t) override {
        ++totalNativeCalls;
        ++requestModelCalls;
        return true;
    }
    bool hasModelLoaded(uint64_t) override {
        ++totalNativeCalls;
        ++modelPolls;
        return modelPolls >= modelLoadAfterPolls;
    }
    bool setModelAsNoLongerNeeded(uint64_t) override {
        ++totalNativeCalls;
        ++releaseModelCalls;
        return true;
    }
    bool requestCollisionAtCoord(kuro::saved_veh::Vec3f) override {
        ++totalNativeCalls;
        return true;
    }

    int32_t createVehicleQueued(uint64_t, kuro::saved_veh::Vec3f pos, float) override {
        ++totalNativeCalls;
        ++createCalls;
        spawnedPos = pos;
        if (createRefuseCode < 0) return -1;
        if (createCalls <= createBusyCount) return 0;
        if (spawnEntityAppears) spawnedExists = true;
        return 1;
    }

    bool getClosestVehicle(kuro::saved_veh::Vec3f pos, float, uint64_t, int32_t, kuro::EntityHandle16& vehOut) override {
        ++totalNativeCalls;
        if (recoverReturnsPreExist && preExistingVeh.valid()) {
            spawnedPos = pos;
            vehOut = preExistingVeh;
            return true;
        }
        if (preExistingArrivesLate && modelPolls >= modelLoadAfterPolls && secondPreExistingVeh.valid()) {
            spawnedPos = pos;
            vehOut = secondPreExistingVeh;
            return true;
        }
        if (spawnedExists) {
            vehOut = spawnedVeh;
            return true;
        }
        if (preExistingVeh.valid()) {
            spawnedPos = pos;
            vehOut = preExistingVeh;
            return true;
        }
        return false;
    }

    bool readModItems(const kuro::EntityHandle16& veh, std::vector<uint32_t>& modsOut) override {
        ++totalNativeCalls;
        if (veh == currentVeh) {
            modsOut = currentMods;
            return true;
        }
        if (spawnedExists && veh == spawnedVeh) {
            modsOut = spawnedMods;
            return true;
        }
        return false;
    }
    bool getCurrentModInSlot(const kuro::EntityHandle16&, uint32_t slotHash, uint32_t& itemOut) override {
        ++totalNativeCalls;
        if (slotHash == kuro::saved_veh::kSlotPaintPrimary)     { itemOut = paintPrimary; return true; }
        if (slotHash == kuro::saved_veh::kSlotPaintSecondary)   { itemOut = paintSecondary; return true; }
        if (slotHash == kuro::saved_veh::kSlotPaintPearlescent) { itemOut = paintPearlescent; return true; }
        if (slotHash == kuro::saved_veh::kSlotPaintTertiary)    { itemOut = paintTertiary; return true; }
        itemOut = 0u;
        return true;
    }
    bool getModItemSlot(uint32_t itemHash, uint32_t& slotOut) override {
        ++totalNativeCalls;
        if (invalidSlotMod != 0u && itemHash == invalidSlotMod) {
            slotOut = 0xFFFFFFFFu;
            return true;
        }
        slotOut = 0x12345678u;
        return true;
    }
    bool isModInstalled(const kuro::EntityHandle16& veh, uint32_t itemHash) override {
        ++totalNativeCalls;
        const auto& vec = (veh == spawnedVeh) ? spawnedMods : currentMods;
        return std::find(vec.begin(), vec.end(), itemHash) != vec.end();
    }
    bool addModItem(const kuro::EntityHandle16& veh, uint32_t itemHash) override {
        ++totalNativeCalls;
        ++totalAddCalls;
        ++addCallsThisTick;
        maxAddInOneTick = std::max(maxAddInOneTick, addCallsThisTick);
        if (dropAddMod) return true;
        if (veh == spawnedVeh && std::find(spawnedMods.begin(), spawnedMods.end(), itemHash) == spawnedMods.end()) {
            spawnedMods.push_back(itemHash);
        }
        return true;
    }
    bool removeModItem(const kuro::EntityHandle16& veh, uint32_t itemHash) override {
        ++totalNativeCalls;
        ++totalRemoveCalls;
        ++removeCallsThisTick;
        maxRemoveInOneTick = std::max(maxRemoveInOneTick, removeCallsThisTick);
        if (veh == spawnedVeh) {
            spawnedMods.erase(std::remove(spawnedMods.begin(), spawnedMods.end(), itemHash), spawnedMods.end());
        }
        return true;
    }

    bool getPlateType(const kuro::EntityHandle16& veh, int32_t& plateTypeOut) override {
        ++totalNativeCalls;
        plateTypeOut = (veh == spawnedVeh) ? spawnedPlateType : currentPlateType;
        return true;
    }
    bool readPlateText(const kuro::EntityHandle16&, std::string& plateTextOut) override {
        ++totalNativeCalls;
        plateTextOut = currentPlateText;
        return true;
    }
    bool writePlateText(const kuro::EntityHandle16&, std::string_view plateText) override {
        ++totalNativeCalls;
        ++writePlateCalls;
        lastWrittenPlate = std::string(plateText);
        return true;
    }

    bool getDirtLevel(const kuro::EntityHandle16&, float& out) override { ++totalNativeCalls; out = currentDirt; return true; }
    bool setDirtLevel(const kuro::EntityHandle16&, float) override { ++totalNativeCalls; return !failSetDirt; }
    bool getInteriorDirtLevel(const kuro::EntityHandle16&, float& out) override { ++totalNativeCalls; out = currentInteriorDirt; return true; }
    bool setInteriorDirtLevel(const kuro::EntityHandle16&, float) override { ++totalNativeCalls; return true; }
    bool getEngineHealth(const kuro::EntityHandle16&, float& out) override { ++totalNativeCalls; out = currentEngineHealth; return true; }
    bool setEngineHealth(const kuro::EntityHandle16&, float) override { ++totalNativeCalls; return !failSetEngineHealth; }
    bool getBodyHealth(const kuro::EntityHandle16&, float& out) override { ++totalNativeCalls; out = currentBodyHealth; return true; }
    bool setBodyHealth(const kuro::EntityHandle16&, float) override { ++totalNativeCalls; return true; }
    bool getPetrolTankHealth(const kuro::EntityHandle16&, float& out) override { ++totalNativeCalls; out = currentTankHealth; return true; }
    bool setPetrolTankHealth(const kuro::EntityHandle16&, float) override { ++totalNativeCalls; return true; }

    bool getLightsState(const kuro::EntityHandle16&, uint32_t groupHash, bool& onOut) override {
        ++totalNativeCalls;
        onOut = (groupHash == 0xC6A2C4F2u);
        return true;
    }
    bool getLightsFlag(const kuro::EntityHandle16&, uint32_t, bool& flagOut) override {
        ++totalNativeCalls;
        flagOut = false;
        return true;
    }
    bool setLightsState(const kuro::EntityHandle16&, uint32_t, bool) override {
        ++totalNativeCalls;
        ++setLightsCalls;
        return !failSetLight;
    }

    bool setVehicleEngineOn(const kuro::EntityHandle16&, bool, bool, bool) override {
        ++totalNativeCalls;
        ++engineOnCalls;
        return true;
    }
};

void testPureHelpersAndPlateSanitize() {
    using namespace kuro::saved_veh;
    CHECK(sanitizeSavedName("  My/Car\\Name:\"1\" \t\n ") == "MyCarName1");
    CHECK(sanitizeSavedName("///\\\\\"") == "");
    CHECK(sanitizeSavedName(std::string(100, 'A')).size() == kMaxSavedNameLen);

    CHECK(sanitizePlateText("  ab-12 c!d?e  ") == "AB12 CDE");
    CHECK(sanitizePlateText("1234567890") == "12345678");
    CHECK(sanitizePlateText("   ---   ") == "");

    // Lossless 64-bit model hash with high bit set (precision > 53-bit double!)
    const uint64_t highHash = 0xF123456789ABCDEFuLL;
    const std::string formatted = formatModelHash64(highHash);
    CHECK(formatted == "0xF123456789ABCDEF");
    uint64_t parsed = 0u;
    CHECK(parseModelHash64Hex(formatted, parsed) && parsed == highHash);
    CHECK(!parseModelHash64Hex("0x0000000000000000", parsed));
    CHECK(!parseModelHash64Hex("0x1234", parsed));
    CHECK(!parseModelHash64Hex("1234567890ABCDEF", parsed));

    // Placement matches VISE non-clone forward vector: (-sin(h)*dist, +cos(h)*dist, +1.0)
    const Vec3f pCar = computeSpawnPosition({10.0f, 20.0f, 5.0f}, 0.0f, true);
    CHECK(std::fabs(pCar.x - 10.0f) < 1e-4f);
    CHECK(std::fabs(pCar.y - 29.0f) < 1e-4f);
    CHECK(std::fabs(pCar.z - 6.0f) < 1e-4f);
    const Vec3f pFoot = computeSpawnPosition({10.0f, 20.0f, 5.0f}, 0.0f, false);
    CHECK(std::fabs(pFoot.y - 26.0f) < 1e-4f);

    // Hot-reload path strips .vise-hot and stays separate from VISE's vise-menu-garage.json
    const auto pHot = SavedVehicleStore::storeFilePath(L"C:\\Game\\plugins\\.vise-hot");
    CHECK(pHot == std::filesystem::path(L"C:\\Game\\plugins\\KuroSavedVehicles\\vehicles.json"));
}

void testStoreJsonAndAtomicSafety() {
    using namespace kuro::saved_veh;
    const auto dir = makeTempDir(L"store");
    const auto filePath = SavedVehicleStore::storeFilePath(dir);

    SavedVehicleStore store;
    std::string err;
    CHECK(store.loadFromPluginDir(dir, err));
    CHECK(store.isLoaded() && store.isWritable() && store.entries().empty());

    SavedVehicleEntry e{};
    e.name             = "Drift Queen";
    e.modelHash        = 0xFEDCBA9876543211ull;
    e.modelName        = "0xFEDCBA9876543211";
    e.primaryPaint     = 0x11111111u;
    e.secondaryPaint   = 0x22222222u;
    e.plateText        = "KURO 01";
    e.plateType        = 3;
    e.mods             = {0x11111111u, 0x22222222u, 0x33333333u};
    e.lights           = {{0xC6A2C4F2u, true}, {0xE3A0BAC9u, false}};
    e.dirt             = 0.125f;
    e.interiorDirt     = 0.05f;
    e.engineHealth     = 0.9f;
    e.bodyHealth       = 0.8f;
    e.tankHealth       = 1.0f;

    CHECK(store.put(e, false, err));
    CHECK(store.entries().size() == 1u);
    CHECK(std::filesystem::exists(filePath));

    // Duplicate case-insensitive rejected without overwrite
    SavedVehicleEntry dup = e;
    dup.name = "drift queen";
    CHECK(!store.put(dup, false, err));
    CHECK(store.entries().size() == 1u);
    // Allowed with overwrite=true
    CHECK(store.put(dup, true, err));
    CHECK(store.entries().size() == 1u && store.entries()[0].name == "drift queen");

    // Reload verifies exact 64-bit hash and fields
    SavedVehicleStore store2;
    CHECK(store2.loadFromPluginDir(dir, err));
    CHECK(store2.entries().size() == 1u);
    CHECK(store2.entries()[0].modelHash == 0xFEDCBA9876543211ull);
    CHECK(store2.entries()[0].plateText == "KURO 01");
    CHECK(store2.entries()[0].mods.size() == 3u);
    CHECK(store2.entries()[0].lights.size() == 2u);

    // Rename case-insensitive collision check
    SavedVehicleEntry e2 = e;
    e2.name = "Night Runner";
    CHECK(store2.put(e2, false, err));
    CHECK(!store2.rename("Night Runner", "DRIFT QUEEN", err));
    CHECK(store2.rename("Night Runner", "Midnight Runner", err));
    CHECK(store2.findByNameInsensitive("midnight runner") != nullptr);
    // Backup file created on second commit
    CHECK(std::filesystem::exists(filePath.wstring() + L".bak"));

    // Cap checks: >256 mods rejected, >64 lights rejected, >64 vehicles rejected
    SavedVehicleEntry tooManyMods = e;
    tooManyMods.name = "OverMod";
    tooManyMods.mods.clear();
    for (uint32_t i = 1u; i <= kMaxSavedMods + 1u; ++i) tooManyMods.mods.push_back(i);
    CHECK(!store2.put(tooManyMods, false, err));

    SavedVehicleEntry tooManyLights = e;
    tooManyLights.name = "OverLight";
    tooManyLights.lights.clear();
    for (uint32_t i = 1u; i <= kMaxSavedLights + 1u; ++i) tooManyLights.lights.push_back({i, true});
    CHECK(!store2.put(tooManyLights, false, err));

    // Parser limits & rejection tests
    std::vector<SavedVehicleEntry> out;
    CHECK(!SavedVehicleStore::decodeJson("{\"version\":2,\"vehicles\":[]}", out, err));
    CHECK(!SavedVehicleStore::decodeJson("{\"version\":1,\"version\":1,\"vehicles\":[]}", out, err));  // dup key
    CHECK(!SavedVehicleStore::decodeJson("[[[[[[[[[1]]]]]]]]]", out, err));                            // depth > 8
    CHECK(!SavedVehicleStore::decodeJson("{\"version\":1,\"vehicles\":[]} trailing", out, err));       // trailing
    // Unknown forward-compat field allowed
    CHECK(SavedVehicleStore::decodeJson("{\"version\":1,\"future_flag\":true,\"vehicles\":[]}", out, err));

    // Corrupt file on disk: preserved untouched and writable=false!
    const std::string corruptPayload = "{ broken json ::: NOT TOUCHED";
    {
        std::ofstream ofs(filePath, std::ios::binary | std::ios::trunc);
        ofs << corruptPayload;
    }
    SavedVehicleStore corruptStore;
    CHECK(!corruptStore.loadFromPluginDir(dir, err));
    CHECK(!corruptStore.isLoaded() && !corruptStore.isWritable());
    CHECK(!corruptStore.put(e, true, err));
    CHECK(!corruptStore.remove("drift queen", err));
    // Verify original corrupt bytes still intact on disk
    {
        std::ifstream ifs(filePath, std::ios::binary);
        std::string onDisk((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        CHECK(onDisk == corruptPayload);
    }

    // 64-entry store limit
    const auto capDir = makeTempDir(L"cap64");
    SavedVehicleStore capStore;
    CHECK(capStore.loadFromPluginDir(capDir, err));
    for (std::size_t i = 0u; i < kMaxSavedVehicles; ++i) {
        SavedVehicleEntry item = e;
        item.name = "Slot " + std::to_string(i + 1u);
        CHECK(capStore.put(item, false, err));
    }
    SavedVehicleEntry extra = e;
    extra.name = "Slot 65";
    CHECK(!capStore.put(extra, false, err));
    CHECK(capStore.entries().size() == kMaxSavedVehicles);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::remove_all(capDir, ec);
}

void testControllerCaptureSpawnAndSafety() {
    using namespace kuro::saved_veh;
    const auto dir = makeTempDir(L"ctrl");
    SavedVehicleStore store;
    std::string err;
    CHECK(store.loadFromPluginDir(dir, err));

    MockSavedVehicleOps ops;
    // Give current vehicle 10 mods to verify <=8-per-tick batching on BOTH removal (10) and add (10)!
    ops.currentMods.clear();
    for (uint32_t i = 0u; i < 10u; ++i) ops.currentMods.push_back(0x50000001u + i);
    ops.paintPrimary     = 0x50000001u;
    ops.paintSecondary   = 0x50000002u;
    ops.paintPearlescent = 0xDEADBEEFu;  // Not in mods -> must become 0!

    SavedVehicleController ctrl(store, ops);

    // Save current vehicle auto-named
    std::string savedName, fb;
    CHECK(ctrl.saveCurrentVehicleAutoNamed(savedName, fb));
    CHECK(!savedName.empty() && fb.find("Saved vehicle: ") == 0u);
    const auto* saved = store.findByNameInsensitive(savedName);
    CHECK(saved != nullptr);
    if (saved) {
        CHECK(saved->modelHash == ops.currentVehModel);
        CHECK(saved->primaryPaint == 0x50000001u);
        CHECK(saved->secondaryPaint == 0x50000002u);
        CHECK(saved->pearlescentPaint == 0u);
        CHECK(saved->plateText == "KURO 99");
        CHECK(saved->mods.size() == 10u);
        CHECK(saved->lights.size() == kCosmeticLightGroups.size());
    }

    // Story Lock blocks spawn
    CHECK(!ctrl.startSpawn(savedName, /*storyBlocked=*/true, 1000u, fb));
    CHECK(!ctrl.isBusy());

    // Start happy-path spawn
    CHECK(ctrl.startSpawn(savedName, /*storyBlocked=*/false, 1000u, fb));
    CHECK(ctrl.isBusy() && ctrl.phase() == SpawnPhase::WaitingModel);

    bool ok = false;
    bool done = false;
    uint64_t nowMs = 1000u;
    int settleChecks = 0;
    for (int step = 0; step < 60 && !done; ++step) {
        nowMs += 200u;
        ops.resetPerTickCounters();
        if (ctrl.phase() == SpawnPhase::SettlingModkit) {
            CHECK(ops.totalRemoveCalls == 0);
            ++settleChecks;
        }
        done = ctrl.tick(nowMs, false, ok, fb);
    }
    CHECK(done && ok);
    CHECK(fb == "Spawned " + savedName);
    CHECK(settleChecks == static_cast<int>(kModkitSettleTicks));  // 4-tick settle guard!
    CHECK(ops.maxRemoveInOneTick <= static_cast<int>(kModsPerTickBatch));
    CHECK(ops.maxAddInOneTick <= static_cast<int>(kModsPerTickBatch));
    CHECK(ops.totalRemoveCalls == 10);
    CHECK(ops.totalAddCalls == 10);
    CHECK(ops.writePlateCalls == 1 && ops.lastWrittenPlate == "KURO 99");
    CHECK(ops.engineOnCalls == 1);
    {
        kuro::EntityHandle16 afterVeh{};
        CHECK(ops.getPedVehicle(ops.playerPed, afterVeh) && afterVeh == ops.currentVeh);  // No forced warp into spawned car!
    }
    CHECK(ops.setLightsCalls == static_cast<int>(kCosmeticLightGroups.size()));
    CHECK(ops.releaseModelCalls == 1);
    CHECK(ops.deleteEntityCalls == 0);

    // Multi-same-model pre-existing ambiguity test:
    // Even with TWO pre-existing same-model vehicles near spawnPos, startSpawn fails closed
    // IMMEDIATELY before requesting model, creating, mutating, or deleting either vehicle!
    MockSavedVehicleOps ambOps;
    ambOps.preExistingVeh         = {0x9999u, 0x9u};
    ambOps.secondPreExistingVeh   = {0x999Au, 0x9u};
    ambOps.recoverReturnsPreExist = true;
    ambOps.spawnEntityAppears     = false;
    SavedVehicleController ambCtrl(store, ambOps);
    CHECK(!ambCtrl.startSpawn(savedName, false, 10000u, fb));
    CHECK(!ambCtrl.isBusy());
    CHECK(fb.find("ambiguous") != std::string::npos);
    CHECK(ambOps.createCalls == 0);
    CHECK(ambOps.deleteEntityCalls == 0);
    CHECK(ambOps.totalRemoveCalls == 0 && ambOps.totalAddCalls == 0);

    // Late-arriving same-model vehicle during WaitingModel ALSO fails closed BEFORE createVehicleQueued!
    MockSavedVehicleOps lateAmbOps;
    lateAmbOps.secondPreExistingVeh   = {0x999Bu, 0x9u};
    lateAmbOps.preExistingArrivesLate = true;
    lateAmbOps.modelLoadAfterPolls    = 1;
    SavedVehicleController lateAmbCtrl(store, lateAmbOps);
    CHECK(lateAmbCtrl.startSpawn(savedName, false, 12000u, fb));
    done = false;
    ok   = false;
    nowMs = 12000u;
    for (int step = 0; step < 20 && !done; ++step) {
        nowMs += 150u;
        done = lateAmbCtrl.tick(nowMs, false, ok, fb);
    }
    CHECK(done && !ok);
    CHECK(fb.find("ambiguous") != std::string::npos);
    CHECK(lateAmbOps.createCalls == 0);
    CHECK(lateAmbOps.deleteEntityCalls == 0);
    CHECK(lateAmbOps.releaseModelCalls == 1);

    // Dirt / health / light setter failures trigger partialFailure:
    for (int failKind = 0; failKind < 3; ++failKind) {
        MockSavedVehicleOps setterOps;
        setterOps.modelLoadAfterPolls = 1;
        setterOps.createBusyCount     = 0;
        if (failKind == 0) setterOps.failSetDirt         = true;
        if (failKind == 1) setterOps.failSetEngineHealth = true;
        if (failKind == 2) setterOps.failSetLight        = true;
        SavedVehicleController setterCtrl(store, setterOps);
        CHECK(setterCtrl.startSpawn(savedName, false, 15000u + static_cast<uint64_t>(failKind) * 1000u, fb));
        done = false;
        ok   = false;
        nowMs = 15000u + static_cast<uint64_t>(failKind) * 1000u;
        for (int step = 0; step < 80 && !done; ++step) {
            nowMs += 200u;
            done = setterCtrl.tick(nowMs, false, ok, fb);
        }
        CHECK(done && ok);
        CHECK(fb.find("some customization could not be restored") != std::string::npos);
        CHECK(setterOps.releaseModelCalls == 1);
    }

    // Capture-before-name-prompt + Rename collision test:
    // Capture snapshot while in car, exit car BEFORE confirming name, verify saved snapshot intact!
    MockSavedVehicleOps capOps;
    capOps.currentPlateText = "SNAP 1";
    SavedVehicleController capCtrl(store, capOps);
    std::string suggested;
    CHECK(capCtrl.beginCaptureForNamePrompt(suggested, fb));
    CHECK(capCtrl.hasPendingCapture() && !suggested.empty());
    // Simulate player exiting vehicle before pressing Confirm Save
    capOps.currentVeh = {};
    // Duplicate name rejected case-insensitively while keeping pendingCapture intact!
    std::string dupOut;
    CHECK(!capCtrl.commitPendingCaptureWithName(savedName, dupOut, fb));
    CHECK(capCtrl.hasPendingCapture());
    // Valid custom name commits the pre-captured snapshot even though player is now on foot!
    std::string committedName;
    CHECK(capCtrl.commitPendingCaptureWithName("My Custom Ride", committedName, fb));
    CHECK(!capCtrl.hasPendingCapture() && committedName == "My Custom Ride");
    const auto* customSaved = store.findByNameInsensitive("my custom ride");
    CHECK(customSaved != nullptr && customSaved->plateText == "SNAP 1");
    // Rename rejects case-insensitive collision and succeeds on valid new name
    std::string renamedOut;
    CHECK(!capCtrl.renameSavedVehicle("My Custom Ride", savedName, renamedOut, fb));
    CHECK(capCtrl.renameSavedVehicle("My Custom Ride", "Street Beast", renamedOut, fb));
    CHECK(renamedOut == "Street Beast" && store.findByNameInsensitive("street beast") != nullptr);
    CHECK(store.findByNameInsensitive("My Custom Ride") == nullptr);

    // Partial customization mismatch reports honestly instead of claiming exact restoration
    MockSavedVehicleOps partOps;
    partOps.modelLoadAfterPolls = 1;
    partOps.createBusyCount     = 0;
    partOps.dropAddMod          = true;  // Adds never stick -> verify fails after 4s
    SavedVehicleController partCtrl(store, partOps);
    CHECK(partCtrl.startSpawn(savedName, false, 20000u, fb));
    done = false;
    ok   = false;
    nowMs = 20000u;
    for (int step = 0; step < 200 && !done; ++step) {
        nowMs += 200u;
        done = partCtrl.tick(nowMs, false, ok, fb);
    }
    CHECK(done && ok);
    CHECK(fb.find("some customization could not be restored") != std::string::npos);
    CHECK(partOps.releaseModelCalls == 1);

    // Live cancel (ped changed) deletes verified newly-spawned vehicle & releases model once
    MockSavedVehicleOps cancelOps;
    cancelOps.modelLoadAfterPolls = 1;
    cancelOps.createBusyCount     = 0;
    SavedVehicleController cancelCtrl(store, cancelOps);
    CHECK(cancelCtrl.startSpawn(savedName, false, 30000u, fb));
    // Advance until RecoveringEntity recovers spawnedVeh
    nowMs = 30000u;
    for (int step = 0; step < 10 && cancelCtrl.phase() != SpawnPhase::SettlingModkit; ++step) {
        nowMs += 150u;
        (void)cancelCtrl.tick(nowMs, false, ok, fb);
    }
    CHECK(cancelCtrl.phase() == SpawnPhase::SettlingModkit);
    // Change player ped -> must cancel, delete newly-spawned car, release model once!
    cancelOps.playerPed = {0x9001u, 0x1u};
    nowMs += 150u;
    CHECK(cancelCtrl.tick(nowMs, false, ok, fb) && !ok);
    CHECK(cancelOps.deleteEntityCalls == 1 && cancelOps.lastDeleted == cancelOps.spawnedVeh);
    CHECK(cancelOps.releaseModelCalls == 1);

    // Unload cancel invokes ZERO natives (safe inside VISE_PLUGIN_SHUTDOWN)
    MockSavedVehicleOps unloadOps;
    SavedVehicleController unloadCtrl(store, unloadOps);
    CHECK(unloadCtrl.startSpawn(savedName, false, 40000u, fb));
    const int beforeUnloadCalls = unloadOps.totalNativeCalls;
    unloadCtrl.cancel("Plugin unloading", /*unloading=*/true);
    CHECK(!unloadCtrl.isBusy());
    CHECK(unloadOps.totalNativeCalls == beforeUnloadCalls);

    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

void testMenuPaginationAndStoryLockPolicy() {
    struct DummyBridge final : kuro::IGameBridge {
        kuro::StoryState story{true, false, false};
        bool readStory(kuro::StoryState& out) override { out = story; return true; }
        bool readCharacter(int, kuro::CharacterView&) override { return false; }
        bool writeCharacter(int, int, float, bool, bool, int) override { return false; }
        bool readFocus(bool&, float&) override { return false; }
        bool chargeFocus(bool) override { return false; }
    };
    struct DummySubs final : kuro::IIntegratedSubmodules {
        bool devMode = true;
        kuro::SavedVehiclesView sv{};
        int saveCalls = 0, commitCalls = 0, cancelCalls = 0, renameCalls = 0, spawnCalls = 0, overwriteCalls = 0, deleteCalls = 0;
        std::string lastCommitName, lastRenameOld, lastRenameNew;
        bool queryDevMode() const noexcept override { return devMode; }
        kuro::PlayerControlView queryPlayerControlView() override { return {}; }
        bool togglePlayerControl(std::string&) override { return false; }
        bool togglePlayerControlVehicle(std::string&) override { return false; }
        bool togglePlayerControlReleaseMode(std::string&) override { return false; }
        kuro::CameraFixView queryCameraFixView(bool, bool) override { return {}; }
        bool toggleCameraFix(std::string&) override { return false; }
        bool toggleCameraFixSuppressVehicle(std::string&) override { return false; }
        bool toggleCameraFixExitCinematics(std::string&) override { return false; }
        bool toggleCameraFixDiagnostics(std::string&) override { return false; }
        void onStoryLockChanged(bool) override {}
        bool reloadUnifiedConfig(std::string&) override { return false; }
        kuro::SavedVehiclesView querySavedVehiclesView() override { return sv; }
        bool beginSaveVehicleCapture(std::string& sug, std::string& fb) override { ++saveCalls; sug = "Car #11"; fb = "Captured"; return true; }
        bool commitSaveVehicleCapture(const std::string& chosen, std::string& out, std::string& fb) override {
            ++commitCalls;
            lastCommitName = chosen;
            out = chosen;
            fb = "Saved " + chosen;
            return true;
        }
        void cancelSaveVehicleCapture() override { ++cancelCalls; }
        bool renameSavedVehicle(const std::string& oldN, const std::string& newN, std::string& out, std::string& fb) override {
            ++renameCalls;
            lastRenameOld = oldN;
            lastRenameNew = newN;
            out = newN;
            for (auto& e : sv.entries) {
                if (e.name == oldN) e.name = newN;
            }
            fb = "Renamed to " + newN;
            return true;
        }
        bool saveCurrentVehicle(std::string& n, std::string& fb) override { ++saveCalls; n = "Car #1"; fb = "Saved"; return true; }
        bool spawnSavedVehicle(const std::string&, bool, std::string& fb) override { ++spawnCalls; fb = "Spawning"; return true; }
        bool overwriteSavedVehicle(const std::string&, std::string& fb) override { ++overwriteCalls; fb = "Overwrote"; return true; }
        bool deleteSavedVehicle(const std::string&, std::string& fb) override { ++deleteCalls; fb = "Deleted"; return true; }
    };

    DummyBridge bridge;
    DummySubs subs;
    subs.sv.loaded = true;
    subs.sv.writable = true;
    subs.sv.captureReady = true;
    subs.sv.spawnReady = true;
    subs.sv.inVehicle = true;
    for (int i = 1; i <= 10; ++i) {
        subs.sv.entries.push_back({"Car #" + std::to_string(i), "0x1", "PLT" + std::to_string(i), 5u, 2u});
    }

    kuro::FeatureService svc(bridge, &subs);
    kuro::MenuModel model;
    model.open = true;

    // DevMode OFF: Home hides Saved Vehicles, SavedVehicles* pages bounce back to Home,
    // and mutating Saved Vehicles actions fail closed with a DevMode message.
    subs.devMode = false;
    model.page = kuro::Page::Home;
    model.rebuild(svc.snapshot());
    for (const auto& r : model.rows) {
        CHECK(r.label != "Saved Vehicles");
    }
    for (const kuro::Page p : {kuro::Page::SavedVehicles, kuro::Page::SavedVehicleDetail,
                               kuro::Page::SavedVehicleNamePrompt, kuro::Page::SavedVehicleDeleteConfirm}) {
        model.page = p;
        model.namePromptMode = kuro::NamePromptMode::SaveNew;
        model.rebuild(svc.snapshot());
        CHECK(model.page == kuro::Page::Home);
        CHECK(model.namePromptMode == kuro::NamePromptMode::None);
    }
    svc.apply({kuro::ActionType::SaveCurrentVehicle, 0, -1, 0, 0.0f, {}}, model);
    CHECK(subs.saveCalls == 0 && model.feedback.find("DevMode") != std::string::npos);
    svc.apply({kuro::ActionType::CommitSavedVehicleName, 0, -1, 0, 0.0f, "Street Racer"}, model);
    CHECK(subs.commitCalls == 0 && subs.renameCalls == 0 && model.feedback.find("DevMode") != std::string::npos);
    svc.apply({kuro::ActionType::SpawnSavedVehicle, 0, -1, 0, 0.0f, "Car #1"}, model);
    CHECK(subs.spawnCalls == 0 && model.feedback.find("DevMode") != std::string::npos);
    svc.apply({kuro::ActionType::OverwriteSavedVehicle, 0, -1, 0, 0.0f, "Car #1"}, model);
    CHECK(subs.overwriteCalls == 0 && model.feedback.find("DevMode") != std::string::npos);
    svc.apply({kuro::ActionType::ConfirmDeleteSavedVehicle, 0, -1, 0, 0.0f, "Car #1"}, model);
    CHECK(subs.deleteCalls == 0 && model.feedback.find("DevMode") != std::string::npos);
    // Cancel cleanup remains permitted even when DevMode is OFF.
    model.namePromptMode = kuro::NamePromptMode::SaveNew;
    svc.apply({kuro::ActionType::CancelSavedVehicleName, 0, -1, 0, 0.0f, {}}, model);
    CHECK(subs.cancelCalls == 1 && model.namePromptMode == kuro::NamePromptMode::None);

    // DevMode ON: Home shows Saved Vehicles with DevMode warning and pages work normally.
    subs.devMode = true;
    model.page = kuro::Page::Home;
    model.rebuild(svc.snapshot());
    bool foundSavedRow = false;
    for (const auto& r : model.rows) {
        if (r.label == "Saved Vehicles") {
            foundSavedRow = true;
            CHECK(r.detail.find(kuro::kDevModeWarning) != std::string::npos);
        }
    }
    CHECK(foundSavedRow);

    model.page = kuro::Page::SavedVehicles;
    model.rebuild(svc.snapshot());
    // Page 0: Save + 8 entries + Next Page = 10 rows (<= kMaxRows=12)
    CHECK(model.rows.size() == 10u && model.rows.size() <= static_cast<std::size_t>(kuro::kMaxRows));
    CHECK(model.rows[0].label == "Save Current Vehicle");
    CHECK(model.rows[9].label == "Next Page >");

    // Flip to Page 1 -> Save + 2 entries + Prev Page = 4 rows
    model.selected = 9;
    (void)model.handle({false, false, false, false, false, false, true});
    model.rebuild(svc.snapshot());
    CHECK(model.savedVehiclesPage == 1 && model.rows.size() == 4u);
    CHECK(model.rows[3].label == "< Previous Page");

    // Open detail page for Car #9 while Story Lock blocks (mission=true)
    bridge.story.mission = true;
    model.selected = 1;  // Car #9
    (void)model.handle({false, false, false, false, false, false, true});
    CHECK(model.page == kuro::Page::SavedVehicleDetail && model.selectedSavedVehicleName == "Car #9");
    model.rebuild(svc.snapshot());
    CHECK(model.rows.size() == 6u);
    CHECK(model.rows[1].label == "Spawn Vehicle" && !model.rows[1].enabled);
    CHECK(model.rows[2].label == "Overwrite With Current" && model.rows[2].enabled);
    CHECK(model.rows[3].label == "Rename" && model.rows[3].enabled);
    CHECK(model.rows[4].label == "Delete" && model.rows[4].enabled);

    // FeatureService enforces Story Lock on SpawnSavedVehicle ONLY
    svc.apply({kuro::ActionType::SpawnSavedVehicle, 0, -1, 0, 0.0f, "Car #9"}, model);
    CHECK(subs.spawnCalls == 0);
    // SaveCurrentVehicle captures and opens Page::SavedVehicleNamePrompt
    svc.apply({kuro::ActionType::SaveCurrentVehicle, 0, -1, 0, 0.0f, {}}, model);
    CHECK(subs.saveCalls == 1 && model.page == kuro::Page::SavedVehicleNamePrompt);
    CHECK(model.namePromptMode == kuro::NamePromptMode::SaveNew && model.namePromptDraft == "Car #11");
    model.rebuild(svc.snapshot());
    CHECK(model.rows.size() == 7u && model.rows[1].label == "Confirm Save" && model.rows[1].enabled);
    // Pick preset ("Street Racer") and confirm save
    model.selected = 2;  // Preset Label
    (void)model.handle({false, false, false, false, false, true, false});  // Right -> Street Racer
    (void)model.handle({false, false, false, false, false, false, true});  // Enter -> apply preset
    CHECK(model.namePromptDraft == "Street Racer");
    model.rebuild(svc.snapshot());
    model.selected = 1;  // Confirm Save
    const auto commitAct = model.handle({false, false, false, false, false, false, true});
    CHECK(commitAct.type == kuro::ActionType::CommitSavedVehicleName && commitAct.targetName == "Street Racer");
    svc.apply(commitAct, model);
    CHECK(subs.commitCalls == 1 && subs.lastCommitName == "Street Racer" && model.page == kuro::Page::SavedVehicles);

    // Rename UX with case-insensitive collision check on Detail page
    model.selectedSavedVehicleName = "Car #9";
    model.page = kuro::Page::SavedVehicleDetail;
    model.rebuild(svc.snapshot());
    model.selected = 3;  // Rename
    (void)model.handle({false, false, false, false, false, false, true});
    CHECK(model.page == kuro::Page::SavedVehicleNamePrompt && model.namePromptMode == kuro::NamePromptMode::RenameExisting);
    // Typing colliding name "car #1" disables Confirm Rename!
    model.namePromptDraft = "car #1";
    model.rebuild(svc.snapshot());
    CHECK(model.rows[1].label == "Confirm Rename" && !model.rows[1].enabled);
    // Non-colliding name enables Confirm Rename and applies rename
    model.namePromptDraft = "Night Hawk";
    model.rebuild(svc.snapshot());
    CHECK(model.rows[1].enabled);
    model.selected = 1;
    const auto renAct = model.handle({false, false, false, false, false, false, true});
    CHECK(renAct.type == kuro::ActionType::CommitSavedVehicleName && renAct.targetName == "Night Hawk");
    svc.apply(renAct, model);
    CHECK(subs.renameCalls == 1 && subs.lastRenameOld == "Car #9" && subs.lastRenameNew == "Night Hawk");
    CHECK(model.page == kuro::Page::SavedVehicleDetail && model.selectedSavedVehicleName == "Night Hawk");

    svc.apply({kuro::ActionType::OverwriteSavedVehicle, 0, -1, 0, 0.0f, "Night Hawk"}, model);
    CHECK(subs.overwriteCalls == 1);

    // Free roam allows SpawnSavedVehicle
    bridge.story.mission = false;
    svc.apply({kuro::ActionType::SpawnSavedVehicle, 0, -1, 0, 0.0f, "Night Hawk"}, model);
    CHECK(subs.spawnCalls == 1);

    // Delete confirm flow
    model.rebuild(svc.snapshot());
    model.selected = 4;  // Delete
    (void)model.handle({false, false, false, false, false, false, true});
    CHECK(model.page == kuro::Page::SavedVehicleDeleteConfirm);
    model.rebuild(svc.snapshot());
    CHECK(model.rows.size() == 3u && model.rows[1].label == "Confirm Delete");
    model.selected = 1;
    const auto delAct = model.handle({false, false, false, false, false, false, true});
    CHECK(delAct.type == kuro::ActionType::ConfirmDeleteSavedVehicle && delAct.targetName == "Night Hawk");
    svc.apply(delAct, model);
    CHECK(subs.deleteCalls == 1 && model.page == kuro::Page::SavedVehicles);
}

void testPlateCompatSplitTargetTier() {
    mm::PeIdentity goodPe{};
    goodPe.valid       = true;
    goodPe.machine     = 0x8664u;
    goodPe.coffStamp   = mm::kExpectedCoffStamp;
    goodPe.sizeOfImage = mm::kExpectedPeImageSize;

    const auto missPlate = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u, 18u, 5u, 5u, 8u, 4u, 2u, 4u);
    CHECK(missPlate.coreMatched && !missPlate.plateCompatMatched);
    CHECK(missPlate.plateCompatVa(mm::kRvaPlateSetText) == 0u);
    CHECK(!kuro::saved_veh::plateCompatAvailable(missPlate));

    const auto fullPlate = mm::evaluateSplitTargetIdentity(goodPe, 0x140000000ull, 8u, 6u, 18u, 5u, 5u, 8u, 4u, 2u, 5u);
    CHECK(fullPlate.coreMatched && fullPlate.plateCompatMatched);
    CHECK(fullPlate.plateCompatVa(mm::kRvaPlateSetText) == 0x140000000ull + mm::kRvaPlateSetText);
    // Synthetic unmapped imageBase must still be rejected by VirtualQuery executable-page guard.
    CHECK(!kuro::saved_veh::plateCompatAvailable(fullPlate));
}

}  // namespace

int main() {
    testPureHelpersAndPlateSanitize();
    testStoreJsonAndAtomicSafety();
    testControllerCaptureSpawnAndSafety();
    testMenuPaginationAndStoryLockPolicy();
    testPlateCompatSplitTargetTier();

    std::cout << "saved_vehicles_tests: " << g_passed << " passed, " << g_failed << " failed\n";
    return g_failed == 0 ? 0 : 1;
}
