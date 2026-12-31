#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace cf {

struct PeIdentity {
    bool     valid         = false;
    uint32_t sizeOfImage   = 0u;
    uint32_t coffTimeStamp = 0u;
};

struct TargetImageMatch {
    bool        matched       = false;
    uintptr_t   imageBase     = 0u;
    uint32_t    sizeOfImage   = 0u;
    uint32_t    coffTimeStamp = 0u;
    std::string detail{};

    uintptr_t va(uint32_t rva) const noexcept {
        return matched ? (imageBase + static_cast<uintptr_t>(rva)) : 0u;
    }
};

// Pure PE32+ header parser and identity gate (unit-tested offline).
PeIdentity parsePe32PlusHeader(std::span<const uint8_t> headerBytes) noexcept;
bool       matchesExpectedPeIdentity(const PeIdentity& id,
                                     bool allowExpandedMappedImage = false) noexcept;

// Checks an anchor byte sequence at [base + rva] using SEH-guarded memory read.
bool verifyMappedAnchor(uintptr_t imageBase,
                        uint32_t imageSize,
                        uint32_t rva,
                        std::span<const uint8_t> expected) noexcept;

// Scans committed virtual memory via VirtualQuery (works under prepared DLL and
// manual-mapped runners like VISE/LARP/VIctory/Darner) and verifies both PE
// identity AND all 7 Americas 1.0.2.1 code anchors. Fails closed on any mismatch.
TargetImageMatch locateAmericasImage() noexcept;

}  // namespace cf
