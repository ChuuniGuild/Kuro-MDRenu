#pragma once

#include <cstdint>
#include <string>

namespace pc2 {

// Per-PID shared-memory vehicle input priority contract between Kuro MDRenu (PlayerControl)
// and separate input plugins (such as vise-ctx).
//   Named section: L"Local\\Americas_KuroVehiclePriority_" + scope (default: L"PID_<pid>")
//   Zero cross-DLL imports; safe when either plugin is absent, disabled, or unloaded.
inline constexpr uint32_t kVehiclePriorityMagic   = 0x4B565031u;  // "KVP1"
inline constexpr uint32_t kVehiclePriorityVersion = 1u;
inline constexpr uint64_t kVehiclePriorityStaleMs = 1500u;

inline constexpr uint32_t kPriorityFlagVehicleArmed  = 1u << 0;  // PC enabled, vehicleEnabled, menu closed, eligible, live natives
inline constexpr uint32_t kPriorityFlagVehicleActive = 1u << 1;  // VehicleController is actively controlling a vehicle
inline constexpr uint32_t kPriorityFlagInVehicle     = 1u << 2;  // PlayerControl observed ped in/using a vehicle this tick

struct VehiclePriorityState {
    bool     vehicleArmed  = false;
    bool     vehicleActive = false;
    bool     inVehicle     = false;
    int      activateVk    = 0;
    uint64_t heartbeatMs   = 0u;
};

struct VehiclePrioritySnapshot {
    bool     alive         = false;
    bool     vehicleArmed  = false;
    bool     vehicleActive = false;
    bool     inVehicle     = false;
    int      activateVk    = 0;
    uint32_t ownerPid      = 0u;
    uint64_t heartbeatMs   = 0u;
};

// Pure freshness predicate matching external readers (tolerates minor cross-thread clock ordering).
inline constexpr bool isPriorityHeartbeatFresh(uint64_t nowMs,
                                               uint64_t heartbeatMs,
                                               uint64_t staleMs = kVehiclePriorityStaleMs) noexcept {
    if (heartbeatMs == 0u) return false;
    if (nowMs >= heartbeatMs) {
        return (nowMs - heartbeatMs) <= staleMs;
    }
    return (heartbeatMs - nowMs) <= 5000u;
}

// Publishes Kuro's live vehicle priority state into the per-PID shared section.
// Fails soft (no-op) if kernel mapping cannot be created; clears atomically on clear()/shutdown().
class VehiclePriorityPublisher {
public:
    VehiclePriorityPublisher() = default;
    ~VehiclePriorityPublisher() noexcept { shutdown(); }

    VehiclePriorityPublisher(const VehiclePriorityPublisher&) = delete;
    VehiclePriorityPublisher& operator=(const VehiclePriorityPublisher&) = delete;

    // Optional explicit scopeName is for deterministic offline unit tests; production uses PID_<pid>.
    bool init(const std::wstring& scopeName = {}) noexcept;

    void publish(const VehiclePriorityState& state) noexcept;
    void clear() noexcept;
    void shutdown() noexcept;

    bool active() const noexcept { return mappedView_ != nullptr; }

private:
    void* mappingHandle_ = nullptr;
    void* mappedView_    = nullptr;
};

// Read-only observer for offline tests (mirrors external plugin read semantics without creating the section).
class VehiclePriorityReader {
public:
    VehiclePriorityReader() = default;
    ~VehiclePriorityReader() noexcept { close(); }

    VehiclePriorityReader(const VehiclePriorityReader&) = delete;
    VehiclePriorityReader& operator=(const VehiclePriorityReader&) = delete;

    bool tryOpen(const std::wstring& scopeName = {}) noexcept;
    VehiclePrioritySnapshot read(uint64_t nowMs, uint64_t staleMs = kVehiclePriorityStaleMs) const noexcept;
    void close() noexcept;

    bool isOpen() const noexcept { return mappedView_ != nullptr; }

private:
    void* mappingHandle_ = nullptr;
    const void* mappedView_ = nullptr;
};

}  // namespace pc2
