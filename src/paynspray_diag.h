#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "../sdk/vise/vise.h"
#include "vehicle_diag.h"

namespace kuro {

// Pure C ABI mirror of VISE v0.5.0 core/include/vise/native_tracer.hpp.
// Resolved dynamically via GetModuleHandleW(L"vise_core.dll") so Kuro retains zero static vise_core.dll imports.
inline constexpr uint32_t kViseNativeTracerApiVersion = 1u;
inline constexpr uint32_t kViseNativeTraceFormatLog   = 0u;
inline constexpr uint32_t kViseNativeTraceFormatJsonl = 1u;

struct ViseNativeTraceEventV1 {
    uint64_t seq;
    uint64_t timestamp_us;
    uint64_t hash;
    uint32_t source;
    uint32_t arg_count;
    uint64_t args[4];
    uint64_t result;
    uint32_t is_unnamed;
    char     name[96];
};

struct ViseNativeTraceSummaryV1 {
    uint64_t hash;
    uint64_t hit_count;
    uint32_t arg_count;
    uint32_t is_unnamed;
    uint64_t last_args[4];
    uint64_t last_result;
    char     name[96];
};

struct ViseNativeTraceStatsV1 {
    uint64_t total_hits;
    uint64_t unique_hashes;
    uint64_t recorded_events;
    uint64_t retained_events;
    uint32_t enabled;
    uint32_t game_hook_active;
};

struct ViseNativeTracerApiV1 {
    uint32_t size;
    uint32_t version;
    void*    ctx;
    uint32_t(VISE_CALL* is_enabled)(void*);
    void(VISE_CALL* set_enabled)(void*, uint32_t);
    void(VISE_CALL* set_flags)(void*, uint32_t unnamed_only, uint32_t trace_game,
                               uint32_t trace_mods, uint32_t deduplicate_ms);
    vise_status_t(VISE_CALL* add_allow)(void*, uint64_t);
    vise_status_t(VISE_CALL* add_block)(void*, uint64_t);
    void(VISE_CALL* clear_filters)(void*);
    void(VISE_CALL* clear_records)(void*);
    void(VISE_CALL* stats)(void*, ViseNativeTraceStatsV1*);
    uint32_t(VISE_CALL* snapshot_recent)(void*, ViseNativeTraceEventV1*, uint32_t);
    uint32_t(VISE_CALL* snapshot_summary)(void*, ViseNativeTraceSummaryV1*, uint32_t);
    vise_status_t(VISE_CALL* dump_to_file)(void*, const char* utf8_path, uint32_t format);
    void(VISE_CALL* record_event)(void*, const ViseNativeTraceEventV1*);
};

bool queryViseNativeTracerBridge(ViseNativeTracerApiV1& out) noexcept;

// Human-readable labels for known Americas 1.0.2.1 vehicle-storage slot, item, and inventory reason hashes.
const char* labelKnownVehicleHash(uint32_t hash) noexcept;
const char* labelKnownVehicleModel64(uint64_t modelHash) noexcept;
bool        isVehicleStorageSlotHash(uint32_t slotHash) noexcept;

// Read-only engine-level events observed during a Pay 'n' Spray / workshop registration session.
enum class PaynSprayEventKind : uint8_t {
    InvAddOpInit      = 1u,  // 0x02EBA520: itemHash, qty, parentGuid, slotHash, reason, txGuid
    InvTxSubmit       = 2u,  // 0x00DAABA0: inv, outTxId
    InvRemoveWrapper  = 3u,  // 0x02EC0D10: inv, node, itemHash, slotHash, reason, outTxId
    InvRemoveWorker   = 4u,  // 0x01794D60: inv, node, itemHash, slotHash, filterId, reason, outTxId
    KeysSetEntitled   = 5u,  // 0x00767D60: keysObj, entityId, flagsBefore, flagsAfter
    VehModelFromItem  = 6u,  // 0x04AAAD00: itemKey -> 64-bit modelHash
    VehModelSlotItems = 7u,  // 0x04AAAB00: keyHash, slotHash -> ret(bool), count, first 4 item hashes
    ItemFitsSlot      = 8u,  // 0x0333A220: itemHash, vehicle slotHash, optDef -> fits(bool)
    VehInvKeyReader   = 9u,  // 0x04AB3520: vehHandle16 -> CVehicleInventoryComponent +0x2E0 live key
    KeysDeferredJob   = 10u, // 0x02093BB0: deferred keys entitlement job (objPtr, entityId, flags, ret)
    TreeAddEntry      = 11u, // 0x01113190: vehicle/item tree-add entry (outOpRec, srcDesc, defOrArg3, txCtx)
    TreeAddRecurse    = 12u, // 0x02EB6790: recursive tree-add worker (childDesc58, parentGuid16, arg3, reason, optDef, txCtx)
    TreeAddValidate   = 13u, // 0x02EB65C0: per-line tree-add validator (opRec, optDef, txCtx -> ok)
};

struct PaynSprayEvent {
    uint64_t          timestampMs  = 0u;
    PaynSprayEventKind kind        = PaynSprayEventKind::InvAddOpInit;
    uint32_t          callerRva    = 0u;
    uint32_t          itemHash     = 0u;
    uint32_t          slotHash     = 0u;
    uint32_t          reason       = 0u;
    uint32_t          txIdOrFilter = 0u;
    uint64_t          quantity     = 0u;
    uint64_t          guidLo       = 0u;
    uint64_t          guidHi       = 0u;
    uint64_t          objPtr       = 0u;
    uint32_t          entityId     = 0u;
    uint32_t          flagsBefore  = 0u;
    uint32_t          flagsAfter   = 0u;
};

// Lock-free multi-producer ring for detour callbacks (zero heap allocations, zero locks).
template <std::size_t Capacity>
class PaynSprayEventRing {
public:
    static_assert((Capacity & (Capacity - 1u)) == 0u, "Capacity must be a power of two");

    void clear() noexcept {
        writeIdx_.store(0u, std::memory_order_release);
        dropped_.store(0u, std::memory_order_release);
        for (auto& s : slots_) {
            s.ready.store(false, std::memory_order_release);
        }
    }

    void push(const PaynSprayEvent& ev) noexcept {
        const uint64_t idx = writeIdx_.fetch_add(1u, std::memory_order_acq_rel);
        if (idx >= Capacity) {
            dropped_.fetch_add(1u, std::memory_order_relaxed);
            return;
        }
        slots_[idx].ev = ev;
        slots_[idx].ready.store(true, std::memory_order_release);
    }

    std::vector<PaynSprayEvent> snapshot(uint64_t& droppedOut) const {
        droppedOut = dropped_.load(std::memory_order_acquire);
        const uint64_t written = writeIdx_.load(std::memory_order_acquire);
        const std::size_t count = static_cast<std::size_t>((written < Capacity) ? written : Capacity);
        std::vector<PaynSprayEvent> out;
        out.reserve(count);
        for (std::size_t i = 0u; i < count; ++i) {
            if (slots_[i].ready.load(std::memory_order_acquire)) {
                out.push_back(slots_[i].ev);
            }
        }
        return out;
    }

    uint64_t totalCount() const noexcept {
        return writeIdx_.load(std::memory_order_acquire);
    }

private:
    struct Slot {
        std::atomic<bool> ready{false};
        PaynSprayEvent    ev{};
    };

    Slot                  slots_[Capacity]{};
    std::atomic<uint64_t> writeIdx_{0u};
    std::atomic<uint64_t> dropped_{0u};
};

// Non-blocking, fail-open consecutive-duplicate coalescer for up to 3x64-bit tuple identity.
// Never blocks or spins inside detour callbacks: if another thread concurrently holds the
// brief snapshot slot, shouldRecord() marks dirty and fails OPEN (returns true) so a distinct
// concurrent event can never be suppressed by a torn cross-field comparison.
class ConsecutiveTupleCoalescer {
public:
    void reset() noexcept {
        while (busy_.exchange(true, std::memory_order_acquire)) {}
        dirty_.store(false, std::memory_order_relaxed);
        hasLast_ = false;
        lastA_   = 0u;
        lastB_   = 0u;
        lastC_   = 0u;
        busy_.store(false, std::memory_order_release);
    }

    bool shouldRecord(uint64_t a, uint64_t b, uint64_t c = 0u) noexcept {
        if (busy_.exchange(true, std::memory_order_acquire)) {
            dirty_.store(true, std::memory_order_release);
            return true;
        }
        const bool wasDirty = dirty_.exchange(false, std::memory_order_acq_rel);
        bool record = true;
        if (!wasDirty && hasLast_ && lastA_ == a && lastB_ == b && lastC_ == c) {
            record = false;
        } else {
            hasLast_ = true;
            lastA_   = a;
            lastB_   = b;
            lastC_   = c;
        }
        busy_.store(false, std::memory_order_release);
        return record;
    }

private:
    std::atomic<bool> busy_{false};
    std::atomic<bool> dirty_{false};
    bool              hasLast_ = false;
    uint64_t          lastA_   = 0u;
    uint64_t          lastB_   = 0u;
    uint64_t          lastC_   = 0u;
};

inline constexpr uint32_t kPaynSprayObserverMaxDurationMs = 180000u;  // 3-minute safety auto-stop
inline constexpr std::size_t kPaynSprayDefSampleBytes     = 96u;      // 0x60 bytes of optDef and [optDef] body

struct PaynSprayDefSample {
    bool                                         valid       = false;
    uint32_t                                     itemKey     = 0u;
    uint32_t                                     slotHash    = 0u;
    uint64_t                                     defPtr      = 0u;
    uint64_t                                     bodyPtr     = 0u;
    std::array<uint8_t, kPaynSprayDefSampleBytes> defBytes{};
    bool                                         bodyValid   = false;
    std::array<uint8_t, kPaynSprayDefSampleBytes> bodyBytes{};
};

struct PaynSprayCaptureReport {
    uint64_t                    startedAtMs         = 0u;
    uint64_t                    stoppedAtMs         = 0u;
    uint16_t                    hostAbiMajor        = 1u;
    uint16_t                    hostAbiMinor        = 1u;
    uint32_t                    hooksInstalled      = 0u;
    uint32_t                    hooksTotal          = 5u;
    bool                        viseTracerAvailable = false;
    bool                        viseTracerGameHook  = false;
    uint64_t                    viseTracerHits      = 0u;
    uint64_t                    viseTracerUnique    = 0u;
    std::string                 viseTracerJsonlFile{};
    uint64_t                    droppedEvents       = 0u;
    bool                        drainIncomplete     = false;
    std::vector<PaynSprayEvent> events{};
    PaynSprayDefSample          defSample{};
    bool                        hasBeforeSnap       = false;
    VehicleInfoSnapshot         beforeSnap{};
    bool                        hasAfterSnap        = false;
    VehicleInfoSnapshot         afterSnap{};
};

std::string formatPaynSprayReport(const PaynSprayCaptureReport& report);

bool writePaynSprayReportFile(const std::filesystem::path& pluginDir,
                              const PaynSprayCaptureReport& report,
                              std::string& filenameOut);

}  // namespace kuro
