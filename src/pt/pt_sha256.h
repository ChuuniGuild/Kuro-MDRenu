// pt_sha256.h -- compact FIPS 180-4 SHA-256 (no dependencies), used to stamp the
// target exe identity into the log META line (CameraFix-style identity gate;
// full-file hash runs once on the writer thread, not inside hooks).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace pt {

inline constexpr size_t kSha256DigestSize = 32u;

// Streaming SHA-256: init / update / finish.
struct Sha256 {
    uint32_t                 state[8];
    uint64_t                 bitLen;
    uint8_t                  block[64];
    size_t                   blockUsed;

    void init() noexcept;
    void update(const uint8_t* data, size_t len) noexcept;
    void finish(uint8_t out[kSha256DigestSize]) noexcept;
};

// One-shot convenience.
void sha256(const uint8_t* data, size_t len, uint8_t out[kSha256DigestSize]) noexcept;

// Lowercase hex (64 chars + NUL).
void sha256Hex(const uint8_t digest[kSha256DigestSize], char out[65]) noexcept;

}  // namespace pt
