#include "input.h"

#include <windows.h>

namespace mm {

namespace {

bool isProcessWindowForeground() noexcept {
    const HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0u;
    (void)GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

}  // namespace

bool MenuInputPoller::edgeDown(int vk, bool& prevState) noexcept {
    if (vk <= 0 || vk > 0xFE) {
        prevState = false;
        return false;
    }
    const bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    const bool rose = down && !prevState;
    prevState = down;
    return rose;
}

MenuInput MenuInputPoller::poll(int hotkeyVk, bool menuOpen) noexcept {
    MenuInput out{};
    if (!isProcessWindowForeground()) {
        prevToggle_ = false;
        prevEsc_    = false;
        prevBack_   = false;
        prevUp_     = false;
        prevDown_   = false;
        prevLeft_   = false;
        prevRight_  = false;
        prevEnter_  = false;
        return out;
    }

    out.toggleOpen = edgeDown(hotkeyVk, prevToggle_);
    if (!menuOpen) {
        prevEsc_   = false;
        prevBack_  = false;
        prevUp_    = false;
        prevDown_  = false;
        prevLeft_  = false;
        prevRight_ = false;
        prevEnter_ = false;
        return out;
    }

    const bool escPressed  = edgeDown(VK_ESCAPE, prevEsc_);
    const bool backPressed = edgeDown(VK_BACK,   prevBack_);
    out.closeEsc = escPressed || backPressed;
    out.navUp    = edgeDown(VK_UP,     prevUp_);
    out.navDown  = edgeDown(VK_DOWN,   prevDown_);
    out.navLeft  = edgeDown(VK_LEFT,   prevLeft_);
    out.navRight = edgeDown(VK_RIGHT,  prevRight_);
    out.confirm  = edgeDown(VK_RETURN, prevEnter_);
    return out;
}

bool MenuInputPoller::pollActionKey(int actionVk, bool menuOpen) noexcept {
    if (menuOpen || actionVk <= 0 || actionVk > 0xFE || !isProcessWindowForeground()) {
        prevAction_ = false;
        return false;
    }
    return edgeDown(actionVk, prevAction_);
}

bool MenuInputPoller::pollCameraDumpKey(int cameraDumpVk, bool menuOpen) noexcept {
    if (menuOpen || cameraDumpVk <= 0 || cameraDumpVk > 0xFE || !isProcessWindowForeground()) {
        prevCameraDump_ = false;
        return false;
    }
    return edgeDown(cameraDumpVk, prevCameraDump_);
}

bool MenuInputPoller::pollPaynSprayObsKey(int paynSprayObsVk, bool menuOpen) noexcept {
    if (menuOpen || paynSprayObsVk <= 0 || paynSprayObsVk > 0xFE || !isProcessWindowForeground()) {
        prevPaynSprayObs_ = false;
        return false;
    }
    return edgeDown(paynSprayObsVk, prevPaynSprayObs_);
}

bool MenuInputPoller::pollPhoneTraceKey(int phoneTraceVk, bool menuOpen) noexcept {
    if (menuOpen || phoneTraceVk <= 0 || phoneTraceVk > 0xFE || !isProcessWindowForeground()) {
        prevPhoneTrace_ = false;
        return false;
    }
    return edgeDown(phoneTraceVk, prevPhoneTrace_);
}

bool MenuInputPoller::pollCombatTraceKey(int combatTraceVk, bool menuOpen) noexcept {
    if (menuOpen || combatTraceVk <= 0 || combatTraceVk > 0xFE || !isProcessWindowForeground()) {
        prevCombatTrace_ = false;
        return false;
    }
    return edgeDown(combatTraceVk, prevCombatTrace_);
}

}  // namespace mm
