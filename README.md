# tinycast-win

An unofficial, low-memory Windows port of [Tinycast](https://github.com/abue-ammar/tinycast), the native macOS launcher.
Not affiliated with or endorsed by the Tinycast project.

Plain C++ on Win32 + GDI: no framework, no runtime, a ~170 KB exe that idles at about 5 MB private memory.

## Status

Early. Works today:

- Alt+Space palette (falls back to Ctrl+Alt+Space if taken)
- Every installed app, Win32 and Store, with icons
- Tinycast's fuzzy matcher (`LauncherMatch`), ported line by line

Next: usage-based ranking, start at login, calculator, clipboard history, snippets, window management.

## Build

Needs Visual Studio 2022 with the C++ workload.

```
build.bat
build\tinycast.exe
```

`build.bat` runs the matcher tests, then builds the app. Quit from the tray icon.

## License

AGPL-3.0, as a derived work of Tinycast.

The dictionary data (`dictionary.bin`) is a subset of WordNet 3.1, Copyright 2006 by Princeton
University, distributed under the WordNet license (see `res/WORDNET-LICENSE.txt`).
