#include <windows.h>

#include <cmath>
#include <cstdio>
#include <string>

#include "../src/pc2/config.h"
#include "../src/pc2/controller.h"
#include "../src/pc2/loader_guard.h"
#include "../src/pc2/ragdoll_session.h"
#include "../src/pc2/types.h"
#include "../src/pc2/vehicle_controller.h"
#include "../src/pc2/vehicle_priority.h"
#include "pc2_fake_game.h"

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

bool nearf(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}

pc2::Vec3 cross(const pc2::Vec3& a, const pc2::Vec3& b) {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

void testMathAndAbi() {
    using namespace pc2;
    CHECK(sizeof(EntityRef) == 16);
    CHECK(sizeof(RagdollRequestParams) == 0x80);
    CHECK(alignof(RagdollRequestParams) == 16);

    CameraBasis b0 = horizontalBasisFromYaw(0.0f);
    CHECK(nearf(b0.forward.x, 0.0f) && nearf(b0.forward.y, 1.0f) && nearf(b0.forward.z, 0.0f));
    CHECK(nearf(b0.right.x, 1.0f) && nearf(b0.right.y, 0.0f) && nearf(b0.right.z, 0.0f));

    CameraBasis b90 = horizontalBasisFromYaw(degreesToRadians(90.0f));
    CHECK(nearf(b90.forward.x, -1.0f) && nearf(b90.forward.y, 0.0f));
    CHECK(nearf(b90.right.x, 0.0f) && nearf(b90.right.y, 1.0f));

    Vec3 diag = normalizeSafe(b0.forward + b0.right);
    CHECK(nearf(diag.length(), 1.0f));
    CHECK(nearf(diag.x, 0.70710678f) && nearf(diag.y, 0.70710678f));

    // Verify all 8 mapped raw bits in GET_ENTITY_PROOFS -> SET_ENTITY_PROOFS bijection (verified 1.0.2.1 trace).
    CHECK(getProofsToSetMask(1u << 0) == (1 << 7));  // raw 0
    CHECK(getProofsToSetMask(1u << 1) == (1 << 5));  // raw 1
    CHECK(getProofsToSetMask(1u << 2) == (1 << 4));  // raw 6
    CHECK(getProofsToSetMask(1u << 3) == (1 << 3));  // raw 2 (collision)
    CHECK(getProofsToSetMask(1u << 4) == (1 << 2));  // raw 3
    CHECK(getProofsToSetMask(1u << 5) == (1 << 1));  // raw 8
    CHECK(getProofsToSetMask(1u << 6) == (1 << 0));  // raw 9
    CHECK(getProofsToSetMask(1u << 7) == (1 << 6));  // raw 11
    CHECK(getProofsToSetMask(0xFFu) == 0xFF);
}

void testConfigGen5DefaultsAndParsing() {
    using namespace pc2;
    Config cfg{};

    // Gen-5 default keys (HelixScriptV2_V)
    CHECK(cfg.keyActivate == 0x04);  // MOUSE3
    CHECK(cfg.keyFreeze == 0x02);    // RMB
    CHECK(cfg.keyFast == 0x10);      // SHIFT
    CHECK(cfg.keyTurbo == 0x11);     // CTRL
    CHECK(cfg.keySlow == 0);         // NONE
    CHECK(cfg.keyUp == 'X');         // X = Fly Upwards
    CHECK(cfg.keyDown == 'Z');       // Z = Fly Downwards
    CHECK(cfg.keySpin == 0x20);      // SPACE = Vehicle rotation mode
    CHECK(cfg.keyHop == 'Q');
    CHECK(cfg.keyCut == 'N');
    CHECK(nearf(cfg.footFastScale, 3.0f));
    CHECK(nearf(cfg.footTurboScale, 10.0f));
    CHECK(nearf(cfg.vehicleFastScale, 3.0f));
    CHECK(nearf(cfg.vehicleTurboScale, 10.0f));
    CHECK(cfg.vehicleForceType == 1);
    CHECK(nearf(cfg.vehicleBaseForce, 1.25f));
    CHECK(nearf(cfg.vehicleVertForce, 2.0f));

    // Gen-4 underlying ragdoll defaults preserved
    CHECK(cfg.releaseMode == ReleaseMode::Natural);
    CHECK(cfg.requestClass == RagdollClass::Fallback);
    CHECK(cfg.cutRearmMs == 0);
    CHECK(cfg.unblockGetupOnSettle == false);
    CHECK(cfg.impactProof == false);

    const std::string ini = R"(
[Keys]
activate = MMB
up = R
down = E
turbo = ALT
slow = C
cut = B
spin = V
[Ragdoll]
requestClass = switch
releaseMode = blend_after_settle
settleSpeed = 0.75
cutRearmMs = 1000
maxDropReplacements = 99
unblockGetupOnSettle = true
impactProof = true
[OnFootForce]
forceType = 99
baseForce = 30.0
fastScale = 4.0
turboScale = 12.0
camRotUnits = degrees
[Vehicle]
forceType = 5
spinScale = 0.6
turboScale = 15.0
)";
    parseConfigText(ini, cfg);
    CHECK(cfg.keyActivate == 0x04);
    CHECK(cfg.keyUp == 'R');
    CHECK(cfg.keyDown == 'E');
    CHECK(cfg.keyTurbo == 0x12);
    CHECK(cfg.keySlow == 'C');
    CHECK(cfg.keyCut == 'B');
    CHECK(cfg.keySpin == 'V');
    CHECK(cfg.requestClass == RagdollClass::Switch);
    CHECK(cfg.releaseMode == ReleaseMode::BlendAfterSettle);
    CHECK(nearf(cfg.settleSpeed, 0.75f));
    CHECK(cfg.cutRearmMs == 500);
    CHECK(cfg.maxDropReplacements == 8);
    CHECK(cfg.unblockGetupOnSettle == true);
    CHECK(cfg.impactProof == true);
    CHECK(cfg.footForceType == 5);
    CHECK(nearf(cfg.footBaseForce, 30.0f));
    CHECK(nearf(cfg.footFastScale, 4.0f));
    CHECK(nearf(cfg.footTurboScale, 12.0f));
    CHECK(cfg.camRotDegrees == true);
    CHECK(cfg.vehicleForceType == 3);
    CHECK(nearf(cfg.vehicleSpinScale, 0.6f));
    CHECK(nearf(cfg.vehicleTurboScale, 15.0f));
}

void testLoaderGuardDedupeAndHandoff() {
    using namespace pc2;
    const std::wstring scope = L"TEST_SCOPE_PCV21_UNIT";

    LoaderGuard copyA;
    LoaderGuard copyB;
    LoaderGuard copyC;

    CHECK(copyA.tryClaim(0xAAAA1000ull, scope));
    CHECK(copyA.isOwner());
    CHECK(copyA.generation() == 1);

    CHECK(!copyB.tryClaim(0xBBBB2000ull, scope));
    CHECK(!copyB.isOwner());
    CHECK(copyB.activeOwnerTag() == 0xAAAA1000ull);

    copyB.releaseFromDetach();
    CHECK(!copyC.tryClaim(0xCCCC3000ull, scope));

    ReloadHandoff h{};
    h.frozenVehicle        = {0x3001, 0x4001};
    h.pedProofEntity       = {0x1001, 0x2001};
    h.pedSavedProofSetMask = 0x51;
    h.hasPedSavedProof     = true;
    h.pendingRearmPed      = {0x1001, 0x2001};
    h.hasPendingRearm      = true;
    copyA.publishHandoff(h);
    copyA.release();
    CHECK(!copyA.isOwner());

    CHECK(copyC.tryClaim(0xCCCC3000ull, scope));
    CHECK(copyC.isOwner());

    ReloadHandoff recovered{};
    CHECK(copyC.takePendingHandoff(recovered));
    CHECK(recovered == h);

    test::FakeGameApi api;
    Controller ctrl;
    ctrl.recoverHandoff(api, recovered);
    CHECK(api.freezeCalls.size() == 1 && api.freezeCalls[0].freeze == false);
    CHECK(api.proofCalls.size() == 1 && api.proofCalls[0].mask == 0x51);
    CHECK(api.countCanRagdoll(true) == 1);

    ReloadHandoff again{};
    CHECK(!copyC.takePendingHandoff(again));

    copyC.publishHandoff({});
    copyC.release();
}

void testOneOutstandingAndPendingTimeoutNoRetrySpam() {
    using namespace pc2;
    test::FakeGameApi api;
    Config cfg{};
    cfg.pendingTimeoutMs = 2500;
    RagdollSession sess;

    InputState held{};
    held.activateHeld    = true;
    held.activatePressed = true;

    sess.tick(api, cfg, held, api.ped, 1000);
    CHECK(sess.phase() == RagdollPhase::Pending);
    CHECK(api.requestCalls.size() == 1);

    held.activatePressed = false;
    for (uint64_t t = 1100; t <= 16000; t += 100) {
        sess.tick(api, cfg, held, api.ped, t);
    }
    CHECK(sess.phase() == RagdollPhase::WaitRelease);
    CHECK(api.requestCalls.size() == 1);

    InputState released{};
    sess.tick(api, cfg, released, api.ped, 16100);
    CHECK(sess.phase() == RagdollPhase::Idle);

    held.activatePressed = true;
    sess.tick(api, cfg, held, api.ped, 16200);
    CHECK(sess.phase() == RagdollPhase::Pending);
    CHECK(api.requestCalls.size() == 2);

    api.pedRagdoll       = true;
    held.activatePressed = false;
    for (uint64_t t = 16300; t <= 31300; t += 100) {
        sess.tick(api, cfg, held, api.ped, t);
    }
    CHECK(sess.phase() == RagdollPhase::Active);
    CHECK(api.requestCalls.size() == 2);
    CHECK(api.countCanRagdoll(false) == 0);
}

void testFalseReturnRetryAndDropCapEntersWaitRelease() {
    using namespace pc2;
    test::FakeGameApi api;
    Config cfg{};
    cfg.dropCooldownMs      = 300;
    cfg.maxDropReplacements = 3;
    RagdollSession sess;

    api.requestReturnValue = false;
    InputState held{};
    held.activateHeld    = true;
    held.activatePressed = true;
    sess.tick(api, cfg, held, api.ped, 1000);
    CHECK(api.requestCalls.size() == 1);

    held.activatePressed = false;
    sess.tick(api, cfg, held, api.ped, 1250);
    CHECK(api.requestCalls.size() == 2);

    api.requestReturnValue = true;
    sess.tick(api, cfg, held, api.ped, 1500);
    CHECK(api.requestCalls.size() == 3);
    api.pedRagdoll = true;
    sess.tick(api, cfg, held, api.ped, 1600);
    CHECK(sess.phase() == RagdollPhase::Active);

    size_t beforeDrops = api.requestCalls.size();
    uint64_t t = 2000;
    for (int i = 0; i < 5; ++i) {
        api.pedRagdoll = false;
        sess.tick(api, cfg, held, api.ped, t);
        t += 400;
    }
    CHECK(api.requestCalls.size() == beforeDrops + 3);
    CHECK(sess.telemetry().dropReplacements == 3);
    CHECK(sess.phase() == RagdollPhase::WaitRelease);
}

void testProofPreservationAndLiveConfigDisable() {
    using namespace pc2;
    test::FakeGameApi api;
    Config cfg{};
    cfg.impactProof = true;

    api.pedGetProofMask = (1u << 0) | (1u << 5);
    const int32_t expectedSavedSetMask = getProofsToSetMask(api.pedGetProofMask);
    CHECK(expectedSavedSetMask == ((1 << 7) | (1 << 1)));

    RagdollSession sess;
    InputState held{};
    held.activateHeld    = true;
    held.activatePressed = true;
    sess.tick(api, cfg, held, api.ped, 1000);

    CHECK(api.proofCalls.size() == 1);
    CHECK(api.proofCalls[0].mask == (expectedSavedSetMask | kProofMaskCollisionOnly));
    CHECK(sess.telemetry().proofApplied == true);

    cfg.impactProof      = false;
    held.activatePressed = false;
    api.pedRagdoll       = true;
    sess.tick(api, cfg, held, api.ped, 1100);
    CHECK(api.proofCalls.size() == 2);
    CHECK(api.proofCalls[1].mask == expectedSavedSetMask);
    CHECK(sess.telemetry().proofApplied == false);
}

void testNaturalReleasePreservesMomentumAndNeverSnaps() {
    using namespace pc2;
    test::FakeGameApi api;
    Config cfg{};
    cfg.releaseMode          = ReleaseMode::Natural;
    cfg.settleSpeed          = 0.5f;
    cfg.settleHoldMs         = 250;
    cfg.unblockGetupOnSettle = true;
    cfg.impactProof          = true;
    api.pedGetProofMask      = (1u << 6);  // raw9 -> SET bit 0 (0x01)
    RagdollSession sess;

    InputState held{};
    held.activateHeld    = true;
    held.activatePressed = true;
    held.forwardHeld     = true;
    sess.tick(api, cfg, held, api.ped, 1000);
    api.pedRagdoll       = true;
    api.pedSpeed         = 6.0f;
    held.activatePressed = false;
    sess.tick(api, cfg, held, api.ped, 1050);
    CHECK(sess.phase() == RagdollPhase::Active);
    CHECK(api.forceCalls.size() == 1);

    api.forceCalls.clear();
    InputState released{};
    sess.tick(api, cfg, released, api.ped, 1100);
    CHECK(sess.phase() == RagdollPhase::Settling);
    CHECK(api.forceCalls.empty());
    CHECK(api.countCanRagdoll(false) == 0);
    CHECK(api.unblockCalls.empty());

    api.pedSpeed = 0.3f;
    sess.tick(api, cfg, released, api.ped, 2700);
    api.pedSpeed = 0.9f;
    sess.tick(api, cfg, released, api.ped, 2850);
    api.pedSpeed = 0.2f;
    sess.tick(api, cfg, released, api.ped, 3000);
    sess.tick(api, cfg, released, api.ped, 3200);
    CHECK(sess.phase() == RagdollPhase::Settling);

    sess.tick(api, cfg, released, api.ped, 3250);
    CHECK(sess.phase() == RagdollPhase::Observing);
    CHECK(api.unblockCalls.size() == 1);
    CHECK(api.countCanRagdoll(false) == 0);

    api.pedRagdoll = false;
    sess.tick(api, cfg, released, api.ped, 4000);
    CHECK(sess.phase() == RagdollPhase::Idle);
    CHECK(api.countCanRagdoll(false) == 0);
    CHECK(!api.proofCalls.empty() && api.proofCalls.back().mask == 0x01);
}

void testTapToTripLatchAndLateTapAdoption() {
    using namespace pc2;
    test::FakeGameApi api;
    Config cfg{};
    cfg.pendingTimeoutMs = 1000;
    RagdollSession sess;

    api.pedSpeed = 5.0f;
    InputState tap{};
    tap.activateHeld    = true;
    tap.activatePressed = true;
    sess.tick(api, cfg, tap, api.ped, 1000);
    CHECK(sess.phase() == RagdollPhase::Pending);

    InputState released{};
    sess.tick(api, cfg, released, api.ped, 1030);
    CHECK(sess.phase() == RagdollPhase::Pending);

    api.pedRagdoll = true;
    sess.tick(api, cfg, released, api.ped, 1080);
    CHECK(sess.phase() == RagdollPhase::Settling);
    CHECK(api.countCanRagdoll(false) == 0);
    CHECK(api.requestCalls.size() == 1);

    api.pedRagdoll = false;
    sess.tick(api, cfg, released, api.ped, 1200);
    CHECK(sess.phase() == RagdollPhase::Idle);

    sess.tick(api, cfg, tap, api.ped, 2000);
    sess.tick(api, cfg, released, api.ped, 2030);
    sess.tick(api, cfg, released, api.ped, 3050);
    CHECK(sess.phase() == RagdollPhase::Idle);

    api.pedRagdoll = true;
    api.pedSpeed   = 4.0f;
    sess.tick(api, cfg, released, api.ped, 3550);
    CHECK(sess.phase() == RagdollPhase::Settling);
    CHECK(api.countCanRagdoll(false) == 0);
}

void testRegrabMidSettleDoesNotResubmit() {
    using namespace pc2;
    test::FakeGameApi api;
    Config cfg{};
    RagdollSession sess;

    InputState held{};
    held.activateHeld    = true;
    held.activatePressed = true;
    sess.tick(api, cfg, held, api.ped, 1000);
    api.pedRagdoll       = true;
    api.pedSpeed         = 4.0f;
    held.activatePressed = false;
    sess.tick(api, cfg, held, api.ped, 1050);

    InputState released{};
    sess.tick(api, cfg, released, api.ped, 1100);
    CHECK(sess.phase() == RagdollPhase::Settling);

    sess.tick(api, cfg, held, api.ped, 1300);
    CHECK(sess.phase() == RagdollPhase::Active);
    CHECK(api.requestCalls.size() == 1);
}

void testExplicitCutKeyAndDelayedRearm() {
    using namespace pc2;
    test::FakeGameApi api;
    Config cfg{};
    cfg.cutRearmMs = 250;
    RagdollSession sess;

    api.pedRagdoll = true;
    InputState cut{};
    cut.cutPressed = true;
    sess.tick(api, cfg, cut, api.ped, 5000);

    CHECK(sess.phase() == RagdollPhase::Idle);
    CHECK(api.countCanRagdoll(false) == 1);
    CHECK(api.countCanRagdoll(true) == 0);
    CHECK(sess.telemetry().pendingRearm == true);

    InputState idle{};
    sess.tick(api, cfg, idle, api.ped, 5200);
    CHECK(api.countCanRagdoll(true) == 0);

    sess.tick(api, cfg, idle, api.ped, 5250);
    CHECK(api.countCanRagdoll(true) == 1);
    CHECK(sess.telemetry().pendingRearm == false);
    CHECK(api.countCanRagdoll(false) == 1);
}

void testBlendAfterSettleMode() {
    using namespace pc2;
    test::FakeGameApi api;
    Config cfg{};
    cfg.releaseMode             = ReleaseMode::BlendAfterSettle;
    cfg.settleHoldMs            = 100;
    cfg.engineWaitAfterSettleMs = 1000;
    cfg.cutRearmMs              = 0;
    RagdollSession sess;

    InputState held{};
    held.activateHeld    = true;
    held.activatePressed = true;
    sess.tick(api, cfg, held, api.ped, 1000);
    api.pedRagdoll       = true;
    api.pedSpeed         = 0.1f;
    held.activatePressed = false;
    sess.tick(api, cfg, held, api.ped, 1050);

    InputState rel{};
    sess.tick(api, cfg, rel, api.ped, 1100);
    sess.tick(api, cfg, rel, api.ped, 1200);
    CHECK(sess.phase() == RagdollPhase::Observing);
    CHECK(api.countCanRagdoll(false) == 0);

    sess.tick(api, cfg, rel, api.ped, 2199);
    CHECK(api.countCanRagdoll(false) == 0);

    sess.tick(api, cfg, rel, api.ped, 2200);
    CHECK(sess.phase() == RagdollPhase::Idle);
    CHECK(api.countCanRagdoll(false) == 1);
    CHECK(api.countCanRagdoll(true) >= 2);
}

void testOnFootGen5SpeedStackingAndHop() {
    using namespace pc2;
    test::FakeGameApi api;
    Config cfg{};
    cfg.footBaseForce  = 10.0f;
    cfg.footVertForce  = 10.0f;
    cfg.footFastScale  = 3.0f;
    cfg.footTurboScale = 10.0f;
    cfg.footSlowScale  = 0.4f;
    cfg.footHopForce   = 15.0f;
    api.pedRagdoll     = true;
    api.camRot         = {0.0f, 0.0f, 0.0f};

    RagdollSession sess;

    // 1. Shift (x3)
    InputState in{};
    in.activateHeld    = true;
    in.activatePressed = true;
    in.forwardHeld     = true;
    in.fastHeld        = true;
    sess.tick(api, cfg, in, api.ped, 1000);
    CHECK(api.forceCalls.size() == 1);
    CHECK(nearf(api.forceCalls[0].force.y, 30.0f));

    // 2. Ctrl (x10) + X (up)
    api.forceCalls.clear();
    in.activatePressed = false;
    in.fastHeld        = false;
    in.turboHeld       = true;
    in.upHeld          = true;
    sess.tick(api, cfg, in, api.ped, 1050);
    CHECK(api.forceCalls.size() == 1);
    CHECK(nearf(api.forceCalls[0].force.y, 100.0f));
    CHECK(nearf(api.forceCalls[0].force.z, 100.0f));

    // 3. Shift + Ctrl stacked (x30) + Z (down)
    api.forceCalls.clear();
    in.fastHeld  = true;
    in.turboHeld = true;
    in.upHeld    = false;
    in.downHeld  = true;
    sess.tick(api, cfg, in, api.ped, 1100);
    CHECK(api.forceCalls.size() == 1);
    CHECK(nearf(api.forceCalls[0].force.y, 300.0f));
    CHECK(nearf(api.forceCalls[0].force.z, -300.0f));

    // 4. Optional slow modifier still works if user binds it
    api.forceCalls.clear();
    in.fastHeld  = false;
    in.turboHeld = false;
    in.downHeld  = false;
    in.slowHeld  = true;
    sess.tick(api, cfg, in, api.ped, 1150);
    CHECK(api.forceCalls.size() == 1);
    CHECK(nearf(api.forceCalls[0].force.y, 4.0f));

    // 5. Grounded hop vs airborne block
    api.forceCalls.clear();
    in.slowHeld    = false;
    in.forwardHeld = false;
    in.hopPressed  = true;
    api.inAir      = false;
    sess.tick(api, cfg, in, api.ped, 1500);
    CHECK(api.forceCalls.size() == 1);
    CHECK(nearf(api.forceCalls[0].force.z, 15.0f));

    api.forceCalls.clear();
    api.inAir             = true;
    api.heightAboveGround = 5.0f;
    sess.tick(api, cfg, in, api.ped, 2000);
    CHECK(api.forceCalls.empty());

    // 6. RMB freeze zeroes velocity and suppresses forces
    in.hopPressed  = false;
    in.forwardHeld = true;
    in.freezeHeld  = true;
    sess.tick(api, cfg, in, api.ped, 2100);
    CHECK(api.forceCalls.empty());
    CHECK(api.velocityCalls.size() == 1);
    CHECK(nearf(api.velocityCalls[0].vel.length(), 0.0f));
}

void testVehiclePhysics64BitModelGen5ScalingAndSeatGuard() {
    using namespace pc2;
    test::FakeGameApi api;
    Config cfg{};
    cfg.vehicleBaseForce  = 20.0f;
    cfg.vehicleFastScale  = 3.0f;
    cfg.vehicleTurboScale = 10.0f;
    cfg.vehicleSpinScale  = 0.5f;
    api.pedInVehicle      = true;
    api.camRot            = {0.0f, 0.0f, 0.0f};  // forward = +Y, right = +X

    // Confirm 64-bit model hash (> 32-bit) resolves bounds cleanly without truncation!
    CHECK(api.vehicleModelHash > 0xFFFFFFFFull);
    api.modelBoundsMap[api.vehicleModelHash] = {{-1.2f, -2.6f, -0.8f}, {1.2f, 2.6f, 0.8f}, true};

    // 0. Seated ped MUST NEVER be ragdolled even when vehicleEnabled == false!
    {
        Config disabledVeh = cfg;
        disabledVeh.vehicleEnabled = false;
        Controller c(disabledVeh);
        InputState press{};
        press.activateHeld    = true;
        press.activatePressed = true;
        c.tick(api, press, 500);
        CHECK(api.requestCalls.empty());
        CHECK(api.canRagdollCalls.empty());
        CHECK(api.forceCalls.empty());
        CHECK(!c.ragdoll().isManaging());
        CHECK(!c.vehicle().isActive());
    }

    Controller ctrl(cfg);

    // 1. Linear forward push + mass scaling (isForceRel=true) + ACTIVATE_PHYSICS + Shift+Ctrl stacked x30
    InputState in{};
    in.activateHeld    = true;
    in.activatePressed = true;
    in.forwardHeld     = true;
    ctrl.tick(api, in, 1000);
    CHECK(api.requestCalls.empty());
    CHECK(ctrl.vehicle().isActive());
    CHECK(ctrl.vehicle().telemetry().boundsFromGame == true);
    CHECK(api.activatePhysicsCalls.size() == 1 && api.activatePhysicsCalls[0] == api.vehicle);
    CHECK(api.forceCalls.size() == 1);
    CHECK(api.forceCalls[0].forceType == 1);
    CHECK(api.forceCalls[0].isForceRel == true);
    CHECK(nearf(api.forceCalls[0].force.y, 20.0f));

    // Also verify vehicle control engages via GET_VEHICLE_PED_IS_USING even if IS_PED_IN_ANY_VEHICLE is false!
    {
        test::FakeGameApi apiUsingOnly;
        apiUsingOnly.pedInVehicle     = false;
        apiUsingOnly.vehicleUsingOnly = true;
        apiUsingOnly.camRot           = {0.0f, 0.0f, 0.0f};
        Controller cUsing(cfg);
        InputState upIn{};
        upIn.activateHeld    = true;
        upIn.activatePressed = true;
        upIn.upHeld          = true;
        cUsing.tick(apiUsingOnly, upIn, 1000);
        CHECK(apiUsingOnly.requestCalls.empty());
        CHECK(cUsing.vehicle().isActive());
        CHECK(apiUsingOnly.forceCalls.size() == 1);
        CHECK(apiUsingOnly.forceCalls[0].isForceRel == true);
        CHECK(apiUsingOnly.forceCalls[0].force.z > 0.0f);
    }

    api.forceCalls.clear();
    in.activatePressed = false;
    in.fastHeld        = true;
    in.turboHeld       = true;
    ctrl.tick(api, in, 1050);
    CHECK(api.forceCalls.size() == 1);
    CHECK(nearf(api.forceCalls[0].force.y, 600.0f));  // 20 * 3 * 10

    // 2. Space rotation mode: Yaw (D -> arm=1.9), Pitch (W -> arm=2.6), Roll (X/Z -> arm=1.2)
    api.forceCalls.clear();
    in.fastHeld    = false;
    in.turboHeld   = false;
    in.forwardHeld = false;
    in.spinHeld    = true;
    in.rightHeld   = true;
    ctrl.tick(api, in, 1100);
    CHECK(api.forceCalls.size() == 2);
    CHECK(api.forceCalls[0].isForceRel == true);
    CHECK(api.forceCalls[1].isForceRel == true);
    CHECK(nearf((api.forceCalls[0].force + api.forceCalls[1].force).length(), 0.0f));
    CHECK(nearf(api.forceCalls[0].offset.x, 1.9f));
    CHECK((cross(api.forceCalls[0].offset, api.forceCalls[0].force) +
           cross(api.forceCalls[1].offset, api.forceCalls[1].force)).length() > 10.0f);

    api.forceCalls.clear();
    in.rightHeld   = false;
    in.forwardHeld = true;
    ctrl.tick(api, in, 1150);
    CHECK(api.forceCalls.size() == 2);
    CHECK(nearf(std::fabs(api.forceCalls[0].offset.y), 2.6f));

    api.forceCalls.clear();
    in.forwardHeld = false;
    in.upHeld      = true;
    ctrl.tick(api, in, 1180);
    CHECK(api.forceCalls.size() == 2);
    CHECK(nearf(std::fabs(api.forceCalls[0].offset.x), 1.2f));

    // 3. RMB freeze + guaranteed unfreeze on Mouse3 release
    in.spinHeld   = false;
    in.upHeld     = false;
    in.freezeHeld = true;
    ctrl.tick(api, in, 1200);
    CHECK(ctrl.vehicle().telemetry().frozen == true);
    CHECK(!api.freezeCalls.empty() && api.freezeCalls.back().freeze == true);

    InputState released{};
    ctrl.tick(api, released, 1300);
    CHECK(!ctrl.vehicle().isActive());
    CHECK(!ctrl.vehicle().telemetry().frozen);
    CHECK(api.freezeCalls.back().freeze == false);
}

void testSeamlessTransitionFootToVehicleAndHudToggle() {
    using namespace pc2;
    test::FakeGameApi api;
    Config cfg{};
    Controller ctrl(cfg);

    InputState held{};
    held.activateHeld    = true;
    held.activatePressed = true;
    ctrl.tick(api, held, 1000);
    api.pedRagdoll       = true;
    held.activatePressed = false;
    ctrl.tick(api, held, 1050);
    CHECK(ctrl.ragdoll().phase() == RagdollPhase::Active);
    CHECK(api.hudRectCount > 0);

    api.hudRectCount = 0;
    held.hudPressed  = true;
    ctrl.tick(api, held, 1100);
    CHECK(!ctrl.hudVisible());
    CHECK(api.hudRectCount == 0);

    held.hudPressed  = false;
    api.pedInVehicle = true;
    ctrl.tick(api, held, 1200);
    CHECK(ctrl.ragdoll().phase() == RagdollPhase::Idle);
    CHECK(api.countCanRagdoll(false) == 0);
    CHECK(ctrl.vehicle().isActive());

    ctrl.shutdown(api, 1300);
    CHECK(!ctrl.vehicle().isActive());
    CHECK(!ctrl.ragdoll().isManaging());
    CHECK(!ctrl.lastInVehicle());
}

void testVehiclePrioritySharedSlotLifecycle() {
    using namespace pc2;
    const std::wstring scope = L"TEST_KVP_" + std::to_wstring(GetCurrentProcessId());

    // Reader fails cleanly when publisher is absent (Kuro absent).
    VehiclePriorityReader absentReader;
    CHECK(!absentReader.tryOpen(scope));
    CHECK(!absentReader.read(1000u).alive);

    // Publisher works standalone with zero readers (vise-ctx absent).
    VehiclePriorityPublisher pub;
    CHECK(pub.init(scope));
    CHECK(pub.active());

    VehiclePriorityState st{};
    st.vehicleArmed  = true;
    st.vehicleActive = true;
    st.inVehicle     = true;
    st.activateVk    = 0x04;
    st.heartbeatMs   = 5000u;
    pub.publish(st);

    // External reader attaches lazily via FILE_MAP_READ (zero writes to read-only mapping).
    VehiclePriorityReader reader;
    CHECK(reader.tryOpen(scope));
    {
        const auto snap = reader.read(5200u);
        CHECK(snap.alive);
        CHECK(snap.vehicleArmed);
        CHECK(snap.vehicleActive);
        CHECK(snap.inVehicle);
        CHECK(snap.activateVk == 0x04);
    }

    // Stale heartbeat fails open (no permanent blocking if publisher stalls).
    {
        const auto stale = reader.read(5000u + kVehiclePriorityStaleMs + 1u);
        CHECK(!stale.alive);
        CHECK(!stale.vehicleArmed);
        CHECK(!stale.vehicleActive);
    }

    // Minor cross-thread clock skew (heartbeat slightly ahead of reader clock) stays fresh.
    CHECK(isPriorityHeartbeatFresh(4995u, 5000u));
    CHECK(!isPriorityHeartbeatFresh(5000u, 0u));

    // clear() drops flags & vk immediately while keeping publisher mapped.
    pub.clear();
    {
        const auto cleared = reader.read(5200u);
        CHECK(cleared.alive);
        CHECK(!cleared.vehicleArmed);
        CHECK(!cleared.vehicleActive);
        CHECK(!cleared.inVehicle);
        CHECK(cleared.activateVk == 0);
    }

    // Re-publish with custom activate key (Mouse4 = 0x05).
    st.vehicleActive = false;
    st.activateVk    = 0x05;
    st.heartbeatMs   = 6000u;
    pub.publish(st);
    {
        const auto custom = reader.read(6100u);
        CHECK(custom.alive);
        CHECK(custom.vehicleArmed);
        CHECK(!custom.vehicleActive);
        CHECK(custom.inVehicle);
        CHECK(custom.activateVk == 0x05);
    }

    // shutdown() clears ownerActive so an already-attached reader immediately observes alive=false.
    pub.shutdown();
    CHECK(!pub.active());
    {
        const auto afterUnload = reader.read(6150u);
        CHECK(!afterUnload.alive);
        CHECK(!afterUnload.vehicleArmed);
        CHECK(!afterUnload.vehicleActive);
    }

    reader.close();
    CHECK(!reader.isOpen());
}

}  // namespace

int main() {
    testMathAndAbi();
    testConfigGen5DefaultsAndParsing();
    testLoaderGuardDedupeAndHandoff();
    testOneOutstandingAndPendingTimeoutNoRetrySpam();
    testFalseReturnRetryAndDropCapEntersWaitRelease();
    testProofPreservationAndLiveConfigDisable();
    testNaturalReleasePreservesMomentumAndNeverSnaps();
    testTapToTripLatchAndLateTapAdoption();
    testRegrabMidSettleDoesNotResubmit();
    testExplicitCutKeyAndDelayedRearm();
    testBlendAfterSettleMode();
    testOnFootGen5SpeedStackingAndHop();
    testVehiclePhysics64BitModelGen5ScalingAndSeatGuard();
    testSeamlessTransitionFootToVehicleAndHudToggle();
    testVehiclePrioritySharedSlotLifecycle();

    std::printf("PlayerControl 2.1 tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
