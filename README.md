<div align="center">

<img src="docs/icon.png" width="96" alt="NanoCast for Windows">

# NanoCast for Windows

**A native, low-memory launcher for Windows 10/11 — Raycast's workflow with a plain C++ Win32 + GDI core.**

[![Windows 10 | 11 x64](https://img.shields.io/badge/Windows-10%20%7C%2011%20x64-0078D4?logo=windows11&logoColor=white)](#install)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&logoColor=white)](#build-from-source)
[![Win32 + GDI](https://img.shields.io/badge/Win32%20%2B%20GDI-no%20runtime-2b2b2b)](#how-it-stays-small)
[![Idle memory](https://img.shields.io/badge/idle-~5%20MB%20private-3fb950)](#how-it-stays-small)
[![License: AGPL-3.0](https://img.shields.io/badge/license-AGPL--3.0-blue)](LICENSE)
[![Release](https://img.shields.io/badge/release-v0.3.1-brightgreen)](https://github.com/SergioJuniorCE/nanocast/releases/tag/v0.3.1)

</div>

<p align="center">
  <img src="docs/screenshot-palette.png" width="680" alt="NanoCast palette searching for settings with blurred desktop behind it">
</p>

NanoCast for Windows is an independent, unofficial Windows port of [Tinycast](https://github.com/abue-ammar/tinycast), the native macOS launcher. It follows upstream's behavior and ports its pure logic, with the interface rewritten in Win32 + GDI. The goal is simple: the speed and workflow of Raycast, at a fraction of the memory.

| | |
|---|---|
| **~5 MB** private memory at idle | **~5.4 MB** with the palette open and icons loaded |
| **3.2 MB** main executable | **No** Electron, no .NET, no JS runtime in the launcher process |
| **50** built-in C++ test programs | **AGPL-3.0**, same license as Tinycast |

An [experimental Linux launcher](#linux-preview) is also available from source. The features and memory measurements below describe Windows.

## Highlights

### Launcher and search

- **Alt+Space** opens the palette (falls back to Ctrl+Alt+Space if another app holds it; remap it in settings). To use **Win** alone, focus **Launcher hotkey** in Settings, tap either Windows key and save. While NanoCast runs, this replaces Start on a solo tap. Win+E and other combinations still work. Ctrl+Esc opens Start.
- **First-run onboarding**: a fresh profile opens a native setup wizard (Welcome → Import from Raycast → launcher shortcut + Launch at login); existing installs are not interrupted, and it can be reopened from the tray or Settings > General.
- Every installed app, Win32 and Store, with real icons, usage-based ranking, aliases, favorites, per-command hotkeys and custom app deeplinks.
- Tinycast's fuzzy matcher ported line by line (`LauncherMatch`): camel-case humps, alignment scoring and a medium-sensitivity filter.
- Type **`weather`** or **`clima`** to see current conditions and press Enter to copy them; append a city (`clima ensenada`, `weather in new york`) for that location. [wttr.in](https://wttr.in/) estimates your location from your public IP when no city is given, so a VPN can change the city shown. Results use Windows regional units and are cached in memory for 10 minutes.
- **Calculator** inline: arithmetic, units, dates and durations, time zones, and currency conversion with ECB daily reference rates.
- **Use "…" with…** fallback rows under results: Ask Quick AI, Search Snippets, Search Files, and argument quicklinks.

### Built-in tools

- **Clipboard History** — text, images, files and pins, with privacy-flag support and pasted straight into the previous app. Long text is stored as encrypted blobs on disk; only a short preview stays in memory.
- **Snippets** — `snippets.ini` with placeholders (`{clipboard}`, `{date}`, `{time}`, `{uuid}`, `{cursor}`…), optional keyword expansion in other apps that skips password fields.
- **Notes** — floating RichEdit window with Markdown styled in place, formatting and find bars, saved as `%APPDATA%\NanoCast\notes\*.md`.
- **Emoji picker**, **Dictionary** (WordNet 3.1, memory-mapped only while open), **Calendar** (My Schedule and Join Next Meeting), **File search** (Windows Search index), **Menu search** (UI Automation walk of the front app's menu bar).

### Raycast-style interface

- Dark acrylic backdrop (`[Appearance] blur=1` by default, opaque fallback where transparency is off or high contrast is on), denser 38 px rows, section headers and rounded selection.
- Logo, search hint, `Quick AI  Tab` cue, a footer whose action label follows the selected row (`Open Application`, `Copy Answer`…), and keycaps for per-command hotkeys.
- **Ctrl+K action popover** with the item's name, icons, groups, divider lines, keycaps and a "Search for actions…" box.
- Two-panel **calculator answer card**, empty/loading states, and a home screen with Favorites, Recent and Suggestions.

### Window management and system

- Snap windows to halves, quarters and thirds; maximize, center, reasonable size, next/previous display, restore.
- **Window layouts** saved and restored across displays, and **Rooms**: saved sets of windows with Auto, Focus, Stack, Columns, Grid, Custom and As Arranged layouts, plus switching, tidy and restore on quit or next launch.
- Window switcher with Alt+Tab rules, close/minimize actions, and system commands: lock, sleep, hibernate, shut down, restart, sign out, empty Recycle Bin, show desktop, volume, mute, dark mode, display off.

### Automation and extensibility

- **Raycast extensions** via an on-demand `nanocast-ext.exe` helper (quickjs-ng, one process per command): List, Detail (Markdown), Form (with multi-line `TextArea`), Grid (tiles with 2D arrow keys, `aspectRatio`/`fit`/`inset` props, images, emoji icons), ActionPanel, navigation, toast, clipboard, LocalStorage, stored preferences, `fetch`, timers, PNG/JPEG icons. A headless compatibility pass covers real store extensions (Lorem Ipsum, UUID Generator, Password Generator, Emoji Search, Hacker News, Unsplash, Search npm) with Node/Web shims, `Cache`, dropdowns, `EmptyView`, `Action.Push` and React class components and hooks; OAuth sign-in, confirmation dialogs, launch arguments, remote image icons and native macOS actions fail cleanly for now.
- **Quicklinks** (`{query}`, `{clipboard}`, `{date}` placeholders), **custom commands** (`!` captures stdout/stderr into the palette), and a `scripts` folder.
- **Deeplinks** (`nanocast://commands/...`, `open?query=`, `apps/...`), app uninstall from Ctrl+K, and `.rayconfig` import (quicklinks, snippets, aliases, hotkeys, clipboard).
- **Backup / export** in upstream's `.tinycast` format, with automatic snapshots before a restore, and **Sync** through OneDrive/Dropbox-style folders with per-machine files and deletion tombstones.

### AI, optional and local-first

Each is off by default and behind its own switch:

| Feature | Enable with | What it does |
|---|---|---|
| **Quick AI / AI chat** | `[AI] enabled=1` | OpenAI-compatible or Anthropic streaming over WinHTTP; keys encrypted with Windows DPAPI; chat window, tool calling with MCP tools approved per call |
| **Quick actions** | `[QuickActions] enabled=1` | Fix Grammar, Rewrite, Translate, Summarize through AI; case changes locally; Replace/Copy result panel |
| **MCP** | `[MCP] enabled=1` | stdio and Streamable HTTP MCP client (`mcp.json`); servers start only when needed |
| **Dictation** | `[Dictation] enabled=1` | Windows speech recognition in a `--dictation-helper` child process; floating indicator; text pasted into the previous app |
| **Camera** | `[Camera] enabled=1` | Media Foundation preview; full-resolution photo to clipboard and `Pictures\NanoCast` |

In **Settings → Features → Dictation**, search for a language by native name, English name or code. If its speech pack is missing, choose **Install** and approve the Windows administrator prompt. Windows Update downloads the pack and its dependencies. Closing Settings leaves the installation running. Select **OK** to save your dictation language.

<p align="center">
  <img src="docs/screenshot-actions.png" width="520" alt="Ctrl+K action popover over the palette">
  <img src="docs/screenshot-calculator.png" width="520" alt="Two-panel calculator answer card">
</p>

## Install

Requires **Windows 10 or 11, x64**. Grab the latest release from the [Releases page](https://github.com/SergioJuniorCE/nanocast/releases):

| Download | Notes |
|---|---|
| [`nanocast-v0.3.1-x64.msi`](https://github.com/SergioJuniorCE/nanocast/releases/download/v0.3.1/nanocast-v0.3.1-x64.msi) | **Recommended.** Per-user install to `%LOCALAPPDATA%\Programs\NanoCast`, no elevation. Adds Start Menu entry and cleans up its "start at login" value on uninstall. |
| [`nanocast-v0.3.1-x64.zip`](https://github.com/SergioJuniorCE/nanocast/releases/download/v0.3.1/nanocast-v0.3.1-x64.zip) | Portable. Extract anywhere writable and run `nanocast.exe`. |

**Upgrading a portable copy from v0.3.0 or earlier?** Quit NanoCast and extract the full v0.3.1 ZIP over your portable folder once, even if the launcher already updated. Earlier updaters could leave the old extension helper in place. Starting with v0.3.1, the updater replaces both executables together.

Each asset has a matching `.sha256` file. NanoCast lives in the tray: left-click opens the palette, right-click opens its menu (Reload settings, Check for Updates, Open settings.ini, Start at login, Quit). A rolling `nightly` prerelease is rebuilt from `main`; stable installs never receive prereleases.

**Updates.** Pick **Check for Updates** in the tray or the palette at any time. For hands-off updates, set `checkUpdates=1` in `[General]` (opt-in, off by default): NanoCast checks GitHub Releases at startup and at most twice a day, downloads and SHA-256-verifies a newer stable release in the background, and installs it when NanoCast quits (MSI) or on next launch (portable zip), with a tray notification when it is ready.

### winget

Manifests live in `installer/winget/` for the package ID `SergioJuniorCE.NanoCast`, updated to v0.2.1 with the release URL and SHA-256. The first submission is open as [winget-pkgs#507642](https://github.com/microsoft/winget-pkgs/pull/507642) (waiting on the CLA). Later releases update it with:

```
wingetcreate submit installer/winget/
```

Once the package is accepted, add a `WINGET_TOKEN` repository secret (a GitHub token with `public_repo` scope); later release tags then run `wingetcreate update --submit` automatically.

### Code signing

Release binaries are unsigned unless the repository secrets `SIGN_PFX_BASE64` (base64 of a `.pfx`) and `SIGN_PFX_PASSWORD` are set; the release workflow then signs `nanocast.exe`, `nanocast-ext.exe` and the MSI with Authenticode before publishing (`installer/sign.ps1`). Without a certificate, Windows SmartScreen may warn on first download.

## Configuration

Everything lives in `%APPDATA%\NanoCast\`. On first run NanoCast writes a commented `settings.ini` template; edit it from the tray (**Open settings.ini**) or use the **NanoCast Settings** window (General, Hotkeys, Features, AI, Advanced), which preserves comments and unknown keys. **Reload settings** applies changes without restarting.

| Section | Keys | Purpose |
|---|---|---|
| `[General]` | `hotkey`, `clipboardHotkey`, `uninstallKey`, `clipboardHistory`, `snippetKeywords`, `confirmSystemCommands`, `checkUpdates`, `windowGap`, `syncEnabled`, `syncFolder` | Launcher hotkeys, clipboard, updates, sync and behavior |
| `[Appearance]` | `blur` | Acrylic backdrop behind the palette (`1` default, `0` opaque) |
| `[Calculator]` | `currency` | ECB currency conversion (off with `0`) |
| `[Extensions]` `[QuickActions]` `[Camera]` `[MCP]` `[Dictation]` | `enabled` (plus `language` for dictation, `tools.<server>=1` for MCP) | Optional features, each off by default |
| `[AI]` | `enabled`, `provider`, `model`, `baseUrl` | AI provider (keys are stored separately, encrypted with DPAPI) |
| `[Hotkeys]` `[Aliases]` `[Favorites]` | `hotkey=target`, `alias=target`, `1=App` | Global hotkeys, short names, empty-search order |
| `[Quicklinks]` `[Commands]` `[Fallbacks]` `[WindowSizes]` | `Name=value` | Links, custom commands/scripts, fallback rows, saved window sizes |

`mcp.json` (Claude Desktop's `mcpServers` format) configures MCP servers, and `snippets.ini` holds snippets.

## How it stays small

Memory is the reason this project exists, so the roadmap sets rules every feature follows:

1. **Idle budget:** at most **8 MB private** with every daily-driver feature enabled (measured: about 5 MB cold and about 5.5 MB after the palette has loaded icons and hidden).
2. **Nothing heavy stays resident.** Shell icon extraction runs in an on-demand `nanocast.exe --icon-helper` child that exits once the icons are loaded or the palette hides, so its ~5.4 MB of shell DLLs never stay in the launcher; extension JavaScript runs in a throwaway helper process; `dictionary.bin` is memory-mapped only while Define Word is open; `msftedit.dll` loads only while Notes is open; images decode only for the visible view.
3. **Use what Windows already has:** Windows Search for files, DPAPI for keys, UI Automation for menu search, `shell:AppsFolder` for apps, Media Foundation for the camera, SAPI for dictation.
4. **Icons, decoded images, COM/WIC libraries, heap blocks, and temporary buffers are released when the palette hides**, so a long session does not grow.
5. **Long clipboard text** lives in encrypted blobs on disk with only a ~256-character preview in memory.
6. **Your data stays on your machine.** The network is used only when a feature needs it (weather, currency rates, AI, updates, dictation, sync to your own folder) and optional features stay off until you turn them on.

## Build from source

### Linux preview

The GTK4 launcher searches installed desktop applications by display name using NanoCast's fuzzy matcher. Type to filter, use Up and Down to select, then press Enter or click to launch. Escape closes the palette. Each new process reads the current application list through GIO.

On Debian 13 or Ubuntu 24.04, run these commands from the repository root.

```sh
sudo apt install build-essential cmake pkg-config libgtk-4-dev librsvg2-common
cmake -S . -B build/linux -DCMAKE_BUILD_TYPE=Release
cmake --build build/linux -j2
ctest --test-dir build/linux --output-on-failure
cmake --install build/linux --prefix "$HOME/.local"
"$HOME/.local/bin/nanocast"
```

For keyboard access, bind the absolute path to the installed binary in your desktop's custom shortcut settings. The preview exits after launch or dismissal. Clipboard history, extensions, window management and other Windows tools are outside this first release.

### Windows

Needs **Visual Studio 2022** with the *Desktop development with C++* workload. No package manager, UI toolkit, or SDK downloads are required beyond the vendored QuickJS-ng sources in `third_party/quickjs`.

```cmd
build.bat
build\nanocast.exe
```

`build.bat` compiles the extension helper and `nanocast.exe`, then builds and runs all 50 assert-based test programs under `tests/`. It also generates `build\dictionary.bin` once from pinned WordNet 3.1 files (downloaded to `%TEMP%` and SHA-256 verified; see `res\make-dictionary.ps1`). Quit the app from its tray icon.

```
src/          one header per feature (pure logic + small Win32 layer), main.cpp is the palette
slate/        Slate: Win32 + GDI controls and GTK4 palette (https://github.com/SergioJuniorCE/slate), synced by tools/sync-slate.ps1
examples/     slate-demo, a standalone Slate demo (own build.bat, headless --snap/--tree/--self-test)
tests/        an assert-based test program for each feature, run by build.bat
res/          icons, manifests, generator scripts (icon, emoji table, dictionary, version.h)
installer/    WiX per-user MSI (installer/NanoCast.wxs, build-msi.ps1) + winget manifests
third_party/  quickjs-ng (MIT), used only by nanocast-ext.exe
docs/         README screenshots
.github/      release.yml (v* tags → zip + MSI + checksums) and daily.yml (nightly prerelease)
ROADMAP.md    feature parity matrix, rules and what remains
```

### Headless UI renders

`nanocast.exe` can paint the palette offscreen into a PNG and dump its layout as JSON, with no window, tray icon, or hotkeys — it skips the single-instance mutex, so it works while NanoCast is already running. (Added in v0.2.1.)

```cmd
nanocast.exe --list-scenes
nanocast.exe --scene apps --snap palette.png --tree palette.json --settle
nanocast.exe --query "10 km to miles" --snap calc.png --scale 1.5
```

Scenes: `home`, `apps`, `calculator`, `fallback`, `actions`, plus `onboarding-welcome`, `onboarding-import`, `onboarding-shortcut` and `onboarding-shortcut-taken` (the setup wizard pages). Flags: `--snap`, `--tree`, `--scene`, `--query`, `--actions`, `--select`, `--dpi`/`--scale`, `--settle`. Renders use the solid palette background (the acrylic blur is a desktop compositing effect), and `--actions` paints the popover offscreen. `--script` input replay is not implemented yet.

## Credits and license

NanoCast for Windows is an independent fork, **not affiliated with or endorsed by the Tinycast project**. It is licensed under **AGPL-3.0**, the same license as [Tinycast](https://github.com/abue-ammar/tinycast), because features and logic are ported from it.

- Upstream: [abue-ammar/tinycast](https://github.com/abue-ammar/tinycast) — architecture, models and pure logic ports; [Raycast](https://www.raycast.com) for the API and interface this follows.
- [QuickJS-ng](https://github.com/quickjs-ng/quickjs) (MIT) — JavaScript runtime for the extension helper.
- WordNet 3.1, © Princeton University — dictionary data under the [WordNet license](res/WORDNET-LICENSE.txt).
- European Central Bank — daily reference currency rates.
- [GeoNames](https://www.geonames.org/) (CC BY 4.0) — city and time zone data for `hora <city>`.
- [IANA time zone database](https://www.iana.org/time-zones) (public domain) and [Unicode CLDR](https://cldr.unicode.org/) — time zone identifiers and Windows time zone mappings.
