# NanoCast for Windows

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
go test ./...
go tool mygo vet .
go run .                 # or: go tool mygo dev
go tool mygo build       # build\windows-amd64\NanoCast.exe + NSIS installer
```

Headless screenshot:

```powershell
$env:SNAP_PATH = "docs\palette.png"; $env:SNAP_QUERY = "" # or "2+2"
go test -run TestRenderSnap .
```

## Layout

The app is one `main` package at the repo root. Each feature registers itself
through `registerFeature` in `features.go` (commands, result rows, screens,
tray items). Shared settings access is in `settings.go`. `cmd/nanocast-ext`
is the Raycast extension helper and `tools/` holds the data generators.

## License

AGPL-3.0, the same license as Tinycast. See [LICENSE](LICENSE).
