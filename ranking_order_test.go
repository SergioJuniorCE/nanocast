package main

import (
	"fmt"
	"testing"

	"github.com/egoist/mygo"
)

func testCommand(id, title string) command {
	c := command{id: id, title: title}
	c.titleText = Text(title)
	c.res = result{key: id, kind: kindCommand, title: title, right: "Command"}
	return c
}

// C++ appsCompute ranks apps and commands in one scored list and then groups
// sections by first appearance: an exact command outranks an app prefix and
// pulls the Commands section ahead of Applications.
func TestCrossKindRankingGroupsByFirstSection(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set([]mygo.InstalledApp{{Name: "Quit App", ID: "quitapp", Path: "/quitapp"}})
	l.commands = []command{testCommand("nanocast:quit", "Quit")}
	l.query.Set("quit")
	rs := l.filterResults()
	if len(rs) < 2 {
		t.Fatalf("results = %v", titleList(rs))
	}
	if rs[0].key != "nanocast:quit" || rs[0].section != "Commands" {
		t.Fatalf("first row = %+v, want exact command with Commands label", rs[0])
	}
	if rs[1].key != "app:/quitapp" || rs[1].section != "Applications" {
		t.Fatalf("second row = %+v, want app with Applications label", rs[1])
	}
	// Labels appear only on the first row of each section.
	for _, r := range rs[2:] {
		if r.kind == kindApp || r.kind == kindCommand {
			t.Errorf("unexpected extra ranked row %+v", r)
		}
	}
}

func TestRankedRowsCappedAt50(t *testing.T) {
	l := testLauncher(t)
	var apps []mygo.InstalledApp
	for i := 0; i < 60; i++ {
		name := fmt.Sprintf("App %02d", i)
		apps = append(apps, mygo.InstalledApp{Name: name, ID: name, Path: "/" + name})
	}
	l.apps.Set(apps)
	l.commands = nil
	l.query.Set("app")
	var appRows []result
	for _, r := range l.filterResults() {
		if r.kind == kindApp {
			appRows = append(appRows, r)
		}
	}
	if len(appRows) != 50 {
		t.Fatalf("app rows = %d, want 50", len(appRows))
	}
	labels := 0
	for _, r := range appRows {
		if r.section == "Applications" {
			labels++
		}
	}
	if labels != 1 {
		t.Errorf("Applications labels = %d, want 1", labels)
	}
}
