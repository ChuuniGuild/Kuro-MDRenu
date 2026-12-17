#pragma once

#include <cstdint>
#include <span>
#include <string>

#include "types.h"

namespace mm {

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
    bool        unlockMatched         = false;  // Core 8/8 AND Unlock/BankTx/Poll tier 18/18
    bool        cameraDiagMatched     = false;  // Core 8/8 AND Camera Diagnostics observer tier 5/5
    bool        vehicleDiagMatched    = false;  // Core 8/8 AND Vehicle Diagnostics read-only tier 5/5
    bool        vehicleRegMatched     = false;  // Core 8/8 AND DevMode Vehicle Registration tier 8/8
    bool        paynSprayObsMatched   = false;  // Core 8/8 AND DevMode Pay 'n' Spray observer tier 4/4
    bool        scriptVmMatched       = false;  // Core 8/8 AND DevMode Game PnS Script VM tier 2/2
    bool        plateCompatMatched    = false;  // Core 8/8 AND Saved Vehicles plate compatibility tier 5/5
    uintptr_t   imageBase             = 0u;
    uint32_t    sizeOfImage           = 0u;
    uint32_t    coffStamp             = 0u;
    uint32_t    anchorsVerified       = 0u;
    uint32_t    anchorsTotal          = 8u;
    uint32_t    cameraAnchorsVerified = 0u;
    uint32_t    cameraAnchorsTotal    = 6u;
    uint32_t    unlockAnchorsVerified = 0u;
    uint32_t    unlockAnchorsTotal    = 18u;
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
    std::string detail{};
    std::string cameraDetail{};
    std::string unlockDetail{};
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
bool       matchesExpectedPeIdentity(const PeIdentity& id) noexcept;

// Pure split-tier evaluator (unit-testable offline without mapping a 185 MB PE).
// Camera detour tier mismatch disables camera detours ONLY while keeping core anchors active.
TargetImageMatch evaluateSplitTargetIdentity(const PeIdentity& id,
                                             uintptr_t imageBase,
                                             uint32_t coreVerified,
                                             uint32_t cameraVerified,
                                             uint32_t unlockVerified = 18u,
                                             uint32_t cameraDiagVerified = 5u,
                                             uint32_t vehicleDiagVerified = 5u,
                                             uint32_t vehicleRegVerified = 8u,
                                             uint32_t paynSprayObsVerified = 4u,
                                             uint32_t scriptVmVerified = 2u,
                                             uint32_t plateCompatVerified = 5u) noexcept;

// Scans mapped virtual memory via VirtualQuery (SEH-guarded) for Americas 1.0.2.1 PE32+
// matching exact COFF timestamp, SizeOfImage, 8 core anchors, and 6 CameraFix detour anchors.
// Camera detour tier mismatch disables CameraFix only; core tier mismatch fails closed.
TargetImageMatch locateAmericasImage() noexcept;

}  // namespace mm
