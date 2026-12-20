// phone_dnd.h -- Goal-Context Do Not Disturb (v3) pure state machine and hot-reload handoff.
//
// Uses the game's own official incoming-call goal-context suppression channel:
//   - Child context 0x61C1B6BF = incoming phone calls (registered by gamemodes
//     phone-call coordinator type_60ECDD69FF648E68; separate from outgoing calls
//     0xB1F0ADAA and phone controller lock 0xD08E3A6B).
//   - Zero binary hooks or memory patches; driven strictly on the live VISE
//     script tick using MISC::_ADD_CHILD_GOAL_CONTEXT, MISC::ACTIVATE_GOAL_CONTEXT,
//     MISC::DEACTIVATE_GOAL_CONTEXT, and MISC::_REMOVE_CHILD_GOAL_CONTEXT.
//   - Tracks exact owning script thread ID (SCRIPT::GET_ID_OF_THIS_THREAD) because
//     DEACTIVATE_GOAL_CONTEXT and _REMOVE_CHILD_GOAL_CONTEXT enforce owner equality
//     in the engine. On script-thread death (IS_THREAD_ACTIVE == false), the engine's
//     verified script teardown hub (0x0159D6F0 -> 0x029D18B0 -> 0x029D1E10) automatically
//     deactivates all goal contexts and removes all child links owned by that thread
//     while firing resume callbacks (0x029D3A60 / 0x029D43D0); session shutdown
//     (0x02A20F00) bulk-clears all six goal-context tables.
//   - Across VISE hot-reloads (where VISE forbids invoke_native during shutdown),
//     a per-PID handoff blob preserves (engagedHash, ownerThreadId, generation) so
//     the reloaded generation adopts or disarms the live context on its first tick.
#pragma once

#include <cstdint>
#include <string>

namespace kuro::dnd {

// Verified 1.0.2.1 goal-context hashes (gamemodes.cs + pinned 1.0.2.1 Americas executable).
inline constexpr uint32_t kIncomingCallsGoalContext = 0x61C1B6BFu;
inline constexpr uint32_t kOutgoingCallsGoalContext = 0xB1F0ADAAu;
inline constexpr uint32_t kSpecialCallGoalContext   = 0x4E3759DBu;
inline constexpr uint32_t kPhoneLockGoalContext     = 0xD08E3A6Bu;
// Hardcoded engine magic hashes with non-phone side effects — never pick as parent.
inline constexpr uint32_t kEngineMagicContextA      = 0x4458B172u;
inline constexpr uint32_t kEngineMagicContextB      = 0x7EAC8271u;

// Base JOAAT-32 hash of "kuro_mdrenu_dnd".
inline constexpr uint32_t kKuroDndBaseParentHash    = 0xD41C3505u;

// Mode 2 (cancel-class, matching shipped missions moneypartyhardintro / bankheistfinale):
// sets coordinator bit 0 (defers all new incoming calls before HUD card, ringtone,
// CREATE state=15, decline prompts, and forced conversation) and cleanly tears down
// any incoming call already loading/ringing when toggled ON.
inline constexpr uint32_t kGoalContextBlockMode     = 2u;

// Maximum consecutive ACTIVATE==0 (already-active collision) retries per enable cycle.
inline constexpr uint32_t kMaxCollisionRetries      = 8u;

[[nodiscard]] bool isReservedGoalContextHash(uint32_t hash) noexcept;
[[nodiscard]] uint32_t deriveKuroDndParentHash(uint32_t generation) noexcept;

enum class PhoneDndState : uint8_t {
    Inactive          = 0,
    Active            = 1,
    PendingDeactivate = 2,
};

enum class ThreadActiveQuery : uint8_t {
    Active      = 0,
    Inactive    = 1,
    QueryFailed = 2,
};

struct PhoneDndReloadHandoff {
    bool     active        = false;
    uint32_t engagedHash   = 0u;
    uint32_t ownerThreadId = 0u;
    uint32_t generation    = 0u;

    [[nodiscard]] bool empty() const noexcept {
        return !active || engagedHash == 0u || ownerThreadId == 0u;
    }
};

// Per-PID temporary file handoff surviving non-overlapping VISE hot-reloads
// (FreeLibrary -> LoadLibraryExW). Safe for offline unit tests with a custom scopeName.
bool publishDndReloadHandoff(const PhoneDndReloadHandoff& handoff,
                             const std::wstring& scopeName = {}) noexcept;
bool takePendingDndReloadHandoff(PhoneDndReloadHandoff& out,
                                 const std::wstring& scopeName = {}) noexcept;

struct IPhoneDndGoalContextOps {
    virtual ~IPhoneDndGoalContextOps() = default;
    [[nodiscard]] virtual bool isAvailable() const noexcept = 0;
    [[nodiscard]] virtual uint32_t getCurrentScriptThreadId() noexcept = 0;
    [[nodiscard]] virtual ThreadActiveQuery queryScriptThreadActive(uint32_t threadId) noexcept = 0;
    [[nodiscard]] virtual uint32_t getCurrentScriptNameHash() noexcept = 0;
    [[nodiscard]] virtual bool addChildGoalContext(uint32_t parentHash,
                                                   uint32_t childHash,
                                                   uint32_t mode) noexcept = 0;
    [[nodiscard]] virtual bool removeChildGoalContext(uint32_t parentHash,
                                                      uint32_t childHash) noexcept = 0;
    [[nodiscard]] virtual bool activateGoalContext(uint32_t parentHash,
                                                   uint32_t& returnedHandleOut) noexcept = 0;
    [[nodiscard]] virtual bool deactivateGoalContext(uint32_t handle) noexcept = 0;
};

struct PhoneDndTickInput {
    bool enabled      = false;
    bool storyBlocked = true;
    bool inGameplay   = false;
};

struct PhoneDndStatus {
    bool          available             = false;
    PhoneDndState state                 = PhoneDndState::Inactive;
    uint32_t      engagedHash           = 0u;
    uint32_t      ownerThreadId         = 0u;
    uint32_t      ownerScriptNameHash   = 0u;
    uint32_t      generation            = 0u;
    uint64_t      activations           = 0u;
    uint64_t      deactivations         = 0u;
    uint64_t      threadDeathsDetected  = 0u;
    uint64_t      pendingDeactTicks     = 0u;
    uint64_t      deactivateRetries     = 0u;
    uint32_t      consecutiveCollisions = 0u;
    bool          faulted               = false;
    std::string   lastError;
};

class PhoneDndController {
public:
    // Run once per live script tick. Emits a human-readable diagnostic log line in
    // `logOut` whenever a state transition, collision retry, thread recovery, or error occurs.
    void tick(IPhoneDndGoalContextOps& ops,
              const PhoneDndTickInput& input,
              std::string* logOut = nullptr);

    // Snapshot any active/pending ownership for VISE hot-reload handoff during shutdown.
    [[nodiscard]] PhoneDndReloadHandoff buildHandoff() const noexcept;

    // Adopt ownership published by a previous hot-reloaded generation before the first tick.
    // Enters PendingDeactivate so the next tick either seamlessly resumes Active (if DnD is
    // wanted) or disarms DEACTIVATE -> REMOVE_CHILD on the original owner thread (if not).
    bool adoptHandoff(const PhoneDndReloadHandoff& handoff,
                      std::string* logOut = nullptr);

    // Clear a latched collision/fault backoff (called when the user explicitly toggles DnD).
    void clearBackoff() noexcept;

    [[nodiscard]] PhoneDndStatus status() const;

private:
    PhoneDndState state_                 = PhoneDndState::Inactive;
    bool          lastAvailable_         = false;
    uint32_t      engagedHash_           = 0u;
    uint32_t      ownerThreadId_         = 0u;
    uint32_t      ownerScriptNameHash_   = 0u;
    uint32_t      generation_            = 0u;
    uint64_t      activations_           = 0u;
    uint64_t      deactivations_         = 0u;
    uint64_t      threadDeathsDetected_  = 0u;
    uint64_t      pendingDeactTicks_     = 0u;
    uint64_t      deactivateRetries_     = 0u;
    uint32_t      consecutiveCollisions_ = 0u;
    bool          faulted_               = false;
    bool          loggedDeactFailure_    = false;
    std::string   lastError_;
};

}  // namespace kuro::dnd
