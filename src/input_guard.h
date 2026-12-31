#pragma once

#include <cstdint>

namespace vise { class Host; }
struct vise_host_api_v1;

namespace mm {

// Clean-room Windows XInput button bitmasks (mirroring VISE vise-menu input_nav.hpp).
inline constexpr uint16_t kXInputDpadUp    = 0x0001u;
inline constexpr uint16_t kXInputDpadDown  = 0x0002u;
inline constexpr uint16_t kXInputDpadLeft  = 0x0004u;
inline constexpr uint16_t kXInputDpadRight = 0x0008u;
inline constexpr uint16_t kXInputStart     = 0x0010u;
inline constexpr uint16_t kXInputA         = 0x1000u;
inline constexpr uint16_t kXInputB         = 0x2000u;
inline constexpr uint16_t kXInputX         = 0x4000u;

// XInput buttons suppressed from game XInputGetState while Kuro MDRenu is open.
// Includes Start so opening/backing out does not leak into the game pause menu.
inline constexpr uint16_t kXInputMenuSuppressMask =
    kXInputDpadUp | kXInputDpadDown | kXInputDpadLeft | kXInputDpadRight |
    kXInputStart | kXInputA | kXInputB | kXInputX;

// Pure predicate mirroring VISE vise-menu's should_suppress_game_vk plus VK_ESCAPE:
//   - Returns false whenever menuOpen is false.
//   - Never suppresses the configured menu hotkeyVk so Kuro MDRenu can always toggle/close.
//   - Suppresses menu navigation & close keys: arrows, Return, Backspace, Escape,
//     PageUp/PageDown, Home/End, numpad 0/2/4/5/6/8, and '/' (VK_OEM_2).
bool shouldSuppressGameVk(uint32_t vk, bool menuOpen, int hotkeyVk = 0x7A) noexcept;

// Locates the USER32.dll!GetAsyncKeyState IAT pointer slot inside a mapped PE image
// (SEH-guarded). Never touches WndProc, RawInput, game code, or Kuro MDRenu's own IAT.
void** findUser32GetAsyncKeyStateIatSlot(const uint8_t* moduleBase) noexcept;

// Scoped guard for the host executable's USER32.dll!GetAsyncKeyState IAT slot.
//   - Lazily installed only when the menu is opened (zero host mutation while closed/offline).
//   - Patches ONLY the single pointer slot in the host executable's IAT (PAGE_READWRITE).
//   - Kuro MDRenu's own MenuInputPoller calls GetAsyncKeyState through Kuro MDRenu.asi's
//     separate IAT and continues receiving F11/arrows/Enter/Esc unaffected.
//   - Restores the original host IAT slot via atomic CAS on close and on shutdown.
//   - When closed via Escape, keeps a brief bounded latch (until host observes VK_ESCAPE
//     key-up or kEscLatchTimeoutMs elapses) so the close press cannot leak into the pause menu.
class HostKeyIatGuard {
public:
    static constexpr uint64_t kEscLatchTimeoutMs = 400u;

    HostKeyIatGuard() = default;
    ~HostKeyIatGuard() noexcept { uninstall(); }

    HostKeyIatGuard(const HostKeyIatGuard&) = delete;
    HostKeyIatGuard& operator=(const HostKeyIatGuard&) = delete;

    // Updates live suppression state. Installs lazily on open; restores on close
    // (or after bounded Escape key-up latch when closedViaEsc is true).
    void update(bool menuOpen,
                int hotkeyVk,
                uint64_t nowMs = 0u,
                bool closedViaEsc = false) noexcept;

    // Restores the host IAT slot (if installed) and clears all suppression state/latches.
    void uninstall() noexcept;

    // Testable helpers targeting an explicit IAT slot (for synthetic offline unit tests).
    bool installAtSlot(void** slot) noexcept;
    void setState(bool menuOpen, int hotkeyVk) noexcept;
    void updateInstalledState(bool menuOpen,
                              int hotkeyVk,
                              uint64_t nowMs,
                              bool closedViaEsc) noexcept;

    bool   installed() const noexcept { return iatSlot_ != nullptr; }
    bool   escLatchActive() const noexcept;
    void** iatSlot() const noexcept { return iatSlot_; }
    bool   restoreFailedOrChained() const noexcept { return chainedOnUninstall_; }

private:
    bool installHost() noexcept;

    void**   iatSlot_            = nullptr;
    bool     chainedOnUninstall_ = false;
    uint64_t escLatchStartMs_    = 0u;
};

// Dynamic VISE proxy XInput suppression helper.
// Resolves vise_xinput_set_suppress_mask lazily from xinput1_4 / xinput9_1_0 / xinput1_3
// and masks D-Pad + A/B/X while the menu is open, clearing to 0 on close/shutdown.
class XInputSuppressor {
public:
    using SetSuppressMaskFn = void(__stdcall*)(uint16_t);

    XInputSuppressor() = default;
    ~XInputSuppressor() noexcept { shutdown(); }

    XInputSuppressor(const XInputSuppressor&) = delete;
    XInputSuppressor& operator=(const XInputSuppressor&) = delete;

    // Testable injection hook (avoids touching system DLLs in unit tests).
    void setCustomCallback(SetSuppressMaskFn fn) noexcept;

    void update(bool menuOpen) noexcept;
    void shutdown() noexcept;

    bool     available() const noexcept { return setMaskFn_ != nullptr; }
    uint16_t lastAppliedMask() const noexcept { return lastMask_; }

private:
    void resolveLazy() noexcept;
    void applyMask(uint16_t mask) noexcept;

    void*             loadedMod_   = nullptr;
    bool              ownsModule_  = false;
    bool              probed_      = false;
    SetSuppressMaskFn setMaskFn_   = nullptr;
    uint16_t          lastMask_    = 0u;
};

// Frame-local PAD actions are independent of the keyboard and proxy filters.
// The runtime owns the host for the guard's lifetime. Never invoke it during teardown.
// Disables INPUT_FRONTEND_PAUSE / INPUT_FRONTEND_PAUSE_ALTERNATE while open and during a
// bounded post-close latch after Esc/Backspace closes the menu so the close press cannot
// leak into the game's Pause Menu (including queued wrapper key-tap latches).
class MenuActionGuard {
public:
    static constexpr uint64_t kBackLatchMinMs = 260u;
    static constexpr uint64_t kBackLatchMaxMs = 450u;
    using BackKeyDownFn = bool(*)() noexcept;

    void probe(const vise::Host& host) noexcept;
    void update(bool menuOpen, uint64_t nowMs = 0u, bool closedViaBack = false) noexcept;
    void shutdown() noexcept {
        api_             = nullptr;
        backLatchActive_ = false;
        backLatchStartMs_ = 0u;
    }

    // Testable hook overriding live GetAsyncKeyState check during post-close latch tests.
    void setBackKeyDownProbe(BackKeyDownFn fn) noexcept { backKeyDownFn_ = fn; }
    bool backLatchActive() const noexcept { return backLatchActive_; }

private:
    const vise_host_api_v1* api_              = nullptr;
    BackKeyDownFn           backKeyDownFn_    = nullptr;
    bool                    backLatchActive_  = false;
    uint64_t                backLatchStartMs_ = 0u;
};

// Combined input suppression coordinator driven from the script tick.
class MenuInputGuard {
public:
    MenuInputGuard() = default;
    void probeActions(const vise::Host& host) noexcept { actions_.probe(host); }
    ~MenuInputGuard() noexcept { shutdown(); }

    MenuInputGuard(const MenuInputGuard&) = delete;
    MenuInputGuard& operator=(const MenuInputGuard&) = delete;

    void update(bool menuOpen,
                int hotkeyVk,
                uint64_t nowMs = 0u,
                bool closedViaEsc = false) noexcept {
        iatGuard_.update(menuOpen, hotkeyVk, nowMs, closedViaEsc);
        xinput_.update(menuOpen);
        actions_.update(menuOpen, nowMs, closedViaEsc);
    }

    void shutdown() noexcept {
        actions_.shutdown();
        xinput_.shutdown();
        iatGuard_.uninstall();
    }

    const HostKeyIatGuard&  iatGuard() const noexcept { return iatGuard_; }
    const XInputSuppressor& xinput() const noexcept { return xinput_; }

private:
    HostKeyIatGuard  iatGuard_{};
    XInputSuppressor xinput_{};
    MenuActionGuard  actions_{};
};

}  // namespace mm
