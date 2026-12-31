#include "vehicle_reg_pns.h"
#include "paynspray_diag.h"
#include "game_bridge.h"

#include <windows.h>
#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>

namespace kuro {
namespace {

struct VmFunction {
    uint32_t  offset;
    uint32_t  padding;
    uintptr_t program;
};

using ScriptCallFn = void (*)(uintptr_t ctx,
                              VmFunction* fn,
                              uint32_t argc,
                              const uint64_t* args,
                              uint64_t* results,
                              uint32_t resultCap);

bool isMemoryRangeWithProtect(uintptr_t at, std::size_t size, DWORD protectMask) noexcept {
    if (at < 0x10000u || size == 0u || at > (std::numeric_limits<uintptr_t>::max)() - size) {
        return false;
    }
    const uintptr_t end = at + size;
    uintptr_t cur = at;
    for (int hops = 0; cur < end && hops < 16; ++hops) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(cur), &mbi, sizeof(mbi))) return false;
        if (mbi.State != MEM_COMMIT) return false;
        if ((mbi.Protect & PAGE_GUARD) != 0u || (mbi.Protect & protectMask) == 0u) return false;
        const uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        if (mbi.RegionSize == 0u || base > (std::numeric_limits<uintptr_t>::max)() - mbi.RegionSize) {
            return false;
        }
        const uintptr_t regionEnd = base + mbi.RegionSize;
        if (regionEnd <= cur) return false;
        cur = regionEnd;
    }
    return cur >= end;
}

bool isReadableRange(uintptr_t at, std::size_t size) noexcept {
    // READONLY | READWRITE | WRITECOPY | EXECUTE_READ | EXECUTE_READWRITE | EXECUTE_WRITECOPY
    return isMemoryRangeWithProtect(at, size, 0xEEu);
}

bool isWritableRange(uintptr_t at, std::size_t size) noexcept {
    // READWRITE | WRITECOPY | EXECUTE_READWRITE | EXECUTE_WRITECOPY
    return isMemoryRangeWithProtect(at, size, 0xCCu);
}

template <class T>
T readPodUnchecked(uintptr_t at) noexcept {
    T v{};
    std::memcpy(&v, reinterpret_cast<const void*>(at), sizeof(T));
    return v;
}

uintptr_t findImportedProgram(uintptr_t program, uint32_t targetHash) noexcept {
    if (!isReadableRange(program, 0x150u)) return 0u;
    if (readPodUnchecked<uint32_t>(program + 0x10u) == targetHash) return program;
    const uint32_t count = readPodUnchecked<uint32_t>(program + 0x144u);
    const uintptr_t table = readPodUnchecked<uintptr_t>(program + 0x148u);
    if (count > 512u || table == 0u || !isReadableRange(table, static_cast<std::size_t>(count) * 24u)) {
        return 0u;
    }
    for (uint32_t i = 0u; i < count; ++i) {
        const uintptr_t entry = table + static_cast<uintptr_t>(i) * 24u;
        if (readPodUnchecked<uint32_t>(entry + 8u) == targetHash) {
            const uintptr_t imp = readPodUnchecked<uintptr_t>(entry);
            if (isReadableRange(imp, 0x150u) && readPodUnchecked<uint32_t>(imp + 0x10u) == targetHash) {
                return imp;
            }
        }
    }
    return 0u;
}

// Strictly diagnostic-only lookup into the engine's loaded-program table (0x0AB76980 / u16 count 0x0AB76988).
// Never used to bypass live root-program import validation.
uintptr_t findLoadedProgramDiagnostic(uintptr_t imageBase, uint32_t targetHash) noexcept {
    const uintptr_t tablePtrVa = imageBase + static_cast<uintptr_t>(mm::kRvaScriptLoadedPrograms);
    const uintptr_t countVa    = imageBase + static_cast<uintptr_t>(mm::kRvaScriptLoadedProgramCount);
    if (!isReadableRange(tablePtrVa, sizeof(uintptr_t)) || !isReadableRange(countVa, sizeof(uint16_t))) {
        return 0u;
    }
    const uint16_t count  = readPodUnchecked<uint16_t>(countVa);
    const uintptr_t table = readPodUnchecked<uintptr_t>(tablePtrVa);
    if (count == 0u || count > 4096u || !isReadableRange(table, static_cast<std::size_t>(count) * 16u)) {
        return 0u;
    }
    for (uint16_t i = 0u; i < count; ++i) {
        const uintptr_t entry = table + static_cast<uintptr_t>(i) * 16u;
        if (readPodUnchecked<uint32_t>(entry) == targetHash) {
            const uintptr_t prog = readPodUnchecked<uintptr_t>(entry + 8u);
            if (isReadableRange(prog, 0x150u) && readPodUnchecked<uint32_t>(prog + 0x10u) == targetHash) {
                return prog;
            }
        }
    }
    return 0u;
}

uintptr_t resolveTypeRecord(uintptr_t program, uint32_t index) noexcept {
    if (!isReadableRange(program, 0x40u)) return 0u;
    const uintptr_t types = readPodUnchecked<uintptr_t>(program + 0x30u);
    if (types == 0u) return 0u;
    const uintptr_t rec = types + static_cast<uintptr_t>(index) * 0x88u;
    if (!isReadableRange(rec, 0x88u)) return 0u;
    if (readPodUnchecked<uint32_t>(rec + 0x1Cu) != index) return 0u;
    if (readPodUnchecked<uintptr_t>(rec + 0x50u) != program) return 0u;
    return rec;
}

bool liveHeapRegionQuery(uintptr_t addr, HeapRegionInfo& out) noexcept {
    out = {};
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(addr), &mbi, sizeof(mbi))) {
        return false;
    }
    out.baseAddress    = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
    out.allocationBase = reinterpret_cast<uintptr_t>(mbi.AllocationBase);
    out.regionSize     = mbi.RegionSize;
    out.readableRw     = (mbi.State == MEM_COMMIT) &&
                         ((mbi.Protect & PAGE_GUARD) == 0u) &&
                         ((mbi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) != 0u);
    return true;
}

void scanHeapForManager(uintptr_t heapStart,
                        uintptr_t managerTypePtr,
                        uintptr_t& budgetRemaining,
                        HeapScanResult& scanOut) noexcept {
    scanHeapForManagerWithQuery(heapStart, managerTypePtr, budgetRemaining, &liveHeapRegionQuery, scanOut);
}

struct TlsCandidatePod {
    uint32_t  slot             = 0xFFFFFFFFu;
    uintptr_t tlsBlock         = 0u;
    uintptr_t ctxAddr          = 0u;
    uintptr_t ctxVtbl          = 0u;
    uint8_t   ctxState         = 0u;
    uintptr_t frameBase        = 0u;
    uintptr_t frameCur         = 0u;
    uintptr_t frameEnd         = 0u;
    bool      frameHeadroomOk  = false;
    uintptr_t argSp            = 0u;
    bool      argStackOk       = false;
    uintptr_t ownerAddr        = 0u;
    uint8_t   ownerState8      = 0xFFu;
    uint32_t  ownerThreadId    = 0u;
    uintptr_t ownerHandler     = 0u;
    uint32_t  ownerScriptHash  = 0u;
    bool      identityMatched  = false;
    uintptr_t rootProgram      = 0u;
    uintptr_t storyModesProg   = 0u;
    uint32_t  score            = 0u;
    bool      fullyValid       = false;
    uint32_t  sehCode          = 0u;
};

struct ScriptVmProbePod {
    ScriptVmProbeStage failStage       = ScriptVmProbeStage::None;
    bool      tlsOk                    = false;
    bool      tlsIdxReadOk             = false;
    uint32_t  tlsIdx                   = 0u;
    uint32_t  slotsScanned             = 0u;
    uint32_t  validCtxMatches          = 0u;
    uint32_t  tlsSlotUsed              = 0xFFFFFFFFu;
    uintptr_t tlsBlockAddr             = 0u;
    uint32_t  slot0Tid1454             = 0xFFFFFFFFu;
    uintptr_t ctxAddr                  = 0u;
    uintptr_t ctxVtbl                  = 0u;
    uint8_t   ctxStateBefore           = 0u;
    uintptr_t frameBase                = 0u;
    uintptr_t frameCur                 = 0u;
    uintptr_t frameEnd                 = 0u;
    bool      frameHeadroomOk          = false;
    uintptr_t argSp                    = 0u;
    bool      argStackOk               = false;
    uintptr_t ownerAddr                = 0u;
    uint8_t   ownerState8              = 0xFFu;
    uint32_t  ownerThreadId            = 0u;
    uintptr_t ownerHandler             = 0u;
    uint32_t  ownerScriptHash          = 0u;
    uint32_t  expectedThreadId         = 0u;
    uint32_t  expectedScriptHash       = 0u;
    bool      threadIdentityMatched    = false;
    uintptr_t rootProgram              = 0u;
    uintptr_t storyModesProgram        = 0u;
    uintptr_t loadedTableProgram       = 0u;
    uint32_t  codeSize                 = 0u;
    bool      bytecodeMatched          = false;
    bool      managerTypeMatched       = false;
    uintptr_t managerTypePtr           = 0u;
    bool      heapScanComplete         = false;
    uint64_t  heapScanBytes            = 0u;
    uint32_t  managerMatchCount        = 0u;
    uintptr_t managerObjPtr            = 0u;
    uint32_t  managerActiveChar        = 0u;
    int32_t   inFlightCount            = -1;
    uint32_t  sehExceptionCode         = 0u;
};

void probeSingleTlsSlotSeh(uintptr_t tlsSlots,
                           uint32_t slot,
                           uintptr_t imageBase,
                           uint32_t imageSize,
                           uint32_t expectedThreadId,
                           uint32_t expectedScriptHash,
                           TlsCandidatePod& cand) noexcept {
    cand = TlsCandidatePod{};
    cand.slot = slot;
    __try {
        if (slot >= kScriptTlsScanSlotCount || expectedThreadId == 0u || expectedScriptHash == 0u) return;
        const uintptr_t slotAddr = tlsSlots + static_cast<uintptr_t>(slot) * sizeof(uintptr_t);
        if (!isReadableRange(slotAddr, sizeof(uintptr_t))) return;
        const uintptr_t tlsBlock = readPodUnchecked<uintptr_t>(slotAddr);
        cand.tlsBlock = tlsBlock;
        if (tlsBlock < 0x10000u || !isReadableRange(tlsBlock + 0x1478u, sizeof(uintptr_t))) return;
        cand.score = 1u;

        const uintptr_t ctx = readPodUnchecked<uintptr_t>(tlsBlock + 0x1478u);
        cand.ctxAddr = ctx;
        if (!isReadableRange(ctx, 0x98u)) return;
        cand.score = 2u;

        const uintptr_t vtbl = readPodUnchecked<uintptr_t>(ctx);
        cand.ctxVtbl = vtbl;
        if (vtbl < imageBase || vtbl >= imageBase + static_cast<uintptr_t>(imageSize)) return;
        cand.score = 3u;

        cand.ownerAddr = readPodUnchecked<uintptr_t>(ctx + 0x08u);
        if (cand.ownerAddr < 0x10000u ||
            !isReadableRange(cand.ownerAddr + 0x2B8u, sizeof(uint32_t)) ||
            !isReadableRange(cand.ownerAddr + 0x344u, 0x3Cu)) {
            return;
        }
        cand.ownerScriptHash = readPodUnchecked<uint32_t>(cand.ownerAddr + 0x2B8u);
        cand.ownerState8     = readPodUnchecked<uint8_t>(cand.ownerAddr + 0x344u);
        cand.ownerThreadId   = readPodUnchecked<uint32_t>(cand.ownerAddr + 0x348u);
        cand.ownerHandler    = readPodUnchecked<uintptr_t>(cand.ownerAddr + 0x378u);
        if (cand.ownerState8 == 7u || cand.ownerHandler == 0u) return;
        // Independent identity match against SCRIPT::GET_ID_OF_THIS_THREAD (owner+0x348) and
        // SCRIPT::GET_HASH_OF_THIS_SCRIPT_NAME (owner+0x2B8) read inside the game's shifted TLS.
        if (cand.ownerThreadId != expectedThreadId || cand.ownerScriptHash != expectedScriptHash) return;
        cand.identityMatched = true;
        cand.score = 4u;

        cand.ctxState = readPodUnchecked<uint8_t>(ctx + 0x10u);
        if (cand.ctxState != 1u) return;
        cand.score = 5u;

        cand.frameBase = readPodUnchecked<uintptr_t>(ctx + 0x40u);
        cand.frameCur  = readPodUnchecked<uintptr_t>(ctx + 0x48u);
        cand.frameEnd  = readPodUnchecked<uintptr_t>(ctx + 0x58u);
        if (cand.frameBase < 0x10000u || cand.frameCur < cand.frameBase) return;
        cand.score = 6u;

        // 0x03DE1FE5-1FF3 executes int3 if frameCur + 0x38 >= frameEnd.
        if (cand.frameCur <= (std::numeric_limits<uintptr_t>::max)() - kScriptFrameEntryBytes &&
            (cand.frameCur + kScriptFrameEntryBytes) < cand.frameEnd) {
            cand.frameHeadroomOk = true;
            cand.score = 7u;
        } else {
            return;
        }

        // 0x03DE1FE4-0x100 copies 14 qword args (112 bytes) to [ctx+0x90].
        cand.argSp = readPodUnchecked<uintptr_t>(ctx + 0x90u);
        if (isWritableRange(cand.argSp, static_cast<std::size_t>(kScriptMethod155ArgCount) * sizeof(uint64_t))) {
            cand.argStackOk = true;
            cand.score = 8u;
        } else {
            return;
        }

        cand.rootProgram = readPodUnchecked<uintptr_t>(ctx + 0x20u);
        if (!isReadableRange(cand.rootProgram, 0x150u)) return;
        cand.score = 9u;

        cand.storyModesProg = findImportedProgram(cand.rootProgram, kScriptProgramStoryModes);
        if (cand.storyModesProg == 0u) return;
        cand.score      = 10u;
        cand.fullyValid = true;
    } __except (cand.sehCode = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        cand.fullyValid = false;
    }
}

void copyCandidateToPod(const TlsCandidatePod& c, ScriptVmProbePod& out) noexcept {
    out.tlsSlotUsed       = c.slot;
    out.tlsBlockAddr      = c.tlsBlock;
    out.ctxAddr           = c.ctxAddr;
    out.ctxVtbl           = c.ctxVtbl;
    out.ctxStateBefore    = c.ctxState;
    out.frameBase         = c.frameBase;
    out.frameCur          = c.frameCur;
    out.frameEnd          = c.frameEnd;
    out.frameHeadroomOk   = c.frameHeadroomOk;
    out.argSp             = c.argSp;
    out.argStackOk        = c.argStackOk;
    out.ownerAddr             = c.ownerAddr;
    out.ownerState8           = c.ownerState8;
    out.ownerThreadId         = c.ownerThreadId;
    out.ownerHandler          = c.ownerHandler;
    out.ownerScriptHash       = c.ownerScriptHash;
    out.threadIdentityMatched = c.identityMatched;
    out.rootProgram           = c.rootProgram;
    out.storyModesProgram = c.storyModesProg;
}

void probeLiveScriptVmPodSeh(uintptr_t imageBase,
                             uint32_t imageSize,
                             uint32_t expectedCharHash,
                             uint32_t expectedThreadId,
                             uint32_t expectedScriptHash,
                             ScriptVmProbePod& out) noexcept {
    out = ScriptVmProbePod{};
    out.expectedThreadId   = expectedThreadId;
    out.expectedScriptHash = expectedScriptHash;
    uintptr_t tlsSlots = 0u;
    __try {
        tlsSlots = static_cast<uintptr_t>(__readgsqword(0x58));
        if (tlsSlots == 0u) {
            out.failStage = ScriptVmProbeStage::TlsArrayNull;
            return;
        }

        const uintptr_t tlsIdxVa = imageBase + static_cast<uintptr_t>(mm::kRvaScriptTlsIndex);
        if (isReadableRange(tlsIdxVa, sizeof(uint32_t))) {
            out.tlsIdxReadOk = true;
            out.tlsIdx       = readPodUnchecked<uint32_t>(tlsIdxVa);
        }

        // Diagnostic-only sample of raw slot 0 +0x1454 thread id marker (mirrors VISE read_title_tls_thunk).
        if (isReadableRange(tlsSlots, sizeof(uintptr_t))) {
            const uintptr_t rawSlot0 = readPodUnchecked<uintptr_t>(tlsSlots);
            if (rawSlot0 >= 0x10000u && isReadableRange(rawSlot0 + 0x1454u, sizeof(uint32_t))) {
                out.slot0Tid1454 = readPodUnchecked<uint32_t>(rawSlot0 + 0x1454u);
            }
        }

        out.loadedTableProgram = findLoadedProgramDiagnostic(imageBase, kScriptProgramStoryModes);
    } __except (out.sehExceptionCode = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        out.failStage = ScriptVmProbeStage::SehException;
        return;
    }

    // Scan all 128 raw TLS slots (preferring PE _tls_index first, then 0..127) with per-slot SEH isolation.
    // DLL-mapped runners shift the title's TLS block to a non-zero raw slot; scanning all 128 slots and
    // requiring exactly one unique fully-validated live context avoids both slot-0 misses and ambiguity.
    TlsCandidatePod bestPartial{};
    TlsCandidatePod firstValid{};
    uintptr_t validCtxs[8]{};
    uint32_t  validCtxCount = 0u;

    auto visitSlot = [&](uint32_t slot) noexcept {
        ++out.slotsScanned;
        TlsCandidatePod cand{};
        probeSingleTlsSlotSeh(tlsSlots, slot, imageBase, imageSize, expectedThreadId, expectedScriptHash, cand);
        if (cand.sehCode != 0u && out.sehExceptionCode == 0u) {
            out.sehExceptionCode = cand.sehCode;
        }
        if (cand.fullyValid) {
            bool seenCtx = false;
            const uint32_t cap = (validCtxCount < 8u) ? validCtxCount : 8u;
            for (uint32_t i = 0u; i < cap; ++i) {
                if (validCtxs[i] == cand.ctxAddr) {
                    seenCtx = true;
                    break;
                }
            }
            if (!seenCtx) {
                if (validCtxCount == 0u) {
                    firstValid = cand;
                }
                if (validCtxCount < 8u) {
                    validCtxs[validCtxCount] = cand.ctxAddr;
                }
                ++validCtxCount;
            }
        } else if (cand.score > bestPartial.score) {
            bestPartial = cand;
        }
    };

    if (out.tlsIdxReadOk && out.tlsIdx < kScriptTlsScanSlotCount) {
        visitSlot(out.tlsIdx);
    }
    for (uint32_t slot = 0u; slot < kScriptTlsScanSlotCount; ++slot) {
        if (out.tlsIdxReadOk && slot == out.tlsIdx) continue;
        visitSlot(slot);
    }

    out.validCtxMatches = validCtxCount;
    if (validCtxCount == 0u) {
        if (bestPartial.score > 0u) {
            copyCandidateToPod(bestPartial, out);
        }
        if (bestPartial.score == 9u) {
            out.failStage = ScriptVmProbeStage::ProgramNotImported;
        } else if (bestPartial.score == 7u) {
            out.failStage = ScriptVmProbeStage::ArgStackNotWritable;
        } else if (bestPartial.score == 6u) {
            out.failStage = ScriptVmProbeStage::FrameHeadroomInsufficient;
        } else if (bestPartial.score == 4u) {
            out.failStage = ScriptVmProbeStage::CtxStateNotRunning;
        } else {
            out.failStage = ScriptVmProbeStage::TlsNoValidContext;
        }
        return;
    }

    copyCandidateToPod(firstValid, out);
    out.tlsOk = true;
    if (validCtxCount > 1u) {
        out.failStage = ScriptVmProbeStage::TlsAmbiguousContext;
        return;
    }

    __try {
        out.codeSize = readPodUnchecked<uint32_t>(out.storyModesProgram + 0xF8u);
        const uintptr_t codeBase = readPodUnchecked<uintptr_t>(out.storyModesProgram + 0xE8u);
        if (kScriptFuncMethod155Offset + kBytesFunc3B079C.size() <= out.codeSize &&
            isReadableRange(codeBase + kScriptFuncMethod155Offset, kBytesFunc3B079C.size())) {
            out.bytecodeMatched =
                (std::memcmp(reinterpret_cast<const void*>(codeBase + kScriptFuncMethod155Offset),
                             kBytesFunc3B079C.data(), kBytesFunc3B079C.size()) == 0);
        }
        if (!out.bytecodeMatched) {
            out.failStage = ScriptVmProbeStage::BytecodeMismatch;
            return;
        }

        const uintptr_t mgrType = resolveTypeRecord(out.storyModesProgram, kScriptManagerTypeIndex);
        if (mgrType != 0u && readPodUnchecked<uint64_t>(mgrType + 0x10u) == kScriptManagerTypeHash) {
            out.managerTypeMatched = true;
            out.managerTypePtr     = mgrType;
        } else {
            out.failStage = ScriptVmProbeStage::ManagerTypeMismatch;
            return;
        }

        const uintptr_t youngHeapVa = imageBase + static_cast<uintptr_t>(mm::kRvaScriptYoungHeap);
        const uintptr_t oldHeapVa   = imageBase + static_cast<uintptr_t>(mm::kRvaScriptOldHeap);
        if (!isReadableRange(youngHeapVa, sizeof(uintptr_t)) || !isReadableRange(oldHeapVa, sizeof(uintptr_t))) {
            out.heapScanComplete = false;
            out.failStage        = ScriptVmProbeStage::HeapScanIncomplete;
            return;
        }
        const uintptr_t youngHeap = readPodUnchecked<uintptr_t>(youngHeapVa);
        const uintptr_t oldHeap   = readPodUnchecked<uintptr_t>(oldHeapVa);
        if (youngHeap == 0u || oldHeap == 0u) {
            out.heapScanComplete = false;
            out.failStage        = ScriptVmProbeStage::HeapScanIncomplete;
            return;
        }

        HeapScanResult scan{};
        uintptr_t budget = kScriptHeapScanBudgetBytes;
        scanHeapForManager(oldHeap, out.managerTypePtr, budget, scan);
        if (scan.complete && youngHeap != oldHeap) {
            scanHeapForManager(youngHeap, out.managerTypePtr, budget, scan);
        }
        out.heapScanComplete  = scan.complete;
        out.heapScanBytes     = scan.scannedBytes;
        out.managerMatchCount = scan.matchCount;
        out.managerObjPtr     = (scan.complete && scan.matchCount == 1u) ? scan.firstObj : 0u;

        if (!out.heapScanComplete) {
            out.failStage = ScriptVmProbeStage::HeapScanIncomplete;
            return;
        }
        if (out.managerMatchCount == 0u) {
            out.failStage = ScriptVmProbeStage::ManagerNotFound;
            return;
        }
        if (out.managerMatchCount > 1u) {
            out.failStage = ScriptVmProbeStage::ManagerAmbiguous;
            return;
        }

        out.managerActiveChar = readPodUnchecked<uint32_t>(out.managerObjPtr + kScriptManagerOffActiveChar);
        const uintptr_t f20   = readPodUnchecked<uintptr_t>(out.managerObjPtr + kScriptManagerOffInFlight);
        if (isReadableRange(f20, 0x18u)) {
            out.inFlightCount = readPodUnchecked<int32_t>(f20 + 0x10u);
        }
        if (out.managerActiveChar != expectedCharHash) {
            out.failStage = ScriptVmProbeStage::ManagerCharMismatch;
            return;
        }
        if (out.inFlightCount != 0) {
            out.failStage = ScriptVmProbeStage::ManagerInFlight;
            return;
        }
        out.failStage = ScriptVmProbeStage::Ready;
    } __except (out.sehExceptionCode = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        out.failStage = ScriptVmProbeStage::SehException;
    }
}

void restoreVmStateGuarded(uintptr_t ctxAddr, uint8_t savedState) noexcept {
    __try {
        if (ctxAddr != 0u) {
            *reinterpret_cast<volatile uint8_t*>(ctxAddr + 0x10u) = savedState;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void invokeMethod155Seh(uintptr_t scriptCallVa,
                        uintptr_t ctxAddr,
                        uintptr_t programAddr,
                        const uint64_t* args,
                        uint32_t argc,
                        ScriptVmInvokeResult& resOut) noexcept {
    uint8_t savedState = 0u;
    __try {
        volatile uint8_t* statePtr = reinterpret_cast<volatile uint8_t*>(ctxAddr + 0x10u);
        savedState                 = *statePtr;
        resOut.stateBefore         = savedState;
        resOut.entered             = true;

        VmFunction fn{kScriptFuncMethod155Offset, 0u, programAddr};
        uint64_t dummyRet = 0ull;
        *statePtr         = 1u;
        reinterpret_cast<ScriptCallFn>(scriptCallVa)(ctxAddr, &fn, argc, args, &dummyRet, 0u);
        resOut.stateAfter = *statePtr;
        *statePtr         = savedState;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        resOut.faulted = true;
        if (resOut.entered) {
            restoreVmStateGuarded(ctxAddr, savedState);
        }
    }
}

class LiveScriptVmInvoker final : public IScriptVmInvoker {
public:
    ScriptVmProbeResult probeManager(const mm::TargetImageMatch& target,
                                     uint32_t expectedCharHash,
                                     uint32_t expectedThreadId,
                                     uint32_t expectedScriptHash) noexcept override {
        ScriptVmProbeResult out{};
        out.expectedThreadId   = expectedThreadId;
        out.expectedScriptHash = expectedScriptHash;
        if (!target.scriptVmMatched || target.imageBase == 0u || target.sizeOfImage == 0u) {
            out.failStage = ScriptVmProbeStage::AnchorsFailed;
            out.detail    = "Script VM anchors (0x03DE1F10 / 0x03DE1F2E) did not match";
            return out;
        }
        if (expectedThreadId == 0u || expectedScriptHash == 0u) {
            out.failStage = ScriptVmProbeStage::TlsNoValidContext;
            out.detail    = "Active game script thread identity (GET_ID_OF_THIS_THREAD / GET_HASH_OF_THIS_SCRIPT_NAME) unavailable";
            return out;
        }

        ScriptVmProbePod pod{};
        probeLiveScriptVmPodSeh(target.imageBase, target.sizeOfImage, expectedCharHash,
                                expectedThreadId, expectedScriptHash, pod);

        out.failStage             = pod.failStage;
        out.tlsOk                 = pod.tlsOk;
        out.tlsIdxReadOk          = pod.tlsIdxReadOk;
        out.tlsIdx                = pod.tlsIdx;
        out.slotsScanned          = pod.slotsScanned;
        out.validCtxMatches       = pod.validCtxMatches;
        out.tlsSlotUsed           = pod.tlsSlotUsed;
        out.tlsBlockAddr          = pod.tlsBlockAddr;
        out.slot0Tid1454          = pod.slot0Tid1454;
        out.ctxAddr               = pod.ctxAddr;
        out.ctxVtbl               = pod.ctxVtbl;
        out.ctxStateBefore        = pod.ctxStateBefore;
        out.frameBase             = pod.frameBase;
        out.frameCur              = pod.frameCur;
        out.frameEnd              = pod.frameEnd;
        out.frameHeadroomOk       = pod.frameHeadroomOk;
        out.argSp                 = pod.argSp;
        out.argStackOk            = pod.argStackOk;
        out.ownerAddr             = pod.ownerAddr;
        out.ownerState8           = pod.ownerState8;
        out.ownerThreadId         = pod.ownerThreadId;
        out.ownerHandler          = pod.ownerHandler;
        out.ownerScriptHash       = pod.ownerScriptHash;
        out.expectedThreadId      = pod.expectedThreadId;
        out.expectedScriptHash    = pod.expectedScriptHash;
        out.threadIdentityMatched = pod.threadIdentityMatched;
        out.rootProgram        = pod.rootProgram;
        out.storyModesProgram  = pod.storyModesProgram;
        out.loadedTableProgram = pod.loadedTableProgram;
        out.codeSize           = pod.codeSize;
        out.bytecodeMatched    = pod.bytecodeMatched;
        out.managerTypeMatched = pod.managerTypeMatched;
        out.managerTypePtr     = pod.managerTypePtr;
        out.heapScanComplete   = pod.heapScanComplete;
        out.heapScanBytes      = pod.heapScanBytes;
        out.managerMatchCount  = pod.managerMatchCount;
        out.managerObjPtr      = pod.managerObjPtr;
        out.managerActiveChar  = pod.managerActiveChar;
        out.inFlightCount      = pod.inFlightCount;
        out.sehExceptionCode   = pod.sehExceptionCode;

        switch (out.failStage) {
        case ScriptVmProbeStage::Ready:
            out.detail = "VM context, frame/arg headroom, func_3B079C bytecode, and unique manager singleton verified";
            break;
        case ScriptVmProbeStage::TlsArrayNull:
            out.detail = "Thread TLS array pointer (gs:[0x58]) is null";
            break;
        case ScriptVmProbeStage::TlsNoValidContext:
            out.detail = "No active game script VM context found across TLS slots 0..127";
            break;
        case ScriptVmProbeStage::TlsAmbiguousContext:
            out.detail = "Multiple distinct active script VM contexts found across TLS slots 0..127 (ambiguous)";
            break;
        case ScriptVmProbeStage::CtxStateNotRunning:
            out.detail = "Script VM context state byte [+0x10] is not 1";
            break;
        case ScriptVmProbeStage::FrameHeadroomInsufficient:
            out.detail = "Script VM frame stack lacks 0x38-byte headroom before frameEnd (+0x58)";
            break;
        case ScriptVmProbeStage::ArgStackNotWritable:
            out.detail = "Script VM argument stack pointer (+0x90) lacks 112 writable bytes";
            break;
        case ScriptVmProbeStage::ProgramNotImported:
            out.detail = "Active script thread does not import gamemodes.story000 (0x0E8E47D1)";
            break;
        case ScriptVmProbeStage::BytecodeMismatch:
            out.detail = "gamemodes.story000 func_3B079C bytecode anchor mismatch";
            break;
        case ScriptVmProbeStage::ManagerTypeMismatch:
            out.detail = "Personal-vehicle manager type 1233 (0x2C8CD7BD1508EAF5) mismatch";
            break;
        case ScriptVmProbeStage::HeapScanIncomplete:
            out.detail = "Script heap scan hit budget/region boundary before finishing (uniqueness unproven)";
            break;
        case ScriptVmProbeStage::ManagerNotFound:
            out.detail = "No live personal-vehicle manager singleton found on script heap";
            break;
        case ScriptVmProbeStage::ManagerAmbiguous:
            out.detail = "Multiple personal-vehicle manager objects found on script heap (ambiguous)";
            break;
        case ScriptVmProbeStage::ManagerCharMismatch:
            out.detail = "Personal-vehicle manager f_124 character does not match active player character";
            break;
        case ScriptVmProbeStage::ManagerInFlight:
            out.detail = "Personal-vehicle manager f_20 in-flight set is not empty";
            break;
        case ScriptVmProbeStage::SehException:
            out.detail = "SEH exception caught during read-only script VM probe";
            break;
        default:
            out.detail = "Script VM preflight failed";
            break;
        }
        return out;
    }

    ScriptVmInvokeResult invokeMethod155(const mm::TargetImageMatch& target,
                                         const ScriptVmProbeResult& probe,
                                         const std::array<uint64_t, 14u>& args) noexcept override {
        ScriptVmInvokeResult res{};
        const uintptr_t scriptCallVa = target.scriptVmVa(mm::kRvaScriptCall);
        if (scriptCallVa == 0u || probe.ctxAddr == 0u || probe.storyModesProgram == 0u || args[0u] == 0u) {
            res.detail = "Invalid script_call VA or VM probe state";
            return res;
        }
        invokeMethod155Seh(scriptCallVa, probe.ctxAddr, probe.storyModesProgram,
                           args.data(), static_cast<uint32_t>(args.size()), res);
        if (res.faulted) {
            res.detail = "SEH fault inside script_call(0x03DE1F10) — Game PnS path latched OFF for session; do NOT save";
        } else if (res.stateAfter != 2u) {
            char buf[160]{};
            std::snprintf(buf, sizeof(buf),
                          "script_call(0x03DE1F10) left ctx+0x10=%u (expected 2) — Game PnS path latched OFF; do NOT save",
                          static_cast<unsigned>(res.stateAfter));
            res.detail = buf;
        } else {
            res.detail = "script_call(0x03DE1F10) -> gamemodes.story000::func_3B079C returned cleanly (state=2)";
        }
        return res;
    }
};

LiveScriptVmInvoker& defaultLiveVmInvoker() noexcept {
    static LiveScriptVmInvoker g_liveInvoker;
    return g_liveInvoker;
}

const char* pnsPhaseName(GamePnsRegPhase p) noexcept {
    switch (p) {
    case GamePnsRegPhase::Idle:             return "Idle";
    case GamePnsRegPhase::StrippingTracker: return "StrippingTracker";
    case GamePnsRegPhase::Polling:          return "Polling";
    case GamePnsRegPhase::Completed:        return "Completed";
    case GamePnsRegPhase::Failed:           return "Failed";
    default:                                return "Unknown";
    }
}

std::atomic<uint32_t> g_pnsReportFileSeq{0u};

}  // namespace

std::array<uint64_t, 14u> buildGamePnsMethod155Args(uintptr_t managerObjPtr,
                                                    const EntityHandle16& vehHandle) noexcept {
    return {
        static_cast<uint64_t>(managerObjPtr),       // args[0]  hidden this (type_2C8CD7BD1508EAF5*)
        vehHandle.lo,                               // args[1]  p1 (EntityHandle16 lo)
        vehHandle.hi,                               // args[2]  p2 (EntityHandle16 hi)
        0ull,                                       // args[3]  p3
        0ull,                                       // args[4]  p4
        0ull,                                       // args[5]  p5 (0 = standard PnS non-delete store)
        1ull,                                       // args[6]  p6 (bGrabFromOtherScript = true)
        0ull,                                       // args[7]  p7
        0ull,                                       // args[8]  p8 (0 = generic store path; skips unproven cross-char branch)
        1ull,                                       // args[9]  p9 (1 = show official in-game localized HUD toast)
        0ull,                                       // args[10] p10 (0 = free / 0x82F1E033, no money deduction)
        0ull,                                       // args[11] p11 (0 = enforce IS_VEHICLE_DRIVEABLE)
        0ull,                                       // args[12] p12
        static_cast<uint64_t>(kScriptPnsReasonHash) // args[13] p13 (0x59F0B5B9)
    };
}

// A missing registry reference is diagnostic only. The script's free-slot
// picker counts children independently of the active-personal lookup.
static bool suspectStaleSlotZero(const VehicleInfoSnapshot& snap,
                                 const PersonalVehicleSlotEntry& slot) {
    if (slot.slotHash != kSlotIdVehicle0 || slot.vehOwnerChar() != kCharHashJason ||
        slot.committedByte44 != 0u || !slot.guidValid() || !slot.itemHash ||
        !slot.vehInstId() || isExclusiveStoryInstId(slot.vehInstId()) || !slot.vehStateId() ||
        !snap.hasStoredRegistry || !snap.storedRegistryCount ||
        snap.storedRegistryCount != snap.storedEntries.size()) {
        return false;
    }
    return std::all_of(snap.storedEntries.begin(), snap.storedEntries.end(), [&](const auto& e) {
        return e.hasRawBytes && e.stateId != 0u && e.stateId != slot.vehStateId();
    });
}

bool checkGamePnsDestinationPreflight(const VehicleInfoSnapshot& snap,
                                      const PersonalVehicleSlotState& tree,
                                      uint32_t activeCharHash,
                                      uint32_t targetVehInstId,
                                      bool& hadActivePersonalOut,
                                      uint32_t& oldPersonalInstIdOut,
                                      bool& hasGarageDestOut,
                                      std::string& reasonOut) {
    hadActivePersonalOut = false;
    oldPersonalInstIdOut = 0u;
    hasGarageDestOut     = false;
    reasonOut.clear();

    if (activeCharHash == 0u) {
        reasonOut = "Refused: active character hash is zero";
        return false;
    }

    const uint32_t expectedPropRoot =
        (activeCharHash == kCharHashJason) ? kItemPropertyStorageJason :
        (activeCharHash == kCharHashLucia) ? kItemPropertyStorageLucia : 0u;

    bool inExpectedPropRoot = false;
    uint32_t expectedPropDepth = 0u;
    for (const auto& pn : snap.propertyGarageNodes) {
        if (inExpectedPropRoot && pn.depth <= expectedPropDepth) {
            inExpectedPropRoot = false;
        }
        if (expectedPropRoot != 0u && pn.itemHash == expectedPropRoot) {
            inExpectedPropRoot = true;
            expectedPropDepth  = pn.depth;
            continue;
        }
        if (inExpectedPropRoot &&
            (pn.itemHash == kItemPropertyGarageContainer ||
             pn.slotHash == kSlotGaragePrimary ||
             pn.slotHash == kSlotGarageSecondary ||
             pn.slotHash == kSlotGarageVehicleList)) {
            hasGarageDestOut = true;
            break;
        }
    }

    const PersonalVehicleSlotEntry* stale = nullptr;
    for (const auto& s : tree.slots) {
        if (!s.found || !s.hasVehMeta) continue;
        if (s.vehOwnerChar() != activeCharHash) continue;
        if (suspectStaleSlotZero(snap, s)) {
            stale = &s;
            continue; // Look for a separate parkable car before reporting this blocker.
        }
        const uint32_t existingInst = s.vehInstId();
        if (targetVehInstId != 0u && existingInst == targetVehInstId) {
            continue;
        }
        hadActivePersonalOut = true;
        oldPersonalInstIdOut = existingInst;
        break;
    }

    if (!hadActivePersonalOut && stale) {
        char buf[192]{};
        std::snprintf(buf, sizeof(buf),
                      "Refused: possible stale personal slot 0 (inst=0x%08X byte44=0 state=0x%08X missing). Use a clean pre-test save",
                      stale->vehInstId(), stale->vehStateId());
        reasonOut = buf;
        return false;
    }

    if (!hadActivePersonalOut) {
        const uint32_t persistentCount = countPersistentOwnedVehicles(snap);
        if (persistentCount >= 15u) {
            char buf[192]{};
            std::snprintf(buf, sizeof(buf),
                          "Refused: persistent vehicle storage is at cap (%u/15) — free a garage slot before registering",
                          persistentCount);
            reasonOut = buf;
            return false;
        }
        return true;
    }

    char buf[240]{};
    std::snprintf(buf, sizeof(buf),
                  "Refused: active character already has a personal car (inst=0x%08X). Park your current personal car in a garage first (park-first active), then register",
                  oldPersonalInstIdOut);
    reasonOut = buf;
    return false;
}

void scanHeapForManagerWithQuery(uintptr_t heapStart,
                                 uintptr_t managerTypePtr,
                                 uintptr_t& budgetRemaining,
                                 HeapRegionQueryFn queryFn,
                                 HeapScanResult& scanOut) noexcept {
    if (heapStart == 0u || managerTypePtr == 0u || !queryFn) {
        scanOut.complete = false;
        return;
    }
    HeapRegionInfo initial{};
    if (!queryFn(heapStart, initial) || initial.allocationBase == 0u) {
        scanOut.complete = false;
        return;
    }
    const uintptr_t allocBase = initial.allocationBase;

    for (uint32_t i = 0u; i < scanOut.scannedAllocCount; ++i) {
        if (scanOut.scannedAllocBases[i] == allocBase) {
            return;  // Already scanned this allocation base (deduplicate young/old overlap)
        }
    }
    if (scanOut.scannedAllocCount < 4u) {
        scanOut.scannedAllocBases[scanOut.scannedAllocCount++] = allocBase;
    }

    for (uintptr_t at = allocBase;;) {
        HeapRegionInfo region{};
        if (!queryFn(at, region)) {
            scanOut.complete = false;
            return;
        }
        if (region.allocationBase != allocBase) {
            return;  // Reached next distinct allocation cleanly
        }
        const uintptr_t regionBase = region.baseAddress;
        if (region.regionSize == 0u ||
            regionBase > at ||
            regionBase > (std::numeric_limits<uintptr_t>::max)() - region.regionSize) {
            scanOut.complete = false;
            return;
        }
        const uintptr_t regionEnd = regionBase + region.regionSize;
        if (regionEnd <= at) {
            scanOut.complete = false;
            return;
        }

        if (region.readableRw) {
            const uintptr_t span = regionEnd - at;
            if (budgetRemaining == 0u) {
                scanOut.complete = false;
                return;
            }
            const uintptr_t toScan = (span <= budgetRemaining) ? span : budgetRemaining;
            const bool truncated   = (toScan < span);
            budgetRemaining -= toScan;
            scanOut.scannedBytes += static_cast<uint64_t>(toScan);
            const uintptr_t limit = at + toScan;
            if (toScan >= kScriptManagerObjectSize) {
                const uintptr_t lastObj = limit - kScriptManagerObjectSize;
                for (uintptr_t obj = at; obj <= lastObj; obj += 8u) {
                    const uintptr_t typePtr = readPodUnchecked<uintptr_t>(obj) & kScriptHeapHeaderMask;
                    if (typePtr != managerTypePtr) continue;
                    const uintptr_t f18 = readPodUnchecked<uintptr_t>(obj + kScriptManagerOffRecordMap);
                    const uintptr_t f20 = readPodUnchecked<uintptr_t>(obj + kScriptManagerOffInFlight);
                    if (f18 == 0u || f20 == 0u) continue;
                    if (!isReadableRange(f18, 0x18u) || !isReadableRange(f20, 0x18u)) continue;

                    bool dup = false;
                    const uint32_t cap = (scanOut.matchCount < 8u) ? scanOut.matchCount : 8u;
                    for (uint32_t m = 0u; m < cap; ++m) {
                        if (scanOut.matchedObjs[m] == obj) {
                            dup = true;
                            break;
                        }
                    }
                    if (dup) continue;
                    if (scanOut.matchCount == 0u) {
                        scanOut.firstObj = obj;
                    }
                    if (scanOut.matchCount < 8u) {
                        scanOut.matchedObjs[scanOut.matchCount] = obj;
                    }
                    ++scanOut.matchCount;
                }
            }
            if (truncated) {
                scanOut.complete = false;
                return;
            }
        }
        at = regionEnd;
    }
}

bool evaluateGamePnsCompletion(const PersonalVehicleSlotState& tree,
                               uint32_t activeCharHash,
                               uint32_t playerInvId,
                               uint32_t liveInstId,
                               bool bindReadbackOk,
                               uint32_t bindInvId,
                               uint64_t bindRawLo,
                               uint64_t bindRawHi,
                               uint32_t& slotHashOut,
                               uint32_t& itemHashOut,
                               uint32_t& stateIdOut,
                               uint64_t& guidLoOut,
                               uint64_t& guidHiOut) {
    slotHashOut = 0u;
    itemHashOut = 0u;
    stateIdOut  = 0u;
    guidLoOut   = 0u;
    guidHiOut   = 0u;

    if (!tree.inventoryLoaded || !tree.personalFound || liveInstId == 0u ||
        activeCharHash == 0u || playerInvId == 0u || playerInvId == 0xFFFFFFFFu || !bindReadbackOk) {
        return false;
    }

    const PersonalVehicleSlotEntry* slot = tree.findModifiableByInstId(liveInstId);
    if (!slot || !slot->found || slot->guidLo == 0u || slot->guidHi == 0u || !slot->hasVehMeta) return false;
    if (slot->vehOwnerChar() != activeCharHash) return false;
    if (slot->vehStateId() == 0u) return false;
    if (bindRawLo == 0u || bindRawHi == 0u) return false;

    slotHashOut = slot->slotHash;
    itemHashOut = slot->itemHash;
    stateIdOut  = slot->vehStateId();
    guidLoOut   = slot->guidLo;
    guidHiOut   = slot->guidHi;

    return bindInvId == playerInvId &&
           bindRawLo == slot->guidLo &&
           bindRawHi == slot->guidHi;
}

namespace {

bool hasForbiddenTrackerRuntimeHash(const std::vector<uint32_t>& mods, uint32_t removedTrackerMod) noexcept {
    for (uint32_t m : mods) {
        if (isLockedTrackerMod(m)) return true;
        if (removedTrackerMod != 0u && m == removedTrackerMod) return true;
    }
    return false;
}

bool hasLockedTrackerStorageHash(const std::vector<uint32_t>& items) noexcept {
    for (uint32_t k : items) {
        if (k == kTrackerStorageLockedA || k == kTrackerStorageLockedB) return true;
    }
    return false;
}

bool hasConflictingStateIdRef(const VehicleInfoSnapshot& snap,
                              uint32_t stateId,
                              uint64_t expectedGuidLo,
                              uint64_t expectedGuidHi) noexcept {
    if (stateId == 0u) return false;
    auto scan = [&](const std::vector<InventorySnapshotNode>& nodes) -> bool {
        for (const auto& n : nodes) {
            if (n.hasVehMeta && n.vehMetaWords[6u] == stateId) {
                if (n.guidLo != expectedGuidLo || n.guidHi != expectedGuidHi) {
                    return true;
                }
            }
        }
        return false;
    };
    return scan(snap.vehicleStorageNodes) || scan(snap.propertyGarageNodes);
}

bool completeLiveFittedMods(const VehicleInfoSnapshot& v) noexcept {
    const auto& st = v.structs;
    return v.hasScriptModItems &&
           v.scriptModItemCount == v.scriptModItems.size() &&
           st.anchorsMatched &&
           st.hasInvComp &&
           st.invCompModCount <= kVehDiagMaxCompMods &&
           st.invCompModCount == st.invCompModItems.size() &&
           v.scriptModItems == st.invCompModItems;
}

}  // namespace

bool checkDetailedStoredStatePreflight(const VehicleInfoSnapshot& beforeSnap,
                                       std::string& reasonOut) {
    reasonOut.clear();
    if (!beforeSnap.hasStoredRegistry) {
        reasonOut = "Refused: stored vehicle state registry unreadable — failing closed";
        return false;
    }
    if (beforeSnap.storedEntries.size() != beforeSnap.storedRegistryCount) {
        reasonOut = "Refused: stored vehicle state registry was incomplete/truncated — failing closed";
        return false;
    }
    uint32_t detailedCount = 0u;
    bool liveMatchDetailed = false;
    const uint32_t liveKey = (beforeSnap.hasCurrentVehItem && beforeSnap.currentVehItem != 0u)
                                 ? beforeSnap.currentVehItem
                                 : beforeSnap.structs.invCompBoundKey;
    for (const auto& e : beforeSnap.storedEntries) {
        if (e.detailedActive) ++detailedCount;
        if (beforeSnap.structs.hasEntityFieldF8 && beforeSnap.structs.entityFieldF8 != 0u &&
            liveKey != 0u && e.entityFieldF8 == beforeSnap.structs.entityFieldF8 &&
            e.itemKey18 == liveKey && e.detailedActive) {
            liveMatchDetailed = true;
        }
    }
    if (!liveMatchDetailed && detailedCount >= kMaxDetailedStoredVehicleStates) {
        char buf[160]{};
        std::snprintf(buf, sizeof(buf),
                      "Refused: detailed stored vehicle state pool is full (%u/%u) — cannot guarantee persistence",
                      detailedCount, kMaxDetailedStoredVehicleStates);
        reasonOut = buf;
        return false;
    }
    return true;
}

PreRefreshVerdict evaluatePreRefreshStoredState(const VehicleInfoSnapshot& snap,
                                                const PersonalVehicleSlotState& tree,
                                                const EntityHandle16& expectedVeh,
                                                uint32_t observedInstId,
                                                uint32_t observedSlotHash,
                                                uint32_t observedStateId,
                                                uint64_t observedGuidLo,
                                                uint64_t observedGuidHi,
                                                uint32_t removedTrackerMod,
                                                bool& alreadyDetailedOut,
                                                std::string& reasonOut) {
    alreadyDetailedOut = false;
    reasonOut.clear();

    if (observedStateId == 0u || observedInstId == 0u) {
        reasonOut = "bound stateId or instId is zero";
        return PreRefreshVerdict::FailClosed;
    }
    if (!snap.inventoryLoaded || snap.inventoryTruncated) {
        reasonOut = "post-bind inventory snapshot unavailable or truncated";
        return PreRefreshVerdict::FailClosed;
    }
    if (snap.currentVeh != expectedVeh || snap.targetVeh != expectedVeh) {
        reasonOut = "live vehicle handle changed after bind";
        return PreRefreshVerdict::FailClosed;
    }
    if (!snap.hasTrackerModItem || snap.trackerModItem != 0u) {
        reasonOut = "tracker slot non-zero or unreadable after bind";
        return PreRefreshVerdict::FailClosed;
    }
    const PersonalVehicleSlotEntry* bound = tree.findModifiableByInstId(observedInstId);
    if (!bound || !bound->found || bound->slotHash != observedSlotHash ||
        bound->vehStateId() != observedStateId ||
        bound->guidLo != observedGuidLo || bound->guidHi != observedGuidHi) {
        reasonOut = "bound personal slot changed before stored-state refresh";
        return PreRefreshVerdict::FailClosed;
    }
    if (bound->hasChildSlot(kVehSlotTracker) ||
        bound->hasChildItem(kTrackerStorageLockedA) ||
        bound->hasChildItem(kTrackerStorageLockedB)) {
        reasonOut = "bound personal slot still contains tracker child";
        return PreRefreshVerdict::FailClosed;
    }
    if (!snap.hasStoredRegistry || snap.storedEntries.size() != snap.storedRegistryCount) {
        reasonOut = "stored vehicle state registry unreadable or truncated";
        return PreRefreshVerdict::FailClosed;
    }

    uint32_t matchCount = 0u;
    uint32_t detailedCount = 0u;
    const StoredVehicleEntryDiag* matched = nullptr;
    for (const auto& e : snap.storedEntries) {
        if (e.detailedActive) ++detailedCount;
        if (e.stateId == observedStateId) {
            ++matchCount;
            matched = &e;
        }
    }
    if (matchCount != 1u || !matched) {
        char buf[128]{};
        std::snprintf(buf, sizeof(buf),
                      "expected 1 stored vehicle state for 0x%08X, found %u",
                      observedStateId, matchCount);
        reasonOut = buf;
        return PreRefreshVerdict::FailClosed;
    }
    if (hasConflictingStateIdRef(snap, observedStateId, observedGuidLo, observedGuidHi)) {
        reasonOut = "conflicting inventory reference shares bound stateId";
        return PreRefreshVerdict::FailClosed;
    }
    alreadyDetailedOut = matched->detailedActive;
    if (!alreadyDetailedOut && detailedCount >= kMaxDetailedStoredVehicleStates) {
        char buf[128]{};
        std::snprintf(buf, sizeof(buf),
                      "detailed stored state pool full (%u/%u); refusing promotion",
                      detailedCount, kMaxDetailedStoredVehicleStates);
        reasonOut = buf;
        return PreRefreshVerdict::FailClosed;
    }
    // Wait on transient post-Method_155 settling (isStolen clearing or slot-0x232D2B5F mod strip landing).
    if (!snap.hasIsStolen || snap.isStolen) {
        reasonOut = snap.hasIsStolen ? "vehicle still marked stolen" : "VEHICLE::IS_VEHICLE_STOLEN unreadable";
        return snap.hasIsStolen ? PreRefreshVerdict::RetryPending : PreRefreshVerdict::FailClosed;
    }
    if (!completeLiveFittedMods(snap)) {
        reasonOut = "live script and fitted mod lists not yet settled";
        return PreRefreshVerdict::RetryPending;
    }
    if (hasForbiddenTrackerRuntimeHash(snap.scriptModItems, removedTrackerMod) ||
        hasLockedTrackerStorageHash(snap.structs.invCompStorageItems)) {
        reasonOut = "tracker runtime or storage hash still present on live vehicle";
        return PreRefreshVerdict::FailClosed;
    }
    return PreRefreshVerdict::Ready;
}

bool verifyStoredStatePersistence(const VehicleInfoSnapshot& postSnap,
                                  const PersonalVehicleSlotState& postTree,
                                  const EntityHandle16& expectedVeh,
                                  uint32_t activeCharHash,
                                  uint32_t playerInvId,
                                  uint32_t observedInstId,
                                  uint32_t observedSlotHash,
                                  uint32_t observedStateId,
                                  uint64_t observedGuidLo,
                                  uint64_t observedGuidHi,
                                  uint32_t removedTrackerMod,
                                  StoredStatePersistenceCheck& out) {
    out = StoredStatePersistenceCheck{};

    if (!postSnap.inventoryLoaded || postSnap.inventoryTruncated) {
        out.detail = "post-refresh inventory snapshot unavailable or truncated";
        return false;
    }
    if (postSnap.currentVeh != expectedVeh || postSnap.targetVeh != expectedVeh) {
        out.detail = "live vehicle handle changed during stored-state refresh";
        return false;
    }
    if (!postSnap.hasTrackerModItem || postSnap.trackerModItem != 0u) {
        out.detail = "tracker slot non-zero or unreadable after refresh";
        return false;
    }
    if (!postSnap.hasIsStolen || postSnap.isStolen) {
        out.detail = postSnap.hasIsStolen ? "vehicle isStolen still true after refresh"
                                          : "VEHICLE::IS_VEHICLE_STOLEN unreadable after refresh";
        return false;
    }
    if (!postSnap.entityItemBinding.bound() ||
        postSnap.entityItemBinding.invId != playerInvId ||
        unrotateScriptGuidHalf(postSnap.entityItemBinding.guidLo) != observedGuidLo ||
        unrotateScriptGuidHalf(postSnap.entityItemBinding.guidHi) != observedGuidHi) {
        out.detail = "entity item binding changed or unbound after refresh";
        return false;
    }
    const PersonalVehicleSlotEntry* bound = postTree.findModifiableByInstId(observedInstId);
    if (!bound || !bound->found ||
        bound->slotHash != observedSlotHash ||
        bound->vehOwnerChar() != activeCharHash ||
        bound->vehStateId() != observedStateId ||
        bound->guidLo != observedGuidLo ||
        bound->guidHi != observedGuidHi) {
        out.detail = "personal vehicle slot binding changed after refresh";
        return false;
    }
    if (bound->hasChildSlot(kVehSlotTracker) ||
        bound->hasChildItem(kTrackerStorageLockedA) ||
        bound->hasChildItem(kTrackerStorageLockedB)) {
        out.detail = "bound personal slot contains tracker child after refresh";
        return false;
    }
    if (!completeLiveFittedMods(postSnap)) {
        out.detail = "live script and fitted component mod lists incomplete or mismatched";
        return false;
    }
    out.liveModCount = static_cast<uint32_t>(postSnap.structs.invCompModItems.size());
    if (hasForbiddenTrackerRuntimeHash(postSnap.scriptModItems, removedTrackerMod)) {
        out.detail = "locked or removed tracker runtime hash still present on live vehicle";
        return false;
    }
    if (hasLockedTrackerStorageHash(postSnap.structs.invCompStorageItems)) {
        out.detail = "locked tracker storage hash still present in live vehicle storage";
        return false;
    }
    if (!postSnap.hasStoredRegistry || postSnap.storedEntries.size() != postSnap.storedRegistryCount) {
        out.detail = "stored vehicle state registry unreadable or truncated after refresh";
        return false;
    }
    if (hasConflictingStateIdRef(postSnap, observedStateId, observedGuidLo, observedGuidHi)) {
        out.detail = "conflicting inventory reference shares bound stateId after refresh";
        return false;
    }

    uint32_t matchCount = 0u;
    const StoredVehicleEntryDiag* matched = nullptr;
    for (const auto& e : postSnap.storedEntries) {
        if (e.stateId == observedStateId) {
            ++matchCount;
            matched = &e;
        }
    }
    if (matchCount != 1u || !matched) {
        char buf[128]{};
        std::snprintf(buf, sizeof(buf),
                      "expected 1 stored state for 0x%08X after refresh, found %u",
                      observedStateId, matchCount);
        out.detail = buf;
        return false;
    }
    out.stateFound     = true;
    out.detailedActive = matched->detailedActive;
    out.storedModCap   = matched->modCap;
    out.storedModCount = matched->modCount;

    if (!matched->detailedActive) {
        out.detail = "stored vehicle state detailed bit 2 not set after refresh";
        return false;
    }
    if (!matched->hasModList || matched->modCount != matched->modItems.size() ||
        matched->modCount > matched->modCap) {
        out.detail = "stored vehicle state mod array unreadable, truncated, or invalid header";
        return false;
    }
    if (hasForbiddenTrackerRuntimeHash(matched->modItems, removedTrackerMod)) {
        out.detail = "stored vehicle state mod array still contains locked or removed tracker hash";
        return false;
    }
    if (matched->modItems.size() != postSnap.structs.invCompModItems.size()) {
        char buf[128]{};
        std::snprintf(buf, sizeof(buf),
                      "stored mod count %u != live fitted mod count %u",
                      matched->modCount, out.liveModCount);
        out.detail = buf;
        return false;
    }
    std::vector<uint32_t> storedSorted = matched->modItems;
    std::vector<uint32_t> liveSorted   = postSnap.structs.invCompModItems;
    std::sort(storedSorted.begin(), storedSorted.end());
    std::sort(liveSorted.begin(), liveSorted.end());
    if (storedSorted != liveSorted) {
        out.detail = "stored vehicle state mod multiset does not match live post-VM fitted mods";
        return false;
    }

    out.ok     = true;
    out.detail = "stored state refreshed, detailed=1, mod multiset matches live vehicle with zero tracker hashes";
    return true;
}

std::string formatGamePnsRegReport(const GamePnsRegSession& s) {
    std::ostringstream ss;
    char buf[768]{};

    ss << "Kuro MDRenu Vehicle Registration Report (v0.2.4, Game PnS Script Path)\n";
    ss << "path=GamePns_Method155 runId=" << s.runId
       << " phase=" << pnsPhaseName(s.phase)
       << " startedMs=" << s.startedAtMs
       << " lastPollMs=" << s.lastPollAtMs
       << " polls=" << s.pollCount << "\n";
    ss << "summary=" << s.summary << "\n";

    const char* charLbl = labelKnownVehicleHash(s.activeCharHash);
    std::snprintf(buf, sizeof(buf),
                  "vehHandle=0x%016llX:%016llX playerPed=0x%016llX:%016llX playerInvId=0x%08X model=0x%016llX class=%d activeChar=0x%08X(%s)\n",
                  static_cast<unsigned long long>(s.vehHandle.lo),
                  static_cast<unsigned long long>(s.vehHandle.hi),
                  static_cast<unsigned long long>(s.playerPed.lo),
                  static_cast<unsigned long long>(s.playerPed.hi),
                  s.playerInvId,
                  static_cast<unsigned long long>(s.modelHash),
                  s.vehClass,
                  s.activeCharHash,
                  charLbl ? charLbl : "unknown");
    ss << buf;

    std::snprintf(buf, sizeof(buf),
                  "destPreflight: persistentVehCount=%u/15 hadActivePersonal=%d oldInstId=0x%08X hasGarageDest=%d\n",
                  s.persistentVehCount,
                  s.hadActivePersonal ? 1 : 0,
                  s.oldPersonalInstId,
                  s.hasGarageDest ? 1 : 0);
    ss << buf;

    std::snprintf(buf, sizeof(buf),
                  "tracker: before=0x%08X after=0x%08X removeCalled=%d stillPresent=%d decorCleared=%d hotwireCleared=%d\n",
                  s.trackerModBefore, s.trackerModAfter,
                  s.trackerRemoveCalled ? 1 : 0,
                  s.trackerStillPresent ? 1 : 0,
                  s.trackerDecorCleared ? 1 : 0,
                  s.hotwireCleared ? 1 : 0);
    ss << buf;

    std::snprintf(buf, sizeof(buf),
                  "vmProbe: stage=%s recheck=%d tlsOk=%d(slot=%u validCtx=%u scanned=%u tlsIdx=%u[ok=%d] slot0Tid=0x%08X) "
                  "ctx=0x%llX(state=%u vtbl=0x%llX) frameOk=%d argOk=%d root=0x%llX storyModes=0x%llX(codeSz=0x%X) "
                  "loadedTbl=0x%llX bytecode3B079C=%d mgrTypeOk=%d heapOk=%d(bytes=%llu) mgrMatches=%u mgrObj=0x%llX "
                  "mgrChar=0x%08X inFlight=%d seh=0x%08X detail=%s\n",
                  scriptVmProbeStageName(s.vmProbe.failStage),
                  s.vmProbe.isRecheck ? 1 : 0,
                  s.vmProbe.tlsOk ? 1 : 0,
                  s.vmProbe.tlsSlotUsed,
                  s.vmProbe.validCtxMatches,
                  s.vmProbe.slotsScanned,
                  s.vmProbe.tlsIdx,
                  s.vmProbe.tlsIdxReadOk ? 1 : 0,
                  s.vmProbe.slot0Tid1454,
                  static_cast<unsigned long long>(s.vmProbe.ctxAddr),
                  static_cast<unsigned>(s.vmProbe.ctxStateBefore),
                  static_cast<unsigned long long>(s.vmProbe.ctxVtbl),
                  s.vmProbe.frameHeadroomOk ? 1 : 0,
                  s.vmProbe.argStackOk ? 1 : 0,
                  static_cast<unsigned long long>(s.vmProbe.rootProgram),
                  static_cast<unsigned long long>(s.vmProbe.storyModesProgram),
                  s.vmProbe.codeSize,
                  static_cast<unsigned long long>(s.vmProbe.loadedTableProgram),
                  s.vmProbe.bytecodeMatched ? 1 : 0,
                  s.vmProbe.managerTypeMatched ? 1 : 0,
                  s.vmProbe.heapScanComplete ? 1 : 0,
                  static_cast<unsigned long long>(s.vmProbe.heapScanBytes),
                  s.vmProbe.managerMatchCount,
                  static_cast<unsigned long long>(s.vmProbe.managerObjPtr),
                  s.vmProbe.managerActiveChar,
                  s.vmProbe.inFlightCount,
                  s.vmProbe.sehExceptionCode,
                  s.vmProbe.detail.c_str());
    ss << buf;

    std::snprintf(buf, sizeof(buf),
                  "vmProbeRaw: tlsBlock=0x%llX frame=[base=0x%llX cur=0x%llX end=0x%llX] argSp=0x%llX "
                  "owner=0x%llX(state8=%u tid=0x%08X[exp=0x%08X] handler=0x%llX scriptHash=0x%08X[exp=0x%08X] idMatch=%d)\n",
                  static_cast<unsigned long long>(s.vmProbe.tlsBlockAddr),
                  static_cast<unsigned long long>(s.vmProbe.frameBase),
                  static_cast<unsigned long long>(s.vmProbe.frameCur),
                  static_cast<unsigned long long>(s.vmProbe.frameEnd),
                  static_cast<unsigned long long>(s.vmProbe.argSp),
                  static_cast<unsigned long long>(s.vmProbe.ownerAddr),
                  static_cast<unsigned>(s.vmProbe.ownerState8),
                  s.vmProbe.ownerThreadId,
                  s.vmProbe.expectedThreadId,
                  static_cast<unsigned long long>(s.vmProbe.ownerHandler),
                  s.vmProbe.ownerScriptHash,
                  s.vmProbe.expectedScriptHash,
                  s.vmProbe.threadIdentityMatched ? 1 : 0);
    ss << buf;

    std::snprintf(buf, sizeof(buf),
                  "vmCall(0x03DE1F10 -> 0x0E8E47D1:0x3B079C): attempted=%d entered=%d faulted=%d state=%u->%u detail=%s\n",
                  s.vmCallAttempted ? 1 : 0,
                  s.vmInvoke.entered ? 1 : 0,
                  s.vmInvoke.faulted ? 1 : 0,
                  static_cast<unsigned>(s.vmInvoke.stateBefore),
                  static_cast<unsigned>(s.vmInvoke.stateAfter),
                  s.vmInvoke.detail.c_str());
    ss << buf;

    if (s.vmCallAttempted) {
        ss << "vmArgs(14):";
        for (std::size_t i = 0u; i < s.vmArgs.size(); ++i) {
            std::snprintf(buf, sizeof(buf), " [%zu]=0x%llX", i, static_cast<unsigned long long>(s.vmArgs[i]));
            ss << buf;
        }
        ss << "\n";
    }

    std::snprintf(buf, sizeof(buf),
                  "observedResult: instId=0x%08X slot=0x%08X(%s) item=0x%08X stateId=0x%08X "
                  "nodeGuid=0x%016llX:%016llX bindInvId=0x%08X bindRawGuid=0x%016llX:%016llX bindMatch=%d\n",
                  s.observedInstId,
                  s.observedSlotHash,
                  personalVehicleSlotName(s.observedSlotHash),
                  s.observedItemHash,
                  s.observedStateId,
                  static_cast<unsigned long long>(s.observedGuidLo),
                  static_cast<unsigned long long>(s.observedGuidHi),
                  s.observedBindInvId,
                  static_cast<unsigned long long>(s.observedBindRawLo),
                  static_cast<unsigned long long>(s.observedBindRawHi),
                  s.observedBindMatch ? 1 : 0);
    ss << buf;

    std::snprintf(buf, sizeof(buf),
                  "storedStateRefresh: called=%d ok=%d verified=%d detailed=%d storedMods=%u/%u liveMods=%u detail=%s\n",
                  s.storedStateRefreshCalled ? 1 : 0,
                  s.storedStateRefreshOk ? 1 : 0,
                  s.storedStateVerified ? 1 : 0,
                  s.storedStateDetailedAfter ? 1 : 0,
                  s.storedStateModCount,
                  s.storedStateModCap,
                  s.storedStateLiveModCount,
                  s.storedStateDetail.c_str());
    ss << buf;

    if (s.hasBeforeSnap) {
        ss << "\n================ BEFORE SNAPSHOT ================\n";
        ss << formatVehicleInfoReport(s.beforeSnap);
    }
    if (s.hasAfterSnap) {
        ss << "\n================ AFTER SNAPSHOT ================\n";
        ss << formatVehicleInfoReport(s.afterSnap);
    }
    return ss.str();
}

bool writeGamePnsRegFile(const std::filesystem::path& pluginDir,
                         bool devMode,
                         const GamePnsRegSession& session,
                         std::string& filenameOut) {
    filenameOut.clear();
    if (!shouldWriteGamePnsRegReport(devMode, session.hasBeforeSnap)) return false;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    const uint32_t seq = (session.runId != 0u) ? session.runId : (g_pnsReportFileSeq.fetch_add(1u) + 1u);
    char nameBuf[128]{};
    std::snprintf(nameBuf, sizeof(nameBuf),
                  "KuroVehicleReg_GamePns_%04u%02u%02u_%02u%02u%02u_%03u_r%u.txt",
                  static_cast<unsigned>(st.wYear),
                  static_cast<unsigned>(st.wMonth),
                  static_cast<unsigned>(st.wDay),
                  static_cast<unsigned>(st.wHour),
                  static_cast<unsigned>(st.wMinute),
                  static_cast<unsigned>(st.wSecond),
                  static_cast<unsigned>(st.wMilliseconds),
                  seq);
    filenameOut = nameBuf;
    const std::filesystem::path outPath = pluginDir / nameBuf;
    std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    const std::string body = formatGamePnsRegReport(session);
    out.write(body.data(), static_cast<std::streamsize>(body.size()));
    return out.good();
}

GamePnsRegController::GamePnsRegController(const vise_host_api_v1* rawHost,
                                           IScriptVmInvoker* customInvoker) noexcept
    : host_(rawHost),
      invoker_(customInvoker ? customInvoker : &defaultLiveVmInvoker()) {}

bool GamePnsRegController::resolveExact(const char* name, uint64_t expectedHash) const noexcept {
    if (!host_.has_natives() || !name) return false;
    uint64_t resolved = 0u;
    const vise_status_t st = host_.resolve_native_name(name, &resolved);
    if (st == VISE_OK) return resolved == expectedHash;
    return st == VISE_ERR_NOT_FOUND;
}

void GamePnsRegController::ensureProbed() noexcept {
    if (probed_ || !host_.has_natives()) return;
    probed_ = true;

    caps_.isSaveInProgress    = resolveExact("MISC::_IS_SAVE_IN_PROGRESS",                     kNatMiscIsSaveInProgress);
    caps_.getIdOfThisThread   = resolveExact("SCRIPT::GET_ID_OF_THIS_THREAD",                 kNatScriptGetIdOfThisThread);
    caps_.getHashOfThisScript = resolveExact("SCRIPT::GET_HASH_OF_THIS_SCRIPT_NAME",          kNatScriptGetHashOfThisScript);
    caps_.getCurModInSlot     = resolveExact("VEHICLE::_GET_CURRENT_MOD_ITEM_IN_SLOT_ON_VEHICLE", kNatVehGetCurrentModInSlot);
    caps_.removeModItem     = resolveExact("VEHICLE::_REMOVE_MOD_ITEM_FROM_VEHICLE",         kNatVehRemoveModItem);
    caps_.setNeedsHotwired  = resolveExact("VEHICLE::SET_VEHICLE_NEEDS_TO_BE_HOTWIRED",      kNatVehSetNeedsHotwired);
    caps_.decorIsRegistered = resolveExact("DECORATOR::DECOR_IS_REGISTERED_AS_TYPE",         kNatDecorIsRegisteredAsType);
    caps_.decorExistOn      = resolveExact("DECORATOR::DECOR_EXIST_ON",                      kNatDecorExistOn);
    caps_.decorGetInt       = resolveExact("DECORATOR::DECOR_GET_INT",                       kNatDecorGetInt);
    caps_.decorSetBool      = resolveExact("DECORATOR::DECOR_SET_BOOL",                      kNatDecorSetBool);
    caps_.playerGetIndex    = resolveExact("PLAYER::GET_PLAYER_INDEX",                       kNatPlayerGetIndex);
    caps_.playerGetCharHash = resolveExact("PLAYER::_GET_PLAYER_CHARACTER_HASH",             kNatPlayerGetCharHash);
    caps_.vehIsBigVehicle   = resolveExact("VEHICLE::IS_BIG_VEHICLE",                        kNatVehIsBigVehicle);
    caps_.isVehStolen       = resolveExact("VEHICLE::IS_VEHICLE_STOLEN",                     kNatVehIsVehicleStolen);
    caps_.updateKeptState   = resolveExact("VEHICLE::_UPDATE_KEPT_VEHICLE_STATE",            kNatVehUpdateKeptState);
    caps_.getInfoForItemEnt = resolveExact("ENTITY::_GET_INFO_FOR_ITEM_ON_ENTITY",           kNatEntGetInfoForItemOnEntity);
}

bool GamePnsRegController::callIsSaveInProgress(bool& savingOut) {
    savingOut = true;
    if (!caps_.isSaveInProgress || !host_.has_natives()) return false;
    vise::NativeCall c;
    if (host_.invoke_native(kNatMiscIsSaveInProgress, c) != VISE_OK) return false;
    savingOut = (c.return_u64(0u) & 0xFFull) != 0u;
    return true;
}

bool GamePnsRegController::callGetActiveThreadIdentity(uint32_t& threadIdOut, uint32_t& scriptHashOut) {
    threadIdOut   = 0u;
    scriptHashOut = 0u;
    if (!caps_.getIdOfThisThread || !caps_.getHashOfThisScript || !host_.has_natives()) return false;
    vise::NativeCall cTid;
    if (host_.invoke_native(kNatScriptGetIdOfThisThread, cTid) != VISE_OK || cTid.ctx.return_count == 0u) {
        return false;
    }
    vise::NativeCall cHash;
    if (host_.invoke_native(kNatScriptGetHashOfThisScript, cHash) != VISE_OK || cHash.ctx.return_count == 0u) {
        return false;
    }
    threadIdOut   = static_cast<uint32_t>(cTid.return_u64(0u) & 0xFFFFFFFFull);
    scriptHashOut = static_cast<uint32_t>(cHash.return_u64(0u) & 0xFFFFFFFFull);
    return threadIdOut != 0u && scriptHashOut != 0u;
}

bool GamePnsRegController::callGetDecorIntIfExists(const EntityHandle16& veh,
                                                   uint32_t decorHash,
                                                   uint32_t& valueOut) {
    valueOut = 0u;
    if (!caps_.decorIsRegistered || !caps_.decorExistOn || !caps_.decorGetInt ||
        !veh.valid() || decorHash == 0u || !host_.has_natives()) {
        return false;
    }
    {
        vise::NativeCall reg;
        reg.push_u64(static_cast<uint64_t>(decorHash));
        reg.push_i32(kDecorTypeInt);
        if (host_.invoke_native(kNatDecorIsRegisteredAsType, reg) != VISE_OK) return false;
        if ((reg.return_u64(0u) & 0xFFull) == 0u) return false;
    }
    {
        vise::NativeCall ex;
        ex.push_handle({veh.lo, veh.hi});
        ex.push_u64(static_cast<uint64_t>(decorHash));
        if (host_.invoke_native(kNatDecorExistOn, ex) != VISE_OK) return false;
        if ((ex.return_u64(0u) & 0xFFull) == 0u) return false;
    }
    vise::NativeCall get;
    get.push_handle({veh.lo, veh.hi});
    get.push_u64(static_cast<uint64_t>(decorHash));
    if (host_.invoke_native(kNatDecorGetInt, get) != VISE_OK) return false;
    valueOut = static_cast<uint32_t>(get.return_u64(0u) & 0xFFFFFFFFull);
    return true;
}

bool GamePnsRegController::callGetCurrentModItemInSlot(const EntityHandle16& veh,
                                                       uint32_t slotHash,
                                                       uint32_t& modItemOut) {
    modItemOut = 0u;
    if (!caps_.getCurModInSlot || !veh.valid() || slotHash == 0u || !host_.has_natives()) return false;
    vise::NativeCall c;
    c.push_handle({veh.lo, veh.hi});
    c.push_u64(static_cast<uint64_t>(slotHash));
    if (host_.invoke_native(kNatVehGetCurrentModInSlot, c) != VISE_OK) return false;
    modItemOut = static_cast<uint32_t>(c.return_u64(0u) & 0xFFFFFFFFull);
    return true;
}

bool GamePnsRegController::callRemoveModItemFromVehicle(const EntityHandle16& veh, uint32_t modItemHash) {
    if (!caps_.removeModItem || !veh.valid() || modItemHash == 0u || !host_.has_natives()) return false;
    vise::NativeCall c;
    c.push_handle({veh.lo, veh.hi});
    c.push_u64(static_cast<uint64_t>(modItemHash));
    return host_.invoke_native(kNatVehRemoveModItem, c) == VISE_OK;
}

bool GamePnsRegController::callSetVehicleNeedsToBeHotwired(const EntityHandle16& veh, bool needsHotwire) {
    if (!caps_.setNeedsHotwired || !veh.valid() || !host_.has_natives()) return false;
    vise::NativeCall c;
    c.push_handle({veh.lo, veh.hi});
    c.push_bool(needsHotwire);
    return host_.invoke_native(kNatVehSetNeedsHotwired, c) == VISE_OK;
}

bool GamePnsRegController::callSetDecorBoolIfExists(const EntityHandle16& veh,
                                                    uint32_t decorHash,
                                                    bool value) {
    if (!caps_.decorIsRegistered || !caps_.decorExistOn || !caps_.decorSetBool ||
        !veh.valid() || decorHash == 0u || !host_.has_natives()) {
        return false;
    }
    {
        vise::NativeCall reg;
        reg.push_u64(static_cast<uint64_t>(decorHash));
        reg.push_i32(kDecorTypeBool);
        if (host_.invoke_native(kNatDecorIsRegisteredAsType, reg) != VISE_OK ||
            (reg.return_u64(0u) & 0xFFull) == 0u) {
            return false;
        }
    }
    {
        vise::NativeCall ex;
        ex.push_handle({veh.lo, veh.hi});
        ex.push_u64(static_cast<uint64_t>(decorHash));
        if (host_.invoke_native(kNatDecorExistOn, ex) != VISE_OK ||
            (ex.return_u64(0u) & 0xFFull) == 0u) {
            return false;
        }
    }
    vise::NativeCall set;
    set.push_handle({veh.lo, veh.hi});
    set.push_u64(static_cast<uint64_t>(decorHash));
    set.push_bool(value);
    if (host_.invoke_native(kNatDecorSetBool, set) != VISE_OK) return false;
    return (set.return_u64(0u) & 0xFFull) != 0u;
}

bool GamePnsRegController::callGetActiveCharHash(uint32_t& charHashOut) {
    charHashOut = 0u;
    if (!caps_.playerGetCharHash || !host_.has_natives()) return false;
    int32_t playerIdx = 0;
    if (caps_.playerGetIndex) {
        vise::NativeCall idxCall;
        if (host_.invoke_native(kNatPlayerGetIndex, idxCall) == VISE_OK) {
            playerIdx = idxCall.return_i32(0u);
        }
    }
    vise::NativeCall ch;
    ch.push_i32(playerIdx);
    if (host_.invoke_native(kNatPlayerGetCharHash, ch) != VISE_OK) return false;
    charHashOut = static_cast<uint32_t>(ch.return_u64(0u) & 0xFFFFFFFFull);
    return charHashOut != 0u;
}

bool GamePnsRegController::callIsBigVehicle(const EntityHandle16& veh, bool& isBigOut) {
    isBigOut = false;
    if (!caps_.vehIsBigVehicle || !veh.valid() || !host_.has_natives()) return false;
    vise::NativeCall c;
    c.push_handle({veh.lo, veh.hi});
    if (host_.invoke_native(kNatVehIsBigVehicle, c) != VISE_OK) return false;
    isBigOut = (c.return_u64(0u) & 0xFFull) != 0u;
    return true;
}

bool GamePnsRegController::callUpdateKeptVehicleState(const EntityHandle16& veh,
                                                      uint32_t stateId,
                                                      bool detailed,
                                                      bool& updatedOut) {
    updatedOut = false;
    if (!caps_.updateKeptState || !veh.valid() || stateId == 0u || !host_.has_natives()) return false;
    // Verified 1.0.2.1 wrapper RVA 0x04A96C00 -> 0x04A98D00(EntityHandle16*, u32 stateId, bool detailed):
    // 4 arg cells: [0..1]=EntityHandle16, [2]=stateId, [3]=detailed; returns bool in returns[0].
    vise::NativeCall c;
    c.push_handle({veh.lo, veh.hi});
    c.push_u64(static_cast<uint64_t>(stateId));
    c.push_bool(detailed);
    if (host_.invoke_native(kNatVehUpdateKeptState, c) != VISE_OK || c.ctx.return_count == 0u) return false;
    updatedOut = (c.return_u64(0u) & 0xFFull) != 0u;
    return true;
}

void GamePnsRegController::capturePostSnapshot(const mm::TargetImageMatch& target,
                                               bool afterRefresh,
                                               VehicleInfoSnapshot& snapOut,
                                               PersonalVehicleSlotState& treeOut) {
    snapOut = VehicleInfoSnapshot{};
    treeOut = PersonalVehicleSlotState{};
    if (postReader_) {
        postReader_(afterRefresh, snapOut, treeOut);
        return;
    }
    StoryState story{};
    auto game = makeViseGameBridge(host_.get(), target);
    if (game->ensureProbed()) (void)game->readStory(story);
    std::vector<InventorySnapshotNode> nodes;
    bool truncated = false;
    std::string detail;
    const bool loaded = GameUnlockBackend(target).captureInventorySnapshotEx(nodes, truncated, detail);
    snapOut = VehicleDiagCapture(host_.get()).capture(target, session_.beforeSnap.storyLock,
                                                      story, nodes, loaded, truncated);
    (void)inspectPersonalVehicleSlot(target, treeOut);
}

bool GamePnsRegController::callGetEntityItemBinding(const EntityHandle16& veh,
                                                    uint32_t& invIdOut,
                                                    uint64_t& rawGuidLoOut,
                                                    uint64_t& rawGuidHiOut) {
    invIdOut     = 0u;
    rawGuidLoOut = 0u;
    rawGuidHiOut = 0u;
    if (!caps_.getInfoForItemEnt || !veh.valid() || !host_.has_natives()) return false;
    alignas(16) std::array<uint8_t, 32u> rawBuf{};
    vise::NativeCall call;
    call.push_handle({veh.lo, veh.hi});
    call.push_u64(reinterpret_cast<uint64_t>(&rawBuf[0u]));
    call.push_u64(reinterpret_cast<uint64_t>(&rawBuf[16u]));
    if (host_.invoke_native(kNatEntGetInfoForItemOnEntity, call) != VISE_OK) return false;
    uint32_t invId = 0u;
    uint64_t scrLo = 0u;
    uint64_t scrHi = 0u;
    std::memcpy(&invId, &rawBuf[0u], sizeof(uint32_t));
    std::memcpy(&scrLo, &rawBuf[16u], sizeof(uint64_t));
    std::memcpy(&scrHi, &rawBuf[24u], sizeof(uint64_t));
    invIdOut     = invId;
    rawGuidLoOut = unrotateScriptGuidHalf(scrLo);
    rawGuidHiOut = unrotateScriptGuidHalf(scrHi);
    return true;
}

void GamePnsRegController::cancel(const std::string& reason) {
    if (!session_.active()) return;
    session_.phase   = GamePnsRegPhase::Failed;
    session_.summary = reason;
}

bool GamePnsRegController::beginRegistration(const mm::TargetImageMatch& target,
                                             const VehicleInfoSnapshot& beforeSnap,
                                             const PersonalVehicleSlotState* preInspectedInv,
                                             bool otherRegBusy,
                                             bool touchedByOtherPath,
                                             uint64_t nowMs,
                                             std::string& feedbackOut) {
    ensureProbed();
    if (session_.active() || otherRegBusy) {
        feedbackOut = "Vehicle registration already in progress";
        return false;
    }

    uint32_t resolvedActiveChar       = beforeSnap.hasActiveCharHash ? beforeSnap.activeCharHash : 0u;
    uint32_t resolvedTrackerModBefore = beforeSnap.hasTrackerModItem ? beforeSnap.trackerModItem : 0u;
    bool     hadActivePersonal        = false;
    uint32_t oldPersonalInstId        = 0u;
    bool     hasGarageDest            = false;
    ScriptVmProbeResult vmProbe{};

    auto failPreflight = [&](std::string msg) -> bool {
        session_.reset();
        session_.runId              = nextRunId_++;
        session_.phase              = GamePnsRegPhase::Failed;
        session_.startedAtMs        = nowMs;
        session_.lastPollAtMs       = nowMs;
        session_.vehHandle          = beforeSnap.currentVeh;
        session_.playerPed          = beforeSnap.playerPed;
        session_.playerInvId        = beforeSnap.hasPlayerInvId ? beforeSnap.playerInvId : 0u;
        session_.persistentVehCount = countPersistentOwnedVehicles(beforeSnap);
        session_.modelHash          = beforeSnap.hasModelHash ? beforeSnap.modelHash : 0u;
        session_.vehClass           = beforeSnap.hasVehClass ? beforeSnap.vehClass : -1;
        session_.activeCharHash     = resolvedActiveChar;
        session_.hadActivePersonal  = hadActivePersonal;
        session_.oldPersonalInstId  = oldPersonalInstId;
        session_.hasGarageDest      = hasGarageDest;
        session_.trackerModBefore   = resolvedTrackerModBefore;
        session_.vmProbe            = vmProbe;
        session_.hasBeforeSnap      = true;
        session_.beforeSnap         = beforeSnap;
        session_.summary            = std::move(msg);
        feedbackOut                 = session_.summary;
        return false;
    };

    if (vmFaultLatched_) {
        return failPreflight("Game PnS path is latched OFF after a prior script VM fault this session — do not save; restart game");
    }
    if (touchedByOtherPath) {
        return failPreflight("Refused: this vehicle was already touched by Register High-End Car in this session — test Game PnS on a fresh car/save");
    }
    if (!target.coreMatched || !target.vehicleDiagMatched || !target.vehicleRegMatched || !target.scriptVmMatched) {
        return failPreflight("Register Car (Game PnS) unavailable: required 1.0.2.1 script VM anchors did not match");
    }
    if (!host_.has_natives()) {
        return failPreflight("Register Car (Game PnS) unavailable: live VISE natives not active");
    }
    if (!caps_.isSaveInProgress || !caps_.getInfoForItemEnt || !caps_.decorGetInt || !caps_.playerGetCharHash ||
        !caps_.isVehStolen || !caps_.updateKeptState) {
        return failPreflight("Refused: required Game PnS verification/persistence natives unavailable — failing closed");
    }
    {
        bool saving = true;
        if (!callIsSaveInProgress(saving)) {
            return failPreflight("Refused: could not verify MISC::_IS_SAVE_IN_PROGRESS — failing closed");
        }
        if (saving) {
            return failPreflight("Refused: a game save is currently in progress — wait until saving finishes");
        }
    }
    if (!beforeSnap.inventoryLoaded || beforeSnap.inventoryTruncated) {
        return failPreflight(beforeSnap.inventoryTruncated
                                 ? "Refused: inventory snapshot was truncated — failing closed"
                                 : "Refused: local player inventory snapshot was not loaded — failing closed");
    }
    if (!beforeSnap.currentVeh.valid()) {
        return failPreflight("Sit inside a road car before registering");
    }
    if (!beforeSnap.playerPed.valid()) {
        return failPreflight("Refused: could not read local player ped handle — failing closed");
    }
    if (!beforeSnap.hasPlayerInvId || beforeSnap.playerInvId == 0u || beforeSnap.playerInvId == 0xFFFFFFFFu) {
        return failPreflight("Refused: could not read valid player inventory ID — failing closed");
    }
    if (!beforeSnap.hasModelHash || beforeSnap.modelHash == 0u) {
        return failPreflight("Could not read current vehicle model hash");
    }
    if (!beforeSnap.hasVehClass || !isSupportedRoadVehicleClass(beforeSnap.vehClass)) {
        return failPreflight("Register Car (Game PnS) supports civilian road vehicles only (boats/aircraft/trains/emergency excluded)");
    }
    if (!beforeSnap.hasDriveable || !beforeSnap.driveable) {
        return failPreflight(beforeSnap.hasDriveable
                                 ? "Refused: vehicle is not driveable"
                                 : "Refused: could not verify vehicle driveable state — failing closed");
    }
    {
        bool isBig = false;
        bool bigOk = beforeSnap.hasIsBigVehicle;
        if (bigOk) {
            isBig = beforeSnap.isBigVehicle;
        } else {
            bigOk = callIsBigVehicle(beforeSnap.currentVeh, isBig);
        }
        if (!bigOk) {
            return failPreflight("Refused: could not verify VEHICLE::IS_BIG_VEHICLE — failing closed");
        }
        if (isBig) {
            return failPreflight("Refused: big/oversized vehicles cannot be registered in personal storage");
        }
    }

    // Replicate func_63013F / parked-state decorator & transport-flag eligibility gates fail-closed.
    if (!beforeSnap.decorIneligible.probed) {
        return failPreflight("Refused: could not probe ineligible decorator (0x34482059) — failing closed");
    }
    if (beforeSnap.decorIneligible.registered && beforeSnap.decorIneligible.exists &&
        (!beforeSnap.decorIneligible.readOk || beforeSnap.decorIneligible.value)) {
        return failPreflight(beforeSnap.decorIneligible.readOk
                                 ? "Refused: vehicle carries the ineligible decorator (0x34482059)"
                                 : "Refused: could not read ineligible decorator (0x34482059) — failing closed");
    }
    if (!beforeSnap.decorForceTracker.probed) {
        return failPreflight("Refused: could not probe forceTracker decorator (0x4B4CB035) — failing closed");
    }
    if (beforeSnap.decorForceTracker.registered && beforeSnap.decorForceTracker.exists &&
        (!beforeSnap.decorForceTracker.readOk || beforeSnap.decorForceTracker.value)) {
        return failPreflight(beforeSnap.decorForceTracker.readOk
                                 ? "Refused: vehicle carries the forceTracker decorator (0x4B4CB035)"
                                 : "Refused: could not read forceTracker decorator (0x4B4CB035) — failing closed");
    }
    if (!beforeSnap.decorBlocked50B8.probed) {
        return failPreflight("Refused: could not probe blocked decorator (0x50B8B193) — failing closed");
    }
    if (beforeSnap.decorBlocked50B8.registered && beforeSnap.decorBlocked50B8.exists &&
        (!beforeSnap.decorBlocked50B8.readOk || beforeSnap.decorBlocked50B8.value)) {
        return failPreflight(beforeSnap.decorBlocked50B8.readOk
                                 ? "Refused: vehicle carries the blocked eligibility decorator (0x50B8B193)"
                                 : "Refused: could not read blocked eligibility decorator (0x50B8B193) — failing closed");
    }
    if (!beforeSnap.decorUnregistered.probed) {
        return failPreflight("Refused: could not probe parked/unregistered decorator (0xEFBEAB71) — failing closed");
    }
    if (beforeSnap.decorUnregistered.registered && beforeSnap.decorUnregistered.exists &&
        (!beforeSnap.decorUnregistered.readOk || !beforeSnap.decorUnregistered.value)) {
        return failPreflight(beforeSnap.decorUnregistered.readOk
                                 ? "Refused: vehicle is parked in a garage (0xEFBEAB71=0); drive it out before registering"
                                 : "Refused: could not read parked decorator (0xEFBEAB71) — failing closed");
    }
    if (!beforeSnap.decorRegistered.probed) {
        return failPreflight("Refused: could not probe parked/registered decorator (0x2819DF1C) — failing closed");
    }
    if (beforeSnap.decorRegistered.registered && beforeSnap.decorRegistered.exists &&
        (!beforeSnap.decorRegistered.readOk || beforeSnap.decorRegistered.value)) {
        return failPreflight(beforeSnap.decorRegistered.readOk
                                 ? "Refused: vehicle carries the parked/registered decorator (0x2819DF1C=1)"
                                 : "Refused: could not read registered decorator (0x2819DF1C) — failing closed");
    }
    if (!beforeSnap.hasTransportFlag60 || beforeSnap.transportFlag60) {
        return failPreflight(beforeSnap.hasTransportFlag60
                                 ? "Refused: vehicle has parked transport flag 60 active; drive it out first"
                                 : "Refused: could not probe transport flag 60 — failing closed");
    }
    if (beforeSnap.entityItemBinding.state() == EntityItemBindState::Unavailable) {
        return failPreflight("Refused: could not probe ENTITY::_GET_INFO_FOR_ITEM_ON_ENTITY — failing closed");
    }
    if (beforeSnap.entityItemBinding.state() == EntityItemBindState::Malformed) {
        char buf[192]{};
        std::snprintf(buf, sizeof(buf),
                      "Refused: malformed entity item binding tuple (invId=0x%08X guid=0x%016llX:%016llX) — failing closed",
                      beforeSnap.entityItemBinding.invId,
                      static_cast<unsigned long long>(beforeSnap.entityItemBinding.guidLo),
                      static_cast<unsigned long long>(beforeSnap.entityItemBinding.guidHi));
        return failPreflight(buf);
    }
    if (!beforeSnap.decorInstanceId.probed) {
        return failPreflight("Refused: could not probe vehicle instance ID decorator (0x45EEBD7D) — failing closed");
    }
    if (beforeSnap.decorInstanceId.registered && beforeSnap.decorInstanceId.exists &&
        !beforeSnap.decorInstanceId.readOk) {
        return failPreflight("Refused: could not read existing vehicle instance ID decorator (0x45EEBD7D) — failing closed");
    }

    uint32_t preTrackerMod = 0u;
    const bool hasPreTracker = callGetCurrentModItemInSlot(beforeSnap.currentVeh, kVehSlotTracker, preTrackerMod);
    if (!hasPreTracker && !beforeSnap.hasTrackerModItem) {
        return failPreflight("Refused: could not probe vehicle tracker slot (0x8C570222) — failing closed");
    }
    const uint32_t effectivePreTracker = hasPreTracker ? preTrackerMod : beforeSnap.trackerModItem;
    resolvedTrackerModBefore           = effectivePreTracker;
    if (isLockedTrackerMod(effectivePreTracker)) {
        char buf[128]{};
        std::snprintf(buf, sizeof(buf),
                      "Refused: vehicle has a locked high-end tracker (0x%08X)", effectivePreTracker);
        return failPreflight(buf);
    }

    uint32_t activeCharHash = resolvedActiveChar;
    if (activeCharHash == 0u) {
        (void)callGetActiveCharHash(activeCharHash);
        resolvedActiveChar = activeCharHash;
    }
    if (activeCharHash != kCharHashJason) {
        if (activeCharHash == kCharHashLucia) {
            return failPreflight("Refused: Register Car (Game PnS) supports Jason only for initial live verification (Lucia slotid_vehicle_1 is protected)");
        }
        char buf[128]{};
        std::snprintf(buf, sizeof(buf),
                      "Refused: active character hash 0x%08X is not player_jason", activeCharHash);
        return failPreflight(buf);
    }

    PersonalVehicleSlotState invBefore{};
    if (preInspectedInv) {
        invBefore = *preInspectedInv;
    } else if (!inspectPersonalVehicleSlot(target, invBefore)) {
        return failPreflight("vehicle_storage_personal container not found in local player inventory");
    }
    if (!invBefore.inventoryLoaded || !invBefore.personalFound || !invBefore.personalGuidValid()) {
        return failPreflight("vehicle_storage_personal container not found in local player inventory");
    }

    uint32_t existingInstId = 0u;
    if (beforeSnap.decorInstanceId.registered && beforeSnap.decorInstanceId.exists &&
        beforeSnap.decorInstanceId.readOk) {
        existingInstId = static_cast<uint32_t>(beforeSnap.decorInstanceId.value);
    }
    if (existingInstId != 0u && isExclusiveStoryInstId(existingInstId)) {
        return failPreflight("Refused: vehicle has a protected story/exclusive instance ID");
    }
    if (existingInstId != 0u &&
        (invBefore.hasInstIdInOtherContainers(existingInstId) || hasInstIdInPropertyTree(beforeSnap, existingInstId))) {
        return failPreflight("Refused: vehicle is already stored in a garage, exclusive, or Lucia slot");
    }
    if (beforeSnap.entityItemBinding.bound()) {
        const PersonalVehicleSlotEntry* ownSlot =
            (existingInstId != 0u) ? invBefore.findModifiableByInstId(existingInstId) : nullptr;
        const uint64_t boundRawLo = unrotateScriptGuidHalf(beforeSnap.entityItemBinding.guidLo);
        const uint64_t boundRawHi = unrotateScriptGuidHalf(beforeSnap.entityItemBinding.guidHi);
        const bool samePersonalItem = ownSlot && ownSlot->found &&
                                      ownSlot->vehOwnerChar() == activeCharHash &&
                                      ownSlot->guidLo == boundRawLo &&
                                      ownSlot->guidHi == boundRawHi &&
                                      beforeSnap.entityItemBinding.invId == beforeSnap.playerInvId;
        if (!samePersonalItem) {
            return failPreflight("Refused: vehicle entity is already bound to another inventory item");
        }
    }

    // Destination preflight: reject stale slots, other personal vehicles and full storage.
    {
        std::string destErr;
        if (!checkGamePnsDestinationPreflight(beforeSnap, invBefore, activeCharHash, existingInstId,
                                              hadActivePersonal, oldPersonalInstId, hasGarageDest, destErr)) {
            return failPreflight(destErr);
        }
    }
    {
        std::string storedErr;
        if (!checkDetailedStoredStatePreflight(beforeSnap, storedErr)) {
            return failPreflight(storedErr);
        }
    }

    // Query live executing thread identity directly through the game's own shifted-TLS natives BEFORE scanning raw TLS.
    uint32_t expectedThreadId   = 0u;
    uint32_t expectedScriptHash = 0u;
    if (!callGetActiveThreadIdentity(expectedThreadId, expectedScriptHash)) {
        return failPreflight("Refused (script VM preflight): could not read active script thread identity (GET_ID_OF_THIS_THREAD / GET_HASH_OF_THIS_SCRIPT_NAME) — failing closed");
    }

    // Script VM + unique manager singleton preflight BEFORE touching any entity state!
    vmProbe = invoker_->probeManager(target, activeCharHash, expectedThreadId, expectedScriptHash);
    if (!vmProbe.readyForCall(activeCharHash)) {
        return failPreflight(std::string("Refused (script VM preflight): ") +
                             (vmProbe.detail.empty() ? "VM or manager singleton not ready" : vmProbe.detail));
    }

    // === ALL PREFLIGHT PASSED — BEGIN GAME PnS PATH ===
    session_.reset();
    session_.runId              = nextRunId_++;
    session_.startedAtMs        = nowMs;
    session_.lastPollAtMs       = nowMs;
    session_.vehHandle          = beforeSnap.currentVeh;
    session_.playerPed          = beforeSnap.playerPed;
    session_.playerInvId        = beforeSnap.playerInvId;
    session_.persistentVehCount = countPersistentOwnedVehicles(beforeSnap);
    session_.modelHash          = beforeSnap.modelHash;
    session_.vehClass           = beforeSnap.vehClass;
    session_.activeCharHash     = activeCharHash;
    session_.hadActivePersonal  = hadActivePersonal;
    session_.oldPersonalInstId  = oldPersonalInstId;
    session_.hasGarageDest      = hasGarageDest;
    session_.trackerModBefore   = effectivePreTracker;
    session_.vmProbe            = vmProbe;
    session_.hasBeforeSnap      = true;
    session_.beforeSnap         = beforeSnap;

    // Step 1: Strip any removable street tracker BEFORE calling Method_155 (mirrors shared.cs:536156-536169 func_8452ED).
    // VEHICLE::_REMOVE_MOD_ITEM_FROM_VEHICLE queues an async vehicle inventory tx that often lands on the next tick,
    // so if the tracker still reads non-zero synchronously we enter StrippingTracker and poll cleanly before VM invoke.
    if (session_.trackerModBefore != 0u) {
        session_.trackerRemoveCalled = callRemoveModItemFromVehicle(session_.vehHandle, session_.trackerModBefore);
        if (!session_.trackerRemoveCalled) {
            char buf[160]{};
            std::snprintf(buf, sizeof(buf),
                          "Refused: failed to invoke tracker removal for 0x%08X — aborted before VM call",
                          session_.trackerModBefore);
            session_.phase   = GamePnsRegPhase::Failed;
            session_.summary = buf;
            feedbackOut      = session_.summary;
            return false;
        }
        if (!callGetCurrentModItemInSlot(session_.vehHandle, kVehSlotTracker, session_.trackerModAfter)) {
            session_.trackerModAfter = session_.trackerModBefore;
        }
        session_.trackerStillPresent = (session_.trackerModAfter != 0u);
    }
    session_.trackerDecorCleared = callSetDecorBoolIfExists(session_.vehHandle, kDecorVehForceTracker, false);
    session_.hotwireCleared      = callSetVehicleNeedsToBeHotwired(session_.vehHandle, false);

    if (session_.trackerStillPresent) {
        session_.phase        = GamePnsRegPhase::StrippingTracker;
        session_.lastPollAtMs = nowMs;
        char buf[160]{};
        std::snprintf(buf, sizeof(buf),
                      "Removing street tracker 0x%08X before registering...",
                      session_.trackerModBefore);
        session_.summary = buf;
        feedbackOut      = session_.summary;
        return true;
    }

    return invokeMethod155Now(target, nowMs, feedbackOut);
}

bool GamePnsRegController::invokeMethod155Now(const mm::TargetImageMatch& target,
                                              uint64_t nowMs,
                                              std::string& feedbackOut) {
    // Step 2: Re-locate the manager in the same tick immediately before calling 0x03DE1F10 (zero cached raw heap ptrs).
    uint32_t recheckThreadId   = 0u;
    uint32_t recheckScriptHash = 0u;
    const bool recheckIdOk     = callGetActiveThreadIdentity(recheckThreadId, recheckScriptHash);
    session_.vmProbe           = invoker_->probeManager(target, session_.activeCharHash,
                                                        recheckIdOk ? recheckThreadId : 0u,
                                                        recheckIdOk ? recheckScriptHash : 0u);
    session_.vmProbe.isRecheck = true;
    if (!recheckIdOk || !session_.vmProbe.readyForCall(session_.activeCharHash)) {
        const bool hadPartialMutation =
            session_.trackerRemoveCalled || session_.trackerDecorCleared || session_.hotwireCleared;
        session_.phase   = GamePnsRegPhase::Failed;
        session_.summary = std::string("Refused (same-tick VM re-check): ") +
                           (recheckIdOk ? session_.vmProbe.detail : "active script thread identity unavailable") +
                           (hadPartialMutation ? " [WARNING: tracker/decor/hotwire already mutated; reload backup save]" : "");
        feedbackOut      = session_.summary;
        return false;
    }

    session_.vmArgs          = buildGamePnsMethod155Args(session_.vmProbe.managerObjPtr, session_.vehHandle);
    session_.vmCallAttempted = true;
    session_.vmInvoke        = invoker_->invokeMethod155(target, session_.vmProbe, session_.vmArgs);

    if (!session_.vmInvoke.ok()) {
        vmFaultLatched_  = true;
        session_.phase   = GamePnsRegPhase::Failed;
        if (session_.vmInvoke.detail.empty()) {
            session_.summary = "script_call(0x03DE1F10) failed — Game PnS path latched OFF; do NOT save";
        } else if (session_.vmInvoke.detail.find("do NOT save") != std::string::npos) {
            session_.summary = session_.vmInvoke.detail;
        } else {
            session_.summary = session_.vmInvoke.detail + " — Game PnS path latched OFF; do NOT save";
        }
        feedbackOut      = session_.summary;
        return false;
    }

    // Step 3: Poll observed game state until Method_155's async inventory callback finishes (never retry VM call).
    session_.phase        = GamePnsRegPhase::Polling;
    session_.startedAtMs  = nowMs;
    session_.lastPollAtMs = nowMs;
    char buf[224]{};
    std::snprintf(buf, sizeof(buf),
                  "Game PnS Method_155 invoked (mgr=0x%llX, state=2); polling for inventory commit + bind...",
                  static_cast<unsigned long long>(session_.vmProbe.managerObjPtr));
    session_.summary = buf;
    feedbackOut      = session_.summary;
    return true;
}

bool GamePnsRegController::tickFollowUp(const mm::TargetImageMatch& target,
                                        uint64_t nowMs,
                                        bool storyBlocked,
                                        bool& completedOkOut,
                                        std::string& feedbackOut) {
    completedOkOut = false;
    feedbackOut.clear();
    if (!session_.active()) return false;

    if (session_.phase == GamePnsRegPhase::StrippingTracker) {
        if (storyBlocked) {
            session_.phase   = GamePnsRegPhase::Failed;
            session_.summary = "Story Lock interrupted tracker removal before VM call [WARNING: tracker/decor/hotwire already mutated; reload backup save]";
            feedbackOut      = session_.summary;
            return true;
        }
        if (nowMs >= session_.lastPollAtMs && (nowMs - session_.lastPollAtMs) < kGamePnsTrackerStripPollMs) {
            return false;
        }
        session_.lastPollAtMs = nowMs;
        ++session_.pollCount;

        uint32_t liveCharHash = 0u;
        const bool charOk = callGetActiveCharHash(liveCharHash);
        std::string charErr;
        if (!verifyMidFlightCharHashV5(charOk, liveCharHash, session_.activeCharHash, charErr)) {
            session_.phase   = GamePnsRegPhase::Failed;
            session_.summary = charErr + " [WARNING: tracker/decor/hotwire already mutated; reload backup save]";
            feedbackOut      = session_.summary;
            return true;
        }

        uint32_t curTracker = session_.trackerModBefore;
        if (!callGetCurrentModItemInSlot(session_.vehHandle, kVehSlotTracker, curTracker)) {
            curTracker = session_.trackerModBefore;
        }
        session_.trackerModAfter     = curTracker;
        session_.trackerStillPresent = (curTracker != 0u);
        if (!session_.trackerStillPresent) {
            // Async tracker removal landed cleanly — re-verify VM identity/manager in this tick and invoke Method_155!
            const bool invoked = invokeMethod155Now(target, nowMs, feedbackOut);
            if (!invoked) {
                completedOkOut = false;
                return true;
            }
            return false;  // Now in Polling phase; keep waiting for inventory commit + bind.
        }

        if (nowMs >= session_.startedAtMs && (nowMs - session_.startedAtMs) >= kGamePnsTrackerStripTimeoutMs) {
            char buf[256]{};
            std::snprintf(buf, sizeof(buf),
                          "Refused: failed to remove tracker mod 0x%08X (still reads 0x%08X after %llums) — aborted before VM call [WARNING: tracker/decor/hotwire already mutated; reload backup save]",
                          session_.trackerModBefore,
                          session_.trackerModAfter,
                          static_cast<unsigned long long>(nowMs - session_.startedAtMs));
            session_.phase   = GamePnsRegPhase::Failed;
            session_.summary = buf;
            feedbackOut      = session_.summary;
            return true;
        }
        return false;
    }

    if (storyBlocked) {
        session_.phase   = GamePnsRegPhase::Failed;
        session_.summary = "Story Lock interrupted Game PnS registration poll [WARNING: Method_155 already invoked; async commit may still land — reload backup save]";
        feedbackOut      = session_.summary;
        return true;
    }

    if (nowMs >= session_.lastPollAtMs && (nowMs - session_.lastPollAtMs) < kGamePnsPollIntervalMs) {
        return false;
    }
    session_.lastPollAtMs = nowMs;
    ++session_.pollCount;

    // Mid-flight character swap fail-closed guard.
    uint32_t liveCharHash = 0u;
    const bool charOk = callGetActiveCharHash(liveCharHash);
    std::string charErr;
    if (!verifyMidFlightCharHashV5(charOk, liveCharHash, session_.activeCharHash, charErr)) {
        session_.phase   = GamePnsRegPhase::Failed;
        session_.summary = charErr + " [WARNING: Method_155 already invoked; reload backup save]";
        feedbackOut      = session_.summary;
        return true;
    }

    // Poll observed game state: decor 0x45EEBD7D + personal vehicle inventory slot + entity item bind readback.
    uint32_t liveInstId = 0u;
    (void)callGetDecorIntIfExists(session_.vehHandle, kDecorVehInstanceId, liveInstId);
    session_.observedInstId = liveInstId;

    PersonalVehicleSlotState tree{};
    const bool invOk = inspectPersonalVehicleSlot(target, tree);

    uint32_t bindInvId = 0u;
    uint64_t bindRawLo = 0u;
    uint64_t bindRawHi = 0u;
    const bool bindOk = callGetEntityItemBinding(session_.vehHandle, bindInvId, bindRawLo, bindRawHi);
    session_.observedBindInvId = bindInvId;
    session_.observedBindRawLo = bindRawLo;
    session_.observedBindRawHi = bindRawHi;

    if (invOk && evaluateGamePnsCompletion(tree,
                                           session_.activeCharHash,
                                           session_.playerInvId,
                                           liveInstId,
                                           bindOk,
                                           bindInvId,
                                           bindRawLo,
                                           bindRawHi,
                                           session_.observedSlotHash,
                                           session_.observedItemHash,
                                           session_.observedStateId,
                                           session_.observedGuidLo,
                                           session_.observedGuidHi)) {
        session_.observedBindMatch = true;

        VehicleInfoSnapshot preSnap{};
        PersonalVehicleSlotState preTree{};
        capturePostSnapshot(target, /*afterRefresh=*/false, preSnap, preTree);

        bool alreadyDetailed = false;
        std::string preErr;
        const PreRefreshVerdict preVerdict = evaluatePreRefreshStoredState(
            preSnap, preTree, session_.vehHandle,
            session_.observedInstId, session_.observedSlotHash, session_.observedStateId,
            session_.observedGuidLo, session_.observedGuidHi, session_.trackerModBefore,
            alreadyDetailed, preErr);
        if (preVerdict == PreRefreshVerdict::RetryPending &&
            nowMs >= session_.startedAtMs && (nowMs - session_.startedAtMs) < kGamePnsTimeoutMs) {
            return false;
        }
        if (preVerdict != PreRefreshVerdict::Ready) {
            session_.hasAfterSnap      = true;
            session_.afterSnap         = preSnap;
            session_.storedStateDetail = preErr;
            session_.phase             = GamePnsRegPhase::Failed;
            session_.summary           = "Registration bound but persistence unverified (" + preErr +
                                         "). Do NOT save. Reload backup.";
            feedbackOut                = session_.summary;
            return true;
        }

        // One-shot post-VM StoredVehicleState refresh (always pass detailed=true; never downgrade).
        bool updated = false;
        session_.storedStateRefreshCalled = true;
        const bool invokedOk = callUpdateKeptVehicleState(session_.vehHandle, session_.observedStateId, true, updated);
        session_.storedStateRefreshOk = invokedOk && updated;

        VehicleInfoSnapshot postSnap{};
        PersonalVehicleSlotState postTree{};
        capturePostSnapshot(target, /*afterRefresh=*/true, postSnap, postTree);
        session_.hasAfterSnap = true;
        session_.afterSnap    = postSnap;

        if (!session_.storedStateRefreshOk) {
            session_.storedStateDetail = invokedOk
                                             ? "VEHICLE::_UPDATE_KEPT_VEHICLE_STATE returned false"
                                             : "VEHICLE::_UPDATE_KEPT_VEHICLE_STATE invocation failed";
            session_.phase             = GamePnsRegPhase::Failed;
            session_.summary           = "Registration bound but persistence unverified (" + session_.storedStateDetail +
                                         "). Do NOT save. Reload backup.";
            feedbackOut                = session_.summary;
            return true;
        }

        StoredStatePersistenceCheck persist{};
        const bool persistOk = verifyStoredStatePersistence(
            postSnap, postTree, session_.vehHandle,
            session_.activeCharHash, session_.playerInvId,
            session_.observedInstId, session_.observedSlotHash, session_.observedStateId,
            session_.observedGuidLo, session_.observedGuidHi, session_.trackerModBefore,
            persist);
        session_.storedStateVerified      = persistOk;
        session_.storedStateDetailedAfter = persist.detailedActive;
        session_.storedStateModCap        = persist.storedModCap;
        session_.storedStateModCount      = persist.storedModCount;
        session_.storedStateLiveModCount  = persist.liveModCount;
        session_.storedStateDetail        = persist.detail;

        if (!persistOk) {
            session_.phase   = GamePnsRegPhase::Failed;
            session_.summary = "Registration bound but persistence unverified (" + persist.detail +
                               "). Do NOT save. Reload backup.";
            feedbackOut      = session_.summary;
            return true;
        }

        session_.phase             = GamePnsRegPhase::Completed;
        completedOkOut             = true;
        char buf[256]{};
        std::snprintf(buf, sizeof(buf),
                      "Car registered (Game PnS): %s item=0x%08X inst=0x%08X state=0x%08X bind=1 mods=%u polls=%u",
                      personalVehicleSlotName(session_.observedSlotHash),
                      session_.observedItemHash,
                      session_.observedInstId,
                      session_.observedStateId,
                      session_.storedStateModCount,
                      session_.pollCount);
        session_.summary = buf;
        feedbackOut      = session_.summary;
        return true;
    }

    if (nowMs >= session_.startedAtMs && (nowMs - session_.startedAtMs) >= kGamePnsTimeoutMs) {
        session_.phase = GamePnsRegPhase::Failed;
        completedOkOut = false;
        char buf[320]{};
        std::snprintf(buf, sizeof(buf),
                      "Game PnS poll timed out after %ums (inst=0x%08X slot=%s bindInv=0x%08X) — registration unconfirmed (possible f_10C/f_10D early-return or slow async commit; reload backup save)",
                      static_cast<unsigned>(kGamePnsTimeoutMs),
                      session_.observedInstId,
                      personalVehicleSlotName(session_.observedSlotHash),
                      session_.observedBindInvId);
        session_.summary = buf;
        feedbackOut      = session_.summary;
        return true;
    }

    return false;
}

}  // namespace kuro
