#include "menu_model.h"
#include "overlay.h"

#include <filesystem>
#include <string>

int main() {
    using namespace kuro;
    const std::wstring dir    = (std::filesystem::current_path() / "assets").wstring() + L"\\";
    const std::wstring banner = dir + L"kuro-banner.png";

    FeatureView view{};
    view.story = {true, false, false};
    view.storyLock = true;
    view.storyBlocked = false;
    view.criminalAvailable = true;
    view.characters[0] = {true, 0, 0.0f, 0, false};
    view.characters[1] = {true, 3, -85.0f, 0, false};
    view.focusAvailable = true;
    view.focusEnabled = true;
    view.focusMeter = 13.0f;
    view.unlimitedFocus = false;

    view.playerControl.available = true;
    view.playerControl.enabled = false;
    view.playerControl.vehicleEnabled = true;
    view.playerControl.blendAfterSettle = false;
    view.playerControl.phase = "Idle";
    view.playerControl.status = "Inactive";
    view.playerControl.detail = "PlayerControl is OFF (default). Independent of Story Lock.";

    view.cameraFix.available = true;
    view.cameraFix.anchorsMatched = true;
    view.cameraFix.detourInstalled = true;
    view.cameraFix.enabled = false;
    view.cameraFix.suppressVehicleCam = true;
    view.cameraFix.exitActiveCinematics = true;
    view.cameraFix.diagnostics = true;
    view.cameraFix.statusKind = CameraStatusKind::Inactive;
    view.cameraFix.status = "Inactive";
    view.cameraFix.detourDetail = "Near-Relay 7B (Lock: ON)";
    view.cameraFix.detail = "CameraFix is OFF (detour in pass-through). Gated by Story Lock.";

    view.status = "Story Lock: ON (free roam)";

    auto renderPage = [&](Page page, int selected, const std::wstring& filename, const std::string& feedback = {}) {
        MenuModel model;
        model.open = true;
        model.page = page;
        model.selected = selected;
        model.rebuild(view);
        OverlaySnapshot snap;
        snap.open = true;
        snap.page = page;
        snap.selected = model.selected;
        snap.rows = model.rows;
        snap.hotkeyLabel = "F6";
        snap.status = view.status;
        snap.feedback = feedback;
        writeOverlayPreview(dir + filename, banner, snap);
    };

    // 1. Home
    renderPage(Page::Home, 0, L"preview-home.png");

    // 2. Criminal Profile
    renderPage(Page::Criminal, 1, L"preview-criminal.png");

    // 3. Focus
    renderPage(Page::Focus, 0, L"preview-focus.png");

    // 4. PlayerControl
    renderPage(Page::PlayerControl, 0, L"preview-playercontrol.png",
               "Independent of Story Lock; menu-open feeds all-false input");

    // 5. CameraFix (show Blocked state detail note as well)
    view.cameraFix.enabled = true;
    view.cameraFix.statusKind = CameraStatusKind::Active;
    view.cameraFix.status = "Active";
    view.cameraFix.detail = "Suppressing cinematic camera in free roam (Story Lock ON).";
    renderPage(Page::CameraFix, 0, L"preview-camerafix.png",
               "Detour installed once via 7B atomic near-relay; pass-through when OFF or Blocked");

    return 0;
}
