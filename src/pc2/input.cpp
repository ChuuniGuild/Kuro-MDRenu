#include "input.h"

#include <windows.h>

namespace pc2 {

namespace {

bool isKeyDown(int vk) {
    if (vk <= 0 || vk > 0xFE) return false;
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

bool gameWindowHasFocus() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

}  // namespace

void InputPoller::reset() {
    prevActivate_ = false;
    prevHop_      = false;
    prevCut_      = false;
    prevReload_   = false;
    prevHud_      = false;
}

InputState InputPoller::poll(const Config& cfg) {
    InputState s{};
    if (!gameWindowHasFocus()) {
        reset();
        return s;
    }

    const bool act    = isKeyDown(cfg.keyActivate);
    const bool hop    = isKeyDown(cfg.keyHop);
    const bool cut    = isKeyDown(cfg.keyCut);
    const bool reload = isKeyDown(cfg.keyReload);
    const bool hud    = isKeyDown(cfg.keyHud);

    s.activateHeld = act;
    s.freezeHeld   = isKeyDown(cfg.keyFreeze);
    s.fastHeld     = isKeyDown(cfg.keyFast);
    s.turboHeld    = isKeyDown(cfg.keyTurbo);
    s.slowHeld     = isKeyDown(cfg.keySlow);
    s.forwardHeld  = isKeyDown('W');
    s.backHeld     = isKeyDown('S');
    s.leftHeld     = isKeyDown('A');
    s.rightHeld    = isKeyDown('D');
    s.upHeld       = isKeyDown(cfg.keyUp);
    s.downHeld     = isKeyDown(cfg.keyDown);
    s.spinHeld     = isKeyDown(cfg.keySpin);

    s.activatePressed = act && !prevActivate_;
    s.hopPressed      = hop && !prevHop_;
    s.cutPressed      = cut && !prevCut_;
    s.reloadPressed   = reload && !prevReload_;
    s.hudPressed      = hud && !prevHud_;

    prevActivate_ = act;
    prevHop_      = hop;
    prevCut_      = cut;
    prevReload_   = reload;
    prevHud_      = hud;

    return s;
}

}  // namespace pc2
