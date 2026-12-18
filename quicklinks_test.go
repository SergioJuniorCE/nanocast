package main

import (
	"strings"
	"testing"
	"time"
)

func qlSection(lines ...string) string {
	var b strings.Builder
	for _, line := range lines {
		b.WriteString(line)
		b.WriteByte(0)
	}
	return b.String()
}

func TestQuicklinksParseAndTokens(t *testing.T) {
	links := parseQuicklinks(qlSection(
		"Search Google=https://www.google.com/search?q={query}",
		"; comment",
		`Notes = C:\Users\me\Notes`,
		"broken",
		"Empty=   ",
	))
	if len(links) != 2 {
		t.Fatalf("parseQuicklinks len = %d, want 2", len(links))
	}
	if links[0].name != "Search Google" || links[0].target != "https://www.google.com/search?q={query}" {
		t.Errorf("links[0] = %+v", links[0])
	}
	if links[1].name != "Notes" || links[1].target != `C:\Users\me\Notes` {
		t.Errorf("links[1] = %+v", links[1])
	}
	if len(parseQuicklinks("")) != 0 {
		t.Error("empty section parsed entries")
	}

	if !quicklinksHasQuery("https://www.google.com/search?q={query}") ||
		!quicklinksHasQuery("https://example.com/{argument}") ||
		!quicklinksHasQuery(`https://example.com/?q={argument name="Repository"}`) ||
		!quicklinksHasQuery("https://example.com/?q={query | raw}") ||
		!quicklinksHasQuery(`C:\Docs\{query}`) {
		t.Error("hasQuery missed a query placeholder")
	}
	if quicklinksHasQuery("https://www.google.com/") ||
		quicklinksHasQuery("https://example.com/{clipboard}") ||
		quicklinksHasQuery("https://example.com/{date}") ||
		quicklinksHasQuery("https://example.com/{unknown}") ||
		quicklinksHasQuery(`C:\Docs\file.txt`) {
		t.Error("hasQuery reported a false positive")
	}
	if !quicklinksHasClipboard("https://example.com/?q={clipboard}") ||
		!quicklinksHasClipboard("https://example.com/?q={CLIPBOARD | raw}") ||
		quicklinksHasClipboard("https://example.com/?q={query}") {
		t.Error("hasClipboard mismatch")
	}

	cases := []struct {
		query, name, want string
		ok                bool
	}{
		{"Search Google cats", "Search Google", "cats", true},
		{"search google   hot dogs  ", "Search Google", "hot dogs", true},
		{"Search Google", "Search Google", "", true},
		{"Search Google   ", "Search Google", "", true},
		{"SearchGoogle cats", "Search Google", "", false},
		{"Search Googlex", "Search Google", "", false},
		{"Search", "Search Google", "", false},
		{"anything", "", "", false},
	}
	for _, c := range cases {
		got, ok := quicklinksArgumentFor(c.query, c.name)
		if ok != c.ok || got != c.want {
			t.Errorf("argumentFor(%q, %q) = (%q, %v), want (%q, %v)", c.query, c.name, got, ok, c.want, c.ok)
		}
	}

	if !quicklinksIsWebTarget("https://example.com/?q={query}") ||
		!quicklinksIsWebTarget("HTTP://example.com/") ||
		quicklinksIsWebTarget("file:///C:/Docs/{query}") ||
		quicklinksIsWebTarget(`C:\Docs\{query}`) ||
		quicklinksIsWebTarget("mailto:{query}") ||
		quicklinksIsWebTarget("ftp://host/{query}") {
		t.Error("isWebTarget mismatch")
	}

	enc := []struct{ in, want string }{
		{"cats & dogs", "cats%20%26%20dogs"},
		{"a/b?c=d", "a%2Fb%3Fc%3Dd"},
		{"AZaz09-_.~", "AZaz09-_.~"},
		{"caf\u00e9", "caf%C3%A9"},
		{"100%", "100%25"},
		{"", ""},
	}
	for _, c := range enc {
		if got := quicklinksPercentEncode(c.in); got != c.want {
			t.Errorf("percentEncode(%q) = %q, want %q", c.in, got, c.want)
		}
	}
}

func TestQuicklinksExpand(t *testing.T) {
	ctx := quicklinkContext{
		argument:  "cats & dogs",
		clipboard: "copied text",
		now:       time.Date(2026, 7, 24, 13, 5, 9, 0, time.Local),
	}
	cases := []struct{ target, want string }{
		{"https://www.google.com/search?q={query}", "https://www.google.com/search?q=cats%20%26%20dogs"},
		{"https://example.com/?q={argument}", "https://example.com/?q=cats%20%26%20dogs"},
		{`https://example.com/?q={argument name="Repository"}`, "https://example.com/?q=cats%20%26%20dogs"},
		{"https://example.com/?q={query | raw}", "https://example.com/?q=cats & dogs"},
		{"https://example.com/?q={query | uppercase}", "https://example.com/?q=CATS%20%26%20DOGS"},
		{"https://example.com/?q={query | lowercase}", "https://example.com/?q=cats%20%26%20dogs"},
		{"https://example.com/?q={query | trim}", "https://example.com/?q=cats%20%26%20dogs"},
		{"https://example.com/?q={query | percent-encode}", "https://example.com/?q=cats%20%26%20dogs"},
		{`C:\Docs\{query}.txt`, `C:\Docs\cats & dogs.txt`},
		{"mailto:{query}", "mailto:cats & dogs"},
		{"https://example.com/?q={clipboard}", "https://example.com/?q=copied%20text"},
		{`C:\Docs\{clipboard}.txt`, `C:\Docs\copied text.txt`},
		{"https://example.com/{unknown}", "https://example.com/{unknown}"},
		{"https://example.com/{broken", "https://example.com/{broken"},
		{"plain literal", "plain literal"},
		{`https://example.com/?q={argument default="fallback"}`, "https://example.com/?q=cats%20%26%20dogs"},
		{`C:\Notes\{date}.md`, `C:\Notes\2026-07-24.md`},
		{`C:\Notes\{date format="dd/MM/yyyy"}.md`, `C:\Notes\24/07/2026.md`},
		{`C:\Notes\{date format="yy-M-d"}.md`, `C:\Notes\26-7-24.md`},
		{`C:\Notes\{time}.md`, `C:\Notes\13:05.md`},
		{`C:\Notes\{time format="hh:mm:ss"}.md`, `C:\Notes\01:05:09.md`},
		{`C:\Notes\{datetime}.md`, `C:\Notes\2026-07-24 13:05.md`},
	}
	for _, c := range cases {
		if got := quicklinksExpand(c.target, ctx); got != c.want {
			t.Errorf("expand(%q) = %q, want %q", c.target, got, c.want)
		}
	}
	if got := quicklinksExpand(`https://example.com/?q={argument default="a b"}`, quicklinkContext{now: ctx.now}); got != "https://example.com/?q=a%20b" {
		t.Errorf("default argument = %q", got)
	}
	if quicklinksExpand(`C:\Notes\{day}.md`, ctx) == "" {
		t.Error("day placeholder expanded empty")
	}
}
