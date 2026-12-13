# Kuro MDRenu v0.2.1 build report

- Configuration: x64 Release, MSVC /W4 /WX /utf-8, static CRT (/MT)
- VISE: v0.3.2 / v0.4.0 C ABI 1.1; PE PASS exports=['vise_plugin_init', 'vise_plugin_shutdown'] imports=['USER32.dll', 'GDI32.dll', 'gdiplus.dll', 'KERNEL32.dll']
- Unit & integration tests:
  - kuro_tests: 730 checks, 0 failures
  - pc2_tests: PlayerControl 2.1 tests: 233 passed, 0 failed
  - cf_tests: CameraFix offline tests: 369 passed, 0 failed
  - CTest: 3/3 PASS
- Verifier: PASS 69/69 unique native IDs (+ VISE::_SHOW_HINT), 45/45 unique anchors, PE identity, and forbidden checks (472 checks, 0 failures)
- Preview renderer: exit 0; preview PNGs generated under assets\
- VISE SDK host: init, script ticks, clean shutdown PASS
- ASI size: 914944 bytes
- ASI SHA-256: 5F2FB63EAE80430A69F3F8841E0A33B04BB3E647860CA59865E1160EE1226EC4
- Banner SHA-256: 8D80603CCB02F393F19D779D155376028A51EFAD339A8BE92917FDD1BCAFA30F

## Runtime-unverified / WIP items
- Experimental DevMode Register Current Car (slotid_vehicle_0 / save persistence) is still under live testing before the next tagged release.
- Live mission-flag gating during an active story mission transition and Criminal Profile sync/lock round-trip across save reloads.
- Live FrameGen / DWM flicker elimination, Win98 overlay presentation, and multi-monitor/DPI placement in-game.

- ZIP SHA-256: 5316F6BDF8B493E81F22712BDA7650D6283AF653F4A5CFE87FA8D112BF301372
