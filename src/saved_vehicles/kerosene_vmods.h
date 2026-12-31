// kerosene_vmods.h -- Kerosene 0.14.0 1:1 vehicle mod component reader & kit-free part adder.
// Ported from ACDevkit/Kerosene src/vehmods.cpp and src/vehpresets.cpp (MIT License).
// Build 1.0.2.1 only (PE timestamp 1794606036, SizeOfImage 0x0B06D000), SEH-guarded,
// with exact 22-byte prologue verification on addPart before any direct game call.
#pragma once

#include <cstdint>
#include <vector>

#include "../target_image.h"
#include "../vehicle_diag.h"

namespace kuro::saved_veh {

struct VModInfo {
    uint64_t entity  = 0u;
    uint64_t vehicle = 0u;
    uint32_t ecs     = 0u;
    uint64_t comp    = 0u;
    uint64_t compC1E = 0u;
};

struct VModPart {
    uint64_t def  = 0u;
    uint32_t hash = 0u;
};

// Verified 1.0.2.1 RVAs (checked against pinned Americas 1.0.2.1 exe):
inline constexpr uint32_t kRvaVModEntityResolve  = 0x007BA630u;  // entity* (const guid16*)
inline constexpr uint32_t kRvaVModVehicleResolve = 0x00D35050u;  // CVehicle* (const guid16*)
inline constexpr uint32_t kRvaVModComp           = 0x04E681D0u;  // CVehicleModComponent* (u32 ecs)
inline constexpr uint32_t kRvaVModCompC1E        = 0x04E68150u;  // CVehicleModComponent* via ECS accessor
inline constexpr uint32_t kRvaVModPartGet        = 0x01244DC0u;  // void (u32* out, u32 ecs, u32 slotHash)
inline constexpr uint32_t kRvaVModAddPart        = 0x03D1E560u;  // void (compC1E, def*, u32 flag, u8 b)
inline constexpr uint32_t kRvaVModSlotList       = 0x03816DB0u;  // void (u32 ecs, GameList* out)
inline constexpr uint32_t kRvaVModListFree       = 0x04D9C130u;  // void (void* data)
inline constexpr uint32_t kRvaVModItemDbBase     = 0x0AB83EC0u;  // g_ItemDatabaseBase
inline constexpr uint32_t kRvaVModItemCatalog    = 0x0AB83EB8u;  // g_ModItemCatalog

bool vmodsAvailable(const mm::TargetImageMatch& target) noexcept;
bool vmodsInspect(const mm::TargetImageMatch& target, const EntityHandle16& veh, VModInfo& out) noexcept;
bool vmodsReadSlot(const mm::TargetImageMatch& target, const VModInfo& info, uint32_t slotHash, uint32_t& outItem) noexcept;
uint32_t vmodsReadKit(const mm::TargetImageMatch& target, const VModInfo& info) noexcept;
bool vmodsReadSlotList(const mm::TargetImageMatch& target, const VModInfo& info, std::vector<uint32_t>& outSlots);
bool vmodsReadParts(const mm::TargetImageMatch& target, const VModInfo& info, std::vector<VModPart>& outParts);
bool vmodsFindItems(const mm::TargetImageMatch& target, const uint32_t* hashes, int count, uint64_t* outDefs) noexcept;
bool vmodsAddPart(const mm::TargetImageMatch& target, const VModInfo& info, uint64_t defPtr) noexcept;

// Bodyless police preset helpers (Stockade 0x526BC3A0 / 0x6459677B, Tempesta 0x691E2C3B).
bool isBodylessPreset(uint32_t presetHash) noexcept;
bool shouldKeepBodyPart(uint32_t presetHash, uint32_t itemHash) noexcept;

}  // namespace kuro::saved_veh
