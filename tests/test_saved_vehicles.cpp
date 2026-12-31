#include "../src/saved_vehicles/kerosene_veh_data.h"
#include "../src/saved_vehicles/kerosene_vmods.h"
#include "../src/saved_vehicles/plate_compat.h"
#include "../src/saved_vehicles/saved_vehicles.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

int g_checks   = 0;
int g_failures = 0;

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        ++g_checks;                                                                      \
        if (!(cond)) {                                                                   \
            ++g_failures;                                                                \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
        }                                                                                \
    } while (0)

using kuro::EntityHandle16;
using namespace kuro::saved_veh;

// Deterministic mock implementing ISavedVehicleOps to verify Kerosene 1:1 capture,
// kit/bodyless-preset restore, slot fitting + kit-free gameAdd fallback, loose parts,
// dirt/plate restore, Spawn Vehicle, and Put On This Vehicle offline.
class FakeSavedVehicleOps final : public ISavedVehicleOps {
public:
    struct VehState {
        uint64_t                   modelHash = 0u;
        Vec3f                      pos{};
        float                      heading   = 0.0f;
        uint32_t                   kit       = 0u;
        std::vector<uint32_t>      slotOrder{};
        std::map<uint32_t, uint32_t> slotItems{};
        std::vector<uint32_t>      fittedParts{};
        float                      dirt      = 0.0f;
        std::string                plateText{};
        bool                       engineOn  = false;
        bool                       mission   = false;
    };

    bool captureCap    = true;
    bool spawnCap      = true;
    bool vmodsCap      = true;
    bool presetCap          = true;
    bool plateCap           = true;
    bool failNextPlateWrite = false;

    EntityHandle16 playerPed{1u, 1u};
    EntityHandle16 playerVeh{};
    std::map<uint64_t, VehState> vehicles;  // keyed by lo
    std::unordered_map<uint64_t, bool> loadedModels;

    // Items refused by _ADD_MOD_ITEM_TO_VEHICLE (forces Kerosene gameAdd fallback!)
    std::vector<uint32_t> nativeRefusedItems;
    // Map item -> slot so mock addModItemNative / addPartsGameDirect updates slotItems too
    std::unordered_map<uint32_t, uint32_t> itemToSlot;

    int createCalls       = 0;
    int presetApplyCalls  = 0;
    int nativeFitCalls    = 0;
    int nativeRemoveCalls = 0;
    int gameAddCalls      = 0;
    uint32_t lastAppliedPreset = 0u;
    uint64_t nextSpawnId  = 500u;

    void addVeh(EntityHandle16 h, VehState st) { vehicles[h.lo] = std::move(st); }

    void ensureProbed() noexcept override {}
    bool canCapture() const noexcept override { return captureCap; }
    bool canSpawn() const noexcept override { return spawnCap; }
    bool vmodsSupported() const noexcept override { return vmodsCap; }
    bool presetSupported() const noexcept override { return presetCap; }
    bool plateTextSupported() const noexcept override { return plateCap; }

    bool getPlayerPed(EntityHandle16& pedOut) override { pedOut = playerPed; return pedOut.valid(); }
    bool getPedVehicle(const EntityHandle16& ped, EntityHandle16& vehOut) override {
        if (ped != playerPed) return false;
        vehOut = playerVeh;
        return vehOut.valid();
    }
    bool doesEntityExist(const EntityHandle16& ent) override {
        if (!ent.valid()) return false;
        if (ent == playerPed) return true;
        return vehicles.count(ent.lo) > 0u;
    }
    bool getEntityModel(const EntityHandle16& ent, uint64_t& modelOut) override {
        auto it = vehicles.find(ent.lo);
        if (it == vehicles.end()) return false;
        modelOut = it->second.modelHash;
        return true;
    }
    bool getEntityCoords(const EntityHandle16& ent, Vec3f& coordsOut) override {
        if (ent == playerPed) { coordsOut = {10.0f, 20.0f, 5.0f}; return true; }
        auto it = vehicles.find(ent.lo);
        if (it == vehicles.end()) return false;
        coordsOut = it->second.pos;
        return true;
    }
    bool getEntityHeading(const EntityHandle16& ent, float& headingRadOut) override {
        if (ent == playerPed) { headingRadOut = 0.0f; return true; }
        auto it = vehicles.find(ent.lo);
        if (it == vehicles.end()) return false;
        headingRadOut = it->second.heading;
        return true;
    }
    bool setEntityAsMissionEntity(const EntityHandle16& ent, bool, bool) override {
        auto it = vehicles.find(ent.lo);
        if (it == vehicles.end()) return false;
        it->second.mission = true;
        return true;
    }
    bool deleteEntityDeferred(const EntityHandle16& ent) override {
        return vehicles.erase(ent.lo) > 0u;
    }

    bool isModelValidVehicle(uint64_t modelHash) override { return modelHash != 0u; }
    bool requestModel(uint64_t modelHash) override { loadedModels[modelHash] = true; return true; }
    bool hasModelLoaded(uint64_t modelHash) override { return loadedModels[modelHash]; }
    bool setModelAsNoLongerNeeded(uint64_t) override { return true; }
    bool requestCollisionAtCoord(Vec3f) override { return true; }

    int32_t createVehicleQueued(uint64_t modelHash, Vec3f pos, float headingRad) override {
        ++createCalls;
        EntityHandle16 h{nextSpawnId++, 1u};
        VehState st{};
        st.modelHash = modelHash;
        st.pos       = pos;
        st.heading   = headingRad;
        st.kit       = 0xDE7B4163u;  // plain kit initially
        st.slotOrder = {0xFDB508CBu, 0x96853611u, 0x975AC445u};
        st.slotItems[0xFDB508CBu] = 0xAAAAAAAAu;  // default factory paint
        st.slotItems[0x96853611u] = 0xBBBBBBBBu;  // factory secondary
        st.slotItems[0x975AC445u] = 0xCCCCCCCCu;  // factory spoiler/rims to be stripped when saved as 0
        st.fittedParts = {0xD4F4F125u, 0xAAAAAAAAu, 0xBBBBBBBBu, 0xCCCCCCCCu};
        vehicles[h.lo] = std::move(st);
        return 1;
    }

    bool getClosestVehicle(Vec3f pos, float radius, uint64_t modelHash, int32_t, EntityHandle16& vehOut) override {
        vehOut = {};
        float best = radius + 1.0f;
        for (const auto& [id, st] : vehicles) {
            if (modelHash != 0u && st.modelHash != modelHash) continue;
            const float dx = st.pos.x - pos.x;
            const float dy = st.pos.y - pos.y;
            const float dz = st.pos.z - pos.z;
            const float d  = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (d <= radius && d < best) {
                best   = d;
                vehOut = {id, 1u};
            }
        }
        return vehOut.valid();
    }

    bool inspectVehicleKitAndSlots(const EntityHandle16& veh,
                                   uint32_t& kitOut,
                                   std::vector<uint32_t>& slotListOut) override {
        auto it = vehicles.find(veh.lo);
        if (it == vehicles.end() || !vmodsCap) return false;
        kitOut      = it->second.kit;
        slotListOut = it->second.slotOrder;
        return true;
    }

    int64_t readSlotItem(const EntityHandle16& veh, uint32_t slotHash) override {
        auto it = vehicles.find(veh.lo);
        if (it == vehicles.end()) return -1;
        auto sit = it->second.slotItems.find(slotHash);
        return (sit == it->second.slotItems.end()) ? 0 : static_cast<int64_t>(sit->second);
    }

    bool readFittedParts(const EntityHandle16& veh, std::vector<uint32_t>& partHashesOut) override {
        auto it = vehicles.find(veh.lo);
        if (it == vehicles.end() || !vmodsCap) return false;
        partHashesOut = it->second.fittedParts;
        return true;
    }

    bool addModItemNative(const EntityHandle16& veh, uint32_t itemHash) override {
        ++nativeFitCalls;
        auto it = vehicles.find(veh.lo);
        if (it == vehicles.end()) return false;
        if (std::find(nativeRefusedItems.begin(), nativeRefusedItems.end(), itemHash) != nativeRefusedItems.end()) {
            // Native runs cleanly but game ignores non-kit item!
            return true;
        }
        if (auto sl = itemToSlot.find(itemHash); sl != itemToSlot.end()) {
            it->second.slotItems[sl->second] = itemHash;
        }
        if (std::find(it->second.fittedParts.begin(), it->second.fittedParts.end(), itemHash) ==
            it->second.fittedParts.end()) {
            it->second.fittedParts.push_back(itemHash);
        }
        return true;
    }

    bool removeModItemNative(const EntityHandle16& veh, uint32_t itemHash) override {
        ++nativeRemoveCalls;
        auto it = vehicles.find(veh.lo);
        if (it == vehicles.end()) return false;
        for (auto& [sl, cur] : it->second.slotItems) {
            if (cur == itemHash) cur = 0u;
        }
        auto& fp = it->second.fittedParts;
        fp.erase(std::remove(fp.begin(), fp.end(), itemHash), fp.end());
        return true;
    }

    int addPartsGameDirect(const EntityHandle16& veh, const std::vector<uint32_t>& itemHashes) override {
        ++gameAddCalls;
        auto it = vehicles.find(veh.lo);
        if (it == vehicles.end()) return 0;
        int added = 0;
        for (uint32_t h : itemHashes) {
            if (auto sl = itemToSlot.find(h); sl != itemToSlot.end()) {
                it->second.slotItems[sl->second] = h;
            }
            if (std::find(it->second.fittedParts.begin(), it->second.fittedParts.end(), h) ==
                it->second.fittedParts.end()) {
                it->second.fittedParts.push_back(h);
            }
            ++added;
        }
        return added;
    }

    bool applyPresetByHash(const EntityHandle16& veh, uint32_t presetHash) override {
        ++presetApplyCalls;
        lastAppliedPreset = presetHash;
        auto it = vehicles.find(veh.lo);
        if (it == vehicles.end()) return false;
        // Simulate bodyless Stockade preset 0x526BC3A0 stripping body 0xD4F4F125!
        if (presetHash == 0x526BC3A0u) {
            it->second.kit = 0x9E5792E8u;
            auto& fp = it->second.fittedParts;
            fp.erase(std::remove(fp.begin(), fp.end(), 0xD4F4F125u), fp.end());
            fp.push_back(0xA47C7007u);
        }
        return true;
    }

    bool readPlateText(const EntityHandle16& veh, std::string& plateTextOut) override {
        auto it = vehicles.find(veh.lo);
        if (it == vehicles.end()) return false;
        plateTextOut = it->second.plateText;
        return true;
    }
    bool writePlateText(const EntityHandle16& veh, std::string_view plateText) override {
        if (failNextPlateWrite) {
            failNextPlateWrite = false;
            return false;
        }
        auto it = vehicles.find(veh.lo);
        if (it == vehicles.end()) return false;
        it->second.plateText = std::string(plateText);
        return true;
    }
    bool getDirtLevel(const EntityHandle16& veh, float& dirtOut) override {
        auto it = vehicles.find(veh.lo);
        if (it == vehicles.end()) return false;
        dirtOut = it->second.dirt;
        return true;
    }
    bool setDirtLevel(const EntityHandle16& veh, float dirt) override {
        auto it = vehicles.find(veh.lo);
        if (it == vehicles.end()) return false;
        it->second.dirt = dirt;
        return true;
    }
    bool setVehicleEngineOn(const EntityHandle16& veh, bool value, bool, bool) override {
        auto it = vehicles.find(veh.lo);
        if (it == vehicles.end()) return false;
        it->second.engineOn = value;
        return true;
    }
};

void testEmbeddedDataAndPresets() {
    CHECK(kVehicleModels.size() == 327u);
    CHECK(kKnownModSlots.size() == 196u);
    CHECK(kVehicleKitPresets.size() > 300u);

    const VehicleModelInfo* coq = findVehicleModelInfo(0x96F79E5E3405B7E9ull);
    CHECK(coq != nullptr);
    CHECK(std::string(coq->model) == "coquette4");
    CHECK(std::string(coq->displayName) == "Coquette D10");

    // Bodyless police presets (Stockade & Tempesta)
    CHECK(isBodylessPreset(0x526BC3A0u));
    CHECK(isBodylessPreset(0x6459677Bu));
    CHECK(isBodylessPreset(0x691E2C3Bu));
    CHECK(!isBodylessPreset(0x12345678u));
    CHECK(shouldKeepBodyPart(0x526BC3A0u, 0xD4F4F125u));
    CHECK(!shouldKeepBodyPart(0x526BC3A0u, 0xD7D5E0F2u));
    CHECK(shouldKeepBodyPart(0x691E2C3Bu, 0x5CB36189u));
}

void testStoreIniRoundTripAndErrors() {
    const auto tmpDir = std::filesystem::temp_directory_path() / L"kuro_sv_kerosene_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    SavedVehicleStore store;
    std::string err;
    CHECK(store.loadFromPluginDir(tmpDir, err));
    CHECK(store.isLoaded() && store.isWritable());
    CHECK(store.slotCount() == kStartSavedSlots);
    CHECK(store.entries().empty());

    SavedVehicleEntry e{};
    e.name      = "Pink Coquette";
    e.modelName = "coquette4";
    e.modelHash = 0x96F79E5E3405B7E9ull;
    e.kit       = 0xA547B790u;
    e.preset    = 0x5D4BA9DEu;
    e.dirt      = 0.25f;
    e.slots     = {{0xFDB508CBu, 0x11223344u}, {0x975AC445u, 0u}};  // includes empty slot:0!
    e.parts     = {0x11223344u, 0x778899AAu};
    e.plateText = "KURO01";

    CHECK(store.put(e, false, err));
    CHECK(store.entries().size() == 1u);
    CHECK(store.entries()[0].slotIndex == 1);

    // Duplicate name rejected when overwrite=false
    CHECK(!store.put(e, false, err));

    // Reload from disk and verify 1:1 round-trip
    SavedVehicleStore store2;
    CHECK(store2.loadFromPluginDir(tmpDir, err));
    CHECK(store2.entries().size() == 1u);
    const auto& got = store2.entries()[0];
    CHECK(got.name == "Pink Coquette");
    CHECK(got.modelName == "coquette4");
    CHECK(got.modelHash == 0x96F79E5E3405B7E9ull);
    CHECK(got.kit == 0xA547B790u && got.preset == 0x5D4BA9DEu);
    CHECK(got.slots.size() == 2u && got.slots[0].item == 0x11223344u && got.slots[1].item == 0u);
    CHECK(got.parts.size() == 2u && got.parts[1] == 0x778899AAu);
    CHECK(got.plateText == "KURO01");

    // Kerosene 8-field line (no plateText field) also parses cleanly
    SavedVehicleEntry k8{};
    CHECK(decodeKeroseneSavedLine(
        "My Lowline|lowline|0123456789ABCDEF|5542604E|00000000|-1.00|FDB508CB:1234,975AC445:0|1234,9999",
        k8, err));
    CHECK(k8.name == "My Lowline" && k8.kit == 0x5542604Eu && k8.dirt < 0.0f);
    CHECK(k8.slots.size() == 2u && k8.slots[1].item == 0u);
    CHECK(k8.parts.size() == 2u && k8.plateText.empty());

    // Add More Slots +10 up to 200
    int newCap = 0;
    CHECK(store2.addMoreSlots(newCap, err) && newCap == 20);
    CHECK(store2.rename("Pink Coquette", "Hot Pink Coquette", err));
    CHECK(store2.findByNameInsensitive("hot pink coquette") != nullptr);
    CHECK(store2.remove("hot pink coquette", err));
    CHECK(store2.entries().empty());

    // Malformed file fails closed and preserves existing bytes
    const auto badPath = store2.filePath();
    {
        std::ofstream f(badPath, std::ios::binary | std::ios::trunc);
        f << "slot.1 = broken_no_pipes\n";
    }
    SavedVehicleStore badStore;
    CHECK(!badStore.loadFromPluginDir(tmpDir, err));
    CHECK(!badStore.isWritable());
    CHECK(!badStore.put(e, false, err));

    std::filesystem::remove_all(tmpDir, ec);
}

void testSpawnAndApplyToCurrentKerosenePipeline() {
    const auto tmpDir = std::filesystem::temp_directory_path() / L"kuro_sv_pipeline_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    SavedVehicleStore store;
    std::string err;
    CHECK(store.loadFromPluginDir(tmpDir, err));

    FakeSavedVehicleOps ops;
    // Item -> slot map
    ops.itemToSlot[0x11111111u] = 0xFDB508CBu;  // Primary paint (will be REFUSED by native -> tests gameAdd fallback!)
    ops.itemToSlot[0x22222222u] = 0x96853611u;  // Secondary paint (accepted by native)
    ops.nativeRefusedItems.push_back(0x11111111u);

    // Put player in a custom Stockade with police kit + custom paint + empty slot + loose lightbar!
    const uint64_t stockadeKey = 0x96F79E5E3405B7E9ull;  // reuse valid key
    EntityHandle16 curVeh{100u, 1u};
    FakeSavedVehicleOps::VehState src{};
    src.modelHash = stockadeKey;
    src.pos       = {0.0f, 0.0f, 0.0f};
    src.kit       = 0x9E5792E8u;
    src.slotOrder = {0xFDB508CBu, 0x96853611u, 0x975AC445u};
    src.slotItems[0xFDB508CBu] = 0x11111111u;  // custom primary paint
    src.slotItems[0x96853611u] = 0x22222222u;  // custom secondary paint
    src.slotItems[0x975AC445u] = 0u;           // explicitly EMPTY slot
    src.fittedParts = {0x11111111u, 0x22222222u, 0x77777777u};  // 0x77777777 = loose lightbar outside slots!
    src.dirt        = 0.40f;
    src.plateText   = "POLICE1";
    ops.addVeh(curVeh, src);
    ops.playerVeh = curVeh;

    SavedVehicleController ctrl(store, ops);

    // 1. Capture -> Name prompt -> Commit
    std::string suggested, fb, savedName;
    CHECK(ctrl.beginCaptureForNamePrompt(suggested, fb));
    CHECK(suggested == "Coquette D10");
    CHECK(ctrl.commitPendingCaptureWithName("Custom Police", savedName, fb));
    CHECK(savedName == "Custom Police");

    // Verify captured 1:1 data
    const auto* saved = store.findByNameInsensitive("Custom Police");
    CHECK(saved != nullptr);
    CHECK(saved->kit == 0x9E5792E8u);
    CHECK(saved->slots.size() == 3u && saved->slots[2].item == 0u);
    CHECK(saved->parts.size() == 3u);
    CHECK(saved->plateText == "POLICE1");

    // Patch saved preset to bodyless Stockade preset 0x526BC3A0 to exercise applyKeepingBody too!
    SavedVehicleEntry withPreset = *saved;
    withPreset.preset = 0x526BC3A0u;
    CHECK(store.put(withPreset, true, err));

    // Move player on foot away from curVeh so spawn area is clear
    ops.playerVeh = {};

    // 2. Spawn Vehicle -> run state machine to completion
    uint64_t t = 1000u;
    CHECK(ctrl.startSpawn("Custom Police", /*storyBlocked=*/false, t, fb));
    CHECK(ctrl.isBusy());

    bool done = false, ok = false;
    for (int step = 0; step < 80 && !done; ++step) {
        t += 150u;
        done = ctrl.tick(t, /*storyBlocked=*/false, ok, fb);
    }
    CHECK(done && ok);
    CHECK(!ctrl.isBusy());
    CHECK(ops.createCalls == 1);
    CHECK(ops.presetApplyCalls == 1 && ops.lastAppliedPreset == 0x526BC3A0u);
    CHECK(ops.gameAddCalls >= 3);  // body keep + refused primary paint fallback + loose lightbar!

    // Inspect the spawned vehicle (id 500)
    const auto spawnedIt = ops.vehicles.find(500u);
    CHECK(spawnedIt != ops.vehicles.end());
    const auto& sp = spawnedIt->second;
    CHECK(sp.slotItems.at(0xFDB508CBu) == 0x11111111u);  // paint restored via gameAdd fallback!
    CHECK(sp.slotItems.at(0x96853611u) == 0x22222222u);  // secondary restored via native!
    CHECK(sp.slotItems.at(0x975AC445u) == 0u);           // factory item stripped!
    CHECK(std::find(sp.fittedParts.begin(), sp.fittedParts.end(), 0xD4F4F125u) != sp.fittedParts.end());  // body preserved!
    CHECK(std::find(sp.fittedParts.begin(), sp.fittedParts.end(), 0x77777777u) != sp.fittedParts.end());  // loose part added!
    CHECK(sp.plateText == "POLICE1");
    CHECK(sp.engineOn);

    // 3. Put On This Vehicle (same model vs wrong model)
    EntityHandle16 otherModelVeh{200u, 1u};
    FakeSavedVehicleOps::VehState wrongSt{};
    wrongSt.modelHash = 0x1234567890ABCDEFu;
    ops.addVeh(otherModelVeh, wrongSt);
    ops.playerVeh = otherModelVeh;
    CHECK(!ctrl.startApplyToCurrent("Custom Police", false, t, fb));
    CHECK(fb.find("another model") != std::string::npos);

    // Same model car -> Put On This Vehicle succeeds without spawning!
    EntityHandle16 sameCar{201u, 1u};
    FakeSavedVehicleOps::VehState plainSt{};
    plainSt.modelHash = stockadeKey;
    plainSt.kit       = 0xDE7B4163u;
    plainSt.slotOrder = {0xFDB508CBu, 0x96853611u, 0x975AC445u};
    plainSt.slotItems[0xFDB508CBu] = 0x99999999u;
    plainSt.slotItems[0x96853611u] = 0x88888888u;
    plainSt.slotItems[0x975AC445u] = 0x66666666u;
    plainSt.fittedParts = {0xD4F4F125u, 0x99999999u, 0x88888888u, 0x66666666u};
    ops.addVeh(sameCar, plainSt);
    ops.playerVeh = sameCar;

    const int createsBefore = ops.createCalls;
    CHECK(ctrl.startApplyToCurrent("Custom Police", false, t, fb));
    done = false;
    ok   = false;
    for (int step = 0; step < 80 && !done; ++step) {
        t += 150u;
        done = ctrl.tick(t, false, ok, fb);
    }
    CHECK(done && ok);
    CHECK(ops.createCalls == createsBefore);  // zero spawns!
    const auto& applied = ops.vehicles.at(201u);
    CHECK(applied.slotItems.at(0xFDB508CBu) == 0x11111111u);
    CHECK(applied.slotItems.at(0x96853611u) == 0x22222222u);
    CHECK(applied.slotItems.at(0x975AC445u) == 0u);
    CHECK(std::find(applied.fittedParts.begin(), applied.fittedParts.end(), 0x77777777u) != applied.fittedParts.end());
    CHECK(applied.plateText == "POLICE1");

    // Story Lock blocks both spawn and apply
    CHECK(!ctrl.startSpawn("Custom Police", /*storyBlocked=*/true, t, fb));
    CHECK(!ctrl.startApplyToCurrent("Custom Police", /*storyBlocked=*/true, t, fb));

    // Partial restoration warning MUST appear even when slots succeed (e.g., plate write fails)
    ops.vehicles[201u].slotItems[0x96853611u] = 0x88888888u;  // force a real slot diff so attempted > 0
    ops.plateCap = true;
    ops.failNextPlateWrite = true;
    CHECK(ctrl.startApplyToCurrent("Custom Police", /*storyBlocked=*/false, t, fb));
    done = false;
    ok   = false;
    for (int step = 0; step < 80 && !done; ++step) {
        t += 150u;
        done = ctrl.tick(t, false, ok, fb);
    }
    CHECK(done && ok);
    CHECK(fb.find("slots") != std::string::npos);
    CHECK(fb.find("partial restore") != std::string::npos);

    std::filesystem::remove_all(tmpDir, ec);
}

void testStoreFilesystemErrorsFailClosed() {
    const auto tmpDir = std::filesystem::temp_directory_path() / "kuro_sv_fserr_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);

    // 1. Non-absence Win32 path error (ERROR_INVALID_NAME from illegal '?' char) must fail closed
    {
        SavedVehicleStore store;
        std::string err;
        int newCount = 0;
        const auto badPath = tmpDir / "bad?name.ini";
        CHECK(!store.loadFromFile(badPath, err));
        CHECK(!store.isLoaded());
        CHECK(!store.isWritable());
        CHECK(!err.empty());

        SavedVehicleEntry e{};
        e.name      = "Should Fail";
        e.modelName = "banshee";
        e.modelHash = 0x1122334455667788ull;
        CHECK(!store.put(e, true, err));
        CHECK(!store.addMoreSlots(newCount, err));
    }

    // 2. Directory at target INI path must fail closed and refuse writes
    {
        const auto dirAsFile = tmpDir / "vehicles_saved.ini";
        std::filesystem::create_directories(dirAsFile, ec);
        SavedVehicleStore store;
        std::string err;
        int newCount = 0;
        CHECK(!store.loadFromFile(dirAsFile, err));
        CHECK(!store.isLoaded());
        CHECK(!store.isWritable());
        CHECK(!store.addMoreSlots(newCount, err));
    }

    std::filesystem::remove_all(tmpDir, ec);
}

}  // namespace

int main() {
    testEmbeddedDataAndPresets();
    testStoreIniRoundTripAndErrors();
    testSpawnAndApplyToCurrentKerosenePipeline();
    testStoreFilesystemErrorsFailClosed();
    std::printf("saved_vehicles_tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
