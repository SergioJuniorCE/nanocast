# Roadmap: NanoCast parity on Windows

Goal: everything a Raycast user reaches for daily, at a fraction of Raycast's memory. Upstream
[Tinycast](https://github.com/abue-ammar/tinycast) is the reference for behavior, and its
`Tinycast/Features/*/Model/` code is ported where it is pure logic. The UI is rewritten in Win32 + GDI.

## Rules every feature follows

1. **Memory budget.** Idle with every Phase 1 feature on: **at most 8 MB private** (measured: about 4.9–5 MB cold idle; about 5.5 MB after the palette has loaded icons and hidden, now that shell icons come from a short-lived helper process).
   Measure before and after every feature and put the numbers in its commit.
2. **Nothing heavy stays resident.** A feature that needs more than about 1 MB loads when it is used and
   frees that memory when its screen closes. Runtimes (JavaScript, AI clients, speech models) run in a
   child process, or are created for one command and then destroyed. Shell icon extraction (`--icon-helper`)
   runs in a short-lived child too, so its ~5.4 MB of shell/XAML DLLs never stay in the launcher process.
3. **Use what Windows already has** (Windows Search, DPAPI, UI Automation, `shell:AppsFolder`) instead of
   keeping a copy of it in memory.
4. **Port, don't redesign.** Logic is translated from upstream line by line, with tests. Behavior changes
   only where Windows differs.
5. **Your data stays on your machine.** Use the network only when a feature needs it (currency rates,
   AI, updates), and only once you turn that feature on.

Effort is shown as **S** (a day or less), **M** (a few days) or **L** (a week or more). The "Upstream"
column is the size of the Swift feature folder, as a rough guide to the work.

## Done

| Feature | Notes |
|---|---|
| Launcher | Win32 and Store apps, icons, per-monitor DPI, tray icon, single instance |
| Fuzzy matching | `LauncherMatch` port; transliteration (CJK) not ported |
| Usage ranking | `LauncherRankingStore` + `LauncherOrder` port |
| Start at login | HKCU Run key; respects the Startup page in Settings |
| Settings file + hotkey | `settings.ini`, reloaded from the tray menu |
| Calculator | Arithmetic, units, dates, durations, time zones (Windows time zone data) and currency (ECB daily rates over WinHTTP, cached) |
| Clipboard history | Text, images (encrypted PNG on disk), files and pins; honors privacy flags; pastes into the previous app |
| Phase 0 | Screens, scrolling list, command registry, Ctrl+K actions, per-command hotkeys, aliases, favorites, icon, release workflow |
| Window management | Halves, quarters, thirds, maximize, center, reasonable size, next/previous display, restore |
| Snippets | `snippets.ini`, placeholders, `{cursor}`; keyword expansion off by default; skipped in password fields (Win32 and UI Automation) |
| System commands | Lock, sleep, hibernate, shut down, restart, sign out, empty Recycle Bin, show desktop, volume, mute, dark mode, display off |
| Quicklinks and custom commands | `[Quicklinks]` and `[Commands]` with a typed argument; a scripts folder |
| File search | Windows Search index, queried on a background thread |
| Window switcher | Alt+Tab rules, close and minimize from Ctrl+K |
| Emoji picker | Static table in the exe (monochrome under GDI) |
| Deeplinks | `nanocast://commands/...`, `open?query=`, `apps/...`; links cannot run `[Commands]` |
| Uninstall app | Ctrl+K: the app's uninstaller, or Settings for Store apps |
| Notes | Floating RichEdit window with Markdown styled in place; `%APPDATA%\NanoCast\notes\*.md`; `msftedit.dll` loaded only while open; formatting bar, find bar (Ctrl+F), rename (Ctrl+Shift+R), drawn bullets and checkboxes |
| Raycast import | `.rayconfig` (scrypt + AES-256-GCM via BCrypt): quicklinks, snippets, aliases, hotkeys, clipboard |
| Backup / export | Upstream `.tinycast` format, audited against upstream Swift coders (quicklink dates as reference-date numbers, ISO-8601 manifest/clipboard/learning, lowercase `.md` notes, `MTM` `S` and `T` timespecs); current files copied to `backups\<timestamp>` before a restore |
| Updates | Opt-in hands-off updates: check GitHub Releases (twice a day), SHA-256 verified, staged in the background, installed on quit (MSI) or next launch (portable) |
| Menu search | UI Automation walk of the front app's menu bar |
| Calendar | My Schedule and Join Next Meeting; Windows appointment store, Outlook COM fallback |
| Dictionary | WordNet 3.1 (10.9 MB `dictionary.bin`, all single-word lemmas, plural and verb forms resolve to the lemma, generated at build), memory-mapped only while Define Word is open |
| Window layouts | Save and restore window arrangements across displays |
| Rooms | Saved sets of windows with Auto, Focus, Stack, Columns, Grid, Custom and As Arranged layouts; entering moves them to the current display, hides other apps, parks extra windows off-screen with a disk ledger and restores everything on quit or next launch; Switch Room, Create Room, Previous/Tidy commands, Tab cycles layouts, and rooms are launcher entries with hotkeys and aliases |
| Raycast extensions | quickjs-ng in a separate `nanocast-ext.exe` per command; List, Detail (markdown), Form (multi-line TextArea, Ctrl+Enter submits), Grid (tiles, 2D arrow keys, `aspectRatio`/`fit`/`inset`), navigation, ActionPanel, toast, clipboard, LocalStorage, stored preferences, `fetch`, timers, PNG/JPEG icons. Real store-extension headless pass against Lorem Ipsum, UUID Generator, Password Generator, Emoji Search, Hacker News, Unsplash and Search npm: React hooks/context/class components/jsx-runtime, Node/Web shims (`URL`, `Buffer`, `crypto` via BCrypt, `path`, `os`, `util`, `events`, `stream`, read-only `fs` restricted to extension/support folders, `http`/`https` over WinHTTP), `Cache`, `List`/`Grid.Dropdown`, `EmptyView`, `Action.Push`, `OAuth.PKCEClient` token stubs, uncontrolled Form fields; helper memory cap 128 MB. `[Extensions] enabled=1` |
| AI chat + Quick AI | OpenAI-compatible and Anthropic streaming over WinHTTP; keys encrypted with DPAPI; chat window; "Ask Quick AI" row; tool calling with MCP tools, approved per call. `[AI] enabled=1` |
| Fallback commands | `Use "<query>" with...` section after root search results: Ask Quick AI when AI is on, Search Snippets, Search Files and argument quicklinks in fixed order; `[Fallbacks] items=` overrides |
| Quick actions | Fix Grammar, Rewrite, Translate, Summarize through AI; case changes locally; result in a floating Replace/Copy panel. `[QuickActions] enabled=1` |
| MCP | stdio and Streamable HTTP client, `mcp.json`; MCP Servers screen lists tools. `[MCP] enabled=1` |
| Dictation | Windows speech recognition in a `nanocast.exe --dictation-helper` child process; floating indicator, pasted into the previous app. `[Dictation] enabled=1`; `tests/smoke-dictation.ps1` drives the helper pipe headlessly (live recognition still needs a microphone) |
| Camera | Media Foundation preview; full-resolution photo to clipboard and `Pictures\NanoCast`. `[Camera] enabled=1` |
| Sync | One `.tinycast` file per machine in a synced folder (OneDrive, Dropbox); `syncEnabled`, `syncFolder`; tombstones for deletions (90-day expiry; pinned clips sync too) and a folder-change watcher with a 10 min fallback poll |
| Clipboard extras | Ctrl+1–0 for pinned items; image thumbnails |
| Window sizes and script output | `[WindowSizes]` presets as commands; `!` custom commands show their output in the palette |
| Settings window | Sidebar with General, Hotkeys, Features, AI, Advanced; toggles, keycap hotkey fields; aliases and quicklinks editors; API key prompt |
| Design | Raycast-like palette with an acrylic backdrop (`[Appearance] blur`): section headers, rounded selection, footer with actions, icons for every row, Favorites/Recent/Suggestions home, Raycast-style Ctrl+K popover (icons, groups, keycaps, search), empty and loading states, calculator answer card, hotkey keycaps on rows, Tab to Quick AI; secondary windows share `ui.h` controls |
| Headless UI renders | `nanocast.exe --snap out.png` paints the palette offscreen (no window, tray icon or hotkeys; skips the single-instance mutex so it runs beside a live instance) from named scenes (`--list-scenes`: home, apps, calculator, fallback, actions) or `--query`, with `--tree out.json` row/popover layout + state JSON, `--dpi`/`--scale`, `--settle`, `--select`; `--actions` paints the Ctrl+K popover offscreen; solid background (no blur). `--script` replay deferred |
| Slate | Header-only Win32 + GDI UI toolkit extracted to [SergioJuniorCE/slate](https://github.com/SergioJuniorCE/slate): theme, canvas + owner-drawn controls, grid tiles, grid/list layout math, offscreen `shot.h` PNG/BMP and `elements.h` tree JSON; vendored in `slate/`, standalone demo in `examples/slate-demo/`, synced from Slate with `tools/sync-slate.ps1` (`-Check` for drift) |
| Performance | Icons load off the UI thread through a short-lived `nanocast.exe --icon-helper` child (spawned on demand, exits when the batch drains or the palette hides; shell/XAML DLLs never load in the launcher), so hidden idle stays ~5.3 MB private after use instead of ~9.5–9.9 MB; per-keystroke date, unit, notes, clipboard and emoji search made 3–4000x faster; caches, buffers and COM DLLs released on hide. `tools/memory-soak.ps1` (shows on screen) cycles the palette 25 times: no per-cycle leak before the helper split (cold hidden idle 4.9 MB, peak 10.1 MB, +0.38 MB drift, flat GDI/USER handles, clipboard blobs and helper count) |
| Installer and releases | Per-user WiX MSI, winget manifests (`SergioJuniorCE.NanoCast`), `v*` tag releases with zip + MSI + SHA-256, daily `nightly` prerelease |
| Onboarding | Fresh-profile first-run wizard in a Slate window: welcome, import from Raycast (reuses the existing flow), launcher shortcut capture + Try it and Launch at login; inline hotkey conflicts, marker file `onboarded`, reopen from tray or Settings > General; headless scenes `onboarding-*` |

## Phase 1: daily-driver parity

Done (see above). Left over: color emoji (DirectWrite), skipped until it fits in 0.5 MB idle.

## Phase 2: the rest of Tinycast's everyday set

Done (see above). Left over:

| Feature | Windows approach | Effort |
|---|---|---|
| **Follow-ups** | Confirm on a real Mac that Tinycast reads a Windows `.tinycast` export (format audited against upstream Swift and covered by tests). | S |

## Phase 3: heavy features, each behind its own switch

Done (see above), each off by default. Left over:

| Feature | Windows approach | Effort |
|---|---|---|
| **Extensions follow-ups** | OAuth browser sign-in, `confirmAlert` modal dialogs, launch arguments, remote SVG/data image icons, binary/streaming `http`, native macOS actions (fail cleanly today); on-screen check of real store extensions | M |
| **Follow-ups** | Quick actions panel and camera on real hardware; live dictation with a microphone and speech recognition enabled | S |

## Not planned

- **Apple Shortcuts.** No Windows equivalent worth wiring; custom commands and Power Automate Desktop
  flows (run as a custom command) cover the need.
- **iCloud sync as such.** See Sync above.
- **Anything upstream lists in `docs/not-planned.md`** for the same reasons: input-method edge cases,
  extra settings for their own sake, imports from other launchers besides Raycast v2.
- **A UI framework or runtime in the main process.** That is the reason this port exists.

## Suggested next

1. Try everything on a real desktop: paste targets, keyword expansion, Ctrl+K menus, notes, menu search, calendar, backup, AI with a real key and MCP tools, dictation, camera, sync between two PCs, the MSI install/upgrade/uninstall.
2. [v0.2.1](https://github.com/SergioJuniorCE/nanocast/releases/tag/v0.2.1) is out (zip + MSI): headless UI renders, the store-extension compatibility pass, and Slate extraction. `installer/winget/` targets `SergioJuniorCE.NanoCast` v0.2.1 and the first submission is [winget-pkgs#507642](https://github.com/microsoft/winget-pkgs/pull/507642) (waiting on the CLA). Next: add a code-signing certificate through the optional `SIGN_PFX_BASE64` / `SIGN_PFX_PASSWORD` secrets in `release.yml` (SmartScreen warns on unsigned downloads).
3. See real store extensions on screen: install Lorem Ipsum, UUID Generator, Password Generator, Emoji Search, Hacker News, Unsplash or Search npm into `%APPDATA%\NanoCast\extensions` (all render and act headlessly; visuals, toasts and dropdowns still need eyes).
4. Re-run `tools/memory-soak.ps1` when the PC is idle to confirm 25 cycles after the icon-helper split (a single-cycle check already showed 5.36 MB private with the palette open, 5.34 MB after hiding, and no helper left running; the soak itself shows on screen).
