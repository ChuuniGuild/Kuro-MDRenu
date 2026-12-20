#include "menu_model.h"
#include "overlay.h"

#include <filesystem>
#include <string>

int main(int argc, char** argv) {
    using namespace kuro;
    std::filesystem::path assetsDir = (argc > 1 && argv[1] && argv[1][0] != '\0')
        ? std::filesystem::path(argv[1])
        : (std::filesystem::current_path() / "assets");
    const std::wstring dir    = assetsDir.wstring() + L"\\";
    const std::wstring banner = (assetsDir / "kuro-banner.png").wstring();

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
    view.playerControl.enabled = true;
    view.playerControl.vehicleEnabled = true;
    view.playerControl.blendAfterSettle = false;
    view.playerControl.phase = "Idle";
    view.playerControl.status = "Armed";
    view.playerControl.detail = "PlayerControl is ON (Mouse3 hold; independent of Story Lock).";

    view.cameraFix.available = true;
    view.cameraFix.anchorsMatched = true;
    view.cameraFix.detourInstalled = true;
    view.cameraFix.enabled = false;
    view.cameraFix.suppressVehicleCam = true;
    view.cameraFix.suppressCombatCam = true;
    view.cameraFix.exitActiveCinematics = true;
    view.cameraFix.diagnostics = true;
    view.cameraFix.statusKind = CameraStatusKind::Inactive;
    view.cameraFix.status = "Inactive";
    view.cameraFix.detourDetail = "Near-Relay 8B+7B";
    view.cameraFix.detail = "No Forced Cam is OFF (detour in pass-through). Gated by Story Lock.";

    view.toolsUnlocks.hotwireAvailable = true;
    view.toolsUnlocks.hotwireKeyLabel = "L";
    view.toolsUnlocks.unlockEngineReady = true;
    view.toolsUnlocks.unlockTableLoaded = true;
    view.toolsUnlocks.bankInventoryLoaded = true;
    view.toolsUnlocks.bankReady = true;
    view.toolsUnlocks.bankBalance = 25000;
    view.toolsUnlocks.workshopsConfigured = 9u;
    view.toolsUnlocks.workshopsUnlocked = 9u;
    view.toolsUnlocks.vehicleRegPnsReady = true;
    view.toolsUnlocks.vehicleRegPnsDevReady = true;
    view.toolsUnlocks.phoneDndArmed = true;
    view.toolsUnlocks.paynSprayObsReady = true;
    view.toolsUnlocks.viseTracerAvailable = true;

    view.status = "Story Lock: ON (free roam)";

    auto renderPage = [&](Page page, int selected, const std::wstring& filename,
                          bool devMode, uint32_t emoteIdx, uint32_t hits,
                          const std::string& feedback = {}) {
        view.devMode = devMode;
        MenuModel model;
        model.open = true;
        model.page = page;
        model.selected = selected;
        model.rebuild(view);
        OverlaySnapshot snap;
        snap.open         = true;
        snap.devMode      = devMode;
        snap.storyLock    = view.storyLock;
        snap.storyBlocked = view.storyBlocked;
        snap.focusActive  = view.focusAvailable && view.focusEnabled;
        snap.page         = page;
        snap.selected     = model.selected;
        snap.emoteIndex   = emoteIdx;
        snap.hitCounter   = hits;
        snap.rows         = model.rows;
        snap.hotkeyLabel  = "F6";
        snap.status       = view.status;
        snap.feedback     = feedback;
        writeOverlayPreview(dir + filename, banner, snap);
    };

    // 1. Home (Normal Mode, Emote 0: keyboard gremlin)
    renderPage(Page::Home, 0, L"preview-home.png", false, 0u, 480u);

    // 2. Home (DevMode ON: 1,000,000th Visitor retro ad + Cyberpunk WIP tab + Emote 3: Win98 pop-up Kuro)
    renderPage(Page::Home, 0, L"preview-home-devmode.png", true, 3u, 481u);

    // 3. Tools & Unlocks (DevMode ON: live Do Not Disturb + Pay 'n' Spray Observer + scrollbar + Emote 5)
    renderPage(Page::ToolsUnlocks, 7, L"preview-tools-devmode.png", true, 5u, 482u,
               "Pay 'n' Spray observer: ready (5 surgical hooks, 65k ring, F8 hotkey, tracer OFF)");

    // 4. Criminal Profile (Normal Mode, Emote 1: rage-typing Kuro)
    renderPage(Page::Criminal, 1, L"preview-criminal.png", false, 1u, 483u);

    // 5. Focus (Normal Mode, Emote 2: cheering Kuro)
    renderPage(Page::Focus, 0, L"preview-focus.png", false, 2u, 484u);

    // 6. PlayerControl (Normal Mode, Emote 4: flip phone heart)
    renderPage(Page::PlayerControl, 0, L"preview-playercontrol.png", false, 4u, 485u,
               "Independent of Story Lock; menu-open feeds all-false input");

    // 7. No Forced Cam Active (Normal Mode, Emote 6: angry pointing Kuro)
    view.cameraFix.enabled = true;
    view.cameraFix.statusKind = CameraStatusKind::Active;
    view.cameraFix.status = "Active";
    view.cameraFix.detail = "Blocking forced vehicle/combat camera cutaways in free roam (Story Lock ON).";
    renderPage(Page::CameraFix, 0, L"preview-camerafix.png", false, 6u, 486u,
               "Detour installed once via 8B+7B atomic near-relay; pass-through when OFF or Blocked");

    return 0;
}
