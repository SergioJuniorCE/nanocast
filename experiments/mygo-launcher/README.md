# NanoCast MyGo — exploratory port

An exploratory rebuild of NanoCast's launcher palette on the
[MyGo](https://github.com/egoist/mygo) framework (`v1.0.0-beta.14`, Go 1.27.3),
in native Go UI (`ui.View`), without a webview. This is a vertical slice, not
a full port of NanoCast: see [Not ported](#not-ported).

![Palette](docs/palette.png)

![Calculator](docs/calculator.png)

*(Headless renders with the test fixture apps; a real run shows installed apps
and their real icons.)*

## What works

- **Background launcher**: single-instance lock, no taskbar button, tray icon
  with Open / Open at Login / Quit, and a floating panel (`Panel`, frameless,
  `VibrancyGlass` acrylic on Windows 11, 16 DIP corners) positioned on the
  display with the pointer, a third of the way down.
- **Global shortcut**: tries `Alt+Space`, then `Ctrl+Alt+Space`, then
  `Alt+Shift+Space`; Escape clears the query, then hides; blur hides; the
  panel is reused rather than recreated.
- **Applications**: listed off the UI thread with `Shell.InstalledApps`,
  icons drawn lazily with `Shell.FileIcon` and cached, launched with
  `Shell.LaunchApp`.
- **Ported search and ranking**:
  - `match.go` is a line-by-line port of NanoCast's `src/match.h`
    (LauncherMatch / Tinycast fuzzy matcher: accent and width folding,
    camel-case humps, word-start scoring, skipped separators, medium
    sensitivity) and carries over `tests/match_test.cpp`'s assertions.
  - `ranking.go` ports `src/ranking.h`'s frecency, recent search terms and
    candidate ordering, persisted as TSV (`%APPDATA%\NanoCast\mygo-explore\ranking.tsv`,
    same format as NanoCast's ranking file), with `tests/ranking_test.cpp`'s
    assertions.
- **Inline calculator**: arithmetic (`+ - * / % ^`, parentheses, unary signs,
  `× ÷ −`); Enter copies the result and hides the panel.
- **Command registry**: built-in commands (Quit, Open Config Folder) with the
  same matching/ranking path as apps, plus an extension point (`command`).
- **Raycast-style palette**: dark theme close to `docs/screenshot-palette.png`,
  section headers, rounded gray selection, hover, keyboard navigation
  (Up/Down/Enter/Escape), dynamic footer action label and keycap.
- **Tests**: `go test ./...` covers the matcher, calculator, ranking, a
  headless view test (`ui.NewTester`) for typing, arrows, Enter, Escape,
  calculator copy, commands, frecency reordering and ranking persistence,
  async icon queue/debounce and apps-cache tests, and `TestAppWiringHeadless`
  running `ready()` on MyGo's fake desktop (`apptest`) for panel
  creation/show/toggle, blur-to-hide, tray and global shortcut registration —
  all with no window on screen. `go tool mygo vet .` is clean.
- **Packaging**: `go tool mygo build` produces `NanoCast MyGo.exe` and an
  NSIS installer (`nanocast-mygo-setup-0.1.0-amd64.exe`) with the icon.

## Measurements (Windows 11 x64, this machine)

| | NanoCast (Win32 + GDI) | NanoCast MyGo (native UI) |
|---|---|---|
| Main executable | 3.2 MB | **12.4 MB** (`go tool mygo build`, stripped; plain `go build` is ~18.9 MB) |
| Installer | MSI | NSIS setup 4.1 MB |
| Idle private memory | **~5 MB** (hidden, icons loaded) | **~106 MB** with hidden panel and apps indexed (`--measure`); ~83 MB hidden with tray + shortcut, no apps loaded |
| Working set | ~5.7 MB | ~131 MB (`--measure`), ~57–71 MB observed without indexed apps |
| Threads / handles | low single digits | 33 threads / 1265 handles (`--measure`) |
| Build (cold deps cached) | CMake/MSVC | ~35 s with `go tool mygo build` |

Framework floor, measured with a minimal native-UI MyGo app built from the
same module:

- no window at all (`App.Run` + `WhenReady`): **46.5 MB private**, 60.5 MB
  working set, 9 threads;
- one 400×300 native window showing `ui.Text("hello")`: **92.9 MB private**,
  70.5 MB working set, 27 threads.

So the ~90–106 MB is MyGo's native GPU renderer (Direct3D 11), runtime and UI
toolkit, not this palette's data structures. `--measure` keeps the panel
hidden and preloads `Shell.InstalledApps` so the figure includes the app
index; it does not open the panel or register hotkeys/tray.

## Performance findings

The first version felt slow in the live app. Tracing the real Windows run and
profiling headlessly isolated the causes:

| What | Measured |
|---|---|
| `filterResults` over 400 apps (headless benchmark) | 0.78 ms empty query, 0.10 ms typed query, 0.55 ms cold cache |
| One `ui.NewTester` frame / keystroke (400 apps) | 5.7 µs / 0.13 ms |
| `Shell.InstalledApps` on this machine (220 apps) | 406–529 ms, on a background goroutine |
| `Shell.FileIcon` on this machine | 6–16 ms typical, 34–120 ms cold / shell items |

The stall was not the search logic or MyGo layout: every visible row (plus two
overscan rows) called `Shell.FileIcon` synchronously on the main thread, so a
query change or scroll queued ~10–12 shell extractions and froze the UI for
**200–330 ms per keystroke**. The first open also waited ~450 ms for
`InstalledApps`, and each subsequent `show()` re-listed apps and snapped the
list back to the top when the refresh arrived. The footer action label was
also stale because its binding read signals with `Peek`.

Fixes:

- **Icons load asynchronously**: rows show a letter avatar immediately, mark
  missing icons as wanted, and a 150 ms debounce queues one worker request per
  app after typing/scrolling pauses. The worker calls `Shell.FileIcon` one at a
  time (MyGo marshals it to the main thread) and swaps the image in when each
  icon arrives. Changing the query drops stale wanted icons.
- **App list disk cache**: `%APPDATA%\NanoCast\mygo-explore\apps.json` seeds
  startup so warm launches show apps on the first frame; `InstalledApps` still
  refreshes silently in the background, without resetting the choice or scroll
  position when the user already has a selection.
- **Selection** resets to the first result only on an actual query change
  (typing clears, Escape clears, a fresh open); a silent refresh keeps the
  chosen row when it still matches.

Headless regression tests cover this: no icon job is queued during a frame
(only after the debounce flush), one job per app with no duplicates, stale
wants are dropped on query change, an arriving bitmap swaps the avatar out,
the apps cache round-trips, and a silent refresh preserves the choice. Run
`go test ./...`, `go tool mygo vet .`, and `go test -run '^$' -bench . .`.

## Not ported

Everything else in NanoCast: extensions (`nanocast-ext.exe` + quickjs-ng),
clipboard history, snippets, quicklinks, notes (RichEdit), emoji picker,
dictionary, calendar, file menu search, window management/layouts/rooms,
window switcher, system commands beyond Quit, quick actions, AI chat/Quick AI,
MCP, dictation, camera, sync, backup/export, Raycast import, onboarding,
settings window, aliases/per-command hotkeys, Ctrl+K action popover, and the
Raycast home sections (Favorites/Recent/Suggestions). The palette also only
implements a single sectioned list, not the two-panel calculator answer card or
extension renderers.

## Assessment

MyGo is a strong fit for the *shape* of a launcher and was fast to work with:
its own launcher example already provides panels, global shortcuts, tray,
installed apps/icons, vibrancy and packaging; typed Go tests with
`ui.NewTester` and offscreen renders via `ui.Render` make the UI testable
without opening a window, and the whole prototype is ~1,600 lines of Go
(~430 more in tests).

The blocker for adopting it for NanoCast as it stands is the memory budget.
NanoCast's identity is ~5 MB idle / 3.2 MB binary; MyGo's native UI floor is
about 20× that (46 MB with no window, ~93 MB with one trivial window,
~106 MB for this palette), and the binary is ~4× larger. MyGo's other option,
a web frontend in WebView2, would add a browser runtime and JavaScript and is
unlikely to be lighter. If the memory goal stays non-negotiable, keep the Core
Win32 + GDI/Slate implementation. If cross-platform reach or rapid UI
development becomes more important than the 5 MB target, MyGo native UI is a
credible foundation for a separate port, with the matcher/ranking/calculator
logic here already portable Go.

## Run, test, build

```powershell
cd experiments\mygo-launcher
go test ./...
go tool mygo vet .
go run .                 # or: go tool mygo dev
go tool mygo build       # build\windows-amd64\NanoCast MyGo.exe + installer
```

Requires Go 1.27+ (the module pins Go 1.27.3; `GOTOOLCHAIN=auto` downloads it
from Go 1.25+). Native UI needs no webview, no Bun and no cgo.

Headless screenshot:

```powershell
$env:SNAP_PATH = "docs\palette.png"; $env:SNAP_QUERY = "" # or "2+2"
go test -run TestRenderSnap .
```

Measure hidden idle memory without showing UI or registering hotkeys:

```powershell
Start-Process "build\windows-amd64\NanoCast MyGo.exe" -ArgumentList "--measure"
```

## Files

- `main.go` — launcher model, results/ranking pipeline, panel/tray/shortcut, tray icon.
- `view.go` — native UI theme and palette view, rows, footer.
- `commands.go` — command registry and SVG icons.
- `match.go` / `match_test.go` — fuzzy matcher port.
- `ranking.go` / `ranking_test.go` — frecency/term ranking port and TSV store.
- `calc.go` / `calc_test.go` — arithmetic evaluator.
- `app_test.go` — headless palette tests with `ui.NewTester`.
- `perf_test.go` — headless tests for async icons, debounce queueing, apps cache and choice preservation.
- `bench_test.go`, `bench_ui_test.go` — headless benchmarks for filtering and Tester frames.
- `apptest_test.go` — headless app-wiring test on MyGo's fake desktop (`apptest`).
- `snap_test.go` — offscreen render when `SNAP_PATH` is set.
- `mygo.json`, `resources/icon.png` — MyGo app config and icon.
