# Kuro MDRenu v0.2.4 build report

- Configuration: x64 Release, MSVC /W4 /WX /utf-8, static CRT (/MT)
- VISE: v0.3.2–v1.2.2 C ABI 1.1–1.11; PE PASS exports=['vise_plugin_init', 'vise_plugin_shutdown'] imports=['USER32.dll', 'GDI32.dll', 'gdiplus.dll', 'KERNEL32.dll']
- Unit & integration tests:
  - kuro_tests: 2908 checks, 0 failures
  - pc2_tests: PlayerControl 2.1 tests: 233 passed, 0 failed
  - cf_tests: CameraFix offline tests: 456 passed, 0 failed
  - saved_vehicles_tests: saved_vehicles_tests: 94 checks, 0 failures
  - pt_tests: pt_tests: ALL PASS
  - ct_tests: ct_tests: 329 checks, 0 failures
  - dnd_tests: dnd_tests: 1144 checks, 0 failures
  - ra_tests: ra_tests: 311 checks, 0 failures
  - CTest: 8/8 PASS
- Verifier: PASS 147/147 unique native IDs (+ VISE::_SHOW_HINT, VISE::_CREATE_VEHICLE), 61/61 unique anchors + 10/10 CT prologues + 62/62 RA sites + Kerosene vmods sig, PE identity, and forbidden checks (942 checks, 0 failures)
- Preview renderer: exit 0; preview PNGs generated under assets\
- VISE SDK host: init, script ticks, clean shutdown PASS
- ASI size: 1672192 bytes
- ASI SHA-256: 0CD31C748B2C80921DA4929CBDD8547A791BB30498CAA77A58401524A7361B6A
- Banner SHA-256: 8D80603CCB02F393F19D779D155376028A51EFAD339A8BE92917FDD1BCAFA30F

## WIP / DevMode items
- Kerosene 1:1 **Saved Vehicles** (plugins\KuroSavedVehicles\vehicles_saved.ini, 10-200 slots, kit/slot/loose-part restore + Put On This Vehicle) is live on the Home page. **Criminal Profile** and **No Restricted Areas** are commented out while redundant with VISE (code and INI compatibility preserved).
- All DevMode diagnostic trace scanners (Camera Trace observers, Pay 'n' Spray Observer, PhoneTrace V3, Combat + Weapon-Restriction Trace Finder, Unlock Polls, and registration .txt reports) stay strictly dormant with zero hooks/background threads when DevMode = false.
- ZIP SHA-256: 65D889797A66AA9DD4640CBE7C7D74129D522F27780D371AFA82A29D9D33D234
