#include "overlay_policy.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>

namespace kuro {
namespace {

// Classic 4x4 Bayer ordered dithering threshold matrix (0..15).
constexpr uint8_t kBayer4x4[4][4] = {
    { 0u,  8u,  2u, 10u},
    {12u,  4u, 14u,  6u},
    { 3u, 11u,  1u,  9u},
    {15u,  7u, 13u,  5u},
};

uint8_t quantizeChannelBayer(float value01, float threshold01) noexcept {
    // 6-level Web-safe / Win98 256-color channel quantization (0, 51, 102, 153, 204, 255)
    // yields unmistakable crisp retro pixel-art dithering without muddy gradients.
    constexpr int kLevels = 5;
    const float clamped = std::clamp(value01, 0.0f, 1.0f) * static_cast<float>(kLevels);
    int base = static_cast<int>(std::floor(clamped));
    const float frac = clamped - static_cast<float>(base);
    if (frac > threshold01) {
        ++base;
    }
    base = std::clamp(base, 0, kLevels);
    return static_cast<uint8_t>((base * 255) / kLevels);
}

constexpr const char* kEmoteCaptions[kKuroEmoteCount] = {
    "keyboard gremlin",
    "rage-typing @ 3am",
    "cheering 4 u <3",
    "win98 pop-up queen",
    "flip phone check",
    "smug approval",
    "say that again?!",
    "kernel panic!!",
    "i want it all~",
};

} // namespace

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

OverlayPoint computeToastPosition(const OverlayRect& gameRc,
                                  const OverlayRect& monitorBounds,
                                  int toastWidth,
                                  int toastHeight,
                                  int bottomMargin) noexcept {
    const int gameWidth = std::max(0, gameRc.right - gameRc.left);
    int x = gameRc.left + (gameWidth - toastWidth) / 2;
    int y = gameRc.bottom - bottomMargin - toastHeight;

    const int maxX = std::max(monitorBounds.left, monitorBounds.right - toastWidth);
    const int maxY = std::max(monitorBounds.top, monitorBounds.bottom - toastHeight);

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

bool shouldRedrawBackbuffer(const BackbufferSyncState& state, uint64_t currentGeneration) noexcept {
    return !state.valid || state.generation != currentGeneration;
}

void markBackbufferRendered(BackbufferSyncState& state, uint64_t currentGeneration) noexcept {
    state.valid      = true;
    state.generation = currentGeneration;
}

void invalidateBackbuffer(BackbufferSyncState& state) noexcept {
    state.valid      = false;
    state.generation = 0u;
}

std::string shortRegRefusalToast(const std::string& summary, bool isGamePns) {
    auto has = [&](const char* needle) -> bool {
        return summary.find(needle) != std::string::npos;
    };
    // Preserve critical do-not-save / reload-backup-save warnings above all normal refusal labels.
    if (has("persistence unverified")) return "Do NOT save - reload backup";
    if (has("do NOT save") || has("latched OFF") || has("faulted")) return "VM fault - do NOT save";
    if (has("timed out")) return "Poll timeout - reload save";
    if (has("WARNING:") || has("already mutated") || has("reload backup save")) {
        return "Partial change - reload save";
    }
    if (has("possible stale personal slot 0")) return "Stale slot? Use clean save";
    if (has("DevMode")) return "DevMode required";
    if (has("Forced interrupted")) return "Unverified - do NOT save";
    if (has("Story Lock")) return "Story Lock active";
    if (has("already in progress")) return "Register busy - wait";
    if (has("already has a personal car") || has("Park your current personal car")) {
        return "Park personal car first";
    }
    if (has("already touched by")) return "Reload save before retry";
    if (has("save is currently in progress") || has("_IS_SAVE_IN_PROGRESS")) {
        return "Wait for save to finish";
    }
    if (has("malformed entity item binding")) return "Bad vehicle bind state";
    if (has("already bound to another")) return "Car already bound";
    if (has("script VM") || has("TLS") || has("manager") || has("func_3B079C") || has("thread identity")) {
        return "Game script unavailable";
    }
    if (has("story/exclusive")) return "Protected story vehicle";
    if (has("locked high-end tracker") || has("locked/story tracker")) return "High-end locked tracker";
    if (has("already stored in a garage")) return "Car already in garage";
    if (has("at cap") || has("/15")) return "Garage cap full (15/15)";
    if (has("parked transport flag 60") || has("0x2819DF1C=1") || has("0xEFBEAB71=1")) {
        return "Drive car out first";
    }
    if (has("Sit inside a road car") || has("civilian road") || has("not driveable") || has("IS_BIG_VEHICLE")) {
        return "Need driveable road car";
    }
    if (has("player_jason") || has("Jason only")) return "Switch to Jason first";
    if (has("tracker")) return "Tracker removal failed";
    return isGamePns ? "Game PnS register failed" : "Car register refused";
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

uint32_t computeBannerEmoteIndex(uint64_t openElapsedMs, uint32_t pageOrdinal) noexcept {
    const uint64_t step = openElapsedMs / kKuroEmoteRotateIntervalMs;
    return static_cast<uint32_t>((step + static_cast<uint64_t>(pageOrdinal)) % kKuroEmoteCount);
}

const char* lookupKuroEmoteCaption(uint32_t emoteIndex) noexcept {
    return kEmoteCaptions[emoteIndex % kKuroEmoteCount];
}

uint32_t computePostTripcodeHash(const std::string& key) noexcept {
    uint32_t h = 2166136261u;
    for (unsigned char c : key) {
        h ^= static_cast<uint32_t>(c);
        h *= 16777619u;
    }
    return h;
}

std::string formatPostTripcode(const std::string& key) {
    static constexpr char kDigits[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    uint32_t v = computePostTripcodeHash(key);
    std::string out(6u, '0');
    for (int i = 5; i >= 0; --i) {
        out[static_cast<std::size_t>(i)] = kDigits[v % 36u];
        v /= 36u;
    }
    return "!" + out;
}

std::string formatPostTimestamp(const std::string& key, int pageOrdinal, int rowIndex) {
    const std::string seed = key + ":" + std::to_string(pageOrdinal) + ":" + std::to_string(rowIndex);
    const uint32_t h = computePostTripcodeHash(seed);
    const uint32_t totalMins = (2u * 60u + (h % 1440u)) % 1440u;
    const uint32_t hh = totalMins / 60u;
    const uint32_t mm = totalMins % 60u;
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "12/12 %02u:%02u", hh, mm);
    return buf;
}

std::string lookupKuroRowBlurb(Page page, const std::string& label, const std::string& fallback) {
    if (page == Page::Home) {
        if (label == "Criminal Profile") return "your rap sheet, edited. don't @ me.";
        if (label == "Focus")            return "keep the bar full. pretend it's skill.";
        if (label == "PlayerControl")    return "ragdoll goes brrr. hold mouse3.";
        if (label == "No Forced Cam")    return "the camera is drunk. i fix it.";
        if (label == "Restricted Areas") return "draw weapons anywhere. zero hooks while off.";
        if (label == "Saved Vehicles")   return "pocket garage. zero game-save drama.";
        if (label == "Tools & Unlocks")  return "things the game charges you for. now free.";
        if (label == "Cyberpunk (WIP)")  return "dev sandbox. touch nothing (jk).";
        if (label == "Story Lock")       return "don't break the story. i will anyway.";
        if (label == "Reload Config")    return "edit the ini. i'll read it. probably.";
    } else if (page == Page::Criminal) {
        if (label.find("Profile") != std::string::npos && label.find("Lock") == std::string::npos) {
            return "nice guy mode, or the other one.";
        }
        if (label.find("Score") != std::string::npos) {
            return "-100 (psycho) to +10 (professional).";
        }
        if (label.find("Lock") != std::string::npos) {
            return "lock it so the game can't take it back.";
        }
    } else if (page == Page::Focus) {
        if (label == "Unlimited Focus") return "infinite focus. i do my best work distracted.";
        if (label == "Refill Focus")    return "empty meter? hold my flip phone.";
        if (label == "Current Focus")   return "live focus meter reading.";
    } else if (page == Page::PlayerControl) {
        if (label == "Enable PlayerControl") return "one switch. all the chaos.";
        if (label == "Status")               return "phase: idle. like me at 3am.";
        if (label == "Vehicle Control")      return "steering is a suggestion.";
        if (label == "Activate Mode")        return "hold it or toggle it. pick a lane.";
        if (label == "Release Mode")         return "hand it back gently. or don't.";
        if (label.find("Controls") != std::string::npos) return "keys, not touchscreens. as intended.";
    } else if (page == Page::CameraFix) {
        if (label == "Enable No Forced Cam")   return "default off. zero forced cutaways.";
        if (label == "Status")                 return "waiting for a cinematic. story of my life.";
        if (label == "Suppress Vehicle Cam")   return "skip the slow-mo ad. it is an ad.";
        if (label == "Suppress Combat Killcam") return "no, i don't want the replay.";
        if (label == "Exit Active Cinematics") return "nope out of a forced cam cleanly.";
        if (label == "Diagnostics")            return "log the camera noise for the nerds.";
        if (label == "Dump Camera State")      return "snapshot every cam flag + fov right now.";
        if (label == "Camera Auto-Grab")       return "rolling -10s..+10s black box armed.";
        if (label == "Record Camera Trace")    return "freeze -10s pre-roll + collect +10s.";
        if (label == "Detour & Guard")         return "atomic near-relay. clean teardown.";
    } else if (page == Page::RestrictedAreas) {
        if (label == "No Restricted Areas")    return "default off. 47 upstream kerosene checks, story-locked.";
        if (label == "Use Weapons")            return "draw, aim, and fire inside interiors & safezones.";
        if (label == "Attack Anyone")          return "lift combat blocks near friendly npcs.";
        if (label == "Spare Story Characters") return "keep jason, lucia, and story cast safe.";
        if (label == "Steal Cars")             return "lift vehicle-theft area locks.";
        if (label == "Status")                 return "hook status and total lifted checks this session.";
    } else if (page == Page::SavedVehicles) {
        if (label == "Save Current Vehicle") return "snapshot this ride 1:1 into kuro's own ini.";
        if (label == "Add More Slots")       return "expand garage by 10 more slots (up to 200).";
        if (label == "Garage File Error")    return "file broken. i didn't overwrite it.";
        if (label == "No Saved Vehicles")    return "empty garage. go steal something cute.";
        if (label == "< Previous Page")      return "flip back a page.";
        if (label == "Next Page >")          return "more rides on the next page.";
        return "saved ride. enter to spawn, apply, rename, or delete.";
    } else if (page == Page::SavedVehicleDetail) {
        if (label == "Spawn Vehicle")          return "drops it ahead of you. no forced teleport.";
        if (label == "Put On This Vehicle")    return "apply saved kit, paint & mods to your current car.";
        if (label == "Overwrite With Current") return "replace this slot with your current ride.";
        if (label == "Rename")                 return "pick a fresh name without leaking keys.";
        if (label == "Delete")                 return "scrap this entry (confirms first).";
        if (label == "Back to Saved Vehicles") return "back to the garage list.";
        return "saved kit, preset, slots, paint, loose parts, dirt & plate.";
    } else if (page == Page::SavedVehicleNamePrompt) {
        if (label == "Vehicle Name")           return "live draft name (max 64 chars, unique).";
        if (label == "Confirm Save")           return "write the already-captured car to vehicles_saved.ini.";
        if (label == "Confirm Rename")         return "apply the new name atomically.";
        if (label == "Preset Label")           return "left/right picks a preset; enter applies it.";
        if (label == "Add Character")          return "left/right picks a char; enter appends it.";
        if (label == "Backspace")              return "erase the last character.";
        if (label == "Clear Name")             return "wipe the draft and start fresh.";
        if (label == "Cancel")                 return "back out without saving changes.";
    } else if (page == Page::SavedVehicleDeleteConfirm) {
        if (label == "Confirm Delete") return "gone from kuro's ini. game saves untouched.";
        if (label == "Cancel")         return "changed your mind? smart.";
    } else if (page == Page::ToolsUnlocks) {
        if (label == "Bypass Vehicle Hotwire")     return "steal cars without the minigame. skill issue.";
        if (label == "Unlock Bank Account")        return "buckme checking unlocked. zero effort.";
        if (label == "Unlock Workshops")           return "all configured shops open on demand.";
        if (label == "Register Current Car")       return "claim your current street car as personal (park current car first).";
        if (label == "Record Unlock Polls")        return "15s read-only observer on unlock polls.";
        if (label == "Dump Unlock Snapshot")       return "read-only unlock + inventory tree dump.";
        if (label == "Dump Vehicle Info")           return "read-only car flags + storage dump.";
        if (label == "Register High-End Car") return "strip locked trackers and register natively. park first (empty slot 0).";
        if (label == "Pay 'n' Spray Observer")     return "surgical 5-hook tree-add tracer, zero lag.";
        if (label == "Grab Phone Trace")           return "freeze -10s pre-roll + collect +10s phone trace.";
        if (label == "Phone Auto-Grab")            return "auto-snaps -10s..+10s when a call rings or forces pickup.";
        if (label == "Grab Combat Trace V2")       return "10 forced-melee hooks (c01..c10), -10s..+15s manual grab.";
        if (label == "Combat Auto-Grab")           return "auto-snaps -5s..+5s tagged gun/melee/unarmed + ped/veh.";
        if (label == "Unlock Engine")              return "18/18 anchors verified. i counted.";
        if (label == "Reload Config")              return "same ini, again. love that for us.";
    } else if (page == Page::CyberpunkWip) {
        if (label == "Warning")           return "congrats!! 1,000,000th tester! backup saves only.";
        if (label == "QuickHack (WIP)")   return "foundation staged offline. zero hooks.";
        if (label == "Sandevistan (WIP)") return "time-dilation foundation staged offline.";
    }
    return fallback;
}

std::string formatHitCounterDigits(uint32_t count) {
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "%06u", count % 1000000u);
    return buf;
}

RgbColor sampleBayerDitheredGradient(int x, int y, RgbColor c0, RgbColor c1, float t, int pixelScale) noexcept {
    const float u = std::clamp(t, 0.0f, 1.0f);
    const int scale = std::max(1, pixelScale);
    const int bx = ((x / scale) % 4 + 4) % 4;
    const int by = ((y / scale) % 4 + 4) % 4;
    const float threshold = (static_cast<float>(kBayer4x4[by][bx]) + 0.5f) / 16.0f;

    const float r = (static_cast<float>(c0.r) + (static_cast<float>(c1.r) - static_cast<float>(c0.r)) * u) / 255.0f;
    const float g = (static_cast<float>(c0.g) + (static_cast<float>(c1.g) - static_cast<float>(c0.g)) * u) / 255.0f;
    const float b = (static_cast<float>(c0.b) + (static_cast<float>(c1.b) - static_cast<float>(c0.b)) * u) / 255.0f;

    return {
        quantizeChannelBayer(r, threshold),
        quantizeChannelBayer(g, threshold),
        quantizeChannelBayer(b, threshold),
    };
}

} // namespace kuro
