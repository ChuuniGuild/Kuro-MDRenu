# Kuro MDRenu User Guide (v0.2.4)

Kuro MDRenu is the unified **VISE v1.2.2 (C ABI 1.11, backward-compatible with v0.3.2–v1.2.2 ABI 1.1–1.11)** menu and mod base for **Americas / Sun VIulcan 1.0.2.1**. Version 0.2.4 combines Focus, PlayerControl (v2.1), No Forced Cam (formerly CameraFix v0.2), 1:1 Saved Vehicles, Vehicle Hotwire Bypass, Cleanroom Bank/Workshop Unlocks, Personal Vehicle Registration (Street & High-End with stored-state persistence verification), and Do Not Disturb into a single `KuroMDRenu.asi` with one menu, one script tick, one input guard, one unified `KuroMDRenu.ini`, and a double-buffered top-left overlay plus bottom-center toast pill (Criminal Profile and No Restricted Areas are temporarily commented out while redundant with VISE).

---

## 1. Installation

1. Close the game.
2. **Remove standalone copies** of `PlayerControl.asi` and `CameraFix.asi` from `plugins\` before installing Kuro MDRenu v0.2.4.
   - If either standalone DLL is still present, Kuro detects it via process slots and first-tick module checks and disables only that integrated submodule so hooks never collide.
3. Extract the `KuroMDRenu-v0.2.4.zip` contents into your VISE `plugins\` directory, keeping this layout:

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
5. Launch the game through VISE and press **F11** (configurable in `KuroMDRenu.ini`).

---

## 2. Menu Controls & Overlay Behavior

The menu opens at the **top-left** of the game window (`gameRc.left + 16, gameRc.top + 16`, clamped onscreen) with a classic Windows 98 e-girl chrome (`#E0CCD8` pink-tinted 3D bevels, 16-bit Bayer-dithered gradients, crisp non-antialiased typography, Grifchan-style rows, rotating 9-emote Kuro banner gallery, and a static late-90s pop-up web ad warning when `DevMode = true`). It renders to an offscreen double-buffered GDI backbuffer and never repaints unconditionally on the 100 ms timer — invalidating only when visible menu state changes (including the calm 6-second emote rotation while open) or the game window moves/resizes. This is designed to remove the observed GDI flicker, with live FrameGen/DWM confirmation still pending.

- **F11** (or configured `hotkey=`): open/close the menu
- **Up / Down**: move selection
- **Left / Right**: cycle profile choices or adjust temperament score
- **Enter**: open page, toggle setting, or apply action
- **Esc / Backspace**: return to Home page, or close menu from Home

While the menu is open:
- Menu navigation keys (arrows, Enter, Backspace, Escape, PageUp/PageDown, Home/End, numpad nav, `/`) and XInput D-Pad + Start + A/B/X are suppressed from the game.
- With VISE native support, Up Arrow navigates without opening the phone and Esc/Backspace navigate back without triggering the Pause Menu (`INPUT_FRONTEND_PAUSE` / `INPUT_FRONTEND_PAUSE_ALTERNATE`). Looking and steering remain available.
- Closing with **Esc** or **Backspace** arms a bounded post-close latch (`260–450 ms` on PAD Pause/Cancel and up to `400 ms` / key-up on host `GetAsyncKeyState`) so the closing press does not leak into the game's Pause Menu.
- **PlayerControl receives all-false input** whenever the menu is open, cleanly releasing any held vehicle freeze or on-foot ragdoll hold without snapping.

---

## 3. Features & Pages

### Home (`Kuro MDRenu`)
- **Focus** — opens Unlimited Focus, manual Refill Focus, and live meter readout.
- **PlayerControl** — opens on-foot ragdoll and vehicle physics controls (default **ON**, Hold on Mouse3 or optional Toggle).
- **No Forced Cam** — blocks forced vehicle slow-mo and combat headshot killcams (default **OFF**).
- **Saved Vehicles** — 1:1 Kuro vehicle garage (`plugins\KuroSavedVehicles\vehicles_saved.ini`, upstream Kerosene v0.14.1 ported to VISE) with full kit/preset/slot/part/paint/dirt/plate capture, **Spawn Vehicle** ahead of you via `VISE::_CREATE_VEHICLE`, and **Put On This Vehicle** for same-model swaps.
- **Tools & Unlocks** — opens Vehicle Hotwire Bypass (`L` hotkey), Unlock Bank Account (4 BuckMe checking tiers), Unlock Workshops, Register Current Car, Register High-End Car, **Do Not Disturb**, and (in `DevMode`) diagnostic dump/trace tools.
- *(Disabled while redundant with VISE: **Criminal Profile** and **No Restricted Areas** are commented out in code and hidden from the menu; existing INI sections remain accepted safely.)*
- **Cyberpunk (WIP)** *(DevMode only)* — read-only staging slot for in-progress QuickHack & Sandevistan work.
- **Story Lock** — session-only safety toggle (always boots **ON**; never written to the INI).
- **Reload Config** — reloads `KuroMDRenu.ini` cleanly on demand (auto-reload also checks the file once per second).
- **Saved automatically** — toggling **Unlimited Focus**, **Enable PlayerControl**, **Vehicle Control**, **Activate Mode**, **Release Mode**, **Enable No Forced Cam**, **Suppress Vehicle Cam**, **Suppress Combat Killcam**, **Exit Active Cinematics**, **Diagnostics**, or **Do Not Disturb** writes that one setting back to `KuroMDRenu.ini` at once, so it is still set after a game restart (see section 5).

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
- **DevMode Camera Diagnostics** (No Forced Cam, `DevMode = true` + `cameraTraceEnabled = true`). Both switches are INI-only and default `false` (when either is `false`, the rows are hidden, zero camera diagnostic hooks or per-tick samplers run, and `cameraDumpKey` is ignored). With both enabled, use **Dump Camera State** and **Record Camera Trace** in the menu, or bind `cameraDumpKey` in `KuroMDRenu.ini` (default `NONE` so `O` stays reserved for the main active trace) to dump `KuroCameraState_*.txt` and capture `-10s..+10s` in `KuroCameraTrace_*.txt` with the menu closed (pressing again finishes early). **Camera Auto-Grab** (`cameraAutoGrab`, default `false`) auto-saves `KuroCameraAuto_*.txt` on cinematic or slow-mo triggers. Turning `cameraTraceEnabled = false` or `DevMode = false` on live reload tears down all camera observer detours immediately.
- Retired standalone controls: standalone **F7** toggle and redundant `Scope` INI setting are replaced by the Kuro menu and Story Lock.

### No Restricted Areas (Default OFF)
- **Enable No Restricted Areas**: master toggle (default **OFF**; saved automatically under `[RestrictedAreas]`). Stays **100% dormant** (zero detours installed) while OFF; enabling installs the hooks, and toggling OFF cleanly uninstalls all 47 patches back to zero-hook dormancy (pinning the module fail-closed if a live thread fails to drain or restore).
- **Use Weapons**: draw, aim, and fire weapons inside interiors, safezones, and restricted areas.
- **Attack Anyone**: lift attack/damage restrictions near friendly NPCs and inside protected zones (automatically unmutes living guarded NPCs on OFF, Story Lock, or across VISE hot-reloads).
- **Spare Story Characters**: keeps Jason, Lucia, and protected story characters safe while **Attack Anyone** is active (default **ON**).
- **Steal Cars**: unlock car-theft blocks inside restricted zones.
- **Story Lock**: while ON and Story Lock blocks (missions, cutscenes, or unknown story state), detours stay in pass-through (`Blocked`) with zero hook churn.

### Saved Vehicles (Separate Kuro Garage — Kerosene v0.14.1 1:1 Port)
- **Storage**: saved in `plugins\KuroSavedVehicles\vehicles_saved.ini` (10 slots by default, expandable up to 200 via **Add More Slots**, with atomic temp-file writes and `vehicles_saved.ini.bak` backup), **100% separate** from VISE's `vise-menu-garage.json` and completely separate from game saves or vehicle registration. Never calls any registration, ownership, GUID, or save-file native.
- **What is saved**: 64-bit vehicle model hash, MurmurHash3 model key, mod kit hash, first-preset hash, every game mod slot (including explicitly empty `slot:0` removals), every fitted part (including paint jobs and loose non-slot parts), dirt level, and optional license plate text.
- **Save Current Vehicle**: sit in the vehicle you want to keep and press Enter. Kuro immediately captures the full 1:1 snapshot first, then opens the **Name Vehicle** prompt pre-filled with a unique name (press Enter on **Confirm Save** right away, or pick a preset / build a custom name with **Add Character** / **Backspace** / **Clear Name** using only already-suppressed menu keys so nothing leaks into gameplay). Allowed anytime (read-only on game state).
- **Vehicle Detail (`Spawn Vehicle` / `Put On This Vehicle` / `Overwrite With Current` / `Rename` / `Delete`)**:
  - **Spawn Vehicle** *(gated by Story Lock)*: spawns an ordinary temporary vehicle ahead of you via `VISE::_CREATE_VEHICLE` (requires VISE 0.6+), applies the matching kit/preset (preserving body parts on bodyless police presets), strips/fits slots in safe batches, verifies after settle and falls back to kit-free `CVehicleModComponent::addPart` for any paint or non-kit part the stock native refuses, restores loose parts, dirt, and optional plate text, and starts the engine **without warping or teleporting you into the vehicle**. Fails closed before spawning if any pre-existing same-model car already sits within the spawn area.
  - **Put On This Vehicle** *(gated by Story Lock)*: sit in a vehicle of the exact same model and apply the saved kit, slots, parts, paints, loose parts, dirt, and plate directly onto it without spawning a second car.
  - **Overwrite With Current**, **Rename** (with case-insensitive collision rejection), & **Delete** (confirmation screen): update, rename, or remove the entry in Kuro's `vehicles_saved.ini` only. If the file is unreadable or corrupted, Kuro preserves it untouched and disables writes until repaired or removed.

### DevMode, Individual Trace Enables & Companion Plugins (VISE v1.2.2)
- **`DevMode = false`** (default in `[General]`; INI-only, the menu never shows or writes it) is the master gate for diagnostic tools and `Cyberpunk (WIP)`. In addition, every diagnostic trace/dumper has its own individual INI-only enable toggle under `[General]` (all default `false`): `combatTraceEnabled`, `cameraTraceEnabled`, `paynSprayTraceEnabled`, `phoneTraceEnabled`, `unlockTraceEnabled`, and `vehicleDiagEnabled`.
  - When a trace's INI switch is `false` (or `DevMode = false`), its menu rows are completely hidden, its hotkey is ignored, and **zero hooks, zero writer threads, zero polling, and zero file I/O** run for it—letting you isolate performance impact and turn individual traces on or off by editing `KuroMDRenu.ini` without needing a new build.
  - **Manual capture key convention**: whichever trace is our main active trace (`Combat Trace Finder V2`) defaults to **`O`** (`combatTraceKey = O`), and all other non-active traces default to **`NONE`** (`cameraDumpKey = NONE`, `paynSprayObsKey = NONE`, `phoneTraceKey = NONE`) so they never collide with `O` or with wrapper `F`-key debugging shortcuts.
- **`Register Current Car`** registers a civilian street car as Jason's personal car for free. It removes ordinary street trackers and refuses locked trackers.
- **`Register High-End Car`** strips a supported locked tracker and then registers the car through the game's native Pay 'n' Spray script. Personal slot 0 must be empty. The game must confirm removal before registration proceeds.
- **`Do Not Disturb`** (`[General] phoneDnd`, default `false`, live in standard **Tools & Unlocks**, saved automatically): uses **zero binary hooks** and can be toggled ON or OFF live without restarting. It suppresses incoming calls upstream via the game's official incoming-call goal context (`0x61C1B6BF`) before the incoming-call HUD card, ringtone, or decline prompt starts, while leaving phone apps, camera, texts, and outgoing calls working. It automatically disengages when Story Lock is active (missions/cutscenes/unknown state) and across reloads/owning-thread teardown, and uses a per-PID reload handoff across VISE hot-reloads. (Regular incoming calls live-verified; forced-call edge cases remain unverified.)
- **Before either registration action**, keep a backup save, park Jason's current personal car in a garage and sit in the new car in free roam. Leave Story Lock on. Wait for confirmation and avoid switching actions on the same vehicle. If you see "Stale slot? Use clean save?", load a clean save from before the problem. Neither action deletes inventory entries. If a partial change is reported, reload the backup without saving. Restart after a VM fault.
- Both registration actions and **Do Not Disturb** appear in Tools & Unlocks with DevMode off. Only `DevMode = true` enables diagnostic registration files next to the INI (`KuroVehicleReg_GamePns_*.txt` for street cars and `KuroVehicleReg_NativeDev_*.txt` for high-end cars).
- **`Record Unlock Polls` & `Dump Unlock Snapshot`** *(DevMode + `unlockTraceEnabled = true`)*: INI-only opt-in for the 15s read-only `UNLOCK_IS_UNLOCKED` poll observer (`KuroUnlockPolls_*.txt`) and read-only `g_unlock_mgr` / inventory / diagnostics snapshot dumper (`KuroUnlockSnapshot_*.txt`). Hidden and zero hooks when `unlockTraceEnabled = false`; turning it off on reload tears down any active poll hook cleanly.
- **`Dump Vehicle Info`** *(DevMode + `vehicleDiagEnabled = true`)*: writes a read-only `KuroVehicleInfo_*.txt` capturing VISE host ABI / target image identity, active player index & character hash (`PLAYER::_GET_PLAYER_CHARACTER_HASH`), current/nearby/last/owned (`ENTITY::_GET_OWNED_ENTITY`) vehicle candidates, target vehicle natives (`_GET_CURRENT_VEHICLE_ITEM`, `_GET_ITEM_VARIANT`, `_GET_CURRENT_MOD_ITEM_IN_SLOT_ON_VEHICLE(tracker)`, `_GET_MOD_ITEMS_ON_VEHICLE`, `VEHICLE::IS_BIG_VEHICLE`, `AUDIO::_GET_ENTITY_RADIO_IS_ON`/`_STATION`, `AITRANSPORT::GET_TRANSPORT_CONFIG_FLAG(40/48/60)`, decorators `0x4B4CB035`/`0x2819DF1C`/`0xEFBEAB71`/`0x05C88851`/`0x34482059`/`0x45EEBD7D`/`0x8966D371`, `PLAYER::_HAS_PLAYER_STORED_CURRENT_VEHICLE`, `_GET_IS_VEHICLE_PARKED_AND_UNCLAIMED`), `PlayerPedComp511` (`+0x24/+0x28`), `CVehicle+0xE0` owned/stolen flags, `CEntity+0xE8` mission bits, `CVehicleInventoryComponent` (`+0x2E0` key, runtime mods `[+0x20]`, and CInventory storage mods `[[+0x10]+0x10]`), `KeysObj` entitlement flags (explicit bit 22 / bit 23), the global stored-vehicle registry (`0x0A4B9C2C`) cross-referenced by `stateId`, the labeled `SLOTID_VEHICLE_STORAGE` (`0x54952067` / `slotid_vehicle_0..19` / garage & exclusive containers / `slotid_trunk`) subtree with all 13 inline `CInventoryVehicleItemData` (`+0x48`) fields (`f8`..`b38`), and ItemDB declared slot counts/lists for each vehicle container.

- **`Pay 'n' Spray Observer`** *(DevMode + `paynSprayTraceEnabled = true`)*: read-only surgical recorder (zero game state mutation; independent of Story Lock; hidden and zero hooks when `paynSprayTraceEnabled = false`). Toggle the menu row (or bind `paynSprayObsKey` in `[General]`, default `NONE`) once parked at Pay 'n' Spray to arm 5 ultra-cold atomic near-relay mutation hooks (`0x01113190`/`0x02EB6790`/`0x02EB65C0` recursive tree-add + `0x02EBA520`/`0x01794D60` inventory add/remove) feeding a 65,536-event lock-free ring plus a one-shot 96-byte vehicle `optDef`/`[optDef]` sample and before/after Vehicle Info Snapshots -> `KuroPaynSprayTrace_*.txt` (VISE native tracer stays OFF; auto-stops after 180s). Turning `paynSprayTraceEnabled = false` or `DevMode = false` on reload tears down all 5 hooks cleanly. **Warning: don't report issues with DevMode on unless told to do so.**
- **`Grab Phone Trace` & `Phone Auto-Grab`** *(DevMode + `phoneTraceEnabled = true`)* use PhoneTrace V3 (observe-only). Hidden and 100% dormant when either `DevMode = false` or `phoneTraceEnabled = false` (never reads `KuroMDRenu-PhoneTrace.ini`, never registers hooks, never spawns a writer thread). Set both `DevMode = true` and `phoneTraceEnabled = true` in `[General]` of `KuroMDRenu.ini`, then restart the game. V3 requires VISE ABI 1.6+ with host-managed hooks and uses only `H01`, `H06` and `H13` strictly for observation (independently of Story Lock). Turning either `DevMode = false` or `phoneTraceEnabled = false` on live reload tears down all 3 hooks, stops the writer thread, and closes passive logging cleanly (restart required to re-arm).
  - Choose **Grab Phone Trace** in Tools & Unlocks (or bind `phoneTraceKey` in `[General]`, default `NONE`) during a call. Kuro saves the previous 10 seconds and the next 15 seconds to `KuroPhoneTrace_*.txt` beside the INI. Call events can extend capture up to 45 seconds. Triggering again during capture adds a `PHN|MARK` timestamp.
  - **Phone Auto-Grab** (`phoneAutoGrab = true` by default) writes `KuroPhoneAuto_*.txt` when an incoming player call rings. V3 also periodically saves up to 200 recent events to `KuroPhoneTail.txt` so the last flush survives a crash. Passive full-session logging is a separate opt-in under `[phone_trace]` in `KuroMDRenu-PhoneTrace.ini` (also requires `DevMode = true` and `phoneTraceEnabled = true`).
- **`Grab Combat Trace V2` & `Combat Auto-Grab`** *(DevMode + `combatTraceEnabled = true`)* arm the read-only Combat Trace Finder V2 (10 host-managed VISE ABI 1.6+ forced-melee hooks: `C01..C04` melee decide/start/bitset/strike-selection + `C05..C10` upstream combat gate, firearm-melee divert, weapon-melee attempt, event-1 melee decide, VT2 task ctor, and strike queue, plus 4 Hz read-only script snapshots tagging `gun`/`melee`/`unarmed` via `IS_WEAPON_A_GUN`, `IS_WEAPON_MELEE_WEAPON`, and `GET_WEAPONTYPE_GROUP`, target entity type `ped`/`veh`/`obj`, and Kerosene player restriction telemetry). Completely hidden and dormant when `DevMode = false` or `combatTraceEnabled = false`; set both to `true` under `[General]` and restart. With **Combat Auto-Grab** ON (`combatAutoGrab = true` by default), local-player forced-melee triggers automatically capture compact `-5s..+5s` traces into `KuroCombatAuto_*_<gun|melee|unarmed>_<ped|veh|obj|unk>.txt`. Press **`O`** (`combatTraceKey`, default `O`, menu closed) anytime for a manual `-10s..+15s` grab into `KuroCombatTrace_*.txt` (press again while capturing to flush early); `KuroCombatTail.txt` keeps the last 200 lines on disk. Turning either `DevMode = false` or `combatTraceEnabled = false` on live config reload tears down all hooks and stops the writer thread cleanly (restart required to re-arm).
- **VISE hot-reload (`enable_plugin_watch = true`)**: Kuro strips `.vise-hot` from its module path so `KuroMDRenu.ini`, `assets\`, and dump files stay in `plugins\`. If a hot-reloaded replacement binary fails `vise_plugin_init`, VISE stops the old generation first—fix the build and reload again to recover. Keep `enable_plugin_watch` off if running unpatched `vise-ctx` (which does not yet strip `.vise-hot`).
- **`vise-ctx` / `vise-mnk` coexistence**: `vise-ctx` yields vehicle inputs to Kuro through the KVP1 priority channel (including while PlayerControl is latched ON in Toggle mode). If `vise-mnk` is active simultaneously, note that PlayerControl reads WASD/Mouse3 directly and Kuro's default `L` hotwire key overlaps `vise-mnk`'s keyboard camera-right key (remap `hotwireKey` in `KuroMDRenu.ini` if needed).

---

## 4. Story Lock: Exact Scope & Default

| Feature | Gated by Story Lock? | Notes |
|---|---|---|
| **Criminal Profile** | **YES** | Writes & lock enforcement pause during missions, cutscenes, or unknown story state when Story Lock is ON. |
| **No Forced Cam** | **YES** | Status shows `Blocked` and detours pass through during missions, cutscenes, or unknown story state when Story Lock is ON. |
| **No Restricted Areas** | **YES** | Status shows `Blocked` and all restricted-area detours pass through during missions, cutscenes, or unknown story state when Story Lock is ON. |
| **Saved Vehicles** | **YES** *(spawn/apply)* | Spawn Vehicle and Put On This Vehicle are gated by Story Lock; Save/Overwrite/Rename/Delete stay available. |
| **Do Not Disturb** | **YES** | Auto-disengages incoming-call goal context `0x61C1B6BF` during missions, cutscenes, or unknown story state when Story Lock is ON. |
| **Focus** | **NO** | Runs during missions/cutscenes, **but always enforces** native `IS_SPECIAL_ABILITY_ENABLED` (never charges story-disabled Focus). |
| **PlayerControl** | **NO** | Completely independent of Story Lock. |

- Story Lock **always boots ON** at every launch and is **never persisted OFF** to `KuroMDRenu.ini`. Turning it OFF on the Home page applies to the current session only.
- Kuro never writes a `storyLock` key. The parser ignores a hand-written `storyLock = false`; the next time the menu saves a setting, that line is rewritten to `storyLock = true` so the file matches what really boots.

---

## 5. Configuration & Migration (`KuroMDRenu.ini`)

- **Backward compatible**: a v0.1.0 `KuroMDRenu.ini` containing only `hotkey=F7` continues to work unchanged; legacy `[CameraFix]` INI sections continue to load alongside `[NoForcedCam]`; PlayerControl defaults to `enabled = true`; No Forced Cam remains `enabled = false`.
- **Unified sections**:
  - `[General]` (plus optional root `hotkey=`): `hotkey`, `hotwireKey` (default `L`), `phoneDnd` (default `false`, saved automatically), `DevMode` (default `false`, INI-only), `combatTraceEnabled` (default `false`, INI-only), `combatTraceKey` (default `O`, main active trace), `combatAutoGrab` (default `true`), `cameraTraceEnabled` (default `false`, INI-only), `cameraDumpKey` (default `NONE`), `cameraAutoGrab` (default `false`), `paynSprayTraceEnabled` (default `false`, INI-only), `paynSprayObsKey` (default `NONE`), `phoneTraceEnabled` (default `false`, INI-only), `phoneTraceKey` (default `NONE`), `phoneAutoGrab` (default `true`), `unlockTraceEnabled` (default `false`, INI-only), `vehicleDiagEnabled` (default `false`, INI-only).
  - `[PlayerControl]`: `enabled`, `activateMode` (`hold` default / `toggle`), Gen-5 key bindings, Gen-4 ragdoll/settle settings, on-foot force tuning, `vehicle*` tuning, `notifications`, `verboseLog`.
  - `[NoForcedCam]` *(legacy `[CameraFix]` alias still supported)*: `enabled`, `suppressVehicleCam`, `suppressCombatCam`, `exitActiveCinematics`, `diagnostics`, `exitRetryMs`, `maxExitAttempts`, `observeHeadshotRegister`.
  - `[RestrictedAreas]`: `enabled` (default `false`), `useWeapons` (default `true`), `attackAnyone` (default `true`), `spareStoryCharacters` (default `true`), `stealCars` (default `true`); all saved automatically on toggle.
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
