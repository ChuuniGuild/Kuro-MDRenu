#include "loader_guard.h"

#include <windows.h>
#include <fstream>

namespace pc2 {

namespace {

constexpr uint32_t kSlotMagic      = 0x50435632u;  // "PCV2"
constexpr uint32_t kSlotVersion    = 2u;
constexpr uint32_t kHandoffMagic   = 0x50434832u;  // "PCH2"
constexpr uint32_t kHandoffVersion = 1u;

struct SharedOwnerSlot {
    volatile LONG magic;
    volatile LONG version;
    volatile LONG active;      // 0 = free, 1 = claimed
    volatile LONG generation;
    uint64_t      ownerTag;
    volatile LONG hasHandoff;
    ReloadHandoff handoff;
};

struct HandoffDiskBlob {
    uint32_t      magic;
    uint32_t      version;
    DWORD         pid;
    ReloadHandoff state;
};

std::wstring defaultScopeName() {
    return L"PID_" + std::to_wstring(GetCurrentProcessId());
}

}  // namespace

LoaderGuard::~LoaderGuard() {
    release();
}

std::wstring LoaderGuard::handoffFilePath() const {
    wchar_t tmpDir[MAX_PATH]{};
    const DWORD n = GetTempPathW(MAX_PATH, tmpDir);
    std::wstring base = (n > 0 && n < MAX_PATH) ? std::wstring(tmpDir, n) : std::wstring(L".\\");
    return base + L"PlayerControlV2_handoff_" + scopeName_ + L".bin";
}

bool LoaderGuard::tryClaim(uint64_t instanceTag, const std::wstring& scopeName) {
    if (isOwner_) return true;
    if (instanceTag == 0) return false;

    const std::wstring scope     = scopeName.empty() ? defaultScopeName() : scopeName;
    const std::wstring mutexName = L"Local\\Americas_PlayerControlV2_Lock_" + scope;
    const std::wstring mapName   = L"Local\\Americas_PlayerControlV2_Slot_" + scope;

    // Fail closed if kernel primitives cannot be created — never allow unguarded duplicate runs.
    HANDLE mtx = CreateMutexW(nullptr, FALSE, mutexName.c_str());
    if (!mtx) {
        return false;
    }

    const DWORD waitRes = WaitForSingleObject(mtx, 200);
    if (waitRes != WAIT_OBJECT_0 && waitRes != WAIT_ABANDONED) {
        CloseHandle(mtx);
        return false;
    }

    HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                    0, sizeof(SharedOwnerSlot), mapName.c_str());
    if (!map) {
        ReleaseMutex(mtx);
        CloseHandle(mtx);
        return false;
    }

    auto* slot = static_cast<SharedOwnerSlot*>(
        MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedOwnerSlot)));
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
        slot->ownerTag   = 0;
        slot->hasHandoff = 0;
        slot->handoff    = {};
    }

    if (waitRes == WAIT_ABANDONED) {
        InterlockedExchange(&slot->active, 0);
        slot->ownerTag = 0;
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
        mutexHandle_      = mtx;
        mappingHandle_    = map;
        mappedView_       = slot;
        scopeName_        = scope;
        selfTag_          = instanceTag;
        isOwner_          = true;
        hasLastPublished_ = false;
        lastPublished_    = {};
        return true;
    }

    UnmapViewOfFile(slot);
    CloseHandle(map);
    CloseHandle(mtx);
    return false;
}

bool LoaderGuard::takePendingHandoff(ReloadHandoff& out) {
    out = {};
    if (!isOwner_ || !mappedView_) return false;

    bool found = false;
    auto* slot = static_cast<SharedOwnerSlot*>(mappedView_);
    if (InterlockedExchange(&slot->hasHandoff, 0) != 0) {
        out           = slot->handoff;
        slot->handoff = {};
        found         = !out.empty();
    }

    // Also check per-PID temp blob (survives non-overlapping FreeLibrary -> LoadLibraryExW reloads).
    const std::wstring path = handoffFilePath();
    HandoffDiskBlob blob{};
    {
        std::ifstream in(path, std::ios::binary);
        if (in && in.read(reinterpret_cast<char*>(&blob), sizeof(blob))) {
            if (!found &&
                blob.magic == kHandoffMagic &&
                blob.version == kHandoffVersion &&
                blob.pid == GetCurrentProcessId() &&
                !blob.state.empty()) {
                out   = blob.state;
                found = true;
            }
        }
    }
    DeleteFileW(path.c_str());
    return found;
}

void LoaderGuard::publishHandoff(const ReloadHandoff& state) {
    if (!isOwner_ || !mappedView_) return;
    if (hasLastPublished_ && state == lastPublished_) return;

    lastPublished_    = state;
    hasLastPublished_ = true;

    auto* slot = static_cast<SharedOwnerSlot*>(mappedView_);
    const bool any = !state.empty();
    slot->handoff = state;
    InterlockedExchange(&slot->hasHandoff, any ? 1 : 0);

    const std::wstring path = handoffFilePath();
    if (!any) {
        DeleteFileW(path.c_str());
        return;
    }

    HandoffDiskBlob blob{};
    blob.magic   = kHandoffMagic;
    blob.version = kHandoffVersion;
    blob.pid     = GetCurrentProcessId();
    blob.state   = state;

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (out) {
        out.write(reinterpret_cast<const char*>(&blob), sizeof(blob));
    }
}

void LoaderGuard::release() {
    releaseFromDetach();
}

void LoaderGuard::releaseFromDetach() {
    if (!mutexHandle_ && !mappingHandle_ && !mappedView_) {
        isOwner_ = false;
        return;
    }

    auto*  slot = static_cast<SharedOwnerSlot*>(mappedView_);
    HANDLE map  = static_cast<HANDLE>(mappingHandle_);
    HANDLE mtx  = static_cast<HANDLE>(mutexHandle_);

    // Lock-free atomic ownership clear: safe under the Windows DllMain loader lock.
    // Intentionally preserves handoff state so the next hot-reloaded owner can clean up leftovers.
    if (isOwner_ && slot && static_cast<uint32_t>(slot->magic) == kSlotMagic &&
        slot->ownerTag == selfTag_) {
        slot->ownerTag = 0;
        InterlockedExchange(&slot->active, 0);
    }

    if (slot) UnmapViewOfFile(slot);
    if (map) CloseHandle(map);
    if (mtx) CloseHandle(mtx);

    mutexHandle_      = nullptr;
    mappingHandle_    = nullptr;
    mappedView_       = nullptr;
    selfTag_          = 0;
    isOwner_          = false;
    hasLastPublished_ = false;
}

}  // namespace pc2
