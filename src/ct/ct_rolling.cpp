// ct_rolling.cpp -- Pure rolling window (manual -10s..+15s and auto-grab -5s..+5s),
// report/tail formatting, and reload planner for Combat Trace Finder V2.
#include "ct_rolling.h"

#include <cstdio>
#include <utility>

namespace ct {

void CombatRollingWindow::reset() noexcept {
    preRing_.clear();
    frozenPre_.clear();
    postEvents_.clear();
    capturing_           = false;
    capturingAuto_       = false;
    preRollWindowMs_     = kCombatRollingPreRollMs;
    postRollWindowMs_    = kCombatRollingPostRollMs;
    triggerReason_.clear();
    fileTag_.clear();
    contextLine_.clear();
    triggerMs_           = 0u;
    deadlineMs_          = 0u;
    maxPreMs_            = 0u;
    preOverflowPruned_   = 0u;
    prePrunedForCapture_ = 0u;
    postDropped_         = 0u;
}

void CombatRollingWindow::prunePre(uint64_t nowMs) noexcept {
    const uint64_t refMs  = (nowMs > maxPreMs_) ? nowMs : maxPreMs_;
    const uint64_t cutoff = (refMs > kCombatRollingPreRollMs) ? (refMs - kCombatRollingPreRollMs) : 0u;
    while (!preRing_.empty() && preRing_.front().elapsedMs < cutoff) {
        preRing_.pop_front();
    }
}

void CombatRollingWindow::appendPre(uint64_t elapsedMs, const std::string& line) {
    if (elapsedMs > maxPreMs_) maxPreMs_ = elapsedMs;
    prunePre(maxPreMs_);
    const uint64_t cutoff = (maxPreMs_ > kCombatRollingPreRollMs) ? (maxPreMs_ - kCombatRollingPreRollMs) : 0u;
    if (elapsedMs < cutoff) {
        // Out-of-order MPSC event already outside the -10s rolling pre-roll window.
        return;
    }
    if (preRing_.size() >= kCombatRollingMaxPreEvents) {
        preRing_.pop_front();
        ++preOverflowPruned_;
    }
    // Keep preRing_ non-decreasing in elapsedMs so out-of-order MPSC arrivals never block
    // front-pruning or corrupt pre-roll bounds. Fast path is O(1) push_back.
    if (preRing_.empty() || elapsedMs >= preRing_.back().elapsedMs) {
        preRing_.push_back(CombatWindowEvent{elapsedMs, line});
    } else {
        auto it = preRing_.end();
        while (it != preRing_.begin() && (it - 1)->elapsedMs > elapsedMs) {
            --it;
        }
        preRing_.insert(it, CombatWindowEvent{elapsedMs, line});
    }
}

void CombatRollingWindow::pushEvent(uint64_t elapsedMs, std::string line) {
    appendPre(elapsedMs, line);
    if (capturing_ && elapsedMs >= triggerMs_ && elapsedMs <= deadlineMs_) {
        if (postEvents_.size() < kCombatRollingMaxPostEvents) {
            postEvents_.push_back(CombatWindowEvent{elapsedMs, std::move(line)});
        } else {
            ++postDropped_;
        }
    }
}

bool CombatRollingWindow::triggerManual(uint64_t nowMs, std::string reason, std::string contextLine) {
    if (capturing_) return false;
    prunePre(nowMs);
    const uint64_t manualCutoff = (nowMs > kCombatRollingPreRollMs) ? (nowMs - kCombatRollingPreRollMs) : 0u;
    frozenPre_.clear();
    for (const auto& ev : preRing_) {
        if (ev.elapsedMs >= manualCutoff && ev.elapsedMs <= nowMs) {
            frozenPre_.push_back(ev);
        }
    }
    postEvents_.clear();
    capturing_           = true;
    capturingAuto_       = false;
    preRollWindowMs_     = kCombatRollingPreRollMs;
    postRollWindowMs_    = kCombatRollingPostRollMs;
    triggerReason_       = reason.empty() ? std::string("hotkey") : std::move(reason);
    fileTag_.clear();
    contextLine_         = std::move(contextLine);
    triggerMs_           = nowMs;
    deadlineMs_          = nowMs + kCombatRollingPostRollMs;
    prePrunedForCapture_ = preOverflowPruned_;
    postDropped_         = 0u;
    return true;
}

bool CombatRollingWindow::triggerAuto(uint64_t nowMs,
                                      std::string reason,
                                      std::string fileTag,
                                      std::string contextLine) {
    if (capturing_) return false;
    prunePre(nowMs);
    const uint64_t autoCutoff = (nowMs > kCombatAutoPreRollMs) ? (nowMs - kCombatAutoPreRollMs) : 0u;
    frozenPre_.clear();
    for (const auto& ev : preRing_) {
        if (ev.elapsedMs >= autoCutoff && ev.elapsedMs <= nowMs) {
            frozenPre_.push_back(ev);
        }
    }
    postEvents_.clear();
    capturing_           = true;
    capturingAuto_       = true;
    preRollWindowMs_     = kCombatAutoPreRollMs;
    postRollWindowMs_    = kCombatAutoPostRollMs;
    triggerReason_       = reason.empty() ? std::string("auto") : std::move(reason);
    fileTag_             = std::move(fileTag);
    contextLine_         = std::move(contextLine);
    triggerMs_           = nowMs;
    deadlineMs_          = nowMs + kCombatAutoPostRollMs;
    prePrunedForCapture_ = preOverflowPruned_;
    postDropped_         = 0u;
    return true;
}

bool CombatRollingWindow::pollReady(uint64_t nowMs,
                                    CombatWindowReport& out,
                                    bool forceFlush,
                                    uint64_t flushCutoffMs) {
    if (!capturing_) return false;
    if (!forceFlush && nowMs < deadlineMs_) return false;

    const uint64_t effectiveLimit = (forceFlush && flushCutoffMs < deadlineMs_)
        ? ((flushCutoffMs >= triggerMs_) ? flushCutoffMs : triggerMs_)
        : deadlineMs_;

    std::vector<CombatWindowEvent> boundedPost;
    boundedPost.reserve(postEvents_.size());
    for (auto& ev : postEvents_) {
        if (ev.elapsedMs <= effectiveLimit) {
            boundedPost.push_back(std::move(ev));
        }
    }

    out                  = CombatWindowReport{};
    out.isAuto           = capturingAuto_;
    out.forcedEarly      = forceFlush && (effectiveLimit < deadlineMs_ || nowMs < deadlineMs_);
    out.preRollWindowMs  = preRollWindowMs_;
    out.postRollWindowMs = postRollWindowMs_;
    out.triggerReason    = triggerReason_;
    out.fileTag          = fileTag_;
    out.contextLine      = contextLine_;
    out.triggerMs        = triggerMs_;
    out.endMs            = deadlineMs_;
    out.actualEndMs      = (forceFlush && flushCutoffMs < nowMs) ? effectiveLimit : nowMs;
    out.preLinesPruned   = prePrunedForCapture_;
    out.postLinesDropped = postDropped_;
    out.preEvents        = std::move(frozenPre_);
    out.postEvents       = std::move(boundedPost);

    frozenPre_.clear();
    postEvents_.clear();
    capturing_     = false;
    capturingAuto_ = false;
    return true;
}

uint32_t CombatRollingWindow::remainingSec(uint64_t nowMs) const noexcept {
    if (!capturing_ || nowMs >= deadlineMs_) return 0u;
    const uint64_t remMs = deadlineMs_ - nowMs;
    return static_cast<uint32_t>((remMs + 999u) / 1000u);
}

static void appendCountersSummary(std::string& out, const CombatDiagCounters& diag) {
    char buf[256];
    out += "# site_hits:";
    for (uint8_t i = 0u; i < kCtSiteCount; ++i) {
        std::snprintf(buf, sizeof(buf), " %s=%llu",
                      kCtSites[i].code,
                      static_cast<unsigned long long>(diag.siteHits[i]));
        out += buf;
    }
    std::snprintf(buf, sizeof(buf), " snaps=%llu throttled=%llu\n",
                  static_cast<unsigned long long>(diag.snapCount),
                  static_cast<unsigned long long>(diag.throttledCount));
    out += buf;
}

std::string formatCombatWindowReport(const CombatWindowReport& rep,
                                     const char* shaHex,
                                     uint64_t imageBase,
                                     uint32_t sitesOk,
                                     uint32_t sitesTotal,
                                     uint64_t ringDropped,
                                     const CombatDiagCounters& diag) {
    std::string out;
    out.reserve(4096u + (rep.preEvents.size() + rep.postEvents.size()) * 96u);

    char hdr[640];
    std::snprintf(hdr, sizeof(hdr),
                  "# Kuro MDRenu Combat Trace Finder V2 (DevMode read-only, forced-melee focused)\n"
                  "# target_sha256=%s image_base=0x%016llX sites=%u/%u ring_dropped=%llu\n"
                  "# mode=%s trigger=%s trigger_ms=%llu planned_end_ms=%llu actual_end_ms=%llu early_flush=%u\n"
                  "# pre_events=%zu post_events=%zu pre_pruned=%llu post_dropped=%llu\n",
                  (shaHex && shaHex[0] != '\0') ? shaHex : "unknown",
                  static_cast<unsigned long long>(imageBase),
                  sitesOk, sitesTotal,
                  static_cast<unsigned long long>(ringDropped),
                  rep.isAuto ? "auto" : "manual",
                  rep.triggerReason.c_str(),
                  static_cast<unsigned long long>(rep.triggerMs),
                  static_cast<unsigned long long>(rep.endMs),
                  static_cast<unsigned long long>(rep.actualEndMs),
                  rep.forcedEarly ? 1u : 0u,
                  rep.preEvents.size(),
                  rep.postEvents.size(),
                  static_cast<unsigned long long>(rep.preLinesPruned),
                  static_cast<unsigned long long>(rep.postLinesDropped));
    out += hdr;
    if (!rep.contextLine.empty()) {
        out += "# trigger_context: ";
        out += rep.contextLine;
        out.push_back('\n');
    }
    appendCountersSummary(out, diag);

    out += "# sites_legend:";
    for (uint8_t i = 0u; i < kCtSiteCount; ++i) {
        std::snprintf(hdr, sizeof(hdr), " %s=%s(0x%08X)",
                      kCtSites[i].code, kCtSites[i].name, kCtSites[i].rva);
        out += hdr;
    }
    const unsigned preSec  = static_cast<unsigned>(rep.preRollWindowMs / 1000u);
    const unsigned postSec = static_cast<unsigned>(rep.postRollWindowMs / 1000u);
    std::snprintf(hdr, sizeof(hdr), "\n# --- PRE-ROLL (-%us) ---\n", preSec);
    out += hdr;
    for (const auto& ev : rep.preEvents) {
        out += ev.line;
        if (out.empty() || out.back() != '\n') out.push_back('\n');
    }
    std::snprintf(hdr, sizeof(hdr), "# --- TRIGGER ---\n# --- POST-ROLL (+%us) ---\n", postSec);
    out += hdr;
    for (const auto& ev : rep.postEvents) {
        out += ev.line;
        if (out.empty() || out.back() != '\n') out.push_back('\n');
    }
    out += "# --- END ---\n";
    return out;
}

std::string formatCombatTailSnapshot(const std::deque<std::string>& lines,
                                     const char* shaHex,
                                     uint64_t imageBase,
                                     uint32_t sitesOk,
                                     uint32_t sitesTotal,
                                     uint64_t elapsedMs,
                                     uint64_t ringDropped,
                                     const CombatDiagCounters& diag) {
    std::string out;
    out.reserve(2048u + lines.size() * 96u);
    char hdr[384];
    std::snprintf(hdr, sizeof(hdr),
                  "# Kuro MDRenu Combat Trace V2 Rolling Tail (last %zu lines)\n"
                  "# target_sha256=%s image_base=0x%016llX sites=%u/%u elapsed_ms=%llu ring_dropped=%llu\n",
                  lines.size(),
                  (shaHex && shaHex[0] != '\0') ? shaHex : "unknown",
                  static_cast<unsigned long long>(imageBase),
                  sitesOk, sitesTotal,
                  static_cast<unsigned long long>(elapsedMs),
                  static_cast<unsigned long long>(ringDropped));
    out += hdr;
    appendCountersSummary(out, diag);
    for (const auto& l : lines) {
        out += l;
        if (out.empty() || out.back() != '\n') out.push_back('\n');
    }
    return out;
}

CombatTraceReloadAction planCombatTraceReload(bool active,
                                              bool hooksArmed,
                                              bool nextDevMode,
                                              bool nextCombatTraceEnabled) noexcept {
    if (!active) {
        if (nextDevMode && nextCombatTraceEnabled) {
            return CombatTraceReloadAction::RestartRequired;
        }
        return CombatTraceReloadAction::StayDormant;
    }

    if (!nextDevMode || !nextCombatTraceEnabled) {
        return CombatTraceReloadAction::ShutdownToDormant;
    }

    if (!hooksArmed) {
        return CombatTraceReloadAction::RestartRequired;
    }

    return CombatTraceReloadAction::NoChange;
}

}  // namespace ct
