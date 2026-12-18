package main

import (
	"os"
	"path/filepath"
	"testing"
	"time"
)

func runNotePlan(t *testing.T, source string, plan noteEditPlan) string {
	t.Helper()
	if !plan.valid {
		t.Fatalf("plan is not valid for %q", source)
	}
	return noteReplaceRange(source, plan.rng, plan.replacement)
}

func TestNotesParser(t *testing.T) {
	source := "# Title\n" +
		"- [ ] task\n" +
		"- item\n" +
		"> quote\n" +
		"```cpp\n" +
		"code\n" +
		"```\n" +
		"| a | b |\n" +
		"| - | - |\n" +
		"| c | d |\n" +
		"---\n"
	md := parseNoteMarkdown(source)
	if len(md.lines) != 12 {
		t.Fatalf("lines = %d, want 12", len(md.lines))
	}
	line0 := md.lines[0]
	if line0.kind.typ != noteLineHeading || line0.kind.headingLevel != 1 {
		t.Errorf("line 0 = %+v", line0.kind)
	}
	if line0.content.location != 2 || string(md.units[2:7]) != "Title" {
		t.Errorf("line 0 content = %+v %q", line0.content, string(md.units[2:7]))
	}
	line1 := md.lines[1]
	if line1.kind.typ != noteLineTask || line1.kind.checked {
		t.Errorf("line 1 = %+v", line1.kind)
	}
	if line1.level != 0 || line1.checkbox == nil || line1.checkbox.location != 10 {
		t.Errorf("line 1 checkbox = %+v level %d", line1.checkbox, line1.level)
	}
	if line1.marker == nil || line1.marker.length != 6 {
		t.Errorf("line 1 marker = %+v", line1.marker)
	}
	if md.lines[2].kind.typ != noteLineBullet {
		t.Errorf("line 2 = %+v", md.lines[2].kind)
	}
	if md.lines[3].kind.typ != noteLineQuote || md.lines[3].kind.quoteDepth != 1 {
		t.Errorf("line 3 = %+v", md.lines[3].kind)
	}
	if md.lines[4].kind.typ != noteLineFenceOpen || md.lines[4].kind.language != "cpp" {
		t.Errorf("line 4 = %+v", md.lines[4].kind)
	}
	if md.lines[5].kind.typ != noteLineCode {
		t.Errorf("line 5 = %+v", md.lines[5].kind)
	}
	if md.lines[6].kind.typ != noteLineFenceClose {
		t.Errorf("line 6 = %+v", md.lines[6].kind)
	}
	if len(md.fenceBlocks) != 1 || md.fenceBlocks[0] != [2]int{4, 6} {
		t.Errorf("fence blocks = %v", md.fenceBlocks)
	}
	for _, i := range []int{7, 8, 9} {
		if md.lines[i].kind.typ != noteLineTable {
			t.Errorf("line %d = %+v, want table", i, md.lines[i].kind)
		}
	}
	if md.lines[10].kind.typ != noteLineRule {
		t.Errorf("line 10 = %+v", md.lines[10].kind)
	}
	if md.lines[11].kind.typ != noteLineBlank {
		t.Errorf("line 11 = %+v", md.lines[11].kind)
	}

	ordered := parseNoteMarkdown("1. first\n2) second\n")
	if ordered.lines[0].kind.typ != noteLineOrdered || ordered.lines[0].kind.orderedNumber != 1 {
		t.Errorf("ordered[0] = %+v", ordered.lines[0].kind)
	}
	if ordered.lines[1].kind.typ != noteLineOrdered || ordered.lines[1].kind.orderedNumber != 2 {
		t.Errorf("ordered[1] = %+v", ordered.lines[1].kind)
	}

	nested := parseNoteMarkdown("- a\n  - b\n\t- c\n")
	if nested.lines[0].level != 0 || nested.lines[1].level != 1 || nested.lines[2].level != 2 {
		t.Errorf("nested levels = %d %d %d", nested.lines[0].level, nested.lines[1].level, nested.lines[2].level)
	}
	dedent := parseNoteMarkdown("- a\n    - b\n- c\n")
	if dedent.lines[1].level != 1 || dedent.lines[2].level != 0 {
		t.Errorf("dedent levels = %d %d", dedent.lines[1].level, dedent.lines[2].level)
	}

	task := parseNoteMarkdown("- [x] done\n- [ ] todo\n")
	if !task.lines[0].kind.checked || task.lines[1].kind.checked {
		t.Errorf("task checked = %v %v", task.lines[0].kind.checked, task.lines[1].kind.checked)
	}

	crlf := parseNoteMarkdown("one\r\ntwo\r\n")
	if len(crlf.lines) != 3 || crlf.lines[0].rng.length != 5 || crlf.lines[1].rng.location != 5 {
		t.Errorf("crlf lines = %+v", crlf.lines)
	}

	empty := parseNoteMarkdown("")
	if len(empty.lines) != 1 || empty.lines[0].kind.typ != noteLineBlank {
		t.Errorf("empty lines = %+v", empty.lines)
	}

	notTable := parseNoteMarkdown("| a | b |\n| - |\n")
	if notTable.lines[0].kind.typ != noteLineParagraph {
		t.Errorf("notTable[0] = %+v", notTable.lines[0].kind)
	}

	fence := parseNoteMarkdown("~~~\ncode\n~~~\n")
	if fence.lines[0].kind.typ != noteLineFenceOpen || fence.lines[1].kind.typ != noteLineCode {
		t.Errorf("fence lines = %+v %+v", fence.lines[0].kind, fence.lines[1].kind)
	}
	if fence.lines[2].kind.typ != noteLineFenceClose {
		t.Errorf("fence close = %+v", fence.lines[2].kind)
	}
	unclosed := parseNoteMarkdown("```\ncode\n")
	if len(unclosed.fenceBlocks) != 1 || unclosed.fenceBlocks[0] != [2]int{0, 1} {
		t.Errorf("unclosed fence blocks = %v", unclosed.fenceBlocks)
	}
}

func TestNotesInlines(t *testing.T) {
	para := func(text string, lineIndex ...int) []noteInline {
		idx := 0
		if len(lineIndex) > 0 {
			idx = lineIndex[0]
		}
		md := parseNoteMarkdown(text)
		return md.inlinesOf(&md.lines[idx])
	}

	strong := para("**bold**")
	if len(strong) != 1 || strong[0].typ != noteInlineStrong {
		t.Fatalf("strong = %+v", strong)
	}
	if strong[0].rng != (noteRange{0, 8}) || strong[0].content != (noteRange{2, 4}) {
		t.Errorf("strong ranges = %+v %+v", strong[0].rng, strong[0].content)
	}
	if len(strong[0].markers) != 2 || strong[0].markers[1] != (noteRange{6, 2}) {
		t.Errorf("strong markers = %+v", strong[0].markers)
	}

	triple := para("***both***")
	if len(triple) != 1 || triple[0].typ != noteInlineStrongEmphasis {
		t.Fatalf("triple = %+v", triple)
	}
	if triple[0].content != (noteRange{3, 4}) {
		t.Errorf("triple content = %+v", triple[0].content)
	}

	emph := para("_em_ and *it* and ~~del~~")
	if len(emph) != 3 {
		t.Fatalf("emph = %+v", emph)
	}
	if emph[0].typ != noteInlineEmphasis || emph[1].typ != noteInlineEmphasis || emph[2].typ != noteInlineStrikethrough {
		t.Errorf("emph types = %+v", emph)
	}

	code := para("`a` and ``b`c``")
	if len(code) != 2 || code[0].typ != noteInlineCode || code[1].typ != noteInlineCode {
		t.Fatalf("code = %+v", code)
	}
	if code[1].content != (noteRange{10, 3}) {
		t.Errorf("code[1] content = %+v", code[1].content)
	}

	link := para("a [link](https://x.com) b")
	if len(link) != 1 || link[0].typ != noteInlineLink {
		t.Fatalf("link = %+v", link)
	}
	if link[0].destination != "https://x.com" {
		t.Errorf("destination = %q", link[0].destination)
	}
	if link[0].content != (noteRange{3, 4}) {
		t.Errorf("link content = %+v", link[0].content)
	}
	if len(link[0].markers) != 2 {
		t.Errorf("link markers = %+v", link[0].markers)
	}

	nested := para("[**bold**](u)")
	if len(nested) != 2 {
		t.Fatalf("nested = %+v", nested)
	}
	sawLink, sawStrong := false, false
	for _, span := range nested {
		if span.typ == noteInlineLink {
			sawLink = true
		}
		if span.typ == noteInlineStrong {
			sawStrong = true
		}
	}
	if !sawLink || !sawStrong {
		t.Errorf("nested spans = %+v", nested)
	}

	autoLink := para("see https://example.com. ok")
	if len(autoLink) != 1 || autoLink[0].typ != noteInlineAutolink {
		t.Fatalf("autolink = %+v", autoLink)
	}
	if autoLink[0].content.location != 4 || autoLink[0].content.length != 19 {
		t.Errorf("autolink content = %+v", autoLink[0].content)
	}

	if got := para("snake_case_word"); len(got) != 0 {
		t.Errorf("snake_case_word = %+v", got)
	}
	if got := para(`\*not\*`); len(got) != 0 {
		t.Errorf("escaped = %+v", got)
	}
	if got := para("![alt](image.png)"); len(got) != 0 {
		t.Errorf("image = %+v", got)
	}
	if got := para("a*b*c"); len(got) != 1 {
		t.Errorf("a*b*c = %+v", got)
	}
	if got := para("``unclosed"); len(got) != 0 {
		t.Errorf("unclosed code = %+v", got)
	}
}

func TestNotesTitle(t *testing.T) {
	for _, title := range []string{"Untitled", "Untitled 2", "Untitled 12"} {
		if !noteIsUnnamed(title) {
			t.Errorf("noteIsUnnamed(%q) = false", title)
		}
	}
	for _, title := range []string{"Untitled 2a", "Untitledx", "My Note"} {
		if noteIsUnnamed(title) {
			t.Errorf("noteIsUnnamed(%q) = true", title)
		}
	}
	if noteDisplayName("Untitled 3") != "Untitled 3" || noteDisplayName("My Note") != "My Note" {
		t.Error("noteDisplayName mismatch")
	}

	checkFirstLine := func(source, want string, ok bool) {
		t.Helper()
		got, gotOK := noteFirstLine(source)
		if got != want || gotOK != ok {
			t.Errorf("noteFirstLine(%q) = %q, %v; want %q, %v", source, got, gotOK, want, ok)
		}
	}
	checkFirstLine("", "", false)
	checkFirstLine("\n\n   \n", "", false)
	checkFirstLine("# **Hello** *world*", "Hello world", true)
	checkFirstLine("- [ ] buy milk", "buy milk", true)
	checkFirstLine("> quote [link](url)", "quote link", true)
	checkFirstLine("---\n## Real Title", "Real Title", true)
	long := ""
	for i := 0; i < 200; i++ {
		long += "x"
	}
	got, ok := noteFirstLine(long)
	if !ok || len([]rune(got)) != 120 {
		t.Errorf("long first line = %d runes, ok %v", len([]rune(got)), ok)
	}
}

func TestNotesNaming(t *testing.T) {
	valid := map[string]string{
		"  My Note  ": "My Note",
		"Note.md":    "Note",
		"note.MD":    "note",
		"Notes 2026": "Notes 2026",
	}
	for raw, want := range valid {
		got, ok := noteValidatedTitle(raw)
		if !ok || got != want {
			t.Errorf("noteValidatedTitle(%q) = %q, %v; want %q", raw, got, ok, want)
		}
	}
	for _, raw := range []string{"  .md  ", "", ".", "..", ".hidden", "a/b", `a\b`, "a:b", "a?b", "CON", "nul", "COM1"} {
		if got, ok := noteValidatedTitle(raw); ok {
			t.Errorf("noteValidatedTitle(%q) = %q, want invalid", raw, got)
		}
	}

	if got := noteUniqueCandidate("Untitled", 1); got != "Untitled.md" {
		t.Errorf("uniqueCandidate 1 = %q", got)
	}
	if got := noteUniqueCandidate("Untitled", 2); got != "Untitled 2.md" {
		t.Errorf("uniqueCandidate 2 = %q", got)
	}
	if got := noteChooseUniqueName("Untitled", []string{"Untitled.md", "untitled 2.md"}, ""); got != "Untitled 3.md" {
		t.Errorf("chooseUniqueName collision = %q", got)
	}
	if got := noteChooseUniqueName("Untitled", []string{"Untitled.md"}, "Untitled.md"); got != "Untitled.md" {
		t.Errorf("chooseUniqueName self = %q", got)
	}
	if got := noteChooseUniqueName("My Note", []string{"my note.md"}, "my note.md"); got != "My Note.md" {
		t.Errorf("chooseUniqueName self case = %q", got)
	}
	if got := noteChooseUniqueName("CAF\u00c9", []string{"cafe.md"}, ""); got != "CAF\u00c9 2.md" {
		t.Errorf("chooseUniqueName accented = %q", got)
	}

	for _, id := range []string{"Untitled.md", "Note.MD"} {
		if !noteValidNoteID(id) {
			t.Errorf("noteValidNoteID(%q) = false", id)
		}
	}
	for _, id := range []string{"a/b.md", `a\b.md`, "a.txt", ".."} {
		if noteValidNoteID(id) {
			t.Errorf("noteValidNoteID(%q) = true", id)
		}
	}
}

func TestNotesStorage(t *testing.T) {
	root := t.TempDir()
	dir := filepath.Join(root, "notes")
	if !noteEnsureDir(dir) {
		t.Fatal("noteEnsureDir failed")
	}
	if got := noteList(dir); len(got) != 0 {
		t.Fatalf("list empty = %+v", got)
	}

	first, ok := noteCreate(dir, "Untitled", "")
	if !ok || first.id != "Untitled.md" {
		t.Fatalf("first = %+v, %v", first, ok)
	}
	second, ok := noteCreate(dir, "Untitled", "")
	if !ok || second.id != "Untitled 2.md" {
		t.Fatalf("second = %+v, %v", second, ok)
	}
	named, ok := noteCreate(dir, "Project Plan.md", "# Plan\n")
	if !ok || named.id != "Project Plan.md" {
		t.Fatalf("named = %+v, %v", named, ok)
	}

	unicode := "h\u00e9llo \u2192 \u4e16\u754c\nline two"
	if !noteSave(dir, "Untitled.md", unicode) {
		t.Fatal("save unicode failed")
	}
	if loaded, ok := noteRead(dir, "Untitled.md"); !ok || loaded != unicode {
		t.Errorf("read unicode = %q, %v", loaded, ok)
	}
	if _, ok := noteRead(dir, "../x.md"); ok {
		t.Error("read ../x.md succeeded")
	}

	// Invalid UTF-8 is unreadable, not silently replaced.
	if err := os.WriteFile(filepath.Join(dir, "Bad.md"), []byte{0xC3, '(', '\n'}, 0o644); err != nil {
		t.Fatal(err)
	}
	if _, ok := noteRead(dir, "Bad.md"); ok {
		t.Error("invalid UTF-8 note was readable")
	}

	summaries := noteList(dir)
	if len(summaries) != 4 {
		t.Fatalf("summaries = %d: %+v", len(summaries), summaries)
	}
	byID := func(id string) *noteSummary {
		for i := range summaries {
			if summaries[i].id == id {
				return &summaries[i]
			}
		}
		return nil
	}
	untitled := byID("Untitled.md")
	if untitled == nil || !untitled.hasFirstLine || untitled.firstLine != "h\u00e9llo \u2192 \u4e16\u754c" {
		t.Errorf("untitled summary = %+v", untitled)
	}
	if untitled != nil && untitled.displayTitle() != "h\u00e9llo \u2192 \u4e16\u754c" {
		t.Errorf("untitled display title = %q", untitled.displayTitle())
	}
	plan := byID("Project Plan.md")
	if plan == nil || plan.hasFirstLine || plan.displayTitle() != "Project Plan" {
		t.Errorf("plan summary = %+v", plan)
	}

	// Newest edit sorts first.
	path := filepath.Join(dir, "Project Plan.md")
	ahead := time.Now().Add(time.Minute)
	if err := os.Chtimes(path, ahead, ahead); err != nil {
		t.Fatal(err)
	}
	summaries = noteList(dir)
	if summaries[0].id != "Project Plan.md" {
		t.Errorf("sorted first = %q, want Project Plan.md", summaries[0].id)
	}
	if summaries[len(summaries)-1].id == "Project Plan.md" {
		t.Errorf("sorted last = %q", summaries[len(summaries)-1].id)
	}
}

func TestNotesRename(t *testing.T) {
	dir := filepath.Join(t.TempDir(), "notes")
	if !noteEnsureDir(dir) {
		t.Fatal("noteEnsureDir failed")
	}
	first, ok1 := noteCreate(dir, "Untitled", "body one")
	other, ok2 := noteCreate(dir, "Other", "body two")
	cased, ok3 := noteCreate(dir, "Case", "body case")
	if !ok1 || !ok2 || !ok3 {
		t.Fatalf("create failed: %v %v %v", ok1, ok2, ok3)
	}

	renamed, ok := noteRename(dir, first.id, "New Name")
	if !ok || renamed != "New Name.md" {
		t.Fatalf("rename = %q, %v", renamed, ok)
	}
	if _, ok := noteRead(dir, first.id); ok {
		t.Error("old note still readable")
	}
	if moved, ok := noteRead(dir, renamed); !ok || moved != "body one" {
		t.Errorf("moved content = %q, %v", moved, ok)
	}

	collided, ok := noteRename(dir, other.id, "New Name")
	if !ok || collided != "New Name 2.md" {
		t.Fatalf("collided = %q, %v", collided, ok)
	}
	if text, ok := noteRead(dir, collided); !ok || text != "body two" {
		t.Errorf("collided content = %q, %v", text, ok)
	}

	if _, ok := noteRename(dir, renamed, "   "); ok {
		t.Error("blank rename succeeded")
	}
	if _, ok := noteRename(dir, renamed, "a/b"); ok {
		t.Error("slash rename succeeded")
	}
	if _, ok := noteRename(dir, "missing.md", "Fine"); ok {
		t.Error("missing rename succeeded")
	}
	if _, ok := noteRename(dir, "../x.md", "Fine"); ok {
		t.Error("traversal rename succeeded")
	}
	if _, ok := noteRead(dir, renamed); !ok {
		t.Error("renamed note lost after failed renames")
	}

	if got, ok := noteRename(dir, renamed, "New Name.md"); !ok || got != renamed {
		t.Errorf("unchanged rename = %q, %v", got, ok)
	}
	if got, ok := noteRename(dir, cased.id, "case"); !ok || got != "case.md" {
		t.Errorf("case rename = %q, %v", got, ok)
	}
	if text, ok := noteRead(dir, "case.md"); !ok || text != "body case" {
		t.Errorf("case content = %q, %v", text, ok)
	}
}

func TestNotesSearch(t *testing.T) {
	alpha := noteSummary{id: "Untitled.md", title: "Untitled", firstLine: "Alpha Project", hasFirstLine: true, modified: 100}
	other := noteSummary{id: "Other.md", title: "Other", modified: 200}

	q := noteMakeQuery("  alpha   beta ")
	if len(q.terms) != 2 || q.terms[0] != "alpha" || q.terms[1] != "beta" {
		t.Errorf("query terms = %+v", q.terms)
	}
	if !noteMakeQuery("   ").empty() {
		t.Error("blank query not empty")
	}

	sourceText := "body about BETA and caf\u00e9"
	if score, ok := noteScoreNote(noteMakeQuery("alpha beta"), alpha, sourceText, true); !ok || score < 1000000 || score >= 2000000 {
		t.Errorf("titleAndBody = %d, %v", score, ok)
	}
	if score, ok := noteScoreNote(noteMakeQuery("alpha project"), alpha, "", false); !ok || score < 2000000 {
		t.Errorf("allTitle = %d, %v", score, ok)
	}
	if score, ok := noteScoreNote(noteMakeQuery("cafe"), other, sourceText, true); !ok || score < 0 || score >= 1000000 {
		t.Errorf("bodyOnly = %d, %v", score, ok)
	}
	if _, ok := noteScoreNote(noteMakeQuery("alpha"), other, sourceText, true); ok {
		t.Error("missing matched")
	}
	if _, ok := noteScoreNote(noteMakeQuery("alpha"), other, "", false); ok {
		t.Error("noSource matched")
	}
	plain := noteSummary{id: "Plain.md", title: "Plain"}
	bodyText := "alphaproj body"
	if score, ok := noteScoreNote(noteMakeQuery("alpa"), plain, bodyText, true); !ok || score >= 1000000 {
		t.Errorf("fuzzyBody = %d, %v", score, ok)
	}
	if _, ok := noteScoreNote(noteMakeQuery("  "), alpha, sourceText, true); ok {
		t.Error("empty query matched")
	}

	dir := filepath.Join(t.TempDir(), "notes")
	if !noteSave(dir, "Untitled.md", "Alpha Project\nbody beta") {
		t.Fatal("save Untitled failed")
	}
	if !noteSave(dir, "Other.md", "body about alpha") {
		t.Fatal("save Other failed")
	}
	results := noteSearch(dir, "alpha")
	if len(results) != 2 || results[0].summary.id != "Untitled.md" || results[1].summary.id != "Other.md" {
		t.Errorf("search alpha = %+v", results)
	}
	both := noteSearch(dir, "alpha beta")
	if len(both) != 1 || both[0].summary.id != "Untitled.md" {
		t.Errorf("search alpha beta = %+v", both)
	}
	if got := noteSearch(dir, "   "); len(got) != 0 {
		t.Errorf("search blank = %+v", got)
	}

	var cache noteSearchCache
	listed := noteList(dir)
	cachedEmpty := noteSearchCached(dir, &cache, "")
	if len(cachedEmpty) != len(listed) {
		t.Fatalf("cached empty = %d, listed %d", len(cachedEmpty), len(listed))
	}
	for i := range listed {
		if cachedEmpty[i].id != listed[i].id {
			t.Errorf("cachedEmpty[%d] = %q, want %q", i, cachedEmpty[i].id, listed[i].id)
		}
	}
	cachedAlpha := noteSearchCached(dir, &cache, "alpha")
	if len(cachedAlpha) != 2 || cachedAlpha[0].id != "Untitled.md" || cachedAlpha[1].id != "Other.md" {
		t.Errorf("cached alpha = %+v", cachedAlpha)
	}
	cachedBoth := noteSearchCached(dir, &cache, "alpha beta")
	if len(cachedBoth) != 1 || cachedBoth[0].id != "Untitled.md" {
		t.Errorf("cached alpha beta = %+v", cachedBoth)
	}
	if got := noteSearchCached(dir, &cache, "zzzzzz"); len(got) != 0 {
		t.Errorf("cached zzzzzz = %+v", got)
	}
	cache.clear()
	if cache.loaded || len(cache.notes) != 0 {
		t.Errorf("cache after clear = %+v", cache)
	}
}

func TestNotesFind(t *testing.T) {
	matches := noteFindMatches("One two one ONE", "one")
	if len(matches) != 3 {
		t.Fatalf("matches = %+v", matches)
	}
	if matches[0] != (noteRange{0, 3}) || matches[1] != (noteRange{8, 3}) || matches[2] != (noteRange{12, 3}) {
		t.Errorf("matches = %+v", matches)
	}
	if got := noteFindMatches("aaa", "aa"); len(got) != 1 {
		t.Errorf("aaa/aa = %+v", got)
	}
	if got := noteFindMatches("anything", ""); len(got) != 0 {
		t.Errorf("anything/empty = %+v", got)
	}
	if got := noteFindMatches("", "x"); len(got) != 0 {
		t.Errorf("empty/x = %+v", got)
	}
	if got := noteFindMatches("short", "longer query"); len(got) != 0 {
		t.Errorf("short/longer = %+v", got)
	}
	if noteFindNextIndex(matches, 0, false) != 0 {
		t.Error("next 0")
	}
	if noteFindNextIndex(matches, 3, false) != 1 {
		t.Error("next 3")
	}
	if noteFindNextIndex(matches, 13, false) != 0 {
		t.Error("next 13 wrap")
	}
	if noteFindNextIndex(matches, 13, true) != 2 {
		t.Error("prev 13")
	}
	if noteFindNextIndex(matches, 2, true) != 0 {
		t.Error("prev 2")
	}
	if noteFindNextIndex(matches, -1, true) != 2 {
		t.Error("prev -1 wrap")
	}
	if noteFindNextIndex(nil, 0, false) != -1 {
		t.Error("next empty")
	}
}

func TestNotesReveal(t *testing.T) {
	md := parseNoteMarkdown("# Head\nhello **bold**\n- item\n```\ncode\n```\n- [ ] task\n")
	none := noteRevealedLines(noteRange{0, 0}, &md, false)
	for i, v := range none {
		if v {
			t.Errorf("unfocused revealed line %d", i)
		}
	}
	heading := noteRevealedLines(noteRange{2, 0}, &md, true)
	if !heading[0] || heading[1] {
		t.Errorf("heading reveal = %v", heading)
	}
	if noteHidesMarker(&md.lines[0], true) {
		t.Error("revealed heading hides marker")
	}
	if !noteHidesMarker(&md.lines[0], false) {
		t.Error("unrevealed heading shows marker")
	}
	fence := noteRevealedLines(noteRange{33, 0}, &md, true)
	if !fence[3] || !fence[4] || !fence[5] {
		t.Errorf("fence reveal = %v", fence)
	}
	// "- item" starts at 24; put the caret on it.
	bullet := noteRevealedLines(noteRange{25, 0}, &md, true)
	if !bullet[2] || !noteHidesMarker(&md.lines[2], true) {
		t.Errorf("bullet reveal = %v", bullet)
	}
	if !noteHidesMarker(&md.lines[6], false) {
		t.Error("unrevealed task shows marker")
	}
}

func TestNotesEditing(t *testing.T) {
	// Newline continues lists and quotes; an empty item ends the list.
	plan := notePlanNewline("- item", 6)
	if got := runNotePlan(t, "- item", plan); got != "- item\n- " || plan.selection.location != 9 {
		t.Errorf("newline item = %q sel %+v", got, plan.selection)
	}
	plan = notePlanNewline("- [ ] one", 9)
	if got := runNotePlan(t, "- [ ] one", plan); got != "- [ ] one\n- [ ] " {
		t.Errorf("newline task = %q", got)
	}
	plan = notePlanNewline("1. one", 6)
	if got := runNotePlan(t, "1. one", plan); got != "1. one\n2. " {
		t.Errorf("newline ordered = %q", got)
	}
	plan = notePlanNewline("- ", 2)
	if got := runNotePlan(t, "- ", plan); got != "" {
		t.Errorf("newline empty item = %q", got)
	}
	plan = notePlanNewline("> hi", 4)
	if got := runNotePlan(t, "> hi", plan); got != "> hi\n> " {
		t.Errorf("newline quote = %q", got)
	}
	if plan := notePlanNewline("plain", 5); plan.valid {
		t.Error("newline plain valid")
	}

	// Backspace at the content start removes the list/quote marker.
	plan = notePlanDeleteBackward("- item", 2)
	if got := runNotePlan(t, "- item", plan); got != "item" {
		t.Errorf("backspace marker = %q", got)
	}
	if plan := notePlanDeleteBackward("- item", 3); plan.valid {
		t.Error("backspace mid item valid")
	}

	// [] + space becomes a task list.
	plan = notePlanTypedSpace("[]", 2)
	if got := runNotePlan(t, "[]", plan); got != "- [ ] " {
		t.Errorf("typed space [] = %q", got)
	}
	plan = notePlanTypedSpace("[ ]", 3)
	if got := runNotePlan(t, "[ ]", plan); got != "- [ ] " {
		t.Errorf("typed space [ ] = %q", got)
	}
	if plan := notePlanTypedSpace("abc", 2); plan.valid {
		t.Error("typed space abc valid")
	}

	// Inline toggles wrap and unwrap.
	plan = notePlanToggleInline("hello", noteRange{0, 5}, noteInlineBold)
	if got := runNotePlan(t, "hello", plan); got != "**hello**" || plan.selection != (noteRange{2, 5}) {
		t.Errorf("bold wrap = %q sel %+v", got, plan.selection)
	}
	plan = notePlanToggleInline("**hello**", noteRange{2, 5}, noteInlineBold)
	if got := runNotePlan(t, "**hello**", plan); got != "hello" || plan.selection != (noteRange{0, 5}) {
		t.Errorf("bold unwrap = %q sel %+v", got, plan.selection)
	}
	plan = notePlanToggleInline("hello", noteRange{0, 5}, noteInlineItalic)
	if got := runNotePlan(t, "hello", plan); got != "_hello_" {
		t.Errorf("italic wrap = %q", got)
	}
	plan = notePlanToggleInline("hello", noteRange{0, 5}, noteInlineStrikethroughStyle)
	if got := runNotePlan(t, "hello", plan); got != "~~hello~~" {
		t.Errorf("strike wrap = %q", got)
	}
	plan = notePlanToggleInline("a`b", noteRange{0, 3}, noteInlineCodeStyle)
	if got := runNotePlan(t, "a`b", plan); got != "`` a`b ``" {
		t.Errorf("code wrap = %q", got)
	}
	plan = notePlanToggleInline("hello world", noteRange{5, 0}, noteInlineBold)
	if got := runNotePlan(t, "hello world", plan); got != "**hello** world" {
		t.Errorf("bold word = %q", got)
	}

	// Links.
	plan = notePlanToggleLink("click", noteRange{0, 5})
	if got := runNotePlan(t, "click", plan); got != "[click](url)" || plan.selection != (noteRange{8, 3}) {
		t.Errorf("link wrap = %q sel %+v", got, plan.selection)
	}
	plan = notePlanToggleLink("https://x.com", noteRange{0, 13})
	if got := runNotePlan(t, "https://x.com", plan); got != "[](https://x.com)" {
		t.Errorf("link url = %q", got)
	}
	plan = notePlanToggleLink("[link](https://x.com)", noteRange{6, 0})
	if got := runNotePlan(t, "[link](https://x.com)", plan); got != "link" {
		t.Errorf("link unwrap = %q", got)
	}

	// Headings, lists, quotes, tasks, code blocks.
	plan = notePlanSetHeading("Title", noteRange{0, 5}, 2)
	if got := runNotePlan(t, "Title", plan); got != "## Title" {
		t.Errorf("heading set = %q", got)
	}
	plan = notePlanSetHeading("## Title", noteRange{0, 8}, 2)
	if got := runNotePlan(t, "## Title", plan); got != "Title" {
		t.Errorf("heading unset = %q", got)
	}
	if plan := notePlanSetHeading("Title", noteRange{0, 5}, 0); plan.valid {
		t.Error("heading level 0 on paragraph valid")
	}

	plan = notePlanToggleList("item", noteRange{0, 4}, noteListBulletStyle)
	if got := runNotePlan(t, "item", plan); got != "- item" {
		t.Errorf("bullet set = %q", got)
	}
	plan = notePlanToggleList("- item", noteRange{0, 6}, noteListBulletStyle)
	if got := runNotePlan(t, "- item", plan); got != "item" {
		t.Errorf("bullet unset = %q", got)
	}
	plan = notePlanToggleList("- item", noteRange{0, 6}, noteListOrderedStyle)
	if got := runNotePlan(t, "- item", plan); got != "1. item" {
		t.Errorf("ordered set = %q", got)
	}
	plan = notePlanToggleList("item", noteRange{0, 4}, noteListTaskStyle)
	if got := runNotePlan(t, "item", plan); got != "- [ ] item" {
		t.Errorf("task set = %q", got)
	}

	plan = notePlanIndent("- a\n- b\n", noteRange{4, 0})
	if got := runNotePlan(t, "- a\n- b\n", plan); got != "- a\n    - b\n" {
		t.Errorf("indent = %q", got)
	}
	plan = notePlanOutdent("- a\n    - b\n", noteRange{8, 0})
	if got := runNotePlan(t, "- a\n    - b\n", plan); got != "- a\n- b\n" {
		t.Errorf("outdent = %q", got)
	}

	plan = notePlanToggleQuote("text", noteRange{0, 4})
	if got := runNotePlan(t, "text", plan); got != "> text" {
		t.Errorf("quote set = %q", got)
	}
	plan = notePlanToggleQuote("> text", noteRange{0, 6})
	if got := runNotePlan(t, "> text", plan); got != "text" {
		t.Errorf("quote unset = %q", got)
	}

	plan = notePlanToggleTask("- [ ] task", 0, noteRange{0, 0})
	if got := runNotePlan(t, "- [ ] task", plan); got != "- [x] task" {
		t.Errorf("task check = %q", got)
	}
	plan = notePlanToggleTask("- [x] task", 0, noteRange{0, 0})
	if got := runNotePlan(t, "- [x] task", plan); got != "- [ ] task" {
		t.Errorf("task uncheck = %q", got)
	}

	plan = notePlanToggleCodeBlock("", noteRange{0, 0})
	if got := runNotePlan(t, "", plan); got != "```\n\n```" {
		t.Errorf("code block empty = %q", got)
	}
	plan = notePlanToggleCodeBlock("line", noteRange{0, 4})
	if got := runNotePlan(t, "line", plan); got != "```\nline\n```" {
		t.Errorf("code block line = %q", got)
	}
	plan = notePlanToggleCodeBlock("```\nline\n```", noteRange{5, 0})
	if got := runNotePlan(t, "```\nline\n```", plan); got != "line" {
		t.Errorf("code block remove = %q", got)
	}

	// Ordered lists renumber after a new item is inserted.
	list := "1. one\n2. two"
	plan = notePlanNewline(list, 6)
	if !plan.valid {
		t.Fatal("ordered newline invalid")
	}
	if result := runNotePlan(t, list, plan); result != "1. one\n2. \n3. two" {
		t.Errorf("ordered renumber = %q", result)
	}
}
