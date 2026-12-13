#include "integration.h"

namespace kuro {

CameraFixView buildCameraFixView(bool eligible,
                                 bool standaloneConflict,
                                 bool anchorsMatched,
                                 bool detourInstalled,
                                 bool /*hasCinematicNatives*/,
                                 const cf::Config& cfg,
                                 bool storyLock,
                                 bool storyBlocked,
                                 const std::string& conflictDetail,
                                 const std::string& detourDetail,
                                 const std::string& detourFailureReason) {
    CameraFixView out{};
    out.standaloneConflict   = standaloneConflict;
    out.anchorsMatched       = anchorsMatched;
    out.detourInstalled      = detourInstalled;
    out.enabled              = cfg.enabled;
    out.suppressVehicleCam   = cfg.suppressVehicleCam;
    out.suppressCombatCam    = cfg.suppressCombatCam;
    out.exitActiveCinematics = cfg.exitActiveCinematics;
    out.diagnostics          = cfg.diagnostics;
    out.detourDetail         = detourDetail + " (Lock: " + (storyLock ? "ON)" : "OFF)");

    if (standaloneConflict || !eligible) {
        out.available  = false;
        out.enabled    = false;
        out.statusKind = CameraStatusKind::Conflict;
        out.status     = "Disabled (standalone)";
        out.detail     = conflictDetail.empty()
            ? "Standalone CameraFix.asi or legacy slot conflict detected; integrated No Forced Cam disabled."
            : conflictDetail;
        return out;
    }

    if (!anchorsMatched) {
        out.available  = false;
        out.enabled    = false;
        out.statusKind = CameraStatusKind::Unavailable;
        out.status     = "Unavailable";
        out.detail     = "No Forced Cam detour tier anchors did not match; No Forced Cam disabled while core features stay active.";
        return out;
    }

    if (!detourInstalled) {
        out.available  = false;
        out.enabled    = false;
        out.statusKind = CameraStatusKind::Unavailable;
        out.status     = "Unavailable";
        out.detail     = !detourFailureReason.empty()
            ? ("No Forced Cam detour install failed (" + detourFailureReason +
               "); No Forced Cam forced OFF and director actions disabled.")
            : "Atomic near-relay No Forced Cam detours not installed; No Forced Cam stays Unavailable even when cinematic natives exist.";
        return out;
    }

    out.available = true;
    if (!cfg.enabled) {
        out.statusKind = CameraStatusKind::Inactive;
        out.status     = "Inactive";
        out.detail     = "No Forced Cam is OFF (detour in pass-through). Enable here or in KuroMDRenu.ini.";
    } else if (storyBlocked) {
        out.statusKind = CameraStatusKind::Blocked;
        out.status     = "Blocked";
        out.detail     = "Paused by Story Lock (mission/cutscene active or story state unknown; detour in pass-through).";
    } else {
        out.statusKind = CameraStatusKind::Active;
        out.status     = "Active";
        out.detail     = storyLock
            ? "Blocking forced vehicle/combat camera cutaways in free roam (Story Lock ON)."
            : "Blocking forced vehicle/combat camera cutaways (Story Lock OFF for this session).";
    }
    return out;
}

pc2::Config PlayerControlHost::sanitizeConfig(pc2::Config cfg) noexcept {
    // Retire dead F10 HUD and standalone F9 reload in merged Kuro MDRenu.
    cfg.hudEnabled = false;
    cfg.keyHud     = 0;
    cfg.keyReload  = 0;
    return cfg;
}

PlayerControlHost::PlayerControlHost(const pc2::Config& initialCfg, bool initialEnabled)
    : controller_(sanitizeConfig(initialCfg)),
      enabled_(initialEnabled) {}

void PlayerControlHost::setConfig(const pc2::Config& cfg) {
    controller_.setConfig(sanitizeConfig(cfg));
}

void PlayerControlHost::tick(pc2::IGameApi& api,
                             const pc2::InputState& rawInput,
                             bool menuOpen,
                             bool eligible,
                             bool liveNatives,
                             uint64_t nowMs) {
    if (!eligible || !liveNatives || !enabled_) {
        if (wasActive_) {
            controller_.shutdown(api, nowMs);
            wasActive_ = false;
        }
        return;
    }

    wasActive_ = true;

    // Menu-open MUST feed all-false input (and clear any Toggle latch) so active vehicle/ragdoll holds release cleanly without snapping.
    pc2::InputState effective{};
    if (!menuOpen) {
        effective               = rawInput;
        effective.hudPressed    = false;
        effective.reloadPressed = false;
    } else {
        controller_.resetToggle();
    }

    controller_.tick(api, effective, nowMs);
}

void PlayerControlHost::shutdown(pc2::IGameApi& api, uint64_t nowMs) {
    controller_.shutdown(api, nowMs);
    wasActive_ = false;
}

pc2::VehiclePriorityState PlayerControlHost::computeVehiclePriority(bool menuOpen,
                                                                    bool eligible,
                                                                    bool liveNatives,
                                                                    uint64_t nowMs) const noexcept {
    pc2::VehiclePriorityState out{};
    out.heartbeatMs = nowMs;

    const pc2::Config& cfg = controller_.config();
    const bool validVk = cfg.keyActivate > 0 && cfg.keyActivate <= 0xFE;
    const bool armed   = eligible && liveNatives && enabled_ && !menuOpen && cfg.vehicleEnabled && validVk;
    if (!armed) {
        return out;
    }

    out.vehicleArmed  = true;
    out.vehicleActive = controller_.vehicle().isActive();
    out.inVehicle     = controller_.lastInVehicle();
    out.activateVk    = cfg.keyActivate;
    return out;
}

PlayerControlView PlayerControlHost::buildView(bool eligible,
                                               bool standaloneConflict,
                                               bool liveNatives,
                                               bool menuOpen,
                                               const std::string& conflictDetail) const {
    PlayerControlView out{};
    out.standaloneConflict = standaloneConflict;
    out.enabled            = enabled_;
    out.vehicleEnabled     = controller_.config().vehicleEnabled;
    out.toggleActivate     = (controller_.config().activateMode == pc2::ActivateMode::Toggle);
    out.blendAfterSettle   = (controller_.config().releaseMode == pc2::ReleaseMode::BlendAfterSettle);
    out.menuPaused         = menuOpen && enabled_;
    out.phase              = pc2::phaseName(controller_.ragdoll().phase());

    if (standaloneConflict || !eligible) {
        out.available = false;
        out.status    = "Disabled (standalone)";
        out.detail    = conflictDetail.empty()
            ? "Standalone PlayerControl.asi or legacy slot conflict detected; integrated PlayerControl disabled."
            : conflictDetail;
        return out;
    }

    if (!liveNatives) {
        out.available = false;
        out.status    = "Unavailable";
        out.detail    = "Waiting for live VISE natives capability.";
        return out;
    }

    out.available = true;
    if (!enabled_) {
        out.status = "Inactive";
        out.detail = "PlayerControl is OFF (default). Independent of Story Lock.";
        return out;
    }

    if (menuOpen) {
        out.status = "Paused (Menu)";
        out.detail = "Menu is open: feeding all-false input so active sessions release cleanly without snapping.";
        return out;
    }

    if (controller_.vehicle().isActive()) {
        out.status = controller_.vehicle().telemetry().frozen ? "Active (Vehicle Frozen)" : "Active (Vehicle)";
    } else if (controller_.ragdoll().isManaging()) {
        out.status = std::string("Active (") + pc2::phaseName(controller_.ragdoll().phase()) + ")";
    } else {
        out.status = "Active (Ready)";
    }
    out.detail = out.toggleActivate
        ? "Independent of Story Lock. Press Mouse3 to toggle on foot or in vehicle; press again or N to release."
        : "Independent of Story Lock. Hold Mouse3 on foot or in vehicle; N cuts ragdoll.";
    return out;
}

}  // namespace kuro
