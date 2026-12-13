#include "coexistence.h"

#include <windows.h>

namespace kuro {

bool CoexistenceGuard::defaultModulePresent(const wchar_t* moduleName) noexcept {
    if (!moduleName || moduleName[0] == L'\0') return false;
    return GetModuleHandleW(moduleName) != nullptr;
}

bool CoexistenceGuard::claimAtInit(uint64_t ownerTag,
                                   const std::wstring& scopeName,
                                   ModulePresentFn moduleCheck) noexcept {
    release();
    if (ownerTag == 0u) return false;

    const ModulePresentFn checkMod = moduleCheck ? moduleCheck : &defaultModulePresent;

    if (!kuroGuard_.tryClaim(ownerTag, scopeName)) {
        return false;
    }

    // Legacy PlayerControl slot (PCV2 v2): do not claim if standalone PlayerControl.asi is already mapped.
    if (checkMod(L"PlayerControl.asi")) {
        pcStandalonePresent_ = true;
        pcReason_            = "Standalone PlayerControl.asi detected; integrated PlayerControl disabled";
    } else if (pcGuard_.tryClaim(ownerTag, scopeName)) {
        pcSlotOwned_ = true;
        pcReason_.clear();
    } else {
        pcSlotConflict_ = true;
        pcReason_       = "PlayerControlV2 process slot held by another plugin; integrated PlayerControl disabled";
    }

    // Legacy CameraFix slot (CFX1 v1): do not claim if standalone CameraFix.asi is already mapped.
    if (checkMod(L"CameraFix.asi")) {
        cfStandalonePresent_ = true;
        cfReason_            = "Standalone CameraFix.asi detected; integrated No Forced Cam disabled";
    } else if (cfGuard_.tryClaim(ownerTag, scopeName)) {
        cfSlotOwned_ = true;
        cfReason_.clear();
    } else {
        cfSlotConflict_ = true;
        cfReason_       = "Legacy CameraFix process slot held by another plugin; integrated No Forced Cam disabled";
    }

    return true;
}

void CoexistenceGuard::checkFirstTickModules(ModulePresentFn moduleCheck) noexcept {
    if (firstTickChecked_) return;
    firstTickChecked_ = true;

    const ModulePresentFn checkMod = moduleCheck ? moduleCheck : &defaultModulePresent;

    if (checkMod(L"PlayerControl.asi")) {
        pcStandalonePresent_ = true;
        pcSlotOwned_ = false;
        pcGuard_.release();
        if (pcReason_.empty()) {
            pcReason_ = "Standalone PlayerControl.asi detected on first tick; integrated PlayerControl disabled";
        }
    }

    if (checkMod(L"CameraFix.asi")) {
        cfStandalonePresent_ = true;
        cfSlotOwned_ = false;
        cfGuard_.release();
        if (cfReason_.empty()) {
            cfReason_ = "Standalone CameraFix.asi detected on first tick; integrated No Forced Cam disabled";
        }
    }
}

void CoexistenceGuard::release() noexcept {
    cfGuard_.release();
    pcGuard_.release();
    kuroGuard_.release();

    pcSlotOwned_         = false;
    pcSlotConflict_      = false;
    pcStandalonePresent_ = false;
    cfSlotOwned_         = false;
    cfSlotConflict_      = false;
    cfStandalonePresent_ = false;
    firstTickChecked_    = false;
    pcReason_.clear();
    cfReason_.clear();
}

}  // namespace kuro
