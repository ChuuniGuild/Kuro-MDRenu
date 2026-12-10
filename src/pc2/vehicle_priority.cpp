#include "vehicle_priority.h"

#include <windows.h>

namespace pc2 {

namespace {

struct alignas(8) VehiclePrioritySlot {
    volatile LONG   magic;
    volatile LONG   version;
    volatile LONG   ownerActive;
    volatile LONG   flags;
    volatile LONG   activateVk;
    volatile LONG   ownerPid;
    volatile LONG64 heartbeatMs;
};

static_assert(sizeof(VehiclePrioritySlot) == 32, "VehiclePrioritySlot must be 32 bytes");
static_assert(alignof(VehiclePrioritySlot) == 8, "VehiclePrioritySlot must be 8-byte aligned");

std::wstring buildMappingName(const std::wstring& scopeName) {
    if (!scopeName.empty()) {
        return L"Local\\Americas_KuroVehiclePriority_" + scopeName;
    }
    return L"Local\\Americas_KuroVehiclePriority_PID_" + std::to_wstring(GetCurrentProcessId());
}

LONG sanitizeVk(int vk) noexcept {
    if (vk <= 0 || vk > 0xFE) return 0;
    return static_cast<LONG>(vk);
}

}  // namespace

bool VehiclePriorityPublisher::init(const std::wstring& scopeName) noexcept {
    if (mappedView_) return true;

    std::wstring name;
    try {
        name = buildMappingName(scopeName);
    } catch (...) {
        return false;
    }

    HANDLE map = CreateFileMappingW(
        INVALID_HANDLE_VALUE,
        nullptr,
        PAGE_READWRITE,
        0,
        sizeof(VehiclePrioritySlot),
        name.c_str());
    if (!map) {
        return false;
    }

    auto* slot = static_cast<VehiclePrioritySlot*>(
        MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(VehiclePrioritySlot)));
    if (!slot) {
        CloseHandle(map);
        return false;
    }

    InterlockedExchange(&slot->ownerActive, 0);
    InterlockedExchange(&slot->flags, 0);
    InterlockedExchange(&slot->activateVk, 0);
    InterlockedExchange(&slot->ownerPid, static_cast<LONG>(GetCurrentProcessId()));
    InterlockedExchange64(&slot->heartbeatMs, 0);
    InterlockedExchange(&slot->version, static_cast<LONG>(kVehiclePriorityVersion));
    InterlockedExchange(&slot->magic, static_cast<LONG>(kVehiclePriorityMagic));
    InterlockedExchange(&slot->ownerActive, 1);

    mappingHandle_ = map;
    mappedView_    = slot;
    return true;
}

void VehiclePriorityPublisher::publish(const VehiclePriorityState& state) noexcept {
    auto* slot = static_cast<VehiclePrioritySlot*>(mappedView_);
    if (!slot) return;

    uint32_t flags = 0u;
    if (state.vehicleArmed)  flags |= kPriorityFlagVehicleArmed;
    if (state.vehicleActive) flags |= kPriorityFlagVehicleActive;
    if (state.inVehicle)     flags |= kPriorityFlagInVehicle;

    InterlockedExchange(&slot->activateVk, state.vehicleArmed || state.vehicleActive ? sanitizeVk(state.activateVk) : 0);
    InterlockedExchange64(&slot->heartbeatMs, static_cast<LONG64>(state.heartbeatMs));
    InterlockedExchange(&slot->flags, static_cast<LONG>(flags));
    InterlockedExchange(&slot->ownerActive, 1);
}

void VehiclePriorityPublisher::clear() noexcept {
    auto* slot = static_cast<VehiclePrioritySlot*>(mappedView_);
    if (!slot) return;

    InterlockedExchange(&slot->flags, 0);
    InterlockedExchange(&slot->activateVk, 0);
}

void VehiclePriorityPublisher::shutdown() noexcept {
    auto* slot = static_cast<VehiclePrioritySlot*>(mappedView_);
    HANDLE map = static_cast<HANDLE>(mappingHandle_);

    if (slot) {
        InterlockedExchange(&slot->flags, 0);
        InterlockedExchange(&slot->activateVk, 0);
        InterlockedExchange64(&slot->heartbeatMs, 0);
        InterlockedExchange(&slot->ownerActive, 0);
        UnmapViewOfFile(slot);
    }
    if (map) {
        CloseHandle(map);
    }

    mappedView_    = nullptr;
    mappingHandle_ = nullptr;
}

bool VehiclePriorityReader::tryOpen(const std::wstring& scopeName) noexcept {
    if (mappedView_) return true;

    std::wstring name;
    try {
        name = buildMappingName(scopeName);
    } catch (...) {
        return false;
    }

    HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, name.c_str());
    if (!map) {
        return false;
    }

    const void* view = MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(VehiclePrioritySlot));
    if (!view) {
        CloseHandle(map);
        return false;
    }

    mappingHandle_ = map;
    mappedView_    = view;
    return true;
}

VehiclePrioritySnapshot VehiclePriorityReader::read(uint64_t nowMs, uint64_t staleMs) const noexcept {
    VehiclePrioritySnapshot out{};
    const auto* slot = static_cast<const VehiclePrioritySlot*>(mappedView_);
    if (!slot) return out;

    // Read-only view (FILE_MAP_READ): use aligned volatile loads + barrier (never LOCK CMPXCHG, which writes).
    const uint32_t magic       = static_cast<uint32_t>(slot->magic);
    const uint32_t version     = static_cast<uint32_t>(slot->version);
    const LONG     ownerActive = slot->ownerActive;
    MemoryBarrier();
    if (magic != kVehiclePriorityMagic || version != kVehiclePriorityVersion || ownerActive == 0) {
        return out;
    }

    const uint32_t ownerPid = static_cast<uint32_t>(slot->ownerPid);
    if (ownerPid != GetCurrentProcessId()) {
        return out;
    }

    const uint32_t flags = static_cast<uint32_t>(slot->flags);
    const int      vk    = static_cast<int>(slot->activateVk);
    const uint64_t hb    = static_cast<uint64_t>(slot->heartbeatMs);
    MemoryBarrier();
    if (slot->ownerActive == 0) {
        return out;
    }

    if (!isPriorityHeartbeatFresh(nowMs, hb, staleMs)) {
        return out;
    }

    out.alive         = true;
    out.vehicleArmed  = (flags & kPriorityFlagVehicleArmed) != 0u;
    out.vehicleActive = (flags & kPriorityFlagVehicleActive) != 0u;
    out.inVehicle     = (flags & kPriorityFlagInVehicle) != 0u;
    out.activateVk    = (vk > 0 && vk <= 0xFE) ? vk : 0;
    out.ownerPid      = ownerPid;
    out.heartbeatMs   = hb;
    return out;
}

void VehiclePriorityReader::close() noexcept {
    if (mappedView_) {
        UnmapViewOfFile(mappedView_);
        mappedView_ = nullptr;
    }
    if (mappingHandle_) {
        CloseHandle(static_cast<HANDLE>(mappingHandle_));
        mappingHandle_ = nullptr;
    }
}

}  // namespace pc2
