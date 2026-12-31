# Kuro MDRenu Developer Guide (v0.2.4)

Kuro MDRenu is the **single-ASI VISE v1.2.2 (C ABI 1.11, backward-compatible with v0.3.2–v1.2.2 ABI 1.1–1.11) base** for all future Americas / Sun VIulcan mods. New features should be added as static modules linked into `KuroMDRenu.asi` rather than shipping separate ASIs with competing ticks, hotkeys, overlays, or hooks.

---

## 1. Architecture & Module Boundaries

```text
KuroMDRenu.asi (single VISE v0.3.2–v1.2.2 DLL, zero ViceHook or vise_core.dll static import)
├── src/main.cpp          Single VISE_PLUGIN_ENTRY / SHUTDOWN / onScriptTick
├── src/overlay.cpp       Double-buffered Win32/GDI overlay + bottom-center toast pill
├── kuro_core (STATIC)
│   ├── types.h           Version, PE identity, 61 unique 1.0.2.1 byte anchors
│   ├── target_image.*    9-tier split target identity (core, CameraFix, Unlock/Bank/Poll, CameraDiag, VehDiag, VehReg, PaynSprayObs, ScriptVM, PlateCompat)
│   ├── coexistence.*     Kuro slot + legacy PCV2 v2 / CFX1 v1 slots + module checks
│   ├── config.*          Unified KuroMDRenu.ini strict parser, surgical toggle saver + 1 Hz watcher, .vise-hot plugin dir resolver
│   ├── menu_model.*      UI state machine (Home, Focus, PC2, No Forced Cam, Saved Vehicles + subpages, Tools/Unlocks, DevMode Cyberpunk WIP; Criminal & Restricted Areas commented out while redundant with VISE)
│   ├── game_bridge.*     FeatureService + Story Lock + DevMode gating + IIntegratedSubmodules
│   ├── vise_game.cpp     Lazy-probed VISE bridge for Story/Criminal/Focus/Hotwire
│   ├── unlocks.*         Cleanroom g_unlock_mgr + 4-tier BuckMe direct CInventory tx + poll table
│   ├── saved_vehicles/*  Kerosene v0.14.1 1:1 garage store (plugins\KuroSavedVehicles\vehicles_saved.ini), embedded vehicle/kit/slot tables, CVehicleModComponent reader + kit-free addPart, async VISE::_CREATE_VEHICLE spawner + Put On This Vehicle applier, isolated 5-anchor plate_compat
│   ├── vehicle_diag.*    Read-only DevMode vehicle/storage/mods/KeysObj snapshot dumper
│   ├── vehicle_reg.*     Shared vehicle-registration helpers (ItemDB, eligibility, slot/stored-state helpers) for active Method_155 paths (Forced button/runtime retired)
│   ├── vehicle_reg_pns.* Live Register Current Car path (script VM 0x03DE1F10 -> gamemodes.story000::func_3B079C)
│   ├── vehicle_reg_pns_dev.* Register High-End Car (locked tracker removal and Method_155)
│   ├── paynspray_diag.*  Read-only DevMode Pay 'n' Spray 65k surgical ring + 96B def sample formatter
│   ├── camera_diag.*     DevMode camera state dumper + -10s..+10s auto-grabbing rolling call/window diff tracer
│   ├── integration.*     PlayerControlHost + CameraFix status/scope adapters
│   ├── input.*           Foreground-gated menu (Esc/Backspace back), hotwire (L), main active combat trace (O), and optional trace hotkeys (default NONE) edge poller
│   ├── input_guard.*     Host GetAsyncKeyState IAT guard + Esc/Backspace latch + PAD Pause suppression + VISE XInput mask
│   ├── loader_guard.*    Process-scoped Kuro single-instance slot
│   └── overlay_policy.*  Pure testable top-left geometry + toast geometry + generation/invalidation policy
├── pc2_core (STATIC)     PlayerControl V2.1 (ragdoll, vehicle, Hold/Toggle activate, KVP1 priority, handoff, 24 natives)
├── cf_core (STATIC)      CameraFix v0.1 (policy, lock-free ring, x64 atomic detour, 10 camera/cutscene natives)
├── pt_core (STATIC)      PhoneTrace V3 (DevMode + phoneTraceEnabled INI-only opt-in 3-hook host-managed VISE tracer H01/H06/H13, exact-arity stubs, observe-only KuroPhoneTail.txt; skipped completely when DevMode = false or phoneTraceEnabled = false, and tears down to full dormancy on live reload); live Goal-Context Do Not Disturb (zero hooks, official MISC goal context 0x61C1B6BF, auto-persisted `[General] phoneDnd`) lives in kuro_core (`src/dnd/`)
├── ct_core (STATIC)      Combat Trace Finder V2 (DevMode-only opt-in 10-hook host-managed VISE forced-melee tracer C01..C10, exact-arity stubs, 4096-slot ring + 250 ms transition throttle, 4 Hz script snapshots with gun/melee/unarmed + ped/veh tagging & Kerosene player restriction telemetry, `-5s..+5s` auto-grab KuroCombatAuto_*_<wpn>_<tgt>.txt + `-10s..+15s` manual KuroCombatTrace_*.txt + KuroCombatTail.txt; tears down to full dormancy on live `DevMode = false` or `combatTraceEnabled = false` reload)
└── ra_core (STATIC)      No Restricted Areas (upstream Kerosene v0.14.0 ported to VISE C ABI natives, 15 sig-resolved called routines + 35 x64 detours + 12 IsFriendly call-site patches, 0 collisions vs Kuro/VISE/ct_core/pt_core, dormant until enabled, Story Lock pass-through, safe two-phase teardown with DLL pin fallback)
```

Design rule: keep business logic, state machines, config parsing, and policy pure inside static libraries (`kuro_core`, `pc2_core`, `cf_core`) behind narrow interfaces (`IGameBridge`, `pc2::IGameApi`, `cf::IGameBridge`, `IIntegratedSubmodules`) so every feature has fast offline unit + integration tests.

---

## 2. Single VISE Entry, Tick & Shutdown Lifecycle

1. **`VISE_PLUGIN_ENTRY`**:
   - Validate VISE ABI (`api.check()`), `unregister_tick`, and `script_tick` capability; fill plugin info.
   - Load `KuroMDRenu.ini` with strict parsing (falls back to compiled defaults (PlayerControl ON, CameraFix OFF) on missing/malformed file).
   - Run `mm::locateAmericasImage(host)` (prefers VISE `host->target_image()` so liquor worm Native PC Renderer expanded mapped PE images resolve cleanly, with HUSTLER2 `.pcdata` and exact-stock `VirtualQuery` fallback).
   - Claim Kuro + legacy slots via `CoexistenceGuard::claimAtInit`. If another `KuroMDRenu` owns the process, stand down immediately with zero ticks and zero hooks.
   - Construct bridges **without probing natives** and register the single `onScriptTick` callback. **Never install detours in `VISE_PLUGIN_ENTRY`.**
2. **First `onScriptTick`**:
   - Run `coexistence.checkFirstTickModules()` (`GetModuleHandleW` for `PlayerControl.asi` / `CameraFix.asi`).
   - Wait until `host.has_natives()` is true (offline hosts like `vise-sdk-host.exe` stay cleanly idle/fail-closed).
   - Run one-shot lazy native probes across Kuro, `pc2_core`, `cf_core`, and `saved_vehicles`.
   - Recover any pending `pc2::ReloadHandoff`.
   - Attempt one-shot CameraFix detour install strictly AFTER live probe + coexistence + `cameraDetourMatched`.
3. **Steady-state `onScriptTick`**:
   - Poll menu input -> `MenuModel::handle` -> `FeatureService::apply` -> `MenuInputGuard::update`.
   - Auto-reload `KuroMDRenu.ini` when its write time or size changes (`UnifiedConfigWatcher`, checked at 1 Hz; fail-closed on malformed INI). Kuro's own setting saves are announced to the watcher, so they never trigger a reload.
   - Tick `FeatureService` (Focus + Story-Lock-gated Criminal locks).
   - Tick `PlayerControlHost` (independent of Story Lock; all-false input when menu is open) and publish handoff.
   - Tick `CameraFixController` (gated by Story Lock via `effectiveCameraScope`).
   - Refresh overlay snapshot (only increments generation and wakes the overlay thread when content changed).
4. **`VISE_PLUGIN_SHUTDOWN`**:
   - Unregister tick first.
   - Shut down `MenuInputGuard` and stop `Overlay` worker thread.
   - Run two-phase detour teardown: set `shuttingDown`, restore original bytes FIRST, drain `inFlight`, free trampolines ONLY if restored & drained (otherwise retain trampolines and `GET_MODULE_HANDLE_EX_FLAG_PIN` the DLL).
   - Publish final `pc2::ReloadHandoff` (VISE ABI 1.1 disallows `invoke_native` during shutdown).
   - Release all coexistence slots.

No C++ exception may ever cross `VISE_PLUGIN_ENTRY`, `onScriptTick`, or `VISE_PLUGIN_SHUTDOWN`.

### VISE v1.2.2 & liquor worm Native Compatibility Notes
- **C ABI 1.11 (`sdk/vise/vise.h`, `sdk/vise/vise.hpp`)** synced from VISE v1.2.2. `VISE_PLUGIN_ENTRY` clamps `info->abi_minor = std::min(host->abi_minor, VISE_ABI_MINOR)` so the same binary negotiates ABI 1.11 on VISE v1.2.2 while remaining backward-compatible down to ABI 1.1.
- **liquor worm Native PC Renderer expanded mapped PE images**: When VISE is loaded under liquor worm Native PC Renderer, liquor worm appends sections (`.pcdata` / `.pctext`) and leaves mapped `SizeOfImage > 0x0B06D000`, passing `(base, mapped_size)` via `vise_core_set_game_image`. Kuro queries `host->target_image()` first (falling back to HUSTLER2 `.pcdata` metadata verification during `VirtualQuery` scans), keeps `originalImageSize = 0x0B06D000` separate from `sizeOfImage`, and validates all six target-image consumers (`target_image`, `cf`, `ct_trace`, `pt_trace`, `ra_engine`, `kerosene_vmods`) against the shared corroborated identity while keeping strict `== 0x0B06D000` for uncorroborated scans.
- **Dynamic Native Tracer bridge**: `src/paynspray_diag.cpp` resolves `vise_core_get_native_tracer_bridge` dynamically via `GetModuleHandleW(L"vise_core.dll")` + `GetProcAddress`, keeping **zero** static import of `vise_core.dll` so older hosts and `vise-sdk-host.exe` load cleanly.
- **VISE v1.2.2 hook-collision hardening**: VISE v1.2.2 `native_items` can conditionally detour `0x00B1ED80` (`ItemDbFind`) and `0x01500390` (`UNLOCK_IS_UNLOCKED`). Kuro decouples the optional DevMode `UNLOCK_IS_UNLOCKED` poll observer (`unlockPollMatched`) from the 17 core Unlock/BankTx anchors (refusing fail-closed with a clear toast/log if `0x01500390` is occupied by a host/VISE jump) and verifies `0x00B1ED80` either by full 32B prologue or by recognized entry jump + intact `+16..+31` tail (Kuro never calls or detours `0x00B1ED80`). Zero other RVA detour collisions exist across all 61 anchors, 10 CombatTrace sites, 3 PhoneTrace sites, and 62 RA sites.
- **Native tracer restore note**: VISE's `ViseNativeTracerApiV1` exposes `is_enabled`/`set_enabled` without a filter/flag getter, and in live testing `trace_mods=1, dedup_ms=0` caused severe overhead with `game_hook_active=0`. The Pay 'n' Spray Observer therefore leaves the VISE native tracer **OFF** by default.

### Live Diagnostic Capture Safety
- Keep the VISE native tracer **OFF by default**; exceptional use requires verified `game_hook_active=1`, `trace_mods=0`, targeted allowlists, non-zero dedup, and a direct stop hotkey.
- Filter noisy query hooks to positive/targeted matches (or drop them entirely) and isolate critical mutation hooks in a dedicated, generously sized lock-free ring (`65,536` events).
- Gate every diagnostic trace behind both `DevMode = true` AND its own individual INI-only enable toggle (`combatTraceEnabled`, `cameraTraceEnabled`, `paynSprayTraceEnabled`, `phoneTraceEnabled`, `unlockTraceEnabled`, `vehicleDiagEnabled`, all default `false`) so disabled traces stay 100% hidden and run zero hooks, zero writer threads, and zero per-tick polling.
- Assign `O` as the manual capture key for whichever trace is the current main active trace (`combatTraceKey = O`), and default all other non-active traces to `NONE` (`cameraDumpKey`, `paynSprayObsKey`, `phoneTraceKey`) so they never conflict with wrapper `F`-key debug controls; always report capture duration, retained event count, and dropped event count.
- Any capture with non-zero drops or zero intended target calls is incomplete and must not be used to support absence or ordering-completeness claims.
- Keep the smallest surgical hook set and preserve safe two-phase teardown; install once per DevMode session and flip an atomic `recording` gate on Start/Stop instead of installing/removing hooks on hot threads.
- **Blind-RE / runtime gotchas**:
  - **Keep Fast Run OFF during physics traces**: v0.4.0+ Fast Run rewrites local-player physics `dt` at 30 sites while on-foot+grounded.
  - **Watchdog hazard**: the game watchdog crashes to address 0 after ~30s paused on a breakpoint; VISE's `stop_game_watchdog` is one-way, so keep it OFF during normal traces.
  - **Timecycle & Vehicle notes**: VISE's pattern-located timecycle hook resolves uniquely to `0x052A9590`; `CVehicleModelInfo+0x1DC`: `0=car`, `5=heli`, `9..11=jetski` + `+0x408` bit 7; `[+0x99]&7==5` = vehicle; never call `PED::_CREATE_PED_OUTFIT` directly.
- **`.vise-hot` shadow-copy rule**: when `enable_plugin_watch = true`, VISE loads `plugins\.vise-hot\<name>.<gen>.<pid>.asi`. Always resolve config/assets/output paths through `kuro::resolvePluginDirectory(...)` so they stay in `plugins\`. Note that a hot-reloaded replacement whose `vise_plugin_init` returns an error stops the old generation first (fix and reload again to recover), and retired generations intentionally stay mapped until VISE teardown.
- **Optional v0.4.0 / v0.5.x / v0.6.0 bridges**: native GameUI (`vise_gameui_api_v1`, script-thread only), live RGBA8 canvases (`ViseUiDrawBridge`), ABI 1.2 `target_image()`, ABI 1.6 host-managed `register_hook`/`unregister_hook` (`"hooks"` capability), ABI 1.7 `read_log` (`"log_read"` capability), and the VISE v0.5.x–v0.6.0 native tracer bridge are available without breaking our default GDI overlay or backward compatibility.

---

## 3. Native Bridge & Lazy Probe Rules

- **Never probe natives in `VISE_PLUGIN_ENTRY`.** Always probe lazily on the first live script tick where `host.has_natives()` is true.
- Before the lazy probe completes, every bridge method must fail closed (`false`, empty handle, `StoryState{known=false}`).
- **Cutscene query fail-closed rule**: if `ANIMSCENE::_IS_CUTSCENE_PLAYING` resolved and `invoke_native` returns an error, return `Unknown` / `false` immediately — **never** fall through to calling the raw predicate pointer on a native invocation failure.
- Every native hash must be verified against `natives.1.0.2.1.json` and registered in `tools/verify_native_map.py`.
- Use full 64-bit hashes for models (`ENTITY::GET_ENTITY_MODEL` -> `uint64_t`) and 16-byte-aligned buffers for vector/struct out-parameters.

---

## 4. Story Lock Integration Rules

Story Lock always boots **ON** and is session-only (never persisted OFF). Classify every new feature explicitly:
- **Story-sensitive world/camera/progression writes** (like Criminal Profile and CameraFix): MUST check `storyBlocked` (`storyLock && (!story.known || story.mission || story.cutscene)`) and fail closed when `Unknown`.
- **Player-initiated sandbox/physics utilities** (like PlayerControl): may opt out of Story Lock if explicitly designed for mission/free-roam use, but must still obey menu-open input gating and clean release.
- **Native-gated abilities** (like Focus): keep intrinsic engine unlock checks (`IS_SPECIAL_ABILITY_ENABLED`) even when Story Lock is OFF.

---

## 5. Adding a New Feature, Page, or Static Module

1. **Create a static library** under `src/<mod>/` (e.g., `src/myfeat/`) and add it to `CMakeLists.txt` with `/W4 /WX /utf-8` and static CRT (`MultiThreaded`).
2. **Define a clean abstract bridge** (`IMyFeatApi`) so the feature's state machine compiles and tests offline without Windows/VISE dependencies.
3. **Add config keys** under a dedicated `[MyFeature]` section in `src/config.h/.cpp` (`KuroConfig`), defaulting `enabled = false` with strict type/syntax validation so malformed reloads fail closed.
4. **Add a menu page** (if needed):
   - Add enum entry to `kuro::Page`, `MenuModel::pageName`, and `ActionType` in `src/menu_model.h/.cpp`.
   - Add a `MyFeatureView` struct to `FeatureView` and methods to `IIntegratedSubmodules`.
   - Add a Home link row and page rows in `MenuModel::rebuild`, plus dispatch in `FeatureService::apply`.
   - Update `tools/preview.cpp` to render a PNG preview of the new page.
5. **Wire lifecycle in `src/main.cpp`**:
   - Probe natives lazily in the first-live-tick block.
   - Add coexistence slot/module checks in `CoexistenceGuard` if replacing a legacy standalone ASI.
   - Tick on the single `onScriptTick`, gating input when `model.open` is true and cleaning up cleanly when disabled.
6. **Register natives, anchors, and tests**:
   - Add any new native IDs and byte anchors to `tools/verify_native_map.py` (and split target identity if hooking).
   - Add unit + integration tests to `tests/` and CTest.

---

## 6. Config, Input Suppression & Overlay Rules

- **Config**: strict validation on reload (`parseUnifiedConfigText` rejects unknown sections, unknown keys, numeric overflows, and invalid typed values, mutating `out` only on complete success). Never silently reset typos to defaults or enable features on parse error. Never persist `storyLock = false`.
- **Criminal Profile locks** use the character index on `ToggleLock` to select `[CriminalProfile] jasonLock` or `luciaLock`. Boot and reload seed only these booleans. A missing character record invalidates its pin. Loss of the player or a script tick gap of at least two seconds clears both pins. The first readable tick with a player present captures score and condition without writing. Story Lock gates menu changes and subsequent restores.
- **Persisted menu toggles**: the toggles listed in `PersistedSetting` (`config.h`) are written back to `KuroMDRenu.ini` the moment they change. `FeatureService::apply` calls `IIntegratedSubmodules::persistMenuSetting`, and the host saves through `saveUnifiedConfigSetting`, which:
  - rewrites **only the toggled setting's line(s)** inside the existing file (alias and legacy section/key names, comments, blank lines, line endings, BOM, key order, DevMode, hotkeys, tuning, and `workshopIds` are preserved byte for byte), adding the line to its section when missing and appending the section when that is missing too;
  - creates the full canonical file with `serializeUnifiedConfigText` when no INI exists yet, from `configForSave(lastDiskCfg, live)` so everything except the toggles comes from the last state read from disk;
  - **refuses to write** when the file on disk fails the strict parse or cannot be read (never clobber a broken or hand-edited INI with defaults);
  - strict-parses its own result before writing, writes `KuroMDRenu.ini.tmp`, flushes it, and replaces `KuroMDRenu.ini` in one step (never truncated in place).
  After a save the host assigns `lastDiskCfg = save.onDisk` and calls `iniWatcher.accept(save)`, so the 1 Hz `UnifiedConfigWatcher` never hot-reloads Kuro's own write; before a save it applies a still-pending external edit (`iniWatcher.pending`) first. To persist a new toggle: add it to `PersistedSetting`, `kPersistedSettingActions`, its layout in `config.cpp`, the reload merge, and the tests. Story Lock and `DevMode` are never persisted settings; a hand-written `storyLock = false` is rewritten to `true` on the next save.
- **Input suppression**: `MenuInputGuard` patches only the host executable's `USER32!GetAsyncKeyState` IAT slot lazily while the menu is open, preserves the configured menu hotkey, masks VISE XInput D-Pad + A/B/X, and keeps the 400 ms Escape release latch so closing the menu cannot open the pause screen. After a successful live probe, it also disables 38 conflicting PAD actions in groups 0 and 2 each open tick. Let these expire on close without enabling controls owned by other plugins. Do not install WndProc or RawInput hooks.
- **Gameplay feature input**: while `model.open` is true, feed all-false input to gameplay controllers and reset edge pollers so no held input leaks or fires stale rising edges on close.
- **Documented vehicle-force oddity**: merged Kuro currently defaults to `vehicleForceType = 1`; type `0` has been observed to leave vehicles unresponsive only in the merged host while the standalone accepts both. This is documented as a runtime oddity, not patched in the force handler.
- **Overlay**: keep all layout/invalidation math in `overlay_policy.*` (unit-tested). Always draw into the offscreen memory-DC backbuffer and `BitBlt` completed frames in `WM_PAINT`. Never call `InvalidateRect` unconditionally from `WM_TIMER`. Place the menu top-left (`gameRc.left + 16, gameRc.top + 16`), clamped onscreen.

---

## 7. Target Identity & Detour Safety Rules

- **Split target identity**: verify PE32+ identity (`coffStamp = 0x6AF783D4`, `sizeOfImage = 184995840`) + 8 core anchors first, then verify feature-specific detour anchors separately. A detour-tier mismatch disables only that detour feature, not the rest of Kuro.
- **Live-tick detour rule**: because detours install on the first eligible live script tick while game threads are active, **only `<=8`-byte 8-byte-aligned atomic near-relay patches (`nearRelayOnly = true`) are permitted**. Fail closed if no ±1.5 GB relay page is available or alignment fails. Never fall back to non-atomic 14+-byte `memcpy` overwrites on live threads. If the vehicle detour install fails, force CameraFix OFF, skip the optional headshot observer, keep status `Unavailable` with the failure reason, and do not run `CameraFixController` director actions even if cinematic natives resolve.
- **Inside detours**: zero native calls, zero heap allocations, zero locks, zero file I/O. Use lock-free atomics and `LockFreeEventRing` drained on the script tick.
- **Never install/remove detours on toggle or INI reload**: flip atomic policy flags only.
- **Exact-arity Windows x64 detour stubs (mandatory):** every C++ detour stub MUST declare the hooked target's exact parameter count, XMM/float argument types, and return type (never a generic over-declared 8-argument shim). Under the Windows x64 ABI, MSVC `/O2` may legally reuse incoming stack-argument slots (`[entry_rsp+0x28..]`) as local variable storage; over-declaring parameters on a `<=4`-argument target lets those writes corrupt caller-saved registers on the stack. Verify every new detour stub with an x64 stack-canary ABI test and post-build disassembly.
- **Two-phase teardown**: `shuttingDown = true` -> restore original target bytes first -> drain `inFlight` -> free trampolines only when `targetRestored && inFlight == 0`; otherwise retain trampolines and pin the DLL (`GET_MODULE_HANDLE_EX_FLAG_PIN`).
- **Prohibited patterns** (enforced by `tools/verify_native_map.py`): never reference/patch `0x142B1C7F0`, never block/hook `SET_TIME_SCALE` (`0xAF7AB7A9697D509F`), never invoke misnamed `0x27306B56B7FA2D4E`, and never import `ViceHook.dll`.

---

### No Forced Cam jump candidate

The existing ContextUpdate detour recognizes provisional hash `0xC413746F` only for suppression at selector return RVA `0x050697FF` on the matched build. It clears only the rising active bit after the original returns. Vehicle suppression, an in-vehicle player, zero force argument, clear script flags, inactive mission, cutscene and swap, and an unblocked story sample are required even in Always scope. Missing reads and script samples older than 100 ms pass through.

The script tick validates the player ped and samples `PED::IS_PED_IN_ANY_VEHICLE` through the existing bridge. A missing ped, unavailable native or failed call publishes false. The same atomic word carries occupancy, story block, cutscene state and timestamp. The detour makes no native calls. Manager byte `+0x3F7` bit 3 reflects the camera provider. SM2 at `0x144167FC4` still requires it to consume exit bit 2. The legacy counter `exitGuardedByOnFoot` counts skips for a clear provider bit.

With DevMode and matched camera anchors, Dump Camera State and the trigger and end snapshots of rolling traces include a read-only census. Capture each phase of interest (driving, jump, cutscene) at a snapshot boundary. The census records manager fields `+0x2C0`, `+0x2C8` and the provider byte, then reads the count at `+0x27C` and pointer array at `+0x280`. Counts above 64 skip the walk. Each readable row shows the key, raw metadata dwords at `+0x10/14/18`, byte `+0x26` and its low bit, and context flags at `+0x34`. Compare that bit across phases before inferring a classifier. No new keys are suppressed.

For live validation, compare vehicle suppression off and on with DevMode enabled in both. Check the caller, pre/post flags, forceFlag, allowStop, story and swap guards, `inVehicle` alongside `storyFresh`, and the actual cleared field. Look for `suppressed_jump_candidate` before selection with no matching render start or exit burst. Check unrelated vehicle shots and story sequences too. The hash may have other uses.

## 8. Build, Test, Verifier & Packaging Workflow

Run the full offline pipeline with:

```powershell
.\build.ps1
```

It executes in order:
1. CMake configure + Release x64 build (`/W4 /WX /utf-8`, static CRT `/MT`).
2. `kuro_tests.exe`, `pc2_tests.exe`, `cf_tests.exe`, `saved_vehicles_tests.exe`, `pt_tests.exe`, `ct_tests.exe`, `dnd_tests.exe`, `ra_tests.exe`, `kuro_tests.exe --check-ini KuroMDRenu.ini` (the shipped INI must strict-parse), and `ctest --output-on-failure` (8/8).
3. `python tools\verify_native_map.py` (147 unique native IDs + `VISE::_SHOW_HINT` + `VISE::_CREATE_VEHICLE`, 61 unique anchors + 10 CT V2 + 62 RA + Kerosene vmods sig against target exe, PE identity, forbidden pattern scan; honors `KURO_NATIVE_MAP` and `KURO_TARGET_EXE`).
4. `kuro_preview.exe` (renders all 8 menu page PNGs under `assets\`).
5. `vise-sdk-host.exe` smoke test (load, init, ticks, clean unload; honored via `VISE_SDK_HOST`).
6. PE export/import verification (`vise_plugin_init`, `vise_plugin_shutdown`, zero `ViceHook` or `vise_core.dll` static import).
7. Staging into `dist\KuroMDRenu-v0.2.4\` and packaging `dist\KuroMDRenu-v0.2.4.zip` with SHA-256 hashes in `BUILD-REPORT.md`.

---

## 9. Do / Don't Checklist

- **DO** default every new runtime feature to `OFF` in config and UI.
- **DO** probe natives lazily on the first live script tick (`host.has_natives() == true`).
- **DO** fail closed on unknown story state, native errors, anchor mismatches, and malformed INI reloads.
- **DO** test pure logic, Story Lock scope, menu-open gating, coexistence, and overlay policy offline before packaging.
- **DO** use Americas codenames only in code, docs, and commits.
- **DON'T** add a second VISE entrypoint, second tick, second overlay, or duplicate standalone ASI.
- **DON'T** probe natives or install detours inside `VISE_PLUGIN_ENTRY`.
- **DON'T** call `SET_PED_CAN_RAGDOLL(false)` on release/disable or drop `true` early in the vehicle cinematic setter detour.
- **DON'T** repaint the GDI overlay unconditionally on a timer or draw directly to the window DC.
- **DON'T** bypass `IS_SPECIAL_ABILITY_ENABLED` or persist Story Lock OFF.

## Vehicle registration on 1.0.2.1 (historical Forced note)

A successful inventory transaction and a bound entity did not establish personal
ownership. The direct add-op at RVA 0x02EBA520 produced a personal root with
byte +0x44 clear in both failed captures. The passing transaction used the
tree constructor at 0x01113190 (sets +0x44 at 0x011131D4). In shared.cs,
func_06E0E4 line 20183 tests the child flag before evaluating its owner.
One failed car retained its state, another lost the registry entry referenced
by metadata. The registry ID is at +0x10. The leading mask is not an ID.

Even constructing an equivalent tree would leave script bookkeeping unproven.
In gamemodes.story000.cs, func_3B079C lines 220404-407 registers work in f_20.
The func_3A1A82 callback constructs a record and inserts it into the type 1233
manager's f_18 at lines 150699-703. On load, func_3A4101 lines 216193-224
rebuilds records from f_B8->f_30->f_10 and additional saved data. No equivalent
callback or saved-record update exists in the old inventory-only sequence.
This explains the choice of script cooperation. The exact serializer filter
and actual live dictionary membership were not measured.

Historical note (retired): the DevMode `Register Car - Forced (Exp)` menu button
and `Runtime::vehReg` wiring were retired in favor of the promoted live
`Register Current Car` (`src/vehicle_reg_pns.h/.cpp`) and
`Register High-End Car` (`src/vehicle_reg_pns_dev.h/.cpp`) paths, plus the
separate non-save-mutating `Saved Vehicles` garage (`src/saved_vehicles/`). The
shared pure helper definitions in `src/vehicle_reg.h/.cpp` remain for the two
active Method_155 registration paths.

Both actions are standard Tools & Unlocks rows. They share
`checkGamePnsDestinationPreflight` (including [stale slot detection](DEV-PERSONAL-SLOT.md)),
`checkDetailedStoredStatePreflight`, Story Lock, mutual exclusion, cross-path
handle checks, the VM fault latch, and post-commit `StoredVehicleState`
refresh via `VEHICLE::_UPDATE_KEPT_VEHICLE_STATE` (`0x2D38D84FA78DE555`) with
mandatory stored mod-array readback (`verifyStoredStatePersistence`).
The locked-tracker path also requires empty slot 0 before removal and after
[strip verification](DEV-TRACKER-REG.md). Both paths check the resulting
inventory item, entity binding, and refreshed stored state. Keep the legacy
`NativeDev` diagnostic prefix. `shouldWriteGamePnsRegReport` requires DevMode
and a before snapshot even for refused attempts. Changing DevMode must not
cancel registration.

Live acceptance for `Register Current Car` and `Register High-End Car`
requires a green personal-vehicle icon, personal garage treatment, and respawn
after save/reload; offline tests do not establish live runtime outcomes.
