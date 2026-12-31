#include "input_guard.h"
#include "vise.hpp"

#include <windows.h>

#include <atomic>
#include <cstring>

namespace mm {

namespace {

constexpr uint64_t kDisableControlAction = 0xF863094301664992ull;

// PAD takes case-insensitive JOAAT hashes, not virtual keys or button indices.
constexpr uint32_t actionHash(std::string_view name) noexcept {
    uint32_t hash = 0;
    for (char c : name) {
        hash += static_cast<uint32_t>(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
        hash += hash << 10;
        hash ^= hash >> 6;
    }
    hash += hash << 3;
    hash ^= hash >> 11;
    return hash + (hash << 15);
}

// VISE trainer/console menu actions (including Pause so Esc never opens the Pause Menu
// while Kuro MDRenu is open). Leave look and steering alone.
constexpr uint32_t kMenuActions[] = {
    actionHash("INPUT_PHONE"), actionHash("INPUT_CELLPHONE_CANCEL"),
    actionHash("INPUT_FRONTEND_PAUSE"), actionHash("INPUT_FRONTEND_PAUSE_ALTERNATE"),
    actionHash("INPUT_GAME_MENU_UP"), actionHash("INPUT_GAME_MENU_DOWN"),
    actionHash("INPUT_GAME_MENU_LEFT"), actionHash("INPUT_GAME_MENU_RIGHT"),
    actionHash("INPUT_GAME_MENU_ACCEPT"), actionHash("INPUT_GAME_MENU_CANCEL"),
    actionHash("INPUT_GAME_MENU_OPTION"),
    actionHash("INPUT_GAME_MENU_TAB_LEFT"), actionHash("INPUT_GAME_MENU_TAB_RIGHT"),
    actionHash("INPUT_FRONTEND_UP"), actionHash("INPUT_FRONTEND_DOWN"),
    actionHash("INPUT_FRONTEND_LEFT"), actionHash("INPUT_FRONTEND_RIGHT"),
    actionHash("INPUT_FRONTEND_ACCEPT"), actionHash("INPUT_FRONTEND_CANCEL"),
    actionHash("INPUT_FRONTEND_X"), actionHash("INPUT_FRONTEND_Y"),
    actionHash("INPUT_HUD_SPECIAL"), actionHash("INPUT_SPECIAL_ABILITY"),
    actionHash("INPUT_JUMP"), actionHash("INPUT_SPRINT"), actionHash("INPUT_ENTER"),
    actionHash("INPUT_ATTACK"), actionHash("INPUT_AIM"), actionHash("INPUT_RELOAD"),
    actionHash("INPUT_MELEE_ATTACK_LIGHT"), actionHash("INPUT_MELEE_ATTACK_HEAVY"),
    actionHash("INPUT_OPEN_WHEEL_MENU"), actionHash("INPUT_COVER"),
    actionHash("INPUT_CONTEXT"), actionHash("INPUT_CONTEXT_Y"),
    actionHash("INPUT_VEH_ATTACK"), actionHash("INPUT_VEH_AIM"),
    actionHash("INPUT_VEH_EXIT"), actionHash("INPUT_VEH_HORN"), actionHash("INPUT_VEH_HANDBRAKE"),
};

// Narrow action subset kept disabled during the bounded post-close Esc/Backspace latch so
// closing the menu never leaks into the Pause Menu while movement/steering resume immediately.
constexpr uint32_t kPostCloseBackActions[] = {
    actionHash("INPUT_FRONTEND_PAUSE"),
    actionHash("INPUT_FRONTEND_PAUSE_ALTERNATE"),
    actionHash("INPUT_FRONTEND_CANCEL"),
    actionHash("INPUT_GAME_MENU_CANCEL"),
};

bool isBackKeyPhysicallyDown() noexcept {
    return ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0) ||
           ((GetAsyncKeyState(VK_BACK) & 0x8000) != 0);
}

using GetAsyncKeyStateFn = SHORT(WINAPI*)(int);

std::atomic<bool>               g_iatMenuOpen{false};
std::atomic<bool>               g_iatEscLatchActive{false};
std::atomic<int>                g_iatHotkeyVk{0x7A};
std::atomic<GetAsyncKeyStateFn> g_origGetAsyncKeyState{nullptr};
std::atomic<uint32_t>           g_iatInFlight{0u};

struct IatInFlightScope {
    IatInFlightScope() noexcept {
        g_iatInFlight.fetch_add(1u, std::memory_order_acq_rel);
    }
    ~IatInFlightScope() noexcept {
        g_iatInFlight.fetch_sub(1u, std::memory_order_acq_rel);
    }
};

SHORT WINAPI hookedHostGetAsyncKeyState(int vkey) noexcept {
    IatInFlightScope scope{};
    const int hotkey = g_iatHotkeyVk.load(std::memory_order_acquire);

    if (vkey >= 0 && g_iatMenuOpen.load(std::memory_order_acquire)) {
        if (shouldSuppressGameVk(static_cast<uint32_t>(vkey), true, hotkey)) {
            return 0;
        }
    }

    const auto orig = g_origGetAsyncKeyState.load(std::memory_order_acquire);

    // Post-close Escape/Backspace latch: after closing via Esc or Backspace, swallow both
    // until the host observes key-up (or the bounded timeout expires and uninstalls the hook).
    if ((vkey == VK_ESCAPE || vkey == VK_BACK) &&
        hotkey != vkey &&
        g_iatEscLatchActive.load(std::memory_order_acquire)) {
        const SHORT raw = orig ? orig(vkey) : 0;
        if ((raw & static_cast<SHORT>(0x8000)) == 0) {
            const int otherVk = (vkey == VK_ESCAPE) ? VK_BACK : VK_ESCAPE;
            const SHORT otherRaw = (orig && hotkey != otherVk) ? orig(otherVk) : 0;
            if ((otherRaw & static_cast<SHORT>(0x8000)) == 0) {
                g_iatEscLatchActive.store(false, std::memory_order_release);
            }
        }
        return 0;
    }

    return orig ? orig(vkey) : 0;
}

bool pinSelfModuleForSafety() noexcept {
    HMODULE mod = nullptr;
    return GetModuleHandleExW(
               GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
               reinterpret_cast<LPCWSTR>(&hookedHostGetAsyncKeyState),
               &mod) != FALSE;
}

bool drainIatInFlight(uint32_t timeoutMs) noexcept {
    const uint64_t startMs = GetTickCount64();
    while (g_iatInFlight.load(std::memory_order_acquire) != 0u) {
        if ((GetTickCount64() - startMs) >= timeoutMs) {
            return false;
        }
        if (!SwitchToThread()) {
            Sleep(1);
        }
    }
    return true;
}

void** scanIatGuarded(const uint8_t* base) noexcept {
    if (!base) return nullptr;
    __try {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
        if (dos->e_lfanew < static_cast<LONG>(sizeof(IMAGE_DOS_HEADER))) return nullptr;

        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;

        const auto& impDir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if (impDir.VirtualAddress == 0u || impDir.Size == 0u) return nullptr;

        const auto* desc =
            reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + impDir.VirtualAddress);
        for (; desc->Name != 0u; ++desc) {
            const char* dllName = reinterpret_cast<const char*>(base + desc->Name);
            if (!dllName || _stricmp(dllName, "user32.dll") != 0) {
                continue;
            }
            const DWORD origRva = desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk;
            if (origRva == 0u || desc->FirstThunk == 0u) {
                continue;
            }
            const auto* origThunk = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + origRva);
            auto*       iatThunk  = reinterpret_cast<IMAGE_THUNK_DATA*>(
                const_cast<uint8_t*>(base) + desc->FirstThunk);

            for (; origThunk->u1.AddressOfData != 0u; ++origThunk, ++iatThunk) {
                if (IMAGE_SNAP_BY_ORDINAL(origThunk->u1.Ordinal)) {
                    continue;
                }
                const auto* impName = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(
                    base + origThunk->u1.AddressOfData);
                if (std::strcmp(reinterpret_cast<const char*>(impName->Name), "GetAsyncKeyState") == 0) {
                    return reinterpret_cast<void**>(&iatThunk->u1.Function);
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    return nullptr;
}

}  // namespace

bool shouldSuppressGameVk(uint32_t vk, bool menuOpen, int hotkeyVk) noexcept {
    if (!menuOpen) {
        return false;
    }
    if (hotkeyVk > 0 && vk == static_cast<uint32_t>(hotkeyVk)) {
        return false;
    }

    switch (vk) {
    case 0x26u:  // VK_UP
    case 0x28u:  // VK_DOWN
    case 0x25u:  // VK_LEFT
    case 0x27u:  // VK_RIGHT
    case 0x0Du:  // VK_RETURN
    case 0x08u:  // VK_BACK
    case 0x1Bu:  // VK_ESCAPE (menu close key; prevents pause menu opening)
    case 0x21u:  // VK_PRIOR (PageUp)
    case 0x22u:  // VK_NEXT (PageDown)
    case 0x23u:  // VK_END
    case 0x24u:  // VK_HOME
    case 0x60u:  // VK_NUMPAD0
    case 0x62u:  // VK_NUMPAD2
    case 0x64u:  // VK_NUMPAD4
    case 0x65u:  // VK_NUMPAD5
    case 0x66u:  // VK_NUMPAD6
    case 0x68u:  // VK_NUMPAD8
    case 0xBFu:  // VK_OEM_2 ('/')
        return true;
    default:
        return false;
    }
}

void** findUser32GetAsyncKeyStateIatSlot(const uint8_t* moduleBase) noexcept {
    return scanIatGuarded(moduleBase);
}

bool HostKeyIatGuard::installAtSlot(void** slot) noexcept {
    if (!slot) return false;
    if (iatSlot_ != nullptr) return true;

    auto origFn = reinterpret_cast<GetAsyncKeyStateFn>(*slot);
    if (!origFn || origFn == &hookedHostGetAsyncKeyState) {
        return false;
    }

    g_origGetAsyncKeyState.store(origFn, std::memory_order_release);

    DWORD oldProt = 0u;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &oldProt)) {
        g_origGetAsyncKeyState.store(nullptr, std::memory_order_release);
        return false;
    }

    void* prev = InterlockedCompareExchangePointer(
        slot,
        reinterpret_cast<void*>(&hookedHostGetAsyncKeyState),
        reinterpret_cast<void*>(origFn));

    DWORD dummy = 0u;
    (void)VirtualProtect(slot, sizeof(void*), oldProt, &dummy);

    if (prev != reinterpret_cast<void*>(origFn)) {
        g_origGetAsyncKeyState.store(nullptr, std::memory_order_release);
        return false;
    }

    iatSlot_            = slot;
    chainedOnUninstall_ = false;
    return true;
}

bool HostKeyIatGuard::installHost() noexcept {
    if (iatSlot_ != nullptr) return true;
    // Patch ONLY the main host executable's IAT — never Kuro MDRenu.asi's own IAT.
    HMODULE hostMod = GetModuleHandleW(nullptr);
    if (!hostMod) return false;
    void** slot = findUser32GetAsyncKeyStateIatSlot(reinterpret_cast<const uint8_t*>(hostMod));
    if (!slot) return false;
    return installAtSlot(slot);
}

void HostKeyIatGuard::setState(bool menuOpen, int hotkeyVk) noexcept {
    g_iatHotkeyVk.store(hotkeyVk, std::memory_order_release);
    if (menuOpen) {
        g_iatEscLatchActive.store(false, std::memory_order_release);
    }
    g_iatMenuOpen.store(menuOpen, std::memory_order_release);
}

bool HostKeyIatGuard::escLatchActive() const noexcept {
    return g_iatEscLatchActive.load(std::memory_order_acquire);
}

void HostKeyIatGuard::updateInstalledState(bool menuOpen,
                                           int hotkeyVk,
                                           uint64_t nowMs,
                                           bool closedViaEsc) noexcept {
    if (menuOpen) {
        escLatchStartMs_ = 0u;
        setState(true, hotkeyVk);
        return;
    }

    // Menu is closed.
    g_iatHotkeyVk.store(hotkeyVk, std::memory_order_release);
    g_iatMenuOpen.store(false, std::memory_order_release);

    if (closedViaEsc && iatSlot_ != nullptr && hotkeyVk != VK_ESCAPE && hotkeyVk != VK_BACK) {
        // Arm bounded post-close Esc/Backspace latch so the closing press cannot leak into the pause menu.
        escLatchStartMs_ = nowMs;
        g_iatEscLatchActive.store(true, std::memory_order_release);
        return;
    }

    if (g_iatEscLatchActive.load(std::memory_order_acquire)) {
        const bool timedOut = (nowMs >= escLatchStartMs_) &&
                              ((nowMs - escLatchStartMs_) >= kEscLatchTimeoutMs);
        if (!timedOut) {
            return;
        }
        g_iatEscLatchActive.store(false, std::memory_order_release);
    }

    if (iatSlot_) {
        uninstall();
    }
}

void HostKeyIatGuard::update(bool menuOpen,
                             int hotkeyVk,
                             uint64_t nowMs,
                             bool closedViaEsc) noexcept {
    if (menuOpen && !iatSlot_) {
        setState(true, hotkeyVk);
        (void)installHost();
    }
    updateInstalledState(menuOpen, hotkeyVk, nowMs, closedViaEsc);
}

void HostKeyIatGuard::uninstall() noexcept {
    g_iatMenuOpen.store(false, std::memory_order_release);
    g_iatEscLatchActive.store(false, std::memory_order_release);
    escLatchStartMs_ = 0u;
    if (!iatSlot_) {
        return;
    }

    const auto orig = g_origGetAsyncKeyState.load(std::memory_order_acquire);
    bool restored   = false;

    if (orig) {
        DWORD oldProt = 0u;
        if (VirtualProtect(iatSlot_, sizeof(void*), PAGE_READWRITE, &oldProt)) {
            void* prev = InterlockedCompareExchangePointer(
                iatSlot_,
                reinterpret_cast<void*>(orig),
                reinterpret_cast<void*>(&hookedHostGetAsyncKeyState));
            DWORD dummy = 0u;
            (void)VirtualProtect(iatSlot_, sizeof(void*), oldProt, &dummy);
            restored = (prev == reinterpret_cast<void*>(&hookedHostGetAsyncKeyState));
        }
    }

    iatSlot_ = nullptr;

    if (restored) {
        if (drainIatInFlight(50u)) {
            g_origGetAsyncKeyState.store(nullptr, std::memory_order_release);
        } else {
            // Live caller still in-flight: keep orig intact and pin module for safety.
            chainedOnUninstall_ = true;
            (void)pinSelfModuleForSafety();
        }
    } else {
        // Another plugin chained over the host IAT slot: keep passthrough orig intact and pin module.
        chainedOnUninstall_ = true;
        (void)pinSelfModuleForSafety();
    }
}

void MenuActionGuard::probe(const vise::Host& host) noexcept {
    api_ = nullptr;
    uint64_t resolved = 0;
    if (host.has_natives() &&
        host.resolve_native_name("PAD::DISABLE_CONTROL_ACTION", &resolved) == VISE_OK &&
        resolved == kDisableControlAction) {
        api_ = host.get();
    }
}

void MenuActionGuard::update(bool menuOpen, uint64_t nowMs, bool closedViaBack) noexcept {
    // These disables expire each frame. Never force-enable another plugin's controls.
    if (!api_) {
        backLatchActive_ = false;
        return;
    }
    const vise::Host host(api_);
    if (!host.has_natives()) {
        if (!menuOpen) backLatchActive_ = false;
        return;
    }

    auto disableBatch = [&](const uint32_t* actions, std::size_t count) noexcept {
        for (int32_t group : {0, 2}) {
            for (std::size_t i = 0u; i < count; ++i) {
                vise::NativeCall call{};
                call.push_i32(group);
                call.push_u32(actions[i]);
                call.push_bool(true);
                if (host.invoke_native(kDisableControlAction, call) != VISE_OK) {
                    return; // Stop this batch. A transient error can recover next tick.
                }
            }
        }
    };

    if (menuOpen) {
        backLatchActive_  = false;
        backLatchStartMs_ = 0u;
        disableBatch(kMenuActions, std::size(kMenuActions));
        return;
    }

    if (closedViaBack) {
        backLatchActive_  = true;
        backLatchStartMs_ = nowMs;
    }
    if (!backLatchActive_) {
        return;
    }

    const uint64_t elapsed = (nowMs >= backLatchStartMs_) ? (nowMs - backLatchStartMs_) : kBackLatchMaxMs;
    const bool stillDown = backKeyDownFn_ ? backKeyDownFn_() : isBackKeyPhysicallyDown();
    const bool keepLatched = closedViaBack || (elapsed < kBackLatchMinMs) || (stillDown && elapsed < kBackLatchMaxMs);
    if (!keepLatched) {
        backLatchActive_  = false;
        backLatchStartMs_ = 0u;
        return;
    }

    disableBatch(kPostCloseBackActions, std::size(kPostCloseBackActions));
}

void XInputSuppressor::setCustomCallback(SetSuppressMaskFn fn) noexcept {
    shutdown();
    probed_    = true;
    setMaskFn_ = fn;
    lastMask_  = 0u;
}

void XInputSuppressor::resolveLazy() noexcept {
    if (probed_) return;
    probed_ = true;

    static constexpr const wchar_t* kDlls[] = {
        L"xinput1_4.dll",
        L"xinput9_1_0.dll",
        L"xinput1_3.dll",
    };

    // Pass 1: prefer already-loaded VISE XInput proxy (no extra LoadLibrary).
    for (const wchar_t* dll : kDlls) {
        HMODULE mod = GetModuleHandleW(dll);
        if (!mod) continue;
        auto fn = reinterpret_cast<SetSuppressMaskFn>(
            GetProcAddress(mod, "vise_xinput_set_suppress_mask"));
        if (fn) {
            loadedMod_  = mod;
            ownsModule_ = false;
            setMaskFn_  = fn;
            return;
        }
    }

    // Pass 2: lazily check LoadLibraryW if the proxy has not been loaded yet.
    for (const wchar_t* dll : kDlls) {
        HMODULE mod = LoadLibraryW(dll);
        if (!mod) continue;
        auto fn = reinterpret_cast<SetSuppressMaskFn>(
            GetProcAddress(mod, "vise_xinput_set_suppress_mask"));
        if (fn) {
            loadedMod_  = mod;
            ownsModule_ = true;
            setMaskFn_  = fn;
            return;
        }
        FreeLibrary(mod);
    }
}

void XInputSuppressor::applyMask(uint16_t mask) noexcept {
    if (setMaskFn_ && mask != lastMask_) {
        setMaskFn_(mask);
        lastMask_ = mask;
    }
}

void XInputSuppressor::update(bool menuOpen) noexcept {
    if (menuOpen) {
        resolveLazy();
        applyMask(kXInputMenuSuppressMask);
    } else if (lastMask_ != 0u) {
        applyMask(0u);
    }
}

void XInputSuppressor::shutdown() noexcept {
    if (lastMask_ != 0u) {
        applyMask(0u);
    }
    if (ownsModule_ && loadedMod_) {
        FreeLibrary(static_cast<HMODULE>(loadedMod_));
    }
    loadedMod_  = nullptr;
    ownsModule_ = false;
    setMaskFn_  = nullptr;
    probed_     = false;
    lastMask_   = 0u;
}

}  // namespace mm
