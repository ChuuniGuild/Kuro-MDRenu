# Changelog

## Unreleased

- Changed defaults to menu key F6, PlayerControl enabled, and vehicle force type 1 with base/vertical 1.25/2.0.
- Documented the merged-only vehicleForceType 0 oddity; no force-handler code change.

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
