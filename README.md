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

## Install and releases

Each `v*` tag publishes a portable zip and a per-user MSI (`tinycast-<tag>-x64.msi`), both with a
`.sha256` checksum. The MSI installs to `%LOCALAPPDATA%\Programs\Tinycast` without elevation and
removes the app's "start at login" registry value on uninstall. Tinycast installed from the MSI updates
through the release MSI; portable copies keep updating themselves from the zip. A rolling prerelease
tagged `nightly` is rebuilt from `main` when there are new commits; the updater ignores prereleases,
so stable installs never receive daily builds.

### First winget submission

The initial manifests live in `installer/winget/`. Before submitting, replace `PackageVersion`,
`InstallerUrl` and `InstallerSha256` in those files with the values from the latest release's
`tinycast-<tag>-x64.msi` and `.sha256`, then run:

```
wingetcreate submit installer/winget/
```

After the package is accepted into winget-pkgs, add a `WINGET_TOKEN` repository secret (a GitHub
token with `public_repo` scope). Future release tags then run `wingetcreate update --submit`; without
the secret the release workflow skips that step with a notice.

## License

AGPL-3.0, as a derived work of Tinycast.

The dictionary data (`dictionary.bin`) is a subset of WordNet 3.1, Copyright 2006 by Princeton
University, distributed under the WordNet license (see `res/WORDNET-LICENSE.txt`).
