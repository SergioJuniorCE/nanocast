package main

import "testing"

func TestScreenPushPop(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	l.hide = func() {}
	ran, closed := "", false
	sc := &screen{
		title: "Fruit",
		items: func(q string) []result {
			return []result{{key: "fruit:" + q, kind: kindItem, title: "Apple " + q, keepOpen: true,
				run: func() error { ran = q; return nil }}}
		},
		onClose: func() { closed = true },
	}
	l.push(sc)
	l.query.Set("x")
	rs := l.filterResults()
	if len(rs) != 1 || rs[0].title != "Apple x" {
		t.Fatalf("screen results = %v", titleList(rs))
	}
	l.runItem(rs[0])
	if ran != "x" {
		t.Errorf("run got %q", ran)
	}
	if !l.pop() || !closed || l.topScreen() != nil || l.query.Peek() != "" {
		t.Errorf("pop: closed=%v top=%v q=%q", closed, l.topScreen(), l.query.Peek())
	}
	if l.pop() {
		t.Error("pop on root reported a screen")
	}
}

func TestFeatureResultsFollowCalculator(t *testing.T) {
	saved := features
	defer func() { features = saved }()
	features = []feature{{name: "echo", results: func(_ *launcher, q string) []result {
		return []result{{key: "echo", section: "Echo", kind: kindItem, title: "echo " + q}}
	}}}
	l := testLauncher(t)
	l.apps.Set(installed())
	l.query.Set("2+2")
	rs := l.filterResults()
	if len(rs) < 2 || rs[0].kind != kindCalc || rs[1].title != "echo 2+2" {
		t.Errorf("results = %v", titleList(rs))
	}
}

func TestEnablingAIInSettingsAddsCommands(t *testing.T) {
	l := testLauncher(t)
	l.apps.Set(installed())
	aiEnsureRuntime(l)
	if l.commandByID("nanocast:ai-chat") != nil {
		t.Skip("AI already enabled in this profile")
	}
	if err := setSetting("AI", "enabled", "1"); err != nil {
		t.Fatal(err)
	}
	l.applyReloadedSettings()
	if l.commandByID("nanocast:ai-chat") == nil {
		t.Error("AI Chat missing after enabling AI in settings")
	}
}
