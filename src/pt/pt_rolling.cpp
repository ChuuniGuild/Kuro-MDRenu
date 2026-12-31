// pt_rolling.cpp -- Pure -10s..+15s rolling window, crash-surviving tail formatter,
// and no-rehook reload planner for PhoneTrace V3.
#include "pt_rolling.h"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace pt {

namespace {

constexpr uint8_t kCreateFlagIsPlayer = 0x02u;
constexpr uint8_t kCreateFlagVetoed   = 0x04u;

bool isAuthoritativeAutoStart(PhoneAutoTriggerKind kind) noexcept {
    return kind == PhoneAutoTriggerKind::CreateRing ||
           kind == PhoneAutoTriggerKind::IncomingRing ||
           kind == PhoneAutoTriggerKind::ForcedPickup ||
           kind == PhoneAutoTriggerKind::DndBlocked;
}

}  // namespace

PhoneAutoTriggerKind classifyPhoneAutoTrigger(const PTEvent& ev) noexcept {
    switch (ev.kind) {
    case PtEvt::Create: {
        // Vetoed creates emit a paired PtEvt::DndBlock immediately after.
        if ((ev.flags & kCreateFlagVetoed) != 0u) return PhoneAutoTriggerKind::None;
        // Require an explicit known player match; never auto-start on NPC or unknown ped handles.
        if ((ev.flags & kCreateFlagIsPlayer) == 0u) return PhoneAutoTriggerKind::None;
        const int32_t st = static_cast<int32_t>(ev.aux);
        if (st == 15) return PhoneAutoTriggerKind::CreateRing;
        return PhoneAutoTriggerKind::None;
    }
    case PtEvt::DndBlock:
        return PhoneAutoTriggerKind::DndBlocked;
    case PtEvt::Set:
        if (ev.f1 == 15u && ev.a1 == 9u) {
            return PhoneAutoTriggerKind::ForcedPickup;
        }
        if (ev.a1 == 15u) {
            return PhoneAutoTriggerKind::IncomingRing;
        }
        return PhoneAutoTriggerKind::None;
    default:
        return PhoneAutoTriggerKind::None;
    }
}

const char* phoneSessionExtendReason(const PTEvent& ev) noexcept {
    if (ev.kind == PtEvt::Create) {
        if ((ev.flags & kCreateFlagVetoed) != 0u) return nullptr;
        if ((ev.flags & kCreateFlagIsPlayer) == 0u) return nullptr;
        const int32_t st = static_cast<int32_t>(ev.aux);
        if (st == 15) return phoneAutoTriggerReason(PhoneAutoTriggerKind::CreateRing);
        if (st == 4 || st == 6 || st == 21) return "call_pose(create)";
        return nullptr;
    }
    if (ev.kind == PtEvt::Outcome && ev.a3 == 1u) {
        return "outcome(answer=1)";
    }
    const PhoneAutoTriggerKind k = classifyPhoneAutoTrigger(ev);
    return (k != PhoneAutoTriggerKind::None) ? phoneAutoTriggerReason(k) : nullptr;
}

bool isPhoneSessionExtendEvent(const PTEvent& ev) noexcept {
    return phoneSessionExtendReason(ev) != nullptr;
}

const char* phoneAutoTriggerReason(PhoneAutoTriggerKind kind) noexcept {
    switch (kind) {
    case PhoneAutoTriggerKind::IncomingRing: return "auto:ring(new=15)";
    case PhoneAutoTriggerKind::ForcedPickup: return "auto:forced_pickup(15->9)";
    case PhoneAutoTriggerKind::CreateRing:   return "auto:ring(create=15)";
    case PhoneAutoTriggerKind::DndBlocked:   return "auto:dnd_block";
    default:                                 return "auto";
    }
}

void PhoneRollingWindow::reset() noexcept {
    preRing_.clear();
    frozenPre_.clear();
    postEvents_.clear();
    capturing_                    = false;
    isAuto_                       = false;
    hasLastAutoFlush_             = false;
    triggerReason_.clear();
    triggerMs_                    = 0u;
    deadlineMs_                   = 0u;
    lastExtendReportedDeadlineMs_ = 0u;
    lastExtendReason_.clear();
    lastAutoFlushMs_              = 0u;
    preOverflowPruned_            = 0u;
    prePrunedForCapture_          = 0u;
    postDropped_                  = 0u;
    extensions_                   = 0u;
}

void PhoneRollingWindow::prunePre(uint64_t nowMs) noexcept {
    while (!preRing_.empty()) {
        const uint64_t ts = preRing_.front().elapsedMs;
        if (nowMs > ts && (nowMs - ts) > kPhoneRollingPreRollMs) {
            preRing_.pop_front();
        } else {
            break;
        }
    }
}

void PhoneRollingWindow::appendPre(uint64_t elapsedMs, const std::string& line) {
    prunePre(elapsedMs);
    if (preRing_.size() >= kPhoneRollingMaxPreEvents) {
        preRing_.pop_front();
        ++preOverflowPruned_;
    }
    preRing_.push_back(PhoneWindowEvent{elapsedMs, line});
}

bool PhoneRollingWindow::pushEvent(uint64_t elapsedMs,
                                   std::string line,
                                   PhoneAutoTriggerKind autoKind,
                                   bool autoGrabEnabled,
                                   std::string* startedReasonOut,
                                   bool extendActiveSession,
                                   const char* extendReason) {
    if (startedReasonOut) startedReasonOut->clear();
    if (line.empty()) return false;

    appendPre(elapsedMs, line);

    if (capturing_) {
        if (postEvents_.size() < kPhoneRollingMaxPostEvents) {
            postEvents_.push_back(PhoneWindowEvent{elapsedMs, std::move(line)});
        } else {
            ++postDropped_;
        }
        if (extendActiveSession) {
            const uint64_t capDeadline  = triggerMs_ + kPhoneRollingMaxSessionMs;
            const uint64_t wantDeadline = std::min(elapsedMs + kPhoneRollingPostRollMs, capDeadline);
            if (wantDeadline > deadlineMs_) {
                deadlineMs_ = wantDeadline;
                const char* reasonStr = (extendReason && extendReason[0] != '\0')
                    ? extendReason
                    : ((autoKind != PhoneAutoTriggerKind::None)
                           ? phoneAutoTriggerReason(autoKind)
                           : "session");
                const bool reasonChanged = (lastExtendReason_ != reasonStr);
                const bool movedEnough =
                    (deadlineMs_ >= lastExtendReportedDeadlineMs_ + kPhoneRollingExtendMinDeltaMs) ||
                    (deadlineMs_ == capDeadline && lastExtendReportedDeadlineMs_ < capDeadline);
                if (reasonChanged || movedEnough) {
                    lastExtendReportedDeadlineMs_ = deadlineMs_;
                    lastExtendReason_             = reasonStr;
                    if (postEvents_.size() < kPhoneRollingMaxPostEvents) {
                        ++extensions_;
                        char extBuf[192];
                        std::snprintf(extBuf, sizeof(extBuf),
                                      "PHN|EXTEND|reason=%s|new_end=%llu|t=%llu",
                                      reasonStr,
                                      static_cast<unsigned long long>(deadlineMs_),
                                      static_cast<unsigned long long>(elapsedMs));
                        postEvents_.push_back(PhoneWindowEvent{elapsedMs, std::string(extBuf)});
                    } else {
                        ++postDropped_;
                    }
                }
            }
        }
        return false;
    }

    if (!autoGrabEnabled || autoKind == PhoneAutoTriggerKind::None) {
        return false;
    }
    if (!isAuthoritativeAutoStart(autoKind) &&
        hasLastAutoFlush_ && elapsedMs < lastAutoFlushMs_ + kPhoneRollingAutoCooldownMs) {
        return false;
    }

    frozenPre_.assign(preRing_.begin(), preRing_.end());
    postEvents_.clear();
    capturing_                    = true;
    isAuto_                       = true;
    triggerReason_                = phoneAutoTriggerReason(autoKind);
    triggerMs_                    = elapsedMs;
    deadlineMs_                   = elapsedMs + kPhoneRollingPostRollMs;
    lastExtendReportedDeadlineMs_ = deadlineMs_;
    lastExtendReason_.clear();
    prePrunedForCapture_          = preOverflowPruned_;
    preOverflowPruned_            = 0u;
    postDropped_                  = 0u;
    extensions_                   = 0u;
    if (startedReasonOut) *startedReasonOut = triggerReason_;
    return true;
}

bool PhoneRollingWindow::triggerManual(uint64_t nowMs, std::string reason) {
    const std::string cleanReason = reason.empty() ? std::string("hotkey") : std::move(reason);
    if (capturing_) {
        if (postEvents_.size() < kPhoneRollingMaxPostEvents) {
            char markBuf[192];
            std::snprintf(markBuf, sizeof(markBuf), "PHN|MARK|kind=manual_mark|reason=%s|t=%llu",
                          cleanReason.c_str(), static_cast<unsigned long long>(nowMs));
            postEvents_.push_back(PhoneWindowEvent{nowMs, std::string(markBuf)});
        } else {
            ++postDropped_;
        }
        return false;
    }

    prunePre(nowMs);
    frozenPre_.assign(preRing_.begin(), preRing_.end());
    postEvents_.clear();
    capturing_                    = true;
    isAuto_                       = false;
    triggerReason_                = cleanReason;
    triggerMs_                    = nowMs;
    deadlineMs_                   = nowMs + kPhoneRollingPostRollMs;
    lastExtendReportedDeadlineMs_ = deadlineMs_;
    lastExtendReason_.clear();
    prePrunedForCapture_          = preOverflowPruned_;
    preOverflowPruned_            = 0u;
    postDropped_                  = 0u;
    extensions_                   = 0u;
    return true;
}

bool PhoneRollingWindow::pollReady(uint64_t nowMs, PhoneWindowReport& out, bool forceFlush) {
    if (!capturing_) return false;
    if (!forceFlush && nowMs < deadlineMs_) return false;

    uint64_t actualEnd = triggerMs_;
    if (!postEvents_.empty()) {
        actualEnd = postEvents_.back().elapsedMs;
    } else if (!frozenPre_.empty()) {
        actualEnd = std::max(actualEnd, frozenPre_.back().elapsedMs);
    }

    out                  = PhoneWindowReport{};
    out.isAuto           = isAuto_;
    out.forcedEarly      = forceFlush && (nowMs < deadlineMs_);
    out.triggerReason    = triggerReason_;
    out.triggerMs        = triggerMs_;
    out.endMs            = nowMs;
    out.actualEndMs      = actualEnd;
    out.preLinesPruned   = prePrunedForCapture_;
    out.postLinesDropped = postDropped_;
    out.extensions       = extensions_;
    out.preEvents        = std::move(frozenPre_);
    out.postEvents       = std::move(postEvents_);

    if (isAuto_) {
        hasLastAutoFlush_ = true;
        lastAutoFlushMs_  = nowMs;
    }

    capturing_                    = false;
    isAuto_                       = false;
    triggerReason_.clear();
    triggerMs_                    = 0u;
    deadlineMs_                   = 0u;
    lastExtendReportedDeadlineMs_ = 0u;
    lastExtendReason_.clear();
    prePrunedForCapture_          = 0u;
    postDropped_                  = 0u;
    extensions_                   = 0u;
    frozenPre_.clear();
    postEvents_.clear();
    prunePre(nowMs);
    return true;
}

uint32_t PhoneRollingWindow::remainingSec(uint64_t nowMs) const noexcept {
    if (!capturing_ || nowMs >= deadlineMs_) return 0u;
    const uint64_t remMs = deadlineMs_ - nowMs;
    return static_cast<uint32_t>((remMs + 999u) / 1000u);
}

std::string formatPhoneWindowReport(const PhoneWindowReport& rep,
                                    const char* shaHex,
                                    uint32_t sitesOk,
                                    uint32_t sitesTotal,
                                    uint64_t ringDropped,
                                    const PhoneWindowDiagCounters& diag) {
    std::string out;
    out.reserve((rep.preEvents.size() + rep.postEvents.size() + 4u) * 96u);

    char hdr[384];
    std::snprintf(
        hdr, sizeof(hdr),
        "PHN|META|v=3|sha256=%s|sites=%u/%u|hooks=vise|mode=window|kind=%s|trigger=%s|t_trigger=%llu|t_end=%llu|actual_end_t=%llu|pre_ms=%llu|post_ms=%llu|ext=%u|early=%u\n",
        (shaHex && shaHex[0] != '\0') ? shaHex : "unknown",
        sitesOk,
        sitesTotal,
        rep.isAuto ? "auto" : "manual",
        rep.triggerReason.c_str(),
        static_cast<unsigned long long>(rep.triggerMs),
        static_cast<unsigned long long>(rep.endMs),
        static_cast<unsigned long long>(rep.actualEndMs),
        static_cast<unsigned long long>(kPhoneRollingPreRollMs),
        static_cast<unsigned long long>(kPhoneRollingPostRollMs),
        rep.extensions,
        rep.forcedEarly ? 1u : 0u);
    out.append(hdr);

    for (const auto& ev : rep.preEvents) {
        out.append(ev.line);
        out.push_back('\n');
    }

    char trig[224];
    std::snprintf(trig, sizeof(trig), "PHN|TRIGGER|kind=%s|reason=%s|t=%llu\n",
                  rep.isAuto ? "auto" : "manual",
                  rep.triggerReason.c_str(),
                  static_cast<unsigned long long>(rep.triggerMs));
    out.append(trig);

    for (const auto& ev : rep.postEvents) {
        out.append(ev.line);
        out.push_back('\n');
    }

    char foot[320];
    std::snprintf(
        foot, sizeof(foot),
        "PHN|FOOT|preLines=%llu|postLines=%llu|prePruned=%llu|postDropped=%llu|ringDropped=%llu|h01Hits=%llu|h06Hits=%llu|h13Hits=%llu|dndBlocked=%llu\n",
        static_cast<unsigned long long>(rep.preEvents.size()),
        static_cast<unsigned long long>(rep.postEvents.size()),
        static_cast<unsigned long long>(rep.preLinesPruned),
        static_cast<unsigned long long>(rep.postLinesDropped),
        static_cast<unsigned long long>(ringDropped),
        static_cast<unsigned long long>(diag.h01Hits),
        static_cast<unsigned long long>(diag.h06Hits),
        static_cast<unsigned long long>(diag.h13Hits),
        static_cast<unsigned long long>(diag.dndBlocked));
    out.append(foot);

    return out;
}

std::string formatPhoneTailSnapshot(const std::deque<std::string>& lines,
                                    const char* shaHex,
                                    uint32_t sitesOk,
                                    uint32_t sitesTotal,
                                    uint64_t elapsedMs,
                                    uint64_t ringDropped,
                                    const PhoneWindowDiagCounters& diag) {
    std::string out;
    out.reserve((lines.size() + 3u) * 96u);

    char hdr[320];
    std::snprintf(
        hdr, sizeof(hdr),
        "PHN|META|v=3|sha256=%s|sites=%u/%u|hooks=vise|mode=tail|t=%llu|maxLines=%llu\n",
        (shaHex && shaHex[0] != '\0') ? shaHex : "unknown",
        sitesOk,
        sitesTotal,
        static_cast<unsigned long long>(elapsedMs),
        static_cast<unsigned long long>(kPhoneTailMaxLines));
    out.append(hdr);

    for (const auto& line : lines) {
        out.append(line);
        out.push_back('\n');
    }

    char foot[288];
    std::snprintf(
        foot, sizeof(foot),
        "PHN|TAIL_FOOT|lines=%llu|ringDropped=%llu|h01Hits=%llu|h06Hits=%llu|h13Hits=%llu|dndBlocked=%llu\n",
        static_cast<unsigned long long>(lines.size()),
        static_cast<unsigned long long>(ringDropped),
        static_cast<unsigned long long>(diag.h01Hits),
        static_cast<unsigned long long>(diag.h06Hits),
        static_cast<unsigned long long>(diag.h13Hits),
        static_cast<unsigned long long>(diag.dndBlocked));
    out.append(foot);

    return out;
}

PhoneTraceReloadAction planPhoneTraceReload(bool active,
                                            bool traceHooksArmed,
                                            bool dndHookArmed,
                                            bool windowEnabled,
                                            bool nextDevMode,
                                            bool nextPhoneTraceEnabled,
                                            bool nextPhoneDnd) noexcept {
    const bool wantTraceHooks = nextDevMode && nextPhoneTraceEnabled;
    const bool wantDndHook    = nextDevMode && nextPhoneDnd;

    if (!active) {
        if (wantTraceHooks || wantDndHook) {
            return PhoneTraceReloadAction::RestartRequired;
        }
        return PhoneTraceReloadAction::StayDormant;
    }

    // Active session: DevMode OFF or disabling phoneTraceEnabled (with no DnD hook wanted) tears
    // down PhoneTrace completely (zero hooks, zero writer thread, zero passive logging); never
    // re-arms hooks on reload (restart required once dormant).
    if (!nextDevMode || (!wantTraceHooks && !wantDndHook)) {
        return PhoneTraceReloadAction::ShutdownToDormant;
    }
    if (wantTraceHooks && !traceHooksArmed) {
        return PhoneTraceReloadAction::RestartRequired;
    }
    if (wantDndHook && !dndHookArmed) {
        return PhoneTraceReloadAction::RestartRequired;
    }
    if (traceHooksArmed && nextPhoneTraceEnabled && !windowEnabled) {
        return PhoneTraceReloadAction::ResumeWindowOnActive;
    }
    if (windowEnabled && !nextPhoneTraceEnabled) {
        return PhoneTraceReloadAction::PauseWindowKeepHooks;
    }
    return PhoneTraceReloadAction::NoChange;
}

}  // namespace pt
