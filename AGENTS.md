# Headless testing

Keep NanoCast off the user's desktop during development and verification.
Only launch a visible app when the user explicitly asks for it, and never
capture the user's desktop.

- In `blood/`, run `blood check`, `blood lint` and `blood test` for `.`,
  `windows`, `extension` and `linux`. The tests open no windows, and all of
  them run on Linux.
- `nanocast.exe --profile <folder>` runs a copy with its own settings beside
  the installed one. It still opens windows, so run it on a hidden Windows
  desktop, or explain the gap and wait for permission.
- `installer/test-upgrade.ps1` replaces the installed NanoCast. CI only.
