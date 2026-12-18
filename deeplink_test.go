package main

import (
	"strings"
	"testing"

	"github.com/egoist/mygo"
)

func TestDeeplinkParse(t *testing.T) {
	link, ok := deeplinkParse("nanocast://commands/clipboard")
	if !ok || link.kind != deeplinkKindCommand || link.target != "nanocast:clipboard" {
		t.Errorf("commands/clipboard = %+v %v", link, ok)
	}
	link, ok = deeplinkParse("nanocast://commands/window-left-half")
	if !ok || link.target != "nanocast:window-left-half" {
		t.Errorf("commands/window-left-half = %+v %v", link, ok)
	}
	link, ok = deeplinkParse("nanocast://commands/nanocast:clipboard")
	if !ok || link.target != "nanocast:clipboard" {
		t.Errorf("commands/nanocast:clipboard = %+v %v", link, ok)
	}
	link, ok = deeplinkParse("nanocast://commands/layout:Office")
	if !ok || link.kind != deeplinkKindCommand || link.target != "layout:Office" {
		t.Errorf("commands/layout = %+v %v", link, ok)
	}
	link, ok = deeplinkParse("nanocast://commands/layout:My%20Office")
	if !ok || link.target != "layout:My Office" {
		t.Errorf("commands/layout space = %+v %v", link, ok)
	}
	link, ok = deeplinkParse("nanocast://commands/room:Build")
	if !ok || link.target != "room:Build" {
		t.Errorf("commands/room = %+v %v", link, ok)
	}
	link, ok = deeplinkParse("NANOCAST://Commands/Clipboard")
	if !ok || link.kind != deeplinkKindCommand || link.target != "nanocast:Clipboard" {
		t.Errorf("uppercase scheme = %+v %v", link, ok)
	}

	openCases := []struct{ url, query string }{
		{"nanocast://open?query=visual%20studio%20code", "visual studio code"},
		{"nanocast://Open?Query=a%26b%3Dc&other=x", "a&b=c"},
		{"nanocast://open?query=caf%C3%A9", "caf\u00e9"},
		{"nanocast://open?query=%E2%9C%93", "\u2713"},
		{"nanocast://open?query=caf\u00e9", "caf\u00e9"},
		{"nanocast://open?query=a#frag", "a"},
		{"nanocast://open?query=", ""},
		{"nanocast://open", ""},
		{"nanocast://", ""},
	}
	for _, c := range openCases {
		link, ok := deeplinkParse(c.url)
		if !ok || link.kind != deeplinkKindOpen || link.query != c.query {
			t.Errorf("parse(%q) = %+v %v, want open %q", c.url, link, ok, c.query)
		}
	}

	link, ok = deeplinkParse("nanocast://apps/Microsoft.WindowsTerminal_8wekyb3d8bbwe!App")
	if !ok || link.kind != deeplinkKindApp || link.target != "Microsoft.WindowsTerminal_8wekyb3d8bbwe!App" {
		t.Errorf("apps id = %+v %v", link, ok)
	}
	link, ok = deeplinkParse("nanocast://apps/Windows%20Terminal")
	if !ok || link.kind != deeplinkKindApp || link.target != "Windows Terminal" {
		t.Errorf("apps name = %+v %v", link, ok)
	}

	for _, bad := range []string{
		"",
		"nanocast:",
		"http://commands/clipboard",
		"nanocast://unknown/thing",
		"nanocast://commands",
		"nanocast://commands/",
		"nanocast://apps",
		"nanocast://apps/",
		"nanocast://open/extra?query=x",
		"nanocast://commands/%",
		"nanocast://commands/%2",
		"nanocast://commands/%GG",
		"nanocast://commands/%00",
		"nanocast://commands/%FF",
		"nanocast://commands/%C3%28",
		"nanocast://open?query=%ZZ",
		"nanocast://open?%ZZ=x",
		"nanocast://" + strings.Repeat("a", deeplinkMaxLength),
	} {
		if link, ok := deeplinkParse(bad); ok {
			t.Errorf("parse(%q) succeeded: %+v", bad, link)
		}
	}

	if got := deeplinkOpenCommand(`C:\Program Files\NanoCast\nanocast.exe`); got != `"C:\Program Files\NanoCast\nanocast.exe" "%1"` {
		t.Errorf("openCommand = %q", got)
	}
}

func TestDeeplinkRuntime(t *testing.T) {
	l := testLauncher(t)
	l.hide = func() {}
	l.apps.Set(installed())
	var launched []string
	l.launch = func(a mygo.InstalledApp) error {
		launched = append(launched, a.Name)
		return nil
	}
	deeplinkHandle(l, "nanocast://apps/Visual%20Studio%20Code")
	if len(launched) != 1 || launched[0] != "Visual Studio Code" {
		t.Errorf("app link launched %v", launched)
	}

	ran, evil := false, false
	l.commands = append(l.commands,
		command{id: "nanocast:fake", title: "Fake", run: func() error { ran = true; return nil }},
		command{id: "command:evil", title: "Evil", run: func() error { evil = true; return nil }},
	)
	deeplinkHandle(l, "nanocast://commands/fake")
	if !ran {
		t.Error("command deeplink did not run")
	}
	deeplinkHandle(l, "nanocast://commands/evil")
	deeplinkHandle(l, "nanocast://commands/command:evil")
	if evil {
		t.Error("deeplink ran a [Commands] entry")
	}
}
