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
    bool        cameraDetourMatched   = false;  // Core 8/8 AND CameraFix 5/5 (13/13 total)
    uintptr_t   imageBase             = 0u;
    uint32_t    sizeOfImage           = 0u;
    uint32_t    coffStamp             = 0u;
    uint32_t    anchorsVerified       = 0u;
    uint32_t    anchorsTotal          = 8u;
    uint32_t    cameraAnchorsVerified = 0u;
    uint32_t    cameraAnchorsTotal    = 5u;
    std::string detail{};
    std::string cameraDetail{};

    uintptr_t va(uint32_t rva) const noexcept {
        return coreMatched ? (imageBase + static_cast<uintptr_t>(rva)) : 0u;
    }

    uintptr_t cameraVa(uint32_t rva) const noexcept {
        return cameraDetourMatched ? (imageBase + static_cast<uintptr_t>(rva)) : 0u;
    }
};

PeIdentity parsePe32PlusHeader(std::span<const uint8_t> headerBytes) noexcept;
bool       matchesExpectedPeIdentity(const PeIdentity& id) noexcept;

// Pure split-tier evaluator (unit-testable offline without mapping a 185 MB PE).
// Camera detour tier mismatch disables camera detours ONLY while keeping core anchors active.
TargetImageMatch evaluateSplitTargetIdentity(const PeIdentity& id,
                                             uintptr_t imageBase,
                                             uint32_t coreVerified,
                                             uint32_t cameraVerified) noexcept;

// Scans mapped virtual memory via VirtualQuery (SEH-guarded) for Americas 1.0.2.1 PE32+
// matching exact COFF timestamp, SizeOfImage, 8 core anchors, and 5 CameraFix detour anchors.
// Camera detour tier mismatch disables CameraFix only; core tier mismatch fails closed.
TargetImageMatch locateAmericasImage() noexcept;

}  // namespace mm
