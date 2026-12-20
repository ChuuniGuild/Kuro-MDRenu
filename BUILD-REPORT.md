# Kuro MDRenu v0.2.2 build report

- Configuration: x64 Release, MSVC /W4 /WX /utf-8, static CRT (/MT)
- VISE: v0.3.2 / v0.4.0 / v0.5.x / v0.6.x C ABI 1.1-1.7; PE PASS exports=['vise_plugin_init', 'vise_plugin_shutdown'] imports=['USER32.dll', 'GDI32.dll', 'gdiplus.dll', 'KERNEL32.dll']
- Unit & integration tests:
  - kuro_tests: 2595 checks, 0 failures
  - pc2_tests: PlayerControl 2.1 tests: 233 passed, 0 failed
  - cf_tests: CameraFix offline tests: 369 passed, 0 failed
  - saved_vehicles_tests: saved_vehicles_tests: 253 passed, 0 failed
  - CTest: 4/4 PASS
- Verifier: PASS 127/127 unique native IDs (+ VISE::_SHOW_HINT, VISE::_CREATE_VEHICLE), 61/61 unique anchors, PE identity, and forbidden checks (480 checks, 0 failures; skipped: native catalog (set KURO_NATIVE_MAP), PE/anchor binary bytes (set KURO_TARGET_EXE))
- Preview renderer: exit 0; preview PNGs generated under assets\
- VISE SDK host: SKIPPED (set VISE_SDK_HOST to enable)
- ASI size: 1436160 bytes
- ASI SHA-256: 511A720FC6B5B43E4C2E998F33B9B22FA650B464671980DFA34BC75758FE7ED7
- Banner SHA-256: 8D80603CCB02F393F19D779D155376028A51EFAD339A8BE92917FDD1BCAFA30F

## WIP / DevMode items
- DevMode **Saved Vehicles** paint-job persistence is still WIP (spawns appear ahead of the player without forced driver-seat warping).
- Seamless save-file changes without an observable player-entity or script-tick gap remain a known limitation of persisted Criminal Profile locks.

- ZIP SHA-256: 76DFA231481FFB15DA7075689F51E8EED5DF151E304BBAD08CE3A22E98405F80
