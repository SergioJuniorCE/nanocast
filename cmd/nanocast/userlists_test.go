package main

import (
	"testing"

	"github.com/egoist/mygo"
)

func TestUserListsParse(t *testing.T) {
	entries := parseUserEntries(" vs = Visual Studio Code \n; comment\n# comment\nbroken\nempty=\n=blank\n= \nkey=a=b\n")
	if len(entries) != 2 {
		t.Fatalf("entries = %v", entries)
	}
	if entries[0] != [2]string{"vs", "Visual Studio Code"} || entries[1] != [2]string{"key", "a=b"} {
		t.Errorf("entries = %v", entries)
	}
	if len(parseUserEntries("")) != 0 {
		t.Error("empty entries not empty")
	}

	aliases := parseAliases("vs=Visual Studio Code\x00calc = Calculator\x00")
	if len(aliases) != 2 || aliases[0] != (userAlias{"vs", "Visual Studio Code"}) ||
		aliases[1] != (userAlias{"calc", "Calculator"}) {
		t.Errorf("aliases = %+v", aliases)
	}

	favorites := parseFavorites("10=Calculator\x00nope=Ignored\x000=Ignored\x002=Visual Studio Code\x001=Terminal\x00")
	want := []string{"Terminal", "Visual Studio Code", "Calculator"}
	if len(favorites) != len(want) {
		t.Fatalf("favorites = %v", favorites)
	}
	for i := range want {
		if favorites[i] != want[i] {
			t.Errorf("favorites[%d] = %q, want %q", i, favorites[i], want[i])
		}
	}
	if len(parseFavorites("")) != 0 {
		t.Error("empty favorites not empty")
	}

	apps := []mygo.InstalledApp{
		{Name: "Visual Studio Code", ID: "code.id", Path: "/code"},
		{Name: "Calculator", ID: "calc.id", Path: "/calc"},
	}
	if key, ok := resolveUserListTarget("CODE.ID", apps, nil); !ok || key != "app:/code" {
		t.Errorf("id resolve = %q %v", key, ok)
	}
	if key, ok := resolveUserListTarget("visual studio code", apps, nil); !ok || key != "app:/code" {
		t.Errorf("name resolve = %q %v", key, ok)
	}
	if key, ok := resolveUserListTarget("Calculator", apps, nil); !ok || key != "app:/calc" {
		t.Errorf("app resolve = %q %v", key, ok)
	}
	if _, ok := resolveUserListTarget("missing", apps, nil); ok {
		t.Error("missing resolved")
	}
	cmds := []command{{id: "command:quit", title: "Quit NanoCast"}}
	if key, ok := resolveUserListTarget("command:quit", apps, cmds); !ok || key != "command:quit" {
		t.Errorf("command id resolve = %q %v", key, ok)
	}
	if key, ok := resolveUserListTarget("quit nanocast", apps, cmds); !ok || key != "command:quit" {
		t.Errorf("command title resolve = %q %v", key, ok)
	}
}
