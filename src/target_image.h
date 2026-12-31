#pragma once

#include <cstdint>
#include <span>
#include <string>

#include "../sdk/vise/vise.h"
#include "types.h"

namespace mm {

// Upper sanity bound for expanded Native PC Renderer mapped PE images (512 MiB).
inline constexpr uint32_t kMaxExpandedPeImageSize = 0x20000000u;

struct PeIdentity {
    bool     valid       = false;
    uint16_t machine     = 0u;
    uint32_t coffStamp   = 0u;
    uint32_t sizeOfImage = 0u;
};

struct TargetImageMatch {
    bool        matched               = false;  // Core tier matched (8/8 core anchors)
    bool        coreMatched           = false;  // Alias of matched for split-tier clarity
    bool        cameraDetourMatched   = false;  // Core 8/8 AND CameraFix 6/6 (14/14 total)
    bool        unlockMatched         = false;  // Core 8/8 AND core Unlock/BankTx tier 17/17
    bool        unlockPollMatched     = false;  // unlockMatched AND optional UNLOCK_IS_UNLOCKED (0x01500390) intact
    bool        unlockPollHookedByHost = false; // True when 0x01500390 has a host/VISE entry jump
    bool        itemDbHookedByHost    = false;  // True when 0x00B1ED80 has a host/VISE entry jump with intact +16..+31 tail
    bool        expandedMappedImage   = false;  // True when mapped SizeOfImage > 0x0B06D000 (corroborated Native PC Renderer)
    bool        hostVerified          = false;  // True when resolved and corroborated via VISE host->target_image()
    bool        cameraDiagMatched     = false;  // Core 8/8 AND Camera Diagnostics observer tier 5/5
    bool        vehicleDiagMatched    = false;  // Core 8/8 AND Vehicle Diagnostics read-only tier 5/5
    bool        vehicleRegMatched     = false;  // Core 8/8 AND DevMode Vehicle Registration tier 8/8
    bool        paynSprayObsMatched   = false;  // Core 8/8 AND DevMode Pay 'n' Spray observer tier 4/4
    bool        scriptVmMatched       = false;  // Core 8/8 AND DevMode Game PnS Script VM tier 2/2
    bool        plateCompatMatched    = false;  // Core 8/8 AND Saved Vehicles plate compatibility tier 5/5
    uintptr_t   imageBase             = 0u;
    uint32_t    sizeOfImage           = 0u;     // Actual mapped PE SizeOfImage
    uint32_t    originalImageSize     = 0u;     // Original pinned 1.0.2.1 extent (0x0B06D000 when matched)
    uint32_t    hostReportedImageSize = 0u;     // Host-reported SizeOfImage from VISE target_image(), or 0
    uint32_t    coffStamp             = 0u;
    uint32_t    anchorsVerified       = 0u;
    uint32_t    anchorsTotal          = 8u;
    uint32_t    cameraAnchorsVerified = 0u;
    uint32_t    cameraAnchorsTotal    = 6u;
    uint32_t    unlockAnchorsVerified = 0u;
    uint32_t    unlockAnchorsTotal    = 17u;
    uint32_t    cameraDiagAnchorsVerified  = 0u;
    uint32_t    cameraDiagAnchorsTotal     = 5u;
    uint32_t    vehicleDiagAnchorsVerified = 0u;
    uint32_t    vehicleDiagAnchorsTotal    = 5u;
    uint32_t    vehicleRegAnchorsVerified  = 0u;
    uint32_t    vehicleRegAnchorsTotal     = 8u;
    uint32_t    paynSprayObsAnchorsVerified = 0u;
    uint32_t    paynSprayObsAnchorsTotal    = 4u;
    uint32_t    scriptVmAnchorsVerified     = 0u;
    uint32_t    scriptVmAnchorsTotal        = 2u;
    uint32_t    plateCompatAnchorsVerified  = 0u;
    uint32_t    plateCompatAnchorsTotal     = 5u;
    std::string verificationSource{};
    std::string detail{};
    std::string cameraDetail{};
    std::string unlockDetail{};
    std::string unlockPollDetail{};
    std::string cameraDiagDetail{};
    std::string vehicleDiagDetail{};
    std::string vehicleRegDetail{};
    std::string paynSprayObsDetail{};
    std::string scriptVmDetail{};
    std::string plateCompatDetail{};

    uintptr_t va(uint32_t rva) const noexcept {
        return coreMatched ? (imageBase + static_cast<uintptr_t>(rva)) : 0u;
    }

    uintptr_t cameraVa(uint32_t rva) const noexcept {
        return cameraDetourMatched ? (imageBase + static_cast<uintptr_t>(rva)) : 0u;
    }

    uintptr_t unlockVa(uint32_t rva) const noexcept {
        return unlockMatched ? (imageBase + static_cast<uintptr_t>(rva)) : 0u;
    }

    uintptr_t unlockPollVa(uint32_t rva) const noexcept {
        return unlockPollMatched ? (imageBase + static_cast<uintptr_t>(rva)) : 0u;
    }

    uintptr_t cameraDiagVa(uint32_t rva) const noexcept {
        return cameraDiagMatched ? (imageBase + static_cast<uintptr_t>(rva)) : 0u;
    }

    uintptr_t vehicleDiagVa(uint32_t rva) const noexcept {
        return vehicleDiagMatched ? (imageBase + static_cast<uintptr_t>(rva)) : 0u;
    }

    uintptr_t vehicleRegVa(uint32_t rva) const noexcept {
        return vehicleRegMatched ? (imageBase + static_cast<uintptr_t>(rva)) : 0u;
    }

    uintptr_t paynSprayObsVa(uint32_t rva) const noexcept {
        return paynSprayObsMatched ? (imageBase + static_cast<uintptr_t>(rva)) : 0u;
    }

    uintptr_t scriptVmVa(uint32_t rva) const noexcept {
        return scriptVmMatched ? (imageBase + static_cast<uintptr_t>(rva)) : 0u;
    }

    uintptr_t plateCompatVa(uint32_t rva) const noexcept {
        return plateCompatMatched ? (imageBase + static_cast<uintptr_t>(rva)) : 0u;
    }
};

PeIdentity parsePe32PlusHeader(std::span<const uint8_t> headerBytes) noexcept;
bool       matchesExpectedPeIdentity(const PeIdentity& id,
                                     bool allowExpandedMappedImage = false) noexcept;

inline bool isValidatedTargetImage(const TargetImageMatch& target) noexcept {
    if (!target.coreMatched || target.imageBase == 0u ||
        target.coffStamp != kExpectedCoffStamp) {
        return false;
    }
    if (target.sizeOfImage == kExpectedPeImageSize) {
        return target.originalImageSize == 0u || target.originalImageSize == kExpectedPeImageSize;
    }
    return target.expandedMappedImage &&
           target.originalImageSize == kExpectedPeImageSize &&
           target.sizeOfImage > kExpectedPeImageSize &&
           target.sizeOfImage <= kMaxExpandedPeImageSize;
}

bool       isEntryJumpBytes(std::span<const uint8_t> bytes) noexcept;
bool       tryReadHustler2OriginalImageSize(uintptr_t imageBase,
                                            std::span<const uint8_t> headerBytes,
                                            uint32_t mappedImageSize,
                                            uint32_t& outOriginalSize) noexcept;

// Pure split-tier evaluator (unit-testable offline without mapping a 185 MB PE).
// Camera detour tier mismatch disables camera detours ONLY while keeping core anchors active.
// Optional UNLOCK_IS_UNLOCKED (0x01500390) poll observer is evaluated independently from the
// 17 core unlock/bank/tx anchors so VISE native-item detours never disable Bank/Workshop unlocks.
TargetImageMatch evaluateSplitTargetIdentity(const PeIdentity& id,
                                             uintptr_t imageBase,
                                             uint32_t coreVerified,
                                             uint32_t cameraVerified,
                                             uint32_t unlockVerified = 17u,
                                             uint32_t cameraDiagVerified = 5u,
                                             uint32_t vehicleDiagVerified = 5u,
                                             uint32_t vehicleRegVerified = 8u,
                                             uint32_t paynSprayObsVerified = 4u,
                                             uint32_t scriptVmVerified = 2u,
                                             uint32_t plateCompatVerified = 5u,
                                             bool allowExpandedMappedImage = false,
                                             bool unlockPollVerified = true,
                                             bool unlockPollHostHooked = false,
                                             bool itemDbHostHooked = false) noexcept;

// Resolves Americas 1.0.2.1 PE32+ via VISE host->target_image() first (corroborating expanded
// Native PC Renderer images), then falls back to SEH-guarded VirtualQuery scan (accepting stock
// exact SizeOfImage or HUSTLER2 .pcdata-corroborated expanded images) and verifies all anchor tiers.
TargetImageMatch locateAmericasImage(const vise_host_api_v1* host = nullptr) noexcept;

}  // namespace mm
