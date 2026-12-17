#pragma once

#include <cstdint>
#include <string>
#include "types.h"

namespace pc2 {

enum class ActivateMode {
    Hold,    // Default: active while activate key (Mouse3) is held down.
    Toggle,  // Press activate key once to engage, press again (or press cut / open menu / change seat) to disengage.
};

enum class ReleaseMode {
    Natural,          // Default: preserve limp state after settle; never auto-call SET_PED_CAN_RAGDOLL(false).
    BlendAfterSettle, // Optional: wait for settle + engineWaitAfterSettleMs, then one FALSE + cutRearmMs re-arm if still 6.
};

struct Config {
    // [Keys] — Win32 virtual key codes (defaults follow generation-5 HelixScript controls)
    int          keyActivate  = 0x04;                // VK_MBUTTON (Mouse3)
    ActivateMode activateMode = ActivateMode::Hold;  // Default: Hold (Mouse3); optional Toggle
    int keyFreeze   = 0x02;  // VK_RBUTTON (RMB)
    int keyFast     = 0x10;  // VK_SHIFT (gen-5 speed boost 1: x3)
    int keyTurbo    = 0x11;  // VK_CONTROL (gen-5 speed boost 2: x10; Shift+Ctrl = x30)
    int keySlow     = 0;     // Unbound by default (optional slow key, e.g. ALT)
    int keyUp       = 'X';   // gen-5 fly upwards
    int keyDown     = 'Z';   // gen-5 fly downwards
    int keyHop      = 'Q';   // optional grounded hop (set NONE to disable)
    int keySpin     = 0x20;  // VK_SPACE (gen-5 vehicle rotation mode: Space + WASD/Z/X)
    int keyCut      = 'N';   // explicit instant cut / emergency stand-up
    int keyReload   = 0x78;  // VK_F9
    int keyHud      = 0x79;  // VK_F10

    // [Ragdoll] — Generation-4-style underlying session & settle behavior
    RagdollClass requestClass            = RagdollClass::Fallback;
    ReleaseMode  releaseMode             = ReleaseMode::Natural;
    float        settleSpeed             = 0.5f;   // m/s threshold (gen-4 Velocity.Length() < 0.5)
    uint32_t     settleHoldMs            = 250;    // continuous settled duration before Observing
    uint32_t     settleMaxMs             = 8000;   // safety ceiling for Settling
    uint32_t     pendingTimeoutMs        = 2500;   // give-up if queued task never enters state 6
    uint32_t     dropCooldownMs          = 350;    // minimum delay between observed-drop replacements
    uint32_t     maxDropReplacements     = 3;      // hard cap per hold (well under 32-slot queue cap)
    bool         unblockGetupOnSettle    = false;  // opt-in probe: clears [comp+0x198] via _UNBLOCK_PED_GETUP
    uint32_t     engineWaitAfterSettleMs = 1500;   // wait after settle before BlendAfterSettle fallback
    uint32_t     naturalObserveMaxMs     = 6000;   // observation window in Observing before returning to Idle
    uint32_t     cutRearmMs              = 0;      // 0..500 ms re-arm after explicit N cut (unverified vs blend)
    bool         impactProof             = false;  // opt-in collision-only proof (preserves foreign bits via GET_ENTITY_PROOFS)

    // [OnFootForce]
    int32_t  footForceType   = 0;      // 0..5 (0 = world force at offset; 5 = ragdoll-component force)
    float    footBaseForce   = 20.0f;
    float    footVertForce   = 20.0f;
    float    footHopForce    = 14.0f;
    uint32_t footHopCooldown = 350;
    float    footHopMaxH     = 1.35f;
    float    footFastScale   = 3.0f;   // Shift (gen-5 ForceMult1)
    float    footTurboScale  = 10.0f;  // Ctrl  (gen-5 ForceMult2; Shift+Ctrl = 30x)
    float    footSlowScale   = 0.4f;   // Only applies if [Keys] slow is bound
    bool     camRotDegrees   = false;  // false = radians (verified default on Americas 1.0.2.1)

    // [Vehicle]
    bool     vehicleEnabled     = true;
    int32_t  vehicleForceType   = 1;      // 0..3 torque-capable force-at-offset; 1 is the merged-build default
    float    vehicleBaseForce   = 1.25f;
    float    vehicleVertForce   = 2.0f;
    float    vehicleHopForce    = 22.0f;
    uint32_t vehicleHopCooldown = 400;
    float    vehicleSpinScale   = 0.45f;
    float    vehicleFastScale   = 3.0f;   // Shift (gen-5 ForceMult1)
    float    vehicleTurboScale  = 10.0f;  // Ctrl  (gen-5 ForceMult2; Shift+Ctrl = 30x)
    float    vehicleSlowScale   = 0.4f;   // Only applies if [Keys] slow is bound
    bool     vehicleImpactProof = false;

    // [Hud]
    bool hudEnabled    = true;
    bool notifications = true;
    bool verboseLog    = true;

    bool operator==(const Config&) const noexcept = default;
};

// Parse INI text into `out` (starting from defaults or existing values). Unknown keys are ignored cleanly.
void parseConfigText(const std::string& text, Config& out);

// Load INI file from disk into `out`. Returns true if the file existed and was read.
bool loadConfigFile(const std::wstring& path, Config& out);

// Parse a Win32 virtual key name (e.g. "MOUSE3", "MBUTTON", "SHIFT", "CTRL", "SPACE", "Z", "X", "NONE", "0x5A").
bool parseVirtualKey(const std::string& raw, int& vkOut);

}  // namespace pc2
