#pragma once

#include <cstdint>
#include <string>
#include "types.h"

namespace pc2 {

// Small process-scoped handoff record persisted across stock ViceHook 0.3.2 Insert hot-reloads.
// Because stock ViceHook marks script fibers dead before FreeLibrary, the outgoing copy cannot
// run game natives during unload. Publishing transitions to this record lets the next owner
// unfreeze any frozen vehicle, restore saved entity proofs, and complete any delayed re-arm on
// its first script tick (works across both overlapping and non-overlapping FreeLibrary->LoadLibrary).
struct ReloadHandoff {
    EntityRef frozenVehicle{};
    EntityRef pedProofEntity{};
    int32_t   pedSavedProofSetMask = 0;
    bool      hasPedSavedProof     = false;
    EntityRef vehProofEntity{};
    int32_t   vehSavedProofSetMask = 0;
    bool      hasVehSavedProof     = false;
    EntityRef pendingRearmPed{};
    bool      hasPendingRearm      = false;

    bool empty() const {
        return !frozenVehicle.valid() && !hasPedSavedProof && !hasVehSavedProof && !hasPendingRearm;
    }

    bool operator==(const ReloadHandoff& o) const {
        return frozenVehicle == o.frozenVehicle &&
               pedProofEntity == o.pedProofEntity &&
               pedSavedProofSetMask == o.pedSavedProofSetMask &&
               hasPedSavedProof == o.hasPedSavedProof &&
               vehProofEntity == o.vehProofEntity &&
               vehSavedProofSetMask == o.vehSavedProofSetMask &&
               hasVehSavedProof == o.hasVehSavedProof &&
               pendingRearmPed == o.pendingRearmPed &&
               hasPendingRearm == o.hasPendingRearm;
    }
    bool operator!=(const ReloadHandoff& o) const { return !(*this == o); }
};

// Process-scoped single-instance arbitration for stock prepatch ViceHook 0.3.2.
// Claim/retry runs on the script fiber (NEVER inside DllMain under the Windows loader lock).
// Release on DLL_PROCESS_DETACH (FreeLibrary only; skipped at process exit) uses a lock-free
// atomic clear so it never blocks or calls external DLLs under the loader lock.
class LoaderGuard {
public:
    LoaderGuard() = default;
    ~LoaderGuard();

    LoaderGuard(const LoaderGuard&) = delete;
    LoaderGuard& operator=(const LoaderGuard&) = delete;

    // Ownership claim attempt (safe to call repeatedly from scriptMain).
    // Fails closed if kernel primitives cannot be created.
    bool tryClaim(uint64_t instanceTag, const std::wstring& scopeName = {});

    // Read & consume any leftover handoff state published by a previous generation (owner only).
    bool takePendingHandoff(ReloadHandoff& out);

    // Publish current live handoff state (owner only; writes only when state changes, never in DllMain).
    void publishHandoff(const ReloadHandoff& state);

    // Normal release from script thread.
    void release();

    // Loader-lock-safe release for DllMain(DLL_PROCESS_DETACH, lpReserved == nullptr).
    void releaseFromDetach();

    bool     isOwner() const { return isOwner_; }
    uint64_t activeOwnerTag() const { return observedOwner_; }
    uint32_t generation() const { return observedGeneration_; }

private:
    std::wstring handoffFilePath() const;

    void*         mutexHandle_        = nullptr;
    void*         mappingHandle_      = nullptr;
    void*         mappedView_         = nullptr;
    std::wstring  scopeName_;
    uint64_t      selfTag_            = 0;
    uint64_t      observedOwner_      = 0;
    uint32_t      observedGeneration_ = 0;
    bool          isOwner_            = false;
    bool          hasLastPublished_   = false;
    ReloadHandoff lastPublished_{};
};

}  // namespace pc2
