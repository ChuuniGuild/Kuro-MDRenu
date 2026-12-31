// ct_trace.h -- Combat Trace Finder V2 public API.
//
// Design:
// - Focused 10-hook exact-arity forced-melee chain (C01..C10: melee_decide,
//   melee_action_start, melee_bitset_set, melee_task_reassert, combat_gate,
//   gun_melee_divert, weapon_melee_attempt, melee_event1_decide, vt2_task_ctor,
//   strike_queue_start). Zero W03 noise.
// - Host-managed patching via VISE ABI 1.6+ register_hook/unregister_hook ("hooks"
//   capability); fails closed on older hosts (zero custom live-thread memcpy fallback).
// - Strictly DevMode-only + explicit INI opt-in ([General] combatTraceEnabled = true):
//   DevMode = false or combatTraceEnabled = false stays 100% dormant (zero hooks,
//   zero threads, zero polling, zero file I/O).
// - Auto-grab ([General] combatAutoGrab = true by default when armed) watches local-player
//   forced-melee triggers (C06 res=1, C02 ok=1, C04 a98 0x00->0x80, C10 strike_queue) and
//   automatically writes compact -5s..+5s traces labeled with weapon class (gun/melee/unarmed)
//   and target type (ped/veh/obj/unk) into KuroCombatAuto_*_<wpn>_<tgt>.txt.
// - Manual O grab (default combatTraceKey = O) remains available for -10s..+15s KuroCombatTrace_*.txt captures.
#pragma once

#include <cstdint>
#include <string>

#include <vise.hpp>

#include "../target_image.h"  // mm::TargetImageMatch
#include "ct_ring.h"
#include "ct_rolling.h"

namespace ct {

struct IHookBackend {
    virtual ~IHookBackend() = default;
    [[nodiscard]] virtual bool hasHooks() const noexcept = 0;
    virtual vise_status_t registerHook(const vise_hook_desc_v1& desc,
                                       vise_handle_t* outHandle) noexcept = 0;
    virtual vise_status_t unregisterHook(vise_handle_t handle) noexcept = 0;
};

class ViseHookBackend final : public IHookBackend {
public:
    explicit constexpr ViseHookBackend(vise::Host host = {}) noexcept : host_(host) {}

    [[nodiscard]] bool hasHooks() const noexcept override {
        return static_cast<bool>(host_) && host_.has_hooks();
    }

    vise_status_t registerHook(const vise_hook_desc_v1& desc,
                               vise_handle_t* outHandle) noexcept override {
        if (!host_) return VISE_ERR_NOT_SUPPORTED;
        return host_.register_hook(&desc, outHandle);
    }

    vise_status_t unregisterHook(vise_handle_t handle) noexcept override {
        if (!host_) return VISE_ERR_NOT_SUPPORTED;
        return host_.unregister_hook(handle);
    }

private:
    vise::Host host_{};
};

struct CombatTraceOptions {
    bool         enabled  = false;  // Explicit opt-in: arm 10-hook Combat V2 trace set
    bool         autoGrab = true;   // Auto-grab -5s..+5s on local-player melee triggers
    std::wstring outDir;            // Empty -> moduleDir (next to KuroMDRenu.ini)
};

struct TraceBootstrapResult {
    bool        attempted          = false;  // false = opt-in disabled (stayed 100% dormant)
    bool        ok                 = false;
    bool        hooksArmed         = false;
    bool        rollbackIncomplete = false;  // true if rollback left hooks/callbacks alive -> caller must pin DLL
    uint32_t    sitesOk            = 0u;
    uint32_t    sitesTotal         = 0u;
    std::string error;
};

struct CombatTraceStatus {
    bool        active          = false;
    bool        hooksArmed      = false;
    bool        autoGrab        = false;
    bool        writerFaulted   = false;
    bool        teardownFaulted = false;
    bool        capturing       = false;
    bool        capturingAuto   = false;
    uint32_t    remainingSec    = 0u;
    uint32_t    sitesOk         = 0u;
    uint32_t    sitesTotal      = 0u;
    uint32_t    totalSaved      = 0u;
    uint32_t    autoSaved       = 0u;
    std::string lastSavedFile;
    std::string lastError;
};

struct ShutdownReport {
    bool        attempted          = false;
    bool        allUnregistered    = true;
    bool        drained            = true;
    bool        writerJoined       = true;
    bool        writerFaulted      = false;
    uint32_t    unregisterFailures = 0u;
    uint32_t    remainingInFlight  = 0u;
    std::string error;
};

struct CombatScriptSnapshot {
    uint64_t pedLo            = 0u;
    uint32_t pedIdx           = 0u;
    uint32_t weaponHash       = 0u;
    uint32_t weaponGroup      = 0u;     // WEAPON::GET_WEAPONTYPE_GROUP
    int32_t  interiorId       = 0;
    uint8_t  actionCatByte    = 0u;
    bool     isGun            = false;  // WEAPON::IS_WEAPON_A_GUN
    bool     isMeleeWeapon    = false;  // WEAPON::IS_WEAPON_MELEE_WEAPON
    bool     freeAiming       = false;
    bool     meleeCombat      = false;
    bool     meleeTargetValid = false;  // PED::GET_MELEE_TARGET_FOR_PED (ped-only; 0 on vehicles)
    bool     wselDis0         = false;
    bool     wselDis1         = false;
    bool     wselQueried      = false;
    bool     storyBlocked     = false;
    // Kerosene 0.14 No Restricted Areas read-only restriction telemetry (zero extra hooks):
    bool     restrictionValid = false;
    uint8_t  piFiringByte     = 0u;     // [CPlayerInfo+0x100A] (bit 6 = DISABLE_PLAYER_FIRING)
    uint8_t  defensiveByte    = 0u;     // [[CPlayerInfo+0x10A8]+0xCB3] (bits 0x20|0x80)
    uint8_t  tgtAreaLockMask  = 0u;     // 4-bit mask of [[CPlayerInfo+0x10B0]+0x15F0..+0x15F3]
    bool     safezoneBan      = false;  // [[GetSafezone+0xB0]+0x7E] when gate==0
    bool     raActive         = false;  // No Restricted Areas currently lifting checks
    uint32_t raLifts          = 0u;     // Total checks lifted this session (low 32 bits)
};

// Pure helpers for firearm vs melee-weapon vs unarmed and entity-type classification.
inline constexpr uint32_t kWeaponHashUnarmed = 0x5595784Fu;
inline constexpr uint32_t kWeaponGroupUnarmed = 0xA00FC1E4u;
inline constexpr uint32_t kWeaponGroupMelee   = 0xD49321D4u;

[[nodiscard]] const char* classifyWeaponClassTag(uint32_t weaponHash,
                                                 uint32_t weaponGroup,
                                                 bool isGun,
                                                 bool isMeleeWeapon) noexcept;

[[nodiscard]] const char* entityTargetTypeTag(uint8_t entityTypeByte) noexcept;

// Returns true iff target carries the pinned 1.0.2.1 PE identity and core anchor match
// required for CombatTrace (independent of the host wrapper executable's on-disk SHA-256).
[[nodiscard]] bool matchesCombatTraceTargetPe(const mm::TargetImageMatch& target) noexcept;

// Verifies host "hooks" capability, mapped target PE identity, and all 10 site anchors
// (20 exact bytes each in target.imageBase), then registers host-managed VISE hooks
// all-or-nothing and starts the off-game-thread writer.
TraceBootstrapResult bootstrapCombatTrace(const std::wstring& moduleDir,
                                          const mm::TargetImageMatch& target,
                                          IHookBackend& backend,
                                          const CombatTraceOptions& opts = {});

// Fast lock-free check used by script tick to stay zero-overhead when dormant.
[[nodiscard]] bool isCombatTraceActive() noexcept;

// Toggle live auto-grab on/off while armed (safe to call even when dormant).
void setCombatTraceAutoGrab(bool enabled) noexcept;
[[nodiscard]] bool isCombatTraceAutoGrabEnabled() noexcept;

// Push a read-only script-tick context snapshot (no-op when dormant or paused).
void pushCombatScriptSnapshot(const CombatScriptSnapshot& snap) noexcept;

// Trigger a -10s..+15s rolling trace grab, OR if already capturing, request an early flush
// so the user can end an episode immediately with a second keypress.
enum class ManualGrabAction : uint8_t {
    Unavailable  = 0,
    Started      = 1,
    FlushedEarly = 2,
};

ManualGrabAction requestCombatTraceManualGrabOrFlush(const char* reason = "hotkey") noexcept;

CombatTraceStatus queryCombatTraceStatus();

bool takeCombatTraceNotification(std::string& messageOut);

// Verified ordered teardown: unregister all hooks, drain in-flight detours, stop & join writer.
ShutdownReport shutdownCombatTrace();

// Exact verified Windows x64 detour function signatures (used by VISE register_hook & ABI tests).
using FnMeleeDecide        = void (*)(void* task, void* ped);
using FnMeleeActionStart   = uint8_t (*)(void* ped, void* ctx, uint32_t actionId, void* extraPtr,
                                         uint32_t arg5, uint8_t arg6, uint8_t arg7);
using FnMeleeBitsetSet     = void (*)(void* ped, uint32_t flagId, uint32_t value);
using FnMeleeTaskReassert  = void (*)(void* task, void* ped);
using FnCombatGate         = uint64_t (*)(void* task, void** pedRef);
using FnGunMeleeDivert     = uint64_t (*)(void* task, void** pedRef, void* attackCtxRef);
using FnWeaponMeleeAttempt = uint64_t (*)(void* task, void** pedRef);
using FnMeleeEvent1Decide  = void (*)(void* task, void* ped);
using FnVt2TaskCtor        = void* (*)(void* newTask, void* parentOrSrc, void* ctx, uint8_t flag, uint32_t arg5);
using FnStrikeQueueStart   = void (*)(void* task, void* pedRef, void* cands, uint32_t moveId);

namespace testing {
// Test-only helpers for exact-arity x64 stack-canary ABI verification without live patching.
void* getStubPtr(uint8_t slotIndex) noexcept;
bool bindSyntheticOriginals(FnMeleeDecide origC01,
                            FnMeleeActionStart origC02,
                            FnMeleeBitsetSet origC03,
                            FnMeleeTaskReassert origC04,
                            FnCombatGate origC05,
                            FnGunMeleeDivert origC06,
                            FnWeaponMeleeAttempt origC07,
                            FnMeleeEvent1Decide origC08,
                            FnVt2TaskCtor origC09,
                            FnStrikeQueueStart origC10) noexcept;
void unbindSyntheticOriginals() noexcept;
bool popCapturedEventForTest(CtEvent& out) noexcept;
void setWriterFaultInjectionForTest(bool enabled) noexcept;
void setWriterPauseForTest(bool paused) noexcept;
}  // namespace testing

}  // namespace ct
