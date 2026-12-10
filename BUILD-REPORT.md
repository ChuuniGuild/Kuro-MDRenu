# Kuro MDRenu v0.2.0 build report

- Configuration: x64 Release, MSVC /W4 /WX /utf-8, static CRT (/MT)
- VISE: v0.3.2 C ABI 1.1; PE PASS exports=['vise_plugin_init', 'vise_plugin_shutdown'] imports=['USER32.dll', 'GDI32.dll', 'gdiplus.dll', 'KERNEL32.dll']
- Unit & integration tests:
  - kuro_tests: 235 checks, 0 failures
  - pc2_tests: PlayerControl 2.1 tests: 200 passed, 0 failed
  - cf_tests: CameraFix offline tests: 318 passed, 0 failed
  - CTest: 3/3 PASS
- Verifier: PASS source constants, anchor definitions, and forbidden checks (280 checks, 0 failures; native catalog, target PE/anchors)
- Preview renderer: exit 0; all 5 page PNGs generated under assets\
- VISE SDK host: PASS (init, script ticks, clean shutdown)
- ASI size: 505344 bytes
- ASI SHA-256: 863D725C8224CF8739C6F200A1F454FA42728EB91B7F8A521CDE43539FE822F7
- Banner SHA-256: 8D80603CCB02F393F19D779D155376028A51EFAD339A8BE92917FDD1BCAFA30F

## Runtime-unverified items
- Live FrameGen / DWM flicker elimination and top-left multi-monitor/DPI placement in-game.
- Live one-shot 7B/8B atomic near-relay CameraFix detour execution, trigger/dilation behavior, defeat consumer, and camera restoration across mission/cutscene transitions.
- Live PlayerControl natural get-up feel, vehicle spin offset frame, and reload handoff recovery under VISE.
- Live Criminal Profile record availability across saves and Focus saturation at all story levels.

- ZIP SHA-256: 60A9528BB50018D832C8FA9F0C5662DB4FA4A3FDD08AF9903E1F730D8833A018
