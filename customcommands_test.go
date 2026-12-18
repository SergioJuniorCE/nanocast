package main

import (
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"testing"
)

func TestCustomCommandsParse(t *testing.T) {
	raw := "Open=C:\\Windows\\notepad.exe\x00" +
		"; comment\x00" +
		"# comment\x00" +
		" Echo = cmd.exe /d /c echo {query} \x00" +
		"Bang=!cmd.exe /k echo hi\x00" +
		"Equals=set X=a=b\x00" +
		"broken\x00" +
		"Empty=\x00" +
		"=no name\x00" +
		"echo=duplicate ignored\x00"
	entries := customcommandsParseSection(raw)
	if len(entries) != 4 {
		t.Fatalf("parseSection len = %d, want 4: %+v", len(entries), entries)
	}
	if entries[0].name != "Open" || entries[0].line != `C:\Windows\notepad.exe` || entries[0].id != "command:Open" {
		t.Errorf("entries[0] = %+v", entries[0])
	}
	if entries[1].name != "Echo" || entries[1].line != "cmd.exe /d /c echo {query}" {
		t.Errorf("entries[1] = %+v", entries[1])
	}
	if !customcommandsShowsOutput(entries[2].line) || customcommandsCommandText(entries[2].line) != "cmd.exe /k echo hi" {
		t.Errorf("bang entry = %+v", entries[2])
	}
	if entries[3].name != "Equals" || entries[3].line != "set X=a=b" {
		t.Errorf("entries[3] = %+v", entries[3])
	}
	if len(customcommandsParseSection("")) != 0 {
		t.Error("empty section parsed entries")
	}
	if !customcommandsHasPlaceholder("echo {query}") || customcommandsHasPlaceholder("echo hi") {
		t.Error("hasPlaceholder mismatch")
	}

	head, arg, ok := customcommandsTakeArgument("Echo hello world", "echo")
	if !ok || head != "Echo" || arg != "hello world" {
		t.Errorf("takeArgument = %q %q %v", head, arg, ok)
	}
	head, arg, ok = customcommandsTakeArgument("Echo", "echo")
	if !ok || head != "Echo" || arg != "" {
		t.Errorf("takeArgument bare = %q %q %v", head, arg, ok)
	}
	head, arg, ok = customcommandsTakeArgument("Echo   a  b ", "Echo")
	if !ok || arg != "a  b" {
		t.Errorf("takeArgument trim = %q %q %v", head, arg, ok)
	}
	head, arg, ok = customcommandsTakeArgument("My Cmd x", "my cmd")
	if !ok || head != "My Cmd" || arg != "x" {
		t.Errorf("takeArgument case = %q %q %v", head, arg, ok)
	}
	for _, c := range [][2]string{{"Echoes x", "echo"}, {"Ech x", "echo"}, {"", "echo"}} {
		if _, _, ok := customcommandsTakeArgument(c[0], c[1]); ok {
			t.Errorf("takeArgument(%q, %q) unexpectedly matched", c[0], c[1])
		}
	}
}

func TestCustomCommandsQuoteAndExpand(t *testing.T) {
	if got := customcommandsQuoteArg(""); got != `""` {
		t.Errorf("quoteArg empty = %s", got)
	}
	if got := customcommandsQuoteArg("a b"); got != `"a b"` {
		t.Errorf("quoteArg space = %s", got)
	}
	if got := customcommandsQuoteArg(`a"b`); got != `"a\"b"` {
		t.Errorf("quoteArg quote = %s", got)
	}
	if got := customcommandsQuoteArg(`a\`); got != `"a\\"` {
		t.Errorf("quoteArg trailing slash = %s", got)
	}
	if got := customcommandsExpand("echo {query}", "hi"); got != `echo "hi"` {
		t.Errorf("expand hi = %s", got)
	}
	if got := customcommandsExpand("echo {query}", ""); got != "echo " {
		t.Errorf("expand empty = %q", got)
	}
	if got := customcommandsExpand("!echo {query} {query}", "a b"); got != `echo "a b" "a b"` {
		t.Errorf("expand twice = %s", got)
	}
	if got := customcommandsExpand("! notepad", "ignored"); got != "notepad" {
		t.Errorf("expand bang = %s", got)
	}
	if got := customcommandsExpand("tool --q={query}", `x"y`); got != `tool --q="x\"y"` {
		t.Errorf("expand quoted = %s", got)
	}
}

func TestCustomCommandsScripts(t *testing.T) {
	cases := []struct{ path, ext, want string }{
		{`C:\s\a.ps1`, ".ps1", `powershell.exe -NoProfile -ExecutionPolicy Bypass -File "C:\s\a.ps1" {query}`},
		{`C:\s\a.cmd`, ".CMD", `cmd.exe /d /c call "C:\s\a.cmd" {query}`},
		{`C:\s\a.bat`, ".bat", `cmd.exe /d /c call "C:\s\a.bat" {query}`},
		{`C:\s\a.lnk`, ".lnk", `cmd.exe /d /c start "" "C:\s\a.lnk" {query}`},
		{`C:\s\a.exe`, ".exe", `"C:\s\a.exe" {query}`},
	}
	for _, c := range cases {
		if got := customcommandsScriptLine(c.path, c.ext); got != c.want {
			t.Errorf("scriptLine(%q, %q) = %q, want %q", c.path, c.ext, got, c.want)
		}
	}
	if got := customcommandsExpand(customcommandsScriptLine(`C:\s\a.exe`, ".exe"), "arg one"); got != `"C:\s\a.exe" "arg one"` {
		t.Errorf("expand exe = %s", got)
	}
	if got := customcommandsExpand(customcommandsScriptLine(`C:\s\a.exe`, ".exe"), ""); got != `"C:\s\a.exe" ` {
		t.Errorf("expand exe empty = %q", got)
	}

	dir := t.TempDir()
	for _, name := range []string{"b tool.ps1", "A Script.CMD", "readme.txt", "noext"} {
		if err := os.WriteFile(filepath.Join(dir, name), nil, 0o644); err != nil {
			t.Fatal(err)
		}
	}
	if err := os.Mkdir(filepath.Join(dir, "sub.exe"), 0o755); err != nil {
		t.Fatal(err)
	}
	scanned := customcommandsScanFolder(dir)
	if len(scanned) != 2 {
		t.Fatalf("scanFolder len = %d, want 2: %+v", len(scanned), scanned)
	}
	if scanned[0].name != "A Script" || scanned[0].id != "command:A Script" {
		t.Errorf("scanned[0] = %+v", scanned[0])
	}
	if scanned[1].name != "b tool" || !strings.HasPrefix(scanned[1].line, "powershell.exe") {
		t.Errorf("scanned[1] = %+v", scanned[1])
	}
	merged := []customCommandEntry{{name: "a script", line: "echo ini", id: "command:a script"}}
	merged = customcommandsAppendScripts(merged, dir)
	if len(merged) != 2 || merged[0].line != "echo ini" || merged[1].name != "b tool" {
		t.Errorf("appendScripts = %+v", merged)
	}
}

func TestCustomCommandsOutput(t *testing.T) {
	if got := customcommandsTailBytes("abcdef", 4); got != "cdef" {
		t.Errorf("tailBytes = %q", got)
	}
	if got := customcommandsTailBytes("abc", 10); got != "abc" {
		t.Errorf("tailBytes short = %q", got)
	}
	if got := customcommandsTailBytes("", 4); got != "" {
		t.Errorf("tailBytes empty = %q", got)
	}
	utf8Text := "\xE4\xBD\xA0\xE5\xA5\xBD"
	if got := customcommandsTailBytes(utf8Text, 3); got != utf8Text[3:] {
		t.Errorf("tailBytes utf8 3 = %q", got)
	}
	if got := customcommandsTailBytes(utf8Text, 4); got != utf8Text[3:] {
		t.Errorf("tailBytes utf8 4 = %q", got)
	}
	if got := customcommandsTailBytes(utf8Text, 6); got != utf8Text {
		t.Errorf("tailBytes utf8 6 = %q", got)
	}
	outLines := customcommandsPrepareOutput("one\r\ntwo\n\nthree\n", 100, 500)
	if len(outLines) != 4 || outLines[0] != "one" || outLines[1] != "two" || outLines[2] != "" || outLines[3] != "three" {
		t.Errorf("prepareOutput crlf = %q", outLines)
	}
	if got := customcommandsPrepareOutput("", 100, 500); len(got) != 0 {
		t.Errorf("prepareOutput empty = %q", got)
	}
	if got := customcommandsPrepareOutput("\n", 100, 500); len(got) != 1 || got[0] != "" {
		t.Errorf(`prepareOutput "\n" = %q`, got)
	}
	if got := customcommandsPrepareOutput("\n\n", 100, 500); len(got) != 2 || got[1] != "" {
		t.Errorf(`prepareOutput "\n\n" = %q`, got)
	}
	if got := customcommandsPrepareOutput("0123456789", 4, 500); len(got) != 1 || got[0] != "6789" {
		t.Errorf("prepareOutput clipped = %q", got)
	}
	if got := customcommandsPrepareOutput("a\nb\nc\n", 100, 2); len(got) != 2 || got[0] != "b" || got[1] != "c" {
		t.Errorf("prepareOutput capped = %q", got)
	}
	if got := customcommandsPrepareOutput(utf8Text+"\n", 100, 500); len(got) != 1 || got[0] != "\u4F60\u597D" {
		t.Errorf("prepareOutput utf8 = %q", got)
	}

	if runtime.GOOS != "windows" {
		return
	}
	captured := customcommandsCaptureOutput("cmd.exe /d /c echo hello", "", 4096, 5000)
	if !captured.started || captured.timedOut || captured.exitCode != 0 {
		t.Fatalf("captured = %+v", captured)
	}
	if len(captured.lines) != 1 || captured.lines[0] != "hello" {
		t.Errorf("captured lines = %q", captured.lines)
	}
	failed := customcommandsCaptureOutput(`Z:\no\such\nanocast-missing.exe`, "", 4096, 1000)
	if failed.started || failed.errText == "" {
		t.Errorf("failed run = %+v", failed)
	}
	timedOut := customcommandsCaptureOutput(`powershell.exe -NoProfile -Command "Start-Sleep -Seconds 5"`, "", 4096, 300)
	if !timedOut.started || !timedOut.timedOut {
		t.Errorf("timed out run = %+v", timedOut)
	}
}

func TestQuicklinksAndCustomCommandsFlow(t *testing.T) {
	dir := t.TempDir()
	settings := "[Quicklinks]\n" +
		"Search Google=https://www.google.com/search?q={query}\n" +
		`Notes=C:\Users\me\Notes` + "\n" +
		"[Commands]\n" +
		"Echo=cmd.exe /d /c echo {query}\n" +
		"!Bang=!cmd.exe /d /c echo hi\n" +
		"Plain=notepad.exe\n"
	if err := os.WriteFile(filepath.Join(dir, "settings.ini"), []byte(settings), 0o644); err != nil {
		t.Fatal(err)
	}
	scripts := filepath.Join(dir, "scripts")
	if err := os.MkdirAll(scripts, 0o755); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(filepath.Join(scripts, "Tool.cmd"), nil, 0o644); err != nil {
		t.Fatal(err)
	}

	l := newLauncherWith(dir)
	ids := map[string]command{}
	for _, c := range l.commands {
		ids[c.id] = c
	}
	for _, id := range []string{"quicklink:Search Google", "quicklink:Notes", "command:Echo", "command:!Bang", "command:Plain", "command:Tool"} {
		if _, ok := ids[id]; !ok {
			t.Errorf("missing command %q in %v", id, ids)
		}
	}
	if !ids["quicklink:Search Google"].keepOpen || ids["quicklink:Notes"].keepOpen {
		t.Error("quicklink keepOpen mismatch")
	}
	if !ids["command:Echo"].keepOpen || !ids["command:Tool"].keepOpen || ids["command:Plain"].keepOpen {
		t.Error("custom command keepOpen mismatch")
	}

	l.apps.Set(installed())
	l.query.Set("Search Google cats & dogs")
	rs := l.filterResults()
	found := false
	for _, r := range rs {
		if r.key == "quicklink:Search Google" {
			found = true
			if r.title != "Search Google" || r.right != "Quicklink" || r.section != "Quicklinks" || !r.record || !strings.Contains(r.action, "Open") {
				t.Errorf("quicklink argument row = %+v", r)
			}
		}
	}
	if !found {
		t.Fatalf("quicklink argument row missing: %v", titleList(rs))
	}

	l.query.Set("Echo hello")
	rs = l.filterResults()
	found = false
	for _, r := range rs {
		if r.key == "command:Echo" {
			found = true
			if r.section != "Commands" || !r.record {
				t.Errorf("custom argument row = %+v", r)
			}
		}
	}
	if !found {
		t.Fatalf("custom command argument row missing: %v", titleList(rs))
	}
}
