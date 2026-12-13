# Kuro MDRenu Developer Guide (v0.2.1)

Kuro MDRenu is the **single-ASI VISE v0.3.2 / v0.4.0 (C ABI 1.1) base** for all future Americas / Sun VIulcan mods. New features should be added as static modules linked into `KuroMDRenu.asi` rather than shipping separate ASIs with competing ticks, hotkeys, overlays, or hooks.

---

## 1. Architecture & Module Boundaries

```text
KuroMDRenu.asi (single VISE v0.3.2/v0.4.0 DLL, zero ViceHook import)
├── src/main.cpp          Single VISE_PLUGIN_ENTRY / SHUTDOWN / onScriptTick
├── src/overlay.cpp       Double-buffered Win32/GDI overlay + bottom-center toast pill
├── kuro_core (STATIC)
│   ├── types.h           Version, PE identity, 36 unique 1.0.2.1 byte anchors
│   ├── target_image.*    4-tier split target identity (8 core + 5 CameraFix + 18 Unlock/Bank/Poll + 5 CameraDiag)
│   ├── coexistence.*     Kuro slot + legacy PCV2 v2 / CFX1 v1 slots + module checks
│   ├── config.*          Unified KuroMDRenu.ini strict parser + .vise-hot plugin dir resolver
│   ├── menu_model.*      7-page UI state machine (Home, Criminal, Focus, PC2, CF, Tools/Unlocks, DevMode Cyberpunk WIP)
│   ├── game_bridge.*     FeatureService + Story Lock + DevMode gating + IIntegratedSubmodules
│   ├── vise_game.cpp     Lazy-probed VISE bridge for Story/Criminal/Focus/Hotwire (15 natives + hint)
│   ├── unlocks.*         Cleanroom g_unlock_mgr + 4-tier BuckMe direct CInventory tx + poll table
│   ├── camera_diag.*     DevMode camera state dumper + -10s..+10s auto-grabbing rolling call/window diff tracer
│   ├── integration.*     PlayerControlHost + CameraFix status/scope adapters
│   ├── input.*           Foreground-gated menu, hotwire (L), and DevMode camera dump (O) edge poller
│   ├── input_guard.*     Host GetAsyncKeyState IAT guard + Esc latch + VISE XInput mask
│   ├── loader_guard.*    Process-scoped Kuro single-instance slot
│   └── overlay_policy.*  Pure testable top-left geometry + toast geometry + generation/invalidation policy
├── pc2_core (STATIC)     PlayerControl V2.1 (ragdoll, vehicle, Hold/Toggle activate, KVP1 priority, handoff, 24 natives)
└── cf_core (STATIC)      CameraFix v0.1 (policy, lock-free ring, x64 atomic detour, 10 camera/cutscene natives)
```

Design rule: keep business logic, state machines, config parsing, and policy pure inside static libraries (`kuro_core`, `pc2_core`, `cf_core`) behind narrow interfaces (`IGameBridge`, `pc2::IGameApi`, `cf::IGameBridge`, `IIntegratedSubmodules`) so every feature has fast offline unit + integration tests.

---

## 2. Single VISE Entry, Tick & Shutdown Lifecycle

1. **`VISE_PLUGIN_ENTRY`**:
   - Validate VISE ABI (`api.check()`), `unregister_tick`, and `script_tick` capability; fill plugin info.
   - Load `KuroMDRenu.ini` with strict parsing (falls back to compiled defaults (PlayerControl ON, CameraFix OFF) on missing/malformed file).
   - Run `mm::locateAmericasImage()` (split target identity).
   - Claim Kuro + legacy slots via `CoexistenceGuard::claimAtInit`. If another `KuroMDRenu` owns the process, stand down immediately with zero ticks and zero hooks.
   - Construct bridges **without probing natives** and register the single `onScriptTick` callback. **Never install detours in `VISE_PLUGIN_ENTRY`.**
2. **First `onScriptTick`**:
   - Run `coexistence.checkFirstTickModules()` (`GetModuleHandleW` for `PlayerControl.asi` / `CameraFix.asi`).
   - Wait until `host.has_natives()` is true (offline hosts like `vise-sdk-host.exe` stay cleanly idle/fail-closed).
   - Run one-shot lazy native probes across Kuro, `pc2_core`, and `cf_core`.
   - Recover any pending `pc2::ReloadHandoff`.
   - Attempt one-shot CameraFix detour install strictly AFTER live probe + coexistence + `cameraDetourMatched`.
3. **Steady-state `onScriptTick`**:
   - Poll menu input -> `MenuModel::handle` -> `FeatureService::apply` -> `MenuInputGuard::update`.
   - Auto-reload `KuroMDRenu.ini` at 1 Hz (fail-closed on malformed INI).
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

### VISE v0.4.0 Compatibility & Hot-Reload Notes
- **C ABI 1.1 (`sdk/vise/vise.h`)** is byte-identical between VISE v0.3.2 and v0.4.0.
- **Syncing `sdk/vise/vise.hpp` from VISE v0.4.0**: v0.4.0 adds `constexpr` and `[[nodiscard]]` to `valid()`, `return_*()`, `check()`, and capability helpers (not `push_*`). Keep our current ABI-identical wrapper until we choose to compile-verify a sync.
- **Blind-RE / hook-collision gotchas (DeepSeek + GLM verified on v0.4.0)**:
  - **0/52 RVA collisions** between Kuro's anchors/detours and all 48 VISE v0.4.0 patch sites + 25 Fast Run call redirects + 2 `vise-vfs` boot hooks (`0x00FC2490`, `0x011A8970`); the only shared address is read-only active-ped `0x0AB56E38`.
  - **Keep Fast Run OFF during physics traces**: v0.4.0 Fast Run rewrites local-player physics `dt` at 30 sites while on-foot+grounded (and QuicksilverVI coexistence if loaded after VISE is still runtime-unverified).
  - **Watchdog hazard**: the game watchdog crashes to address 0 after ~30s paused on a breakpoint (masquerading as a plugin crash); VISE's `stop_game_watchdog` is one-way and matches 5 candidate sites, so keep it OFF during normal traces.
  - **Timecycle & Vehicle notes**: VISE's pattern-located timecycle hook resolves uniquely to `0x052A9590`; v0.4.0 fixed the shifted `CAR`/`HELI`/`JETSKI` catalog labels (`CVehicleModelInfo+0x1DC`: `0=car`, `5=heli`, `9..11=jetski` + `+0x408` bit 7; `[+0x99]&7==5` = vehicle); never call `PED::_CREATE_PED_OUTFIT` directly (unpinned task handle crashes on heap scan).
- **`.vise-hot` shadow-copy rule**: when `enable_plugin_watch = true` in VISE v0.4.0, VISE loads `plugins\.vise-hot\<name>.<gen>.<pid>.asi`. Always resolve config/assets/output paths through `kuro::resolvePluginDirectory(...)` so they stay in `plugins\`. Note that a hot-reloaded replacement whose `vise_plugin_init` returns an error stops the old generation first (fix and reload again to recover), and retired generations intentionally stay mapped until VISE teardown.
- **Optional v0.4.0 UI bridges**: native GameUI (`vise_gameui_api_v1`, script-thread only, check `size`/`version`; treat `game_ui.hpp` as authoritative over `docs/ui/c-abi.md`) and live RGBA8 canvases (`ViseUiDrawBridge` via `vise_core_get_ui_bridge`, requires `enable_overlay=true`, draw only in UI/render callback) are available for future QuickHack HUD work without breaking our default GDI overlay.
- **VISE v0.4.0 MIT RE references**: see upstream VISE v0.4.0 `docs/re-deep/cam-hud-streaming-1.0.2.1.md`, `vehicle-physics-controls-1.0.2.1.md`, `vehicle-paints-cosmetics-1.0.2.1.md`, and `docs/re-shards/hud-ui-camera-1.0.2.1.md` for verified camera/vehicle ABI details (radians for rotation, degrees for FOV, 4B cam handles, 16B packed vectors, trailing dirty flags on `SET_CAM_COORD`/`SET_CAM_ROT`, normalized `0..1` vehicle health/dirt, script door/window indices).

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
- **Input suppression**: `MenuInputGuard` patches only the host executable's `USER32!GetAsyncKeyState` IAT slot lazily while the menu is open, preserves the configured menu hotkey, masks VISE XInput D-Pad + A/B/X, and keeps the 400 ms Escape release latch so closing the menu cannot open the pause screen. Do not install WndProc or RawInput hooks.
- **Gameplay feature input**: while `model.open` is true, feed all-false input to gameplay controllers and reset edge pollers so no held input leaks or fires stale rising edges on close.
- **Documented vehicle-force oddity**: merged Kuro currently defaults to `vehicleForceType = 1`; type `0` has been observed to leave vehicles unresponsive only in the merged host while the standalone accepts both. This is documented as a runtime oddity, not patched in the force handler.
- **Overlay**: keep all layout/invalidation math in `overlay_policy.*` (unit-tested). Always draw into the offscreen memory-DC backbuffer and `BitBlt` completed frames in `WM_PAINT`. Never call `InvalidateRect` unconditionally from `WM_TIMER`. Place the menu top-left (`gameRc.left + 16, gameRc.top + 16`), clamped onscreen.

---

## 7. Target Identity & Detour Safety Rules

- **Split target identity**: verify PE32+ identity (`coffStamp = 0x6AF783D4`, `sizeOfImage = 184995840`) + 8 core anchors first, then verify feature-specific detour anchors separately. A detour-tier mismatch disables only that detour feature, not the rest of Kuro.
- **Live-tick detour rule**: because detours install on the first eligible live script tick while game threads are active, **only `<=8`-byte 8-byte-aligned atomic near-relay patches (`nearRelayOnly = true`) are permitted**. Fail closed if no ±1.5 GB relay page is available or alignment fails. Never fall back to non-atomic 14+-byte `memcpy` overwrites on live threads. If the vehicle detour install fails, force CameraFix OFF, skip the optional headshot observer, keep status `Unavailable` with the failure reason, and do not run `CameraFixController` director actions even if cinematic natives resolve.
- **Inside detours**: zero native calls, zero heap allocations, zero locks, zero file I/O. Use lock-free atomics and `LockFreeEventRing` drained on the script tick.
- **Never install/remove detours on toggle or INI reload**: flip atomic policy flags only.
- **Two-phase teardown**: `shuttingDown = true` -> restore original target bytes first -> drain `inFlight` -> free trampolines only when `targetRestored && inFlight == 0`; otherwise retain trampolines and pin the DLL (`GET_MODULE_HANDLE_EX_FLAG_PIN`).
- **Prohibited patterns** (enforced by `tools/verify_native_map.py`): never reference/patch `0x142B1C7F0`, never block/hook `SET_TIME_SCALE` (`0xAF7AB7A9697D509F`), never invoke misnamed `0x27306B56B7FA2D4E`, and never import `ViceHook.dll`.

---

## 8. Build, Test, Verifier & Packaging Workflow

Run the full offline pipeline with:

```powershell
.\build.ps1
```

It executes in order:
1. CMake configure + Release x64 build (`/W4 /WX /utf-8`, static CRT `/MT`).
2. `kuro_tests.exe`, `pc2_tests.exe`, `cf_tests.exe`, and `ctest --output-on-failure`.
3. `python tools\verify_native_map.py` (46 unique native IDs + `VISE::_SHOW_HINT`, 36 unique anchors against target exe, PE identity, forbidden pattern scan; prefers VISE v0.4.0 catalog).
4. `kuro_preview.exe` (renders all 5 menu page PNGs under `assets\`).
5. `vise-sdk-host.exe` smoke test (load, init, ticks, clean unload).
6. PE export/import verification (`vise_plugin_init`, `vise_plugin_shutdown`, zero `ViceHook` import).
7. Staging into `dist\KuroMDRenu-v0.2.0\` and packaging `dist\KuroMDRenu-v0.2.0.zip` with SHA-256 hashes in `BUILD-REPORT.md`.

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
