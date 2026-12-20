#include "detour.h"

#include <windows.h>
#include <intrin.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <string_view>

namespace cf {

namespace {

void setErr(std::string* out, std::string_view msg) noexcept {
    if (!out) return;
    try {
        out->assign(msg);
    } catch (...) {
    }
}

void writeAbsJmp64(uint8_t* dst, uint64_t addr) noexcept {
    // FF 25 00 00 00 00 <u64> : jmp qword ptr [rip + 0]
    dst[0] = 0xFFu;
    dst[1] = 0x25u;
    dst[2] = 0x00u;
    dst[3] = 0x00u;
    dst[4] = 0x00u;
    dst[5] = 0x00u;
    std::memcpy(dst + 6u, &addr, sizeof(addr));
}

void writeAbsCall64(uint8_t* dst, uint64_t addr) noexcept {
    // FF 15 02 00 00 00 : call qword ptr [rip + 2]
    // EB 08             : jmp short +8 (skip literal)
    // <u64 addr>
    dst[0] = 0xFFu;
    dst[1] = 0x15u;
    dst[2] = 0x02u;
    dst[3] = 0x00u;
    dst[4] = 0x00u;
    dst[5] = 0x00u;
    dst[6] = 0xEBu;
    dst[7] = 0x08u;
    std::memcpy(dst + 8u, &addr, sizeof(addr));
}

bool readBytesGuarded(const void* src, uint8_t* dst, std::size_t len) noexcept {
    if (!src || !dst || len == 0u) return false;
    __try {
        std::memcpy(dst, src, len);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct DecodedInsn {
    bool        valid       = false;
    std::size_t length      = 0u;
    bool        isRel32Call = false;
    bool        isRel32Jmp  = false;
    bool        hasRipRel   = false;
    bool        isUnsafe    = false;
    int32_t     rel32       = 0;
};

// Decodes one x64 instruction length and detects RIP-relative / branch operands.
// Conservative by design: returns valid=false on any unrecognized opcode so
// relocateX64Prologue fails closed rather than silently corrupting bytes.
DecodedInsn decodeX64Insn(const uint8_t* p, std::size_t avail) noexcept {
    DecodedInsn d{};
    if (!p || avail == 0u) return d;

    std::size_t i = 0u;
    bool has66 = false;
    uint8_t rex = 0u;

    // Legacy prefixes
    while (i < avail) {
        const uint8_t b = p[i];
        if (b == 0x66u) { has66 = true; ++i; continue; }
        if (b == 0xF0u || b == 0xF2u || b == 0xF3u ||
            b == 0x2Eu || b == 0x36u || b == 0x3Eu ||
            b == 0x26u || b == 0x64u || b == 0x65u || b == 0x67u) {
            ++i;
            continue;
        }
        break;
    }
    // REX prefix
    if (i < avail && (p[i] & 0xF0u) == 0x40u) {
        rex = p[i++];
    }
    if (i >= avail) return d;

    const bool rexW = (rex & 0x08u) != 0u;
    const uint8_t op = p[i++];

    auto decodeModRm = [&](std::size_t immSize) -> bool {
        if (i >= avail) return false;
        const uint8_t modrm = p[i++];
        const uint8_t mod   = (modrm >> 6u) & 0x03u;
        const uint8_t rm    = modrm & 0x07u;
        if (mod != 3u) {
            if (rm == 4u) {
                // SIB byte present
                if (i >= avail) return false;
                const uint8_t sib  = p[i++];
                const uint8_t base = sib & 0x07u;
                if (mod == 0u && base == 5u) {
                    if (i + 4u > avail) return false;
                    i += 4u;
                }
            } else if (mod == 0u && rm == 5u) {
                // [rip + disp32]
                if (i + 4u > avail) return false;
                d.hasRipRel = true;
                i += 4u;
            }
            if (mod == 1u) {
                if (i + 1u > avail) return false;
                i += 1u;
            } else if (mod == 2u) {
                if (i + 4u > avail) return false;
                i += 4u;
            }
        }
        if (i + immSize > avail) return false;
        i += immSize;
        return true;
    };

    // Single-byte push/pop reg (50..5F), nop (90)
    if ((op >= 0x50u && op <= 0x5Fu) || op == 0x90u) {
        d.valid  = true;
        d.length = i;
        return d;
    }

    // CALL rel32 (E8) / JMP rel32 (E9)
    if (op == 0xE8u || op == 0xE9u) {
        if (i + 4u > avail) return d;
        std::memcpy(&d.rel32, p + i, 4u);
        i += 4u;
        d.valid       = true;
        d.length      = i;
        d.isRel32Call = (op == 0xE8u);
        d.isRel32Jmp  = (op == 0xE9u);
        return d;
    }

    // Short branches / returns: refuse to relocate silently
    if ((op >= 0x70u && op <= 0x7Fu) || op == 0xEBu || (op >= 0xE0u && op <= 0xE3u) ||
        op == 0xC2u || op == 0xC3u || op == 0xCCu) {
        d.valid    = true;
        d.isUnsafe = true;
        d.length   = i;
        return d;
    }

    // MOV reg, imm8 (B0..B7)
    if (op >= 0xB0u && op <= 0xB7u) {
        if (i + 1u > avail) return d;
        d.valid  = true;
        d.length = i + 1u;
        return d;
    }
    // MOV reg, imm16/32/64 (B8..BF)
    if (op >= 0xB8u && op <= 0xBFu) {
        const std::size_t imm = rexW ? 8u : (has66 ? 2u : 4u);
        if (i + imm > avail) return d;
        d.valid  = true;
        d.length = i + imm;
        return d;
    }

    // Common ALU / MOV / LEA / TEST / CMP / XCHG / MOVSXD with ModRM and 0 imm
    if (op == 0x00u || op == 0x01u || op == 0x02u || op == 0x03u ||
        op == 0x08u || op == 0x09u || op == 0x0Au || op == 0x0Bu ||
        op == 0x20u || op == 0x21u || op == 0x22u || op == 0x23u ||
        op == 0x28u || op == 0x29u || op == 0x2Au || op == 0x2Bu ||
        op == 0x30u || op == 0x31u || op == 0x32u || op == 0x33u ||
        op == 0x38u || op == 0x39u || op == 0x3Au || op == 0x3Bu ||
        op == 0x63u ||
        op == 0x84u || op == 0x85u || op == 0x86u || op == 0x87u ||
        op == 0x88u || op == 0x89u || op == 0x8Au || op == 0x8Bu ||
        op == 0x8Du) {
        if (!decodeModRm(0u)) return d;
        d.valid  = true;
        d.length = i;
        return d;
    }

    // Group 1/2/shift/mov imm8: 80, 83, C0, C1, C6
    if (op == 0x80u || op == 0x83u || op == 0xC0u || op == 0xC1u || op == 0xC6u) {
        if (!decodeModRm(1u)) return d;
        d.valid  = true;
        d.length = i;
        return d;
    }

    // Group 1/mov imm32: 81, C7
    if (op == 0x81u || op == 0xC7u) {
        const std::size_t imm = has66 ? 2u : 4u;
        if (!decodeModRm(imm)) return d;
        d.valid  = true;
        d.length = i;
        return d;
    }

    // Two-byte 0F opcodes (common prologue/movzx/movsx/nop/setcc)
    if (op == 0x0Fu) {
        if (i >= avail) return d;
        const uint8_t op2 = p[i++];
        if (op2 == 0x1Fu || (op2 >= 0x90u && op2 <= 0x9Fu) ||
            op2 == 0xB6u || op2 == 0xB7u || op2 == 0xBEu || op2 == 0xBFu) {
            if (!decodeModRm(0u)) return d;
            d.valid  = true;
            d.length = i;
            return d;
        }
        return d;
    }

    // Two-byte VEX prefix (0xC5 <byte1> <op> <ModRM>): support common AVX XMM save/load
    // prologues (vmovups/vmovaps 0x10/0x11/0x28/0x29). Fails closed on RIP-relative ModRM.
    if (op == 0xC5u && rex == 0u) {
        if (i + 2u > avail) return d;
        ++i;  // skip VEX byte 1 (R, vvvv, L, pp)
        const uint8_t vexOp = p[i++];
        if (vexOp == 0x10u || vexOp == 0x11u || vexOp == 0x28u || vexOp == 0x29u) {
            if (!decodeModRm(0u)) return d;
            d.valid  = true;
            d.length = i;
            return d;
        }
        return d;
    }

    return d;
}

void* allocNearPage(void* target, std::size_t size) noexcept {
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000u;
    const uintptr_t minAddr = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    const uintptr_t maxAddr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);
    const uintptr_t base    = reinterpret_cast<uintptr_t>(target);
    constexpr uintptr_t kMaxSpan = 0x5F000000ull;  // ~1.5 GB (safely inside signed rel32 ±2 GB)

    const uintptr_t loBound = (base > minAddr + kMaxSpan) ? (base - kMaxSpan) : minAddr;
    const uintptr_t hiBound = (maxAddr > base + kMaxSpan) ? (base + kMaxSpan) : maxAddr;

    auto tryScan = [&](uintptr_t start, uintptr_t end, bool upward) -> void* {
        uintptr_t cur = upward ? ((start + gran - 1u) & ~(gran - 1u))
                               : (start & ~(gran - 1u));
        for (int steps = 0; steps < 4096; ++steps) {
            if (upward ? (cur >= end) : (cur <= end)) break;
            MEMORY_BASIC_INFORMATION mbi{};
            if (VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) != sizeof(mbi)) {
                break;
            }
            if (mbi.State == MEM_FREE && mbi.RegionSize >= size) {
                uintptr_t cand = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
                cand = (cand + gran - 1u) & ~(gran - 1u);
                const uintptr_t regEnd = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
                if (cand >= loBound && cand + size <= hiBound && cand + size <= regEnd) {
                    void* p = VirtualAlloc(reinterpret_cast<LPVOID>(cand), size,
                                           MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
                    if (p != nullptr) return p;
                }
            }
            if (upward) {
                const uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
                if (next <= cur) break;
                cur = (next + gran - 1u) & ~(gran - 1u);
            } else {
                const uintptr_t regBase = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
                if (regBase <= gran) break;
                cur = (regBase - gran) & ~(gran - 1u);
            }
        }
        return nullptr;
    };

    if (void* p = tryScan(base + gran, hiBound, true)) return p;
    return tryScan(base > gran ? base - gran : minAddr, loBound, false);
}

bool fitsSignedRel32(int64_t delta) noexcept {
    return delta >= std::numeric_limits<int32_t>::min() &&
           delta <= std::numeric_limits<int32_t>::max();
}

}  // namespace

RelocateResult relocateX64Prologue(const uint8_t* src,
                                   std::size_t patchLen,
                                   uint64_t originalVa,
                                   uint8_t* dst,
                                   std::size_t dstCapacity) noexcept {
    RelocateResult res{};
    if (!src || !dst || patchLen == 0u || patchLen > X64Detour::kMaxPatchLen) {
        res.error = "invalid relocation arguments";
        return res;
    }

    std::size_t inPos  = 0u;
    std::size_t outPos = 0u;

    while (inPos < patchLen) {
        const DecodedInsn ins = decodeX64Insn(src + inPos, patchLen - inPos);
        if (!ins.valid || ins.length == 0u || inPos + ins.length > patchLen) {
            res.error = "failed to decode instruction boundary in stolen prologue";
            return res;
        }
        if (ins.isUnsafe) {
            res.error = "refused to relocate short branch/return/int3 in stolen prologue";
            return res;
        }
        if (ins.hasRipRel) {
            res.error = "refused to relocate unhandled RIP-relative ModRM instruction";
            return res;
        }

        if (ins.isRel32Call) {
            if (outPos + 16u > dstCapacity) {
                res.error = "trampoline buffer too small for relocated call";
                return res;
            }
            const uint64_t nextIp   = originalVa + inPos + ins.length;
            const uint64_t calleeVa = static_cast<uint64_t>(static_cast<int64_t>(nextIp) + ins.rel32);
            writeAbsCall64(dst + outPos, calleeVa);
            outPos += 16u;
            ++res.relocCount;
        } else if (ins.isRel32Jmp) {
            if (outPos + 14u > dstCapacity) {
                res.error = "trampoline buffer too small for relocated jmp";
                return res;
            }
            const uint64_t nextIp = originalVa + inPos + ins.length;
            const uint64_t destVa = static_cast<uint64_t>(static_cast<int64_t>(nextIp) + ins.rel32);
            writeAbsJmp64(dst + outPos, destVa);
            outPos += 14u;
            ++res.relocCount;
        } else {
            if (outPos + ins.length > dstCapacity) {
                res.error = "trampoline buffer too small";
                return res;
            }
            std::memcpy(dst + outPos, src + inPos, ins.length);
            outPos += ins.length;
        }

        inPos += ins.length;
    }

    if (inPos != patchLen) {
        res.error = "stolen prologue did not end on exact instruction boundary";
        return res;
    }

    res.ok       = true;
    res.outBytes = outPos;
    return res;
}

bool X64Detour::install(void* target,
                        void* detourFn,
                        std::span<const uint8_t> expectedBytes,
                        std::size_t nearPatchLen,
                        std::size_t absPatchLen,
                        std::atomic<void*>* outTrampoline,
                        std::string* outError,
                        bool forceAbsFallback,
                        bool nearRelayOnly) noexcept {
    setErr(outError, {});
    if (installed_ || allocBase_ != nullptr) {
        setErr(outError, "detour already installed or has unreleased trampoline");
        return false;
    }
    if (!target || !detourFn) {
        setErr(outError, "target or detour pointer is null");
        return false;
    }
    const bool nearInvalid = !forceAbsFallback &&
                             (nearPatchLen < 5u || nearPatchLen > 8u ||
                              expectedBytes.size() < nearPatchLen);
    const bool absInvalid = !nearRelayOnly &&
                            (absPatchLen < 14u || absPatchLen > kMaxPatchLen ||
                             expectedBytes.size() < absPatchLen);
    if (nearInvalid || absInvalid) {
        setErr(outError, "invalid patch lengths or expected byte span");
        return false;
    }

    // SEH-guarded verification of full expected prologue before any protection change.
    std::array<uint8_t, 64> liveBuf{};
    const std::size_t verifyLen = std::min<std::size_t>(expectedBytes.size(), liveBuf.size());
    if (!readBytesGuarded(target, liveBuf.data(), verifyLen)) {
        setErr(outError, "failed to read target bytes (unreadable page)");
        return false;
    }
    if (std::memcmp(liveBuf.data(), expectedBytes.data(), verifyLen) != 0) {
        setErr(outError, "target bytes do not match verified 1.0.2.1 prologue");
        return false;
    }

    const uint64_t targetVa = reinterpret_cast<uint64_t>(target);
    const uint64_t detourVa = reinterpret_cast<uint64_t>(detourFn);

    if (nearRelayOnly) {
        if (forceAbsFallback) {
            setErr(outError, "near-relay-only policy forbids absolute trampoline fallback");
            return false;
        }
        if ((targetVa & 7u) != 0u) {
            setErr(outError, "near-relay-only policy requires 8-byte aligned target for atomic patch");
            return false;
        }
    }

    // Try Strategy 1: Near-Relay + atomic 8-byte patch (when ±1.5GB page is available).
    constexpr std::size_t kAllocSize = 256u;
    void* nearMem = forceAbsFallback ? nullptr : allocNearPage(target, kAllocSize);
    if (nearMem != nullptr) {
        const uint64_t relayVa = reinterpret_cast<uint64_t>(nearMem);
        const int64_t  rel     = static_cast<int64_t>(relayVa) - static_cast<int64_t>(targetVa + 5u);
        if (fitsSignedRel32(rel)) {
            auto* mem = static_cast<uint8_t*>(nearMem);
            std::memset(mem, 0xCC, kAllocSize);

            // [0..13]: relay jump -> detourFn
            writeAbsJmp64(mem, detourVa);

            // [16..]: relocated stolen prologue + jump back to target + nearPatchLen
            uint8_t* trampStart = mem + 16u;
            const RelocateResult reloc = relocateX64Prologue(
                liveBuf.data(), nearPatchLen, targetVa, trampStart, kAllocSize - 32u);
            if (reloc.ok) {
                writeAbsJmp64(trampStart + reloc.outBytes, targetVa + nearPatchLen);

                DWORD oldTrampProt = 0;
                if (VirtualProtect(nearMem, kAllocSize, PAGE_EXECUTE_READ, &oldTrampProt)) {
                    FlushInstructionCache(GetCurrentProcess(), nearMem, kAllocSize);

                    if (outTrampoline) {
                        outTrampoline->store(trampStart, std::memory_order_release);
                    }

                    DWORD oldTargetProt = 0;
                    if (VirtualProtect(target, 8u, PAGE_EXECUTE_READWRITE, &oldTargetProt)) {
                        originalBytes_.fill(0u);
                        std::memcpy(originalBytes_.data(), liveBuf.data(), nearPatchLen);
                        std::memcpy(&origWord8_, liveBuf.data(), sizeof(origWord8_));

                        uint8_t patch8[8]{};
                        std::memcpy(patch8, liveBuf.data(), sizeof(patch8));
                        patch8[0] = 0xE9u;
                        const int32_t rel32 = static_cast<int32_t>(rel);
                        std::memcpy(patch8 + 1u, &rel32, sizeof(rel32));
                        for (std::size_t k = 5u; k < nearPatchLen; ++k) {
                            patch8[k] = 0x90u;
                        }

                        if ((targetVa & 7u) == 0u) {
                            uint64_t patchWord = 0u;
                            std::memcpy(&patchWord, patch8, sizeof(patchWord));
                            (void)_InterlockedExchange64(
                                reinterpret_cast<volatile LONG64*>(target),
                                static_cast<LONG64>(patchWord));
                            atomic8Used_ = true;
                        } else {
                            std::memcpy(target, patch8, nearPatchLen);
                            atomic8Used_ = false;
                        }

                        DWORD restoreProt = 0;
                        (void)VirtualProtect(target, 8u, oldTargetProt, &restoreProt);
                        FlushInstructionCache(GetCurrentProcess(), target, atomic8Used_ ? 8u : nearPatchLen);

                        target_         = target;
                        allocBase_      = nearMem;
                        trampoline_     = trampStart;
                        patchLen_       = nearPatchLen;
                        mode_           = DetourMode::NearRelayAtomic;
                        installed_      = true;
                        targetRestored_ = false;
                        return true;
                    }

                    if (outTrampoline) {
                        outTrampoline->store(nullptr, std::memory_order_release);
                    }
                }
            }
        }
        (void)VirtualFree(nearMem, 0, MEM_RELEASE);
    }

    if (nearRelayOnly) {
        setErr(outError, "near-relay atomic <=8-byte patch unavailable; failing closed");
        return false;
    }

    // Strategy 2: Instruction-length-safe + E8/E9-relocating absolute 14+-byte detour.
    void* absMem = VirtualAlloc(nullptr, kAllocSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!absMem) {
        setErr(outError, "VirtualAlloc failed for fallback trampoline");
        return false;
    }

    auto* tramp = static_cast<uint8_t*>(absMem);
    std::memset(tramp, 0xCC, kAllocSize);

    const RelocateResult reloc = relocateX64Prologue(
        liveBuf.data(), absPatchLen, targetVa, tramp, kAllocSize - 16u);
    if (!reloc.ok) {
        (void)VirtualFree(absMem, 0, MEM_RELEASE);
        setErr(outError, reloc.error);
        return false;
    }

    writeAbsJmp64(tramp + reloc.outBytes, targetVa + absPatchLen);

    DWORD oldTrampProt = 0;
    if (!VirtualProtect(absMem, kAllocSize, PAGE_EXECUTE_READ, &oldTrampProt)) {
        (void)VirtualFree(absMem, 0, MEM_RELEASE);
        setErr(outError, "VirtualProtect failed on fallback trampoline");
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), absMem, kAllocSize);

    if (outTrampoline) {
        outTrampoline->store(tramp, std::memory_order_release);
    }

    DWORD oldTargetProt = 0;
    if (!VirtualProtect(target, absPatchLen, PAGE_EXECUTE_READWRITE, &oldTargetProt)) {
        if (outTrampoline) {
            outTrampoline->store(nullptr, std::memory_order_release);
        }
        (void)VirtualFree(absMem, 0, MEM_RELEASE);
        setErr(outError, "VirtualProtect failed on target function");
        return false;
    }

    originalBytes_.fill(0u);
    std::memcpy(originalBytes_.data(), liveBuf.data(), absPatchLen);

    std::array<uint8_t, kMaxPatchLen> patchBuf{};
    writeAbsJmp64(patchBuf.data(), detourVa);
    for (std::size_t k = 14u; k < absPatchLen; ++k) {
        patchBuf[k] = 0x90u;
    }
    std::memcpy(target, patchBuf.data(), absPatchLen);

    DWORD restoreProt = 0;
    (void)VirtualProtect(target, absPatchLen, oldTargetProt, &restoreProt);
    FlushInstructionCache(GetCurrentProcess(), target, absPatchLen);

    target_         = target;
    allocBase_      = absMem;
    trampoline_     = tramp;
    patchLen_       = absPatchLen;
    mode_           = DetourMode::AbsTrampoline;
    atomic8Used_    = false;
    installed_      = true;
    targetRestored_ = false;
    return true;
}

bool drainInFlight(const std::atomic<uint32_t>& inFlight,
                   uint32_t timeoutMs,
                   uint32_t settleMs) noexcept {
    const uint64_t startMs = GetTickCount64();

    for (;;) {
        uint32_t spins = 0u;
        while (inFlight.load(std::memory_order_acquire) != 0u) {
            if ((GetTickCount64() - startMs) >= timeoutMs) {
                return false;
            }
            if (spins < 16u) {
                ++spins;
                if (!SwitchToThread()) {
                    Sleep(1);
                }
            } else {
                Sleep(1);
            }
        }

        if (settleMs > 0u) {
            Sleep(settleMs);
        }

        if (inFlight.load(std::memory_order_acquire) == 0u) {
            return true;
        }

        if ((GetTickCount64() - startMs) >= timeoutMs) {
            return false;
        }
    }
}

X64Detour::~X64Detour() noexcept {
    if (installed_) {
        (void)restoreTargetBytes();
    }
    // Never free allocBase_ in destructor: only an explicit post-drain releaseTrampoline()
    // may VirtualFree executable trampoline memory.
}

bool X64Detour::restoreTargetBytes() noexcept {
    if (targetRestored_) {
        return true;
    }
    if (!installed_ || !target_ || patchLen_ == 0u) {
        return false;
    }

    DWORD oldProt = 0;
    const std::size_t protLen = atomic8Used_ ? 8u : patchLen_;
    if (!VirtualProtect(target_, protLen, PAGE_EXECUTE_READWRITE, &oldProt)) {
        return false;
    }

    if (atomic8Used_) {
        (void)_InterlockedExchange64(
            reinterpret_cast<volatile LONG64*>(target_),
            static_cast<LONG64>(origWord8_));
    } else {
        std::memcpy(target_, originalBytes_.data(), patchLen_);
    }

    DWORD restoreProt = 0;
    (void)VirtualProtect(target_, protLen, oldProt, &restoreProt);
    FlushInstructionCache(GetCurrentProcess(), target_, protLen);

    installed_      = false;
    targetRestored_ = true;
    return true;
}

bool X64Detour::releaseTrampoline(std::atomic<void*>* outTrampoline,
                                  const std::atomic<uint32_t>* inFlightGuard) noexcept {
    if (!targetRestored_ || installed_) {
        return false;
    }
    if (inFlightGuard != nullptr && inFlightGuard->load(std::memory_order_acquire) != 0u) {
        return false;
    }

    if (outTrampoline) {
        outTrampoline->store(nullptr, std::memory_order_release);
    }

    if (allocBase_) {
        (void)VirtualFree(allocBase_, 0, MEM_RELEASE);
    }

    target_         = nullptr;
    allocBase_      = nullptr;
    trampoline_     = nullptr;
    patchLen_       = 0u;
    mode_           = DetourMode::None;
    installed_      = false;
    targetRestored_ = false;
    atomic8Used_    = false;
    origWord8_      = 0u;
    originalBytes_.fill(0u);
    return true;
}

void X64Detour::retainTrampolineForSafety() noexcept {
    target_         = nullptr;
    allocBase_      = nullptr;
    trampoline_     = nullptr;
    patchLen_       = 0u;
    mode_           = DetourMode::None;
    installed_      = false;
    targetRestored_ = false;
    atomic8Used_    = false;
    origWord8_      = 0u;
    originalBytes_.fill(0u);
}

DetourTeardownResult X64Detour::uninstallSafe(std::atomic<bool>& shuttingDown,
                                              const std::atomic<uint32_t>& inFlight,
                                              std::atomic<void*>* outTrampoline,
                                              uint32_t timeoutMs,
                                              uint32_t settleMs) noexcept {
    DetourTeardownResult res{};

    // Step 1: Switch detour callback to pass-through immediately.
    shuttingDown.store(true, std::memory_order_release);

    if (!installed_ && !targetRestored_ && allocBase_ == nullptr) {
        res.remainingInFlight = inFlight.load(std::memory_order_acquire);
        res.drained           = (res.remainingInFlight == 0u);
        return res;
    }

    res.wasInstalled = true;

    // Step 2: Restore original target bytes FIRST so no new callers can enter the detour/relay.
    if (installed_) {
        res.targetRestored = restoreTargetBytes();
    } else {
        res.targetRestored = targetRestored_;
    }

    if (!res.targetRestored) {
        res.remainingInFlight = inFlight.load(std::memory_order_acquire);
        res.drained           = false;
        res.trampolineFreed   = false;
        return res;
    }

    // Step 3: Drain in-flight callbacks AFTER target bytes are restored.
    const bool drained    = drainInFlight(inFlight, timeoutMs, settleMs);
    res.remainingInFlight = inFlight.load(std::memory_order_acquire);
    res.drained           = drained && (res.remainingInFlight == 0u);

    if (!res.drained) {
        // Never null outTrampoline or free executable memory while inFlight > 0!
        res.trampolineFreed = false;
        return res;
    }

    // Step 4: Only when target bytes are restored AND inFlight == 0, release trampoline.
    res.trampolineFreed = releaseTrampoline(outTrampoline, &inFlight);
    if (!res.trampolineFreed) {
        res.remainingInFlight = inFlight.load(std::memory_order_acquire);
        res.drained           = false;
    }
    return res;
}

}  // namespace cf
