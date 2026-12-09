#include "overlay_policy.h"

#include <algorithm>

namespace kuro {

OverlayPoint computeOverlayPosition(const OverlayRect& gameRc,
                                    const OverlayRect& monitorBounds,
                                    int panelWidth,
                                    int panelHeight,
                                    int margin) noexcept {
    int x = gameRc.left + margin;
    int y = gameRc.top + margin;

    const int maxX = std::max(monitorBounds.left, monitorBounds.right - panelWidth);
    const int maxY = std::max(monitorBounds.top, monitorBounds.bottom - panelHeight);

    x = std::clamp(x, monitorBounds.left, maxX);
    y = std::clamp(y, monitorBounds.top, maxY);
    return {x, y};
}

OverlaySyncDecision evaluateOverlaySync(OverlaySyncState& state,
                                        bool wantVisible,
                                        uint64_t currentGeneration,
                                        int x,
                                        int y,
                                        int w,
                                        int h) noexcept {
    OverlaySyncDecision out{};
    if (!wantVisible) {
        if (state.visible) {
            out.shouldHide = true;
            state.visible = false;
        }
        return out;
    }

    const bool becameVisible = !state.visible;
    const bool movedOrResized =
        !state.hasPlaced || x != state.lastX || y != state.lastY || w != state.lastW || h != state.lastH;
    const bool genChanged = currentGeneration != state.renderedGeneration;

    out.shouldShow = becameVisible;
    out.shouldMove = becameVisible || movedOrResized;
    out.shouldInvalidate = becameVisible || movedOrResized || genChanged;

    state.visible = true;
    if (out.shouldMove) {
        state.hasPlaced = true;
        state.lastX = x;
        state.lastY = y;
        state.lastW = w;
        state.lastH = h;
    }
    if (genChanged) {
        state.renderedGeneration = currentGeneration;
    }
    return out;
}

bool OverlaySnapshotTracker::submit(const OverlaySnapshot& next) {
    if (hasValue_ && current_ == next) {
        return false;
    }
    current_ = next;
    hasValue_ = true;
    ++generation_;
    return true;
}

} // namespace kuro
