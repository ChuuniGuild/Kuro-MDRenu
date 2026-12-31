// kerosene_vmods.cpp -- Kerosene 0.14.0 1:1 vehicle mod component reader & kit-free part adder.
// Ported from ACDevkit/Kerosene src/vehmods.cpp and src/vehpresets.cpp (MIT License).
#include "kerosene_vmods.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstring>

namespace kuro::saved_veh {

namespace {

constexpr uint32_t kExpectedPeTimestamp = 1794606036u;
constexpr uint32_t kExpectedImageSize   = 0x0B06D000u;

constexpr uint8_t kAddPartSig[22] = {
    0x41u, 0x57u, 0x41u, 0x56u, 0x41u, 0x55u, 0x41u, 0x54u, 0x56u, 0x57u, 0x55u, 0x53u,
    0x48u, 0x81u, 0xECu, 0x58u, 0x04u, 0x00u, 0x00u, 0x48u, 0x89u, 0xCEu,
};

using ResolveFn   = uint64_t(__fastcall*)(const void*);
using CompFn      = uint64_t(__fastcall*)(uint32_t);
using PartGetFn   = void(__fastcall*)(uint32_t*, uint32_t, uint32_t);
using AddPartFn   = void(__fastcall*)(uint64_t, uint64_t, uint32_t, uint8_t);
using SlotListFn  = void(__fastcall*)(uint32_t, void*);
using ListFreeFn  = void(__fastcall*)(uint64_t);

struct GameListPod {
    uint32_t capacity;
    uint32_t count;
    uint64_t data;
    uint64_t spare[2];
};

bool pointerLike(uint64_t p) noexcept {
    return p >= 0x10000ull && (p >> 47u) == 0u;
}

bool readable(uint64_t p, std::size_t n) noexcept {
    if (p < 0x10000ull || n == 0u || p + n < p) return false;
    MEMORY_BASIC_INFORMATION mi{};
    for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000ull) {
        if (!VirtualQuery(reinterpret_cast<const void*>(q), &mi, sizeof(mi)) ||
            mi.State != MEM_COMMIT ||
            (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0u ||
            (mi.Protect & 0xEEu) == 0u) {
            return false;
        }
    }
    return true;
}

bool peek(uint64_t p, void* out, std::size_t n) noexcept {
    if (!readable(p, n)) return false;
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(p), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool executable(uint64_t base, uint32_t rva) noexcept {
    MEMORY_BASIC_INFORMATION mi{};
    return VirtualQuery(reinterpret_cast<const void*>(base + rva), &mi, sizeof(mi)) != 0 &&
           mi.State == MEM_COMMIT &&
           (mi.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0u;
}

bool checkTargetBase(const mm::TargetImageMatch& target, uint64_t& baseOut) noexcept {
    baseOut = 0u;
    if (!mm::isValidatedTargetImage(target)) return false;
    const uint64_t base = static_cast<uint64_t>(target.imageBase);
    uint32_t pe = 0u, stamp = 0u, imgSize = 0u;
    if (!peek(base + 0x3Cu, &pe, 4u) || pe < 0x40u || pe > 0x1000u ||
        !peek(base + pe + 8u, &stamp, 4u) || !peek(base + pe + 0x50u, &imgSize, 4u)) {
        return false;
    }
    if (stamp != kExpectedPeTimestamp || imgSize != target.sizeOfImage) return false;
    for (uint32_t rva : {kRvaVModEntityResolve, kRvaVModVehicleResolve, kRvaVModComp,
                         kRvaVModCompC1E, kRvaVModPartGet}) {
        if (!executable(base, rva)) return false;
    }
    baseOut = base;
    return true;
}

uint64_t guardedResolve(uint64_t base, uint32_t rva, uint64_t lo, uint64_t hi) noexcept {
    alignas(16) uint64_t guid[2] = {lo, hi};
    __try {
        return reinterpret_cast<ResolveFn>(base + rva)(guid);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0u;
    }
}

uint64_t guardedComp(uint64_t base, uint32_t rva, uint32_t ecs) noexcept {
    __try {
        return reinterpret_cast<CompFn>(base + rva)(ecs);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0u;
    }
}

bool guardedPartGet(uint64_t base, uint32_t ecs, uint32_t slotHash, uint32_t* out) noexcept {
    *out = 0u;
    __try {
        reinterpret_cast<PartGetFn>(base + kRvaVModPartGet)(out, ecs, slotHash);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out = 0u;
        return false;
    }
}

int guardedParts(uint64_t compC1E, uint64_t* defs, uint32_t* hashes, int cap) noexcept {
    __try {
        const uint32_t n   = *reinterpret_cast<const uint32_t*>(compC1E + 0x304u);
        const uint64_t arr = *reinterpret_cast<const uint64_t*>(compC1E + 0x308u);
        if (n > static_cast<uint32_t>(cap) || (n != 0u && !pointerLike(arr))) return -1;
        for (uint32_t i = 0u; i < n; ++i) {
            const uint64_t d = reinterpret_cast<const uint64_t*>(arr)[i];
            if (!pointerLike(d)) return -1;
            defs[i]   = d;
            hashes[i] = *reinterpret_cast<const uint32_t*>(d + 0x20u);
        }
        return static_cast<int>(n);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

int guardedSlotList(uint64_t base, uint32_t ecs, uint32_t* out, int cap) noexcept {
    GameListPod l{};
    __try {
        reinterpret_cast<SlotListFn>(base + kRvaVModSlotList)(ecs, &l);
        int n = 0;
        if (l.count != 0u && pointerLike(l.data)) {
            n = static_cast<int>(l.count < static_cast<uint32_t>(cap) ? l.count : static_cast<uint32_t>(cap));
            for (int i = 0; i < n; ++i) {
                out[i] = reinterpret_cast<const uint32_t*>(l.data)[i];
            }
        }
        if (l.data != 0u) {
            reinterpret_cast<ListFreeFn>(base + kRvaVModListFree)(l.data);
        }
        return n;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool guardedFindItems(uint64_t base, const uint32_t* hashes, int count, uint64_t* outDefs) noexcept {
    __try {
        const uint64_t cat = *reinterpret_cast<const uint64_t*>(base + kRvaVModItemCatalog);
        const uint64_t db  = *reinterpret_cast<const uint64_t*>(base + kRvaVModItemDbBase);
        if (!pointerLike(cat) || !pointerLike(db)) return false;
        const uint32_t total     = *reinterpret_cast<const uint32_t*>(cat + 0x14u);
        const uint64_t offsetsAt = *reinterpret_cast<const uint64_t*>(cat + 0x18u);
        if (total == 0u || total > 262144u || !pointerLike(offsetsAt)) return false;
        const auto* offsets = reinterpret_cast<const uint32_t*>(offsetsAt);
        for (uint32_t i = 0u; i < total; ++i) {
            const uint32_t off = offsets[i];
            if (off == 0u) continue;
            const auto* e = reinterpret_cast<const uint8_t*>(db + off);
            if (e[0x19] != 1u) continue;
            const uint32_t h = *reinterpret_cast<const uint32_t*>(e + 0x20u);
            for (int k = 0; k < count; ++k) {
                if (h == hashes[k] && outDefs[k] == 0u) outDefs[k] = db + off;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool guardedAddPart(uint64_t base, uint64_t compC1E, uint64_t defPtr) noexcept {
    __try {
        reinterpret_cast<AddPartFn>(base + kRvaVModAddPart)(compC1E, defPtr, 0u, 1u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Bodyless police presets (Kerosene src/vehpresets.cpp): Stockade & Tempesta police kits
// omit body parts from the preset, so we keep plain-kit body parts on applyKeepingBody.
constexpr uint32_t kBodylessPresets[3] = {0x526BC3A0u, 0x6459677Bu, 0x691E2C3Bu};
struct KeepBodyEntry {
    uint32_t preset;
    uint32_t items[11];
};
constexpr KeepBodyEntry kKeepBodyEntries[3] = {
    {0x526BC3A0u, {0xD4F4F125u, 0x88201601u, 0xF4E59FE4u, 0x44FD5428u, 0x41158B4Cu, 0x720D918Du,
                   0xF53E76ADu, 0xBE101AADu, 0xE2FFD230u, 0x004DED54u, 0x7633AF9Du}},
    {0x6459677Bu, {0xD4F4F125u, 0x88201601u, 0xF4E59FE4u, 0x44FD5428u, 0x41158B4Cu, 0x720D918Du,
                   0xF53E76ADu, 0xBE101AADu, 0xE2FFD230u, 0x004DED54u, 0x7633AF9Du}},
    {0x691E2C3Bu, {0x5CB36189u, 0xF4594156u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u}},
};

bool g_slotListFaulted = false;
int  g_addPartSigState = 0;  // 0 unchecked, 1 ok, -1 bad/faulted

}  // namespace

bool vmodsAvailable(const mm::TargetImageMatch& target) noexcept {
    uint64_t base = 0u;
    return checkTargetBase(target, base);
}

bool vmodsInspect(const mm::TargetImageMatch& target, const EntityHandle16& veh, VModInfo& out) noexcept {
    out = {};
    uint64_t base = 0u;
    if (!veh.valid() || !checkTargetBase(target, base)) return false;
    out.entity  = guardedResolve(base, kRvaVModEntityResolve, veh.lo, veh.hi);
    out.vehicle = guardedResolve(base, kRvaVModVehicleResolve, veh.lo, veh.hi);
    const uint64_t at = out.vehicle != 0u ? out.vehicle : out.entity;
    uint32_t ecs = 0u;
    if (at != 0u && peek(at + 0x9Cu, &ecs, 4u)) out.ecs = ecs;
    if (out.ecs != 0u) {
        out.comp    = guardedComp(base, kRvaVModComp, out.ecs);
        out.compC1E = guardedComp(base, kRvaVModCompC1E, out.ecs);
    }
    return out.ecs != 0u;
}

bool vmodsReadSlot(const mm::TargetImageMatch& target, const VModInfo& info, uint32_t slotHash, uint32_t& outItem) noexcept {
    outItem = 0u;
    uint64_t base = 0u;
    if (info.ecs == 0u || info.comp == 0u || !checkTargetBase(target, base)) return false;
    return guardedPartGet(base, info.ecs, slotHash, &outItem);
}

uint32_t vmodsReadKit(const mm::TargetImageMatch& target, const VModInfo& info) noexcept {
    uint64_t base = 0u;
    const uint64_t c = info.compC1E != 0u ? info.compC1E : info.comp;
    uint32_t k = 0u;
    if (c == 0u || !checkTargetBase(target, base) || !peek(c + 0x2E0u, &k, 4u)) return 0u;
    return k;
}

bool vmodsReadSlotList(const mm::TargetImageMatch& target, const VModInfo& info, std::vector<uint32_t>& outSlots) {
    outSlots.clear();
    uint64_t base = 0u;
    if (g_slotListFaulted || info.ecs == 0u || !checkTargetBase(target, base)) return false;
    if (!executable(base, kRvaVModSlotList) || !executable(base, kRvaVModListFree)) return false;
    constexpr int kCap = 512;
    uint32_t buf[kCap]{};
    const int n = guardedSlotList(base, info.ecs, buf, kCap);
    if (n < 0) {
        g_slotListFaulted = true;
        return false;
    }
    outSlots.assign(buf, buf + n);
    return true;
}

bool vmodsReadParts(const mm::TargetImageMatch& target, const VModInfo& info, std::vector<VModPart>& outParts) {
    outParts.clear();
    uint64_t base = 0u;
    if (info.compC1E == 0u || !checkTargetBase(target, base)) return false;
    constexpr int kCap = 1024;
    std::vector<uint64_t> defs(kCap);
    std::vector<uint32_t> hashes(kCap);
    const int n = guardedParts(info.compC1E, defs.data(), hashes.data(), kCap);
    if (n < 0) return false;
    outParts.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        if (hashes[static_cast<std::size_t>(i)] != 0u) {
            outParts.push_back({defs[static_cast<std::size_t>(i)], hashes[static_cast<std::size_t>(i)]});
        }
    }
    return true;
}

bool vmodsFindItems(const mm::TargetImageMatch& target, const uint32_t* hashes, int count, uint64_t* outDefs) noexcept {
    if (!hashes || !outDefs || count <= 0) return false;
    for (int k = 0; k < count; ++k) outDefs[k] = 0u;
    uint64_t base = 0u;
    if (!checkTargetBase(target, base)) return false;
    return guardedFindItems(base, hashes, count, outDefs);
}

bool vmodsAddPart(const mm::TargetImageMatch& target, const VModInfo& info, uint64_t defPtr) noexcept {
    uint64_t base = 0u;
    if (info.compC1E == 0u || defPtr == 0u || !checkTargetBase(target, base)) return false;
    if (g_addPartSigState == 0) {
        uint8_t got[sizeof(kAddPartSig)]{};
        g_addPartSigState =
            (peek(base + kRvaVModAddPart, got, sizeof(got)) &&
             std::memcmp(got, kAddPartSig, sizeof(got)) == 0)
                ? 1
                : -1;
    }
    if (g_addPartSigState < 0) return false;
    if (!guardedAddPart(base, info.compC1E, defPtr)) {
        g_addPartSigState = -1;
        return false;
    }
    return true;
}

bool isBodylessPreset(uint32_t presetHash) noexcept {
    return std::binary_search(std::begin(kBodylessPresets), std::end(kBodylessPresets), presetHash);
}

bool shouldKeepBodyPart(uint32_t presetHash, uint32_t itemHash) noexcept {
    if (itemHash == 0u) return false;
    for (const KeepBodyEntry& e : kKeepBodyEntries) {
        if (e.preset != presetHash) continue;
        for (uint32_t h : e.items) {
            if (h != 0u && h == itemHash) return true;
        }
    }
    return false;
}

}  // namespace kuro::saved_veh
