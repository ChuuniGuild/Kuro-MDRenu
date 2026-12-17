# Kuro MDRenu User Guide (v0.2.1)

Kuro MDRenu is the unified **VISE v0.6.0 (C ABI 1.7, backward-compatible with v0.5.2 ABI 1.6, v0.5.0 ABI 1.5, and v0.3.2 / v0.4.0 ABI 1.1)** menu and mod base for **Americas / Sun VIulcan 1.0.2.1**. Version 0.2.1 combines Criminal Profile, Focus, PlayerControl (v2.1), No Forced Cam (formerly CameraFix v0.2), Vehicle Hotwire Bypass, and Cleanroom Bank/Workshop Unlocks into a single `KuroMDRenu.asi` with one menu, one script tick, one input guard, one unified `KuroMDRenu.ini`, and a double-buffered top-left overlay plus bottom-center toast pill.

---

## 1. Installation

1. Close the game.
2. **Remove standalone copies** of `PlayerControl.asi` and `CameraFix.asi` from `plugins\` before installing Kuro MDRenu v0.2.1.
   - If either standalone DLL is still present, Kuro detects it via process slots and first-tick module checks and disables only that integrated submodule so hooks never collide.
3. Extract the `KuroMDRenu-v0.2.1.zip` contents into your VISE `plugins\` directory, keeping this layout:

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
- Closing with **Esc** arms a bounded release latch (up to 400 ms or key-up) so Escape does not leak into the game's pause menu.
- **PlayerControl receives all-false input** whenever the menu is open, cleanly releasing any held vehicle freeze or on-foot ragdoll hold without snapping.

---

## 3. Features & Pages

### Home (`Kuro MDRenu`)
- **Criminal Profile** — opens Jason and Lucia temperament controls.
- **Focus** — opens Unlimited Focus, manual Refill Focus, and live meter readout.
- **PlayerControl** — opens on-foot ragdoll and vehicle physics controls (default **ON**, Hold on Mouse3 or optional Toggle).
- **No Forced Cam** — blocks forced vehicle slow-mo and combat headshot killcams (default **OFF**).
- **Tools & Unlocks** — opens Vehicle Hotwire Bypass (`L` hotkey), Unlock Bank Account (4 BuckMe checking tiers), Unlock Workshops, and (in `DevMode`) diagnostic dump tools.
- **Cyberpunk (WIP)** *(DevMode only)* — read-only staging slot for in-progress QuickHack & Sandevistan work.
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
- **Activate Mode**: `Hold` (default, hold Mouse3 / `[PlayerControl] activate`) or `Toggle` (press once to latch ON, press again to release; automatically unlatches on menu open, explicit **N** cut, entering/exiting a vehicle, death, or disabling PlayerControl).
- **Known type-0 oddity**: in the merged build, `vehicleForceType = 0` may leave vehicles unresponsive while `vehicleForceType = 1` works. The standalone accepts both. The merged default is therefore type `1` with base/vertical forces `1.25 / 2.0`; no force-handler code was changed.
- **Release Mode**: `Natural` (default — stops forces on release, preserves limp momentum, never auto-calls `SET_PED_CAN_RAGDOLL(false)`; press **N** for explicit cut) or `Blend after settle` (timed fallback cut after settling).
- **Reload Config**: reloads `[PlayerControl]` tuning from `KuroMDRenu.ini`.
- **Controls (Gen-5)**: hold **Mouse3** (`activate`), **WASD** move, **X / Z** up/down, **Shift** (3x), **Ctrl** (10x), **Shift+Ctrl** (30x), **RMB** freeze, **Space** vehicle spin mode, **Q** hop, **N** explicit ragdoll cut.
- **Story Lock**: PlayerControl is **completely independent** of Story Lock.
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
- **Detour & Guard**: displays detour install mode and current Story Lock state.
- **DevMode Camera Diagnostics** *(only visible when `DevMode = true`)*: **Camera Auto-Grab** (`cameraAutoGrab = true` by default in DevMode) keeps a lightweight `-10s .. +10s` rolling pre-roll buffer plus read-only pass-through observers on `PlayBehaviourById` (`0x04166C40`) and `PushBehaviourStack` (`0x05761F60`), automatically saving `KuroCameraAuto_*.txt` whenever a vehicle/combat cinematic or slot-0 slow-mo triggers (skipping active story cutscenes). **Dump Camera State** (`O` hotkey in-game with menu closed) writes `KuroCameraState_*.txt` and triggers a manual `-10s .. +10s` `KuroCameraTrace_*.txt` capture using the same pre-roll buffer. When `DevMode = false`, zero extra observer hooks or rolling buffers run.
- Retired standalone controls: standalone **F7** toggle and redundant `Scope` INI setting are replaced by the Kuro menu and Story Lock.

### DevMode & Companion Plugins (VISE v0.6.0)
- **`DevMode = false`** (default in `[General]`): hides diagnostic and experimental actions (`Record Unlock Polls`, `Dump Unlock Snapshot`, `Dump Vehicle Info`, `Register Car - Forced (Exp)`, `Pay 'n' Spray Observer`, `Dump Camera State`, `Camera Auto-Grab`, `Record Camera Trace`), disables `cameraDumpKey` (`O`) and `paynSprayObsKey` (`F8`), and hides `Cyberpunk (WIP)`.
- **`Register Current Car`** *(standard Tools & Unlocks action, gated by Story Lock)*: claims your current civilian road car as Jason's personal vehicle using the game's own `gamemodes.story000` `Method_155` (`func_3B079C`) Pay 'n' Spray storage routine—free and without a shop trip (**park Jason's current personal car in a garage first**). Runs eligibility, four-state entity-bind (`UNBOUND` / `UNBOUND (sentinel)` / `BOUND` / `MALFORMED`), high-end locked-tracker (`0xBCD8A25F`/`0x6CFDDD3E`), park-first, and `MISC::_IS_SAVE_IN_PROGRESS` preflight, strips removable street trackers asynchronously (`StrippingTracker`), cross-matches the executing script thread via `SCRIPT::GET_ID_OF_THIS_THREAD` (`owner+0x348`) and `SCRIPT::GET_HASH_OF_THIS_SCRIPT_NAME` (`owner+0x2B8`) across raw TLS slots `0..127` with verified frame/argument-stack headroom, `func_3B079C` bytecode, and unique live vehicle manager (`type 1233`), invokes `Method_155`, polls observed inventory + full 128-bit non-zero entity-bind readback for completion, and latches OFF for the session on any VM fault. Diagnostic `KuroVehicleReg_GamePns_*.txt` reports are written automatically when `DevMode = true` or on any refusal/failure.
- **`Dump Vehicle Info`** *(DevMode)*: writes a read-only `KuroVehicleInfo_*.txt` capturing VISE host ABI / target image identity, active player index & character hash (`PLAYER::_GET_PLAYER_CHARACTER_HASH`), current/nearby/last/owned (`ENTITY::_GET_OWNED_ENTITY`) vehicle candidates, target vehicle natives (`_GET_CURRENT_VEHICLE_ITEM`, `_GET_ITEM_VARIANT`, `_GET_CURRENT_MOD_ITEM_IN_SLOT_ON_VEHICLE(tracker)`, `_GET_MOD_ITEMS_ON_VEHICLE`, `VEHICLE::IS_BIG_VEHICLE`, `AUDIO::_GET_ENTITY_RADIO_IS_ON`/`_STATION`, `AITRANSPORT::GET_TRANSPORT_CONFIG_FLAG(40/48/60)`, decorators `0x4B4CB035`/`0x2819DF1C`/`0xEFBEAB71`/`0x05C88851`/`0x34482059`/`0x45EEBD7D`/`0x8966D371`, `PLAYER::_HAS_PLAYER_STORED_CURRENT_VEHICLE`, `_GET_IS_VEHICLE_PARKED_AND_UNCLAIMED`), `PlayerPedComp511` (`+0x24/+0x28`), `CVehicle+0xE0` owned/stolen flags, `CEntity+0xE8` mission bits, `CVehicleInventoryComponent` (`+0x2E0` key, runtime mods `[+0x20]`, and CInventory storage mods `[[+0x10]+0x10]`), `KeysObj` entitlement flags (explicit bit 22 / bit 23), the global stored-vehicle registry (`0x0A4B9C2C`) cross-referenced by `stateId`, the labeled `SLOTID_VEHICLE_STORAGE` (`0x54952067` / `slotid_vehicle_0..19` / garage & exclusive containers / `slotid_trunk`) subtree with all 13 inline `CInventoryVehicleItemData` (`+0x48`) fields (`f8`..`b38`), and ItemDB declared slot counts/lists for each vehicle container.
- **`Register Car - Forced (Exp)`** *(DevMode)*: experimental DevMode-only, Story-Lock-gated direct C++ engine/native registration path (**test on a backup save only; park Jason's current personal car in a garage first**). Pre-validates eligibility and free personal slot (park-first, never auto-evicts), strips removable street trackers, reuses/creates `StoredVehicleState`, writes inline `CInventoryVehicleItemData` (`+0x48`), binds via `INVENTORY::_SET_ITEM_FOR_ENTITY` (`0x9B10D2F10DC7C11E`, allocating component `0x21` on demand) + readback + `ENTITY::_SET_ENTITY_OWNER`, commits trunk + mods, and always writes `KuroVehicleReg_NativeV51_*.txt`. Mutually exclusive with `Register Current Car` in the same session.
- **`Pay 'n' Spray Observer`**: read-only DevMode-only recorder (zero game state mutation; independent of Story Lock). Park right outside a Pay 'n' Spray, press **`F8`** in-game (menu closed; configurable via `paynSprayObsKey` in `[General]`) or toggle the menu row to start, drive in and register the car, then press **`F8`** again right after to stop (or auto-stop after 180s). Runs in zero-lag surgical mode: VISE native tracer is OFF, hooks install once per DevMode session with zero live Start/Stop hook churn, and 5 ultra-cold atomic near-relay mutation hooks (`0x01113190`/`0x02EB6790`/`0x02EB65C0` recursive tree-add + `0x02EBA520`/`0x01794D60` inventory add/remove) feed a 65,536-event lock-free ring plus a one-shot 96-byte vehicle `optDef`/`[optDef]` sample and before/after Vehicle Info Snapshots -> `KuroPaynSprayTrace_*.txt`. **Warning: don't report issues with DevMode on unless told to do so.**
- **VISE v0.4.0 / v0.5.x / v0.6.0 hot-reload (`enable_plugin_watch = true`)**: Kuro strips `.vise-hot` from its module path so `KuroMDRenu.ini`, `assets\`, and dump files stay in `plugins\`. If a hot-reloaded replacement binary fails `vise_plugin_init`, VISE stops the old generation first—fix the build and reload again to recover. Keep `enable_plugin_watch` off if running unpatched `vise-ctx` (which does not yet strip `.vise-hot`).
- **`vise-ctx` / `vise-mnk` coexistence**: `vise-ctx` yields vehicle inputs to Kuro through the KVP1 priority channel (including while PlayerControl is latched ON in Toggle mode). If `vise-mnk` is active simultaneously, note that PlayerControl reads WASD/Mouse3 directly and Kuro's default `L` hotwire key overlaps `vise-mnk`'s keyboard camera-right key (remap `hotwireKey` in `KuroMDRenu.ini` if needed).

---

## 4. Story Lock: Exact Scope & Default

| Feature | Gated by Story Lock? | Notes |
|---|---|---|
| **Criminal Profile** | **YES** | Writes & lock enforcement pause during missions, cutscenes, or unknown story state when Story Lock is ON. |
| **No Forced Cam** | **YES** | Status shows `Blocked` and detours pass through during missions, cutscenes, or unknown story state when Story Lock is ON. |
| **Focus** | **NO** | Runs during missions/cutscenes, **but always enforces** native `IS_SPECIAL_ABILITY_ENABLED` (never charges story-disabled Focus). |
| **PlayerControl** | **NO** | Completely independent of Story Lock. |

- Story Lock **always boots ON** at every launch and is **never persisted OFF** to `KuroMDRenu.ini`. Turning it OFF on the Home page applies to the current session only.

---

## 5. Configuration & Migration (`KuroMDRenu.ini`)

- **Backward compatible**: a v0.1.0 `KuroMDRenu.ini` containing only `hotkey=F7` continues to work unchanged; legacy `[CameraFix]` INI sections continue to load alongside `[NoForcedCam]`; PlayerControl defaults to `enabled = true`; No Forced Cam remains `enabled = false`.
- **Unified sections**:
  - `[General]` (plus optional root `hotkey=`): `hotkey`, `hotwireKey` (default `L`), `DevMode` (default `false`), `cameraDumpKey` (default `O`, DevMode only), `cameraAutoGrab` (default `true`, DevMode only), `paynSprayObsKey` (default `F8`, DevMode only).
  - `[PlayerControl]`: `enabled`, `activateMode` (`hold` default / `toggle`), Gen-5 key bindings, Gen-4 ragdoll/settle settings, on-foot force tuning, `vehicle*` tuning, `notifications`, `verboseLog`.
  - `[NoForcedCam]` *(legacy `[CameraFix]` alias still supported)*: `enabled`, `suppressVehicleCam`, `suppressCombatCam`, `exitActiveCinematics`, `diagnostics`, `exitRetryMs`, `maxExitAttempts`, `observeHeadshotRegister`.
  - `[Unlocks]`: `workshopIds`, `setVisible`, `markPersist`.
- **Legacy `PlayerControl.ini` migration**: if you paste existing `[Keys]`, `[Ragdoll]`, `[OnFootForce]`, or `[Vehicle]` sections into `KuroMDRenu.ini`, the parser accepts them cleanly while ignoring retired `hud` / `reload` keys.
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
- **Known runtime-unverified items** (offline gates pass; live in-game verification still needed):
  - Live FrameGen / DWM flicker elimination and top-left multi-monitor/DPI rendering in-game.
  - Live one-shot 7B/8B atomic near-relay No Forced Cam detour transitions across story missions/cutscenes (free-roam vehicle slow-mo and combat headshot killcam blocking live-verified).
  - Live PlayerControl natural get-up feel, vehicle spin offset frame, and reload handoff recovery under VISE.
  - Live Criminal Profile record availability across saves and Focus saturation at all story levels.
