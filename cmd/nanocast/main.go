// NanoCast is a Raycast-style launcher for Windows built on the MyGo native UI:
// installed-app search, fuzzy matching, frecency ranking and a command registry.
// Features live in their own files and register through features.go.
package main

import (
	"bytes"
	"encoding/json"
	"image"
	"image/color"
	"image/draw"
	"image/png"
	"log"
	"os"
	"path/filepath"
	"runtime"
	"runtime/debug"
	"slices"
	"strings"
	"sync/atomic"
	"time"

	"github.com/egoist/mygo"
	s "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
)

const (
	width, height = 720, 460
	iconSize      = 20 // DIPs

	// maxRankedRows caps the ranked applications and commands together, as
	// C++ NanoCast's kMaxAppRows does.
	maxRankedRows = 50
)

// shortcuts are tried in turn: the first one free is the app's.
var shortcuts = []string{"Alt+Space", "Ctrl+Alt+Space"}

type resultKind int

const (
	kindApp resultKind = iota
	kindCommand
	kindCalc
	kindItem // a feature's row: runs res.run (see features.go)
)

// result is one palette row. Only the first row of a section carries its
// label, so headers scroll with the rows and are never selected or stuck.
type result struct {
	key         string
	section     string // section label shown above this row, when it starts one
	kind        resultKind
	title       string
	right       string // right-hand category label ("Application", "Command"…)
	app         mygo.InstalledApp
	calcVal     string
	calcExpr    string
	calcChip    string // left card chip label; empty uses "Expression"
	calcUnit    string // right card chip label; empty uses "Answer"
	calcNote    string // small note under the answer card
	calcDisplay string // grouped answer shown on the card; calcVal is what Enter copies

	// Feature rows (kindItem).
	icon     *ui.SVG
	image    *ui.Bitmap   // raster icon (clipboard image thumbnails)
	action   string       // footer verb, "Open" when empty
	run      func() error // what Enter does
	keepOpen bool         // run without hiding the panel (push a screen…)
	record   bool         // count the open in frecency ranking
	actions  []action     // extra Ctrl+K actions; kinds get defaults too
}

func resultsEqual(a, b []result) bool {
	return slices.EqualFunc(a, b, func(x, y result) bool {
		return x.key == y.key && x.section == y.section && x.kind == y.kind &&
			x.title == y.title && x.right == y.right && x.calcVal == y.calcVal &&
			x.calcExpr == y.calcExpr && x.calcChip == y.calcChip && x.calcUnit == y.calcUnit &&
			x.calcNote == y.calcNote && x.calcDisplay == y.calcDisplay && x.app == y.app && x.icon == y.icon && x.image == y.image && x.action == y.action &&
			actionsMetaEqual(x.actions, y.actions)
	})
}

type appEntry struct {
	app  mygo.InstalledApp
	key  string
	res  result
	text SearchText
}

type rankedResult struct {
	res  result
	cand Candidate
}

// launcher holds what the panel shows, in signals. It is read and changed on
// the main thread, by the view and callbacks; apps come from a goroutine
// through Window.Update.
type launcher struct {
	panel    *mygo.Window
	tray     *mygo.Tray
	shortcut string

	apps     *ui.Signal[[]mygo.InstalledApp]
	query    *ui.Signal[string]
	loading  *ui.Signal[bool]
	rankTick *ui.Signal[int]
	results  *ui.Memo[[]result]
	chosen   *ui.Signal[string]
	list     *ui.ListElement[result, string]
	input    ui.Element
	inputEl  *ui.TextInputElement
	// icons is read and written on the main thread. Rows ask requestIcon
	// for an icon; missing ones are queued to iconWorker so shell icon
	// extraction runs on a background STA COM thread without stalling frames.
	icons         map[string]*ui.Bitmap // by app path; nil where the app has none
	iconSigs      map[string]*ui.Signal[*ui.Bitmap]
	iconQueued    map[string]bool
	iconQueue     chan iconJob
	iconTick      *ui.Signal[int]
	iconPx        int
	iconWanted    map[string]mygo.InstalledApp
	iconWantedVer int
	iconGen       atomic.Uint64
	iconTimer     *time.Timer
	iconWorkerOn  bool
	loadIcon      func(mygo.InstalledApp, int) *ui.Bitmap
	appTexts      map[string]SearchText
	appIndexSrc   []mygo.InstalledApp
	appEntries    []appEntry
	appMasks      []uint64 // compact L1-friendly bitmask array parallel to appEntries
	baseResults   []result // pre-built empty-query results (apps + commands in natural order)
	appFolded     bool
	matchBuf      []rankedResult
	cmdMatchBuf   []rankedResult
	commands      []command
	screens       *ui.Signal[[]*screen] // pushed sub-views, top last

	favorites     []string // [Favorites] targets from settings.ini
	hotkeyTargets []string // [Hotkeys] targets
	hotkeyKeys    []string // matching hotkey text, shown as row keycaps

	actionOpen    *ui.Signal[bool]
	actionQuery   *ui.Signal[string]
	actionChosen  *ui.Signal[int]
	actionEntries *ui.Signal[[]action]
	actionShown   *ui.Memo[[]actionMenuEntry]
	actionTitle   string
	actionRows    []ui.Element

	loadingApps bool
	lastLoaded  time.Time
	useGlass    bool
	trimOnHide  bool
	hideTimer   *time.Timer

	// previousHWND is the window in front before the palette last opened;
	// features act on it after hiding the panel.
	previousHWND atomic.Uintptr

	configDir string
	appsPath  string
	rankPath  string
	settings  *launcherSettings
	table     Table
	now       func() float64

	// System boundaries, swapped in tests.
	launch    func(mygo.InstalledApp) error
	hide      func()
	copyText  func(string)
	quit      func()
	iconOf    func(mygo.InstalledApp) *ui.Bitmap
	runAs     func(mygo.InstalledApp) error
	reveal    func(mygo.InstalledApp) error
	uninstall func(mygo.InstalledApp) error
}

func defaultConfigDir() string {
	base, err := os.UserConfigDir()
	if err != nil {
		base = os.TempDir()
	}
	return filepath.Join(base, "NanoCast")
}

func ensureDir(path string) error {
	return os.MkdirAll(path, 0o755)
}

func newLauncher() *launcher { return newLauncherWith(defaultConfigDir()) }

func newLauncherWith(configDir string) *launcher {
	if err := ensureDir(configDir); err != nil {
		log.Print(err)
	}
	appsPath := filepath.Join(configDir, "apps.json")
	l := &launcher{
		apps:     ui.NewSignalFunc(loadAppsCache(appsPath), nil),
		query:    ui.NewSignal(""),
		loading:  ui.NewSignal(false),
		rankTick: ui.NewSignal(0),
		chosen:   ui.NewSignal(""),
		screens:  ui.NewSignalFunc[[]*screen](nil, nil),
		iconTick: ui.NewSignal(0),

		actionOpen:    ui.NewSignal(false),
		actionQuery:   ui.NewSignal(""),
		actionChosen:  ui.NewSignal(0),
		actionEntries: ui.NewSignalFunc[[]action](nil, actionsMetaEqual),
		icons:         map[string]*ui.Bitmap{},
		iconSigs:      map[string]*ui.Signal[*ui.Bitmap]{},
		iconQueued:    map[string]bool{},
		iconWanted:    map[string]mygo.InstalledApp{},
		iconQueue:     make(chan iconJob, 512),
		appTexts:      map[string]SearchText{},
		configDir:     configDir,
		appsPath:      appsPath,
		now:           func() float64 { return float64(time.Now().UnixNano()) / 1e9 },
		launch:        mygo.Shell.LaunchApp,
		copyText:      mygo.Clipboard.WriteText,
		quit:          mygo.App.Quit,
		runAs:         runAsAdmin,
		reveal:        openFileLocation,
		uninstall:     uninstallApp,
	}
	l.rankPath = filepath.Join(configDir, "launcher-ranking.tsv") // the C++ app's file name
	l.initSettings(configDir)
	l.table = LoadRanking(l.rankPath, l.now())
	l.adoptAppRankingKeys(l.apps.Peek())
	l.commands = l.buildCommands()
	l.hide = func() { l.hidePanel() }
	l.loadIcon = l.fetchIcon
	l.iconOf = l.requestIcon
	l.reloadUserLists()
	return l
}

// iconJob is one app icon to draw, at the pixel size iconPx.
type iconJob struct {
	app mygo.InstalledApp
	px  int
	gen uint64
}

// iconDebounce waits until typing or scrolling pauses before extracting
// icons, so a quick burst of keystrokes never queues a batch of shell calls.
const (
	iconDebounce   = 150 * time.Millisecond
	appsRefreshTTL = 30 * time.Second
	hideTrimDelay  = 2 * time.Second
)

func (l *launcher) iconSigFor(path string) *ui.Signal[*ui.Bitmap] {
	sig, ok := l.iconSigs[path]
	if !ok {
		sig = ui.NewSignal[*ui.Bitmap](l.icons[path])
		l.iconSigs[path] = sig
	}
	return sig
}

// requestIcon returns a cached icon immediately, or marks the app as wanted
// (queued after a short idle) and returns nil so the row shows its letter
// avatar until the icon arrives.
func (l *launcher) requestIcon(app mygo.InstalledApp) *ui.Bitmap {
	// Track this path's own signal so an arriving icon updates only its row
	// rather than rebuilding every visible row's icon subtree.
	if bmp := l.iconSigFor(app.Path).Get(); bmp != nil {
		return bmp
	}
	if b, ok := l.icons[app.Path]; ok {
		return b
	}
	if l.iconQueued[app.Path] {
		return nil
	}
	if l.iconPx == 0 {
		scale := 1.0
		for _, d := range mygo.Screen.Displays() {
			scale = max(scale, d.ScaleFactor)
		}
		l.iconPx = max(1, int(iconSize*scale))
	}
	l.iconWanted[app.Path] = app
	l.iconWantedVer++
	l.armIconDebounce(l.iconWantedVer)
	return nil
}

func (l *launcher) armIconDebounce(ver int) {
	if l.panel == nil {
		return
	}
	if l.iconTimer != nil {
		l.iconTimer.Stop()
	}
	l.iconTimer = time.AfterFunc(iconDebounce, func() {
		if l.panel == nil {
			return
		}
		l.panel.Update(func() {
			if l.iconWantedVer == ver {
				l.flushWantedIcons()
			}
		})
	})
}

// dropWantedIcons forgets queued icon requests and wakes rows to ask again
// for the new visible set, so stale results never spend time loading icons.
func (l *launcher) dropWantedIcons() {
	l.iconWantedVer++
	l.iconGen.Add(1)
	if l.iconTimer != nil {
		l.iconTimer.Stop()
	}
	clear(l.iconWanted)
	l.iconTick.Update(func(v int) int { return v + 1 })
}

// flushWantedIcons queues the icons requested since the last call.
func (l *launcher) flushWantedIcons() {
	gen := l.iconGen.Load()
	for path, app := range l.iconWanted {
		delete(l.iconWanted, path)
		if _, ok := l.icons[path]; ok || l.iconQueued[path] {
			continue
		}
		l.iconQueued[path] = true
		select {
		case l.iconQueue <- iconJob{app: app, px: l.iconPx, gen: gen}:
		default:
			delete(l.iconQueued, path)
		}
	}
}

func (l *launcher) storeIcon(path string, bmp *ui.Bitmap) {
	l.icons[path] = bmp
	delete(l.iconQueued, path)
	if sig, ok := l.iconSigs[path]; ok {
		sig.Set(bmp)
	} else {
		l.iconTick.Update(func(v int) int { return v + 1 })
	}
}

func loadAppsCache(path string) []mygo.InstalledApp {
	data, err := os.ReadFile(path)
	if err != nil {
		return nil
	}
	var apps []mygo.InstalledApp
	if json.Unmarshal(data, &apps) != nil {
		return nil
	}
	return apps
}

func saveAppsCache(path string, apps []mygo.InstalledApp) {
	data, err := json.Marshal(apps)
	if err != nil {
		return
	}
	_ = os.WriteFile(path, data, 0o644)
}

// ensureAppIndex builds a pre-sorted index of apps (keys + result templates)
// whenever the apps slice changes, avoiding per-keystroke string concatenations
// and full O(N log N) natural-name sorts on empty queries.
func (l *launcher) ensureAppIndex(apps []mygo.InstalledApp) []appEntry {
	if len(apps) == len(l.appIndexSrc) && (len(apps) == 0 || &apps[0] == &l.appIndexSrc[0]) {
		return l.appEntries
	}
	l.appIndexSrc = apps
	l.appFolded = false
	if len(apps) == 0 {
		l.appEntries = l.appEntries[:0]
		return l.appEntries
	}
	if cap(l.appEntries) < len(apps) {
		l.appEntries = make([]appEntry, len(apps))
	} else {
		l.appEntries = l.appEntries[:len(apps)]
	}
	for i, app := range apps {
		key := "app:" + app.Path
		l.appEntries[i] = appEntry{
			app: app,
			key: key,
			res: result{key: key, kind: kindApp, title: app.Name, right: "Application", app: app},
		}
	}
	slices.SortStableFunc(l.appEntries, func(a, b appEntry) int {
		return naturalCompare(a.app.Name, b.app.Name)
	})
	base := make([]result, 0, len(l.appEntries)+len(l.commands))
	for i := range l.appEntries {
		base = append(base, l.appEntries[i].res)
	}
	if len(l.appEntries) > 0 {
		base[0].section = "Applications"
	}
	cmdStart := len(base)
	for i := range l.commands {
		base = append(base, l.commands[i].res)
	}
	if len(l.commands) > 0 {
		base[cmdStart].section = "Commands"
	}
	l.baseResults = base
	return l.appEntries
}

// ensureAppFolded ensures every appEntry has its folded SearchText ready.
// Clearing l.appTexts (as benchmarks do to test a cold cache) re-triggers folding.
func (l *launcher) ensureAppFolded(entries []appEntry) {
	if l.appFolded && len(l.appTexts) > 0 {
		return
	}
	if cap(l.appMasks) < len(entries) {
		l.appMasks = make([]uint64, len(entries))
	} else {
		l.appMasks = l.appMasks[:len(entries)]
	}
	for i := range entries {
		st := Text(entries[i].app.Name)
		entries[i].text = st
		l.appMasks[i] = st.Mask()
	}
	l.appFolded = true
	if l.appTexts == nil {
		l.appTexts = make(map[string]SearchText, 1)
	}
	l.appTexts[""] = SearchText{}
}

// candidateFor builds the ranking candidate for an item against the query.
func (l *launcher) candidateFor(key, name string, score int64, exact, prefix bool, q string, now float64) Candidate {
	c := Candidate{Title: score, TitleExact: exact, TitlePrefix: prefix, Frecency: 1.0, Name: name}
	if len(l.table) == 0 {
		return c
	}
	if v := l.table[key]; v != nil {
		c.Frecency = Frecency(v.Anchor, now)
		if q != "" {
			if terms := RecentTerms(v, now); len(terms) > 0 {
				c.Term = TermHitOf(terms, q)
			}
		}
	}
	return c
}

// filterResults builds the palette rows for the current query: calculator,
// then ranked applications, then ranked commands.
func (l *launcher) filterResults() []result {
	q := strings.TrimSpace(l.query.Get())
	if sc := l.topScreen(); sc != nil {
		return l.screenResults(sc, q)
	}
	apps := l.apps.Get()
	_ = l.rankTick.Get() // recompute after an open changes frecency/terms

	// An empty query waits for the first app list instead of flashing
	// commands alone (which would also pick one and scroll the list down).
	if q == "" && len(apps) == 0 {
		return nil
	}

	entries := l.ensureAppIndex(apps)

	if q == "" {
		if home := l.homeResults(entries); len(home) > 0 {
			return home
		}
		if len(l.table) == 0 {
			if !l.hasFavorites() {
				return l.baseResults
			}
			out := make([]result, len(l.baseResults))
			copy(out, l.baseResults)
			return l.prependFavorites(out)
		}
		out := make([]result, 0, len(entries)+len(l.commands))
		now := l.now()
		// Entries are already sorted in natural name order, so only items with
		// Frecency > 1 need sorting; unvisited items follow in O(N) order.
		visited := l.matchBuf[:0]
		for i := range entries {
			if v := l.table[entries[i].key]; v != nil {
				if fre := Frecency(v.Anchor, now); fre > 1.0 {
					visited = append(visited, rankedResult{
						res:  entries[i].res,
						cand: Candidate{Frecency: fre, Name: entries[i].app.Name},
					})
				}
			}
		}
		if len(visited) > 1 {
			slices.SortStableFunc(visited, func(a, b rankedResult) int {
				return Compare(a.cand, b.cand, 0)
			})
		}
		l.matchBuf = visited[:0]
		appStart := len(out)
		for i := range visited {
			out = append(out, visited[i].res)
		}
		for i := range entries {
			if v := l.table[entries[i].key]; v != nil && Frecency(v.Anchor, now) > 1.0 {
				continue
			}
			out = append(out, entries[i].res)
		}
		if len(out) > appStart {
			out[appStart].section = "Applications"
		}

		cmdVisited := l.cmdMatchBuf[:0]
		for i := range l.commands {
			if v := l.table[l.commands[i].id]; v != nil {
				if fre := Frecency(v.Anchor, now); fre > 1.0 {
					cmdVisited = append(cmdVisited, rankedResult{
						res:  l.commands[i].res,
						cand: Candidate{Frecency: fre, Name: l.commands[i].title},
					})
				}
			}
		}
		if len(cmdVisited) > 1 {
			slices.SortStableFunc(cmdVisited, func(a, b rankedResult) int {
				return Compare(a.cand, b.cand, 0)
			})
		}
		l.cmdMatchBuf = cmdVisited[:0]
		cmdStart := len(out)
		for i := range cmdVisited {
			out = append(out, cmdVisited[i].res)
		}
		for i := range l.commands {
			if v := l.table[l.commands[i].id]; v != nil && Frecency(v.Anchor, now) > 1.0 {
				continue
			}
			out = append(out, l.commands[i].res)
		}
		if len(out) > cmdStart {
			out[cmdStart].section = "Commands"
		}
		return l.prependFavorites(out)
	}

	var calcRes result
	hasCalc := false
	if eval, ok := calcEvalFull(q); ok {
		hasCalc = true
		calcRes = result{
			key: "calc", section: "Calculator", kind: kindCalc,
			title: q + " = " + eval.display, right: "Copy Result",
			calcVal: eval.copy, calcExpr: q, calcDisplay: eval.display,
		}
	}

	l.ensureAppFolded(entries)
	now := 0.0
	if len(l.table) > 0 {
		now = l.now()
	}

	query := Text(q)
	qText := query.Folded()
	qLength := query.Len()
	qMask := query.Mask()

	l.ensureAliasMap(apps)
	var aliasMap map[string]SearchText
	if l.settings != nil {
		aliasMap = l.settings.aliasMap
	}
	aliasActive := len(aliasMap) > 0

	appMatches := l.matchBuf[:0]
	for i, m := range l.appMasks {
		e := &entries[i]
		var alias SearchText
		hasAlias := false
		if aliasActive {
			alias, hasAlias = aliasMap[e.key]
		}
		if !hasAlias && qMask&^m != 0 {
			continue
		}
		var o Outcome
		oOK := false
		if qMask&^m == 0 {
			o, oOK = Match(query, e.text)
		}
		titleHit := oOK && Accepts(o, qLength)
		hit, alt, altOK, altHit, altPrefix := AliasNone, Outcome{}, false, false, false
		if hasAlias {
			hit = AliasHitOf(alias.Folded(), qText)
			if hit == AliasNone {
				alt, altOK = Match(query, alias)
				altHit = altOK && Accepts(alt, qLength)
				altPrefix = strings.HasPrefix(alias.Folded(), qText)
			}
		}
		if hit == AliasNone && !titleHit && !altHit {
			continue
		}
		best := int64(-1 << 62)
		if oOK {
			best = o.Value()
		}
		if altOK {
			best = max(best, alt.Value())
		}
		exact := (oOK && o.Exact) || (altOK && alt.Exact)
		prefix := strings.HasPrefix(e.text.Folded(), qText) || (altOK && altPrefix)
		cand := l.candidateFor(e.key, e.app.Name, best, exact, prefix, qText, now)
		cand.Alias = hit
		cand.HasAlias = hasAlias
		appMatches = append(appMatches, rankedResult{res: e.res, cand: cand})
	}
	cmdMatches := l.cmdMatchBuf[:0]
	for i := range l.commands {
		cmd := &l.commands[i]
		best, exact, prefix, matched := int64(-1<<62), false, false, false
		if o, ok := Match(query, cmd.titleText); ok && Accepts(o, qLength) {
			matched = true
			best = max(best, o.Value())
			exact = exact || o.Exact
			prefix = prefix || strings.HasPrefix(cmd.titleText.Folded(), qText)
		}
		if cmd.keywords != "" {
			if o, ok := Match(query, cmd.kwText); ok && Accepts(o, qLength) {
				matched = true
				best = max(best, o.Value())
				exact = exact || o.Exact
				prefix = prefix || strings.HasPrefix(cmd.kwText.Folded(), qText)
			}
		}
		hit, hasAlias := AliasNone, false
		if aliasActive {
			if alias, ok := aliasMap[cmd.id]; ok {
				hasAlias = true
				hit = AliasHitOf(alias.Folded(), qText)
				if hit == AliasNone {
					if alt, ok := Match(query, alias); ok && Accepts(alt, qLength) {
						matched = true
						best = max(best, alt.Value())
						exact = exact || alt.Exact
						prefix = prefix || strings.HasPrefix(alias.Folded(), qText)
					}
				}
			}
		}
		if !matched && hit == AliasNone {
			continue
		}
		cand := l.candidateFor(cmd.id, cmd.title, best, exact, prefix, qText, now)
		cand.Alias = hit
		cand.HasAlias = hasAlias
		cmdMatches = append(cmdMatches, rankedResult{res: cmd.res, cand: cand})
	}
	// Rank apps and commands together, like C++ appsCompute's scored list,
	// then keep the best maxRankedRows before grouping sections by first use.
	scored := append(appMatches, cmdMatches...)
	if len(scored) > 1 {
		slices.SortStableFunc(scored, func(a, b rankedResult) int {
			return Compare(a.cand, b.cand, qLength)
		})
	}
	if len(scored) > maxRankedRows {
		scored = scored[:maxRankedRows]
	}

	featRes := l.featureResults(q)
	afterRes := l.featureAfterResults(q)
	total := len(scored) + len(featRes) + len(afterRes)
	if hasCalc {
		total++
	}
	if total == 0 {
		l.matchBuf = scored[:0]
		l.cmdMatchBuf = cmdMatches[:0]
		return nil
	}
	raw := make([]result, 0, total)
	if hasCalc {
		raw = append(raw, calcRes)
	}
	raw = append(raw, featRes...)
	for i := range scored {
		raw = append(raw, scored[i].res)
	}
	raw = append(raw, afterRes...)
	out := groupByResultSection(raw)
	l.matchBuf = scored[:0]
	l.cmdMatchBuf = cmdMatches[:0]
	return out
}

// resultGroup is the section a row belongs to for grouping, and the carried
// label for subsequent rows of a feature block whose first row named it.
func resultGroup(r result, carried string) (string, string) {
	switch r.kind {
	case kindApp:
		return "Applications", carried
	case kindCommand:
		return "Commands", carried
	}
	if r.section != "" {
		carried = r.section
	}
	return carried, carried
}

// groupByResultSection groups rows by section in the order each section first
// appears, keeping rank order inside a section, as C++ listview::groupBySection
// does. Only the first row of each section keeps the label.
func groupByResultSection(rows []result) []result {
	if len(rows) == 0 {
		return rows
	}
	groups := make([]string, len(rows))
	carried := ""
	for i := range rows {
		groups[i], carried = resultGroup(rows[i], carried)
	}
	out := make([]result, 0, len(rows))
	seen := make(map[string]bool, len(rows))
	for i := range rows {
		g := groups[i]
		if seen[g] {
			continue
		}
		seen[g] = true
		first := true
		for j := range rows {
			if groups[j] != g {
				continue
			}
			r := rows[j]
			if first {
				r.section = g
				first = false
			} else {
				r.section = ""
			}
			out = append(out, r)
		}
	}
	return out
}

func firstSelectable(rs []result) string {
	for _, r := range rs {
		return r.key
	}
	return ""
}

func selectableIndex(rs []result, key string) int {
	return slices.IndexFunc(rs, func(r result) bool { return r.key == key })
}

// selected reads the chosen result and its index. It reads signals with Get
// so a binding that calls it (the footer's action label) follows both the
// chosen row and the results.
func (l *launcher) selected() (result, int) {
	rs := l.results.Get()
	i := selectableIndex(rs, l.chosen.Get())
	if i < 0 {
		return result{}, -1
	}
	return rs[i], i
}

// move chooses the result by from the chosen one.
func (l *launcher) move(by int) {
	rs := l.results.Peek()
	if len(rs) == 0 {
		return
	}
	cur := selectableIndex(rs, l.chosen.Peek())
	if cur < 0 {
		cur = 0
		if by < 0 {
			cur = len(rs) - 1
		}
	} else {
		cur = max(0, min(cur+by, len(rs)-1))
	}
	l.chosen.Set(rs[cur].key)
	if l.list != nil {
		l.list.ScrollTo(cur, 0)
	}
}

// record adds an open to the frecency table and persists it.
func (l *launcher) record(key string) {
	term := ""
	if q := strings.TrimSpace(l.query.Peek()); q != "" {
		term = Text(q).Folded()
	}
	VisitOpen(l.table, key, term, l.now())
	l.rankTick.Update(func(v int) int { return v + 1 })
	if l.rankPath != "" {
		if err := SaveRanking(l.table, l.rankPath); err != nil {
			log.Print(err)
		}
	}
}

// adoptAppRankingKeys renames ranking entries the C++ app keyed by app ID
// or name to this app's "app:"+path row keys, and saves when any moved.
func (l *launcher) adoptAppRankingKeys(apps []mygo.InstalledApp) {
	moved := false
	for _, app := range apps {
		key := "app:" + app.Path
		for _, old := range []string{app.ID, app.Name} {
			if v := l.table[old]; v != nil && old != "" && old != key {
				if l.table[key] == nil {
					l.table[key] = v
				}
				delete(l.table, old)
				moved = true
			}
		}
	}
	if moved && l.rankPath != "" {
		if err := SaveRanking(l.table, l.rankPath); err != nil {
			log.Print(err)
		}
	}
}

// open runs the chosen result and hides the panel first, so the app the user
// was in has the keyboard back until the launched app or panel takes it.
func (l *launcher) open() {
	res, _ := l.selected()
	if res.key == "" {
		return
	}
	l.openResult(res)
}

func (l *launcher) openResult(res result) {
	switch res.kind {
	case kindCalc:
		l.hide()
		l.copyText(res.calcVal)
	case kindItem:
		l.runItem(res)
	case kindCommand:
		cmd := l.commandByID(res.key)
		if cmd == nil || !cmd.keepOpen {
			l.hide()
		}
		l.record(res.key)
		if cmd != nil {
			if err := cmd.run(); err != nil {
				log.Printf("command %s: %v", cmd.title, err)
			}
		}
	case kindApp:
		l.hide()
		l.record(res.key)
		if err := l.launch(res.app); err != nil {
			log.Printf("launching %s: %v", res.app.Name, err)
		}
	}
}

// load lists the installed apps on a goroutine. Overlapping calls are
// coalesced, warm caches skip redundant refreshes within appsRefreshTTL, and
// unchanged app lists avoid rewriting disk cache or invalidating UI memos.
func (l *launcher) load(force bool) {
	if l.loadingApps {
		return
	}
	prev := l.apps.Peek()
	hadApps := len(prev) > 0
	if !force && hadApps && !l.lastLoaded.IsZero() && time.Since(l.lastLoaded) < appsRefreshTTL {
		return
	}
	l.loadingApps = true
	l.loading.Set(true)
	go func() {
		apps, err := mygo.Shell.InstalledApps()
		if err != nil {
			log.Print(err)
		}
		changed := !slices.Equal(prev, apps)
		if changed && len(apps) > 0 && l.appsPath != "" {
			saveAppsCache(l.appsPath, apps)
		}
		if l.panel == nil {
			return
		}
		l.panel.Update(func() {
			l.loadingApps = false
			l.lastLoaded = time.Now()
			if changed {
				l.adoptAppRankingKeys(apps)
				l.apps.Set(apps)
			}
			l.loading.Set(false)
			// The app list arrived after the panel first opened: put the view
			// back at the top so the first app (the new choice) shows without
			// having to scroll past wherever the loading state was.
			if !hadApps && l.list != nil {
				l.list.ScrollTo(0, s.Start)
			}
			if !l.panel.IsVisible() && l.trimOnHide {
				l.scheduleHideTrim()
			}
		})
	}()
}

func (l *launcher) ensurePanel() {
	if l.panel != nil {
		return
	}
	if !l.iconWorkerOn {
		l.iconWorkerOn = true
		go l.runIconWorkerLoop()
	}
	opts := mygo.WindowOptions{
		Title:           "NanoCast",
		Panel:           true,
		Hidden:          true,
		Frameless:       true,
		BackgroundColor: "#1f1f1f",
		CornerRadius:    16,
		Width:           width,
		Height:          height,
		DisableResize:   true,
		Content:         ui.View(l.view),
	}
	if l.useGlass {
		opts.Transparent = true
		opts.Vibrancy = mygo.VibrancyGlass
	}
	l.panel = mygo.NewWindow(opts)
	l.panel.OnClose(func(e *mygo.CloseEvent) {
		if e.Quitting {
			return
		}
		e.PreventDefault()
		l.hidePanel()
	})
	l.panel.OnBlur(l.hidePanel)
}

func (l *launcher) hidePanel() {
	if l.panel == nil {
		return
	}
	l.iconWantedVer++
	l.iconGen.Add(1)
	if l.iconTimer != nil {
		l.iconTimer.Stop()
	}
	clear(l.iconWanted)
	l.closeActionMenu()
	l.popAll()
	closeExtensionRuns(l)
	l.panel.Hide()
	if l.trimOnHide {
		l.scheduleHideTrim()
	}
}

func (l *launcher) scheduleHideTrim() {
	if l.hideTimer != nil {
		l.hideTimer.Stop()
	}
	l.hideTimer = time.AfterFunc(hideTrimDelay, func() {
		if l.panel == nil {
			return
		}
		l.panel.Update(func() {
			if l.panel == nil || l.panel.IsVisible() {
				return
			}
			l.releaseIdleCaches()
			go func() {
				runtime.GC()
				debug.FreeOSMemory()
				trimWorkingSet()
			}()
		})
	})
}

// releaseIdleCaches drops cached icon bitmaps and transient search scratch
// buffers while the panel is hidden so idle memory stays flat across opens.
func (l *launcher) releaseIdleCaches() {
	if len(l.icons) > 0 || len(l.iconSigs) > 0 {
		clear(l.icons)
		clear(l.iconSigs)
		clear(l.iconQueued)
		clear(l.iconWanted)
		l.iconTick.Update(func(v int) int { return v + 1 })
	}
	l.matchBuf = nil
	l.cmdMatchBuf = nil
}

// show shows the panel on the display with the pointer, a third of the way
// down, with an empty query.
func (l *launcher) show() {
	l.capturePreviousWindow()
	l.ensurePanel()
	if l.hideTimer != nil {
		l.hideTimer.Stop()
	}
	l.reloadUserLists()
	l.closeActionMenu()
	d := mygo.Screen.DisplayNearestPoint(mygo.Screen.CursorScreenPoint())
	w, h := l.panel.Size()
	l.panel.SetPosition(d.WorkArea.X+(d.WorkArea.Width-w)/2, d.WorkArea.Y+(d.WorkArea.Height-h)/3)
	l.query.Set("")
	if len(l.apps.Peek()) > 0 && l.results != nil {
		l.chosen.Set(firstSelectable(l.results.Peek()))
	} else {
		l.chosen.Set("")
	}
	l.load(false)
	if l.list != nil {
		l.list.ScrollTo(0, s.Start)
	}
	l.input.Focus()
	l.panel.Show()
}

func (l *launcher) toggle() {
	if l.panel != nil && l.panel.IsVisible() {
		l.hidePanel()
	} else {
		l.show()
	}
}

func (l *launcher) ready(hidden, measure bool) {
	if !measure {
		// Register before the view is made, so the footer shows the shortcut
		// the app actually got.
		l.registerLauncherHotkey()
	}
	if measure {
		// Keep the window hidden; preload apps so idle memory includes the index.
		l.ensurePanel()
		l.load(true)
		return
	}
	l.setUpTray()
	l.startFeatures()
	if !hidden && !mygo.App.WasOpenedAtLogin() && !onboardingOpen() {
		l.ensurePanel()
		l.show()
	}
}

func (l *launcher) setUpTray() {
	var err error
	l.tray, err = mygo.NewTray(mygo.TrayOptions{
		Icon: trayIcon(), IconIsTemplate: true, ToolTip: "NanoCast",
	})
	if err != nil {
		log.Print("no tray icon: ", err)
		return
	}
	l.tray.OnClick(func() { l.show() })
	items := []*mygo.MenuItem{
		{Label: "Open NanoCast", Accelerator: l.shortcut, Click: func(*mygo.MenuItem, *mygo.Window) { l.show() }},
		mygo.Separator(),
		{Label: "Reload settings", Click: func(*mygo.MenuItem, *mygo.Window) { l.reloadSettings() }},
		{Label: "Open settings.ini", Click: func(*mygo.MenuItem, *mygo.Window) { l.openSettingsFile() }},
		{Label: "Start at login", Type: mygo.MenuItemCheckbox, ID: "login", Checked: mygo.App.OpenAtLogin(),
			Click: func(it *mygo.MenuItem, _ *mygo.Window) {
				if err := mygo.App.SetOpenAtLogin(it.Checked); err != nil {
					log.Print(err)
				}
			}},
	}
	if extra := l.featureTrayItems(); len(extra) > 0 {
		items = append(items, mygo.Separator())
		items = append(items, extra...)
	}
	items = append(items, mygo.Separator(), &mygo.MenuItem{Role: mygo.RoleQuit})
	menu := mygo.NewMenu(items)
	l.tray.SetMenu(menu)
	l.updateTrayTooltip()
	mygo.App.OnWillQuit(func(*mygo.QuitEvent) { l.tray.Destroy() })
}

// trayIcon draws a magnifying glass, black on transparent for macOS to tint,
// blue elsewhere to show on light and dark taskbars alike.
func trayIcon() []byte {
	img := image.NewNRGBA(image.Rect(0, 0, 32, 32))
	ink := color.NRGBA{R: 79, G: 124, B: 255, A: 255}
	if runtime.GOOS == "darwin" {
		ink = color.NRGBA{A: 255}
	}
	for y := range 32 {
		for x := range 32 {
			dx, dy := float64(x)-13, float64(y)-13
			if r := dx*dx + dy*dy; r >= 7*7 && r <= 10*10 {
				img.Set(x, y, ink)
			}
		}
	}
	for i := range 8 { // the handle
		draw.Draw(img, image.Rect(20+i, 20+i, 23+i, 23+i), image.NewUniform(ink), image.Point{}, draw.Src)
	}
	var b bytes.Buffer
	_ = png.Encode(&b, img)
	return b.Bytes()
}

func main() {
	if len(os.Args) > 1 && os.Args[1] == "--dictation-helper" {
		os.Exit(runDictationHelper())
	}
	hidden, measure, glass, noTrim := false, false, false, false
	for _, a := range os.Args[1:] {
		switch a {
		case "--hidden":
			hidden = true
		case "--measure":
			measure = true
		case "--glass":
			glass = true
		case "--no-trim":
			noTrim = true
		}
	}
	if os.Getenv("NANOCAST_GLASS") == "1" {
		glass = true
	}
	// Default to MyGo's software rasterizer + opaque GDI surface unless acrylic
	// glass or GPU rendering is explicitly requested. Skipping D3D11 +
	// DirectComposition saves ~36 MB commit, ~25 MB private working set, and
	// ~25 driver threads while keeping rounded corners, shadow, and dark theme.
	if !glass && os.Getenv("MYGO_GPU") == "" {
		_ = os.Setenv("MYGO_GPU", "0")
	}
	if os.Getenv("GOGC") == "" {
		debug.SetGCPercent(25)
	}
	if os.Getenv("GOMEMLIMIT") == "" {
		debug.SetMemoryLimit(12 << 20)
	}
	if !measure && !mygo.App.RequestSingleInstanceLock() {
		return // the running launcher shows itself (OnSecondInstance)
	}
	l := newLauncher()
	if glass {
		l.useGlass = true
	}
	l.trimOnHide = !noTrim
	mygo.App.SetName("NanoCast")
	mygo.App.SetActivationPolicy(mygo.ActivationPolicyAccessory)
	mygo.App.OnWindowAllClosed(func() {})
	mygo.App.OnSecondInstance(func([]string, string) { l.show() })
	mygo.App.WhenReady(func() { l.ready(hidden, measure) })
	if err := mygo.App.Run(); err != nil {
		log.Fatal(err)
	}
}
