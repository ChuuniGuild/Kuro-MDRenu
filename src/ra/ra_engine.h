// ra_engine.h -- Upstream Kerosene v0.14.0 No Restricted Areas ported cleanly to VISE.
// Ported from ACDevkit/Kerosene src/restricted.cpp (MIT License, PR #290 by artinMirzay).
// Zero ViceHook.dll dependency; dormant until enabled; respects Kuro Story Lock; safe teardown with DLL pin fallback.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../../sdk/vise/vise.hpp"

namespace kuro::ra {

struct RaHandle16 {
    uint64_t lo = 0u;
    uint64_t hi = 0u;

    bool valid() const noexcept { return lo != 0u || hi != 0u; }
    bool operator==(const RaHandle16&) const = default;
};

struct RaVec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct RaConfig {
    bool enabled              = false;  // Master switch (default OFF; zero hooks until enabled)
    bool useWeapons           = true;   // Lift area/gun/input/stored weapon restrictions
    bool attackAnyone         = true;   // Lift friendly/protected-target/hit/damage/reserve locks + mute hurt guarded peds
    bool spareStoryCharacters = true;   // Keep the other protagonist and player group protected
    bool stealCars            = true;   // Lift vehicle theft area bits 0x12 and 0x13

    bool operator==(const RaConfig&) const = default;
};

// Pure policy snapshot evaluated from RaConfig + hook install state + Story Lock.
struct RaEffectiveFlags {
    bool gunLive   = false;
    bool hurtLive  = false;
    bool carLive   = false;
    bool spareLive = true;

    bool operator==(const RaEffectiveFlags&) const = default;
};

[[nodiscard]] constexpr RaEffectiveFlags computeEffectiveFlags(const RaConfig& cfg,
                                                               bool hooksInstalled,
                                                               bool storyBlocked) noexcept {
    const bool live = cfg.enabled && hooksInstalled && !storyBlocked;
    return {
        live && cfg.useWeapons,
        live && cfg.attackAnyone,
        live && cfg.stealCars,
        cfg.spareStoryCharacters,
    };
}

// Pure JOAAT (lower-case ASCII Jenkins one-at-a-time) helper matching Kerosene's util::joaat.
[[nodiscard]] uint32_t joaatLower(const char* text) noexcept;

// Pure weapon-block-reason decision helpers (unit-tested offline).
[[nodiscard]] constexpr bool isLiftedOuterBlockReason(uint32_t why) noexcept {
    return why == 0x04u || why == 0x09u || why == 0x0Au || why == 0x14u ||
           why == 0x26u || why == 0x27u || why == 0x28u || why == 0x2Eu;
}
[[nodiscard]] constexpr bool isLiftedInnerBlockReason(uint32_t why) noexcept {
    return isLiftedOuterBlockReason(why) || why == 0x15u;
}
[[nodiscard]] constexpr bool isCarTheftAreaBit(uint32_t bit) noexcept {
    return bit == 0x12u || bit == 0x13u;
}

// Read-only player restriction flags snapshot (zero hooks; safe to query for Combat Trace Finder).
struct RaPlayerRestrictionSnapshot {
    bool     valid            = false;
    uint32_t playerEntityId   = 0u;
    uint8_t  piFiringByte     = 0u;      // [CPlayerInfo + 0x100A] (bit 6 = DISABLE_PLAYER_FIRING)
    uint8_t  defensiveByte    = 0u;      // [[CPlayerInfo + 0x10A8] + 0xCB3] (bits 0x20 | 0x80)
    uint8_t  tgtAreaLocks[4]  = {};      // [[CPlayerInfo + 0x10B0] + 0x15F0..+0x15F3]
    uint8_t  safezoneGate     = 1u;      // [GetSafezone(id) + 0xD7]
    uint8_t  safezoneBan      = 0u;      // [[GetSafezone(id) + 0xB0] + 0x7E]
};

struct RaStatus {
    bool        enabled          = false;
    bool        installed        = false;
    bool        unavailable      = false;
    bool        active           = false;
    bool        blockedByStory   = false;
    int         inPlace          = 0;
    int         total            = 0;
    int64_t     lifts            = 0;
    uint64_t    blockKeptMask    = 0u;
    uint64_t    blockLiftedMask  = 0u;
    std::string why;
    std::string summary;
};

// Narrow mockable native bridge for No Restricted Areas (zero ViceHook.dll dependency).
class IRestrictedNatives {
public:
    virtual ~IRestrictedNatives() = default;

    virtual void ensureProbed() noexcept = 0;
    virtual bool getPlayerPed(RaHandle16& pedOut) = 0;
    virtual bool getPlayerIndex(int32_t& idxOut) = 0;
    virtual bool doesEntityExist(const RaHandle16& ent) = 0;
    virtual bool getEntityCoords(const RaHandle16& ent, RaVec3& posOut) = 0;
    virtual bool isEntityAPed(const RaHandle16& ent) = 0;
    virtual bool isPedAPlayer(const RaHandle16& ped) = 0;
    virtual bool isPedDeadOrDying(const RaHandle16& ped) = 0;
    virtual bool getEntityHealth(const RaHandle16& ent, int32_t& hpOut) = 0;
    virtual bool getEntityMaxHealth(const RaHandle16& ent, int32_t& maxHpOut) = 0;
    virtual bool getFreeAimingEntity(int32_t playerIdx, RaHandle16& entOut) = 0;
    virtual bool getPlayerTargetEntity(int32_t playerIdx, RaHandle16& entOut) = 0;
    virtual bool getMeleeTargetForPed(const RaHandle16& ped, RaHandle16& targetOut) = 0;
    virtual void getNearbyPeds(const RaHandle16& self, float radius, int maxCount, std::vector<RaHandle16>& out) = 0;
    virtual bool stopPedSpeaking(const RaHandle16& ped, bool shaking) = 0;
    virtual bool stopCurrentPlayingSpeech(const RaHandle16& ped) = 0;
    virtual bool isAnySpeechPlaying(const RaHandle16& ped) = 0;
    virtual uint32_t getPlayingSpeechContext(const RaHandle16& ped) = 0;
};

std::unique_ptr<IRestrictedNatives> makeViseRestrictedNatives(const vise_host_api_v1* rawHost);

using RaLogFn = std::function<void(const char*)>;

struct RaReloadUnmuteHandoff {
    std::vector<RaHandle16> mutedPeds;

    bool empty() const noexcept { return mutedPeds.empty(); }
};

// Per-PID temp-file handoff so muted guarded NPCs are unmuted on the reloaded instance's
// first live script tick without ever calling VISE natives inside VISE_PLUGIN_SHUTDOWN.
bool publishRaReloadUnmuteHandoff(const RaReloadUnmuteHandoff& handoff,
                                  const std::wstring& scopeName = {}) noexcept;
bool takePendingRaReloadUnmuteHandoff(RaReloadUnmuteHandoff& out,
                                      const std::wstring& scopeName = {}) noexcept;

struct RaTeardownResult {
    bool drained  = true;
    bool restored = true;
};

// Internal hook-backend seam (defaults to the live Windows x64 detour backend; mockable in unit tests).
class IRaHookBackend {
public:
    virtual ~IRaHookBackend() = default;

    virtual bool             installOrRearm(int& inPlaceOut, int& totalOut, std::string& whyOut) = 0;
    virtual RaTeardownResult teardown(bool processExit) = 0;
    virtual void             pinModule() noexcept = 0;
    virtual int              installedCount() const noexcept = 0;
};

class RestrictedAreasEngine {
public:
    RestrictedAreasEngine() = default;
    ~RestrictedAreasEngine() = default;

    void setLogger(RaLogFn logger);
    void setNatives(IRestrictedNatives* natives) noexcept;
    void setTargetImageBase(uintptr_t imageBase,
                            uint32_t validatedMappedSize = 0u,
                            bool allowExpandedMappedImage = false) noexcept;
    void setHookBackendForTest(IRaHookBackend* backend) noexcept { backend_ = backend; }
    void setHandoffScope(std::wstring scopeName) { handoffScope_ = std::move(scopeName); }

    // Test/maintenance helper: record a muted guarded ped handle so OFF/Story-Lock/hot-reload unmute tracks it.
    void recordMutedPedForTest(uintptr_t ped, uint32_t id, const RaHandle16& handle) noexcept;
    [[nodiscard]] std::size_t trackedMutedPedCountForTest() const noexcept;

    // Applies configuration changes. Does NOT install hooks until tick() runs with enabled && !storyBlocked.
    // Turning enabled OFF unmutes living guarded peds (on script thread) AND cleanly uninstalls all hooks back
    // to zero-hook dormancy (pinning the module fail-closed if drain/restore cannot complete).
    // Turning attackAnyone OFF unmutes living guarded peds while keeping other enabled hooks active.
    void setConfig(const RaConfig& cfg, bool storyBlocked, bool allowNativeCalls = true);

    // Called on each script tick when live.
    // Always drains any pending hot-reload unmute handoff once on the first live tick (even if booted OFF).
    // Remains dormant (zero hooks, zero per-frame work) whenever cfg.enabled == false.
    void tick(uint64_t nowMs, bool storyBlocked);

    // Safe teardown for VISE plugin shutdown / unload (never invokes VISE natives).
    // Publishes any currently muted guarded NPCs to the per-PID reload handoff when !processExit,
    // then uninstalls all patches (pinning the DLL if drain or restore cannot complete).
    void shutdown(bool processExit);

    [[nodiscard]] RaConfig config() const noexcept { return cfg_; }
    [[nodiscard]] RaStatus status() const;

    // Read-only snapshot of player restriction flags for Combat Trace Finder (zero hooks required).
    // Pass targetImageBase from mm::TargetImageMatch::imageBase so compatibility-layer hosts resolve the pinned Americas 1.0.2.1 target image.
    [[nodiscard]] static RaPlayerRestrictionSnapshot readPlayerRestrictionSnapshot(uintptr_t targetImageBase = 0u) noexcept;

private:
    IRaHookBackend& activeBackend() noexcept;
    const IRaHookBackend& activeBackend() const noexcept;
    void teardownActiveHooks(bool processExit) noexcept;
    void drainPendingUnmutesOnScriptThread() noexcept;

    RaConfig            cfg_{};
    IRestrictedNatives* natives_            = nullptr;
    IRaHookBackend*     backend_            = nullptr;
    std::wstring        handoffScope_{};
    bool                lastStoryBlock_     = false;
    bool                hooksInstalled_     = false;
    bool                unavailable_        = false;
    bool                teardownPinned_     = false;
    bool                handoffChecked_     = false;
    bool                pendingLocalUnmute_ = false;
    int                 inPlace_            = 0;
    int                 total_              = 47;
    std::string         why_{};
};

}  // namespace kuro::ra
