# Kuro MDRenu v0.2.1 build report (main 9af417c — PR #29 Register Current Car Promoted Out of DevMode)

- Configuration: x64 Release, MSVC /W4 /WX /utf-8, static CRT (/MT)
- VISE: v0.6.0/v0.6.2 (C ABI 1.7, backward-compatible with v0.5.2 ABI 1.6, v0.5.0 ABI 1.5, v0.4.0/v0.3.2 ABI 1.1); PE PASS exports=['vise_plugin_init', 'vise_plugin_shutdown'] imports=['GDI32.dll', 'KERNEL32.dll', 'USER32.dll', 'gdiplus.dll']
- Unit & integration tests:
  - kuro_tests: 1402 checks, 0 failures
  - pc2_tests: PlayerControl 2.1 tests: 233 passed, 0 failed
  - cf_tests: CameraFix offline tests: 369 passed, 0 failed
  - CTest: 3/3 PASS (2,004 assertions total)
- Verifier: PASS 104/104 unique native IDs (+ VISE::_SHOW_HINT), 56/56 unique anchors (424/424 zero-env, 587/587 full-env)
- VISE SDK hosts: 5/5 PASS (v0.6.0 ABI 1.7, v0.5.2 ABI 1.6, v0.5.0 ABI 1.5, v0.4.0 ABI 1.1, v0.3.2 ABI 1.1)
- ASI size: 1115136 bytes
- ASI SHA-256: F298122F628834A84568DD03424064BA450DBBD2820F14329480B54D49580768
- Banner SHA-256: 8D80603CCB02F393F19D779D155376028A51EFAD339A8BE92917FDD1BCAFA30F

## Highlights in PR #29 (9af417c)
- Promoted `Register Current Car` (live-verified Game PnS `Method_155` script-VM path) out of DevMode into standard `Tools & Unlocks` (gated by Story Lock; writes diagnostic `KuroVehicleReg_GamePns_*.txt` automatically when `DevMode = true` or on any refusal/failure).
- Added asynchronous `StrippingTracker` polling so removable street trackers clear cleanly on a single press before `Method_155` runs.
- Split `High-end locked tracker` (`0xBCD8A25F`/`0x6CFDDD3E`) refusal labels/toasts from `Protected story vehicle`.
- Kept `Register Car - Forced (Exp)` inside `DevMode = true` for continued direct-engine work.

## Runtime-unverified / WIP items
- Live early-save (2% save) and non-DevMode `Register Current Car` plus single-press async tracker removal verification.
- Experimental DevMode `Register Car - Forced (Exp)` overhaul.
- Live mission-flag gating during an active story mission transition and Criminal Profile sync/lock round-trip across save reloads.
- Live FrameGen / DWM flicker elimination, Win98 overlay presentation, and multi-monitor/DPI placement in-game.
