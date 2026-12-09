#include "loader_guard.h"

#include <windows.h>

namespace mm {

namespace {

struct SharedSlot {
    uint64_t ownerTag;
    uint32_t active;
    uint32_t generation;
};

}  // namespace

bool LoaderGuard::tryClaim(uint64_t ownerTag, const std::wstring& scopeName) noexcept {
    release();

    const std::wstring suffix = scopeName.empty()
        ? (L"PID_" + std::to_wstring(GetCurrentProcessId()))
        : scopeName;
    const std::wstring mutexName = L"Local\\Americas_KuroMDRenu_Lock_" + suffix;
    const std::wstring mapName   = L"Local\\Americas_KuroMDRenu_Slot_" + suffix;

    HANDLE mtx = CreateMutexW(nullptr, FALSE, mutexName.c_str());
    if (!mtx) return false;

    const DWORD waitRes = WaitForSingleObject(mtx, 2000u);
    if (waitRes != WAIT_OBJECT_0 && waitRes != WAIT_ABANDONED) {
        CloseHandle(mtx);
        return false;
    }

    HANDLE map = CreateFileMappingW(
        INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0u,
        static_cast<DWORD>(sizeof(SharedSlot)), mapName.c_str());
    if (!map) {
        ReleaseMutex(mtx);
        CloseHandle(mtx);
        return false;
    }

    void* view = MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0u, 0u, sizeof(SharedSlot));
    if (!view) {
        CloseHandle(map);
        ReleaseMutex(mtx);
        CloseHandle(mtx);
        return false;
    }

    auto* slot = static_cast<SharedSlot*>(view);
    if (slot->active != 0u && slot->ownerTag != ownerTag) {
        activeOwnerTag_ = slot->ownerTag;
        generation_     = slot->generation;
        UnmapViewOfFile(view);
        CloseHandle(map);
        ReleaseMutex(mtx);
        CloseHandle(mtx);
        return false;
    }

    slot->ownerTag = ownerTag;
    slot->active   = 1u;
    slot->generation += 1u;

    mutexHandle_    = mtx;
    mappingHandle_  = map;
    mappingView_    = view;
    ownerTag_       = ownerTag;
    activeOwnerTag_ = ownerTag;
    generation_     = slot->generation;
    isOwner_        = true;

    ReleaseMutex(mtx);
    return true;
}

void LoaderGuard::release() noexcept {
    if (mutexHandle_ && mappingView_) {
        HANDLE mtx = static_cast<HANDLE>(mutexHandle_);
        const DWORD waitRes = WaitForSingleObject(mtx, 1000u);
        if (waitRes == WAIT_OBJECT_0 || waitRes == WAIT_ABANDONED) {
            auto* slot = static_cast<SharedSlot*>(mappingView_);
            if (isOwner_ && slot->ownerTag == ownerTag_) {
                slot->active   = 0u;
                slot->ownerTag = 0u;
            }
            ReleaseMutex(mtx);
        }
    }
    if (mappingView_) {
        UnmapViewOfFile(mappingView_);
        mappingView_ = nullptr;
    }
    if (mappingHandle_) {
        CloseHandle(static_cast<HANDLE>(mappingHandle_));
        mappingHandle_ = nullptr;
    }
    if (mutexHandle_) {
        CloseHandle(static_cast<HANDLE>(mutexHandle_));
        mutexHandle_ = nullptr;
    }
    ownerTag_       = 0u;
    activeOwnerTag_ = 0u;
    generation_     = 0u;
    isOwner_        = false;
}

}  // namespace mm
