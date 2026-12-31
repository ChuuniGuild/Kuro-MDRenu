#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>

#include "../sdk/vise/vise.hpp"
#include "target_image.h"
#include "vehicle_diag.h"
#include "vehicle_reg.h"
#include "vehicle_reg_pns.h"

namespace kuro::pns_dev {

// High-end registration. Keep the legacy diagnostic prefix for existing report readers.

inline constexpr uint64_t kDevTimeoutMs             = 12000u;
inline constexpr uint64_t kDevPollIntervalMs        = 250u;
inline constexpr uint64_t kDevTrackerStripTimeoutMs = 2500u;
inline constexpr uint64_t kDevTrackerStripPollMs    = 100u;

enum class GamePnsDevRegPhase : uint8_t {
    Idle = 0,
    StrippingTracker,
    Polling,
    Completed,
    Failed,
};

struct GamePnsDevRegSession {
    uint32_t                   runId               = 0u;
    GamePnsDevRegPhase         phase               = GamePnsDevRegPhase::Idle;
    uint64_t                   startedAtMs         = 0u;
    uint64_t                   lastPollAtMs        = 0u;
    uint32_t                   pollCount           = 0u;
    EntityHandle16             vehHandle{};
    EntityHandle16             playerPed{};
    uint32_t                   playerInvId         = 0u;
    uint32_t                   persistentVehCount  = 0u;
    uint64_t                   modelHash           = 0u;
    int32_t                    vehClass            = -1;
    uint32_t                   activeCharHash      = 0u;
    bool                       hadActivePersonal   = false;
    uint32_t                   oldPersonalInstId   = 0u;
    bool                       hasGarageDest       = false;
    uint32_t                   trackerModBefore    = 0u;
    uint32_t                   trackerModAfter     = 0u;
    bool                       hybrid = false;
    uint32_t                   stripPolls = 0u;
    bool                       immediateRead = false;
    uint32_t                   immediateSlot = 0u;
    bool                       midVerified = false;
    VehicleInfoSnapshot        midSnap{};
    bool                       finalRead = false;
    uint32_t                   finalSlot = 0u;
    bool                       trackerRemoveCalled = false;
    bool                       trackerStillPresent = false;
    bool                       trackerDecorCleared = false;
    bool                       hotwireCleared      = false;
    ScriptVmProbeResult        vmProbe{};
    bool                       vmCallAttempted     = false;
    std::array<uint64_t, 14u>  vmArgs{};
    ScriptVmInvokeResult       vmInvoke{};
    uint32_t                   observedInstId      = 0u;
    uint32_t                   observedSlotHash    = 0u;
    uint32_t                   observedItemHash    = 0u;
    uint32_t                   observedStateId     = 0u;
    uint64_t                   observedGuidLo      = 0u;
    uint64_t                   observedGuidHi      = 0u;
    uint32_t                   observedBindInvId   = 0u;
    uint64_t                   observedBindRawLo   = 0u;
    uint64_t                   observedBindRawHi   = 0u;
    bool                       observedBindMatch   = false;
    bool                       storedStateRefreshCalled = false;
    bool                       storedStateRefreshOk     = false;
    bool                       storedStateVerified      = false;
    bool                       storedStateDetailedAfter = false;
    uint32_t                   storedStateModCap        = 0u;
    uint32_t                   storedStateModCount      = 0u;
    uint32_t                   storedStateLiveModCount  = 0u;
    std::string                storedStateDetail{};
    bool                       hasBeforeSnap       = false;
    VehicleInfoSnapshot        beforeSnap{};
    bool                       hasAfterSnap        = false;
    VehicleInfoSnapshot        afterSnap{};
    std::string                summary{};

    bool active() const noexcept {
        return phase == GamePnsDevRegPhase::StrippingTracker || phase == GamePnsDevRegPhase::Polling;
    }

    void reset() noexcept { *this = {}; }
};

// Pure helpers (host-independent and unit-tested offline).
std::array<uint64_t, 14u> buildDevMethod155Args(uintptr_t managerObjPtr,
                                                const EntityHandle16& vehHandle) noexcept;

bool evaluateDevCompletion(const PersonalVehicleSlotState& tree,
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

std::string formatDevRegReport(const GamePnsDevRegSession& session);

bool writeDevRegFile(const std::filesystem::path& pluginDir,
                     bool devMode,
                     const GamePnsDevRegSession& session,
                     std::string& filenameOut);

// High-end registration controller invoking gamemodes.story000 Method_155 (func_3B079C).
class GamePnsDevRegController {
public:
    // Optional offline fixture for the fresh post-removal snapshot and destination.
    using MidReader  = void (*)(VehicleInfoSnapshot&, PersonalVehicleSlotState&);
    using PostReader = void (*)(bool afterRefresh, VehicleInfoSnapshot&, PersonalVehicleSlotState&);
    explicit GamePnsDevRegController(const vise_host_api_v1* rawHost,
                                     IScriptVmInvoker* customInvoker = nullptr, MidReader reader = nullptr) noexcept;

    void setPostReader(PostReader reader) noexcept { postReader_ = reader; }
    void ensureProbed() noexcept;
    bool isProbed() const noexcept { return probed_; }
    bool isBusy() const noexcept { return session_.active(); }
    bool isVmFaultLatched() const noexcept { return vmFaultLatched_; }
    const GamePnsDevRegSession& session() const noexcept { return session_; }

    bool beginRegistration(const mm::TargetImageMatch& target,
                           const VehicleInfoSnapshot& beforeSnap,
                           const PersonalVehicleSlotState* preInspectedInv,
                           bool otherRegBusy,
                           bool touchedByOtherPath,
                           uint64_t nowMs,
                           std::string& feedbackOut);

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

private:
    MidReader midReader_;
    bool validateAndStart(const mm::TargetImageMatch& target, const VehicleInfoSnapshot& snap,
                          const PersonalVehicleSlotState* tree, bool touchedByOtherPath,
                          uint64_t nowMs, std::string& feedback, bool resume);
    bool verifyStrip(const mm::TargetImageMatch& target, uint64_t nowMs, std::string& feedback);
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
    bool callUpdateKeptVehicleState(const EntityHandle16& veh, uint32_t stateId, bool detailed, bool& updatedOut);
    bool callGetEntityItemBinding(const EntityHandle16& veh,
                                  uint32_t& invIdOut,
                                  uint64_t& rawGuidLoOut,
                                  uint64_t& rawGuidHiOut);
    void capturePostSnapshot(const mm::TargetImageMatch& target,
                             bool afterRefresh,
                             VehicleInfoSnapshot& snapOut,
                             PersonalVehicleSlotState& treeOut);

    PostReader           postReader_     = nullptr;
    vise::Host           host_;
    IScriptVmInvoker*    invoker_        = nullptr;
    bool                 probed_         = false;
    bool                 vmFaultLatched_ = false;
    uint32_t             nextRunId_      = 1u;
    GamePnsDevRegSession session_{};

    struct Caps {
        bool isSaveInProgress    = false;
        bool getIdOfThisThread   = false;
        bool getHashOfThisScript = false;
        bool getCurModInSlot     = false;
        bool removeModItem       = false;
        bool setNeedsHotwired    = false;
        bool decorIsRegistered   = false;
        bool decorExistOn        = false;
        bool decorGetInt         = false;
        bool decorSetBool        = false;
        bool playerGetIndex      = false;
        bool playerGetCharHash   = false;
        bool vehIsBigVehicle     = false;
        bool isVehStolen         = false;
        bool updateKeptState     = false;
        bool getInfoForItemEnt   = false;
    } caps_{};
};

}  // namespace kuro::pns_dev
