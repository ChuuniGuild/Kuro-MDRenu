#pragma once

#include <cstdint>
#include <string>

#include "cf/loader_guard.h"
#include "loader_guard.h"
#include "pc2/loader_guard.h"

namespace kuro {

// Order-independent coexistence arbiter across Kuro MDRenu and legacy standalone ASIs:
//   - Kuro MDRenu slot: Local\Americas_KuroMDRenu_Lock_<scope> / Slot_<scope>
//   - PlayerControl legacy slot: Local\Americas_PlayerControlV2_Lock_<scope> / Slot_<scope> (PCV2 v2)
//   - CameraFix legacy slot: Local\Americas_CameraFix_Lock_<scope> / Slot_<scope> (CFX1 v1)
// Plus first-tick GetModuleHandleW checks for PlayerControl.asi and CameraFix.asi.
class CoexistenceGuard {
public:
    using ModulePresentFn = bool (*)(const wchar_t* moduleName);

    CoexistenceGuard() = default;
    ~CoexistenceGuard() noexcept { release(); }

    CoexistenceGuard(const CoexistenceGuard&) = delete;
    CoexistenceGuard& operator=(const CoexistenceGuard&) = delete;

    // Claims Kuro's primary process slot and attempts legacy PlayerControl/CameraFix slot claims
    // unless the standalone DLL is already loaded. Returns false ONLY if another Kuro MDRenu copy
    // already owns this process.
    bool claimAtInit(uint64_t ownerTag,
                     const std::wstring& scopeName = {},
                     ModulePresentFn moduleCheck = nullptr) noexcept;

    // First-tick standalone module presence check (catches standalone ASIs loaded after Kuro).
    // Disables the affected integrated submodule(s) without disabling Kuro itself.
    void checkFirstTickModules(ModulePresentFn moduleCheck = nullptr) noexcept;

    void release() noexcept;

    bool isKuroOwner() const noexcept { return kuroGuard_.isOwner(); }

    bool playerControlEligible() const noexcept {
        return kuroGuard_.isOwner() && pcSlotOwned_ && !pcStandalonePresent_;
    }
    bool playerControlStandaloneConflict() const noexcept {
        return pcStandalonePresent_ || pcSlotConflict_;
    }
    const std::string& playerControlReason() const noexcept { return pcReason_; }

    bool cameraFixEligible() const noexcept {
        return kuroGuard_.isOwner() && cfSlotOwned_ && !cfStandalonePresent_;
    }
    bool cameraFixStandaloneConflict() const noexcept {
        return cfStandalonePresent_ || cfSlotConflict_;
    }
    const std::string& cameraFixReason() const noexcept { return cfReason_; }

    bool firstTickChecked() const noexcept { return firstTickChecked_; }

    pc2::LoaderGuard& pcGuard() noexcept { return pcGuard_; }
    cf::LoaderGuard&  cfGuard() noexcept { return cfGuard_; }

private:
    static bool defaultModulePresent(const wchar_t* moduleName) noexcept;

    mm::LoaderGuard  kuroGuard_{};
    pc2::LoaderGuard pcGuard_{};
    cf::LoaderGuard  cfGuard_{};

    bool pcSlotOwned_         = false;
    bool pcSlotConflict_      = false;
    bool pcStandalonePresent_ = false;
    bool cfSlotOwned_         = false;
    bool cfSlotConflict_      = false;
    bool cfStandalonePresent_ = false;
    bool firstTickChecked_    = false;

    std::string pcReason_{};
    std::string cfReason_{};
};

}  // namespace kuro
