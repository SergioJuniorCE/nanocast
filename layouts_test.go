package main

import (
	"math"
	"strings"
	"testing"
)

func layEntryAt(app, appId, title, display string, work wlRect, rect layNormRect, state layState) layEntry {
	if rect == (layNormRect{}) {
		rect = layNormRect{0, 0, 1, 1}
	}
	e := layEntry{App: app, AppID: appId, Title: title, Display: display, Work: work, State: state}
	e.setRect(rect)
	return e
}

func TestLayouts(t *testing.T) {
	// Normalize/denormalize inside a work area, including negative display coordinates.
	work := wlRect{0, 16, 1920, 1040}
	win := wlRect{480, 272, 1440, 784}
	n := layNormalize(win, work)
	if math.Abs(n.X0-0.25) >= 1e-9 || math.Abs(n.Y0-0.25) >= 1e-9 ||
		math.Abs(n.X1-0.75) >= 1e-9 || math.Abs(n.Y1-0.75) >= 1e-9 {
		t.Errorf("normalize = %+v", n)
	}
	if got := layDenormalize(n, work); got != win {
		t.Errorf("denormalize = %+v", got)
	}
	leftWork := wlRect{-1920, 0, 0, 1040}
	leftWin := wlRect{-1440, 260, -480, 780}
	ln := layNormalize(leftWin, leftWork)
	if math.Abs(ln.X0-0.25) >= 1e-9 || math.Abs(ln.X1-0.75) >= 1e-9 {
		t.Errorf("left normalize = %+v", ln)
	}
	if got := layDenormalize(ln, leftWork); got != leftWin {
		t.Errorf("left denormalize = %+v", got)
	}

	// A stored fraction follows a resolution change on the same work area.
	bigger := wlRect{0, 0, 3840, 2160}
	if got := layDenormalize(n, bigger); got != (wlRect{960, 540, 2880, 1620}) {
		t.Errorf("bigger denormalize = %+v", got)
	}
	half := laySanitize(layNormRect{0.5, 0, 1, 1})
	if got := layDenormalize(half, bigger); got != (wlRect{1920, 0, 3840, 2160}) {
		t.Errorf("half denormalize = %+v", got)
	}

	// Fractions clamp into the box; degenerate frames floor at one pixel.
	clamped := layNormalize(wlRect{-500, -100, 2500, 2000}, work)
	if clamped != (layNormRect{0, 0, 1, 1}) {
		t.Errorf("clamped = %+v", clamped)
	}
	degenerate := laySanitize(layNormRect{2, -1, -2, 5})
	if degenerate != (layNormRect{0, 0, 1, 1}) {
		t.Errorf("degenerate = %+v", degenerate)
	}
	tiny := layDenormalize(layNormRect{0.5, 0.5, 0.5, 0.5}, work)
	if tiny.Right-tiny.Left < 1 || tiny.Bottom-tiny.Top < 1 {
		t.Errorf("tiny = %+v", tiny)
	}
	if got := layDenormalize(layNormRect{0, 0, 1, 1}, wlRect{0, 0, 0, 0}); got != (wlRect{}) {
		t.Errorf("empty work denormalize = %+v", got)
	}

	// Displays: exact device and work, same device at a new resolution, same work on another device,
	// then the nearest display by centre.
	displays := []layDisplay{
		{`\\.\DISPLAY1`, wlRect{0, 0, 1920, 1040}},
		{`\\.\DISPLAY2`, wlRect{1920, 0, 3840, 1040}},
	}
	e := layEntryAt("a.exe", "", "", `\\.\DISPLAY2`, wlRect{1920, 0, 3840, 1040}, layNormRect{}, layNormal)
	if got := layMatchDisplay(e, displays); got != 1 {
		t.Errorf("matchDisplay exact = %d", got)
	}
	e.Work = wlRect{1920, 0, 2560, 1400} // same device, resolution changed
	if got := layMatchDisplay(e, displays); got != 1 {
		t.Errorf("matchDisplay device = %d", got)
	}
	e.Display = `\\.\DISPLAY9`
	e.Work = wlRect{0, 0, 1920, 1040} // same work area, renamed device
	if got := layMatchDisplay(e, displays); got != 0 {
		t.Errorf("matchDisplay work = %d", got)
	}
	e.Work = wlRect{1600, 0, 3520, 1040} // missing display, overlapping and nearer DISPLAY2
	if got := layMatchDisplay(e, displays); got != 1 {
		t.Errorf("matchDisplay nearest = %d", got)
	}
	e.Work = wlRect{-2000, 0, -80, 1040}
	if got := layMatchDisplay(e, displays); got != 0 {
		t.Errorf("matchDisplay far = %d", got)
	}
	if got := layMatchDisplay(e, nil); got != -1 {
		t.Errorf("matchDisplay none = %d", got)
	}
	e.Display = `\\.\display2` // device names are case-blind
	e.Work = wlRect{1920, 0, 3840, 1040}
	if got := layMatchDisplay(e, displays); got != 1 {
		t.Errorf("matchDisplay case = %d", got)
	}

	// Window to display: largest overlap, then centre, then nearest.
	if got := layDisplayForRect(wlRect{1800, 100, 2200, 500}, displays); got != 1 {
		t.Errorf("displayForRect overlap = %d", got)
	}
	if got := layDisplayForRect(wlRect{1900, 100, 2100, 500}, displays); got != 1 {
		t.Errorf("displayForRect centre = %d", got)
	}
	if got := layDisplayForRect(wlRect{5000, 5000, 5200, 5200}, displays); got != 1 {
		t.Errorf("displayForRect nearest = %d", got)
	}
	if got := layDisplayForRect(wlRect{-500, 0, 100, 100}, displays); got != 0 {
		t.Errorf("displayForRect left = %d", got)
	}
	if got := layDisplayForRect(win, nil); got != -1 {
		t.Errorf("displayForRect none = %d", got)
	}

	// Title similarity follows RoomWindowMatcher: folded, meaningful shared text.
	if !laySimilarTitle("Report \u2014 draft 3", "Report \u2014 draft 4") {
		t.Error("similarTitle draft")
	}
	if !laySimilarTitle("Quarterly report final", "quarterly report") {
		t.Error("similarTitle contains")
	}
	if !laySimilarTitle("Caf\u00e9 report", "cafe report") {
		t.Error("similarTitle cafe")
	}
	if laySimilarTitle("abc", "abc") {
		t.Error("similarTitle short")
	}
	if laySimilarTitle("Notes", "Terminal") {
		t.Error("similarTitle unrelated")
	}
	if laySimilarTitle("abcdefghijk111111111", "abcdefghijk222222222") {
		t.Error("similarTitle common 11 < 12")
	}

	// Matching: still same app identity only; exact title wins across entries, then similar, then free.
	entries := []layEntry{
		layEntryAt(`C:\Apps\Notes.exe`, "notes!App", "Report \u2014 draft 4", `\\.\DISPLAY1`, work, layNormRect{}, layNormal),
		layEntryAt(`C:\Apps\Notes.exe`, "notes!App", "Report \u2014 draft 3", `\\.\DISPLAY1`, work, layNormRect{}, layNormal),
		layEntryAt(`C:\Apps\Code.exe`, "", "main.cpp - Code", `\\.\DISPLAY1`, work, layNormRect{}, layNormal),
	}
	live := []layLiveWindow{
		{11, `D:\Other\notes.exe`, "NOTES!APP", "Report \u2014 draft 3"}, // same AppUserModelID
		{12, `C:\Apps\Notes.exe`, "different", "Report \u2014 draft 4"},
		{13, `C:\Apps\Notes.exe`, "", "Untitled"},
		{14, `c:\apps\code.exe`, "", "main.cpp - Code"},
	}
	matched := layMatchAll(entries, live, nil)
	if len(matched) != 3 || matched[0] != 1 || matched[1] != 0 || matched[2] != 3 {
		t.Errorf("matchAll = %v", matched)
	}
	pre := layMatchAll(entries, live, []bool{true, true, false, false})
	if pre[0] != 2 || pre[1] != -1 || pre[2] != 3 { // exact title window claimed; falls to free window
		t.Errorf("matchAll preclaimed = %v", pre)
	}
	one := []layEntry{entries[2]}
	noApp := []layLiveWindow{{1, `C:\Other.exe`, "", "main.cpp - Code"}}
	if got := layMatchAll(one, noApp, nil); got[0] != -1 {
		t.Errorf("matchAll noApp = %v", got)
	}
	untitled := []layLiveWindow{{1, `c:\apps\code.exe`, "", "Untitled"}}
	if got := layMatchAll(one, untitled, nil); got[0] != 0 {
		t.Errorf("matchAll untitled = %v", got)
	}
	if got := layFindWindow(entries[0], live, nil); got != 1 {
		t.Errorf("findWindow = %d", got)
	}
	used := []bool{true, true, false, false}
	if got := layFindWindow(entries[0], live, used); got != 2 {
		t.Errorf("findWindow used = %d", got)
	}
	if got := layFindWindow(entries[2], live, []bool{false, false, false, true}); got != -1 {
		t.Errorf("findWindow exhausted = %d", got)
	}

	// Plan: every entry resolves on the mapped display, existing windows bind, missing ones launch.
	layout := layLayout{Name: "Office", Entries: []layEntry{
		layEntryAt(`C:\Apps\Notes.exe`, "notes!App", "Report \u2014 draft 4", `\\.\DISPLAY9`,
			wlRect{1920, 0, 3840, 1040}, layNormRect{0.5, 0, 1, 1}, layMaximized),
		layEntryAt(`C:\Apps\Code.exe`, "", "main.cpp - Code", `\\.\DISPLAY1`, wlRect{0, 0, 1920, 1040},
			layNormRect{0, 0, 0.5, 1}, layMinimized),
	}}
	planLive := []layLiveWindow{
		{21, `C:\Apps\Notes.exe`, "notes!App", "Other"},
		{22, `C:\Apps\Code.exe`, "", "main.cpp - Code"},
	}
	items := layPlan(layout, displays, planLive)
	if len(items) != 2 {
		t.Fatalf("plan = %+v", items)
	}
	if items[0].Entry != 0 || items[0].Display != 1 || items[0].Live != 0 ||
		items[0].Target != (wlRect{2880, 0, 3840, 1040}) || items[0].State != layMaximized {
		t.Errorf("plan[0] = %+v", items[0])
	}
	if items[1].Entry != 1 || items[1].Display != 0 || items[1].Live != 1 ||
		items[1].Target != (wlRect{0, 0, 960, 1040}) || items[1].State != layMinimized {
		t.Errorf("plan[1] = %+v", items[1])
	}
	onlyOne := []layLiveWindow{planLive[1]}
	launchItems := layPlan(layout, displays, onlyOne)
	if len(launchItems) != 2 || launchItems[0].Live != -1 || launchItems[1].Live != 0 {
		t.Errorf("launch plan = %+v", launchItems)
	}
	if got := layPlan(layout, nil, planLive); len(got) != 0 {
		t.Errorf("plan no displays = %+v", got)
	}

	// layouts.ini write/parse round trip.
	office := layLayout{Name: "Office", Entries: []layEntry{
		layEntryAt(`C:\Program Files\Code=1\Code.exe`, "Pkg!App", "main.cpp - Code", `\\.\DISPLAY1`,
			wlRect{0, 0, 1920, 1040}, layNormRect{0, 0, 0.5, 1}, layNormal),
		layEntryAt("", "Microsoft.WindowsTerminal_8wekyb3d8bbwe!App", "PowerShell", `\\.\DISPLAY2`,
			wlRect{1920, 0, 3840, 1040}, layNormRect{0.25, 0.25, 0.75, 0.75}, layMaximized),
	}}
	home := layLayout{Name: "Home", Entries: []layEntry{
		layEntryAt(`C:\Apps\Music.exe`, "", "", `\\.\DISPLAY1`, wlRect{0, 40, 1920, 1040},
			layNormRect{0.5, 0.5, 1, 1}, layMinimized),
	}}
	source := []layLayout{home, office} // parse sorts by name
	text := layWrite(source)
	parsed := layParse(text)
	if len(parsed) != 2 {
		t.Fatalf("parsed %d layouts", len(parsed))
	}
	if parsed[0].Name != "Home" || parsed[1].Name != "Office" ||
		parsed[0].Entries[0].State != layMinimized || parsed[0].Entries[0].Title != "" {
		t.Errorf("round trip basic = %+v", parsed)
	}
	pe := parsed[1].Entries
	if len(pe) != 2 || pe[0].App != `C:\Program Files\Code=1\Code.exe` || pe[0].AppID != "Pkg!App" ||
		pe[0].Title != "main.cpp - Code" || pe[0].Work != (wlRect{0, 0, 1920, 1040}) ||
		pe[0].rect() != (layNormRect{0, 0, 0.5, 1}) {
		t.Errorf("round trip office[0] = %+v", pe[0])
	}
	if pe[1].App != "" || pe[1].AppID != "Microsoft.WindowsTerminal_8wekyb3d8bbwe!App" ||
		pe[1].State != layMaximized || pe[1].rect() != (layNormRect{0.25, 0.25, 0.75, 0.75}) {
		t.Errorf("round trip office[1] = %+v", pe[1])
	}
	if layWrite(parsed) != text {
		t.Errorf("write(parse(text)) != text\n%s", layWrite(parsed))
	}

	// Hand-written ini: comments, CRLF, BOM, missing state, bad entries dropped, clamping, duplicates.
	raw := "\uFEFF; comment\r\n" +
		"  [ Zeta ]  \r\n" +
		"2.app=C:\\B.exe\r\n" +
		"2.work=0,0,1000,1000\r\n" +
		"2.rect=-1,0.2,2,0.8\r\n" +
		"2.state=maximized\r\n" +
		"2.title=Second\r\n" +
		"1.appId=Some!App\r\n" +
		"1.display=\\\\.\\DISPLAY1\r\n" +
		"1.work=0,0,1000,1000\r\n" +
		"1.rect=0.1,0.1,0.9,0.9\r\n" +
		"bad line without equals\r\n" +
		"3.app=C:\\Bad.exe\r\n" + // no work area: dropped
		"4.work=0,0,1000,1000\r\n" + // no app: dropped
		"99.app=C:\\Out.exe\r\n" +
		"\r\n" +
		"[alpha]\r\n" +
		"1.app=C:\\A.exe\r\n" +
		"1.work=0,0,1000,1000\r\n" +
		"\r\n" +
		"[ALPHA]\r\n" + // duplicate name: skipped
		"1.app=C:\\Dup.exe\r\n" +
		"1.work=0,0,1000,1000\r\n" +
		"[Empty]\r\n" +
		"[Broken]\r\n" +
		"1.app=C:\\X.exe\r\n" // no work: layout dropped, last line no newline
	parsed = layParse(raw)
	if len(parsed) != 2 {
		t.Fatalf("raw parsed %d layouts: %+v", len(parsed), parsed)
	}
	if parsed[0].Name != "alpha" || len(parsed[0].Entries) != 1 ||
		parsed[0].Entries[0].App != `C:\A.exe` || parsed[0].Entries[0].State != layNormal ||
		parsed[0].Entries[0].rect() != (layNormRect{0, 0, 1, 1}) {
		t.Errorf("raw alpha = %+v", parsed[0])
	}
	if parsed[1].Name != "Zeta" || len(parsed[1].Entries) != 2 {
		t.Errorf("raw Zeta = %+v", parsed[1])
	}
	z1, z2 := parsed[1].Entries[0], parsed[1].Entries[1]
	if z1.AppID != "Some!App" || z1.Title != "" {
		t.Errorf("raw zeta[0] = %+v", z1)
	}
	if z2.App != `C:\B.exe` || z2.Title != "Second" || z2.State != layMaximized ||
		z2.Work != (wlRect{0, 0, 1000, 1000}) || z2.rect() != (layNormRect{0, 0.2, 1, 0.8}) {
		t.Errorf("raw zeta[1] = %+v", z2)
	}
	if len(layParse("")) != 0 {
		t.Error("parse empty")
	}
	if len(layParse("; only comments\n[NoEntries]\n")) != 0 {
		t.Error("parse comments only")
	}
	if strings.Contains(layWrite(layParse(raw)), "99.") {
		t.Error("parse kept out-of-range entry 99")
	}

	// ids, summaries, lookup and fuzzy search.
	if layID("Office") != "layout:Office" {
		t.Errorf("id = %q", layID("Office"))
	}
	if got := layFindByName(parsed, "zeta"); got != 1 {
		t.Errorf("findByName zeta = %d", got)
	}
	if got := layFindByName(parsed, "missing"); got != -1 {
		t.Errorf("findByName missing = %d", got)
	}
	if got := layFindByID(parsed, "layout:alpha"); got != 0 {
		t.Errorf("findById alpha = %d", got)
	}
	if got := layFindByID(parsed, "layout:ZETA"); got != 1 {
		t.Errorf("findById ZETA = %d", got)
	}
	if got := layFindByID(parsed, "nanocast:clipboard"); got != -1 {
		t.Errorf("findById clipboard = %d", got)
	}
	if got := laySummary(office); got != "2 windows \u00B7 2 displays" {
		t.Errorf("summary office = %q", got)
	}
	if got := laySummary(home); got != "1 windows" {
		t.Errorf("summary home = %q", got)
	}
	if found := laySearch(parsed, ""); len(found) != 2 || found[0] != 0 || found[1] != 1 {
		t.Errorf("search empty = %v", found)
	}
	if found := laySearch(parsed, "zet"); len(found) != 1 || found[0] != 1 {
		t.Errorf("search zet = %v", found)
	}
	if found := laySearch(parsed, "zzz"); len(found) != 0 {
		t.Errorf("search zzz = %v", found)
	}

	// States parse case-blind and unknown reads as normal.
	if layParseState("MAXIMIZED") != layMaximized || layParseState("minimized") != layMinimized ||
		layParseState("bogus") != layNormal || layStateName(layNormal) != "normal" {
		t.Error("state parse")
	}

	// Launch target: packaged AppsFolder, classic exe path, then AppsFolder fallback.
	packaged := layEntryAt(`C:\Windows\SystemApps\Terminal.exe`, "Pkg!App", "", "", work, layNormRect{}, layNormal)
	if got := layLaunchTarget(packaged); got != `shell:AppsFolder\Pkg!App` {
		t.Errorf("launchTarget packaged = %q", got)
	}
	classic := layEntryAt(`C:\Apps\Code.exe`, "SomeAppId", "", "", work, layNormRect{}, layNormal)
	if got := layLaunchTarget(classic); got != `C:\Apps\Code.exe` {
		t.Errorf("launchTarget classic = %q", got)
	}
	idOnly := layEntryAt("", "SomeAppId", "", "", work, layNormRect{}, layNormal)
	if got := layLaunchTarget(idOnly); got != `shell:AppsFolder\SomeAppId` {
		t.Errorf("launchTarget idOnly = %q", got)
	}
	if got := layLaunchTarget(layEntry{}); got != "" {
		t.Errorf("launchTarget empty = %q", got)
	}
}
