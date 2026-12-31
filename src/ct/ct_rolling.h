// ct_rolling.h -- Pure rolling pre-roll / post-roll window (manual -10s..+15s and
// auto-grab -5s..+5s), crash-surviving KuroCombatTail.txt formatter, full
// KuroCombatTrace_*.txt / KuroCombatAuto_*.txt formatter, and no-rehook reload planner
// for Combat Trace Finder V2.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "ct_sites.h"

namespace ct {

inline constexpr uint64_t    kCombatRollingPreRollMs     = 10000u;  // -10 s manual pre-roll
inline constexpr uint64_t    kCombatRollingPostRollMs    = 15000u;  // +15 s manual post-roll
inline constexpr uint64_t    kCombatAutoPreRollMs        = 5000u;   // -5 s auto-grab pre-roll
inline constexpr uint64_t    kCombatAutoPostRollMs       = 5000u;   // +5 s auto-grab post-roll
inline constexpr uint64_t    kCombatAutoCooldownMs       = 1500u;   // cooldown after auto-grab ends
inline constexpr std::size_t kCombatRollingMaxPreEvents  = 16384u;
inline constexpr std::size_t kCombatRollingMaxPostEvents = 16384u;
inline constexpr std::size_t kCombatTailMaxLines         = 200u;
inline constexpr uint64_t    kCombatTailFlushIntervalMs  = 250u;

struct CombatDiagCounters {
    std::array<uint64_t, kCtSiteCount> siteHits{};
    uint64_t                           snapCount      = 0u;
    uint64_t                           throttledCount = 0u;
};

struct CombatWindowEvent {
    uint64_t    elapsedMs = 0u;
    std::string line;
};

struct CombatWindowReport {
    bool                           isAuto           = false;
    bool                           forcedEarly      = false;
    uint64_t                       preRollWindowMs  = kCombatRollingPreRollMs;
    uint64_t                       postRollWindowMs = kCombatRollingPostRollMs;
    std::string                    triggerReason;
    std::string                    fileTag;       // e.g. "gun_ped", "gun_veh", "melee_ped", "unarmed_ped"
    std::string                    contextLine;   // e.g. "wpnClass=FIREARM weap=0x... grp=0x... tgt=3(ped)"
    uint64_t                       triggerMs        = 0u;
    uint64_t                       endMs            = 0u;
    uint64_t                       actualEndMs      = 0u;
    uint64_t                       preLinesPruned   = 0u;
    uint64_t                       postLinesDropped = 0u;
    std::vector<CombatWindowEvent> preEvents;
    std::vector<CombatWindowEvent> postEvents;
};

class CombatRollingWindow {
public:
    void reset() noexcept;

    void pushEvent(uint64_t elapsedMs, std::string line);

    // Starts a manual -10s..+15s capture window. Returns false if already capturing.
    bool triggerManual(uint64_t nowMs, std::string reason = "hotkey", std::string contextLine = {});

    // Starts an auto-grab -5s..+5s capture window. Returns false if already capturing.
    bool triggerAuto(uint64_t nowMs,
                     std::string reason,
                     std::string fileTag,
                     std::string contextLine = {});

    // Polls for completion (deadline reached or forceFlush=true for early finish/shutdown).
    // When forceFlush is true and flushCutoffMs < deadlineMs, post-roll events after
    // flushCutoffMs are excluded so early flush honors the exact keypress timestamp.
    bool pollReady(uint64_t nowMs,
                   CombatWindowReport& out,
                   bool forceFlush = false,
                   uint64_t flushCutoffMs = UINT64_MAX);

    [[nodiscard]] bool capturing() const noexcept { return capturing_; }
    [[nodiscard]] bool capturingAuto() const noexcept { return capturing_ && capturingAuto_; }
    [[nodiscard]] uint64_t deadlineMs() const noexcept { return deadlineMs_; }
    [[nodiscard]] uint32_t remainingSec(uint64_t nowMs) const noexcept;
    [[nodiscard]] std::size_t preBufferSize() const noexcept { return preRing_.size(); }

private:
    void prunePre(uint64_t nowMs) noexcept;
    void appendPre(uint64_t elapsedMs, const std::string& line);

    std::deque<CombatWindowEvent>  preRing_;
    std::vector<CombatWindowEvent> frozenPre_;
    std::vector<CombatWindowEvent> postEvents_;
    bool                           capturing_           = false;
    bool                           capturingAuto_       = false;
    uint64_t                       preRollWindowMs_     = kCombatRollingPreRollMs;
    uint64_t                       postRollWindowMs_    = kCombatRollingPostRollMs;
    std::string                    triggerReason_;
    std::string                    fileTag_;
    std::string                    contextLine_;
    uint64_t                       triggerMs_           = 0u;
    uint64_t                       deadlineMs_          = 0u;
    uint64_t                       maxPreMs_            = 0u;
    uint64_t                       preOverflowPruned_   = 0u;
    uint64_t                       prePrunedForCapture_ = 0u;
    uint64_t                       postDropped_         = 0u;
};

// Returns true iff C04 [task+0xA98] underwent the verified bit-7 rising strike transition
// (e.g. 0x00 -> 0x80), rejecting falling edges (0x80 -> 0x00), already-set churn (0x80 -> 0xA0),
// and unrelated low-bit toggles.
[[nodiscard]] inline constexpr bool isC04StrikeTriggerTransition(uint8_t bBefore, uint8_t bAfter) noexcept {
    return ((bBefore & 0x80u) == 0u) && ((bAfter & 0x80u) != 0u);
}

[[nodiscard]] std::string formatCombatWindowReport(const CombatWindowReport& rep,
                                                   const char* shaHex,
                                                   uint64_t imageBase,
                                                   uint32_t sitesOk,
                                                   uint32_t sitesTotal,
                                                   uint64_t ringDropped,
                                                   const CombatDiagCounters& diag = {});

[[nodiscard]] std::string formatCombatTailSnapshot(const std::deque<std::string>& lines,
                                                   const char* shaHex,
                                                   uint64_t imageBase,
                                                   uint32_t sitesOk,
                                                   uint32_t sitesTotal,
                                                   uint64_t elapsedMs,
                                                   uint64_t ringDropped,
                                                   const CombatDiagCounters& diag = {});

// CombatTrace never installs hooks on INI reload (hooks arm once on first eligible live tick;
// re-arming from dormant always requires a restart). Turning EITHER DevMode OFF or
// combatTraceEnabled OFF while active triggers full host-managed teardown (ShutdownToDormant)
// so dormant mode always guarantees zero hooks, zero writer thread, and zero file I/O.
enum class CombatTraceReloadAction : uint8_t {
    StayDormant       = 0,
    NoChange          = 1,
    RestartRequired   = 2,
    ShutdownToDormant = 3,
};

[[nodiscard]] CombatTraceReloadAction planCombatTraceReload(bool active,
                                                            bool hooksArmed,
                                                            bool nextDevMode,
                                                            bool nextCombatTraceEnabled) noexcept;

}  // namespace ct
