#include <windows.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "config.h"
#include "detour.h"
#include "event_ring.h"
#include "loader_guard.h"
#include "policy.h"
#include "target_image.h"
#include "types.h"
#include "vise_bridge.h"

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const char* expr, int line) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::printf("FAIL [line %d]: %s\n", line, expr);
    }
}

#define CHECK(expr) check((expr), #expr, __LINE__)

class FakeBridge final : public cf::IGameBridge {
public:
    bool                  targetMatched        = true;
    bool                  vehicleDetourActive  = true;
    bool                  cinematicNatives     = true;
    cf::GuardState        missionState         = cf::GuardState::Inactive;
    cf::GuardState        cutsceneState        = cf::GuardState::Inactive;
    cf::GuardState        cachedCutscene       = cf::GuardState::Unknown;
    cf::CamForceFlags     forceFlags{true, 0u, 0u, 0u};
    cf::TimeScaleSnapshot timeScale{true, 1.0f, 1.0f};
    bool                  rendering            = false;

    int                      clearCalls = 0;
    int                      exitCalls  = 0;
    std::vector<std::string> logs{};

    bool              isTargetMatched() const noexcept override { return targetMatched; }
    bool              isVehicleDetourInstalled() const noexcept override { return vehicleDetourActive; }
    bool              hasCinematicNatives() const noexcept override { return cinematicNatives; }
    cf::GuardState    readMissionState() const noexcept override { return missionState; }
    cf::GuardState    queryCutsceneState() override { return cutsceneState; }
    cf::CamForceFlags readCamForceFlags() const noexcept override { return forceFlags; }
    cf::TimeScaleSnapshot readTimeScale() const noexcept override { return timeScale; }
    bool              isCinematicCamRendering() override { return rendering; }
    void              triggerCinematicCamExit() override { ++exitCalls; }
    void              clearVehicleCamBitOnce() override { ++clearCalls; }
    void              setCachedCutsceneState(cf::GuardState state) noexcept override { cachedCutscene = state; }
    void              log(std::string_view message) override { logs.emplace_back(message); }
};

// 1. Default config is disabled and free-roam scoped + INI parsing.
void testDefaultConfigAndIniParsing() {
    const cf::Config def{};
    CHECK(def.enabled == false);
    CHECK(def.scope == cf::Scope::FreeRoam);
    CHECK(def.suppressVehicleCam == true);
    CHECK(def.exitActiveCinematics == true);
    CHECK(def.diagnostics == true);
    CHECK(def.hotkeyVk == 0x76);  // F7
    CHECK(def.exitRetryMs == 250u);
    CHECK(def.maxExitAttempts == 6u);
    CHECK(def.observeHeadshotRegister == true);

    cf::Config parsed{};
    cf::parseConfigText(
        "\xEF\xBB\xBF"
        "[CameraFix]\n"
        "Enabled = true\n"
        "Scope = always\n"
        "SuppressVehicleCam = false\n"
        "ExitActiveCinematics = false\n"
        "Diagnostics = false\n"
        "Hotkey = F8\n"
        "ExitRetryMs = 500\n"
        "MaxExitAttempts = 3\n"
        "ObserveHeadshotRegister = false\n",
        parsed);
    CHECK(parsed.enabled == true);
    CHECK(parsed.scope == cf::Scope::Always);
    CHECK(parsed.suppressVehicleCam == false);
    CHECK(parsed.exitActiveCinematics == false);
    CHECK(parsed.diagnostics == false);
    CHECK(parsed.hotkeyVk == 0x77);  // F8
    CHECK(parsed.exitRetryMs == 500u);
    CHECK(parsed.maxExitAttempts == 3u);
    CHECK(parsed.observeHeadshotRegister == false);

    // Clamp & unknown section safety
    cf::Config clamped{};
    cf::parseConfigText(
        "[Other]\nEnabled = true\n"
        "[CameraFix]\nExitRetryMs = 1\nMaxExitAttempts = 999\nHotkey = 0x76\nScope = off\n",
        clamped);
    CHECK(clamped.enabled == false);
    CHECK(clamped.scope == cf::Scope::Off);
    CHECK(clamped.exitRetryMs == 50u);
    CHECK(clamped.maxExitAttempts == 32u);
    CHECK(clamped.hotkeyVk == 0x76);
}

// 2. Mission/cutscene Active AND Unknown states fail closed in free_roam, not in always.
void testScopeMissionCutscenePolicy() {
    using G = cf::GuardState;

    cf::Config cfg{};
    cfg.enabled = true;

    cfg.scope = cf::Scope::FreeRoam;
    CHECK(cf::isSuppressionPermitted(cfg, G::Inactive, G::Inactive) == true);
    CHECK(cf::isSuppressionPermitted(cfg, G::Active, G::Inactive) == false);
    CHECK(cf::isSuppressionPermitted(cfg, G::Inactive, G::Active) == false);
    CHECK(cf::isSuppressionPermitted(cfg, G::Active, G::Active) == false);
    // Fail-closed unknown states in free_roam
    CHECK(cf::isSuppressionPermitted(cfg, G::Unknown, G::Inactive) == false);
    CHECK(cf::isSuppressionPermitted(cfg, G::Inactive, G::Unknown) == false);
    CHECK(cf::isSuppressionPermitted(cfg, G::Unknown, G::Unknown) == false);
    CHECK(cf::isSuppressionPermitted(cfg, G::Active, G::Unknown) == false);
    CHECK(cf::isSuppressionPermitted(cfg, G::Unknown, G::Active) == false);

    cfg.scope = cf::Scope::Always;
    CHECK(cf::isSuppressionPermitted(cfg, G::Inactive, G::Inactive) == true);
    CHECK(cf::isSuppressionPermitted(cfg, G::Active, G::Inactive) == true);
    CHECK(cf::isSuppressionPermitted(cfg, G::Inactive, G::Active) == true);
    CHECK(cf::isSuppressionPermitted(cfg, G::Active, G::Active) == true);
    CHECK(cf::isSuppressionPermitted(cfg, G::Unknown, G::Unknown) == true);

    cfg.scope = cf::Scope::Off;
    CHECK(cf::isSuppressionPermitted(cfg, G::Inactive, G::Inactive) == false);

    cfg.enabled = false;
    cfg.scope   = cf::Scope::Always;
    CHECK(cf::isSuppressionPermitted(cfg, G::Inactive, G::Inactive) == false);
}

// 3 & 4. Vehicle true -> original(false) when blocking; false -> false; inactive/unknown forwards unchanged.
void testVehicleHookDecisionMatrix() {
    using G = cf::GuardState;

    cf::Config cfg{};
    cfg.enabled            = true;
    cfg.scope              = cf::Scope::FreeRoam;
    cfg.suppressVehicleCam = true;

    // Blocking in free roam: true becomes false (never dropped), false stays false.
    const auto rTrue = cf::evaluateVehicleHook(cfg, true, G::Inactive, G::Inactive);
    CHECK(rTrue.forwardBool == false);
    CHECK(rTrue.action == cf::VehicleHookAction::ForcedFalseFromTrue);

    const auto rFalse = cf::evaluateVehicleHook(cfg, false, G::Inactive, G::Inactive);
    CHECK(rFalse.forwardBool == false);
    CHECK(rFalse.action == cf::VehicleHookAction::PassedFalseWhileBlock);

    // Passive during mission: forward original bool unchanged.
    const auto rMissionTrue = cf::evaluateVehicleHook(cfg, true, G::Active, G::Inactive);
    CHECK(rMissionTrue.forwardBool == true);
    CHECK(rMissionTrue.action == cf::VehicleHookAction::PassThrough);

    const auto rMissionFalse = cf::evaluateVehicleHook(cfg, false, G::Active, G::Inactive);
    CHECK(rMissionFalse.forwardBool == false);
    CHECK(rMissionFalse.action == cf::VehicleHookAction::PassThrough);

    // Passive during cutscene: forward original bool unchanged.
    const auto rCutTrue = cf::evaluateVehicleHook(cfg, true, G::Inactive, G::Active);
    CHECK(rCutTrue.forwardBool == true);
    CHECK(rCutTrue.action == cf::VehicleHookAction::PassThrough);

    // Unknown mission state MUST fail closed (pass through unchanged).
    const auto rUnkMission = cf::evaluateVehicleHook(cfg, true, G::Unknown, G::Inactive);
    CHECK(rUnkMission.forwardBool == true);
    CHECK(rUnkMission.action == cf::VehicleHookAction::PassThrough);

    // Unknown cutscene state MUST fail closed (pass through unchanged).
    const auto rUnkCut = cf::evaluateVehicleHook(cfg, true, G::Inactive, G::Unknown);
    CHECK(rUnkCut.forwardBool == true);
    CHECK(rUnkCut.action == cf::VehicleHookAction::PassThrough);

    // Master switch OFF: forward unchanged.
    cfg.enabled = false;
    const auto rOffTrue = cf::evaluateVehicleHook(cfg, true, G::Inactive, G::Inactive);
    CHECK(rOffTrue.forwardBool == true);
    CHECK(rOffTrue.action == cf::VehicleHookAction::PassThrough);

    // SuppressVehicleCam=false while Enabled=true: forward unchanged.
    cfg.enabled            = true;
    cfg.suppressVehicleCam = false;
    const auto rNoVeh = cf::evaluateVehicleHook(cfg, true, G::Inactive, G::Inactive);
    CHECK(rNoVeh.forwardBool == true);
    CHECK(rNoVeh.action == cf::VehicleHookAction::PassThrough);
}

// 5. Enabling mid-shot requests one clear through original(false).
void testEnableMidShotClearsOnce() {
    cf::Config cfg{};
    cfg.enabled              = false;
    cfg.scope                = cf::Scope::FreeRoam;
    cfg.suppressVehicleCam   = true;
    cfg.exitActiveCinematics = false;

    cf::CameraFixController ctrl(cfg);
    FakeBridge bridge{};
    bridge.forceFlags = {true, 0u, cf::kCamFlag3F7VehBit5, 0u};
    cf::LockFreeEventRing<128u> ring{};

    ctrl.tick(bridge, ring, 1000u);
    CHECK(bridge.clearCalls == 0);

    // Enable while in mission -> remains passive, zero clear calls.
    bridge.missionState = cf::GuardState::Active;
    ctrl.toggleEnabled(bridge);
    ctrl.tick(bridge, ring, 1100u);
    CHECK(bridge.clearCalls == 0);

    // Mission ends -> transitions into active free-roam suppression -> clears bit ONCE.
    bridge.missionState = cf::GuardState::Inactive;
    ctrl.tick(bridge, ring, 1200u);
    CHECK(bridge.clearCalls == 1);

    // Subsequent ticks while staying active -> no duplicate clears.
    ctrl.tick(bridge, ring, 1300u);
    ctrl.tick(bridge, ring, 1400u);
    CHECK(bridge.clearCalls == 1);

    // Toggle OFF then back ON -> clears once more on new active edge.
    ctrl.toggleEnabled(bridge);
    ctrl.tick(bridge, ring, 1500u);
    ctrl.toggleEnabled(bridge);
    ctrl.tick(bridge, ring, 1600u);
    CHECK(bridge.clearCalls == 2);
}

// 6. General force bits (and vehicle bit / unreadable flags) prevent director exit.
void testGeneralForceBitsPreventDirectorExit() {
    cf::Config cfg{};
    cfg.enabled              = true;
    cfg.scope                = cf::Scope::FreeRoam;
    cfg.suppressVehicleCam   = false;
    cfg.exitActiveCinematics = true;
    cfg.exitRetryMs          = 100u;

    cf::CameraFixController ctrl(cfg);
    FakeBridge bridge{};
    bridge.rendering = true;
    cf::LockFreeEventRing<128u> ring{};

    // General bit 6 on +0x3F6
    bridge.forceFlags = {true, cf::kCamFlag3F6GenBit6, 0u, 0u};
    ctrl.tick(bridge, ring, 1000u);
    CHECK(bridge.exitCalls == 0);

    // General bit 0 on +0x3F7
    bridge.forceFlags = {true, 0u, cf::kCamFlag3F7GenBit0, 0u};
    ctrl.tick(bridge, ring, 1200u);
    CHECK(bridge.exitCalls == 0);

    // General bit 1 on +0x3F9
    bridge.forceFlags = {true, 0u, 0u, cf::kCamFlag3F9GenBit1};
    ctrl.tick(bridge, ring, 1400u);
    CHECK(bridge.exitCalls == 0);

    // Vehicle bit 5 on +0x3F7
    bridge.forceFlags = {true, 0u, cf::kCamFlag3F7VehBit5, 0u};
    ctrl.tick(bridge, ring, 1600u);
    CHECK(bridge.exitCalls == 0);

    // Unreadable camera manager fails closed (no exit)
    bridge.forceFlags = {false, 0u, 0u, 0u};
    ctrl.tick(bridge, ring, 1800u);
    CHECK(bridge.exitCalls == 0);
    CHECK(ctrl.stats().exitGuardedByForce == 5u);

    // SM2 provider disabled (+0x3F7 bit 3 clear) skips _TRIGGER_CINEMATIC_CAM_EXIT to avoid stale bit 2
    bridge.forceFlags = {true, 0u, 0u, 0u};
    ctrl.tick(bridge, ring, 1900u);
    CHECK(bridge.exitCalls == 0);
    CHECK(ctrl.stats().exitGuardedByOnFoot == 1u);

    // All force bits clear AND SM2 provider enabled (+0x3F7 bit 3 = 0x08) -> director exit executes
    bridge.forceFlags = {true, 0u, cf::kCamFlag3F7InVehicleB3, 0u};
    ctrl.tick(bridge, ring, 2000u);
    CHECK(bridge.exitCalls == 1);
}

// 7. Exit retry rate limit and bounded attempt count.
void testExitRetryRateLimitAndBoundedAttempts() {
    cf::Config cfg{};
    cfg.enabled              = true;
    cfg.scope                = cf::Scope::FreeRoam;
    cfg.suppressVehicleCam   = false;
    cfg.exitActiveCinematics = true;
    cfg.exitRetryMs          = 250u;
    cfg.maxExitAttempts      = 3u;

    cf::CameraFixController ctrl(cfg);
    FakeBridge bridge{};
    bridge.rendering  = true;
    bridge.forceFlags = {true, 0u, cf::kCamFlag3F7InVehicleB3, 0u};
    cf::LockFreeEventRing<128u> ring{};

    ctrl.tick(bridge, ring, 1000u);  // attempt 1
    CHECK(bridge.exitCalls == 1);

    ctrl.tick(bridge, ring, 1100u);  // rate-limited (< 250ms)
    ctrl.tick(bridge, ring, 1249u);  // still rate-limited
    CHECK(bridge.exitCalls == 1);

    ctrl.tick(bridge, ring, 1250u);  // attempt 2
    CHECK(bridge.exitCalls == 2);

    ctrl.tick(bridge, ring, 1500u);  // attempt 3 (cap reached)
    CHECK(bridge.exitCalls == 3);

    // Further retries must stay suppressed while rendering remains true
    ctrl.tick(bridge, ring, 2000u);
    ctrl.tick(bridge, ring, 3000u);
    CHECK(bridge.exitCalls == 3);
    CHECK(ctrl.stats().exitSuppressedByCap == 2u);

    // Rendering transitions false -> resets attempt counter for next shot
    bridge.rendering = false;
    ctrl.tick(bridge, ring, 3100u);
    CHECK(ctrl.exitAttemptsInShot() == 0u);

    bridge.rendering = true;
    ctrl.tick(bridge, ring, 3200u);
    CHECK(bridge.exitCalls == 4);
}

// 8. Hotkey/INI transitions cannot install or remove detours mid-tick.
void testHotkeyAndIniCannotTouchDetoursMidTick() {
    cf::Config cfg{};
    cfg.enabled = false;
    cf::CameraFixController ctrl(cfg);
    FakeBridge bridge{};
    bridge.vehicleDetourActive = false;  // Simulate no detour installed
    cf::LockFreeEventRing<128u> ring{};

    // Toggle via hotkey and update via INI hot-reload -> bridge detour state never mutates,
    // and clearVehicleCamBitOnce is not called when detour isn't installed.
    ctrl.toggleEnabled(bridge);
    ctrl.tick(bridge, ring, 1000u);
    CHECK(bridge.vehicleDetourActive == false);
    CHECK(bridge.clearCalls == 0);

    cf::Config next = ctrl.config();
    next.scope      = cf::Scope::Always;
    ctrl.setConfig(next, &bridge);
    ctrl.tick(bridge, ring, 1200u);
    CHECK(bridge.vehicleDetourActive == false);
    CHECK(bridge.clearCalls == 0);
}

// 9. Wrong exe identity fails closed.
void testWrongExeIdentityFailsClosed() {
    // Build synthetic valid PE32+ header matching 1.0.2.1
    std::array<uint8_t, 512> pe{};
    pe[0] = 'M';
    pe[1] = 'Z';
    const uint32_t peOff = 0x80u;
    std::memcpy(pe.data() + 0x3Cu, &peOff, sizeof(peOff));
    pe[peOff + 0u] = 'P';
    pe[peOff + 1u] = 'E';
    const uint16_t machineAmd64 = 0x8664u;
    std::memcpy(pe.data() + peOff + 4u, &machineAmd64, sizeof(machineAmd64));
    const uint32_t stamp = cf::kExpectedCoffStamp;
    std::memcpy(pe.data() + peOff + 8u, &stamp, sizeof(stamp));
    const uint16_t optSize = 0xF0u;
    std::memcpy(pe.data() + peOff + 20u, &optSize, sizeof(optSize));
    const uint16_t pe32Plus = 0x020Bu;
    std::memcpy(pe.data() + peOff + 24u, &pe32Plus, sizeof(pe32Plus));
    const uint32_t imgSize = cf::kExpectedPeImageSize;
    std::memcpy(pe.data() + peOff + 24u + 56u, &imgSize, sizeof(imgSize));

    const cf::PeIdentity goodId = cf::parsePe32PlusHeader(pe);
    CHECK(goodId.valid == true);
    CHECK(cf::matchesExpectedPeIdentity(goodId) == true);

    // Wrong COFF timestamp fails closed
    auto badStamp = pe;
    const uint32_t wrongTs = 0x11223344u;
    std::memcpy(badStamp.data() + peOff + 8u, &wrongTs, sizeof(wrongTs));
    CHECK(cf::matchesExpectedPeIdentity(cf::parsePe32PlusHeader(badStamp)) == false);

    // Wrong SizeOfImage fails closed (stock scan), expanded size only accepted when explicitly corroborated
    auto badSize = pe;
    const uint32_t wrongSz = 0x01000000u;
    std::memcpy(badSize.data() + peOff + 24u + 56u, &wrongSz, sizeof(wrongSz));
    CHECK(cf::matchesExpectedPeIdentity(cf::parsePe32PlusHeader(badSize)) == false);
    CHECK(cf::matchesExpectedPeIdentity(cf::parsePe32PlusHeader(badSize), true) == false);

    auto expandedSize = pe;
    const uint32_t expSz = 0x0B073000u;
    std::memcpy(expandedSize.data() + peOff + 24u + 56u, &expSz, sizeof(expSz));
    CHECK(cf::matchesExpectedPeIdentity(cf::parsePe32PlusHeader(expandedSize), false) == false);
    CHECK(cf::matchesExpectedPeIdentity(cf::parsePe32PlusHeader(expandedSize), true) == true);

    // Corrupt magic fails closed
    auto badMagic = pe;
    badMagic[0] = 'X';
    CHECK(cf::parsePe32PlusHeader(badMagic).valid == false);

    // Live process scan inside test binary must fail closed (not the Americas 1.0.2.1 target executable)
    const cf::TargetImageMatch live = cf::locateAmericasImage();
    CHECK(live.matched == false);
    CHECK(live.imageBase == 0u);
}

// 10. Event ring drops newest safely without unbounded growth + rate limiter.
void testEventRingDropNewestAndRateLimit() {
    cf::LockFreeEventRing<8u> smallRing{};
    for (uint32_t i = 0u; i < 12u; ++i) {
        cf::HookEvent ev{};
        ev.kind          = cf::HookEventKind::VehicleSetter;
        ev.returnAddress = 0x1000u + i;
        const bool ok    = smallRing.tryPush(ev);
        if (i < 8u) {
            CHECK(ok == true);
        } else {
            CHECK(ok == false);  // drop-newest policy
        }
    }
    CHECK(smallRing.droppedCount() == 4u);

    // Verify FIFO retention of oldest 8 items (newest 4 dropped)
    for (uint32_t i = 0u; i < 8u; ++i) {
        cf::HookEvent out{};
        CHECK(smallRing.tryPop(out) == true);
        CHECK(out.returnAddress == (0x1000u + i));
    }
    cf::HookEvent empty{};
    CHECK(smallRing.tryPop(empty) == false);
    CHECK(smallRing.takeDroppedCount() == 4u);
    CHECK(smallRing.droppedCount() == 0u);

    // Verify push works again after drain
    cf::HookEvent after{};
    after.kind          = cf::HookEventKind::VehicleSetter;
    after.returnAddress = 0xBEEFu;
    CHECK(smallRing.tryPush(after) == true);
    CHECK(smallRing.tryPop(empty) == true);
    CHECK(empty.returnAddress == 0xBEEFu);

    // Verify controller hook-log rate limiting & read-only time-scale logging
    cf::Config cfg{};
    cfg.enabled              = false;
    cfg.diagnostics          = true;
    cfg.exitActiveCinematics = false;
    cf::CameraFixController ctrl(cfg);
    FakeBridge bridge{};
    cf::LockFreeEventRing<128u> bigRing{};
    for (uint32_t i = 0u; i < 30u; ++i) {
        cf::HookEvent ev{};
        ev.kind          = cf::HookEventKind::VehicleSetter;
        ev.returnAddress = 0x143CD0917ull;
        CHECK(bigRing.tryPush(ev) == true);
    }
    ctrl.tick(bridge, bigRing, 1000u);
    CHECK(ctrl.stats().loggedHookEvents == 16u);
    CHECK(ctrl.stats().rateLimitedHookEvents == 14u);

    // Time-scale transition diagnostic (read-only)
    bridge.timeScale = {true, 0.25f, 0.25f};
    ctrl.tick(bridge, bigRing, 2100u);
    CHECK(ctrl.stats().timeScaleTransitions == 1u);
}

// 11. x64 prologue relocator + live NearRelayAtomic and AbsTrampoline E8-relocating detour tests.
struct FakeCamMgr {
    uint8_t pad[0x400]{};
};

FakeCamMgr         g_fakeMgr{};
std::atomic<void*> g_testOrigVeh{nullptr};
std::atomic<bool>  g_testBlock{false};
std::atomic<int>   g_testDetourHits{0};

FakeCamMgr* __fastcall fakeGetCamMgr() noexcept {
    return &g_fakeMgr;
}

void __fastcall testVehicleDetour(uint8_t inByte) noexcept {
    g_testDetourHits.fetch_add(1, std::memory_order_relaxed);
    auto orig = reinterpret_cast<void(__fastcall*)(uint8_t)>(
        g_testOrigVeh.load(std::memory_order_acquire));
    if (!orig) return;
    if (g_testBlock.load(std::memory_order_acquire)) {
        orig(0u);  // A.1: always drive false, never return early!
    } else {
        orig(inByte);
    }
}

std::atomic<void*> g_testOrigHs{nullptr};
cf::EntityRef16    g_obsPed{};
uint8_t            g_obsArg2 = 0u;
uint8_t            g_obsArg3 = 0u;
cf::EntityRef16    g_origPed{};
uint8_t            g_origArg2 = 0u;
uint8_t            g_origArg3 = 0u;

void __fastcall fakeHeadshotTargetImpl(const cf::EntityRef16* ped, uint8_t a2, uint8_t a3) noexcept {
    if (ped) g_origPed = *ped;
    g_origArg2 = a2;
    g_origArg3 = a3;
}

void __fastcall testHeadshotObserver(const cf::EntityRef16* ped, uint8_t a2, uint8_t a3) noexcept {
    if (ped) g_obsPed = *ped;
    g_obsArg2 = a2;
    g_obsArg3 = a3;
    auto orig = reinterpret_cast<void(__fastcall*)(const cf::EntityRef16*, uint8_t, uint8_t)>(
        g_testOrigHs.load(std::memory_order_acquire));
    if (orig) orig(ped, a2, a3);
}

void testX64RelocatorAndLiveDetours() {
    // Verify pure relocator on exact 1.0.2.1 VehicleSetter bytes (7B near and 18B abs with E8).
    uint8_t outBuf[128]{};
    const auto rNear = cf::relocateX64Prologue(
        cf::kBytesVehicleSetter.data(), cf::kVehicleSetterNearPatchLen,
        0x143CE3340ull, outBuf, sizeof(outBuf));
    CHECK(rNear.ok == true);
    CHECK(rNear.outBytes == 7u);
    CHECK(rNear.relocCount == 0u);

    const auto rAbs = cf::relocateX64Prologue(
        cf::kBytesVehicleSetter.data(), cf::kVehicleSetterAbsPatchLen,
        0x143CE3340ull, outBuf, sizeof(outBuf));
    CHECK(rAbs.ok == true);
    CHECK(rAbs.relocCount == 1u);
    // 1 + 4 + 2 + 16 (relocated E8) + 6 = 29 bytes
    CHECK(rAbs.outBytes == 29u);
    // Verify relocated call target equals 0x144E761D0
    uint64_t decodedCallee = 0u;
    std::memcpy(&decodedCallee, outBuf + 7u + 8u, sizeof(decodedCallee));
    CHECK(decodedCallee == 0x144E761D0ull);

    // Verify pure relocator on exact 1.0.2.1 HeadshotReg bytes (8B near, 15B abs).
    const auto rHs = cf::relocateX64Prologue(
        cf::kBytesHeadshotReg.data(), cf::kHeadshotRegAbsPatchLen,
        0x143CDF8F0ull, outBuf, sizeof(outBuf));
    CHECK(rHs.ok == true);
    CHECK(rHs.outBytes == 15u);
    CHECK(rHs.relocCount == 0u);

    // Verify fail-closed refusal on RIP-relative ModRM (mov rax, [rip+disp32]) and short branch.
    const auto rFailRip = cf::relocateX64Prologue(
        cf::kBytesCamMgrGetter.data(), cf::kBytesCamMgrGetter.size(),
        0x144E761D0ull, outBuf, sizeof(outBuf));
    CHECK(rFailRip.ok == false);

    const uint8_t shortBranch[6] = {0x53u, 0x74u, 0x02u, 0x90u, 0x90u, 0x90u};
    const auto rFailJcc = cf::relocateX64Prologue(shortBranch, 5u, 0x140000000ull, outBuf, sizeof(outBuf));
    CHECK(rFailJcc.ok == false);

    // Build an executable replica of VehicleSetter (exact instruction sequence of 0x143CE3340!)
    // calling a nearby stub -> fakeGetCamMgr().
    uint8_t* page = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, 4096u, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    CHECK(page != nullptr);
    if (!page) return;

    uint8_t* setterCode = page;           // aligned to 4096 (16-byte aligned!)
    uint8_t* getterStub = page + 0x100u;  // within rel32 of setterCode

    // getterStub: FF 25 00 00 00 00 <u64 &fakeGetCamMgr>
    getterStub[0] = 0xFFu;
    getterStub[1] = 0x25u;
    getterStub[2] = 0x00u;
    getterStub[3] = 0x00u;
    getterStub[4] = 0x00u;
    getterStub[5] = 0x00u;
    const uint64_t getterAddr = reinterpret_cast<uint64_t>(&fakeGetCamMgr);
    std::memcpy(getterStub + 6u, &getterAddr, sizeof(getterAddr));

    // Copy exact 38-byte VehicleSetter body and patch E8 rel32 at +07 to hit getterStub.
    std::array<uint8_t, 38> replica = cf::kBytesVehicleSetter;
    const int32_t relGetter = static_cast<int32_t>(
        reinterpret_cast<intptr_t>(getterStub) - reinterpret_cast<intptr_t>(setterCode + 12u));
    std::memcpy(replica.data() + 8u, &relGetter, sizeof(relGetter));
    std::memcpy(setterCode, replica.data(), replica.size());

    DWORD oldProt = 0;
    CHECK(VirtualProtect(page, 4096u, PAGE_EXECUTE_READ, &oldProt) != FALSE);
    FlushInstructionCache(GetCurrentProcess(), page, 4096u);

    auto invokeSetter = reinterpret_cast<void(__fastcall*)(uint8_t)>(setterCode);

    // Baseline unhooked execution
    g_fakeMgr.pad[0x3F7] = 0u;
    invokeSetter(1u);
    CHECK((g_fakeMgr.pad[0x3F7] & 0x20u) == 0x20u);
    invokeSetter(0u);
    CHECK((g_fakeMgr.pad[0x3F7] & 0x20u) == 0u);

    // Mismatched expected bytes must fail closed!
    {
        auto wrongBytes = replica;
        wrongBytes[0] = 0x90u;
        cf::X64Detour badDetour{};
        std::string err;
        CHECK(badDetour.install(setterCode, reinterpret_cast<void*>(&testVehicleDetour),
                                wrongBytes, 7u, 18u, &g_testOrigVeh, &err) == false);
        CHECK(badDetour.installed() == false);
    }

    // Test BOTH modes: NearRelayAtomic (forceFallback=false) AND AbsTrampoline E8-reloc (forceFallback=true)!
    for (int pass = 0; pass < 2; ++pass) {
        const bool forceAbs = (pass == 1);
        g_testDetourHits.store(0);
        g_testOrigVeh.store(nullptr);

        cf::X64Detour detour{};
        std::string err;
        const bool ok = detour.install(
            setterCode,
            reinterpret_cast<void*>(&testVehicleDetour),
            replica,
            cf::kVehicleSetterNearPatchLen,
            cf::kVehicleSetterAbsPatchLen,
            &g_testOrigVeh,
            &err,
            forceAbs);
        CHECK(ok == true);
        if (forceAbs) {
            CHECK(detour.mode() == cf::DetourMode::AbsTrampoline);
            CHECK(detour.patchLen() == 18u);
        }

        // Pass-through: true sets bit 5, false clears bit 5.
        g_testBlock.store(false);
        g_fakeMgr.pad[0x3F7] = 0x01u;  // preserve other bits!
        invokeSetter(1u);
        CHECK(g_fakeMgr.pad[0x3F7] == 0x21u);

        // Blocking while bit 5 is ALREADY SET: incoming true MUST drive original(false) and clear bit 5!
        g_testBlock.store(true);
        invokeSetter(1u);
        CHECK(g_fakeMgr.pad[0x3F7] == 0x01u);  // bit 5 cleared, bit 0 preserved!

        // Ordered safe uninstall restores exact original 38 bytes and frees trampoline.
        std::atomic<bool>     shuttingDown{false};
        std::atomic<uint32_t> zeroInFlight{0u};
        const auto td = detour.uninstallSafe(shuttingDown, zeroInFlight, &g_testOrigVeh, 50u, 0u);
        CHECK(td.targetRestored == true);
        CHECK(td.drained == true);
        CHECK(td.trampolineFreed == true);
        CHECK(g_testOrigVeh.load(std::memory_order_acquire) == nullptr);
        CHECK(detour.hasAllocatedTrampoline() == false);
        CHECK(std::memcmp(setterCode, replica.data(), replica.size()) == 0);
        CHECK(g_testDetourHits.load() == 2);
    }

    // Transparent pass-through test for HeadshotRegister (16-byte struct + arg2 + arg3).
    uint8_t* hsCode = page + 0x200u;
    CHECK(VirtualProtect(page, 4096u, PAGE_READWRITE, &oldProt) != FALSE);
    // Prologue matching kBytesHeadshotReg (first 8 bytes) then tail-jump to fakeHeadshotTargetImpl
    // Wait: preserve rcx/rdx/r8 cleanly by using 8-byte NOP-equivalent stack-neutral prologue for exact arg forwarding!
    // Use push rsi; push rdi; push rbp; push rbx; sub rsp, 0x38; add rsp, 0x38; pop rbx; pop rbp; pop rdi; pop rsi; jmp fakeHeadshotTargetImpl
    std::array<uint8_t, 32> hsReplica{};
    std::memcpy(hsReplica.data(), cf::kBytesHeadshotReg.data(), 8u);
    // +08: 48 83 C4 38 (add rsp, 0x38), 5B 5D 5F 5E (pop rbx/rbp/rdi/rsi), FF 25 00 00 00 00 <u64>
    const uint8_t hsTail[8] = {0x48u, 0x83u, 0xC4u, 0x38u, 0x5Bu, 0x5Du, 0x5Fu, 0x5Eu};
    std::memcpy(hsReplica.data() + 8u, hsTail, sizeof(hsTail));
    hsReplica[16] = 0xFFu; hsReplica[17] = 0x25u;
    hsReplica[18] = 0x00u; hsReplica[19] = 0x00u; hsReplica[20] = 0x00u; hsReplica[21] = 0x00u;
    const uint64_t hsImplAddr = reinterpret_cast<uint64_t>(&fakeHeadshotTargetImpl);
    std::memcpy(hsReplica.data() + 22u, &hsImplAddr, sizeof(hsImplAddr));
    std::memcpy(hsCode, hsReplica.data(), 30u);
    CHECK(VirtualProtect(page, 4096u, PAGE_EXECUTE_READ, &oldProt) != FALSE);
    FlushInstructionCache(GetCurrentProcess(), page, 4096u);

    cf::X64Detour hsDetour{};
    std::string hsErr;
    CHECK(hsDetour.install(
        hsCode,
        reinterpret_cast<void*>(&testHeadshotObserver),
        std::span<const uint8_t>(hsReplica.data(), 16u),
        8u, 16u,
        &g_testOrigHs,
        &hsErr,
        false) == true);

    const cf::EntityRef16 samplePed{0x1122334455667788ull, 0x99AABBCCDDEEFF01ull};
    auto invokeHs = reinterpret_cast<void(__fastcall*)(const cf::EntityRef16*, uint8_t, uint8_t)>(hsCode);
    invokeHs(&samplePed, 1u, 0u);
    CHECK(g_obsPed.lo == samplePed.lo && g_obsPed.hi == samplePed.hi);
    CHECK(g_obsArg2 == 1u && g_obsArg3 == 0u);
    CHECK(g_origPed.lo == samplePed.lo && g_origPed.hi == samplePed.hi);
    CHECK(g_origArg2 == 1u && g_origArg3 == 0u);
    std::atomic<bool>     hsShutdown{false};
    std::atomic<uint32_t> hsInFlight{0u};
    const auto hsTd = hsDetour.uninstallSafe(hsShutdown, hsInFlight, &g_testOrigHs, 50u, 0u);
    CHECK(hsTd.targetRestored == true);
    CHECK(hsTd.drained == true);
    CHECK(hsTd.trampolineFreed == true);
    CHECK(g_testOrigHs.load(std::memory_order_acquire) == nullptr);

    (void)VirtualFree(page, 0, MEM_RELEASE);
}

// 13. Fail-closed unknown mission/cutscene state, pre-first-tick cache, and ViseBridge query failure.
struct MockViseHostState {
    vise_status_t cutsceneStatus = VISE_OK;
    uint64_t      cutsceneReturn = 0u;
    bool          nativesEnabled = true;
    int           cutsceneCalls  = 0;
};

MockViseHostState g_mockHost{};

vise_status_t VISE_CALL mockQueryCapability(void* /*ctx*/,
                                            vise_str_view_t name,
                                            int32_t* outPresent) {
    if (!outPresent) return VISE_ERR_INVALID_ARG;
    const std::string_view sv(name.data ? name.data : "", name.len);
    if (sv == "script_tick") {
        *outPresent = 1;
        return VISE_OK;
    }
    if (sv == "natives") {
        *outPresent = g_mockHost.nativesEnabled ? 1 : 0;
        return VISE_OK;
    }
    *outPresent = 0;
    return VISE_OK;
}

void VISE_CALL mockLog(void* /*ctx*/, vise_log_level_t /*level*/, vise_str_view_t /*message*/) {}

vise_status_t VISE_CALL mockResolveNativeName(void* /*ctx*/,
                                              vise_str_view_t name,
                                              uint64_t* outHash) {
    if (!outHash) return VISE_ERR_INVALID_ARG;
    const std::string_view sv(name.data ? name.data : "", name.len);
    if (sv == "CAMERA::IS_CINEMATIC_CAM_RENDERING") {
        *outHash = cf::kNatIsCinematicCamRendering;
        return VISE_OK;
    }
    if (sv == "CAMERA::_TRIGGER_CINEMATIC_CAM_EXIT") {
        *outHash = cf::kNatTriggerCinematicCamExit;
        return VISE_OK;
    }
    if (sv == "ANIMSCENE::_IS_CUTSCENE_PLAYING") {
        *outHash = cf::kNatIsCutscenePlaying;
        return VISE_OK;
    }
    if (sv == "CAMERA::_FORCE_CINEMATIC_VEHICLE_CAM") {
        *outHash = cf::kNatForceCinematicVehicleCam;
        return VISE_OK;
    }
    return VISE_ERR_NOT_FOUND;
}

vise_status_t VISE_CALL mockInvokeNative(void* /*ctx*/,
                                         uint64_t hash,
                                         vise_native_ctx_v1* callCtx) {
    if (!callCtx) return VISE_ERR_INVALID_ARG;
    if (hash == cf::kNatIsCutscenePlaying) {
        ++g_mockHost.cutsceneCalls;
        if (g_mockHost.cutsceneStatus != VISE_OK) {
            return g_mockHost.cutsceneStatus;
        }
        callCtx->returns[0]   = g_mockHost.cutsceneReturn;
        callCtx->return_count = 1u;
        return VISE_OK;
    }
    if (hash == cf::kNatIsCinematicCamRendering) {
        callCtx->returns[0]   = 0u;
        callCtx->return_count = 1u;
        return VISE_OK;
    }
    return VISE_OK;
}

void testFailClosedUnknownStatesAndQueryFailure() {
    using G = cf::GuardState;

    // 1. SEH-guarded mission reader MUST return Unknown (never Inactive) on null/unreadable base.
    CHECK(cf::readMissionStateGuarded(0u) == G::Unknown);
    CHECK(cf::readMissionStateGuarded(0x1000u) == G::Unknown);
    CHECK(cf::sanitizeGuardState(0u) == G::Inactive);
    CHECK(cf::sanitizeGuardState(1u) == G::Active);
    CHECK(cf::sanitizeGuardState(2u) == G::Unknown);
    CHECK(cf::sanitizeGuardState(99u) == G::Unknown);

    // 2. Controller with Unknown mission or Unknown cutscene fails closed in free_roam.
    {
        cf::Config cfg{};
        cfg.enabled              = true;
        cfg.scope                = cf::Scope::FreeRoam;
        cfg.suppressVehicleCam   = true;
        cfg.exitActiveCinematics = true;
        cfg.exitRetryMs          = 50u;

        cf::CameraFixController ctrl(cfg);
        FakeBridge bridge{};
        bridge.rendering  = true;
        bridge.forceFlags = {true, 0u, cf::kCamFlag3F7InVehicleB3, 0u};
        cf::LockFreeEventRing<128u> ring{};

        // Unknown mission -> passive, zero clear & zero exit calls.
        bridge.missionState  = G::Unknown;
        bridge.cutsceneState = G::Inactive;
        ctrl.tick(bridge, ring, 1000u);
        CHECK(bridge.clearCalls == 0);
        CHECK(bridge.exitCalls == 0);
        CHECK(ctrl.wasVehicleSuppressActive() == false);

        // Unknown cutscene -> passive, zero clear & zero exit calls, cached cutscene set to Unknown.
        bridge.missionState  = G::Inactive;
        bridge.cutsceneState = G::Unknown;
        ctrl.tick(bridge, ring, 1100u);
        CHECK(bridge.clearCalls == 0);
        CHECK(bridge.exitCalls == 0);
        CHECK(bridge.cachedCutscene == G::Unknown);
        CHECK(ctrl.wasVehicleSuppressActive() == false);

        // Both verified Inactive -> activates cleanly.
        bridge.missionState  = G::Inactive;
        bridge.cutsceneState = G::Inactive;
        ctrl.tick(bridge, ring, 1200u);
        CHECK(bridge.clearCalls == 1);
        CHECK(bridge.exitCalls == 1);
        CHECK(bridge.cachedCutscene == G::Inactive);
        CHECK(ctrl.wasVehicleSuppressActive() == true);

        // Cutscene query fails mid-session -> cached cutscene flips back to Unknown and stops suppression.
        bridge.cutsceneState = G::Unknown;
        ctrl.tick(bridge, ring, 1300u);
        CHECK(bridge.cachedCutscene == G::Unknown);
        CHECK(bridge.exitCalls == 1);
        CHECK(ctrl.wasVehicleSuppressActive() == false);
    }

    // 3. Real ViseBridge pre-first-tick Unknown cache, verified Inactive, and native query failure.
    {
        g_mockHost = {};
        vise_host_api_v1 rawHost{};
        rawHost.size                = sizeof(vise_host_api_v1);
        rawHost.abi_major           = VISE_ABI_MAJOR;
        rawHost.abi_minor           = VISE_ABI_MINOR;
        rawHost.log                 = &mockLog;
        rawHost.query_capability    = &mockQueryCapability;
        rawHost.resolve_native_name = &mockResolveNativeName;
        rawHost.invoke_native       = &mockInvokeNative;

        std::atomic<void*>   dummyOrig{nullptr};
        std::atomic<uint8_t> cachedCutscene{static_cast<uint8_t>(G::Unknown)};
        cf::TargetImageMatch unmatched{};
        cf::ViseBridge vb(&rawHost, unmatched, &dummyOrig, &cachedCutscene);
        vb.probeNatives();

        cf::Config cfg{};
        cfg.enabled            = true;
        cfg.scope              = cf::Scope::FreeRoam;
        cfg.suppressVehicleCam = true;

        // Pre-first-tick state: cachedCutscene is Unknown -> vehicle hook MUST pass through!
        CHECK(cf::sanitizeGuardState(cachedCutscene.load(std::memory_order_acquire)) == G::Unknown);
        const auto preTickRes = cf::evaluateVehicleHook(
            cfg, true, G::Inactive,
            cf::sanitizeGuardState(cachedCutscene.load(std::memory_order_acquire)));
        CHECK(preTickRes.forwardBool == true);
        CHECK(preTickRes.action == cf::VehicleHookAction::PassThrough);

        // Unmatched target mission state MUST be Unknown (never Inactive).
        CHECK(vb.readMissionState() == G::Unknown);

        // Native query succeeds with 0 -> GuardState::Inactive.
        g_mockHost.cutsceneStatus = VISE_OK;
        g_mockHost.cutsceneReturn = 0u;
        const G q1 = vb.queryCutsceneState();
        CHECK(q1 == G::Inactive);
        vb.setCachedCutsceneState(q1);
        const auto postTickRes = cf::evaluateVehicleHook(
            cfg, true, G::Inactive,
            cf::sanitizeGuardState(cachedCutscene.load(std::memory_order_acquire)));
        CHECK(postTickRes.forwardBool == false);
        CHECK(postTickRes.action == cf::VehicleHookAction::ForcedFalseFromTrue);

        // Native query succeeds with 1 -> GuardState::Active.
        g_mockHost.cutsceneReturn = 1u;
        CHECK(vb.queryCutsceneState() == G::Active);

        // Native query FAILS (VISE_ERR_INTERNAL) -> MUST return GuardState::Unknown and cache Unknown!
        g_mockHost.cutsceneStatus = VISE_ERR_INTERNAL;
        g_mockHost.cutsceneReturn = 0u;
        const G qFail = vb.queryCutsceneState();
        CHECK(qFail == G::Unknown);
        vb.setCachedCutsceneState(qFail);
        CHECK(cf::sanitizeGuardState(cachedCutscene.load(std::memory_order_acquire)) == G::Unknown);
        const auto failRes = cf::evaluateVehicleHook(
            cfg, true, G::Inactive,
            cf::sanitizeGuardState(cachedCutscene.load(std::memory_order_acquire)));
        CHECK(failRes.forwardBool == true);
        CHECK(failRes.action == cf::VehicleHookAction::PassThrough);

        // Natives disabled + unmatched target -> GuardState::Unknown.
        g_mockHost.nativesEnabled = false;
        CHECK(vb.queryCutsceneState() == G::Unknown);

        // Natives disabled + matched target with unreadable predicate address -> SEH caught -> GuardState::Unknown.
        cf::TargetImageMatch badBase{};
        badBase.matched   = true;
        badBase.imageBase = 0x1000u;
        cf::ViseBridge vbFault(&rawHost, badBase, &dummyOrig, &cachedCutscene);
        CHECK(vbFault.readMissionState() == G::Unknown);
        CHECK(vbFault.queryCutsceneState() == G::Unknown);
    }
}

// 14. Deterministic shutdown ordering regression test:
//     restore original bytes FIRST (blocking new entries), THEN wait for inFlight == 0,
//     and NEVER free trampoline or null orig* while inFlight > 0.
struct SyntheticInFlightHarness {
    std::atomic<bool>     shuttingDown{false};
    std::atomic<uint32_t> inFlight{0u};
    std::atomic<void*>    origFn{nullptr};
    std::atomic<int>      detourHits{0};
    std::atomic<bool>     observedShuttingDownAfterWait{false};
    std::atomic<bool>     origWasNonNullAfterWait{false};
    HANDLE                enteredEvent = nullptr;
    HANDLE                releaseEvent = nullptr;
};

SyntheticInFlightHarness g_inflight{};

void __fastcall blockingVehicleDetour(uint8_t inByte) noexcept {
    g_inflight.inFlight.fetch_add(1u, std::memory_order_acq_rel);
    g_inflight.detourHits.fetch_add(1, std::memory_order_acq_rel);

    if (g_inflight.enteredEvent) {
        SetEvent(g_inflight.enteredEvent);
    }
    if (g_inflight.releaseEvent) {
        WaitForSingleObject(g_inflight.releaseEvent, 5000u);
    }

    g_inflight.observedShuttingDownAfterWait.store(
        g_inflight.shuttingDown.load(std::memory_order_acquire), std::memory_order_release);

    void* raw = g_inflight.origFn.load(std::memory_order_acquire);
    g_inflight.origWasNonNullAfterWait.store(raw != nullptr, std::memory_order_release);
    if (raw) {
        auto orig = reinterpret_cast<void(__fastcall*)(uint8_t)>(raw);
        // On shuttingDown pass through incomingByte untouched through the still-live trampoline!
        orig(inByte);
    }

    g_inflight.inFlight.fetch_sub(1u, std::memory_order_acq_rel);
}

void testOrderedShutdownWithSyntheticInFlightCallback() {
    uint8_t* page = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, 4096u, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    CHECK(page != nullptr);
    if (!page) return;

    uint8_t* setterCode = page;
    uint8_t* getterStub = page + 0x100u;

    getterStub[0] = 0xFFu; getterStub[1] = 0x25u;
    getterStub[2] = 0x00u; getterStub[3] = 0x00u; getterStub[4] = 0x00u; getterStub[5] = 0x00u;
    const uint64_t getterAddr = reinterpret_cast<uint64_t>(&fakeGetCamMgr);
    std::memcpy(getterStub + 6u, &getterAddr, sizeof(getterAddr));

    std::array<uint8_t, 38> replica = cf::kBytesVehicleSetter;
    const int32_t relGetter = static_cast<int32_t>(
        reinterpret_cast<intptr_t>(getterStub) - reinterpret_cast<intptr_t>(setterCode + 12u));
    std::memcpy(replica.data() + 8u, &relGetter, sizeof(relGetter));
    std::memcpy(setterCode, replica.data(), replica.size());

    DWORD oldProt = 0;
    CHECK(VirtualProtect(page, 4096u, PAGE_EXECUTE_READ, &oldProt) != FALSE);
    FlushInstructionCache(GetCurrentProcess(), page, 4096u);

    auto invokeSetter = reinterpret_cast<void(__fastcall*)(uint8_t)>(setterCode);

    // Run deterministic shutdown test for BOTH NearRelayAtomic and AbsTrampoline modes.
    for (int pass = 0; pass < 2; ++pass) {
        const bool forceAbs = (pass == 1);

        g_inflight.shuttingDown.store(false, std::memory_order_release);
        g_inflight.inFlight.store(0u, std::memory_order_release);
        g_inflight.origFn.store(nullptr, std::memory_order_release);
        g_inflight.detourHits.store(0, std::memory_order_release);
        g_inflight.observedShuttingDownAfterWait.store(false, std::memory_order_release);
        g_inflight.origWasNonNullAfterWait.store(false, std::memory_order_release);
        g_inflight.enteredEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g_inflight.releaseEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        CHECK(g_inflight.enteredEvent != nullptr && g_inflight.releaseEvent != nullptr);

        cf::X64Detour detour{};
        std::string err;
        CHECK(detour.install(
            setterCode,
            reinterpret_cast<void*>(&blockingVehicleDetour),
            replica,
            cf::kVehicleSetterNearPatchLen,
            cf::kVehicleSetterAbsPatchLen,
            &g_inflight.origFn,
            &err,
            forceAbs) == true);

        g_fakeMgr.pad[0x3F7] = 0u;

        // Launch worker that enters the detour and blocks inside it with inFlight == 1.
        std::thread worker([invokeSetter]() {
            invokeSetter(1u);
        });

        CHECK(WaitForSingleObject(g_inflight.enteredEvent, 5000u) == WAIT_OBJECT_0);
        CHECK(g_inflight.inFlight.load(std::memory_order_acquire) == 1u);
        CHECK(g_inflight.detourHits.load(std::memory_order_acquire) == 1);

        // Attempt ordered shutdown while worker is blocked in-flight (short timeout = 25 ms).
        const cf::DetourTeardownResult td = detour.uninstallSafe(
            g_inflight.shuttingDown,
            g_inflight.inFlight,
            &g_inflight.origFn,
            25u,
            2u);

        // 1. shuttingDown MUST be set and original target bytes MUST be restored FIRST.
        CHECK(g_inflight.shuttingDown.load(std::memory_order_acquire) == true);
        CHECK(td.wasInstalled == true);
        CHECK(td.targetRestored == true);
        CHECK(std::memcmp(setterCode, replica.data(), replica.size()) == 0);

        // 2. Drain timed out with inFlight == 1: MUST NOT free trampoline and MUST NOT null origFn!
        CHECK(td.drained == false);
        CHECK(td.remainingInFlight == 1u);
        CHECK(td.trampolineFreed == false);
        CHECK(detour.hasAllocatedTrampoline() == true);
        CHECK(g_inflight.origFn.load(std::memory_order_acquire) != nullptr);

        // Direct releaseTrampoline MUST also refuse while inFlight > 0.
        CHECK(detour.releaseTrampoline(&g_inflight.origFn, &g_inflight.inFlight) == false);
        CHECK(detour.hasAllocatedTrampoline() == true);
        CHECK(g_inflight.origFn.load(std::memory_order_acquire) != nullptr);

        // 3. Prove restore-before-drain eliminates the new-entry race:
        //    calling invokeSetter(0u) right now MUST execute the restored original directly
        //    without entering blockingVehicleDetour (detourHits remains 1!).
        g_fakeMgr.pad[0x3F7] = 0x20u;
        invokeSetter(0u);
        CHECK(g_fakeMgr.pad[0x3F7] == 0x00u);
        CHECK(g_inflight.detourHits.load(std::memory_order_acquire) == 1);

        // 4. Release the blocked in-flight worker -> MUST complete cleanly through the still-live trampoline!
        SetEvent(g_inflight.releaseEvent);
        worker.join();

        CHECK(g_inflight.inFlight.load(std::memory_order_acquire) == 0u);
        CHECK(g_inflight.observedShuttingDownAfterWait.load(std::memory_order_acquire) == true);
        CHECK(g_inflight.origWasNonNullAfterWait.load(std::memory_order_acquire) == true);
        CHECK((g_fakeMgr.pad[0x3F7] & 0x20u) == 0x20u);  // worker's pass-through invokeSetter(1u) ran!

        // 5. Now that inFlight == 0, trampoline release succeeds and nulls origFn.
        CHECK(detour.releaseTrampoline(&g_inflight.origFn, &g_inflight.inFlight) == true);
        CHECK(detour.hasAllocatedTrampoline() == false);
        CHECK(g_inflight.origFn.load(std::memory_order_acquire) == nullptr);

        CloseHandle(g_inflight.enteredEvent);
        CloseHandle(g_inflight.releaseEvent);
        g_inflight.enteredEvent = nullptr;
        g_inflight.releaseEvent = nullptr;
    }

    // 6. Verify ~X64Detour() + retainTrampolineForSafety() NEVER frees executable memory
    //    when scope exits while an in-flight worker is still executing!
    {
        g_inflight.shuttingDown.store(false, std::memory_order_release);
        g_inflight.inFlight.store(0u, std::memory_order_release);
        g_inflight.origFn.store(nullptr, std::memory_order_release);
        g_inflight.detourHits.store(0, std::memory_order_release);
        g_inflight.observedShuttingDownAfterWait.store(false, std::memory_order_release);
        g_inflight.origWasNonNullAfterWait.store(false, std::memory_order_release);
        g_inflight.enteredEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g_inflight.releaseEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        CHECK(g_inflight.enteredEvent != nullptr && g_inflight.releaseEvent != nullptr);

        g_fakeMgr.pad[0x3F7] = 0u;
        void* retainedTramp = nullptr;
        std::thread worker;
        {
            cf::X64Detour scopedDetour{};
            std::string err;
            CHECK(scopedDetour.install(
                setterCode,
                reinterpret_cast<void*>(&blockingVehicleDetour),
                replica,
                cf::kVehicleSetterNearPatchLen,
                cf::kVehicleSetterAbsPatchLen,
                &g_inflight.origFn,
                &err,
                false) == true);
            retainedTramp = scopedDetour.trampoline();

            worker = std::thread([invokeSetter]() {
                invokeSetter(1u);
            });
            CHECK(WaitForSingleObject(g_inflight.enteredEvent, 5000u) == WAIT_OBJECT_0);

            const auto td = scopedDetour.uninstallSafe(
                g_inflight.shuttingDown, g_inflight.inFlight, &g_inflight.origFn, 20u, 2u);
            CHECK(td.targetRestored == true);
            CHECK(td.drained == false);
            CHECK(td.trampolineFreed == false);
            scopedDetour.retainTrampolineForSafety();
            CHECK(scopedDetour.hasAllocatedTrampoline() == false);
        }  // ~X64Detour() executes here while worker is STILL blocked with inFlight == 1!

        CHECK(g_inflight.inFlight.load(std::memory_order_acquire) == 1u);
        CHECK(g_inflight.origFn.load(std::memory_order_acquire) != nullptr);

        // Now release worker: MUST execute cleanly through retained trampoline without UAF!
        SetEvent(g_inflight.releaseEvent);
        worker.join();
        CHECK(g_inflight.inFlight.load(std::memory_order_acquire) == 0u);
        CHECK((g_fakeMgr.pad[0x3F7] & 0x20u) == 0x20u);

        // Clean up retained test page only AFTER worker has joined and inFlight == 0.
        if (retainedTramp != nullptr) {
            MEMORY_BASIC_INFORMATION mbi{};
            if (VirtualQuery(retainedTramp, &mbi, sizeof(mbi)) == sizeof(mbi) &&
                mbi.AllocationBase != nullptr) {
                (void)VirtualFree(mbi.AllocationBase, 0, MEM_RELEASE);
            }
        }
        g_inflight.origFn.store(nullptr, std::memory_order_release);
        CloseHandle(g_inflight.enteredEvent);
        CloseHandle(g_inflight.releaseEvent);
        g_inflight.enteredEvent = nullptr;
        g_inflight.releaseEvent = nullptr;
    }

    (void)VirtualFree(page, 0, MEM_RELEASE);
}

// 12. Single-instance LoaderGuard arbitration.
void testLoaderGuardSingleInstance() {
    const std::wstring scope = L"TEST_CFX_" + std::to_wstring(GetCurrentProcessId());
    cf::LoaderGuard g1{};
    cf::LoaderGuard g2{};

    CHECK(g1.tryClaim(0x1111u, scope) == true);
    CHECK(g1.isOwner() == true);
    CHECK(g1.generation() == 1u);

    CHECK(g2.tryClaim(0x2222u, scope) == false);
    CHECK(g2.isOwner() == false);
    CHECK(g2.activeOwnerTag() == 0x1111u);

    g1.release();
    CHECK(g1.isOwner() == false);

    CHECK(g2.tryClaim(0x2222u, scope) == true);
    CHECK(g2.isOwner() == true);
    CHECK(g2.activeOwnerTag() == 0x2222u);
    CHECK(g2.generation() >= 1u);
    g2.release();
}

// 13. CameraFix v0.2 SM3 ContextUpdate (0x05069930) gate policy, SEH helpers, and live 8B near-relay detour.
struct FakeCamMeta {
    uint32_t behavHash = 0u;
};

struct FakeCamContext {
    FakeCamMeta* meta = nullptr;
    uint8_t      pad[0x34 - sizeof(FakeCamMeta*)]{};
    uint8_t      flags = 0u;
};
static_assert(offsetof(FakeCamContext, flags) == cf::kCamCtxOffFlags, "FakeCamContext flags offset mismatch");

struct CtxDetourTestState {
    std::atomic<void*> orig{nullptr};
    cf::Config         cfg{};
    cf::JumpGuards     jump{};
    cf::CamForceFlags  camFlags{true, 0x11u, cf::kCamFlag3F7InVehicleB3, 0x80u};
    int                calls = 0;
    int                clears = 0;
};
CtxDetourTestState g_ctxDetourTest{};

void __fastcall testDetourCamContextUpdate(void* ctx, uint32_t forceFlag, uint8_t allowStop) noexcept {
    ++g_ctxDetourTest.calls;
    auto fn = reinterpret_cast<cf::CamContextUpdateFn>(g_ctxDetourTest.orig.load(std::memory_order_acquire));
    uint8_t preFlags = 0u;
    const bool preOk = cf::readCamContextFlagsGuarded(ctx, preFlags);
    if (fn) fn(ctx, forceFlag, allowStop);
    uint8_t postFlags = 0u;
    uint32_t hash = 0u;
    const bool postOk = cf::readCamContextFlagsGuarded(ctx, postFlags);
    const bool hashOk = cf::readCamContextHashGuarded(ctx, hash);
    if (preOk && postOk && hashOk &&
        cf::inspectContext(cf::classifyContext(hash), g_ctxDetourTest.cfg.enabled, false, preFlags, postFlags)) {
        auto jump = g_ctxDetourTest.jump;
        jump.forceFlag = forceFlag;
        const auto res = cf::evaluateContextGate(
            g_ctxDetourTest.cfg, hash, hashOk, preFlags, postFlags,
            cf::GuardState::Inactive, cf::GuardState::Inactive, g_ctxDetourTest.camFlags, jump);
        if (res.clearBit0) {
            if (cf::clearCamContextActiveBitGuarded(ctx)) ++g_ctxDetourTest.clears;
        }
    }
}

void testContextGatePolicyAndLiveNearRelayDetour() {
    using G = cf::GuardState;
    using A = cf::ContextGateAction;

    cf::Config cfg{};
    CHECK(cfg.suppressVehicleCam == true);
    CHECK(cfg.suppressCombatCam == true);

    cf::Config parsed{};
    cf::parseConfigText("[CameraFix]\nenabled = true\nsuppressVehicleCam = false\nsuppressCombatCam = false\n", parsed);
    CHECK(parsed.enabled == true);
    CHECK(parsed.suppressVehicleCam == false);
    CHECK(parsed.suppressCombatCam == false);

    cf::Config parsedNew{};
    cf::parseConfigText("[NoForcedCam]\nenabled = true\nsuppressVehicleCam = false\nsuppressCombatCam = true\n", parsedNew);
    CHECK(parsedNew.enabled == true);
    CHECK(parsedNew.suppressVehicleCam == false);
    CHECK(parsedNew.suppressCombatCam == true);

    cfg.enabled = true;
    cfg.scope   = cf::Scope::FreeRoam;
    const cf::CamForceFlags freeRoamVeh{true, 0x11u, cf::kCamFlag3F7InVehicleB3, 0x80u};
    const cf::CamForceFlags freeRoamFoot{true, 0x11u, 0x00u, 0x80u};

    for (const auto state : {G::Inactive, G::Active, G::Unknown}) {
        for (bool blocked : {false, true}) {
            for (bool seated : {false, true}) {
                const auto word = cf::packJumpStory(1000u, state, blocked, seated);
                const auto live = cf::unpackJumpStory(word, 1100u);
                CHECK(live.fresh && live.cutscene == state && live.blocked == blocked && live.inVehicle == seated);
                const auto stale = cf::unpackJumpStory(word, 1101u);
                CHECK(!stale.fresh && stale.blocked && !stale.inVehicle && stale.cutscene == G::Unknown);
            }
        }
    }
    const auto sample = cf::packJumpStory(1000u, G::Inactive, false, true);
    const cf::JumpGuards good{0x140000000ull, 0x1450697FFull, 0u, G::Inactive,
                              cf::unpackJumpStory(sample, 1100u)};
    const auto candidate = cf::classifyContext(0xC413746Fu);
    CHECK(candidate == cf::ContextTarget::JumpCandidate);
    CHECK(cf::inspectContext(candidate, false, true, 0u, 1u));
    CHECK(cf::inspectContext(candidate, false, true, 1u, 0u));
    CHECK(!cf::inspectContext(candidate, false, false, 0u, 1u));
    CHECK(!cf::inspectContext(candidate, true, false, 1u, 0u));
    CHECK(!cf::inspectContext(cf::classifyContext(cf::kCamBehavHashVehicle), false, true, 0u, 1u));
    CHECK(cf::inspectContext(cf::classifyContext(cf::kCamBehavHashCombat), true, false, 0u, 1u));
    CHECK(!cf::inspectContext(cf::classifyContext(cf::kCamBehavHashClass2), true, true, 0u, 1u));
    CHECK(!cf::unpackJumpStory(0, 1u).fresh);
    CHECK(!cf::unpackJumpStory(sample, 999u).fresh);

    for (auto scope : {cf::Scope::FreeRoam, cf::Scope::Always}) {
        auto config = cfg;
        config.scope = scope;
        auto flags = freeRoamVeh;
        auto jump = good;
        auto gate = [&](G mission = G::Inactive, G cutscene = G::Inactive, bool valid = true) {
            return cf::evaluateContextGate(config, cf::kCamBehavHashJumpCandidate, valid, 0x0Cu, 0x0Du,
                                           mission, cutscene, flags, jump);
        };
        CHECK(gate().clearBit0 && gate().action == A::SuppressedJump);
        CHECK(!gate(G::Inactive, G::Inactive, false).clearBit0);
        for (auto unsafe : {G::Active, G::Unknown}) {
            CHECK(!gate(unsafe).clearBit0 && !gate(G::Inactive, unsafe).clearBit0);
            jump.swap = unsafe;
            CHECK(!gate().clearBit0);
            jump = good;
            jump.story.cutscene = unsafe;
            CHECK(!gate().clearBit0);
            jump = good;
        }
        jump.story = cf::unpackJumpStory(sample, 1101u);
        CHECK(!gate().clearBit0);
        jump.story = cf::unpackJumpStory(cf::packJumpStory(1000u, G::Inactive, true, true), 1010u);
        CHECK(!gate().clearBit0);
        jump = good;
        ++jump.caller;
        CHECK(!gate().clearBit0);
        jump.verifiedBase = 0;
        jump.caller = cf::kContextSelectorReturnRva;
        CHECK(!gate().clearBit0);
        jump = good;
        flags = {};
        CHECK(!gate().clearBit0);
        // Missed jump: seated with all manager flags clear. Invert both to check on-foot refusal.
        flags = {true, 0u, 0u, 0u};
        CHECK(gate().clearBit0 && gate().action == A::SuppressedJump);
        flags.byte3F7 = 0x08u;
        jump.story = cf::unpackJumpStory(cf::packJumpStory(1000u, G::Inactive, false, false), 1010u);
        CHECK(!gate().clearBit0 && gate().action == A::PassThroughJumpGuard);
        jump = good;
        for (auto forced : {cf::CamForceFlags{true, 0x40u, 0u, 0u}, cf::CamForceFlags{true, 0u, 1u, 0u},
                            cf::CamForceFlags{true, 0u, 0x20u, 0u}, cf::CamForceFlags{true, 0u, 0u, 2u}}) {
            flags = forced;
            CHECK(!gate().clearBit0 && gate().action == A::PassThroughForce);
        }
        flags = freeRoamVeh;
        config.suppressVehicleCam = false;
        CHECK(!gate().clearBit0);
        config.suppressVehicleCam = true;
        config.enabled = false;
        CHECK(!gate().clearBit0);
        config.enabled = true;
        config.scope = cf::Scope::Off;
        CHECK(!gate().clearBit0);
    }

    // Disabled / mission / cutscene / Unknown -> PassThroughDisabled
    {
        cf::Config off = cfg;
        off.enabled = false;
        auto r = cf::evaluateContextGate(off, cf::kCamBehavHashVehicle, true, 0x00u, 0x01u, G::Inactive, G::Inactive, freeRoamVeh);
        CHECK(!r.clearBit0 && r.action == A::PassThroughDisabled);
        auto rm = cf::evaluateContextGate(cfg, cf::kCamBehavHashVehicle, true, 0x00u, 0x01u, G::Active, G::Inactive, freeRoamVeh);
        CHECK(!rm.clearBit0 && rm.action == A::PassThroughDisabled);
        auto rc = cf::evaluateContextGate(cfg, cf::kCamBehavHashCombat, true, 0x00u, 0x01u, G::Inactive, G::Active, freeRoamFoot);
        CHECK(!rc.clearBit0 && rc.action == A::PassThroughDisabled);
        auto ru = cf::evaluateContextGate(cfg, cf::kCamBehavHashCombat, true, 0x00u, 0x01u, G::Inactive, G::Unknown, freeRoamFoot);
        CHECK(!ru.clearBit0 && ru.action == A::PassThroughDisabled);
    }

    // Vehicle (0x8EDAEADB) & Combat (0xBAEE1CD8) rising/suppressed ticks clear bit 0 independently
    {
        auto rv = cf::evaluateContextGate(cfg, cf::kCamBehavHashVehicle, true, 0x00u, 0x09u, G::Inactive, G::Inactive, freeRoamVeh);
        CHECK(rv.clearBit0 && rv.action == A::SuppressedVehicle);
        auto rc = cf::evaluateContextGate(cfg, cf::kCamBehavHashCombat, true, 0x00u, 0x01u, G::Inactive, G::Inactive, freeRoamFoot);
        CHECK(rc.clearBit0 && rc.action == A::SuppressedCombat);

        // Non-target hashes (class2 0xCE4830CB, idle 0x6279E2B7, invalid hash) pass through untouched
        auto r2 = cf::evaluateContextGate(cfg, cf::kCamBehavHashClass2, true, 0x00u, 0x01u, G::Inactive, G::Inactive, freeRoamFoot);
        CHECK(!r2.clearBit0 && r2.action == A::PassThroughHash);
        auto r3 = cf::evaluateContextGate(cfg, 0x6279E2B7u, true, 0x00u, 0x01u, G::Inactive, G::Inactive, freeRoamFoot);
        CHECK(!r3.clearBit0 && r3.action == A::PassThroughHash);
        auto rInv = cf::evaluateContextGate(cfg, cf::kCamBehavHashVehicle, false, 0x00u, 0x01u, G::Inactive, G::Inactive, freeRoamVeh);
        CHECK(!rInv.clearBit0 && rInv.action == A::PassThroughHash);

        // Per-class toggles work independently
        cf::Config onlyCombat = cfg;
        onlyCombat.suppressVehicleCam = false;
        auto rvOff = cf::evaluateContextGate(onlyCombat, cf::kCamBehavHashVehicle, true, 0x00u, 0x01u, G::Inactive, G::Inactive, freeRoamVeh);
        auto rcOn  = cf::evaluateContextGate(onlyCombat, cf::kCamBehavHashCombat, true, 0x00u, 0x01u, G::Inactive, G::Inactive, freeRoamFoot);
        CHECK(!rvOff.clearBit0 && rvOff.action == A::PassThroughHash);
        CHECK(rcOn.clearBit0 && rcOn.action == A::SuppressedCombat);

        cf::Config onlyVeh = cfg;
        onlyVeh.suppressCombatCam = false;
        auto rvOn  = cf::evaluateContextGate(onlyVeh, cf::kCamBehavHashVehicle, true, 0x00u, 0x01u, G::Inactive, G::Inactive, freeRoamVeh);
        auto rcOff = cf::evaluateContextGate(onlyVeh, cf::kCamBehavHashCombat, true, 0x00u, 0x01u, G::Inactive, G::Inactive, freeRoamFoot);
        CHECK(rvOn.clearBit0 && rvOn.action == A::SuppressedVehicle);
        CHECK(!rcOff.clearBit0 && rcOff.action == A::PassThroughHash);
    }

    // Inactive postBit0, script force flags, unreadable flags, and mid-shot preBit0==1 safety
    {
        auto rInact = cf::evaluateContextGate(cfg, cf::kCamBehavHashVehicle, true, 0x00u, 0x08u, G::Inactive, G::Inactive, freeRoamVeh);
        CHECK(!rInact.clearBit0 && rInact.action == A::PassThroughInactive);

        const cf::CamForceFlags f3f6{true, cf::kCamFlag3F6GenBit6, 0x08u, 0u};
        const cf::CamForceFlags f3f7b0{true, 0u, cf::kCamFlag3F7GenBit0, 0u};
        const cf::CamForceFlags f3f7b5{true, 0u, cf::kCamFlag3F7VehBit5, 0u};
        const cf::CamForceFlags f3f9{true, 0u, 0u, cf::kCamFlag3F9GenBit1};
        const cf::CamForceFlags fBad{false, 0u, 0u, 0u};
        CHECK(cf::evaluateContextGate(cfg, cf::kCamBehavHashVehicle, true, 0u, 1u, G::Inactive, G::Inactive, f3f6).action == A::PassThroughForce);
        CHECK(cf::evaluateContextGate(cfg, cf::kCamBehavHashCombat,  true, 0u, 1u, G::Inactive, G::Inactive, f3f7b0).action == A::PassThroughForce);
        CHECK(cf::evaluateContextGate(cfg, cf::kCamBehavHashVehicle, true, 0u, 1u, G::Inactive, G::Inactive, f3f7b5).action == A::PassThroughForce);
        CHECK(cf::evaluateContextGate(cfg, cf::kCamBehavHashCombat,  true, 0u, 1u, G::Inactive, G::Inactive, f3f9).action == A::PassThroughForce);
        CHECK(cf::evaluateContextGate(cfg, cf::kCamBehavHashVehicle, true, 0u, 1u, G::Inactive, G::Inactive, fBad).action == A::PassThroughForce);

        // Mid-shot toggle ON (preBit0 == 1) lets active provider exit cleanly instead of yanking bit 0
        auto rMid = cf::evaluateContextGate(cfg, cf::kCamBehavHashCombat, true, 0x01u, 0x05u, G::Inactive, G::Inactive, freeRoamFoot);
        CHECK(!rMid.clearBit0 && rMid.action == A::PassThroughInFlight);
    }

    // SEH-guarded context read/write helpers
    {
        uint8_t fl = 0xFFu;
        uint32_t h = 0xFFFFFFFFu;
        CHECK(!cf::readCamContextFlagsGuarded(nullptr, fl));
        CHECK(!cf::readCamContextHashGuarded(nullptr, h));
        CHECK(!cf::clearCamContextActiveBitGuarded(nullptr));

        FakeCamMeta meta{cf::kCamBehavHashCombat};
        FakeCamContext ctx{};
        ctx.meta = nullptr;
        CHECK(!cf::readCamContextHashGuarded(&ctx, h));
        ctx.meta  = &meta;
        ctx.flags = 0x0Du;  // bit0 | bit2 | bit3
        CHECK(cf::readCamContextFlagsGuarded(&ctx, fl) && fl == 0x0Du);
        CHECK(cf::readCamContextHashGuarded(&ctx, h) && h == cf::kCamBehavHashCombat);
        CHECK(cf::clearCamContextActiveBitGuarded(&ctx));
        CHECK(ctx.flags == 0x0Cu);  // ONLY bit 0 cleared; bits 2 & 3 preserved
    }

    // HookEventKind::ContextGate drain log check
    {
        cf::LockFreeEventRing<128u> ring{};
        cf::HookEvent ev{};
        ev.kind          = cf::HookEventKind::ContextGate;
        ev.contextAction = A::SuppressedCombat;
        ev.behavHash     = cf::kCamBehavHashCombat;
        ev.preFlags      = 0x00u;
        ev.postFlags     = 0x01u;
        ev.missionState  = G::Inactive;
        ev.cutsceneState = G::Inactive;
        ev.returnAddress = 0x1450697FFull;
        ev.timestampMs   = 5000u;
        CHECK(ring.tryPush(ev));
        FakeBridge bridge{};
        cf::CameraFixController ctrl(cfg);
        ctrl.tick(bridge, ring, 5000u);
        bool sawCtxLog = false;
        for (const auto& line : bridge.logs) {
            if (line.find("contextGate hash=0xBAEE1CD8 action=suppressed_combat") != std::string::npos) {
                sawCtxLog = true;
            }
        }
        CHECK(sawCtxLog);
    }

    // Real 8-byte atomic nearRelayOnly detour test on exact kBytesCamContextUpdate (0x05069930) prologue
    {
        uint8_t relocOut[64]{};
        const auto rel = cf::relocateX64Prologue(
            cf::kBytesCamContextUpdate.data(), cf::kCamContextUpdateNearPatchLen,
            cf::kPreferredImageBase + cf::kRvaCamContextUpdate, relocOut, sizeof(relocOut));
        CHECK(rel.ok && rel.outBytes == 8u && rel.relocCount == 0u);

        void* page = VirtualAlloc(nullptr, 4096u, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        CHECK(page != nullptr);
        if (page) {
            // Synthetic target matching the exact 16-byte ContextUpdate anchor, then setting [rsi+0x34] |= 1 and returning:
            //   +00 (16): kBytesCamContextUpdate (push rsi/rdi/rbp/rbx; sub rsp,0x28; mov rsi,rcx; mov cl,[rcx+0x34]; mov ebp,edx)
            //   +16 (4):  80 4E 34 01   or byte ptr [rsi+0x34], 1
            //   +20 (9):  48 83 C4 28 5B 5D 5F 5E C3   add rsp,0x28; pop rbx/rbp/rdi/rsi; ret
            std::vector<uint8_t> code(cf::kBytesCamContextUpdate.begin(), cf::kBytesCamContextUpdate.end());
            const uint8_t body[] = {
                0x80u, 0x4Eu, 0x34u, 0x01u,
                0x48u, 0x83u, 0xC4u, 0x28u, 0x5Bu, 0x5Du, 0x5Fu, 0x5Eu, 0xC3u
            };
            code.insert(code.end(), std::begin(body), std::end(body));
            std::memcpy(page, code.data(), code.size());
            FlushInstructionCache(GetCurrentProcess(), page, code.size());

            g_ctxDetourTest.orig.store(nullptr, std::memory_order_release);
            g_ctxDetourTest.cfg = cfg;
            g_ctxDetourTest.cfg.enabled = true;
            g_ctxDetourTest.camFlags = {true, 0x11u, cf::kCamFlag3F7InVehicleB3, 0x80u};
            g_ctxDetourTest.calls = 0;
            g_ctxDetourTest.clears = 0;

            cf::X64Detour det{};
            std::string err;
            const bool installed = det.install(
                page, reinterpret_cast<void*>(&testDetourCamContextUpdate),
                cf::kBytesCamContextUpdate,
                cf::kCamContextUpdateNearPatchLen,
                cf::kCamContextUpdateAbsPatchLen,
                &g_ctxDetourTest.orig, &err,
                /*forceAbsFallback=*/false,
                /*nearRelayOnly=*/true);
            CHECK(installed && det.mode() == cf::DetourMode::NearRelayAtomic && det.patchLen() == 8u);

            auto fn = reinterpret_cast<cf::CamContextUpdateFn>(page);
            FakeCamMeta vehMeta{cf::kCamBehavHashVehicle};
            FakeCamMeta otherMeta{cf::kCamBehavHashClass2};
            FakeCamContext vehCtx{};
            vehCtx.meta  = &vehMeta;
            vehCtx.flags = 0x00u;

            // Frame 1 & Frame 2: vehicle context bit 0 stays cleared by induction!
            fn(&vehCtx, 0u, 1u);
            CHECK((vehCtx.flags & cf::kCamCtxFlagActiveBit0) == 0u);
            fn(&vehCtx, 0u, 1u);
            CHECK((vehCtx.flags & cf::kCamCtxFlagActiveBit0) == 0u);
            CHECK(g_ctxDetourTest.calls == 2 && g_ctxDetourTest.clears == 2);

            // Non-target class2 context passes through with bit 0 set!
            FakeCamContext otherCtx{};
            otherCtx.meta  = &otherMeta;
            otherCtx.flags = 0x00u;
            fn(&otherCtx, 0u, 1u);
            CHECK((otherCtx.flags & cf::kCamCtxFlagActiveBit0) == 1u);
            CHECK(g_ctxDetourTest.calls == 3 && g_ctxDetourTest.clears == 2);

            FakeCamMeta jumpMeta{cf::kCamBehavHashJumpCandidate};
            FakeCamContext shot{};
            shot.meta = &jumpMeta;
            shot.flags = 0x0Cu;
            g_ctxDetourTest.jump = good;
            fn(&shot, 0u, 0u);
            fn(&shot, 0u, 1u);
            CHECK(shot.flags == 0x0Cu && g_ctxDetourTest.clears == 4);
            fn(&shot, 1u, 1u);
            CHECK(shot.flags == 0x0Du);
            fn(&shot, 0u, 1u); // Already active when force ends.
            CHECK(shot.flags == 0x0Du && g_ctxDetourTest.clears == 4);
            shot.flags = 0x0Cu;
            g_ctxDetourTest.cfg.enabled = false;
            fn(&shot, 0u, 1u);
            g_ctxDetourTest.cfg.enabled = true;
            fn(&shot, 0u, 1u);
            CHECK(shot.flags == 0x0Du && g_ctxDetourTest.clears == 4);
            shot.flags = 0x0Cu;
            ++g_ctxDetourTest.jump.caller;
            fn(&shot, 0u, 1u);
            CHECK(shot.flags == 0x0Du);
            jumpMeta.behavHash = cf::kCamBehavHashCombat;
            shot.flags = 0x0Cu;
            fn(&shot, 1u, 1u);
            CHECK(shot.flags == 0x0Cu && g_ctxDetourTest.clears == 5);

            CHECK(det.restoreTargetBytes());
            CHECK(det.releaseTrampoline(&g_ctxDetourTest.orig, nullptr));
            CHECK(std::memcmp(page, code.data(), code.size()) == 0);
            (void)VirtualFree(page, 0, MEM_RELEASE);
        }
    }
}

}  // namespace

int main() {
    testDefaultConfigAndIniParsing();
    testScopeMissionCutscenePolicy();
    testVehicleHookDecisionMatrix();
    testEnableMidShotClearsOnce();
    testGeneralForceBitsPreventDirectorExit();
    testExitRetryRateLimitAndBoundedAttempts();
    testHotkeyAndIniCannotTouchDetoursMidTick();
    testWrongExeIdentityFailsClosed();
    testEventRingDropNewestAndRateLimit();
    testX64RelocatorAndLiveDetours();
    testLoaderGuardSingleInstance();
    testFailClosedUnknownStatesAndQueryFailure();
    testOrderedShutdownWithSyntheticInFlightCallback();
    testContextGatePolicyAndLiveNearRelayDetour();

    std::printf("CameraFix offline tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
