package main

import (
	"os"
	"path/filepath"
	"slices"
	"strings"
	"testing"
	"time"

	"github.com/egoist/mygo/ui"
)

func snippetTestContext() snippetContext {
	n := 0
	return snippetContext{
		ClipboardHistory: []string{"  newest  ", "older", "oldest"},
		Now:              time.Date(2026, time.July, 24, 13, 5, 0, 0, time.UTC),
		Locale:           "en-US",
		MakeUUID: func() string {
			n++
			return "uuid-" + string(rune('0'+n))
		},
	}
}

func TestSnippetParse(t *testing.T) {
	file := "; leading comment\n" +
		"[ Meeting Notes ]\n" +
		"keyword = !notes\n" +
		"---\n" +
		"Hello\r\n" +
		"world {date}\n" +
		"===\n" +
		"\n" +
		"[Signature]\n" +
		"---\n" +
		"Best,\n" +
		"===\n" +
		"[Broken\n" +
		"keyword=x\n"
	parsed := snippetParse(file)
	if len(parsed) != 2 {
		t.Fatalf("parsed %d snippets: %+v", len(parsed), parsed)
	}
	if parsed[0].Name != "Meeting Notes" || parsed[0].Keyword != "!notes" || parsed[0].Text != "Hello\r\nworld {date}" {
		t.Errorf("first snippet = %+v", parsed[0])
	}
	if parsed[1].Name != "Signature" || parsed[1].Keyword != "" || parsed[1].Text != "Best," {
		t.Errorf("second snippet = %+v", parsed[1])
	}

	bom := snippetParse("\uFEFF[One]\n---\n; not a comment\nCafé\n===")
	if len(bom) != 1 || bom[0].Name != "One" || bom[0].Text != "; not a comment\nCafé" {
		t.Errorf("BOM snippet = %+v", bom)
	}

	few := snippetParse("[A]\nkeyword=x\n[B]\n---\nline\n")
	if len(few) != 1 || few[0].Name != "B" || few[0].Text != "line" {
		t.Errorf("malformed snippet handling = %+v", few)
	}

	if len(snippetParse("")) != 0 || len(snippetParse("# comment\nnonsense\n")) != 0 {
		t.Error("comments or empty input produced snippets")
	}
}

func TestSnippetLoad(t *testing.T) {
	path := filepath.Join(t.TempDir(), "nanocast_snippets_test.ini")
	bytes := []byte("\xEF\xBB\xBF[Hi]\nkeyword=!hi\n---\nCafé\n===\n")
	if err := os.WriteFile(path, bytes, 0o644); err != nil {
		t.Fatal(err)
	}
	loaded := snippetLoad(path)
	if len(loaded) != 1 || loaded[0].Name != "Hi" || loaded[0].Keyword != "!hi" || loaded[0].Text != "Café" {
		t.Errorf("loaded = %+v", loaded)
	}
	if got := snippetLoad(filepath.Join(t.TempDir(), "does-not-exist.ini")); len(got) != 0 {
		t.Errorf("missing file loaded %+v", got)
	}
}

func TestSnippetSearch(t *testing.T) {
	all := []Snippet{
		{Name: "Meeting Notes", Keyword: "!notes", Text: "Line one\nLine two"},
		{Name: "Signature", Keyword: "", Text: "Best,\nAlex"},
		{Name: "Café", Keyword: "!coffee", Text: "Espresso"},
	}
	if got := snippetSearch(all, "   "); !slices.Equal(got, []int{0, 1, 2}) {
		t.Errorf("empty search = %v", got)
	}
	if got := snippetSearch(all, "meet"); len(got) != 1 || got[0] != 0 {
		t.Errorf("meet = %v", got)
	}
	if got := snippetSearch(all, "!coffee"); len(got) != 1 || got[0] != 2 {
		t.Errorf("!coffee = %v", got)
	}
	if got := snippetSearch(all, "Café"); len(got) == 0 || got[0] != 2 {
		t.Errorf("Café = %v", got)
	}
	if got := snippetSearch(all, "cafe"); len(got) != 1 {
		t.Errorf("cafe = %v", got)
	}
	if got := snippetSearch(all, "zzzz"); len(got) != 0 {
		t.Errorf("zzzz = %v", got)
	}
	if got := snippetPreview("\n  hello \t\r\n  world  ", 200); got != "hello world" {
		t.Errorf("preview = %q", got)
	}
}

func TestSnippetExpand(t *testing.T) {
	ctx := snippetTestContext()
	check := func(input, want string) {
		t.Helper()
		if got := snippetExpandText(input, ctx).Text; got != want {
			t.Errorf("expand(%q) = %q, want %q", input, got, want)
		}
	}
	check("{clipboard}", "  newest  ")
	check("{clipboard offset=1}|{clipboard offset=2}", "older|oldest")
	check("{clipboard offset=9}", "")
	check("{clipboard | trim | uppercase}", "NEWEST")
	check("{clipboard | raw}", "  newest  ")

	enc := snippetTestContext()
	enc.ClipboardHistory = []string{"a b/c?d&e=f~g-h"}
	if got := snippetExpandText("{clipboard | percent-encode}", enc).Text; got != "a%20b%2Fc%3Fd%26e%3Df~g-h" {
		t.Errorf("percent-encode = %q", got)
	}
	enc.ClipboardHistory = []string{"a\"b\\c\nd"}
	if got := snippetExpandText("{clipboard | json-stringify}", enc).Text; got != `a\"b\\c\nd` {
		t.Errorf("json-stringify = %q", got)
	}

	ids := snippetTestContext()
	uuidCount := 0
	ids.MakeUUID = func() string {
		uuidCount++
		return "u" + string(rune('0'+uuidCount))
	}
	if got := snippetExpandText("{uuid}|{uuid}", ids).Text; got != "u1|u2" {
		t.Errorf("uuid = %q", got)
	}

	check("{date}", "Jul 24, 2026")
	check("{time}", "1:05 PM")
	check("{datetime}", "Jul 24, 2026 1:05 PM")
	check("{day}", "Friday")
	check(`{date format="yyyy-MM-dd"}`, "2026-07-24")
	check("{date format=MMMM d, yyyy}", "July 24, 2026")
	check("{date format=MMM d offset=+1d}", "Jul 25")
	check(`{date offset="+2y +5M"}`, "Dec 24, 2028")
	check(`{time offset="+3h +30m"}`, "4:35 PM")
	check(`{date format="yyyy|MM"}`, "2026|07")
	check("{date format=\u201Cyyyy|MM\u201D}", "2026|07")
	check(`{"generated":"{date}"}|struct { value: {time} }`, `{"generated":"Jul 24, 2026"}|struct { value: 1:05 PM }`)

	invalid := []string{
		`{date offset="+1w"}`, `{date offset="d"}`, `{date format="yyyy" locale="fr-FR"}`,
		`{date format=}`, `{clipboard offset=-1}`, `{clipboard | shout}`, `{cursor | uppercase}`,
		`{weather}`, `{date style="long"}`, `{date offset="+1d" offset="+2d"}`,
		`{date format="yyyy}`, `{uuid offset=1}`,
	}
	for _, token := range invalid {
		if got := snippetExpandText(token, ctx).Text; got != token {
			t.Errorf("invalid %q expanded to %q", token, got)
		}
	}

	cursor := snippetExpandText("A{cursor}B{cursor}", ctx)
	if cursor.Text != "AB" || cursor.CursorOffsetFromEnd == nil || *cursor.CursorOffsetFromEnd != 1 {
		t.Errorf("cursor = %+v", cursor)
	}
	end := snippetExpandText("ab{cursor}", ctx)
	if end.Text != "ab" || end.CursorOffsetFromEnd == nil || *end.CursorOffsetFromEnd != 0 {
		t.Errorf("end cursor = %+v", end)
	}
	if snippetExpandText("ab", ctx).CursorOffsetFromEnd != nil {
		t.Error("no cursor reported an offset")
	}
	emoji := snippetExpandText("\U0001F642{cursor}x", ctx)
	if emoji.CursorOffsetFromEnd == nil || *emoji.CursorOffsetFromEnd != 1 {
		t.Errorf("emoji cursor = %+v", emoji)
	}
	crlf := snippetExpandText("{cursor}a\r\nb", ctx)
	if crlf.Text != "a\r\nb" || crlf.CursorOffsetFromEnd == nil || *crlf.CursorOffsetFromEnd != 3 {
		t.Errorf("crlf cursor = %+v", crlf)
	}

	s := Snippet{Name: "Name", Keyword: "!kw", Text: "{clipboard | trim}!"}
	if got := snippetExpand(s, ctx).Text; got != "newest!" {
		t.Errorf("expand snippet = %q", got)
	}
}

func TestSnippetKeywords(t *testing.T) {
	list := []snippetKeyword{
		{snippet: 0, value: "bc"},
		{snippet: 1, value: "abc"},
		{snippet: 2, value: "!DUP"},
		{snippet: 3, value: "!dup"},
		{snippet: 4, value: "  !trim  "},
		{snippet: 5, value: strings.Repeat("x", snippetKeywordMaximumBufferLength+1)},
	}
	var m snippetKeywordMatcher
	m.update(list)

	hit, ok := m.process(snippetTextInput("abc"), 1000)
	if !ok || hit.snippet != 1 || hit.keyword != "abc" || hit.deletionCount != 3 {
		t.Errorf("abc hit = %+v %v", hit, ok)
	}
	hit, ok = m.process(snippetTextInput("!DuP"), 1001)
	if !ok || hit.snippet != 2 || hit.deletionCount != 4 {
		t.Errorf("!DuP hit = %+v %v", hit, ok)
	}
	hit, ok = m.process(snippetTextInput("!trim"), 1001.5)
	if !ok || hit.snippet != 4 || hit.keyword != "!trim" || hit.deletionCount != 5 {
		t.Errorf("!trim hit = %+v %v", hit, ok)
	}
	if len(m.keywords) != 5 {
		t.Errorf("keywords = %d, want 5", len(m.keywords))
	}

	m.reset()
	if _, ok := m.process(snippetTextInput("!du"), 1002); ok {
		t.Error("partial keyword matched")
	}
	if _, ok := m.process(snippetIgnoredInput(), 1002.5); ok {
		t.Error("ignored input matched")
	}
	if hit, ok := m.process(snippetTextInput("p"), 1003); !ok || hit.snippet != 2 {
		t.Errorf("!dup hit = %+v %v", hit, ok)
	}

	m.reset()
	if _, ok := m.process(snippetTextInput("!dux"), 1060); ok {
		t.Error("partial !dux matched")
	}
	if _, ok := m.process(snippetDeleteInput(), 1061); ok {
		t.Error("delete matched")
	}
	if hit, ok := m.process(snippetTextInput("p"), 1062); !ok || hit.snippet != 2 {
		t.Errorf("!dup after backspace = %+v %v", hit, ok)
	}

	m.reset()
	if _, ok := m.process(snippetTextInput("a"), 1040); ok {
		t.Error("a matched")
	}
	if hit, ok := m.process(snippetTextInput("bc"), 1056); !ok || hit.snippet != 0 {
		t.Errorf("abc timeout hit = %+v %v", hit, ok)
	}

	m.reset()
	if _, ok := m.process(snippetTextInput("!du"), 1070); ok {
		t.Error("!du matched before reset")
	}
	if _, ok := m.process(snippetResetInput(), 1071); ok {
		t.Error("reset matched")
	}
	if len(m.buffer) != 0 {
		t.Error("reset left buffer")
	}
	if hit, ok := m.process(snippetTextInput("!dup"), 1072); !ok || hit.snippet != 2 {
		t.Errorf("!dup after reset = %+v %v", hit, ok)
	}

	m.reset()
	if _, ok := m.process(snippetTextInput(strings.Repeat("x", 300)), 1080); ok {
		t.Error("long input matched")
	}
	if len(m.buffer) != snippetKeywordMaximumBufferLength {
		t.Errorf("buffer length = %d", len(m.buffer))
	}
	m.reset()
	if len(m.buffer) != 0 {
		t.Error("buffer not empty")
	}
	if _, ok := m.process(snippetTextInput("!du"), 1081); ok {
		t.Error("!du matched")
	}
	m.reset()
	if _, ok := m.process(snippetTextInput("p"), 1082); ok {
		t.Error("stray p matched after focus change")
	}
	if hit, ok := m.process(snippetTextInput("!DUP"), 1083); !ok || hit.snippet != 2 {
		t.Errorf("!DUP hit = %+v %v", hit, ok)
	}

	if !snippetIsKeywordResetKey(vkReturn) || !snippetIsKeywordResetKey(vkTab) ||
		!snippetIsKeywordResetKey(vkEscape) || !snippetIsKeywordResetKey(vkLeft) ||
		!snippetIsKeywordResetKey(vkDown) || !snippetIsKeywordResetKey(vkDelete) ||
		snippetIsKeywordResetKey('A') || snippetIsKeywordResetKey(vkBack) {
		t.Error("keyword reset key classification wrong")
	}
	if !snippetIsModifierKey(vkShift) || !snippetIsModifierKey(vkControl) || snippetIsModifierKey('A') {
		t.Error("modifier key classification wrong")
	}
}

func TestSnippetSettingsAndScreen(t *testing.T) {
	dir := t.TempDir()
	configureSettings(dir)
	if got := snippetSetting(dir, "General", "snippetKeywords"); got != "" {
		t.Errorf("missing settings value = %q", got)
	}
	if err := os.WriteFile(filepath.Join(dir, "settings.ini"),
		[]byte("[General]\nsnippetKeywords=on\n[Other]\nsnippetKeywords=0\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	reloadSettingsFile()
	if got := snippetSetting(dir, "General", "snippetKeywords"); !snippetSettingEnabled(got) {
		t.Errorf("snippetKeywords = %q", got)
	}

	l := testLauncher(t)
	if err := os.WriteFile(filepath.Join(l.configDir, "snippets.ini"),
		[]byte("[Signature]\nkeyword=!sig\n---\nBest,\nAlex\n===\n\n[Meeting]\n---\nNotes {date}\n===\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	l.snippetsOpenScreen()
	if sc := l.topScreen(); sc == nil || sc.title != "Snippets" || sc.placeholder != "Search snippets…" {
		t.Fatalf("snippets screen = %+v", l.topScreen())
	}
	if rs := l.filterResults(); len(rs) != 2 || rs[0].title != "Signature" || rs[0].section != "Snippets" || rs[0].action != "Paste Snippet" {
		t.Errorf("snippets rows = %+v", rs)
	}
	l.query.Set("sig")
	if rs := l.filterResults(); len(rs) != 1 || rs[0].title != "Signature" || !strings.Contains(rs[0].right, "Best, Alex") {
		t.Errorf("sig rows = %+v", rs)
	}
	l.pop()
}

func TestSnippetClipboardHistoryAndCopyShortcut(t *testing.T) {
	l := testLauncher(t)
	c := clipStateFor(l)
	c.ensureLoaded()
	c.store.add("older clip", 1)
	c.store.add("newest clip", 2)
	savedRead := snippetReadClipboard
	defer func() { snippetReadClipboard = savedRead }()
	snippetReadClipboard = func() string { return "current clip" }
	got := snippetContextForLauncher(l).ClipboardHistory
	want := []string{"current clip", "newest clip", "older clip"}
	if !slices.Equal(got, want) {
		t.Errorf("clipboard history = %q, want %q", got, want)
	}
	snippetReadClipboard = func() string { return "newest clip" }
	got = snippetContextForLauncher(l).ClipboardHistory
	want = []string{"newest clip", "older clip"}
	if !slices.Equal(got, want) {
		t.Errorf("deduped clipboard history = %q, want %q", got, want)
	}
	if err := os.WriteFile(filepath.Join(l.configDir, "snippets.ini"),
		[]byte("[Pair]\n---\n{clipboard}|{clipboard offset=1}\n===\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	copied, hidden := "", 0
	l.copyText = func(s string) { copied = s }
	l.hide = func() { hidden++ }
	l.snippetsOpenScreen()
	tt := ui.NewTester(l.view, width, height)
	tt.Frame()
	tt.Key(ui.Ctrl, ui.KeyEnter)
	if copied != "newest clip|older clip" {
		t.Errorf("Ctrl+Enter copied %q", copied)
	}
	if hidden != 1 {
		t.Errorf("Ctrl+Enter hid %d times", hidden)
	}
	tt.Close()
}

func TestSnippetKeywordSettingReloadsFromCache(t *testing.T) {
	dir := t.TempDir()
	l := newLauncherWith(dir)
	if snippetKeywordExpansionEnabled() {
		t.Fatal("snippet keywords should default off")
	}
	if err := setSetting("General", "snippetKeywords", "on"); err != nil {
		t.Fatal(err)
	}
	if !snippetKeywordExpansionEnabled() {
		t.Error("snippetKeywords=on not seen through settings cache")
	}
	if err := setSetting("General", "snippetKeywords", "0"); err != nil {
		t.Fatal(err)
	}
	if snippetKeywordExpansionEnabled() {
		t.Error("snippetKeywords=0 still enabled")
	}
	_ = l
}
