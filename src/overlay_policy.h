#pragma once

#include "menu_model.h"

#include <cstdint>
#include <string>
#include <vector>

namespace kuro {

inline constexpr int kOverlayPanelWidth  = 940;
inline constexpr int kOverlayPanelHeight = 560;
inline constexpr int kOverlayTopLeftMargin = 16;

inline constexpr int kToastWidth        = 280;
inline constexpr int kToastHeight       = 34;
inline constexpr int kToastBottomMargin = 48;

inline constexpr uint32_t kKuroEmoteCount           = 9u;
inline constexpr uint64_t kKuroEmoteRotateIntervalMs = 6000u;

struct RgbColor {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    bool operator==(const RgbColor&) const = default;
};

struct OverlaySnapshot {
    bool open = false;
    bool devMode = false;
    bool storyLock = true;
    bool storyBlocked = false;
    bool focusActive = false;
    Page page = Page::Home;
    int selected = 0;
    uint32_t emoteIndex = 0u;
    uint32_t hitCounter = 480u;
    std::vector<Row> rows;
    std::string feedback;
    std::string hotkeyLabel;
    std::string status;
    std::string toast;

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

// Pure backbuffer cache validity state (separate valid flag avoids gen-0/gen-1 sentinel collisions).
struct BackbufferSyncState {
    bool     valid      = false;
    uint64_t generation = 0u;
};

bool shouldRedrawBackbuffer(const BackbufferSyncState& state, uint64_t currentGeneration) noexcept;
void markBackbufferRendered(BackbufferSyncState& state, uint64_t currentGeneration) noexcept;
void invalidateBackbuffer(BackbufferSyncState& state) noexcept;

// Maps verbose vehicle-registration refusal/failure summaries into concise actionable toast labels
// guaranteed to fit cleanly inside the 280px bottom toast pill.
std::string shortRegRefusalToast(const std::string& summary, bool isGamePns);

// Computes top-left panel coordinates at (gameRc.left + margin, gameRc.top + margin),
// clamped strictly onscreen inside monitorBounds. Never centers the menu.
OverlayPoint computeOverlayPosition(const OverlayRect& gameRc,
                                    const OverlayRect& monitorBounds,
                                    int panelWidth = kOverlayPanelWidth,
                                    int panelHeight = kOverlayPanelHeight,
                                    int margin = kOverlayTopLeftMargin) noexcept;

// Computes subtle bottom-center toast pill coordinates inside gameRc,
// clamped strictly onscreen inside monitorBounds.
OverlayPoint computeToastPosition(const OverlayRect& gameRc,
                                  const OverlayRect& monitorBounds,
                                  int toastWidth = kToastWidth,
                                  int toastHeight = kToastHeight,
                                  int bottomMargin = kToastBottomMargin) noexcept;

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

// Pure Win98 e-girl UI helpers (unit-tested offline).
uint32_t computeBannerEmoteIndex(uint64_t openElapsedMs, uint32_t pageOrdinal = 0u) noexcept;
const char* lookupKuroEmoteCaption(uint32_t emoteIndex) noexcept;
uint32_t computePostTripcodeHash(const std::string& key) noexcept;
std::string formatPostTripcode(const std::string& key);
std::string formatPostTimestamp(const std::string& key, int pageOrdinal, int rowIndex);
std::string lookupKuroRowBlurb(Page page, const std::string& label, const std::string& fallback);
std::string formatHitCounterDigits(uint32_t count);

// 4x4 ordered Bayer matrix quantized 256/16-bit dithered gradient color sampler.
// Uses chunky 2x2 retro pixels and 6-level per-channel Web/Win98 color quantization.
RgbColor sampleBayerDitheredGradient(int x, int y, RgbColor c0, RgbColor c1, float t, int pixelScale = 2) noexcept;

} // namespace kuro
