# Headless testing

Keep NanoCast off the user's desktop during development and verification.
Only launch a visible app when the user explicitly asks for it. Avoid
`go run ./cmd/nanocast`, `go tool mygo dev`, and running built executables
for routine checks.

- Run `go test -count=1 ./...` for a fresh headless suite.
- For UI changes, render and inspect the affected screens offscreen.
  Run `go test -count=1 -run '^(TestRenderSnap|TestOnboardingScenesRender)$' ./cmd/nanocast`
  and inspect the PNGs in `build/screenshots/`. See README.md for overrides.
- Keep UI tests on MyGo's fake desktop. Use `ui.Render` or
  `ui.NewTester` and `saveScreenshot` for additional screens. Never capture
  the user's desktop. If a check requires a real window, explain the gap
  and wait for explicit permission before opening it.
