// pt_sha256.cpp -- compact FIPS 180-4 SHA-256. See pt_sha256.h.
#include "pt_sha256.h"

namespace pt {

namespace {

inline uint32_t rotr(uint32_t x, uint32_t n) noexcept { return (x >> n) | (x << (32u - n)); }

constexpr uint32_t kK[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u,
    0x923f82a4u, 0xab1c5ed5u, 0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u, 0xe49b69c1u, 0xefbe4786u,
    0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u,
    0x06ca6351u, 0x14292967u, 0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u, 0xa2bfe8a1u, 0xa81a664bu,
    0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au,
    0x5b9cca4fu, 0x682e6ff3u, 0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

void compress(uint32_t state[8], const uint8_t block[64]) noexcept {
    uint32_t w[64];
    for (size_t i = 0u; i < 16u; ++i) {
        w[i] = (static_cast<uint32_t>(block[i * 4u]) << 24u) |
               (static_cast<uint32_t>(block[i * 4u + 1u]) << 16u) |
               (static_cast<uint32_t>(block[i * 4u + 2u]) << 8u) |
               static_cast<uint32_t>(block[i * 4u + 3u]);
    }
    for (size_t i = 16u; i < 64u; ++i) {
        const uint32_t s0 = rotr(w[i - 15u], 7u) ^ rotr(w[i - 15u], 18u) ^ (w[i - 15u] >> 3u);
        const uint32_t s1 = rotr(w[i - 2u], 17u) ^ rotr(w[i - 2u], 19u) ^ (w[i - 2u] >> 10u);
        w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
    for (size_t i = 0u; i < 64u; ++i) {
        const uint32_t S1 = rotr(e, 6u) ^ rotr(e, 11u) ^ rotr(e, 25u);
        const uint32_t ch = (e & f) ^ (~e & g);
        const uint32_t t1 = h + S1 + ch + kK[i] + w[i];
        const uint32_t S0 = rotr(a, 2u) ^ rotr(a, 13u) ^ rotr(a, 22u);
        const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

}  // namespace

void Sha256::init() noexcept {
    state[0] = 0x6a09e667u; state[1] = 0xbb67ae85u; state[2] = 0x3c6ef372u; state[3] = 0xa54ff53au;
    state[4] = 0x510e527fu; state[5] = 0x9b05688cu; state[6] = 0x1f83d9abu; state[7] = 0x5be0cd19u;
    bitLen = 0u;
    blockUsed = 0u;
}

void Sha256::update(const uint8_t* data, size_t len) noexcept {
    bitLen += static_cast<uint64_t>(len) * 8u;
    while (len) {
        const size_t take = (64u - blockUsed < len) ? (64u - blockUsed) : len;
        for (size_t i = 0u; i < take; ++i) block[blockUsed + i] = data[i];
        blockUsed += take;
        data += take;
        len -= take;
        if (blockUsed == 64u) {
            compress(state, block);
            blockUsed = 0u;
        }
    }
}

void Sha256::finish(uint8_t out[kSha256DigestSize]) noexcept {
    const uint64_t bits = bitLen;
    const uint8_t one = 0x80u;
    update(&one, 1u);
    const uint8_t zero = 0x00u;
    while (blockUsed != 56u) update(&zero, 1u);
    uint8_t lenBytes[8];
    for (size_t i = 0u; i < 8u; ++i) lenBytes[i] = static_cast<uint8_t>(bits >> (56u - i * 8u));
    // Append length directly (bitLen bookkeeping no longer matters).
    for (size_t i = 0u; i < 8u; ++i) block[blockUsed + i] = lenBytes[i];
    blockUsed += 8u;
    compress(state, block);
    blockUsed = 0u;
    for (size_t i = 0u; i < 8u; ++i) {
        out[i * 4u]     = static_cast<uint8_t>(state[i] >> 24u);
        out[i * 4u + 1u] = static_cast<uint8_t>(state[i] >> 16u);
        out[i * 4u + 2u] = static_cast<uint8_t>(state[i] >> 8u);
        out[i * 4u + 3u] = static_cast<uint8_t>(state[i]);
    }
}

void sha256(const uint8_t* data, size_t len, uint8_t out[kSha256DigestSize]) noexcept {
    Sha256 h;
    h.init();
    h.update(data, len);
    h.finish(out);
}

void sha256Hex(const uint8_t digest[kSha256DigestSize], char out[65]) noexcept {
    static constexpr char kHex[] = "0123456789abcdef";
    for (size_t i = 0u; i < kSha256DigestSize; ++i) {
        out[i * 2u] = kHex[digest[i] >> 4u];
        out[i * 2u + 1u] = kHex[digest[i] & 0x0Fu];
    }
    out[64] = '\0';
}

}  // namespace pt
