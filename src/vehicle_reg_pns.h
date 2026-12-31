#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "../sdk/vise/vise.hpp"
#include "target_image.h"
#include "vehicle_diag.h"
#include "vehicle_reg.h"

namespace kuro {

// Verified 1.0.2.1 native hashes (from natives.1.0.2.1.json).
inline constexpr uint64_t kNatMiscIsSaveInProgress       = 0xF5B05E48C919637Eull;  // MISC::_IS_SAVE_IN_PROGRESS (RVA 0x044600C0)
inline constexpr uint64_t kNatScriptGetIdOfThisThread    = 0x9410969FAAADA3CBull;  // SCRIPT::GET_ID_OF_THIS_THREAD (RVA 0x04468FF0 -> owner+0x348)
inline constexpr uint64_t kNatScriptGetHashOfThisScript  = 0xA3D9B69F43D36D80ull;  // SCRIPT::GET_HASH_OF_THIS_SCRIPT_NAME (RVA 0x0445E0B0 -> owner+0x2B8)
inline constexpr uint64_t kNatVehUpdateKeptState         = 0x2D38D84FA78DE555ull;  // VEHICLE::_UPDATE_KEPT_VEHICLE_STATE (RVA 0x04A96C00 -> 0x04A98D00 -> 0x05CAE8F0)

inline constexpr uint32_t kTrackerStorageLockedA          = 0x2650B00Fu;  // ItemDB storage counterpart of kTrackerModLockedA (0xBCD8A25F)
inline constexpr uint32_t kTrackerStorageLockedB          = 0xAC17B5F3u;  // ItemDB storage counterpart of kTrackerModLockedB (0x6CFDDD3E)
inline constexpr uint32_t kMaxDetailedStoredVehicleStates = 50u;          // 0x04A98D00 checks detailedCount <= 0x31 before promoting

// Verified 1.0.2.1 gamemodes.story000 script constants (from raw shipped program header + method/type tables).
inline constexpr uint32_t kScriptProgramStoryModes    = 0x0E8E47D1u;  // gamemodes.story000
inline constexpr uint32_t kScriptFuncMethod155Offset  = 0x003B079Cu;  // type_2C8CD7BD1508EAF5::Method_155 // func_3B079C
inline constexpr uint32_t kScriptManagerTypeIndex     = 1233u;        // type_record(story_modes, 1233)
inline constexpr uint64_t kScriptManagerTypeHash      = 0x2C8CD7BD1508EAF5ull;
inline constexpr uint32_t kScriptManagerObjectSize    = 0x1DCu;       // last field f_1D8
inline constexpr uint32_t kScriptManagerOffRecordMap  = 0x18u;        // f_18: Dictionary<int, Record>
inline constexpr uint32_t kScriptManagerOffInFlight   = 0x20u;        // f_20: List<int> (+0x10 count)
inline constexpr uint32_t kScriptManagerOffActiveChar = 0x124u;       // f_124: active character hash
inline constexpr uint32_t kScriptPnsReasonHash        = 0x59F0B5B9u;  // official PnS / vehicle store reason hash
inline constexpr uint64_t kScriptHeapHeaderMask       = 0x00FFFFFFFFFFFFFFull;
inline constexpr uintptr_t kScriptHeapScanBudgetBytes = 0x10000000u;  // 256 MiB bounded allocation walk
inline constexpr uint32_t kScriptTlsScanSlotCount     = 128u;
inline constexpr uint32_t kScriptFrameEntryBytes      = 0x38u;        // scrCodeFrame stride checked at 0x03DE1FE5
inline constexpr uint32_t kScriptMethod155ArgCount    = 14u;

// Verified first 32 bytecode bytes of gamemodes.story000 func_3B079C ([program + 0xE8] + 0x3B079C).
inline constexpr std::array<uint8_t, 32> kBytesFunc3B079C = {
    0xD6u, 0x96u, 0x03u, 0x7Au, 0xA7u, 0xB6u, 0xE8u, 0x21u,
    0xE0u, 0x5Eu, 0x63u, 0x03u, 0xADu, 0x5Eu, 0x3Eu, 0x5Du,
    0xADu, 0xF8u, 0x74u, 0x85u, 0xC4u, 0x3Eu, 0x5Du, 0x77u,
    0xD5u, 0xBDu, 0xD5u, 0x94u, 0x01u, 0xD9u, 0x77u, 0x5Eu
};

inline constexpr uint64_t kGamePnsTimeoutMs             = 12000u;
inline constexpr uint64_t kGamePnsPollIntervalMs        = 250u;
inline constexpr uint64_t kGamePnsTrackerStripTimeoutMs = 2500u;
inline constexpr uint64_t kGamePnsTrackerStripPollMs    = 100u;

enum class ScriptVmProbeStage : uint8_t {
    None = 0,
    AnchorsFailed,
    TlsArrayNull,
    TlsNoValidContext,
    TlsAmbiguousContext,
    CtxStateNotRunning,
    FrameHeadroomInsufficient,
    ArgStackNotWritable,
    ProgramNotImported,
    BytecodeMismatch,
    ManagerTypeMismatch,
    HeapScanIncomplete,
    ManagerNotFound,
    ManagerAmbiguous,
    ManagerCharMismatch,
    ManagerInFlight,
    SehException,
    Ready,
};

inline const char* scriptVmProbeStageName(ScriptVmProbeStage st) noexcept {
    switch (st) {
    case ScriptVmProbeStage::None:                      return "none";
    case ScriptVmProbeStage::AnchorsFailed:             return "anchors_failed";
    case ScriptVmProbeStage::TlsArrayNull:              return "tls_array_null";
    case ScriptVmProbeStage::TlsNoValidContext:         return "tls_no_valid_ctx";
    case ScriptVmProbeStage::TlsAmbiguousContext:       return "tls_ambiguous_ctx";
    case ScriptVmProbeStage::CtxStateNotRunning:        return "ctx_state_not_1";
    case ScriptVmProbeStage::FrameHeadroomInsufficient: return "frame_headroom_low";
    case ScriptVmProbeStage::ArgStackNotWritable:       return "arg_stack_unwritable";
    case ScriptVmProbeStage::ProgramNotImported:        return "storymodes_not_imported";
    case ScriptVmProbeStage::BytecodeMismatch:          return "bytecode_mismatch";
    case ScriptVmProbeStage::ManagerTypeMismatch:       return "mgr_type_mismatch";
    case ScriptVmProbeStage::HeapScanIncomplete:        return "heap_scan_incomplete";
    case ScriptVmProbeStage::ManagerNotFound:           return "mgr_not_found";
    case ScriptVmProbeStage::ManagerAmbiguous:          return "mgr_ambiguous";
    case ScriptVmProbeStage::ManagerCharMismatch:       return "mgr_char_mismatch";
    case ScriptVmProbeStage::ManagerInFlight:           return "mgr_in_flight";
    case ScriptVmProbeStage::SehException:              return "seh_exception";
    case ScriptVmProbeStage::Ready:                     return "ready";
    }
    return "unknown";
}

struct ScriptVmProbeResult {
    ScriptVmProbeStage failStage        = ScriptVmProbeStage::None;
    bool        tlsOk                   = false;
    bool        tlsIdxReadOk            = false;
    uint32_t    tlsIdx                  = 0u;
    uint32_t    slotsScanned            = 0u;
    uint32_t    validCtxMatches         = 0u;
    uint32_t    tlsSlotUsed             = 0xFFFFFFFFu;
    uintptr_t   tlsBlockAddr            = 0u;
    uint32_t    slot0Tid1454            = 0xFFFFFFFFu;
    uintptr_t   ctxAddr                 = 0u;
    uintptr_t   ctxVtbl                 = 0u;
    uint8_t     ctxStateBefore          = 0u;
    uintptr_t   frameBase               = 0u;
    uintptr_t   frameCur                = 0u;
    uintptr_t   frameEnd                = 0u;
    bool        frameHeadroomOk         = false;
    uintptr_t   argSp                   = 0u;
    bool        argStackOk              = false;
    uintptr_t   ownerAddr               = 0u;
    uint8_t     ownerState8             = 0xFFu;
    uint32_t    ownerThreadId           = 0u;
    uintptr_t   ownerHandler            = 0u;
    uint32_t    ownerScriptHash         = 0u;
    uint32_t    expectedThreadId        = 0u;
    uint32_t    expectedScriptHash      = 0u;
    bool        threadIdentityMatched   = false;
    uintptr_t   rootProgram             = 0u;
    uintptr_t   storyModesProgram       = 0u;
    uintptr_t   loadedTableProgram      = 0u;
    uint32_t    codeSize                = 0u;
    bool        bytecodeMatched         = false;
    bool        managerTypeMatched      = false;
    uintptr_t   managerTypePtr          = 0u;
    bool        heapScanComplete        = false;
    uint64_t    heapScanBytes           = 0u;
    uint32_t    managerMatchCount       = 0u;
    uintptr_t   managerObjPtr           = 0u;
    uint32_t    managerActiveChar       = 0u;
    int32_t     inFlightCount           = -1;
    uint32_t    sehExceptionCode        = 0u;
    bool        isRecheck               = false;
    std::string detail{};

    bool readyForCall(uint32_t expectedCharHash) const noexcept {
        return tlsOk &&
               validCtxMatches == 1u &&
               threadIdentityMatched &&
               expectedThreadId != 0u &&
               ownerThreadId == expectedThreadId &&
               expectedScriptHash != 0u &&
               ownerScriptHash == expectedScriptHash &&
               ctxAddr != 0u &&
               ctxStateBefore == 1u &&
               frameHeadroomOk &&
               argStackOk &&
               storyModesProgram != 0u &&
               bytecodeMatched &&
               managerTypeMatched &&
               heapScanComplete &&
               managerMatchCount == 1u &&
               managerObjPtr != 0u &&
               managerActiveChar == expectedCharHash &&
               inFlightCount == 0;
    }
};

struct ScriptVmInvokeResult {
    bool        entered     = false;
    bool        faulted     = false;
    uint8_t     stateBefore = 0u;
    uint8_t     stateAfter  = 0u;
    std::string detail{};

    bool ok() const noexcept {
        return entered && !faulted && stateAfter == 2u;
    }
};

struct HeapRegionInfo {
    uintptr_t baseAddress    = 0u;
    uintptr_t allocationBase = 0u;
    uintptr_t regionSize     = 0u;
    bool      readableRw     = false;
};

using HeapRegionQueryFn = bool (*)(uintptr_t addr, HeapRegionInfo& out) noexcept;

struct HeapScanResult {
    uintptr_t scannedAllocBases[4]{};
    uint32_t  scannedAllocCount = 0u;
    uintptr_t matchedObjs[8]{};
    uint32_t  matchCount        = 0u;
    uintptr_t firstObj          = 0u;
    uint64_t  scannedBytes      = 0u;
    bool      complete          = true;
};

// Walks all memory regions sharing heapStart's AllocationBase via queryFn; fails closed
// (scanOut.complete = false) on any query failure, invalid bounds, or budget exhaustion.
void scanHeapForManagerWithQuery(uintptr_t heapStart,
                                 uintptr_t managerTypePtr,
                                 uintptr_t& budgetRemaining,
                                 HeapRegionQueryFn queryFn,
                                 HeapScanResult& scanOut) noexcept;

// Narrow mockable interface for the game's script VM (default live implementation uses 0x03DE1F10).
class IScriptVmInvoker {
public:
    virtual ~IScriptVmInvoker() = default;

    // Validates live script thread TLS against the executing thread identity returned by the game's
    // own SCRIPT::GET_ID_OF_THIS_THREAD (owner+0x348) and SCRIPT::GET_HASH_OF_THIS_SCRIPT_NAME (owner+0x2B8),
    // verifies gamemodes.story000 (0x0E8E47D1) func_3B079C bytecode and type 1233, and scans heaps.
    virtual ScriptVmProbeResult probeManager(const mm::TargetImageMatch& target,
                                             uint32_t expectedCharHash,
                                             uint32_t expectedThreadId,
                                             uint32_t expectedScriptHash) noexcept = 0;

    // Re-probes in the same tick and synchronously invokes func_3B079C via script_call (0x03DE1F10)
    // under SEH with mandatory [ctx+0x10] save/set-1/check-2/restore discipline.
    virtual ScriptVmInvokeResult invokeMethod155(const mm::TargetImageMatch& target,
                                                 const ScriptVmProbeResult& probe,
                                                 const std::array<uint64_t, 14u>& args) noexcept = 0;
};

enum class GamePnsRegPhase : uint8_t {
    Idle = 0,
    StrippingTracker,
    Polling,
    Completed,
    Failed,
};

struct GamePnsRegSession {
    uint32_t                   runId              = 0u;
    GamePnsRegPhase            phase              = GamePnsRegPhase::Idle;
    uint64_t                   startedAtMs        = 0u;
    uint64_t                   lastPollAtMs       = 0u;
    uint32_t                   pollCount          = 0u;
    EntityHandle16             vehHandle{};
    EntityHandle16             playerPed{};
    uint32_t                   playerInvId        = 0u;
    uint32_t                   persistentVehCount = 0u;
    uint64_t                   modelHash          = 0u;
    int32_t                    vehClass           = -1;
    uint32_t                   activeCharHash     = 0u;
    bool                       hadActivePersonal  = false;
    uint32_t                   oldPersonalInstId  = 0u;
    bool                       hasGarageDest      = false;
    uint32_t                   trackerModBefore   = 0u;
    uint32_t                   trackerModAfter    = 0u;
    bool                       trackerRemoveCalled = false;
    bool                       trackerStillPresent = false;
    bool                       trackerDecorCleared = false;
    bool                       hotwireCleared     = false;
    ScriptVmProbeResult        vmProbe{};
    bool                       vmCallAttempted    = false;
    std::array<uint64_t, 14u>  vmArgs{};
    ScriptVmInvokeResult       vmInvoke{};
    uint32_t                   observedInstId     = 0u;
    uint32_t                   observedSlotHash   = 0u;
    uint32_t                   observedItemHash   = 0u;
    uint32_t                   observedStateId    = 0u;
    uint64_t                   observedGuidLo     = 0u;
    uint64_t                   observedGuidHi     = 0u;
    uint32_t                   observedBindInvId  = 0u;
    uint64_t                   observedBindRawLo  = 0u;
    uint64_t                   observedBindRawHi  = 0u;
    bool                       observedBindMatch  = false;
    bool                       storedStateRefreshCalled = false;
    bool                       storedStateRefreshOk     = false;
    bool                       storedStateVerified      = false;
    bool                       storedStateDetailedAfter = false;
    uint32_t                   storedStateModCap        = 0u;
    uint32_t                   storedStateModCount      = 0u;
    uint32_t                   storedStateLiveModCount  = 0u;
    std::string                storedStateDetail{};
    bool                       hasBeforeSnap      = false;
    VehicleInfoSnapshot        beforeSnap{};
    bool                       hasAfterSnap       = false;
    VehicleInfoSnapshot        afterSnap{};
    std::string                summary{};

    bool active() const noexcept {
        return phase == GamePnsRegPhase::StrippingTracker || phase == GamePnsRegPhase::Polling;
    }

    void reset() noexcept { *this = {}; }
};

// Pure helpers (host-independent and unit-tested offline).

// Builds the exact 14-qword argument vector for gamemodes.story000 Method_155 // func_3B079C
// matching shared.cs:536188 (with p5=0 standard PnS store, p6=1 grab, p8=0 single-char generic store,
// p9=1 official HUD notification, p10=0 free/0x82F1E033, p11=0 driveable check, p12=0, p13=0x59F0B5B9).
std::array<uint64_t, 14u> buildGamePnsMethod155Args(uintptr_t managerObjPtr,
                                                    const EntityHandle16& vehHandle) noexcept;

// Both paths reject suspected stale slot 0, other active cars and full storage.
bool checkGamePnsDestinationPreflight(const VehicleInfoSnapshot& snap,
                                      const PersonalVehicleSlotState& tree,
                                      uint32_t activeCharHash,
                                      uint32_t targetVehInstId,
                                      bool& hadActivePersonalOut,
                                      uint32_t& oldPersonalInstIdOut,
                                      bool& hasGarageDestOut,
                                      std::string& reasonOut);

// Evaluates observed post-call game state (never trusts "VM call returned" alone):
// requires non-zero instId, a modifiable personal slot matching instId + ownerChar + non-zero stateId,
// AND exact ENTITY::_GET_INFO_FOR_ITEM_ON_ENTITY readback matching (playerInvId, slot.guidLo, slot.guidHi).
bool evaluateGamePnsCompletion(const PersonalVehicleSlotState& tree,
                               uint32_t activeCharHash,
                               uint32_t playerInvId,
                               uint32_t liveInstId,
                               bool bindReadbackOk,
                               uint32_t bindInvId,
                               uint64_t bindRawLo,
                               uint64_t bindRawHi,
                               uint32_t& slotHashOut,
                               uint32_t& itemHashOut,
                               uint32_t& stateIdOut,
                               uint64_t& guidLoOut,
                               uint64_t& guidHiOut);

enum class PreRefreshVerdict : uint8_t {
    Ready = 0,
    RetryPending,  // Bound slot visible, but live isStolen or fitted mod list not yet settled
    FailClosed,
};

struct StoredStatePersistenceCheck {
    bool        ok             = false;
    bool        stateFound     = false;
    bool        detailedActive = false;
    uint32_t    storedModCap   = 0u;
    uint32_t    storedModCount = 0u;
    uint32_t    liveModCount   = 0u;
    std::string detail{};
};

// Pre-mutation check: refuses when the stored vehicle registry is unreadable/truncated, or when an
// undetailed/missing target entry would require promoting past the 50/50 detailed pool limit.
bool checkDetailedStoredStatePreflight(const VehicleInfoSnapshot& beforeSnap,
                                       std::string& reasonOut);

// Post-Method_155, pre-refresh check: validates unique observedStateId, no conflicting inventory refs,
// detailed pool headroom (if not already detailed), empty tracker slot, clean slot children, and
// settled live isStolen=0 + matching fitted/script mod lists before firing one-shot refresh.
PreRefreshVerdict evaluatePreRefreshStoredState(const VehicleInfoSnapshot& snap,
                                                const PersonalVehicleSlotState& tree,
                                                const EntityHandle16& expectedVeh,
                                                uint32_t observedInstId,
                                                uint32_t observedSlotHash,
                                                uint32_t observedStateId,
                                                uint64_t observedGuidLo,
                                                uint64_t observedGuidHi,
                                                uint32_t removedTrackerMod,
                                                bool& alreadyDetailedOut,
                                                std::string& reasonOut);

// Post-refresh mandatory readback: verifies detailed bit 2, complete stored mod array matching live
// post-VM fitted mods (multiset equality with capacity >= count), zero locked/removed tracker keys
// in stored/live/storage/inventory, empty tracker slot, matching binding, and isStolen == false.
bool verifyStoredStatePersistence(const VehicleInfoSnapshot& postSnap,
                                  const PersonalVehicleSlotState& postTree,
                                  const EntityHandle16& expectedVeh,
                                  uint32_t activeCharHash,
                                  uint32_t playerInvId,
                                  uint32_t observedInstId,
                                  uint32_t observedSlotHash,
                                  uint32_t observedStateId,
                                  uint64_t observedGuidLo,
                                  uint64_t observedGuidHi,
                                  uint32_t removedTrackerMod,
                                  StoredStatePersistenceCheck& out);

std::string formatGamePnsRegReport(const GamePnsRegSession& session);

// Both registration report families are strictly DevMode-only so regular users
// never get diagnostic .txt files written into their plugins folder on success or refusal/failure.
inline constexpr bool shouldWriteGamePnsRegReport(bool devMode, bool hasBeforeSnap) noexcept {
    return devMode && hasBeforeSnap;
}

bool writeGamePnsRegFile(const std::filesystem::path& pluginDir,
                         bool devMode,
                         const GamePnsRegSession& session,
                         std::string& filenameOut);

// Street-car registration controller invoking the game's own gamemodes.story000
// Method_155 (func_3B079C) storage path via script_call (0x03DE1F10).
class GamePnsRegController {
public:
    using PostReader = void (*)(bool afterRefresh, VehicleInfoSnapshot&, PersonalVehicleSlotState&);
    explicit GamePnsRegController(const vise_host_api_v1* rawHost,
                                  IScriptVmInvoker* customInvoker = nullptr) noexcept;

    void setPostReader(PostReader reader) noexcept { postReader_ = reader; }
    void ensureProbed() noexcept;
    bool isProbed() const noexcept { return probed_; }
    bool isBusy() const noexcept { return session_.active(); }
    bool isVmFaultLatched() const noexcept { return vmFaultLatched_; }
    const GamePnsRegSession& session() const noexcept { return session_; }

    // Starts alternate Game PnS registration for the currently occupied road vehicle.
    // Fails closed with zero mutations if any anchor, VM probe, manager, destination, or eligibility check fails.
    bool beginRegistration(const mm::TargetImageMatch& target,
                           const VehicleInfoSnapshot& beforeSnap,
                           const PersonalVehicleSlotState* preInspectedInv,
                           bool otherRegBusy,
                           bool touchedByOtherPath,
                           uint64_t nowMs,
                           std::string& feedbackOut);

    // Polls observed game state until Method_155's async inventory callback finishes (or times out at 12s).
    bool tickFollowUp(const mm::TargetImageMatch& target,
                      uint64_t nowMs,
                      bool storyBlocked,
                      bool& completedOkOut,
                      std::string& feedbackOut);

    void attachAfterSnapshot(const VehicleInfoSnapshot& afterSnap) {
        session_.hasAfterSnap = true;
        session_.afterSnap    = afterSnap;
    }

    void cancel(const std::string& reason);

    // Public native wrappers for offline fake-host ABI tests.
    bool callIsSaveInProgress(bool& savingOut);
    bool callGetActiveThreadIdentity(uint32_t& threadIdOut, uint32_t& scriptHashOut);
    bool callGetDecorIntIfExists(const EntityHandle16& veh, uint32_t decorHash, uint32_t& valueOut);
    bool callUpdateKeptVehicleState(const EntityHandle16& veh, uint32_t stateId, bool detailed, bool& updatedOut);

private:
    bool invokeMethod155Now(const mm::TargetImageMatch& target,
                            uint64_t nowMs,
                            std::string& feedbackOut);
    bool resolveExact(const char* name, uint64_t expectedHash) const noexcept;
    bool callGetCurrentModItemInSlot(const EntityHandle16& veh, uint32_t slotHash, uint32_t& modItemOut);
    bool callRemoveModItemFromVehicle(const EntityHandle16& veh, uint32_t modItemHash);
    bool callSetVehicleNeedsToBeHotwired(const EntityHandle16& veh, bool needsHotwire);
    bool callSetDecorBoolIfExists(const EntityHandle16& veh, uint32_t decorHash, bool value);
    bool callGetActiveCharHash(uint32_t& charHashOut);
    bool callIsBigVehicle(const EntityHandle16& veh, bool& isBigOut);
    bool callGetEntityItemBinding(const EntityHandle16& veh,
                                  uint32_t& invIdOut,
                                  uint64_t& rawGuidLoOut,
                                  uint64_t& rawGuidHiOut);
    void capturePostSnapshot(const mm::TargetImageMatch& target,
                             bool afterRefresh,
                             VehicleInfoSnapshot& snapOut,
                             PersonalVehicleSlotState& treeOut);

    PostReader        postReader_     = nullptr;
    vise::Host        host_;
    IScriptVmInvoker* invoker_        = nullptr;
    bool              probed_         = false;
    bool              vmFaultLatched_ = false;
    uint32_t          nextRunId_      = 1u;
    GamePnsRegSession session_{};

    struct Caps {
        bool isSaveInProgress    = false;
        bool getIdOfThisThread   = false;
        bool getHashOfThisScript = false;
        bool getCurModInSlot     = false;
        bool removeModItem    = false;
        bool setNeedsHotwired = false;
        bool decorIsRegistered = false;
        bool decorExistOn     = false;
        bool decorGetInt      = false;
        bool decorSetBool     = false;
        bool playerGetIndex   = false;
        bool playerGetCharHash = false;
        bool vehIsBigVehicle  = false;
        bool isVehStolen      = false;
        bool updateKeptState  = false;
        bool getInfoForItemEnt = false;
    } caps_{};
};

}  // namespace kuro
