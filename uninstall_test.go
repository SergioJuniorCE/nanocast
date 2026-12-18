package main

import (
	"errors"
	"strings"
	"testing"

	"github.com/egoist/mygo"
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
