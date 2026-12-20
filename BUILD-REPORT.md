# Kuro MDRenu v0.2.3 build report

- Configuration: x64 Release, MSVC /W4 /WX /utf-8, static CRT (/MT)
- VISE: v0.3.2 / v0.4.0 / v0.5.x / v0.6.x C ABI 1.1-1.7; PE PASS exports=['vise_plugin_init', 'vise_plugin_shutdown'] imports=['USER32.dll', 'GDI32.dll', 'gdiplus.dll', 'KERNEL32.dll']
- Unit & integration tests:
  - kuro_tests: 2731 checks, 0 failures
  - pc2_tests: PlayerControl 2.1 tests: 233 passed, 0 failed
  - cf_tests: CameraFix offline tests: 453 passed, 0 failed
  - saved_vehicles_tests: saved_vehicles_tests: 253 passed, 0 failed
  - pt_tests: pt_tests: ALL PASS
  - dnd_tests: dnd_tests: 1144 checks, 0 failures
  - CTest: 6/6 PASS
- Verifier: PASS 132/132 unique native IDs (+ VISE::_SHOW_HINT, VISE::_CREATE_VEHICLE), 61/61 unique anchors, PE identity, and forbidden checks (726 checks, 0 failures)
- Preview renderer: exit 0; preview PNGs generated under assets\
- VISE SDK host: init, script ticks, clean shutdown PASS
- ASI size: 1565184 bytes
- ASI SHA-256: 41C5700172C034125FED78B93C1AEDBC48E4229038F743FCCC64CA66AB195925
- Banner SHA-256: 8D80603CCB02F393F19D779D155376028A51EFAD339A8BE92917FDD1BCAFA30F

## WIP / DevMode items
- DevMode **Saved Vehicles** paint-job persistence is still WIP (spawns appear ahead of the player without forced driver-seat warping).
- All DevMode diagnostic trace scanners (Camera Trace observers, Pay 'n' Spray Observer, PhoneTrace V3, Unlock Polls, and registration .txt reports) stay strictly dormant with zero hooks/background threads when DevMode = false.
- Seamless save-file changes without an observable player-entity or script-tick gap remain a known limitation of persisted Criminal Profile locks.
- ZIP SHA-256: D8963BE5D8A65080B6741B90745668B7BB41C4DB5FBCD75AF96C20ACC6FD79F8
