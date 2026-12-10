# Kuro MDRenu

![Kuro MDRenu](assets/b84.png)

Kuro MDRenu is a unified VISE menu and mod base for **Live Action Roleplay**. It combines Criminal Profile, Focus, PlayerControl, and cinematic-camera controls in one ASI with one menu, one script tick, and one safety layer.

## Features

- Five pages: Home, Criminal Profile, Focus, PlayerControl, and CameraFix.
- Criminal Profile presets, exact temperament score, and per-character profile locks.
- Unlimited and manual Refill Focus with the game's native Focus-enabled check.
- PlayerControl ragdoll and vehicle physics controls, default ON.
- CameraFix cinematic vehicle/director suppression, default OFF (broken sometimes, investigating).
- Story Lock, default ON, gating only Criminal Profile and CameraFix during missions, cutscenes, or unknown story state.
- Double-buffered top-left overlay with generation-based repainting.
- Strict unified `KuroMDRenu.ini`, legacy hotkey compatibility, and fail-closed reloads.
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
```

4. Start the game and press **F6**.

See [INSTALL.txt](INSTALL.txt) and the [User Guide](docs/USER-GUIDE.md) for full instructions.

## Story Lock

Story Lock always boots ON and is never persisted OFF. It blocks only:

- Criminal Profile writes and lock restoration.
- CameraFix suppression and director-exit actions.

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
