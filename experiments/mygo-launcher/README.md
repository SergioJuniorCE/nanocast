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
  dark `#1f1f1f` opaque GDI surface by default with 16 DIP DWM corners and
  shadow; opt-in `--glass` or `NANOCAST_GLASS=1` for `VibrancyGlass` acrylic)
  positioned on the display with the pointer, a third of the way down.
- **Global shortcut**: tries `Alt+Space`, then `Ctrl+Alt+Space`, then
  `Alt+Shift+Space`; Escape clears the query, then hides; blur hides; the
  panel is created lazily when started `--hidden` and reused thereafter.
- **Applications**: listed off the UI thread with `Shell.InstalledApps`
  (coalesced with a 30 s refresh TTL and unchanged-list guard), icons extracted
  on a dedicated Windows STA COM worker thread via `IShellItemImageFactory`
  (zero main-thread marshaling, direct DIB-to-bitmap without PNG round-trip;
  falls back to `Shell.FileIcon` on non-Windows), launched with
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

> Note on Windows memory metrics: PowerShell `PrivateMemorySize64` is **private
> virtual commit** (RAM + pagefile), whereas Task Manager's "Memory" column and
> MyGo's own `internal/idlemem` report **Private Working Set**
> (`PROCESS_MEMORY_COUNTERS_EX2.PrivateWorkingSetSize`), the actual physical
> private RAM resident in memory. Both are reported below.

| Configuration (`NanoCast MyGo.exe`, 220 apps indexed) | Private Commit (`PrivateMemorySize64`) | Private Working Set (Task Manager) | Total Working Set (`WorkingSet64`) | Threads | Handles |
|---|---:|---:|---:|---:|---:|
| NanoCast (Win32 + GDI, reference) | ~5.0 MB | — | ~5.7 MB | low single digits | — |
| **Before** (`--measure`, `VibrancyGlass` + D3D11, default GC) | **91.9 MB** (106 MB peak observed earlier) | **32.6 MB** | **84.2 MB** (131 MB earlier) | **38** | **1416** |
| **After** (`--measure --no-trim`: opaque `#1f1f1f`, `MYGO_GPU=0`, `GOGC=25`, `GOMEMLIMIT=12MiB`) | **59.8 MB** (-35%) | **12.0 MB** (-63%) | **48.5 MB** (-42%) | **23** | **544** |
| **After** (`--measure`, same + 2 s idle hide cache release & WS trim) | **59.7 MB** | **3.8 MB** (-88%) | **11.2 MB** (-87%) | **22** | **543** |
| **After** (`--measure --glass --no-trim`: opt-in `VibrancyGlass` + D3D11) | **86.5 MB** | **27.8 MB** | **73.9 MB** | **38** | **1416** |
| **After** (`--measure --glass`, opt-in acrylic + idle hide trim) | **86.5 MB** | **4.5 MB** | **13.0 MB** | **38** | **1420** |

Binary sizes: **12.5 MB** (`go tool mygo build`, stripped) / **4.1 MB** NSIS
installer (vs 3.2 MB Win32 exe).

### Where the remaining memory floor comes from

Direct `VirtualQuery` + `go tool nm -size` probing on this machine isolates the
exact non-reducible floor:

| Layer | Private Commit | Private Working Set | Total Working Set | Notes |
|---|---:|---:|---:|---|
| Bare Go 1.27 binary (no `mygo` import) | 12.1 MB | 1.5 MB | 6.3 MB | Go runtime initial heap arena (8 MB + 1 MB) + stacks |
| Importing `mygo` + `mygo/ui` (before `App.Run`) | **45.4 MB** | **1.8 MB** | 9.6 MB | **32.00 MB** of the +33.3 MB jump is Go 1.27's static `.bss` symbol `crypto/internal/fips140/drbg.memory` (`33,554,432` bytes), pulled in via `mygo`'s stdlib crypto/net imports. Windows counts `.bss` as private commit even though it uses **0 bytes of physical RAM** (`PrivateWS`). |
| `mygo.App.Run()` with no window (`--hidden` before first open) | 46.7 MB | 3.2 MB (0.6 MB trimmed) | 13.9 MB | Lazy panel creation keeps login-startup idle at this floor until first invoke. |
| + `Shell.InstalledApps()` (220 apps) | 50.1 MB | 5.7 MB (0.6 MB trimmed) | 29.2 MB | Windows COM / Shell32 / AppsFolder DLLs. |
| + Opaque panel (`MYGO_GPU=0`, CPU rasterizer + GDI) | 53.8 MB | 7.5 MB (3.0 MB trimmed) | 27.9 MB | DirectWrite + GDI surface; **no** D3D11 or DirectComposition. |
| + `VibrancyGlass` / `Transparent` / GPU (D3D11 + DirectComposition) | **89.7 MB** | **32.3 MB** | **68.5 MB** | Adds **+36 MB commit**, **+25 MB PrivateWS**, **+40 MB WS**, and **+25 driver threads**. Destroying the window does **not** reclaim this (`79.0 MB` before -> `79.0 MB` after `Destroy`) because GPU driver heaps/DLLs stay mapped for the process lifetime. |

**Honest conclusion on the ~6 MB target**:
- **Virtual private commit (`PrivateMemorySize64`) cannot get near 6 MB** in Go
  1.27 + MyGo: bare Go alone commits 12.1 MB, and Go 1.27's untouched 32 MB FIPS
  DRBG `.bss` sets a hard ~45 MB commit floor before `App.Run()` even starts.
- **Resident physical RAM (`PrivateWorkingSetSize`, Task Manager "Memory")**
  drops from **32.6 MB -> 12.0 MB untrimmed** (2× the 6 MB C++ budget, down from
  5.4×) by defaulting to MyGo's software GDI surface (`MYGO_GPU=0`, opaque
  `#1f1f1f`), and to **3.8 MB** while hidden idle after releasing icon caches
  and trimming the working set (`SetProcessWorkingSetSize(-1, -1)`). Keeping
  `VibrancyGlass` (`--glass`) re-introduces the ~28 MB untrimmed D3D11 floor.

## Performance findings & headless benchmarks

The first version stalled the UI thread for **200–330 ms per keystroke** by
calling `Shell.FileIcon` synchronously per visible row, and even after
debouncing still blocked the main thread for **6–16 ms typical / 34–120 ms
cold** per icon because `mygo.Shell.FileIcon` marshals COM work onto the main
thread via `onMainValue` and round-trips every bitmap through PNG encode +
decode.

Optimizations applied:

- **True background Windows icon extraction** (`icon_windows.go`): a dedicated
  OS thread (`runtime.LockOSThread`) with its own STA COM apartment calls
  `SHCreateItemFromParsingName` -> `IShellItemImageFactory::GetImage` ->
  `GetObjectW` and converts the 32-bit DIB directly into `ui.NewBitmap`, with
  **0 ms main-thread COM blocking** and **no PNG encode/decode**. Stale queued
  icon jobs from superseded queries are skipped via an atomic generation counter,
  per-path icon signals update only the single row whose icon arrived, and a
  single reusable timer replaces per-row `time.AfterFunc` timers.
- **Data-oriented search & ranking** (`match.go`, `ranking.go`, `calc.go`,
  `main.go`):
  - Precomputed, naturally pre-sorted `appIndex` with a compact L1-friendly
    `[]uint64` character-presence bitmask array (rejects non-matching apps in
    one bitwise instruction) and pre-built empty-query results.
  - Pure-ASCII fast paths in `Normalized`, `Text` (packing camel-case humps
    into a `uint64` bitmask with zero slice allocations), `Match`, `alignASCII`
    (with `[64]int` stack DP buffers and an O(N) single-character fast path),
    `naturalCompare` (zero `[]rune` conversion on ASCII), and `calcEval`
    (package-level replacer + immediate ASCII rejection).
  - `slices.SortStableFunc` replacing `sort.SliceStable`, precomputed command
    `SearchText`, and O(N) empty-query ranking when frecency visits exist (only
    sorting visited items with `Frecency > 1`).
- **Coalesced app refreshes & idle cleanup**: `load()` coalesces overlapping
  `Shell.InstalledApps()` calls, skips redundant refreshes within 30 s, skips
  disk/signal writes when the app list is unchanged, and releases cached icon
  bitmaps + scratch slices after hiding idle.

### Headless benchmarks (AMD Ryzen 5 5600X, 400 synthetic apps, `CGO_ENABLED=0 go test -run '^$' -bench . -benchmem .`)

| Benchmark | Before | After | Speedup | Alloc change |
|---|---:|---:|---:|---|
| `BenchmarkFilterEmpty` (400 apps, no visits) | 1,041,906 ns/op | **16.7 ns/op** | **~62,500×** (returns pre-built immutable slice) | 428 -> 0 allocs |
| `BenchmarkFilterEmptyWithVisits` (400 apps, 10 visited) | *(same path: ~1,042 µs)* | **28,948 ns/op** | **~36×** (fresh ranked slice) | 428 -> 1 alloc |
| `BenchmarkFilterTyping` (`"vsc"`, 400 apps) | 116,111 ns/op | **5,961 ns/op** | **19.5×** | 443 -> 1 alloc |
| `BenchmarkFilterFirstChar` (`"s"`, cold fold of 400 apps) | 632,348 ns/op | **111,687 ns/op** | **5.7×** | 1815 -> 403 allocs |
| `BenchmarkNaturalCompare` | 274.8 ns/op | **46.0 ns/op** | **6.0×** | 0 -> 0 allocs |
| `BenchmarkTesterFrame` (MyGo `ui.NewTester` idle frame) | 6,032 ns/op | **5,644 ns/op** | **1.07×** (framework floor) | 0 -> 0 allocs |
| `BenchmarkTesterType` (10-char typing sequence, 400 apps) | 151,021 ns/op | **27,980 ns/op** | **5.4×** | 450 -> 7 allocs |
| `BenchmarkStartupFromCache` (400 apps JSON + ranking TSV + index) | — | **809 µs/op** | — | 1246 allocs |
| `BenchmarkCalcEvalReject` (`"visual studio code"`) | — | **5.9 ns/op** | — | 0 allocs |
| `BenchmarkCalcEvalMatch` (`"((2+3)*(4-1))^2"`) | — | **522 ns/op** | — | 1 alloc |
| `BenchmarkBackgroundIconExtract` (`notepad.exe`, 20 px, warm STA) | — | **1.14 ms/op** (off main thread) | — | 16 allocs |
| Real `shell:AppsFolder` icons (15 apps, warm, main-thread block) | 2.30 ms/icon (34.6 ms batch, 6–120 ms cold) | **0 ms main-thread COM** (~2.06 ms/icon off-thread) | **>200×** less UI-thread stall | zero PNG round-trip |
| Real `Shell.InstalledApps` (220 apps, Windows COM) | 406–529 ms | **~393 ms** (OS COM floor; skipped for 30 s when warm) | ~1× per fresh scan, avoided on repeat opens | — |

Honest assessment of the **100× speedup** goal:
- **Achieved (>100×)** on empty-query reopen/Escape (`BenchmarkFilterEmpty`:
  1.04 ms -> 16.7 ns via pre-sorted immutable base list) and on **main-thread
  stall from icon extraction** (moving `IShellItemImageFactory` off the UI
  thread cuts UI-thread blocking from 2.3–120 ms/icon to ~0.01 ms `storeIcon`).
- **Not 100× (hard floors)** on active fuzzy-filter + sort (`BenchmarkFilterTyping`
  reached **19.5×** at 5.96 µs / 1 alloc; further gains hit Go's slice allocation
  + 400-element scan floor), cold folding (`5.7×`, dominated by allocating 400
  lowercased strings), `BenchmarkTesterType` (`5.4×`, now dominated ~22 µs by
  MyGo's reactive/list diffing rather than our 6 µs filter), `BenchmarkTesterFrame`
  (already 5.6 µs inside MyGo), and cold `Shell.InstalledApps` (~393 ms inside
  Windows' `FOLDERID_AppsFolder` COM enumeration).

Headless regression tests cover async icon queueing/debouncing, stale-job
skipping, idle cache release, real Windows background STA icon extraction,
apps-cache round-trip, silent-refresh choice preservation, fuzzy matching edge
cases, natural collation, and full app wiring on `apptest`. Run
`CGO_ENABLED=0 go test ./...`, `go tool mygo vet .`, and
`CGO_ENABLED=0 go test -run '^$' -bench . -benchmem .`.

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

The blocker for adopting it for NanoCast as it stands is the memory budget and
binary size, though the gap is narrower in physical RAM than virtual commit
first suggested:

- **Physical RAM (Private Working Set)**: defaulting to MyGo's software GDI
  surface (`MYGO_GPU=0`, opaque `#1f1f1f`) brings the indexed hidden panel down
  from **32.6 MB -> 12.0 MB untrimmed** (and **3.8 MB** after idle hide trim),
  compared to ~5–6 MB for Win32 + GDI. Opting into `--glass` (`VibrancyGlass`)
  jumps back to **27.8 MB untrimmed** because D3D11 + DirectComposition stay
  resident for the process lifetime.
- **Virtual private commit (`PrivateMemorySize64`)**: floored at **~45 MB**
  before `App.Run()` due to Go 1.27's untouched 32 MB `crypto/internal/fips140/drbg.memory`
  `.bss` plus ~12 MB Go runtime arena commit (**59.8 MB** for this palette on
  GDI, **86.5 MB** with `--glass`).
- **Binary size**: **12.5 MB** stripped vs 3.2 MB Win32.

If a strict ~5–6 MB untrimmed/commit budget and 3 MB binary stay
non-negotiable, keep the Core Win32 + GDI/Slate implementation. If
cross-platform reach or rapid UI development becomes more important, MyGo
native UI on the software GDI path is responsive (6 µs typing filter, 0 ms
main-thread icon stalls) and far leaner than its GPU/acrylic default, with the
matcher/ranking/calculator logic here already portable Go.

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
Start-Process "build\windows-amd64\NanoCast MyGo.exe" -ArgumentList "--measure --no-trim"
Start-Process "build\windows-amd64\NanoCast MyGo.exe" -ArgumentList "--measure --glass --no-trim"
```

## Files

- `main.go` — launcher model, pre-indexed results/ranking pipeline, lazy panel/tray/shortcut, idle cache release.
- `icon_windows.go` / `icon_other.go` / `icon_windows_test.go` — background STA COM shell icon extraction on Windows (direct DIB-to-bitmap, zero main-thread blocking) and cross-platform fallback.
- `memory_windows.go` / `memory_other.go` — Win32 idle working-set trim helper.
- `view.go` — native UI theme and palette view, rows, footer.
- `commands.go` — command registry (precomputed search texts) and SVG icons.
- `match.go` / `match_test.go` — fuzzy matcher port with ASCII/bitmask fast paths.
- `ranking.go` / `ranking_test.go` — frecency/term ranking port, zero-alloc ASCII natural collation, TSV store.
- `calc.go` / `calc_test.go` — arithmetic evaluator.
- `app_test.go` — headless palette tests with `ui.NewTester`.
- `perf_test.go` — headless tests for async icons, debounce queueing, stale-job skipping, idle release, apps cache and choice preservation.
- `bench_test.go`, `bench_ui_test.go` — headless benchmarks for filtering, startup cache load, calculator, natural compare, and Tester frames.
- `apptest_test.go` — headless app-wiring test on MyGo's fake desktop (`apptest`).
- `snap_test.go` — offscreen render when `SNAP_PATH` is set.
- `mygo.json`, `resources/icon.png` — MyGo app config and icon.
