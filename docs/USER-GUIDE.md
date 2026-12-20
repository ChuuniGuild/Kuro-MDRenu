# Kuro MDRenu User Guide (v0.2.3)

Kuro MDRenu is the unified **VISE v0.6.0 (C ABI 1.7, backward-compatible with v0.5.2 ABI 1.6, v0.5.0 ABI 1.5, and v0.3.2 / v0.4.0 ABI 1.1)** menu and mod base for **Americas / Sun VIulcan 1.0.2.1**. Version 0.2.3 combines Criminal Profile, Focus, PlayerControl (v2.1), No Forced Cam (formerly CameraFix v0.2), Vehicle Hotwire Bypass, Cleanroom Bank/Workshop Unlocks, Personal Vehicle Registration (Street & High-End), and Do Not Disturb into a single `KuroMDRenu.asi` with one menu, one script tick, one input guard, one unified `KuroMDRenu.ini`, and a double-buffered top-left overlay plus bottom-center toast pill.

---

## 1. Installation

1. Close the game.
2. **Remove standalone copies** of `PlayerControl.asi` and `CameraFix.asi` from `plugins\` before installing Kuro MDRenu v0.2.3.
   - If either standalone DLL is still present, Kuro detects it via process slots and first-tick module checks and disables only that integrated submodule so hooks never collide.
3. Extract the `KuroMDRenu-v0.2.3.zip` contents into your VISE `plugins\` directory, keeping this layout:

```text
plugins\
  KuroMDRenu.asi
  KuroMDRenu.ini
  assets\
    kuro-banner.png
    emotes\
      kuro-emote-0.png .. kuro-emote-8.png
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

The menu opens at the **top-left** of the game window (`gameRc.left + 16, gameRc.top + 16`, clamped onscreen) with a classic Windows 98 e-girl chrome (`#E0CCD8` pink-tinted 3D bevels, 16-bit Bayer-dithered gradients, crisp non-antialiased typography, Grifchan-style rows, rotating 9-emote Kuro banner gallery, and a static late-90s pop-up web ad warning when `DevMode = true`). It renders to an offscreen double-buffered GDI backbuffer and never repaints unconditionally on the 100 ms timer — invalidating only when visible menu state changes (including the calm 6-second emote rotation while open) or the game window moves/resizes. This is designed to remove the observed GDI flicker, with live FrameGen/DWM confirmation still pending.

- **F6** (or configured `hotkey=`): open/close the menu
- **Up / Down**: move selection
- **Left / Right**: cycle profile choices or adjust temperament score
- **Enter**: open page, toggle setting, or apply action
- **Esc**: return to Home page, or close menu from Home

While the menu is open:
- Menu navigation keys (arrows, Enter, Backspace, Escape, PageUp/PageDown, Home/End, numpad nav, `/`) and XInput D-Pad + A/B/X are suppressed from the game.
- With VISE native support, Up Arrow navigates without opening the phone. The menu also blocks conflicting actions such as attack, sprint, vehicle exit and horn until you close it. Looking and steering remain available.
- Closing with **Esc** arms a bounded release latch (up to 400 ms or key-up) so Escape does not leak into the game's pause menu.
- **PlayerControl receives all-false input** whenever the menu is open, cleanly releasing any held vehicle freeze or on-foot ragdoll hold without snapping.

---

## 3. Features & Pages

### Home (`Kuro MDRenu`)
- **Criminal Profile** — opens Jason and Lucia temperament controls.
- **Focus** — opens Unlimited Focus, manual Refill Focus, and live meter readout.
- **PlayerControl** — opens on-foot ragdoll and vehicle physics controls (default **ON**, Hold on Mouse3 or optional Toggle).
- **No Forced Cam** — blocks forced vehicle slow-mo and combat headshot killcams (default **OFF**).
- **Saved Vehicles** *(DevMode only, WIP — paint jobs not yet reliably saved)* — save and respawn customized vehicles in Kuro's separate garage store (`plugins\KuroSavedVehicles\vehicles.json`) ahead of you without teleporting you inside or modifying game saves/vehicle registration.
- **Tools & Unlocks** — opens Vehicle Hotwire Bypass (`L` hotkey), Unlock Bank Account (4 BuckMe checking tiers), Unlock Workshops, Register Current Car, Register High-End Car, **Do Not Disturb**, and (in `DevMode`) diagnostic dump/trace tools.
- **Cyberpunk (WIP)** *(DevMode only)* — read-only staging slot for in-progress QuickHack & Sandevistan work.
- **Story Lock** — session-only safety toggle (always boots **ON**; never written to the INI).
- **Reload Config** — reloads `KuroMDRenu.ini` cleanly on demand (auto-reload also checks the file once per second).
- **Saved automatically** — toggling either **Lock Profile** switch, **Unlimited Focus**, **Enable PlayerControl**, **Vehicle Control**, **Activate Mode**, **Release Mode**, **Enable No Forced Cam**, **Suppress Vehicle Cam**, **Suppress Combat Killcam**, **Exit Active Cinematics**, **Diagnostics**, or **Do Not Disturb** writes that one setting back to `KuroMDRenu.ini` at once, so it is still set after a game restart (see section 5).

### Criminal Profile
- **Jason / Lucia — Profile**: select among `Professional`, `Hardened`, `Violent`, `Psycho`, and `Irredeemable`, then press Enter to apply.
- **Jason / Lucia — Score**: adjust exact temperament score from `-100` to `+10` and press Enter to apply.
- **Jason / Lucia — Lock Profile**: saves ON/OFF separately for each character. On startup or config reload, each enabled lock captures the first readable score and condition from the current game. It restores drift once per second. If the player disappears or script ticks pause for two seconds, the locks capture fresh values when play resumes.
- **Story Lock**: all Criminal Profile writes and lock restorations pause while Story Lock is ON and a mission, cutscene, or unknown story state is active.

### Focus
- **Unlimited Focus**: tops up the Focus meter four times per second while ON (default **OFF**; saved automatically).
- **Refill Focus**: runs a bounded saturation pass until full.
- **Current Focus**: displays the game's live meter value (`Off` when story-disabled).
- **Story Lock**: Focus is **independent** of mission/cutscene Story Lock, but **always preserves** the game's native `IS_SPECIAL_ABILITY_ENABLED` check so it never charges a story-disabled Focus (even if Story Lock is turned OFF).

### PlayerControl (Default ON)
- **Enable PlayerControl**: toggles integrated PlayerControl ON/OFF (default **ON**).
- **Status**: shows `Inactive`, `Active (Ready)`, `Active (<phase>)`, `Active (Vehicle)`, `Paused (Menu)`, `Disabled (standalone)`, or `Unavailable`.
- **Vehicle Control**: enables/disables Mouse3 vehicle manipulation. Seated peds are **never** ragdolled even when Vehicle Control is OFF.
- **Activate Mode**: `Hold` (default, hold Mouse3 / `[PlayerControl] activate`) or `Toggle` (press once to latch ON, press again to release; automatically unlatches on menu open, explicit **N** cut, entering/exiting a vehicle, death, or disabling PlayerControl).
- **Known type-0 oddity**: in the merged build, `vehicleForceType = 0` may leave vehicles unresponsive while `vehicleForceType = 1` works. The standalone accepts both. The merged default is therefore type `1` with base/vertical forces `1.25 / 2.0`; no force-handler code was changed.
- **Release Mode**: `Natural` (default — stops forces on release, preserves limp momentum, never auto-calls `SET_PED_CAN_RAGDOLL(false)`; press **N** for explicit cut) or `Blend after settle` (timed fallback cut after settling).
- **Reload Config**: reloads `[PlayerControl]` tuning from `KuroMDRenu.ini`.
- **Controls (Gen-5)**: hold **Mouse3** (`activate`), **WASD** move, **X / Z** up/down, **Shift** (3x), **Ctrl** (10x), **Shift+Ctrl** (30x), **RMB** freeze, **Space** vehicle spin mode, **Q** hop, **N** explicit ragdoll cut.
- **Story Lock**: PlayerControl is **completely independent** of Story Lock.
- **Saved automatically**: **Enable PlayerControl** (`[PlayerControl] enabled`), **Vehicle Control** (`vehicleEnabled`), **Activate Mode** (`activateMode`), and **Release Mode** (`releaseMode`) are written to `KuroMDRenu.ini` when you toggle them.
- Retired standalone controls: dead **F10** HUD toggle and standalone **F9** reload are removed; use the menu and unified `KuroMDRenu.ini`.

### No Forced Cam (Default OFF)
- **Enable No Forced Cam**: flips atomic suppression policy ON/OFF (default **OFF**). Detours are installed once on the first eligible live script tick and never installed or removed on toggle/reload.
- **Status**:
  - `Inactive`: No Forced Cam is OFF (detours pass through untouched).
  - `Active`: No Forced Cam is ON and permitted (free roam with Story Lock ON, or anytime with Story Lock OFF).
  - `Blocked`: No Forced Cam is ON, Story Lock is ON, and a mission, cutscene, or unknown story state is active (detours pass through untouched; director exit paused).
  - `Disabled (standalone)`: standalone `CameraFix.asi` or another `CFX1` slot owner is loaded.
  - `Unavailable`: No Forced Cam detour anchors did not match, or the atomic near-relay detour failed to install (or has not installed yet). When the detour is absent, No Forced Cam is forced OFF, the optional headshot observer and director exit actions are skipped, and status stays `Unavailable` with the failure reason even if cinematic natives exist.
- **Suppress Vehicle Cam**: blocks vehicle slow-mo cinematic activation (`0x8EDAEADB`) and its coupled slow-mo at SM3 `ContextUpdate` (`0x05069930`) + forces the vehicle cinematic setter (`0x03CE3340`) `false` while active.
- **Suppress Combat Killcam**: blocks combat headshot/execute killcam activation (`0xBAEE1CD8`) and its coupled `slot0` slow-mo at SM3 `ContextUpdate` (`0x05069930`) while active. Respects Story Lock, script force bits (`+0x3F6` b6, `+0x3F7` b0/b5, `+0x3F9` b1), and mid-shot toggle safety.
- **Exit Active Cinematics**: calls `_TRIGGER_CINEMATIC_CAM_EXIT` while in-vehicle (`+0x3F7` bit 3) during active cinematic rendering when no script force bits are set, bounded by `exitRetryMs` and `maxExitAttempts` (skipped on foot because SM2 ignores the exit bit off-vehicle).
- **Diagnostics**: toggles rate-limited hook/director/read-only timescale diagnostic logs.
- **Saved automatically**: **Enable No Forced Cam**, **Suppress Vehicle Cam**, **Suppress Combat Killcam**, **Exit Active Cinematics**, and **Diagnostics** are written to `[NoForcedCam]` in `KuroMDRenu.ini` (or to your legacy `[CameraFix]` section) when you toggle them.
- **Detour & Guard**: displays detour install mode and current Story Lock state.
- **DevMode Camera Diagnostics** (No Forced Cam, `DevMode = true`). With the menu closed, press **O** once to save `KuroCameraState_*.txt` and capture the previous 10 seconds and next 10 seconds in `KuroCameraTrace_*.txt`. Pressing again during capture finishes it early. In the menu, **Dump Camera State** and **Record Camera Trace** work separately. The rolling buffer and read-only observers stay armed for manual capture with **Camera Auto-Grab** off (default). Enable it for this session in the menu or set `cameraAutoGrab = true` in the INI to save `KuroCameraAuto_*.txt` automatically on cinematic or slow-mo triggers. An existing `true` setting still opts in. With DevMode off, camera capture installs no observers, collects no samples and writes no dumps.
- Retired standalone controls: standalone **F7** toggle and redundant `Scope` INI setting are replaced by the Kuro menu and Story Lock.

### Saved Vehicles (DevMode Only, Separate Kuro Garage — WIP)
- **Visibility & WIP status**: hidden unless `DevMode = true` in `[General]` of `KuroMDRenu.ini` (paint jobs are not yet reliably saved/restored). Turning `DevMode` off on config reload cancels any active spawn or pending capture and returns from Saved Vehicles pages to Home.
- **Storage**: saved in `plugins\KuroSavedVehicles\vehicles.json` (with atomic writes and `vehicles.json.bak` backup), **100% separate** from VISE's `vise-menu-garage.json` and completely separate from game saves or vehicle registration. Never calls any registration, ownership, GUID, or save-file native.
- **What is saved**: 64-bit vehicle model hash, installed mod/shop items (up to 256), paint slots (WIP), license plate text/type, dirt/interior dirt, engine/body/tank health, and cosmetic light overrides (headlights, fullbeam, DRL/aux, interior, taxi). Handling/stance settings are **not** saved.
- **Save Current Vehicle**: sit in the vehicle you want to keep and press Enter. Kuro immediately captures the full vehicle snapshot first, then opens the **Name Vehicle** prompt pre-filled with a unique name (press Enter on **Confirm Save** right away, or pick a preset / build a custom name with **Add Character** / **Backspace** / **Clear Name** using only already-suppressed menu keys so nothing leaks into gameplay). Up to 64 saved entries; allowed anytime in `DevMode` (read-only on game state).
- **Vehicle Detail (`Spawn Vehicle` / `Overwrite With Current` / `Rename` / `Delete`)**:
  - **Spawn Vehicle** *(gated by Story Lock)*: spawns an ordinary temporary mission vehicle ahead of you via VISE's `VISE::_CREATE_VEHICLE` native (requires VISE 0.6+), waits for default modkit settle, restores mods in safe 8-per-tick batches, verifies exact installed items, applies plate/dirt/health/lights (honestly reporting partial restoration if any setter or mod fails), and starts the engine **without warping or teleporting you into the vehicle**. Never deletes your previous vehicle and fails closed before spawning if any pre-existing same-model car already sits within the spawn area.
  - **Overwrite With Current**, **Rename** (with case-insensitive collision rejection), & **Delete** (confirmation screen): update, rename, or remove the entry in Kuro's JSON only. If `vehicles.json` is unreadable or corrupted, Kuro preserves the file untouched and disables writes until repaired or removed.

### DevMode & Companion Plugins (VISE v0.6.0)
- **`DevMode = false`** (default in `[General]`; INI-only, the menu never shows or writes it): hides diagnostic and experimental actions (`Saved Vehicles`, `Record Unlock Polls`, `Dump Unlock Snapshot`, `Dump Vehicle Info`, `Pay 'n' Spray Observer`, `Grab Phone Trace`, `Phone Auto-Grab`, `Dump Camera State`, `Camera Auto-Grab`, `Record Camera Trace`), disables `cameraDumpKey` (`O`), `phoneTraceKey` (`F9`), and `paynSprayObsKey` (`F8`), hides `Cyberpunk (WIP)`, and guarantees all DevMode trace scanners (Camera Trace observers, Pay 'n' Spray Observer, PhoneTrace V3 including any `KuroMDRenu-PhoneTrace.ini`, Unlock Polls, and vehicle registration `.txt` reports) stay 100% dormant with zero hooks and zero background writer threads.
- **`Register Current Car`** registers a civilian street car as Jason's personal car for free. It removes ordinary street trackers and refuses locked trackers.
- **`Register High-End Car`** strips a supported locked tracker and then registers the car through the game's native Pay 'n' Spray script. Personal slot 0 must be empty. The game must confirm removal before registration proceeds.
- **`Do Not Disturb`** (`[General] phoneDnd`, default `false`, live in standard **Tools & Unlocks**, saved automatically): uses **zero binary hooks** and can be toggled ON or OFF live without restarting. It suppresses incoming calls upstream via the game's official incoming-call goal context (`0x61C1B6BF`) before the incoming-call HUD card, ringtone, or decline prompt starts, while leaving phone apps, camera, texts, and outgoing calls working. It automatically disengages when Story Lock is active (missions/cutscenes/unknown state) and across reloads/owning-thread teardown, and uses a per-PID reload handoff across VISE hot-reloads. (Regular incoming calls live-verified; forced-call edge cases remain unverified.)
- **Before either registration action**, keep a backup save, park Jason's current personal car in a garage and sit in the new car in free roam. Leave Story Lock on. Wait for confirmation and avoid switching actions on the same vehicle. If you see "Stale slot? Use clean save?", load a clean save from before the problem. Neither action deletes inventory entries. If a partial change is reported, reload the backup without saving. Restart after a VM fault.
- Both registration actions and **Do Not Disturb** appear in Tools & Unlocks with DevMode off. Only `DevMode = true` enables diagnostic registration files next to the INI (`KuroVehicleReg_GamePns_*.txt` for street cars and `KuroVehicleReg_NativeDev_*.txt` for high-end cars).
- **`Dump Vehicle Info`** *(DevMode)*: writes a read-only `KuroVehicleInfo_*.txt` capturing VISE host ABI / target image identity, active player index & character hash (`PLAYER::_GET_PLAYER_CHARACTER_HASH`), current/nearby/last/owned (`ENTITY::_GET_OWNED_ENTITY`) vehicle candidates, target vehicle natives (`_GET_CURRENT_VEHICLE_ITEM`, `_GET_ITEM_VARIANT`, `_GET_CURRENT_MOD_ITEM_IN_SLOT_ON_VEHICLE(tracker)`, `_GET_MOD_ITEMS_ON_VEHICLE`, `VEHICLE::IS_BIG_VEHICLE`, `AUDIO::_GET_ENTITY_RADIO_IS_ON`/`_STATION`, `AITRANSPORT::GET_TRANSPORT_CONFIG_FLAG(40/48/60)`, decorators `0x4B4CB035`/`0x2819DF1C`/`0xEFBEAB71`/`0x05C88851`/`0x34482059`/`0x45EEBD7D`/`0x8966D371`, `PLAYER::_HAS_PLAYER_STORED_CURRENT_VEHICLE`, `_GET_IS_VEHICLE_PARKED_AND_UNCLAIMED`), `PlayerPedComp511` (`+0x24/+0x28`), `CVehicle+0xE0` owned/stolen flags, `CEntity+0xE8` mission bits, `CVehicleInventoryComponent` (`+0x2E0` key, runtime mods `[+0x20]`, and CInventory storage mods `[[+0x10]+0x10]`), `KeysObj` entitlement flags (explicit bit 22 / bit 23), the global stored-vehicle registry (`0x0A4B9C2C`) cross-referenced by `stateId`, the labeled `SLOTID_VEHICLE_STORAGE` (`0x54952067` / `slotid_vehicle_0..19` / garage & exclusive containers / `slotid_trunk`) subtree with all 13 inline `CInventoryVehicleItemData` (`+0x48`) fields (`f8`..`b38`), and ItemDB declared slot counts/lists for each vehicle container.

- **`Pay 'n' Spray Observer`**: read-only DevMode-only recorder (zero game state mutation; independent of Story Lock). Park right outside a Pay 'n' Spray, press **`F8`** in-game (menu closed; configurable via `paynSprayObsKey` in `[General]`) or toggle the menu row to start, drive in and register the car, then press **`F8`** again right after to stop (or auto-stop after 180s). Runs in zero-lag surgical mode: VISE native tracer is OFF, hooks install once per DevMode session with zero live Start/Stop hook churn, and 5 ultra-cold atomic near-relay mutation hooks (`0x01113190`/`0x02EB6790`/`0x02EB65C0` recursive tree-add + `0x02EBA520`/`0x01794D60` inventory add/remove) feed a 65,536-event lock-free ring plus a one-shot 96-byte vehicle `optDef`/`[optDef]` sample and before/after Vehicle Info Snapshots -> `KuroPaynSprayTrace_*.txt`. **Warning: don't report issues with DevMode on unless told to do so.**
- **`Grab Phone Trace` & `Phone Auto-Grab`** *(DevMode only)* use PhoneTrace V3 (observe-only). Windowed capture is off by default (`phoneTraceEnabled = false`), and when `DevMode = false` PhoneTrace V3 is completely skipped (never reads `KuroMDRenu-PhoneTrace.ini`, never registers hooks, never spawns a writer thread). Set both `DevMode = true` and `phoneTraceEnabled = true` in `[General]` of `KuroMDRenu.ini`, then restart the game. V3 requires VISE ABI 1.6+ with host-managed hooks and uses only `H01`, `H06` and `H13` strictly for observation (independently of Story Lock).
  - Press **F9** with the menu closed (configurable via `phoneTraceKey`) or choose **Grab Phone Trace** in Tools & Unlocks. Kuro saves the previous 10 seconds and the next 15 seconds to `KuroPhoneTrace_*.txt` beside the INI. Call events can extend capture up to 45 seconds. Press again during capture to add a `PHN|MARK` timestamp.
  - **Phone Auto-Grab** (`phoneAutoGrab = true` by default) writes `KuroPhoneAuto_*.txt` when an incoming player call rings. V3 also periodically saves up to 200 recent events to `KuroPhoneTail.txt` so the last flush survives a crash. Passive full-session logging is a separate DevMode-only opt-in under `[phone_trace]` in `KuroMDRenu-PhoneTrace.ini`.
- **VISE v0.4.0 / v0.5.x / v0.6.0 hot-reload (`enable_plugin_watch = true`)**: Kuro strips `.vise-hot` from its module path so `KuroMDRenu.ini`, `assets\`, and dump files stay in `plugins\`. If a hot-reloaded replacement binary fails `vise_plugin_init`, VISE stops the old generation first—fix the build and reload again to recover. Keep `enable_plugin_watch` off if running unpatched `vise-ctx` (which does not yet strip `.vise-hot`).
- **`vise-ctx` / `vise-mnk` coexistence**: `vise-ctx` yields vehicle inputs to Kuro through the KVP1 priority channel (including while PlayerControl is latched ON in Toggle mode). If `vise-mnk` is active simultaneously, note that PlayerControl reads WASD/Mouse3 directly and Kuro's default `L` hotwire key overlaps `vise-mnk`'s keyboard camera-right key (remap `hotwireKey` in `KuroMDRenu.ini` if needed).

---

## 4. Story Lock: Exact Scope & Default

| Feature | Gated by Story Lock? | Notes |
|---|---|---|
| **Criminal Profile** | **YES** | Writes & lock enforcement pause during missions, cutscenes, or unknown story state when Story Lock is ON. |
| **No Forced Cam** | **YES** | Status shows `Blocked` and detours pass through during missions, cutscenes, or unknown story state when Story Lock is ON. |
| **Do Not Disturb** | **YES** | Auto-disengages incoming-call goal context `0x61C1B6BF` during missions, cutscenes, or unknown story state when Story Lock is ON. |
| **Focus** | **NO** | Runs during missions/cutscenes, **but always enforces** native `IS_SPECIAL_ABILITY_ENABLED` (never charges story-disabled Focus). |
| **PlayerControl** | **NO** | Completely independent of Story Lock. |

- Story Lock **always boots ON** at every launch and is **never persisted OFF** to `KuroMDRenu.ini`. Turning it OFF on the Home page applies to the current session only.
- Kuro never writes a `storyLock` key. The parser ignores a hand-written `storyLock = false`; the next time the menu saves a setting, that line is rewritten to `storyLock = true` so the file matches what really boots.

---

## 5. Configuration & Migration (`KuroMDRenu.ini`)

- **Backward compatible**: a v0.1.0 `KuroMDRenu.ini` containing only `hotkey=F7` continues to work unchanged; legacy `[CameraFix]` INI sections continue to load alongside `[NoForcedCam]`; PlayerControl defaults to `enabled = true`; No Forced Cam remains `enabled = false`.
- **Unified sections**:
  - `[General]` (plus optional root `hotkey=`): `hotkey`, `hotwireKey` (default `L`), `phoneDnd` (default `false`, saved automatically), `DevMode` (default `false`), `cameraDumpKey` (default `O`, DevMode only), `cameraAutoGrab` (default `false`, DevMode only), `paynSprayObsKey` (default `F8`, DevMode only), `phoneTraceEnabled` (default `false`, DevMode only), `phoneTraceKey` (default `F9`, DevMode only), `phoneAutoGrab` (default `true`, DevMode only).
  - `[PlayerControl]`: `enabled`, `activateMode` (`hold` default / `toggle`), Gen-5 key bindings, Gen-4 ragdoll/settle settings, on-foot force tuning, `vehicle*` tuning, `notifications`, `verboseLog`.
  - `[NoForcedCam]` *(legacy `[CameraFix]` alias still supported)*: `enabled`, `suppressVehicleCam`, `suppressCombatCam`, `exitActiveCinematics`, `diagnostics`, `exitRetryMs`, `maxExitAttempts`, `observeHeadshotRegister`.
  - `[Unlocks]`: `workshopIds`, `setVisible`, `markPersist`.
  - `[CriminalProfile]`: `jasonLock` and `luciaLock` (both default `false`). Scores and conditions stay out of the INI.
  - `[Focus]`: `unlimited` (default `false`) — Unlimited Focus, saved automatically.
- **Legacy `PlayerControl.ini` migration**: if you paste existing `[Keys]`, `[Ragdoll]`, `[OnFootForce]`, or `[Vehicle]` sections into `KuroMDRenu.ini`, the parser accepts them cleanly while ignoring retired `hud` / `reload` keys.
- **Automatic saving**: toggling a saved setting in the menu rewrites exactly that setting's line in `KuroMDRenu.ini`.
  - Nothing else in the file changes: comments, blank lines, key order, alias and legacy section names (`[CameraFix]`, `[Player_Control]`, `[Keys]`, ...), column alignment, inline comments, line endings, and a UTF-8 BOM are kept byte for byte. A setting that has no line yet is added to its section, and a missing section (such as `[Focus]` on an older INI) is appended.
  - `DevMode` is **INI-only**: the menu never shows a toggle for it and never writes its line. `hotkey`, `hotwireKey`, tuning values, and `[Unlocks] workshopIds` (including an intentionally empty list) are never touched.
  - The file is never truncated in place: the new text goes to `KuroMDRenu.ini.tmp`, is flushed, and then replaces `KuroMDRenu.ini` in one step, so a crash during a save cannot leave a half-written INI.
  - Kuro refuses to save when `KuroMDRenu.ini` has a typo or unknown key (the strict parser rejects it), when the file is read-only, or when another program holds it locked. The toggle still applies to the current session and the menu says `(not saved to KuroMDRenu.ini)`; fix the file (or make it writable) and toggle again.
  - With no `KuroMDRenu.ini` at all, the first toggle creates the complete file from the current settings.
  - Saving is not retried in a loop: after a failed save the menu waits a few seconds before trying the disk again.
- **Fail-closed strict reload**: if `KuroMDRenu.ini` has syntax errors, unknown sections/keys (typos), out-of-range numeric overflows, or invalid values on hot-reload, Kuro rejects the file, logs a warning, keeps your previous active settings, and **never** silently resets keys to defaults or enables features.

---

## 6. Safe Enable / Disable

- Turning **PlayerControl** OFF (or opening the menu) immediately feeds all-false input, unfreezes any frozen vehicle, restores saved entity proofs, and releases on-foot ragdoll sessions **without** calling `SET_PED_CAN_RAGDOLL(false)`.
- Turning **No Forced Cam** OFF flips atomic policy flags only; detours immediately pass every call straight through to the original game function.
- Unloading `KuroMDRenu.asi` restores original detour bytes first, drains in-flight hook callers, frees trampolines only when drained (or pins the module if unsafe), publishes PlayerControl reload handoff if needed, shuts down the overlay/input guard, and releases all process slots.

---

## 7. Troubleshooting & Known Runtime Limits

- **Menu does not open**: verify `KuroMDRenu.asi` is in `plugins\`, check the VISE log for duplicate-copy standby messages, and confirm `hotkey=` in `KuroMDRenu.ini`.
- **`Disabled (standalone)` on PlayerControl or No Forced Cam**: remove standalone `PlayerControl.asi` or `CameraFix.asi` from `plugins\` and restart the game.
- **`Unavailable` on No Forced Cam while core features work**: the split target check matched the 8 core anchors but failed one of the 6 No Forced Cam detour anchors, or the `<=8`-byte atomic near-relay detour could not be installed (No Forced Cam fails closed with the reason shown in Details even when cinematic natives resolve). Core features continue working safely.
- **`Story Lock: story state unknown`**: live natives have not attached yet, the executable anchors did not match Americas 1.0.2.1, or `ANIMSCENE::_IS_CUTSCENE_PLAYING` returned an error (fails closed immediately).
- **A toggle shows `(not saved to KuroMDRenu.ini)`**: `KuroMDRenu.ini` has a typo or unknown key, is read-only, or is held open by another program. The VISE log line `KuroMDRenu.ini was not saved` names the reason. Fix the file, then toggle again; hand-editing the file also works and hot-reloads within a second.
- **Known runtime-unverified items** (offline gates pass; live in-game verification still needed):
  - Live FrameGen / DWM flicker elimination and top-left multi-monitor/DPI rendering in-game.
  - Live one-shot 7B/8B atomic near-relay No Forced Cam detour transitions across story missions/cutscenes (free-roam vehicle slow-mo and combat headshot killcam blocking live-verified).
  - Live PlayerControl natural get-up feel, vehicle spin offset frame, and reload handoff recovery under VISE.
  - Live Criminal Profile record availability across saves and Focus saturation at all story levels.
