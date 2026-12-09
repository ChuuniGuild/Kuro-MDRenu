#pragma once

#include "config.h"

namespace pc2 {

struct InputState {
    // Held states
    bool activateHeld = false;
    bool freezeHeld   = false;
    bool fastHeld     = false;  // Speed boost 1 (Shift, x3)
    bool turboHeld    = false;  // Speed boost 2 (Ctrl, x10; Shift+Ctrl = x30)
    bool slowHeld     = false;  // Optional slow modifier (unbound by default)
    bool forwardHeld  = false;
    bool backHeld     = false;
    bool leftHeld     = false;
    bool rightHeld    = false;
    bool upHeld       = false;
    bool downHeld     = false;
    bool spinHeld     = false;

    // Rising-edge events (true only on the frame the key transitions up -> down)
    bool activatePressed = false;
    bool hopPressed      = false;
    bool cutPressed      = false;
    bool reloadPressed   = false;
    bool hudPressed      = false;
};

class InputPoller {
public:
    InputState poll(const Config& cfg);
    void       reset();

private:
    bool prevActivate_ = false;
    bool prevHop_      = false;
    bool prevCut_      = false;
    bool prevReload_   = false;
    bool prevHud_      = false;
};

}  // namespace pc2
