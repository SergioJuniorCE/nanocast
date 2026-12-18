package main

import (
	"image"
	"path/filepath"
	"testing"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

// Rows render immediately with letter avatars; shell icon extraction is
// queued only after the debounce idle, one unique job per app, and an icon
// arriving later swaps the avatar for the image.
func TestIconsLoadAsynchronously(t *testing.T) {
	l := newLauncherWith(t.TempDir())
	keepCommandsWithoutSuggestions(l)
	l.now = func() float64 { return 1700000000 }
	l.apps.Set(installed())
	tt := ui.NewTester(l.view, width, height)
	tt.Frame()

	if !tt.HasText("VC") { // Visual Studio Code's avatar initials
		t.Fatalf("avatar placeholder missing, texts %q", tt.Texts())
	}
	if len(l.iconQueue) != 0 {
		t.Fatalf("icons were queued synchronously during the frame: %d jobs", len(l.iconQueue))
	}
	if len(l.iconWanted) == 0 {
		t.Fatal("visible app rows did not request their icons")
	}

	// Flushing the debounced wants queues each app once.
	l.flushWantedIcons()
	first := len(l.iconQueue)
	if first == 0 {
		t.Fatal("flush queued no icon jobs")
	}
	l.flushWantedIcons()
	if len(l.iconQueue) != first {
		t.Errorf("second flush duplicated jobs: %d -> %d", first, len(l.iconQueue))
	}
	seen := map[string]bool{}
	for i := 0; i < first; i++ {
		job := <-l.iconQueue
		if seen[job.app.Path] {
			t.Errorf("duplicate icon job for %q", job.app.Path)
		}
		seen[job.app.Path] = true
		delete(l.iconQueued, job.app.Path) // the test consumed the job
	}

	// Dropping wants cancels stale requests (the rows immediately re-ask for
	// the current visible set under a fresh version).
	l.iconWanted["stale"] = mygo.InstalledApp{Name: "Stale", Path: "/stale"}
	l.dropWantedIcons()
	if _, ok := l.iconWanted["stale"]; ok {
		t.Error("dropWantedIcons kept a stale wanted icon")
	}
	if len(l.iconWanted) == 0 {
		t.Error("rows did not re-request icons after dropWantedIcons")
	}
	tt.Frame()

	// An icon arriving on the main thread swaps the placeholder for good.
	bmp := ui.NewBitmap(image.NewNRGBA(image.Rect(0, 0, 20, 20)))
	l.storeIcon("/Visual Studio Code", bmp)
	tt.Frame()
	if l.icons["/Visual Studio Code"] != bmp {
		t.Error("storeIcon did not cache the bitmap")
	}
	if tt.HasText("VC") {
		t.Errorf("avatar initials still shown after the icon arrived, texts %q", tt.Texts())
	}
	if u := tt.Untracked(); len(u) > 0 {
		t.Errorf("signals read once, outside any binding, at %v", u)
	}
}

func TestAppsCache(t *testing.T) {
	dir := t.TempDir()
	path := filepath.Join(dir, "apps.json")
	apps := installed()
	saveAppsCache(path, apps)
	loaded := loadAppsCache(path)
	if len(loaded) != len(apps) {
		t.Fatalf("cache loaded %d apps, want %d", len(loaded), len(apps))
	}
	for i := range apps {
		if loaded[i] != apps[i] {
			t.Errorf("cache app %d = %+v, want %+v", i, loaded[i], apps[i])
		}
	}

	// A new launcher starts with the cached apps before InstalledApps runs.
	l := newLauncherWith(dir)
	if got := len(l.apps.Peek()); got != len(apps) {
		t.Errorf("new launcher seeded %d apps from cache, want %d", got, len(apps))
	}
	if loaded := loadAppsCache(filepath.Join(dir, "missing.json")); loaded != nil {
		t.Errorf("missing cache loaded %v", loaded)
	}
}

// A silent background app refresh keeps the user's chosen row when it still
// matches; a query change still starts at the first result.
func TestChosenSurvivesSilentRefresh(t *testing.T) {
	l := testLauncher(t)
	tt := ui.NewTester(l.view, width, height)
	l.apps.Set(installed())
	tt.Frame()
	if err := tt.Focus("Search apps"); err != nil {
		t.Fatal(err)
	}
	tt.Type("code")
	tt.Key(0, ui.KeyDown)
	chosen := l.chosen.Peek()
	if chosen == "" {
		t.Fatal("no choice after Down")
	}
	// A refresh adds an app while the query stays; the choice remains valid.
	refreshed := append(installed(), mygo.InstalledApp{Name: "Code Helper", ID: "ch", Path: "/Code Helper"})
	l.apps.Set(refreshed)
	tt.Frame()
	if l.chosen.Peek() != chosen {
		t.Errorf("silent refresh moved the choice from %q to %q", chosen, l.chosen.Peek())
	}
	// Typing more resets the choice to the best result of the new query.
	tt.Type(" e")
	if l.chosen.Peek() != firstSelectable(l.results.Peek()) {
		t.Errorf("query change chose %q, want first result %q", l.chosen.Peek(), firstSelectable(l.results.Peek()))
	}
}

// Stale icon jobs queued before a query change are skipped by the worker
// without invoking the slow shell loader, and releaseIdleCaches frees cached
// bitmaps when hidden.
func TestStaleIconJobsSkippedAndIdleRelease(t *testing.T) {
	l := newLauncherWith(t.TempDir())
	l.now = func() float64 { return 1700000000 }
	loaded := map[string]int{}
	l.loadIcon = func(app mygo.InstalledApp, _ int) *ui.Bitmap {
		loaded[app.Path]++
		return ui.NewBitmap(image.NewNRGBA(image.Rect(0, 0, 20, 20)))
	}

	staleGen := l.iconGen.Load()
	l.iconQueued["/stale"] = true
	l.iconQueue <- iconJob{app: mygo.InstalledApp{Name: "Stale", Path: "/stale"}, px: 20, gen: staleGen}
	// Advance generation as dropWantedIcons/hidePanel does.
	freshGen := l.iconGen.Add(1)
	l.iconQueued["/fresh"] = true
	l.iconQueue <- iconJob{app: mygo.InstalledApp{Name: "Fresh", Path: "/fresh"}, px: 20, gen: freshGen}
	close(l.iconQueue)

	l.runIconWorkerLoop()

	if loaded["/stale"] != 0 {
		t.Errorf("stale icon job was loaded %d times, want 0", loaded["/stale"])
	}
	if loaded["/fresh"] != 1 {
		t.Errorf("fresh icon job was loaded %d times, want 1", loaded["/fresh"])
	}
	if l.iconQueued["/stale"] || l.iconQueued["/fresh"] {
		t.Errorf("iconQueued not cleared after worker ran: %v", l.iconQueued)
	}
	if l.icons["/fresh"] == nil {
		t.Error("fresh icon bitmap was not stored")
	}

	l.releaseIdleCaches()
	if len(l.icons) != 0 || len(l.iconSigs) != 0 {
		t.Errorf("releaseIdleCaches left %d icons / %d sigs", len(l.icons), len(l.iconSigs))
	}
}
