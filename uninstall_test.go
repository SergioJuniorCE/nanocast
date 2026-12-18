package main

import (
	"errors"
	"strings"
	"testing"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

func TestUninstallFindEntry(t *testing.T) {
	entries := []uninstallEntry{
		{displayName: "No Uninstaller", installLocation: `C:\NoUninstallerOnly`, uninstallString: ""},
		{displayName: "Other", installLocation: `C:\Program Files\Foo`, uninstallString: "other.exe"},
		{displayName: "Foo App", installLocation: `C:\Program Files\Foo\`, uninstallString: "foo.exe /uninstall"},
		{displayName: "Foo App Beta", installLocation: `C:\Program Files\FooBeta`, uninstallString: "beta.exe"},
	}
	if i := uninstallFindEntry(entries, " foo app ", ""); i != 2 {
		t.Errorf("display name match = %d, want 2", i)
	}
	if i := uninstallFindEntry(entries, "No Uninstaller", `C:\NoUninstallerOnly`); i != -1 {
		t.Errorf("entry without UninstallString should be skipped, got %d", i)
	}
	if i := uninstallFindEntry(entries, "Missing", `c:/program files/foo/sub/path/`); i != 2 {
		t.Errorf("location match = %d, want 2", i)
	}
	if i := uninstallFindEntry(entries, "Missing", `C:\Program Files\FooBar`); i != -1 {
		t.Errorf("sibling location matched entry %d", i)
	}
	if i := uninstallFindEntry(entries, "Missing", `C:\Program Files\FooBeta`); i != 3 {
		t.Errorf("longest location match = %d, want 3", i)
	}
	if i := uninstallFindEntry(entries, "Missing", ""); i != -1 {
		t.Errorf("empty hint matched entry %d", i)
	}
	if !uninstallIsPackagedID("Microsoft.WindowsTerminal_8wekyb3d8bbwe!App") {
		t.Error("packaged ID not detected")
	}
	if uninstallIsPackagedID(`C:\Program Files\App\app.exe`) {
		t.Error("desktop ID treated as packaged")
	}
}

func TestUninstallAppFlow(t *testing.T) {
	savedConfirm, savedCollect, savedRun, savedOpen := uninstallConfirm, uninstallCollectEntries, uninstallRunString, uninstallOpenSettings
	defer func() {
		uninstallConfirm, uninstallCollectEntries, uninstallRunString, uninstallOpenSettings = savedConfirm, savedCollect, savedRun, savedOpen
	}()

	confirmed := false
	var ranCommand string
	settingsOpened := 0
	collected := 0
	uninstallConfirm = func(name string) bool {
		confirmed = true
		return true
	}
	uninstallCollectEntries = func() []uninstallEntry {
		collected++
		return []uninstallEntry{{displayName: "Foo App", uninstallString: "foo.exe /uninstall"}}
	}
	uninstallRunString = func(cmd string) bool {
		ranCommand = cmd
		return strings.TrimSpace(cmd) != ""
	}
	uninstallOpenSettings = func() error {
		settingsOpened++
		return nil
	}

	// Desktop app: matching uninstaller runs, settings not opened.
	if err := uninstallApp(mygo.InstalledApp{Name: "Foo App", ID: `C:\Program Files\Foo`, Path: "/foo"}); err != nil {
		t.Fatal(err)
	}
	if !confirmed || collected != 1 || ranCommand != "foo.exe /uninstall" || settingsOpened != 0 {
		t.Errorf("desktop flow: confirmed=%v collected=%d ran=%q settings=%d", confirmed, collected, ranCommand, settingsOpened)
	}

	// Packaged app: skips the classic uninstall entries and opens Settings.
	ranCommand = ""
	if err := uninstallApp(mygo.InstalledApp{Name: "Store App", ID: "Pkg!App"}); err != nil {
		t.Fatal(err)
	}
	if collected != 1 || ranCommand != "" || settingsOpened != 1 {
		t.Errorf("packaged flow: collected=%d ran=%q settings=%d", collected, ranCommand, settingsOpened)
	}

	// Uninstaller launch failure falls back to Settings.
	uninstallRunString = func(string) bool { return false }
	if err := uninstallApp(mygo.InstalledApp{Name: "Foo App", ID: `C:\Program Files\Foo`}); err != nil {
		t.Fatal(err)
	}
	if settingsOpened != 2 {
		t.Errorf("failed uninstaller did not open Settings: %d", settingsOpened)
	}

	// Cancelling the confirmation does nothing.
	uninstallConfirm = func(string) bool { return false }
	ranCommand = ""
	if err := uninstallApp(mygo.InstalledApp{Name: "Foo App", ID: `C:\Program Files\Foo`}); err != nil {
		t.Fatal(err)
	}
	if ranCommand != "" {
		t.Errorf("cancelled uninstall ran %q", ranCommand)
	}

	uninstallOpenSettings = func() error { return errors.New("no settings") }
	uninstallConfirm = func(string) bool { return true }
	uninstallRunString = func(string) bool { return false }
	if err := uninstallApp(mygo.InstalledApp{Name: "Foo App", ID: "Pkg!App"}); err == nil {
		t.Error("expected settings open error")
	}
}

func TestUninstallResultsFlow(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	l.hide = func() {}
	savedConfirm := uninstallConfirm
	defer func() { uninstallConfirm = savedConfirm }()
	asked := ""
	uninstallConfirm = func(name string) bool {
		asked = name
		return false // stop before touching the registry
	}

	l.query.Set("uninstall visual studio")
	rs := l.filterResults()
	if len(rs) == 0 {
		t.Fatal("no uninstall results")
	}
	r := rs[0]
	if r.title != "Uninstall Visual Studio Code" || r.action != "Uninstall" || r.section != "Uninstall" || r.kind != kindItem {
		t.Fatalf("uninstall row = %+v", r)
	}
	l.runItem(r)
	if asked != "Visual Studio Code" {
		t.Errorf("uninstall confirm asked for %q", asked)
	}
	if rs := l.featureResults("uninstall zzzznoapp"); len(rs) != 0 {
		t.Errorf("unexpected uninstall rows: %v", titleList(rs))
	}
}

func TestUninstallKeyHotkey(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	hidden, uninstalled := 0, ""
	l.hide = func() { hidden++ }
	l.uninstall = func(app mygo.InstalledApp) error {
		uninstalled = app.Name
		return nil
	}
	tt := ui.NewTester(l.view, width, height)
	t.Cleanup(tt.Close)
	tt.Frame()
	if err := tt.Focus("Search apps"); err != nil {
		t.Fatal(err)
	}
	selectQuery := func(q, key string, caret int) {
		t.Helper()
		l.query.Set(q)
		l.chosen.Set(key)
		tt.Frame()
		l.inputEl.SetTextSelection(caret, caret)
		tt.Frame()
	}
	const vscKey = "app:/Visual Studio Code"
	selectQuery("vsc", vscKey, 3)

	// The default Delete acts on the selected app when the caret is at the end.
	tt.Key(0, ui.KeyDelete)
	tt.Frame()
	if uninstalled != "Visual Studio Code" || hidden != 1 {
		t.Fatalf("default Delete uninstall = %q hidden=%d", uninstalled, hidden)
	}

	// A bare key away from the end edits the query instead.
	uninstalled, hidden = "", 0
	selectQuery("vsc", vscKey, 0)
	tt.Key(0, ui.KeyDelete)
	tt.Frame()
	if uninstalled != "" || hidden != 0 {
		t.Fatalf("Delete with caret at start uninstalled %q hidden=%d", uninstalled, hidden)
	}

	// A configured modified key works anywhere on the row.
	if err := setSetting("General", "uninstallKey", "Shift+Delete"); err != nil {
		t.Fatal(err)
	}
	l.applySettings()
	selectQuery("vsc", vscKey, 0)
	tt.Key(ui.Shift, ui.KeyDelete)
	tt.Frame()
	if uninstalled != "Visual Studio Code" || hidden != 1 {
		t.Fatalf("Shift+Delete uninstall = %q hidden=%d", uninstalled, hidden)
	}

	// Empty turns the key off.
	uninstalled, hidden = "", 0
	if err := setSetting("General", "uninstallKey", ""); err != nil {
		t.Fatal(err)
	}
	l.applySettings()
	selectQuery("vsc", vscKey, 3)
	tt.Key(0, ui.KeyDelete)
	tt.Frame()
	if uninstalled != "" || hidden != 0 {
		t.Fatalf("empty uninstallKey still uninstalled %q hidden=%d", uninstalled, hidden)
	}

	// It only applies to app rows, not commands.
	if err := setSetting("General", "uninstallKey", "Delete"); err != nil {
		t.Fatal(err)
	}
	l.applySettings()
	selectQuery("quit", "command:quit", 4)
	tt.Key(0, ui.KeyDelete)
	tt.Frame()
	if uninstalled != "" || hidden != 0 {
		t.Fatalf("command row uninstalled %q hidden=%d", uninstalled, hidden)
	}
}
