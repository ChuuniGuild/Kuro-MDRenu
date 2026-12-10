# Kuro MDRenu v0.2.0 build report

- Configuration: x64 Release, MSVC /W4 /WX /utf-8, static CRT (/MT)
- VISE: v0.3.2 C ABI 1.1; PE PASS exports=['vise_plugin_init', 'vise_plugin_shutdown'] imports=['USER32.dll', 'GDI32.dll', 'gdiplus.dll', 'KERNEL32.dll']
- Unit & integration tests:
  - kuro_tests: 263 checks, 0 failures
  - pc2_tests: PlayerControl 2.1 tests: 233 passed, 0 failed
  - cf_tests: CameraFix offline tests: 318 passed, 0 failed
  - CTest: 3/3 PASS
- Verifier: PASS 36/36 unique native IDs (+ VISE::_SHOW_HINT), 13/13 unique anchors, PE identity, and forbidden checks (286 checks, 0 failures)
- Preview renderer: exit 0; all 5 page PNGs generated under assets\
- VISE SDK host: init, script ticks, clean shutdown PASS
- ASI size: 509952 bytes
- ASI SHA-256: D54F89DDA56581E3406E6D317AA7E5E0A9828B747B1AB3BAF44732ACE1BD0204
- Banner SHA-256: 8D80603CCB02F393F19D779D155376028A51EFAD339A8BE92917FDD1BCAFA30F

## Runtime-unverified items
- Live FrameGen / DWM flicker elimination and top-left multi-monitor/DPI placement in-game.
- Live one-shot 7B/8B atomic near-relay CameraFix detour execution, trigger/dilation behavior, defeat consumer, and camera restoration across mission/cutscene transitions.
- Live PlayerControl natural get-up feel, vehicle spin offset frame, and reload handoff recovery under VISE.
- Live Criminal Profile record availability across saves and Focus saturation at all story levels.

- ZIP SHA-256: 87ACB1DFBA94F0C71D4ED6BE2D4F290CD4740A5094A421382FF3C9FF6B369F91
