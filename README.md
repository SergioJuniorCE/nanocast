# NanoCast for Windows

[![CI](https://github.com/SergioJuniorCE/nanocast/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/SergioJuniorCE/nanocast/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/SergioJuniorCE/nanocast?color=brightgreen)](https://github.com/SergioJuniorCE/nanocast/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/SergioJuniorCE/nanocast/total)](https://github.com/SergioJuniorCE/nanocast/releases)
[![Windows 10 | 11 x64](https://img.shields.io/badge/Windows-10%20%7C%2011%20x64-0078D4?logo=windows11&logoColor=white)](#build-and-test)
[![Go 1.27](https://img.shields.io/badge/Go-1.27-00ADD8?logo=go&logoColor=white)](go.mod)
[![MyGo + Win32](https://img.shields.io/badge/MyGo%20%2B%20Win32-no%20webview%20%7C%20no%20cgo-2b2b2b)](https://github.com/egoist/mygo)
[![Idle memory](https://img.shields.io/badge/idle-~4%20MB%20private-3fb950)](#memory)
[![License: AGPL-3.0](https://img.shields.io/badge/license-AGPL--3.0-blue)](LICENSE)

A native launcher for Windows 10/11, written in Go with the
[MyGo](https://github.com/egoist/mygo) native UI framework (no webview, no
cgo). It is an independent, unofficial Windows port of
[Tinycast](https://github.com/abue-ammar/tinycast), the native macOS launcher.

![Palette](docs/palette.png)

![Calculator](docs/calculator.png)

*(Headless renders with test fixture apps; a real run shows your installed
apps and their icons.)*

## Features

- **Alt+Space** opens the palette (falls back to Ctrl+Alt+Space). Remap it,
  or add per-command hotkeys, in Settings.
- Installed apps (Win32 and Store) with real icons, Tinycast's fuzzy matcher,
  frecency ranking, aliases, favorites and a home screen with Favorites,
  Recent and Suggestions.
- Inline calculator: arithmetic, units, dates, time zones and currency (ECB
  rates).
- "Use … with" fallback rows: Quick AI, snippets, file search, quicklinks.
- **Ctrl+K** action menu on every row; **Tab** opens Quick AI.
- Built-in tools: clipboard history, snippets with keyword expansion, notes,
  emoji, dictionary, calendar, file search, menu search, window management
  and layouts, system commands, quicklinks and custom commands, weather,
  AI chat with MCP servers, quick actions, dictation and camera.
- Raycast extension support, Raycast import, backup/restore, folder sync and
  update checks.
- A Settings window, a first-run onboarding wizard and a tray icon.

Settings live in `%APPDATA%\NanoCast\settings.ini`. After editing it by hand,
pick **Reload settings** from the tray menu.

## Memory

The panel draws an opaque GDI surface by default (`--glass` turns on acrylic)
and releases its caches two seconds after it hides. On a Windows 11 x64
machine with 220 apps, the private working set is about 4 MB at idle. Run
`NanoCast.exe --measure` to start hidden, with no hotkeys, for measuring.

## Build and test

Requires Go 1.27+ (the module pins 1.27.3; `GOTOOLCHAIN=auto` fetches it).

```powershell
go generate ./...        # dictionary data and the extension helper
go test -count=1 ./...   # headless tests and fresh screenshots
go tool mygo vet .
go tool mygo build       # build\windows-amd64\NanoCast.exe + NSIS installer
```

### Local dev channel

Run `.\dev-update.ps1` to build this checkout and replace the installed app.

`dev-update.ps1` stamps the build `-dev.<sha>` so GitHub release updates never
replace it; rerun the script after pulling or switching branches. It can also
register itself with Task Scheduler to track the current branch's upstream:

```powershell
.\dev-update.ps1 -InstallTask   # hourly while logged on; -Minutes 30 to change
.\dev-update.ps1 -RemoveTask
```

Unchanged clean checkouts are skipped without restarting the app; dirty trees
still rebuild. If `go`/`git` are not on the scheduler's PATH use their full
paths.

### Headless screenshots

Tests use MyGo's fake desktop. The palette and onboarding tests save PNGs
in `build/screenshots/`. To refresh just those images, bypass the Go test cache.

```powershell
go test -count=1 -run '^(TestRenderSnap|TestOnboardingScenesRender)$' ./cmd/nanocast
```

Set `SNAP_QUERY` to try a search such as `2+2` or `SNAP_ACTIONS=1` to open
the action menu in the render. `SNAP_PATH` overrides the palette PNG path
and `ONBOARDING_SNAP_DIR` overrides the onboarding folder. Relative paths
start in `cmd/nanocast`.

For an interactive session, `go run ./cmd/nanocast` or `go tool mygo dev`
opens the real app.

## Layout

The launcher lives in `cmd/nanocast`, one `main` package: each feature
registers itself through `registerFeature` in `features.go` (commands, result
rows, screens, tray items), and shared settings access is in `settings.go`.
`cmd/nanocast-ext` is the Raycast extension helper, `internal/` holds the
extension protocol, fuzzy matcher and LZFSE decoder, and `tools/` holds the
data generators. `resources/` and `docs/` stay at the project root for
`mygo.json`.

## License

AGPL-3.0, the same license as Tinycast. See [LICENSE](LICENSE).
