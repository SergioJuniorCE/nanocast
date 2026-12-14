# Roadmap: Tinycast parity on Windows

Goal: everything a Raycast user reaches for daily, at a fraction of Raycast's memory. Upstream
[Tinycast](https://github.com/abue-ammar/tinycast) is the reference for behavior, and its
`Tinycast/Features/*/Model/` code is ported where it is pure logic. The UI is rewritten in Win32 + GDI.

## Rules every feature follows

1. **Memory budget.** Idle with every Phase 1 feature on: **at most 8 MB private** (today: about 5.5 MB).
   Measure before and after every feature and put the numbers in its commit.
2. **Nothing heavy stays resident.** A feature that needs more than about 1 MB loads when it is used and
   frees that memory when its screen closes. Runtimes (JavaScript, AI clients, speech models) run in a
   child process, or are created for one command and then destroyed.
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
| Calculator (arithmetic) | Upstream's arithmetic core; units, currency and dates not yet ported |
| Clipboard history (text) | Encrypted store; honors privacy flags; pastes into the previous app |

## Phase 0: groundwork (do first, since most features need it)

| Item | Why | Effort |
|---|---|---|
| **Command registry** | Turns built-in commands into launcher rows with ranking, so a feature doesn't need its own `kXxxRow` constant like Clipboard History has today | M |
| **Screens** | Generalizes today's Apps/Clipboard modes: a stack of screens, each with its own search, rows, Enter action and Esc to go back | M |
| **Scrolling list** | Today the list stops at 8 rows. History, files and emoji need more | S |
| **Actions menu (Ctrl+K)** | Upstream's second actions per row: copy path, run as admin, open the file location, pin, delete | M |
| **Per-command hotkeys** | `[Hotkeys]` section in `settings.ini`, using `hotkey.h` as is | S |
| **Aliases and favorites** | Upstream's launcher has both. `LauncherOrder` already has room for the alias rules | S |
| **App icon resource** | Replace the stock tray icon; an `.rc` file | S |
| **Release build** | Version resource, GitHub release with a zip, optional signing | S |

## Phase 1: daily-driver parity

In the order a Raycast switcher misses them.

| Feature | Upstream | Windows approach | Memory note | Effort |
|---|---|---|---|---|
| **Window management** | 9.3k | `SetWindowPos` on the foreground window with monitor work areas; port the 39 commands (halves, thirds, quarters, maximize, center, move to display) and custom sizes. DPI-aware, and handles the invisible resize borders `DwmGetWindowAttribute` reports | Stateless | L |
| **Snippets** | 4.0k | Markdown files under `%APPDATA%\Tinycast\snippets`; insert via the clipboard and Ctrl+V (`useClip` already does this). Keyword expansion needs a low-level keyboard hook, which is off by default and stops recording in password fields (secure-input check) | Hook adds ~0; snippets loaded on demand | L |
| **System commands** | 1.1k | Lock, sleep, restart, shut down, sign out, empty Recycle Bin, toggle dark mode, volume and mute, eject. All are one Win32 or Shell call each | None | S |
| **Quicklinks** | 2.6k | URL templates with `{query}`, `{clipboard}` and date placeholders, opened with `ShellExecute`; stored in a `.ini` or `.tsv` file | Tiny | M |
| **File search** | 3.8k | **Windows Search index** (`ISearchFolderItemFactory` / OLE DB `SystemIndex`), not upstream's own crawler: that would mean keeping a filename index in memory. Optional Everything SDK when installed | Queried per keystroke, nothing kept | M |
| **Window switcher** | 0.6k | `EnumWindows` + `DwmGetWindowAttribute(CLOAKED)` filter, ranked by the matcher; activate with `SetForegroundWindow` | Snapshot per open | S |
| **Custom commands** | 2.7k | A name and a command line, run through `CreateProcess`, with an optional "show output" screen | Tiny | M |
| **Clipboard: images, files, pins** | rest of 4.5k | `CF_DIB` saved as PNG through WIC, `CF_HDROP` paths, pinned entries, Ctrl+1–0 for pins; thumbnails decoded only for visible rows | Images on disk, never in RAM | M |
| **Calculator: units and dates** | rest of 10.3k | Port `CalcUnits`, `CalcUnitCatalog`, `CalcDateTime`, `CalcTimeZone` (Windows time zones through ICU in `icu.dll`) | Tables are static data | L |
| **Calculator: currency** | 0.6k | Daily rates over WinHTTP, cached on disk; off until a currency is typed | One HTTP fetch a day | S |
| **Emoji picker** | 3.5k | Port the catalog and keyword packs; grid screen; frequently used first | Catalog loaded on open, freed on close | M |
| **Deeplinks** | 0.8k | Register a `tinycast://` URL protocol in HKCU; route to commands and screens | None | S |
| **Uninstall app** | 1.4k | Ctrl+K action that runs the app's `UninstallString` (registry) or the `Remove-AppxPackage` equivalent for Store apps; leftover-file cleanup is optional and asks first | None | M |

## Phase 2: the rest of Tinycast's everyday set

| Feature | Upstream | Windows approach | Effort |
|---|---|---|---|
| **Notes** | 5.9k | Floating Markdown editor. A RichEdit control (`msftedit.dll`) styled to show the Markdown in place; files in `%APPDATA%\Tinycast\notes` | L |
| **Raycast import** | 0.1k + 3.2k backup | Read `.rayconfig` (scrypt + AES-256-GCM through BCrypt) for quicklinks, snippets, aliases, hotkeys and clipboard history. This is the best on-ramp for Raycast switchers | M |
| **Backup / export** | 3.2k | One `.tinycast` file per upstream format, so a backup moves between Mac and Windows | M |
| **Updates** | 1.2k | Check GitHub Releases at most twice a day (opt-in); download, verify, swap on next launch | M |
| **Menu search** | 0.9k | UI Automation walk of the front app's menu bar. Works for Win32 and WinForms apps; many modern apps have no menu bar | M |
| **Calendar** | 2.7k | `Windows.ApplicationModel.Appointments` through C++/WinRT without the projection headers (raw ABI), or Outlook COM if present; join card for the next meeting | L |
| **Dictionary** | 0.8k | Windows has no offline dictionary; ship a small WordNet subset or skip | M |
| **Window layouts and rooms** | in 9.3k | Saved arrangements of apps on displays; builds on window management | M |

## Phase 3: heavy features, each behind its own switch

These are where memory goes, so each must run in its own process or be created per use, and be
measured against the budget before it ships.

| Feature | Upstream | Windows approach | Effort |
|---|---|---|---|
| **Raycast extensions** | 14.8k | QuickJS (~1 MB), one runtime per command, destroyed on close; a React reconciler shim renders `List`, `Detail`, `Form`, `Grid` and `ActionPanel` into native screens; `@raycast/api` shims for storage, clipboard, toast, preferences, `fetch` (WinHTTP). The largest item; needs Phase 0 screens and Actions menu first | L+ |
| **AI chat + Quick AI** | 23.3k | Providers over WinHTTP with streaming; chat screen with Markdown rendering; keys stored with DPAPI. Off by default | L+ |
| **Quick actions** | 2.3k | Fix grammar, rewrite, summarize the selection (copied with Ctrl+C, restored afterwards); Translate without AI | M |
| **MCP** | 3.0k | MCP servers over stdio or HTTP, tools offered to AI chat | L |
| **Dictation** | 3.0k | Local speech recognition in a child process (whisper.cpp or Windows' own `Windows.Media.SpeechRecognition`); text sent through the snippet paste path | L |
| **Camera** | 0.5k | Media Foundation preview window; copy a photo | M |
| **Sync** | 2.2k | Upstream uses iCloud. A Windows equivalent would be a synced folder (OneDrive or Dropbox) holding the backup file | M |

## Not planned

- **Apple Shortcuts.** No Windows equivalent worth wiring; custom commands and Power Automate Desktop
  flows (run as a custom command) cover the need.
- **iCloud sync as such.** See Sync above.
- **Anything upstream lists in `docs/not-planned.md`** for the same reasons: input-method edge cases,
  extra settings for their own sake, imports from other launchers besides Raycast v2.
- **A UI framework or runtime in the main process.** That is the reason this port exists.

## Suggested next five

1. Phase 0: screens, scrolling list, command registry. Everything after builds on them.
2. Window management.
3. Snippets, including keyword expansion.
4. System commands and the window switcher, which are small and used every day.
5. File search through the Windows Search index.
