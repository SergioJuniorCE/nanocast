> [!IMPORTANT]
> **Archived:** NanoCast is no longer needed now that we have [Switchblade](https://anoma.ly/switchblade/) ([GitHub](https://github.com/anomalyco/switchblade)), a fast, tiny, open-source cross-platform launcher written in [Blood](https://github.com/anomalyco/blood).

<div align="center">

<img src="docs/icon.png" width="96" alt="">

# NanoCast

**Alt+Space. Type. Gone.**

A native launcher for Windows, written in [Blood](https://github.com/anomalyco/blood) on plain Win32. About 5 MB of memory when idle.

[![CI](https://github.com/SergioJuniorCE/nanocast/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/SergioJuniorCE/nanocast/actions/workflows/ci.yml)
[![Nightly](https://img.shields.io/badge/download-nightly-d3213c)](https://github.com/SergioJuniorCE/nanocast/releases/tag/nightly)
[![Downloads](https://img.shields.io/github/downloads/SergioJuniorCE/nanocast/total?color=17191d)](https://github.com/SergioJuniorCE/nanocast/releases)
[![Windows 10 | 11 x64](https://img.shields.io/badge/Windows-10%20%7C%2011%20x64-17191d)](#install)
[![Idle memory](https://img.shields.io/badge/idle-~5%20MB-d3213c)](#memory)
[![License: AGPL-3.0](https://img.shields.io/badge/license-AGPL--3.0-17191d)](LICENSE)

<img src="docs/hero.png" width="880" alt="Two NanoCast palettes: one converts 120 km to miles, the other searches for window layout commands">

</div>

An independent, unofficial Windows port of [Tinycast](https://github.com/abue-ammar/tinycast), the native macOS launcher. No Electron, no webview.

## Why it slaps

- **Finds it before you finish typing.** Desktop and Store apps with real icons, fuzzy matching, aliases, favorites, and ranking that learns what you use.
- **Does the math.** Arithmetic, units, dates, time zones and currency, right in the search box.
- **Remembers for you.** Clipboard history, notes, and snippets that expand as you type.
- **Moves your windows.** Window management, saved layouts and menu search.
- **Runs Raycast extensions.** It can import your Raycast data too.
- **Talks to AI.** Chat with MCP servers, Quick AI and quick actions.
- **And the rest.** Emoji, dictionary, calendar, file search, weather, dictation, camera, system commands, quicklinks and custom commands.
- **Yours to move.** Backup and restore, folder sync, and remappable hotkeys.

## Keys

| Keys | Action |
| --- | --- |
| <kbd>Alt</kbd>+<kbd>Space</kbd> | Open the palette. Falls back to <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>Space</kbd> if another app has it |
| <kbd>Enter</kbd> | Run the selected row |
| <kbd>Ctrl</kbd>+<kbd>K</kbd> | Show every action for the row |
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>Enter</kbd> | Run an app as administrator |
| <kbd>Tab</kbd> | Open Quick AI |

Change the shortcut, or give any command its own, in Settings. Settings live in
`%APPDATA%\NanoCast\settings.ini`. After editing it by hand, pick **Reload
settings** from the tray menu.

## Install

The Blood version is in the **[nightly build](https://github.com/SergioJuniorCE/nanocast/releases/tag/nightly)**, rebuilt from `main` every day it changes:

- **MSI** (recommended): installs for you only, in
  `%LOCALAPPDATA%\Programs\NanoCast`, and replaces any earlier NanoCast there.
- **ZIP**: extract it anywhere writable and run `nanocast.exe`.

> [!NOTE]
> The [latest stable release](https://github.com/SergioJuniorCE/nanocast/releases/latest), 0.4.0, is still the older Go version.

Settings, notes, clipboard history and snippets from the earlier C++ and Go
versions stay in `%APPDATA%\NanoCast` and keep working. If you updated a
portable 0.4.0 copy from inside the app, extract the ZIP over its folder once:
0.4.0 replaces only `nanocast.exe`, not `nanocast-ext.exe`.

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

---

<div align="center">

**More in Blood** 🩸

[Bloodshot](https://github.com/SergioJuniorCE/Bloodshot) screenshots · [BloodSB](https://github.com/SergioJuniorCE/BloodSB) status bar · [NanoCast](https://github.com/SergioJuniorCE/nanocast) launcher · [blood-qt](https://github.com/SergioJuniorCE/blood-qt) Qt Quick bindings

</div>
