package main

import (
	"testing"

	"github.com/egoist/mygo/ui"
)

func TestFileSearchQueryBuilding(t *testing.T) {
	if fileWantsSearch("") || fileWantsSearch(" a ") {
		t.Fatal("short queries must not search")
	}
	if !fileWantsSearch("ab") || !fileWantsSearch("  ab  ") {
		t.Fatal("two-character queries must search")
	}
	if fileWantsSearch("//") {
		t.Fatal("separator-only query must not search")
	}

	parts := fileTerms("  some/report\\final  ")
	want := []string{"some", "report", "final"}
	if len(parts) != len(want) {
		t.Fatalf("terms = %v, want %v", parts, want)
	}
	for i := range want {
		if parts[i] != want[i] {
			t.Fatalf("terms = %v, want %v", parts, want)
		}
	}
	if len(fileTerms("   ")) != 0 {
		t.Fatal("blank query must have no terms")
	}

	if got := fileSQLLiteral("O'Brien"); got != "'O''Brien'" {
		t.Errorf("sqlLiteral = %q", got)
	}
	if got := fileSQLLiteral("plain"); got != "'plain'" {
		t.Errorf("sqlLiteral plain = %q", got)
	}
	if got := fileEscapeLike("100%_a[b]"); got != "100[%][_]a[[]b]" {
		t.Errorf("escapeLike = %q", got)
	}
	if got := fileLikeContains("O'Brien 50%"); got != "'%O''Brien 50[%]%'" {
		t.Errorf("likeContains = %q", got)
	}
	if got := fileLikePrefix(`C:\Users\O'Brien`); got != `'C:\Users\O''Brien%'` {
		t.Errorf("likePrefix = %q", got)
	}

	sql := buildFileQuery(" report 2024 ", `C:\Users\alice`)
	wantSQL := "SELECT TOP 50 System.ItemPathDisplay, System.ItemNameDisplay, System.DateModified FROM SystemIndex WHERE " +
		"System.FileName LIKE '%report%' AND System.FileName LIKE '%2024%' AND " +
		`System.ItemPathDisplay LIKE 'C:\Users\alice%' ORDER BY System.DateModified DESC`
	if sql != wantSQL {
		t.Fatalf("buildQuery =\n%s\nwant\n%s", sql, wantSQL)
	}
	if got := buildFileQuery("ab", `C:\Users\alice\`); !fileTestContains(got, `LIKE 'C:\Users\alice%'`) {
		t.Errorf("trailing profile separator: %q", got)
	}
	tricky := buildFileQuery("it's 100%", `C:\Users\a'b`)
	for _, frag := range []string{"LIKE '%it''s%'", "LIKE '%100[%]%'", `LIKE 'C:\Users\a''b%'`} {
		if !fileTestContains(tricky, frag) {
			t.Errorf("tricky query missing %q: %s", frag, tricky)
		}
	}
	if buildFileQuery("a", `C:\Users\alice`) != "" || buildFileQuery("ab", "") != "" || buildFileQuery("//", `C:\Users\alice`) != "" {
		t.Error("empty/degenerate query must build nothing")
	}

	if got := parentFolder(`C:\Users\alice\Docs\report.pdf`); got != `C:\Users\alice\Docs` {
		t.Errorf("parentFolder = %q", got)
	}
	if got := parentFolder(`C:\file.txt`); got != `C:\` {
		t.Errorf("parentFolder root = %q", got)
	}
	if got := parentFolder("plain.txt"); got != "" {
		t.Errorf("parentFolder plain = %q", got)
	}
	if got := parentFolder(`\file.txt`); got != `\` {
		t.Errorf("parentFolder leading slash = %q", got)
	}

	cases := []struct{ path, home, want string }{
		{`C:\Users\alice\Docs`, `C:\Users\alice`, `~\Docs`},
		{`C:\Users\alice`, `C:\Users\alice\`, "~"},
		{`C:\Users\alice2\Docs`, `C:\Users\alice`, `C:\Users\alice2\Docs`},
		{`D:\Other`, `C:\Users\alice`, `D:\Other`},
		{`C:\Users\alice\Docs`, "", `C:\Users\alice\Docs`},
	}
	for _, c := range cases {
		if got := abbreviateHome(c.path, c.home); got != c.want {
			t.Errorf("abbreviateHome(%q, %q) = %q, want %q", c.path, c.home, got, c.want)
		}
	}

	if res := queryFileIndex("", `C:\Users\alice`, 0); res.OK {
		t.Error("empty query must not reach COM")
	}
}

func TestFileSearchScreenHeadless(t *testing.T) {
	savedQuery := fileSearchQuery
	savedProfile := fileSearchProfileFunc
	defer func() {
		fileSearchQuery = savedQuery
		fileSearchProfileFunc = savedProfile
	}()
	var searched []string
	fileSearchQuery = func(q, profile string, limit int) fileQueryResult {
		searched = append(searched, q+"|"+profile)
		return fileQueryResult{OK: true, Hits: []fileHit{{
			Path: `C:\Users\me\Docs\report.pdf`, Name: "report.pdf", Parent: `~\Docs`,
		}}}
	}
	fileSearchProfileFunc = func() string { return `C:\Users\me` }

	l := testLauncher(t)
	l.apps.Set(installed())
	l.searchFiles("report")
	if l.topScreen() == nil || l.topScreen().title != "Search Files" {
		t.Fatal("searchFiles did not push the files screen")
	}
	if l.query.Peek() != "report" {
		t.Fatalf("initial query = %q", l.query.Peek())
	}
	rs := l.filterResults()
	if len(rs) != 1 || rs[0].title != "report.pdf" || rs[0].right != `~\Docs` || rs[0].action != "Open File" {
		t.Fatalf("file rows = %+v", rs)
	}
	if len(searched) != 1 || searched[0] != `report|C:\Users\me` {
		t.Fatalf("searched = %v", searched)
	}
	if rs2 := l.filterResults(); len(rs2) != 1 || len(searched) != 1 {
		t.Fatalf("same query must not re-search: rows=%d searches=%v", len(rs2), searched)
	}
	l.query.Set("r")
	if rs := l.filterResults(); rs != nil {
		t.Fatalf("short query returned rows: %+v", rs)
	}
	l.pop()
	if rs := l.filterResults(); len(rs) == 0 {
		t.Fatal("root view empty after pop")
	}
}

func fileTestContains(s, sub string) bool {
	for i := 0; i+len(sub) <= len(s); i++ {
		if s[i:i+len(sub)] == sub {
			return true
		}
	}
	return false
}

func TestFileRowActionMenu(t *testing.T) {
	savedQuery := fileSearchQuery
	savedOpen := fileOpenPath
	savedReveal := fileRevealInDir
	defer func() {
		fileSearchQuery = savedQuery
		fileOpenPath = savedOpen
		fileRevealInDir = savedReveal
	}()
	opened, revealed := "", ""
	fileSearchQuery = func(string, string, int) fileQueryResult {
		return fileQueryResult{OK: true, Hits: []fileHit{{Path: `C:\Docs\report.pdf`, Name: "report.pdf", Parent: `C:\Docs`}}}
	}
	fileOpenPath = func(p string) error { opened = p; return nil }
	fileRevealInDir = func(p string) { revealed = p }
	l := testLauncher(t)
	hidden := 0
	copied := ""
	l.hide = func() { hidden++ }
	l.copyText = func(s string) { copied = s }
	st := &fileSearchState{l: l, tick: ui.NewSignal(0), query: ""}
	rows := st.items("report")
	if len(rows) != 1 {
		t.Fatalf("rows = %d", len(rows))
	}
	acts := rows[0].actions
	if len(acts) != 3 || acts[0].label != "Open" || acts[1].label != "Open File Location" || acts[2].label != "Copy Path" {
		t.Fatalf("file actions = %v", actionLabels(acts))
	}
	if err := acts[1].run(); err != nil || revealed != `C:\Docs\report.pdf` || hidden != 1 {
		t.Errorf("reveal = %q hidden=%d err=%v", revealed, hidden, err)
	}
	if err := acts[2].run(); err != nil || copied != `C:\Docs\report.pdf` || hidden != 2 {
		t.Errorf("copy path = %q hidden=%d err=%v", copied, hidden, err)
	}
	if err := acts[0].run(); err != nil || opened != `C:\Docs\report.pdf` || hidden != 3 {
		t.Errorf("open = %q hidden=%d err=%v", opened, hidden, err)
	}
}
