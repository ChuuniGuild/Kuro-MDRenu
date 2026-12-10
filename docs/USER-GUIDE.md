# Kuro MDRenu User Guide (v0.2.0)

Kuro MDRenu is the unified **VISE v0.3.2 (C ABI 1.1)** menu and mod base for **Americas / Sun VIulcan 1.0.2.1**. Version 0.2.0 merges Criminal Profile, Focus, PlayerControl (v2.1), and CameraFix (v0.1) into a single `KuroMDRenu.asi` with one menu, one script tick, one input guard, one unified `KuroMDRenu.ini`, and a double-buffered top-left overlay.

---

## 1. Installation

1. Close the game.
2. **Remove standalone copies** of `PlayerControl.asi` and `CameraFix.asi` from `plugins\` before installing Kuro MDRenu v0.2.0.
   - If either standalone DLL is still present, Kuro detects it via process slots and first-tick module checks and disables only that integrated submodule so hooks never collide.
3. Extract the `KuroMDRenu-v0.2.0.zip` contents into your VISE `plugins\` directory, keeping this layout:

```text
plugins\
  KuroMDRenu.asi
  KuroMDRenu.ini
  assets\
    kuro-banner.png
  docs\
    USER-GUIDE.md
    DEVELOPING.md
  README.md
  INSTALL.txt
  THIRD-PARTY.txt
  LICENSE-KEROSENE.txt
  BUILD-REPORT.md
```

4. Do not install a second copy of `KuroMDRenu.asi` under another filename. Duplicate copies stand down automatically with zero hooks.
5. Launch the game through VISE and press **F6** (configurable in `KuroMDRenu.ini`).

---

## 2. Menu Controls & Overlay Behavior

The menu opens at the **top-left** of the game window (`gameRc.left + 16, gameRc.top + 16`, clamped onscreen). It renders to an offscreen double-buffered GDI backbuffer and no longer repaints unconditionally on the 100 ms timer — invalidating only when visible menu state changes or the game window moves/resizes. This is designed to remove the observed GDI flicker, with live FrameGen/DWM confirmation still pending.

- **F6** (or configured `hotkey=`): open/close the menu
- **Up / Down**: move selection
- **Left / Right**: cycle profile choices or adjust temperament score
- **Enter**: open page, toggle setting, or apply action
- **Esc**: return to Home page, or close menu from Home

While the menu is open:
- Menu navigation keys (arrows, Enter, Backspace, Escape, PageUp/PageDown, Home/End, numpad nav, `/`) and XInput D-Pad + A/B/X are suppressed from the game.
- Closing with **Esc** arms a bounded release latch (up to 400 ms or key-up) so Escape does not leak into the game's pause menu.
- **PlayerControl receives all-false input** whenever the menu is open, cleanly releasing any held vehicle freeze or on-foot ragdoll hold without snapping.

---

## 3. Features & Pages

### Home (`Kuro MDRenu`)
- **Criminal Profile** — opens Jason and Lucia temperament controls.
- **Focus** — opens Unlimited Focus, manual Refill Focus, and live meter readout.
- **PlayerControl** — opens on-foot ragdoll and vehicle physics controls (default **ON**).
- **CameraFix** — opens cinematic vehicle/director camera suppression controls (default **OFF**).
- **Story Lock** — session-only safety toggle (always boots **ON**).
- **Reload Config** — reloads `KuroMDRenu.ini` cleanly on demand (auto-reload also checks the file once per second).

### Criminal Profile
- **Jason / Lucia — Profile**: select among `Professional`, `Hardened`, `Violent`, `Psycho`, and `Irredeemable`, then press Enter to apply.
- **Jason / Lucia — Score**: adjust exact temperament score from `-100` to `+10` and press Enter to apply.
- **Jason / Lucia — Lock Profile**: polls once per second and restores the pinned profile/score if it drifts.
- **Story Lock**: all Criminal Profile writes and lock restorations pause while Story Lock is ON and a mission, cutscene, or unknown story state is active.

### Focus
- **Unlimited Focus**: tops up the Focus meter four times per second while ON.
- **Refill Focus**: runs a bounded saturation pass until full.
- **Current Focus**: displays the game's live meter value (`Off` when story-disabled).
- **Story Lock**: Focus is **independent** of mission/cutscene Story Lock, but **always preserves** the game's native `IS_SPECIAL_ABILITY_ENABLED` check so it never charges a story-disabled Focus (even if Story Lock is turned OFF).

### PlayerControl (Default ON)
- **Enable PlayerControl**: toggles integrated PlayerControl ON/OFF (default **ON**).
- **Status**: shows `Inactive`, `Active (Ready)`, `Active (<phase>)`, `Active (Vehicle)`, `Paused (Menu)`, `Disabled (standalone)`, or `Unavailable`.
- **Vehicle Control**: enables/disables Mouse3 vehicle manipulation. Seated peds are **never** ragdolled even when Vehicle Control is OFF.
- **Known type-0 oddity**: in the merged build, `vehicleForceType = 0` may leave vehicles unresponsive while `vehicleForceType = 1` works. The standalone accepts both. The merged default is therefore type `1` with base/vertical forces `1.25 / 2.0`; no force-handler code was changed.
- **Release Mode**: `Natural` (default — stops forces on release, preserves limp momentum, never auto-calls `SET_PED_CAN_RAGDOLL(false)`; press **N** for explicit cut) or `Blend after settle` (timed fallback cut after settling).
- **Reload Config**: reloads `[PlayerControl]` tuning from `KuroMDRenu.ini`.
- **Controls (Gen-5)**: hold **Mouse3** (`activate`), **WASD** move, **X / Z** up/down, **Shift** (3x), **Ctrl** (10x), **Shift+Ctrl** (30x), **RMB** freeze, **Space** vehicle spin mode, **Q** hop, **N** explicit ragdoll cut.
- **Story Lock**: PlayerControl is **completely independent** of Story Lock.
- Retired standalone controls: dead **F10** HUD toggle and standalone **F9** reload are removed; use the menu and unified `KuroMDRenu.ini`.

### CameraFix (Default OFF)
- **Enable CameraFix**: flips atomic suppression policy ON/OFF (default **OFF**). Detours are installed once on the first eligible live script tick and never installed or removed on toggle/reload.
- **Status**:
  - `Inactive`: CameraFix is OFF (detours pass through untouched).
  - `Active`: CameraFix is ON and permitted (free roam with Story Lock ON, or anytime with Story Lock OFF).
  - `Blocked`: CameraFix is ON, Story Lock is ON, and a mission, cutscene, or unknown story state is active (detours pass through untouched; director exit paused).
  - `Disabled (standalone)`: standalone `CameraFix.asi` or another `CFX1` slot owner is loaded.
  - `Unavailable`: CameraFix detour anchors did not match, or the atomic near-relay vehicle detour failed to install (or has not installed yet). When the vehicle detour is absent, CameraFix is forced OFF, the optional headshot observer and director exit actions are skipped, and status stays `Unavailable` with the failure reason even if cinematic natives exist.
- **Suppress Vehicle Cam**: intercepts the vehicle cinematic setter and forwards `original(false)` while active so bit 5 is cleared cleanly (never drops `true` early).
- **Exit Active Cinematics**: calls `_TRIGGER_CINEMATIC_CAM_EXIT` during active cinematic rendering when no script force bits are set, bounded by `exitRetryMs` and `maxExitAttempts`.
- **Diagnostics**: toggles rate-limited hook/director/read-only timescale diagnostic logs.
- **Detour & Guard**: displays detour install mode and current Story Lock state.
- Retired standalone controls: standalone **F7** toggle and redundant `Scope` INI setting are replaced by the Kuro menu and Story Lock.

---

## 4. Story Lock: Exact Scope & Default

| Feature | Gated by Story Lock? | Notes |
|---|---|---|
| **Criminal Profile** | **YES** | Writes & lock enforcement pause during missions, cutscenes, or unknown story state when Story Lock is ON. |
| **CameraFix** | **YES** | Status shows `Blocked` and detours pass through during missions, cutscenes, or unknown story state when Story Lock is ON. |
| **Focus** | **NO** | Runs during missions/cutscenes, **but always enforces** native `IS_SPECIAL_ABILITY_ENABLED` (never charges story-disabled Focus). |
| **PlayerControl** | **NO** | Completely independent of Story Lock. |

- Story Lock **always boots ON** at every launch and is **never persisted OFF** to `KuroMDRenu.ini`. Turning it OFF on the Home page applies to the current session only.

---

## 5. Configuration & Migration (`KuroMDRenu.ini`)

- **Backward compatible**: a v0.1.0 `KuroMDRenu.ini` containing only `hotkey=F7` continues to work unchanged; PlayerControl defaults to `enabled = true`; CameraFix remains `enabled = false`.
- **Unified sections**:
  - `[General]` (plus optional root `hotkey=`): menu hotkey.
  - `[PlayerControl]`: `enabled`, Gen-5 key bindings, Gen-4 ragdoll/settle settings, on-foot force tuning, `vehicle*` tuning, `notifications`, `verboseLog`.
  - `[CameraFix]`: `enabled`, `suppressVehicleCam`, `exitActiveCinematics`, `diagnostics`, `exitRetryMs`, `maxExitAttempts`, `observeHeadshotRegister`.
- **Legacy `PlayerControl.ini` migration**: if you paste existing `[Keys]`, `[Ragdoll]`, `[OnFootForce]`, or `[Vehicle]` sections into `KuroMDRenu.ini`, the parser accepts them cleanly while ignoring retired `hud` / `reload` keys.
- **Fail-closed strict reload**: if `KuroMDRenu.ini` has syntax errors, unknown sections/keys (typos), out-of-range numeric overflows, or invalid values on hot-reload, Kuro rejects the file, logs a warning, keeps your previous active settings, and **never** silently resets keys to defaults or enables features.

---

## 6. Safe Enable / Disable

- Turning **PlayerControl** OFF (or opening the menu) immediately feeds all-false input, unfreezes any frozen vehicle, restores saved entity proofs, and releases on-foot ragdoll sessions **without** calling `SET_PED_CAN_RAGDOLL(false)`.
- Turning **CameraFix** OFF flips atomic policy flags only; detours immediately pass every call straight through to the original game function.
- Unloading `KuroMDRenu.asi` restores original detour bytes first, drains in-flight hook callers, frees trampolines only when drained (or pins the module if unsafe), publishes PlayerControl reload handoff if needed, shuts down the overlay/input guard, and releases all process slots.

---

## 7. Troubleshooting & Known Runtime Limits

- **Menu does not open**: verify `KuroMDRenu.asi` is in `plugins\`, check the VISE log for duplicate-copy standby messages, and confirm `hotkey=` in `KuroMDRenu.ini`.
- **`Disabled (standalone)` on PlayerControl or CameraFix**: remove standalone `PlayerControl.asi` or `CameraFix.asi` from `plugins\` and restart the game.
- **`Unavailable` on CameraFix while core features work**: the split target check matched the 8 core anchors but failed one of the 5 CameraFix detour anchors, or the `<=8`-byte atomic near-relay vehicle detour could not be installed (CameraFix fails closed with the reason shown in Details even when cinematic natives resolve). Core features continue working safely.
- **`Story Lock: story state unknown`**: live natives have not attached yet, the executable anchors did not match Americas 1.0.2.1, or `ANIMSCENE::_IS_CUTSCENE_PLAYING` returned an error (fails closed immediately).
- **Known runtime-unverified items** (offline gates pass; live in-game verification still needed):
  - Live FrameGen / DWM flicker elimination and top-left multi-monitor/DPI rendering in-game.
  - Live one-shot 7B/8B atomic near-relay CameraFix detour behavior, trigger/dilation behavior, defeat consumer, and camera restoration across mission/cutscene transitions.
  - Live PlayerControl natural get-up feel, vehicle spin offset frame, and reload handoff recovery under VISE.
  - Live Criminal Profile record availability across saves and Focus saturation at all story levels.
