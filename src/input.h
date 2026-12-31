#pragma once

namespace mm {

struct MenuInput {
    bool toggleOpen = false;
    bool closeEsc = false;
    bool navUp = false;
    bool navDown = false;
    bool navLeft = false;
    bool navRight = false;
    bool confirm = false;
};

class MenuInputPoller {
public:
    MenuInput poll(int hotkeyVk, bool menuOpen) noexcept;
    // Polls a standalone gameplay hotkey (rising edge, foreground window only, suppressed while menu is open).
    bool pollActionKey(int actionVk, bool menuOpen) noexcept;
    // Polls the DevMode + cameraTraceEnabled camera dump/trace hotkey independently from hotwireKey (default NONE).
    bool pollCameraDumpKey(int cameraDumpVk, bool menuOpen) noexcept;
    // Polls the DevMode + paynSprayTraceEnabled Pay 'n' Spray observer start/stop hotkey (default NONE; menu closed).
    bool pollPaynSprayObsKey(int paynSprayObsVk, bool menuOpen) noexcept;
    // Polls the DevMode + phoneTraceEnabled phone trace -10s..+15s grab hotkey (default NONE; menu closed).
    bool pollPhoneTraceKey(int phoneTraceVk, bool menuOpen) noexcept;
    // Polls the DevMode + combatTraceEnabled combat/weapon trace -10s..+15s grab/flush hotkey (default O; menu closed).
    bool pollCombatTraceKey(int combatTraceVk, bool menuOpen) noexcept;

private:
    bool edgeDown(int vk, bool& prevState) noexcept;
    bool prevToggle_ = false;
    bool prevAction_ = false;
    bool prevCameraDump_ = false;
    bool prevPaynSprayObs_ = false;
    bool prevPhoneTrace_ = false;
    bool prevCombatTrace_ = false;
    bool prevEsc_ = false;
    bool prevBack_ = false;
    bool prevUp_ = false;
    bool prevDown_ = false;
    bool prevLeft_ = false;
    bool prevRight_ = false;
    bool prevEnter_ = false;
};

} // namespace mm
