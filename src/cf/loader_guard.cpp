#include "loader_guard.h"

#include <windows.h>

namespace cf {

namespace {

constexpr uint32_t kSlotMagic   = 0x43465831u;  // "CFX1"
constexpr uint32_t kSlotVersion = 1u;

struct SharedSlot {
    volatile LONG magic;
    volatile LONG version;
    volatile LONG active;
    volatile LONG generation;
    uint64_t      ownerTag;
};

std::wstring defaultScope() {
    return L"PID_" + std::to_wstring(GetCurrentProcessId());
}

}  // namespace

LoaderGuard::~LoaderGuard() {
    release();
}

bool LoaderGuard::tryClaim(uint64_t instanceTag, const std::wstring& scopeName) {
    if (isOwner_) return true;
    if (instanceTag == 0u) return false;

    const std::wstring scope     = scopeName.empty() ? defaultScope() : scopeName;
    const std::wstring mutexName = L"Local\\Americas_CameraFix_Lock_" + scope;
    const std::wstring mapName   = L"Local\\Americas_CameraFix_Slot_" + scope;

    HANDLE mtx = CreateMutexW(nullptr, FALSE, mutexName.c_str());
    if (!mtx) return false;

    const DWORD waitRes = WaitForSingleObject(mtx, 200u);
    if (waitRes != WAIT_OBJECT_0 && waitRes != WAIT_ABANDONED) {
        CloseHandle(mtx);
        return false;
    }

    HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                    0, sizeof(SharedSlot), mapName.c_str());
    if (!map) {
        ReleaseMutex(mtx);
        CloseHandle(mtx);
        return false;
    }

    auto* slot = static_cast<SharedSlot*>(
        MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedSlot)));
    if (!slot) {
        CloseHandle(map);
        ReleaseMutex(mtx);
        CloseHandle(mtx);
        return false;
    }

    if (static_cast<uint32_t>(slot->magic) != kSlotMagic ||
        static_cast<uint32_t>(slot->version) != kSlotVersion) {
        slot->magic      = static_cast<LONG>(kSlotMagic);
        slot->version    = static_cast<LONG>(kSlotVersion);
        slot->active     = 0;
        slot->generation = 0;
        slot->ownerTag   = 0u;
    }

    if (waitRes == WAIT_ABANDONED) {
        InterlockedExchange(&slot->active, 0);
        slot->ownerTag = 0u;
    }

    bool won = false;
    if (InterlockedCompareExchange(&slot->active, 1, 0) == 0) {
        slot->ownerTag      = instanceTag;
        const LONG gen      = InterlockedIncrement(&slot->generation);
        observedGeneration_ = static_cast<uint32_t>(gen);
        observedOwner_      = instanceTag;
        won                 = true;
    } else {
        observedOwner_      = slot->ownerTag;
        observedGeneration_ = static_cast<uint32_t>(slot->generation);
    }

    ReleaseMutex(mtx);

    if (won) {
        mutexHandle_   = mtx;
        mappingHandle_ = map;
        mappedView_    = slot;
        selfTag_       = instanceTag;
        isOwner_       = true;
        return true;
    }

    UnmapViewOfFile(slot);
    CloseHandle(map);
    CloseHandle(mtx);
    return false;
}

void LoaderGuard::release() noexcept {
    if (!mutexHandle_ && !mappingHandle_ && !mappedView_) {
        isOwner_ = false;
        return;
    }

    auto*  slot = static_cast<SharedSlot*>(mappedView_);
    HANDLE map  = static_cast<HANDLE>(mappingHandle_);
    HANDLE mtx  = static_cast<HANDLE>(mutexHandle_);

    if (isOwner_ && slot && static_cast<uint32_t>(slot->magic) == kSlotMagic &&
        slot->ownerTag == selfTag_) {
        slot->ownerTag = 0u;
        InterlockedExchange(&slot->active, 0);
    }

    if (slot) UnmapViewOfFile(slot);
    if (map) CloseHandle(map);
    if (mtx) CloseHandle(mtx);

    mutexHandle_   = nullptr;
    mappingHandle_ = nullptr;
    mappedView_    = nullptr;
    selfTag_       = 0u;
    isOwner_       = false;
}

}  // namespace cf
