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

private:
    bool edgeDown(int vk, bool& prevState) noexcept;
    bool prevToggle_ = false;
    bool prevEsc_ = false;
    bool prevUp_ = false;
    bool prevDown_ = false;
    bool prevLeft_ = false;
    bool prevRight_ = false;
    bool prevEnter_ = false;
};

} // namespace mm
