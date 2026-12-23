# NanoCast for Windows

[![CI](https://github.com/SergioJuniorCE/nanocast/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/SergioJuniorCE/nanocast/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/SergioJuniorCE/nanocast?color=brightgreen)](https://github.com/SergioJuniorCE/nanocast/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/SergioJuniorCE/nanocast/total)](https://github.com/SergioJuniorCE/nanocast/releases)
[![Windows 10 | 11 x64](https://img.shields.io/badge/Windows-10%20%7C%2011%20x64-0078D4?logo=windows11&logoColor=white)](#install)
[![Blood + Win32](https://img.shields.io/badge/Blood%20%2B%20Win32-no%20webview-2b2b2b)](https://github.com/anomalyco/blood)
[![Idle memory](https://img.shields.io/badge/idle-~5%20MB%20private-3fb950)](#memory)
[![License: AGPL-3.0](https://img.shields.io/badge/license-AGPL--3.0-blue)](LICENSE)

A native launcher for Windows 10/11, written in
[Blood](https://github.com/anomalyco/blood) on plain Win32 and GDI (no
webview). It is an independent, unofficial Windows port of
[Tinycast](https://github.com/abue-ammar/tinycast), the native macOS launcher.

## Features

- **Alt+Space** opens the palette (falls back to Ctrl+Alt+Space). Remap it,
  or add per-command hotkeys, in Settings.
- Installed apps (Win32 and Store) with real icons, Tinycast's fuzzy matcher,
  frecency ranking, aliases, favorites and a home screen with Favorites,
  Recent and Suggestions.
- Inline calculator: arithmetic, units, dates, time zones and currency (ECB
  rates).
- "Use … with" fallback rows: Quick AI, snippets, file search, quicklinks.
- **Ctrl+K** action menu on every row; **Ctrl+Shift+Enter** runs an app as
  administrator; **Tab** opens Quick AI.
- Built-in tools: clipboard history, snippets with keyword expansion, notes,
  emoji, dictionary, calendar, file search, menu search, window management
  and layouts, system commands, quicklinks and custom commands, weather,
  AI chat with MCP servers, quick actions, dictation and camera.
- Raycast extension support, Raycast import, backup/restore, folder sync and
  update checks.
- A Settings window, a first-run onboarding wizard and a tray icon.

Settings live in `%APPDATA%\NanoCast\settings.ini`. After editing it by hand,
pick **Reload settings** from the tray menu.

## Install

Get the latest release from the [Releases page](https://github.com/SergioJuniorCE/nanocast/releases):

- **MSI** (recommended): installs for you only, in
  `%LOCALAPPDATA%\Programs\NanoCast`, and replaces any earlier NanoCast there.
- **ZIP**: extract it anywhere writable and run `nanocast.exe`.

Settings, notes, clipboard history and snippets from the earlier C++ and Go
versions stay in `%APPDATA%\NanoCast` and keep working. If you updated a
portable 0.4.0 copy from inside the app, extract the ZIP over its folder once:
0.4.0 replaces only `nanocast.exe`, not `nanocast-ext.exe`.

The `nightly` prerelease is rebuilt from `main` every day it changes.

## Memory

On Windows 11 the app uses about 5 MB of private memory after it starts, 7 to
8 MB with the palette open. Extensions, icons and dictation run in separate
processes that end with their work.

## Build and test

Blood 0.0.19 is released for Linux and macOS, not yet for Windows, so the
Windows programs are built in two steps: Blood writes them as LLVM IR on
Linux, then Clang compiles and links them on Windows.
`.github/workflows/build.yml` does both, then packages the MSI and ZIP.

On Linux:

```sh
tools/install-blood.sh ~/blood && export PATH=~/blood:$PATH
cd blood
blood test . && blood test windows && blood test extension
export BLOOD_CPU=generic   # without it the programs need AVX2
blood build nanocast.windows.main --emit-ir --target x86_64-pc-windows-msvc -o ../build/ir/app
blood build nanocast.extension.main --emit-ir --target x86_64-pc-windows-msvc -o ../build/ir/ext
```

On Windows, with Clang, the MSVC C++ build tools and a Windows SDK, and
`build\ir` copied over:

```powershell
.\blood\windows\build.ps1 -Ir build\ir   # build\nanocast.exe, build\nanocast-ext.exe
.\res\make-dictionary.ps1                # build\dictionary.bin
```

If you have a Blood compiler for Windows on `PATH`, leave out `-Ir`.
`.\dev-update.ps1` then builds this checkout and replaces the installed app
with it; the `-dev.<sha>` version keeps release updates from replacing it.

There is also a small GTK 4 launcher for Linux: `blood build
nanocast.linux.main -o nanocast` in `blood/`, with `libgtk-4-dev` installed.

To release, push a `v*` tag. `tools/set-version.ps1` sets the version that
nightlies are numbered from.

## Layout

| Folder | What is in it |
|---|---|
| `blood/` | Platform-independent parts, each with its tests: search, calculator, notes, sync, backup |
| `blood/windows/` | The Windows app |
| `blood/extension/` | `nanocast-ext.exe`, which runs Raycast extensions in [QuickJS-ng](https://github.com/quickjs-ng/quickjs) (MIT) |
| `blood/linux/` | The Linux launcher |
| `res/` | Icon, version, and the dictionary builder |
| `installer/` | The MSI, code signing and winget manifests |
| `tools/` | Generators for the emoji, time zone and case-folding tables |

Release files are signed only if the repository secrets `SIGN_PFX_BASE64` and
`SIGN_PFX_PASSWORD` are set. The winget manifests describe 0.4.0; the first
MSI release has to be submitted by hand, because the installer type changed.

## Credits

WordNet 3.1 © Princeton University ([license](res/WORDNET-LICENSE.txt)),
[GeoNames](https://www.geonames.org/) (CC BY 4.0), the IANA time zone database,
Unicode CLDR, and the European Central Bank's reference rates.

## License

AGPL-3.0, the same license as Tinycast. See [LICENSE](LICENSE).
