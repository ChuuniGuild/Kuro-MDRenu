#pragma once

#include "menu_model.h"

#include <cstdint>
#include <string>
#include <vector>

namespace kuro {

inline constexpr int kOverlayPanelWidth  = 940;
inline constexpr int kOverlayPanelHeight = 560;
inline constexpr int kOverlayTopLeftMargin = 16;

struct OverlaySnapshot {
    bool open = false;
    Page page = Page::Home;
    int selected = 0;
    std::vector<Row> rows;
    std::string feedback;
    std::string hotkeyLabel;
    std::string status;

    bool operator==(const OverlaySnapshot&) const = default;
};

struct OverlayRect {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
};

struct OverlayPoint {
    int x = 0;
    int y = 0;
    bool operator==(const OverlayPoint&) const = default;
};

struct OverlaySyncState {
    uint64_t renderedGeneration = 0;
    bool visible = false;
    bool hasPlaced = false;
    int lastX = 0;
    int lastY = 0;
    int lastW = 0;
    int lastH = 0;
};

struct OverlaySyncDecision {
    bool shouldShow = false;
    bool shouldHide = false;
    bool shouldMove = false;
    bool shouldInvalidate = false;
};

// Computes top-left panel coordinates at (gameRc.left + margin, gameRc.top + margin),
// clamped strictly onscreen inside monitorBounds. Never centers the menu.
OverlayPoint computeOverlayPosition(const OverlayRect& gameRc,
                                    const OverlayRect& monitorBounds,
                                    int panelWidth = kOverlayPanelWidth,
                                    int panelHeight = kOverlayPanelHeight,
                                    int margin = kOverlayTopLeftMargin) noexcept;

// Pure snapshot/invalidation tracker used by Overlay::threadMain and unit tests.
// Invalidates ONLY when the snapshot generation changed, the window became visible,
// or its position/size changed — NEVER on an idle timer tick.
OverlaySyncDecision evaluateOverlaySync(OverlaySyncState& state,
                                        bool wantVisible,
                                        uint64_t currentGeneration,
                                        int x,
                                        int y,
                                        int w,
                                        int h) noexcept;

// Pure snapshot generation cache: increments generation ONLY when snapshot content changes.
class OverlaySnapshotTracker {
public:
    bool submit(const OverlaySnapshot& next);
    uint64_t generation() const noexcept { return generation_; }
    const OverlaySnapshot& snapshot() const noexcept { return current_; }

private:
    OverlaySnapshot current_{};
    bool hasValue_ = false;
    uint64_t generation_ = 0;
};

} // namespace kuro
