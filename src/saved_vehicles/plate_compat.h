#pragma once

// Isolated Americas 1.0.2.1 license-plate text read/write compatibility module.
// Ported/adapted from VISE v0.6.2 (plugins/vise-menu/src/scarlett_runtime.cpp),
// Copyright (c) 2026 letilav0, under the MIT License (see LICENSE-VISE.txt).

#include <cstdint>
#include <string>
#include <string_view>

#include "../target_image.h"
#include "../vehicle_diag.h"

namespace kuro::saved_veh {

inline constexpr std::size_t kMaxPlateTextLen = 8u;

// Sanitizes raw plate text to uppercase ASCII A-Z, 0-9, and internal spaces (max 8 chars, trimmed).
std::string sanitizePlateText(std::string_view raw);

bool plateCompatAvailable(const mm::TargetImageMatch& target) noexcept;

// SEH-guarded read of current license plate text via verified 1.0.2.1 CPlateData anchors.
bool readVehiclePlateText(const mm::TargetImageMatch& target,
                          const EntityHandle16& vehicle,
                          std::string& outText) noexcept;

// SEH-guarded write of license plate text via verified 1.0.2.1 CPlateData + shader upload
// (+ optional CVehicleModComponent +0x508/+0x510 mirror when vehicleRegMatched is also true).
bool writeVehiclePlateText(const mm::TargetImageMatch& target,
                           const EntityHandle16& vehicle,
                           std::string_view rawText,
                           std::string* outApplied = nullptr) noexcept;

}  // namespace kuro::saved_veh
