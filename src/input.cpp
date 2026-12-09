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
        prevUp_    = false;
        prevDown_  = false;
        prevLeft_  = false;
        prevRight_ = false;
        prevEnter_ = false;
        return out;
    }

    out.closeEsc = edgeDown(VK_ESCAPE, prevEsc_);
    out.navUp    = edgeDown(VK_UP,     prevUp_);
    out.navDown  = edgeDown(VK_DOWN,   prevDown_);
    out.navLeft  = edgeDown(VK_LEFT,   prevLeft_);
    out.navRight = edgeDown(VK_RIGHT,  prevRight_);
    out.confirm  = edgeDown(VK_RETURN, prevEnter_);
    return out;
}

}  // namespace mm
