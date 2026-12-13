# Changelog

## v0.2.1 (WIP — source build)

- Overhauled the menu UI to a Win98 e-girl aesthetic with crisp non-AA fonts, 4x4 Bayer-dithered 16-bit gradients, pink chrome, a 9-emote rotating Kuro banner gallery, and a DevMode-only late-90s tester ad banner.
- Synced Criminal Profile and Score (-100..+10) pickers on initial read and apply, added explicit tier-band readouts and live-vs-staged clarity, and fixed Irredeemable condition-3 readback verification and lock restoration.
- Upgraded CameraFix to **No Forced Cam v0.2** (renamed UI/docs with legacy `[CameraFix]` INI compatibility) using SM3 `ContextUpdate` gating for forced vehicle slow-mo and combat headshot killcams, plus on-foot exit guards.
- Added **Tools & Unlocks** page: direct `L` vehicle Hotwire Bypass with a compact bottom-center overlay notification pill, and cleanroom Bank Account Unlock covering all four official BuckMe checking tiers (Standard..Black).
- Added opt-in `DevMode = true` tooling: -10s..+10s rolling camera auto-grabber, read-only Dump Vehicle Info, and experimental Register Current Car (`slotid_vehicle_0` + trunk/mods; still undergoing live testing prior to tagged release).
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
