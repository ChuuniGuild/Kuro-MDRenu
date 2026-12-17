# Kuro MDRenu

![Kuro MDRenu](assets/b84.png)

Kuro MDRenu is a unified VISE menu and mod base for **Live Action Roleplay**. It combines Criminal Profile, Focus, PlayerControl, No Forced Cam, and Tools & Unlocks in one ASI with one Win98-styled menu, one script tick, and one safety layer.

> **Source branch status (v0.2.1 WIP):** `main` contains the latest build-from-source v0.2.1 code (including the Win98 e-girl UI overhaul, No Forced Cam v0.2, Bank Account Unlock, Hotwire Bypass, promoted Register Current Car via the game's Pay 'n' Spray storage script, and synced Criminal Profile pickers). A tagged release is intentionally held while early-save and forced-path testing continue.

## Features

- Six pages: Home, Criminal Profile, Focus, PlayerControl, No Forced Cam, and Tools & Unlocks.
- Win98 e-girl double-buffered top-left overlay with crisp non-AA fonts, 4x4 Bayer-dithered 16-bit gradients, pink chrome, and a 9-emote rotating Kuro gallery.
- Criminal Profile presets, synced temperament score (-100 to +10) and tier readouts, and per-character profile locks (including Irredeemable condition-3 verification).
- Unlimited and manual Refill Focus with the game's native Focus-enabled check.
- PlayerControl ragdoll and vehicle physics controls, default ON (Hold/Toggle Mouse3, `vise-ctx` priority handoff).
- No Forced Cam v0.2: blocks forced vehicle slow-mo and combat headshot killcams, default OFF.
- Tools & Unlocks: direct `L` vehicle Hotwire Bypass, Bank Account Unlock (all 4 official BuckMe checking tiers), **Register Current Car** (claims your current street car as a personal vehicle via the game's own Pay 'n' Spray script, gated by Story Lock), plus opt-in `DevMode = true` diagnostics (VISE v0.6.0/v0.6.2 Vehicle Info Dump, read-only Pay 'n' Spray Observer, and experimental Forced Car Registration).
- Story Lock, default ON, gating Criminal Profile, No Forced Cam, and Unlock writes during missions, cutscenes, or unknown story state.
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
- Tools & Unlocks state writes (Bank Account Unlock, Unlock Workshops, Register Current Car, and DevMode experimental Forced Car Registration).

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
