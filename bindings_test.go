package main

import (
	"testing"

	"github.com/egoist/mygo"
)

func TestBindingsParse(t *testing.T) {
	raw := "Ctrl+Alt+T=Windows Terminal\x00" +
		"; comment\x00" +
		" Ctrl+Alt+C = nanocast:clipboard \x00" +
		"badline\x00" +
		"Hyper+Space=Notepad\x00" +
		"Ctrl+F5=\x00" +
		"Ctrl+Shift+N=My=App\x00"
	parsed := parseBindingsSection(raw)
	if len(parsed.Bindings) != 3 {
		t.Fatalf("bindings = %+v", parsed.Bindings)
	}
	if parsed.Bindings[0].HotkeyText != "Ctrl+Alt+T" || parsed.Bindings[0].Target != "Windows Terminal" ||
		parsed.Bindings[0].Key.Mods != modControl|modAlt || parsed.Bindings[0].Key.VK != 'T' {
		t.Errorf("first binding = %+v", parsed.Bindings[0])
	}
	if parsed.Bindings[1].HotkeyText != "Ctrl+Alt+C" || parsed.Bindings[1].Target != "nanocast:clipboard" {
		t.Errorf("second binding = %+v", parsed.Bindings[1])
	}
	if parsed.Bindings[2].Target != "My=App" {
		t.Errorf("third target = %q", parsed.Bindings[2].Target)
	}
	wantInvalid := []string{"badline", "Hyper+Space=Notepad", "Ctrl+F5="}
	if len(parsed.Invalid) != len(wantInvalid) {
		t.Fatalf("invalid = %v", parsed.Invalid)
	}
	for i, want := range wantInvalid {
		if parsed.Invalid[i] != want {
			t.Errorf("invalid[%d] = %q, want %q", i, parsed.Invalid[i], want)
		}
	}
	if len(parseBindingsSection("").Bindings) != 0 {
		t.Error("empty section parsed bindings")
	}
	single := parseBindingsSection("Alt+1=Notepad\n")
	if len(single.Bindings) != 1 || len(single.Invalid) != 0 {
		t.Errorf("single = %+v", single)
	}
	lines := parseBindingsSection("Ctrl+Alt+T=Notepad\nCtrl+Alt+C=command:quit")
	if len(lines.Bindings) != 2 {
		t.Errorf("newline-separated bindings = %+v", lines)
	}
}

func TestBindingResolve(t *testing.T) {
	apps := []mygo.InstalledApp{
		{Name: "Windows Terminal", ID: "Microsoft.WindowsTerminal_8wekyb3d8bbwe!App"},
		{Name: "Notepad", ID: "notepad-id"},
	}
	commands := []string{"nanocast:clipboard"}

	r := resolveBindingTarget("notepad-id", apps, commands)
	if r.Kind != bindingApp || r.App != 1 {
		t.Errorf("app id resolve = %+v", r)
	}
	r = resolveBindingTarget("nanocast:clipboard", apps, commands)
	if r.Kind != bindingCommand || r.Command != "nanocast:clipboard" {
		t.Errorf("command id resolve = %+v", r)
	}
	r = resolveBindingTarget("windows terminal", apps, commands)
	if r.Kind != bindingApp || r.App != 0 {
		t.Errorf("app name resolve = %+v", r)
	}
	for _, miss := range []string{"Windows Term", "missing", "layout:Missing"} {
		if r = resolveBindingTarget(miss, apps, commands); r.Kind != bindingNone {
			t.Errorf("%q resolved to %+v", miss, r)
		}
	}

	withLayout := append(append([]string(nil), commands...), "layout:Office")
	if r = resolveBindingTarget("layout:Office", apps, withLayout); r.Kind != bindingCommand || r.Command != "layout:Office" {
		t.Errorf("layout resolve = %+v", r)
	}

	idWins := []mygo.InstalledApp{{Name: "Other", ID: "nanocast:clipboard"}}
	if r = resolveBindingTarget("nanocast:clipboard", idWins, commands); r.Kind != bindingApp || r.App != 0 {
		t.Errorf("app id did not beat command: %+v", r)
	}
	commandWins := []mygo.InstalledApp{{Name: "nanocast:clipboard", ID: "other-id"}}
	if r = resolveBindingTarget("nanocast:clipboard", commandWins, commands); r.Kind != bindingCommand {
		t.Errorf("command did not beat app name: %+v", r)
	}
}
