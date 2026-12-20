# Changelog

## Unreleased

- Promoted **Register High-End Car** (hybrid locked-tracker removal + native Pay 'n' Spray `Method_155` registration) into standard **Tools & Unlocks** alongside **Register Current Car**, keeping `.txt` registration report file writes strictly gated behind `DevMode = true`.
- Shared stale personal slot 0 detection across both **Register Current Car** and **Register High-End Car**, distinguishing an orphaned slot 0 entry (`byte44 = 0`, missing stored state) from an active parkable personal vehicle without modifying or deleting inventory.

## v0.2.2

- Disabled `KuroVehicleReg_GamePns_*.txt` diagnostic report file dumps unless `DevMode = true`, preventing regular users' `plugins\` folder from filling with `.txt` files on registration refusals or failures (while keeping normal `vise.log` diagnostics intact).

## v0.2.1

- Retired the archived DevMode **Register Car - Forced (Exp)** menu action and runtime controller wiring (keeping live **Register Current Car**, DevMode **Register Car - Native (Dev)**, and shared vehicle-registration helper modules intact).
- Added **Saved Vehicles** separate garage subsystem (`DevMode = true`, WIP — paint jobs not yet reliably saved; `plugins\KuroSavedVehicles\vehicles.json`, completely separate from VISE's `vise-menu-garage.json` and game saves; `127` unique stock natives + `VISE::_SHOW_HINT` + `VISE::_CREATE_VEHICLE`, `61` unique anchors):
  - Captures 64-bit model hash, installed mod items (`_GET_MOD_ITEMS_ON_VEHICLE`), paint slots (WIP), plate type/text (isolated MIT-attributed 5-anchor `plate_compat` module), dirt/interior dirt, normalized healths, and 5 cosmetic light groups BEFORE opening the in-menu **Name Vehicle** prompt (preset/character picker using suppressed menu keys only), with full Save / Overwrite / Rename (case-insensitive collision check) / Delete UX and strict-validated atomic JSON storage (64 entries / 256 mods / 64 lights / 2 MiB caps; corrupt files preserved untouched).
  - Spawns temporary mission vehicles asynchronously ahead of you via `VISE::_CREATE_VEHICLE` (zero Kuro spawn hooks or TLS scanners; gated by Story Lock; leaves the player in place without forced driver-seat warping) with pre-spawn multi-same-model ambiguity rejection (at startSpawn and pre-create), 4-tick modkit settle, <=8/tick batched mod remove/add, exact-set verification, checked plate/dirt/health/lights apply, engine start, and guaranteed single model release.
- Added VISE-style game action suppression while the menu is open to prevent Up Arrow opening the phone and other navigation inputs triggering gameplay.
- Added automatic settings persistence: toggling **Lock Profile** independently for Jason and Lucia (only the ON/OFF switches are saved), **Unlimited Focus** (new `[Focus] unlimited` key, default `false`), **Enable PlayerControl**, **Vehicle Control**, **Activate Mode**, **Release Mode**, **Enable No Forced Cam**, **Suppress Vehicle Cam**, **Suppress Combat Killcam**, **Exit Active Cinematics**, or **Diagnostics** in the menu now writes that one setting back to `KuroMDRenu.ini`, so it survives a game restart.
  - The save is surgical: only the toggled setting's line changes, and comments, blank lines, key order, alias and legacy section names, inline comments, line endings, `DevMode`, hotkeys, tuning, and `workshopIds` are preserved byte for byte. A missing line is added to its section and a missing section is appended.
  - The file is never truncated in place (`KuroMDRenu.ini.tmp` + flush + atomic replace), and Kuro refuses to save into an INI its strict parser rejects or that is read-only or locked; the toggle then applies to the session only and the menu says so.
  - Kuro's own saves are announced to the 1 Hz INI watcher (which now also compares file size), so they never trigger a hot-reload, and an INI edit the watcher has not applied yet is applied before a save. With no INI at all, the first toggle creates the complete file.
  - `DevMode` stays INI-only and Story Lock is still never persisted OFF (a hand-written `storyLock = false` is rewritten to `true` on the next save).
  - `build.ps1` now strict-parses the shipped `KuroMDRenu.ini` (`kuro_tests --check-ini`).
- Overhauled the menu UI to a Win98 e-girl aesthetic with crisp non-AA fonts, 4x4 Bayer-dithered 16-bit gradients, pink chrome, a 9-emote rotating Kuro banner gallery, and a DevMode-only late-90s tester ad banner.
- Synced Criminal Profile and Score (-100..+10) pickers on initial read and apply, added explicit tier-band readouts and live-vs-staged clarity, and fixed Irredeemable condition-3 readback verification and lock restoration.
- Upgraded CameraFix to **No Forced Cam v0.2** (renamed UI/docs with legacy `[CameraFix]` INI compatibility) using SM3 `ContextUpdate` gating for forced vehicle slow-mo and combat headshot killcams, plus on-foot exit guards.
- Added **Tools & Unlocks** page: direct `L` vehicle Hotwire Bypass with a compact bottom-center overlay notification pill, and cleanroom Bank Account Unlock covering all four official BuckMe checking tiers (Standard..Black).
- Updated SDK headers to **VISE v0.6.0 (C ABI 1.7)** with automatic ABI 1.1–1.7 host negotiation (`read_log` `"log_read"` and `register_hook`/`unregister_hook` `"hooks"` capability support) while remaining backward-compatible with VISE v0.5.2, v0.5.0, v0.4.0, and v0.3.2.
- Promoted **Register Current Car** (Game PnS `Method_155` script-VM path) out of DevMode into standard **Tools & Unlocks** (gated by Story Lock; 105 unique natives, 56 unique anchors):
  - Fixed shifted-TLS discovery (`0..127` scan + `SCRIPT::GET_ID_OF_THIS_THREAD` / `SCRIPT::GET_HASH_OF_THIS_SCRIPT_NAME` executing-thread identity match), fail-closed `AllocationBase` heap walking, four-state entity-item binding classifier (`{0xFFFFFFFF, 0, 0}` unbound sentinel support), and full 128-bit non-zero GUID completion readback.
  - Added asynchronous `StrippingTracker` polling so removable street trackers clear cleanly on a single button press before `Method_155` runs, split high-end locked-tracker (`0xBCD8A25F`/`0x6CFDDD3E`) refusal labels from story-exclusive vehicles, and fixed the blank-first-toast backbuffer generation bug (`gen 0` -> `gen 1`).
  - Replaced direct inventory writes in DevMode **Register Car - Forced (Exp)** with a single story manager commit, guarded slot selection and independent readback.
  - Added DevMode **Register Car - Native (Dev)** as an isolated experimental copy of the native `Method_155` path (`src/vehicle_reg_pns_dev.h/.cpp`, writing `KuroVehicleReg_NativeDev_*.txt`, with 3-way mutual exclusion and shared session VM fault latching) so future modifications happen in DevMode without touching the promoted live **Register Current Car** path.
- Upgraded DevMode **Dump Vehicle Info v5** and **Register Car - Forced (Exp)** (formerly Native v5.1):
  - **Earlier Native v5.1 (superseded):** switched entity-to-inventory binding to `INVENTORY::_SET_ITEM_FOR_ENTITY` (`0x9B10D2F10DC7C11E`, RVA `0x03E90980`) with `0x1410FF7B0` half-swapped GUID marshalling so fresh street cars allocate slot-`0x59` component `0x21` on demand, followed by `_GET_INFO_FOR_ITEM_ON_ENTITY` readback and `ENTITY::_SET_ENTITY_OWNER`; preflight refusals always write `KuroVehicleReg_NativeV51_*.txt`.
  - **Game PnS (Exp) alternate:** strips removable street trackers, checks `MISC::_IS_SAVE_IN_PROGRESS` + destination garage preflight, byte-verifies `0x03DE1F10`/`0x03DE1F2E`, `gamemodes.story000` (`0x0E8E47D1`) `func_3B079C` bytecode, and unique live manager type `1233` (`0x2C8CD7BD1508EAF5`), invokes the game's own `Method_155` (`func_3B079C`) free via script VM with SEH + `[ctx+0x10]` save/restore + session fault latch, polls for observed inventory commit + entity bind, and writes `KuroVehicleReg_GamePns_*.txt`. Both buttons share mutual exclusion and session vehicle separation.
  - Twin-safe `StoredVehicleState` reuse (`CEntity+0xF8 == StoredVehicleState+0x14 && itemKey == +0x18`) with fail-closed `VEHICLE::_SET_DETAILED_STORED_VEHICLE_STATE`, `VEHICLE::_DOES_VEHICLE_HAVE_ANY_TAG` `vehMeta` bit `0x40` parity, park-first no-eviction rule, Jason-only initial live guard, mid-flight character-change guard, and full property-garage enumeration in Dump v5.
- Upgraded DevMode **Dump Vehicle Info** for VISE v0.5.2 (94 unique natives total across Kuro): prints active player index & character hash (`PLAYER::GET_PLAYER_INDEX`, `PLAYER::_GET_PLAYER_CHARACTER_HASH`), `VEHICLE::IS_BIG_VEHICLE`, `AUDIO::_GET_ENTITY_RADIO_IS_ON`/`_GET_ENTITY_RADIO_STATION`, `VEHICLE::_GET_MOD_ITEMS_ON_VEHICLE`, `_GET_CURRENT_VEHICLE_ITEM`, `_GET_ITEM_VARIANT`, `_GET_CURRENT_MOD_ITEM_IN_SLOT_ON_VEHICLE(tracker)`, `ENTITY::_GET_OWNED_ENTITY`, `AITRANSPORT::GET_TRANSPORT_CONFIG_FLAG(40/48/60)`, decorators `0x4B4CB035`/`0x2819DF1C`/`0xEFBEAB71`/`0x05C88851`/`0x34482059`/`0x45EEBD7D`/`0x8966D371`, `PLAYER::_HAS_PLAYER_STORED_CURRENT_VEHICLE`, `_GET_IS_VEHICLE_PARKED_AND_UNCLAIMED`, `PlayerPedComp511` (`+0x24/+0x28` read-only SEH), `CVehicleInventoryComponent` (`+0x2E0` key, runtime mods `[+0x20]` AND storage mods `[[+0x10]+0x10]`, cap 256), `KeysObj` bit 22/23 entitlement flags, all 13 `CInventoryVehicleItemData` (`+0x48`) fields (`f8`..`b38`) with stored-state `stateId_f20` cross-referencing, labeled `slotid_vehicle_0..19` + garage/exclusive containers, ItemDB declared container slot counts/lists (`ITEMDATABASE_FILLOUT_ITEM_INFO` / `_GET_HAS_SLOT_COUNT` / `_GET_HAS_SLOT_INFO`), and ABI 1.2 `target_image()` identity.
- Added DevMode read-only **Pay 'n' Spray Observer** (zero state mutation, zero-lag surgical mode: 5 ultra-cold atomic near-relay mutation hooks on recursive tree-add `0x01113190`/`0x02EB6790`/`0x02EB65C0` plus `CInventory` add/remove `0x02EBA520`/`0x01794D60`, 65,536-event lock-free ring, VISE native tracer OFF, install-once zero-churn Start/Stop, one-shot 96B `optDef`/`[optDef]` vehicle def sample, corrected `0x05A6C39D`=`reason_mirrored_add` + `0x82F1E033`/`0xECEB95A9`/`0x7A5E4819`/`slotid_vehicle_0..19` labels, direct `F8` hotkey, and before/after vehicle snapshots -> `KuroPaynSprayTrace_*.txt`).
- Upgraded DevMode **Register Current Car (Exp)** v4 (`VehicleReg` 6/6 anchors; 94 unique natives, 52 unique anchors):
  - Strictly fail-closed pre-validation BEFORE any entity mutation or stored-state mint: validates civilian road class (rejects boats/aircraft/trains/emergency/military), driveable, `!IS_BIG_VEHICLE`, `!decor(0x34482059)`, `!lockedTracker(0xBCD8A25F/0x6CFDDD3E)`, active character (`player_jason`/`player_lucia`), non-exclusive `instId` (`0xFBC312FD`/`0xFDC63D86`/`0x58AA0CBE`), no duplicate `instId` in garage (`0xF5D60055`/`0xD74179C5`), exclusive (`0x6B5ED08C`), or Lucia (`slotid_vehicle_1`) containers, fail-closed ItemDB (`0x0ABB75A0`, `class == 0xDD245B9C`) storage item resolution, and dynamic declared personal slot selection (`ITEMDATABASE_FILLOUT_ITEM_INFO` -> `_GET_HAS_SLOT_COUNT` / `_GET_HAS_SLOT_INFO`).
  - Non-destructive slot handling: removed all automatic slot eviction/removal paths; matches existing personal cars strictly by non-zero `instId` (`0x45EEBD7D == vehMeta.f_14`, never `itemHash` alone), fails closed when all declared slots are occupied (reporting dead zero-`vehMeta` leftovers if present).
  - Writes verified inline `CInventoryVehicleItemData` (`node+0x48`, vtable `0x0655D0B0`) with exact `func_3A1A82` layout (`f_10`=activeChar, `f_14`=instId minted via `DECOR_SET_INT` if absent, `f_18`/`f_1C`=0 on fresh, `f_20`=detailed stored state from `_ADD_VEHICLE_TO_STORED_STATES(veh, true)`, `f_24`=`0x800|decor05C88851|radioOn` clearing `0x400`/`0x4000`/`0x40`, `f_30`=variant, `+0x34`=radioStation, `+0x38` single byte=`0x01`) with readback verification BEFORE committing trunk + fitted storage mods (raised buffer to 256 and prefers the vehicle's per-model trunk item) so the real `CInventory` tx triggers `0x00DAACB0` dirty notification.
  - Stopped writing v3's Pay 'n' Spray-blocking flags (`0x2819DF1C=1`, `0xEFBEAB71=0`, transport flags `40`/`60`, unconditional `SET_ENTITY_AS_MISSION_ENTITY`); keeps only game-verified `SET_VEHICLE_IS_STOLEN(false)`, `SET_VEHICLE_HAS_BEEN_OWNED_BY_PLAYER(true)`, `KeysObj` bit 22, `_TRACK_VEHICLE_POSITION(true)`, `SET_TRANSPORT_CONFIG_FLAG(48, true)`, and `DECOR_SET_BOOL(0x05C88851, true)`.
- Added opt-in `DevMode = true` tooling: -10s..+10s rolling camera auto-grabber, read-only Dump Vehicle Info, and experimental Register Current Car.
- Added VISE v0.4.0 C ABI 1.1 compatibility (`.vise-hot` shadow-copy path resolution) and PlayerControl Hold/Toggle mode.
- Verified Story Lock mission flag (`0x09E40E38`) and excluded character-swap flag (`0x098F84A8`).
- Made `build.ps1` and `tools/verify_native_map.py` portable for public source builds via optional `VISE_SDK_HOST`, `KURO_NATIVE_MAP`, and `KURO_TARGET_EXE` environment variables.
- Changed defaults to menu key F6, PlayerControl enabled, and vehicle force type 1 with base/vertical 1.25/2.0.

## v0.2.0

- Merged Criminal Profile, Focus, PlayerControl 2.1.1, and CameraFix v0.1 into one ASI.
- Added default-OFF PlayerControl and CameraFix pages.
- Added Story Lock, default ON, gating only Criminal Profile and CameraFix.
- Kept PlayerControl independent of Story Lock.
- Kept Focus independent of mission/cutscene Story Lock while preserving its native enabled guard.
- Replaced the overlay with a double-buffered, generation-gated top-left window.
- Added lazy first-live-tick native probing and fail-closed cutscene errors.
- Added split target identity and atomic near-relay-only CameraFix detours.
- Added legacy standalone coexistence guards.
- Added strict unified INI parsing and fail-closed reloads.
- Added user and developer documentation.

## v0.1.0

- Initial stripped Kerosene-based VISE menu.
- Criminal Profile and Unlimited/Refill Focus.
- Global Story Guard and Win32/GDI overlay.
