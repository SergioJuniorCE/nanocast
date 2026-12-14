# Roadmap: Tinycast parity on Windows

Goal: everything a Raycast user reaches for daily, at a fraction of Raycast's memory. Upstream
[Tinycast](https://github.com/abue-ammar/tinycast) is the reference for behavior, and its
`Tinycast/Features/*/Model/` code is ported where it is pure logic. The UI is rewritten in Win32 + GDI.

## Rules every feature follows

1. **Memory budget.** Idle with every Phase 1 feature on: **at most 8 MB private** (today, with all of Phase 1: about 5.2 MB).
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
| Calculator | Arithmetic, units, dates, durations and time zones (Windows time zone data); currency not yet ported |
| Clipboard history | Text, images (encrypted PNG on disk), files and pins; honors privacy flags; pastes into the previous app |
| Phase 0 | Screens, scrolling list, command registry, Ctrl+K actions, per-command hotkeys, aliases, favorites, icon, release workflow |
| Window management | Halves, quarters, thirds, maximize, center, reasonable size, next/previous display, restore |
| Snippets | `snippets.ini`, placeholders, `{cursor}`; keyword expansion off by default (password fields detected only in Win32 edit controls) |
| System commands | Lock, sleep, hibernate, shut down, restart, sign out, empty Recycle Bin, show desktop, volume, mute, dark mode, display off |
| Quicklinks and custom commands | `[Quicklinks]` and `[Commands]` with a typed argument; a scripts folder |
| File search | Windows Search index, queried on a background thread |
| Window switcher | Alt+Tab rules, close and minimize from Ctrl+K |
| Emoji picker | Static table in the exe (monochrome under GDI) |
| Deeplinks | `tinycast://commands/...`, `open?query=`, `apps/...`; links cannot run `[Commands]` |
| Uninstall app | Ctrl+K: the app's uninstaller, or Settings for Store apps |
| Notes | Floating RichEdit window with Markdown styled in place; `%APPDATA%\Tinycast\notes\*.md`; `msftedit.dll` loaded only while open |
| Raycast import | `.rayconfig` (scrypt + AES-256-GCM via BCrypt): quicklinks, snippets, aliases, hotkeys, clipboard |
| Backup / export | Upstream `.tinycast` format; current files copied to `backups\<timestamp>` before a restore |
| Updates | Opt-in check of GitHub Releases, SHA-256 verified, swapped in on next launch |
| Menu search | UI Automation walk of the front app's menu bar |
| Calendar | My Schedule and Join Next Meeting; Windows appointment store, Outlook COM fallback |
| Dictionary | WordNet 3.1 subset (7.4 MB `dictionary.bin`, generated at build), memory-mapped only while Define Word is open |
| Window layouts | Save and restore window arrangements across displays |

## Phase 1: daily-driver parity

Everything but currency is done (see Done above). Left over:

| Feature | Upstream | Windows approach | Memory note | Effort |
|---|---|---|---|---|
| **Calculator: currency** | 0.6k | Daily rates over WinHTTP, cached on disk; off until a currency is typed | One HTTP fetch a day | S |
| **Follow-ups** | | Color emoji (DirectWrite), clipboard thumbnails, Ctrl+1–0 for pins, UI Automation password check for snippet keywords, custom window sizes, script output screen | | M |

## Phase 2: the rest of Tinycast's everyday set

Done (see above). Left over:

| Feature | Windows approach | Effort |
|---|---|---|
| **Follow-ups** | Notes: formatting bar, find bar, rename, list-marker decoration. Dictionary: plural and verb forms, rare single-sense words. Backup: confirm a Mac Tinycast reads a Windows export. Rooms (upstream window management) | M |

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

## Suggested next

1. Try Phases 1 and 2 on a real desktop: paste targets, keyword expansion, Ctrl+K menus, notes editing, menu search, calendar, a backup round trip.
2. Calculator currency (Phase 1 leftover).
3. Phase 3, starting with quick actions (smallest) or Raycast extensions (largest payoff).
