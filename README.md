# Kuro MDRenu

![Kuro MDRenu](assets/b84.png)

Kuro MDRenu is a unified VISE menu and mod base for **Live Action Roleplay**. It combines Criminal Profile, Focus, PlayerControl, No Forced Cam, Tools & Unlocks, and (in `DevMode`) Saved Vehicles in one ASI with one Win98-styled menu, one script tick, and one safety layer.

## Features

- Six default top-level pages (Home, Criminal Profile, Focus, PlayerControl, No Forced Cam, and Tools & Unlocks), plus `Saved Vehicles` when `DevMode = true`.
- Win98 e-girl double-buffered top-left overlay with crisp non-AA fonts, 4x4 Bayer-dithered 16-bit gradients, pink chrome, and a 9-emote rotating Kuro gallery.
- Criminal Profile presets, synced temperament score (-100 to +10) and tier readouts, and per-character profile locks (including Irredeemable condition-3 verification).
- Unlimited and manual Refill Focus with the game's native Focus-enabled check.
- PlayerControl ragdoll and vehicle physics controls, default ON (Hold/Toggle Mouse3, `vise-ctx` priority handoff).
- No Forced Cam v0.2: blocks forced vehicle slow-mo and combat headshot killcams, default OFF. Vehicle suppression also targets a suspected stunt-jump camera in free roam when the game confirms the player is in a vehicle within the last 100 ms. If that check fails, the jump camera plays normally. Mission, cutscene and character-swap protections stay on for this camera even with Story Lock off.
- Saved Vehicles (`DevMode = true`, WIP — paint jobs not yet reliably saved): separate Kuro vehicle garage (`plugins\KuroSavedVehicles\vehicles.json`, completely separate from VISE's garage and game saves) with capture-before-name-prompt, Save/Overwrite/Rename/Delete, and async spawns ahead of you via `VISE::_CREATE_VEHICLE` without teleporting you into the vehicle.
- Tools & Unlocks: direct `L` vehicle Hotwire Bypass, Bank Account Unlock (all 4 official BuckMe checking tiers), **Register Current Car** for street cars, **Register High-End Car** for cars with locked trackers (both use the game's Pay 'n' Spray storage script and respect Story Lock; park Jason's personal car first), and **Do Not Disturb** (live-toggleable incoming-call suppression via official goal context `0x61C1B6BF` with zero binary hooks, keeping phone apps, camera, and outgoing calls working while auto-disengaging on Story Lock). All diagnostic dump/trace scanners (Vehicle Info Dump, Camera Trace observers, Pay 'n' Spray Observer, PhoneTrace V3, Unlock Polls, and registration `.txt` reports) stay completely dormant unless `DevMode = true`.
- Story Lock, default ON, gating Criminal Profile, No Forced Cam, Do Not Disturb, Saved Vehicle spawns, and Unlock/Registration writes during missions, cutscenes, or unknown story state.
- Automatic settings persistence: Jason and Lucia's individual Criminal Profile locks (both default OFF), Unlimited Focus, PlayerControl, No Forced Cam, and Do Not Disturb toggles are saved straight back to `KuroMDRenu.ini` (only the toggled line changes; atomic temp-file replace). Story Lock still boots ON every launch, and DevMode stays a hand-edited INI switch.
- Strict unified `KuroMDRenu.ini`, VISE v0.3.2 / v0.4.0 / v0.5.0 / v0.5.2 / v0.6.0 C ABI 1.1–1.7 compatibility (including `.vise-hot` path resolution and VISE v0.5.x–v0.6.0 native tracer / ABI 1.6 hook / ABI 1.7 log_read capability support), legacy hotkey compatibility, and fail-closed reloads.
- Single-ASI coexistence guards for legacy standalone plugins.

## Install

1. Close the game.
2. Remove standalone `PlayerControl.asi` and `CameraFix.asi` from the VISE `plugins` folder.
3. Copy the release contents into `plugins`:

```text
plugins\
  KuroMDRenu.asi
  KuroMDRenu.ini
  assets\
    kuro-banner.png
    emotes\
      kuro-emote-0.png .. kuro-emote-8.png
```

4. Start the game and press **F6**.

See [INSTALL.txt](INSTALL.txt) and the [User Guide](docs/USER-GUIDE.md) for full instructions.

## Story Lock

Story Lock always boots ON and is never persisted OFF. It blocks only:

- Criminal Profile writes and lock restoration.
- No Forced Cam suppression and director-exit actions.
- Saved Vehicles spawning in `DevMode` (Save, Overwrite, Rename, and Delete remain available because they only touch Kuro's JSON file).
- Tools & Unlocks state writes and Do Not Disturb (Bank Account Unlock, Unlock Workshops, Register Current Car, Register High-End Car, and Do Not Disturb).

PlayerControl is independent. Focus is independent of mission/cutscene Story Lock, but always keeps the native `IS_SPECIAL_ABILITY_ENABLED` guard.

Turn Story Lock OFF from the Home page only for deliberate experimentation. The choice lasts for the current session.

## Controls

- **F6**: open/close the menu.
- **Up/Down**: move.
- **Left/Right**: change profiles or scores.
- **Enter**: apply, toggle, or open.
- **Esc**: return to Home or close from Home.

PlayerControl uses Mouse3, WASD, X/Z, Shift, Ctrl, RMB, Space, Q, and N. Full bindings are in [USER-GUIDE.md](docs/USER-GUIDE.md).

## Build

Requirements: Windows x64, Visual Studio 2022 with C++ tools, CMake 3.21+, and Python 3.

```powershell
.\build.ps1
```

Optional full verification uses a local VISE SDK host, native map, and target executable:

```powershell
$env:VISE_SDK_HOST = 'C:\path\to\vise-sdk-host.exe'
$env:KURO_NATIVE_MAP = 'C:\path\to\natives.1.0.2.1.json'
$env:KURO_TARGET_EXE = 'C:\path\to\target.exe'
.\build.ps1
```

Without those optional paths, the build still runs unit tests, CTest, source/anchor-definition checks, previews, PE checks, and packaging; unavailable live checks are reported as skipped.

See [DEVELOPING.md](docs/DEVELOPING.md) for architecture and extension rules, and [BUILD-REPORT.md](BUILD-REPORT.md) for the latest offline results.

## Documentation

- [User Guide](docs/USER-GUIDE.md)
- [Developer Guide](docs/DEVELOPING.md)
- [Changelog](CHANGELOG.md)
- [Third-Party Notices](THIRD-PARTY.txt)
- [Notice and Credits](NOTICE.md)

## Credits and license

Kuro MDRenu is derived from [Kerosene v0.10.1-alpha](https://github.com/ACDevkit/Kerosene) by ACDevkit and contributors, under the MIT license. The original notice is preserved in [LICENSE-KEROSENE.txt](LICENSE-KEROSENE.txt).

PlayerControl.asi is by **HelixSnake**. The integrated PlayerControl 2.1.1 core, CameraFix, VISE integration, and unified menu/base work are by Chuuni with model-assisted implementation and review. Full credits are in [NOTICE.md](NOTICE.md) and [THIRD-PARTY.txt](THIRD-PARTY.txt).

VISE C ABI headers are by letilav0/VISE under the [MIT License](LICENSE-VISE.txt). Native-name attribution and research credits are listed in [NOTICE.md](NOTICE.md).

Kuro MDRenu is released under the [MIT License](LICENSE).
