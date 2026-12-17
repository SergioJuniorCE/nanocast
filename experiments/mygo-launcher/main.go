// NanoCast MyGo is an exploratory port of NanoCast's launcher palette to the
// MyGo framework's native UI: a Raycast-style panel with installed-app search,
// fuzzy matching, frecency ranking, an inline calculator and a command registry.
//
// It is not a port of all of NanoCast: extensions, notes, clipboard history,
// window management and the rest are absent. See README.md.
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
	"slices"
	"sort"
	"strings"
	"time"

	"github.com/egoist/mygo"
	s "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
)

const (
	width, height = 720, 460
	iconSize      = 20 // DIPs
)

// shortcuts are tried in turn: the first one free is the app's.
var shortcuts = []string{"Alt+Space", "Ctrl+Alt+Space", "Alt+Shift+Space"}

type resultKind int

const (
	kindApp resultKind = iota
	kindCommand
	kindCalc
)

// result is one palette row. Only the first row of a section carries its
// label, so headers scroll with the rows and are never selected or stuck.
type result struct {
	key     string
	section string // section label shown above this row, when it starts one
	kind    resultKind
	title   string
	right   string // right-hand category label ("Application", "Command"…)
	app     mygo.InstalledApp
	calcVal string
}

func resultsEqual(a, b []result) bool {
	return slices.EqualFunc(a, b, func(x, y result) bool {
		return x.key == y.key && x.section == y.section && x.kind == y.kind &&
			x.title == y.title && x.right == y.right && x.calcVal == y.calcVal &&
			x.app == y.app
	})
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
	// icons is read and written on the main thread. Rows ask requestIcon
	// for an icon; missing ones are queued to iconWorker so shell icon
	// extraction never blocks a frame for a whole batch.
	icons         map[string]*ui.Bitmap // by app path; nil where the app has none
	iconQueued    map[string]bool
	iconQueue     chan iconJob
	iconTick      *ui.Signal[int]
	iconPx        int
	iconWanted    map[string]mygo.InstalledApp
	iconWantedVer int
	loadIcon      func(mygo.InstalledApp, int) *ui.Bitmap
	appTexts      map[string]SearchText
	commands      []command

	configDir string
	appsPath  string
	rankPath  string
	table     Table
	now       func() float64

	// System boundaries, swapped in tests.
	launch   func(mygo.InstalledApp) error
	hide     func()
	copyText func(string)
	quit     func()
	iconOf   func(mygo.InstalledApp) *ui.Bitmap
}

func defaultConfigDir() string {
	base, err := os.UserConfigDir()
	if err != nil {
		base = os.TempDir()
	}
	return filepath.Join(base, "NanoCast", "mygo-explore")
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
		apps:       ui.NewSignalFunc(loadAppsCache(appsPath), nil),
		query:      ui.NewSignal(""),
		loading:    ui.NewSignal(false),
		rankTick:   ui.NewSignal(0),
		chosen:     ui.NewSignal(""),
		iconTick:   ui.NewSignal(0),
		icons:      map[string]*ui.Bitmap{},
		iconQueued: map[string]bool{},
		iconWanted: map[string]mygo.InstalledApp{},
		iconQueue:  make(chan iconJob, 512),
		appTexts:   map[string]SearchText{},
		configDir:  configDir,
		appsPath:   appsPath,
		now:        func() float64 { return float64(time.Now().UnixNano()) / 1e9 },
		launch:     mygo.Shell.LaunchApp,
		copyText:   mygo.Clipboard.WriteText,
		quit:       mygo.App.Quit,
	}
	l.rankPath = filepath.Join(configDir, "ranking.tsv")
	l.table = LoadRanking(l.rankPath, l.now())
	l.commands = l.buildCommands()
	l.hide = func() { l.panel.Hide() }
	l.loadIcon = l.fetchIcon
	l.iconOf = l.requestIcon
	return l
}

// iconJob is one app icon to draw, at the pixel size iconPx.
type iconJob struct {
	app mygo.InstalledApp
	px  int
}

// iconDebounce waits until typing or scrolling pauses before extracting
// icons, so a quick burst of keystrokes never queues a batch of shell calls.
const iconDebounce = 150 * time.Millisecond

// requestIcon returns a cached icon immediately, or marks the app as wanted
// (queued after a short idle) and returns nil so the row shows its letter
// avatar until the icon arrives.
func (l *launcher) requestIcon(app mygo.InstalledApp) *ui.Bitmap {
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
	ver := l.iconWantedVer
	time.AfterFunc(iconDebounce, func() {
		if l.panel == nil {
			return
		}
		l.panel.Update(func() {
			if l.iconWantedVer == ver {
				l.flushWantedIcons()
			}
		})
	})
	return nil
}

// dropWantedIcons forgets queued icon requests and wakes rows to ask again
// for the new visible set, so stale results never spend time loading icons.
func (l *launcher) dropWantedIcons() {
	l.iconWantedVer++
	clear(l.iconWanted)
	l.iconTick.Update(func(v int) int { return v + 1 })
}

// flushWantedIcons queues the icons requested since the last call.
func (l *launcher) flushWantedIcons() {
	for path, app := range l.iconWanted {
		delete(l.iconWanted, path)
		if _, ok := l.icons[path]; ok || l.iconQueued[path] {
			continue
		}
		l.iconQueued[path] = true
		select {
		case l.iconQueue <- iconJob{app: app, px: l.iconPx}:
		default:
			delete(l.iconQueued, path)
		}
	}
}

// fetchIcon is the slow shell call, run by iconWorker off the UI thread.
// Shell.FileIcon marshals the COM work to the main thread, so the worker
// requests one icon at a time and the event loop keeps handling input and
// painting between them.
func (l *launcher) fetchIcon(app mygo.InstalledApp, px int) *ui.Bitmap {
	data, err := mygo.Shell.FileIcon(app.Path, px)
	if err != nil || len(data) == 0 {
		return nil
	}
	bitmap, _ := ui.DecodeBitmap(data)
	return bitmap
}

func (l *launcher) iconWorker() {
	for job := range l.iconQueue {
		bmp := l.loadIcon(job.app, job.px)
		app := job.app
		if l.panel != nil {
			l.panel.Update(func() { l.storeIcon(app.Path, bmp) })
		} else {
			l.storeIcon(app.Path, bmp)
		}
	}
}

func (l *launcher) storeIcon(path string, bmp *ui.Bitmap) {
	l.icons[path] = bmp
	delete(l.iconQueued, path)
	l.iconTick.Update(func(v int) int { return v + 1 })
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

// candidateFor builds the ranking candidate for an item against the query.
func (l *launcher) candidateFor(key, name string, score int64, exact, prefix bool, q string, now float64) Candidate {
	v := l.table[key]
	fre := 1.0
	var terms []string
	if v != nil {
		fre = Frecency(v.Anchor, now)
		terms = RecentTerms(v, now)
	}
	c := Candidate{Title: score, TitleExact: exact, TitlePrefix: prefix, Frecency: fre, Name: name}
	if q != "" {
		c.Term = TermHitOf(terms, q)
	}
	return c
}

// filterResults builds the palette rows for the current query: calculator,
// then ranked applications, then ranked commands.
func (l *launcher) filterResults() []result {
	q := strings.TrimSpace(l.query.Get())
	apps := l.apps.Get()
	_ = l.rankTick.Get() // recompute after an open changes frecency/terms
	now := l.now()
	var out []result
	if q != "" {
		if val, ok := calcEval(q); ok {
			out = append(out, result{
				key: "calc", section: "Calculator", kind: kindCalc,
				title: q + " = " + val, right: "Copy Result", calcVal: val,
			})
		}
	}
	// An empty query waits for the first app list instead of flashing
	// commands alone (which would also pick one and scroll the list down).
	if q == "" && len(apps) == 0 {
		return out
	}

	query := Text(q)
	qText := string(query.Units)
	qLength := len(query.Units)

	type ranked struct {
		res  result
		cand Candidate
	}

	var appMatches []ranked
	for _, app := range apps {
		key := "app:" + app.Path
		if q == "" {
			appMatches = append(appMatches, ranked{
				res:  result{key: key, kind: kindApp, title: app.Name, right: "Application", app: app},
				cand: l.candidateFor(key, app.Name, 0, false, false, qText, now),
			})
			continue
		}
		st, ok := l.appTexts[app.Path]
		if !ok {
			st = Text(app.Name)
			l.appTexts[app.Path] = st
		}
		o, hit := Match(query, st)
		if !hit || !Accepts(o, qLength) {
			continue
		}
		prefix := strings.HasPrefix(string(st.Units), qText)
		appMatches = append(appMatches, ranked{
			res:  result{key: key, kind: kindApp, title: app.Name, right: "Application", app: app},
			cand: l.candidateFor(key, app.Name, o.Value(), o.Exact, prefix, qText, now),
		})
	}
	sort.SliceStable(appMatches, func(i, j int) bool {
		return Compare(appMatches[i].cand, appMatches[j].cand, qLength) < 0
	})
	if len(appMatches) > 0 {
		appMatches[0].res.section = "Applications"
		for _, m := range appMatches {
			out = append(out, m.res)
		}
	}

	var cmdMatches []ranked
	for _, cmd := range l.commands {
		key := cmd.id
		res := result{key: key, kind: kindCommand, title: cmd.title, right: "Command"}
		if q == "" {
			cmdMatches = append(cmdMatches, ranked{res: res, cand: l.candidateFor(key, cmd.title, 0, false, false, qText, now)})
			continue
		}
		best, exact, prefix, matched := int64(-1<<62), false, false, false
		for _, hay := range []string{cmd.title, cmd.keywords} {
			if hay == "" {
				continue
			}
			ht := Text(hay)
			o, ok := Match(query, ht)
			if !ok || !Accepts(o, qLength) {
				continue
			}
			matched = true
			best = max(best, o.Value())
			exact = exact || o.Exact
			prefix = prefix || strings.HasPrefix(string(ht.Units), qText)
		}
		if !matched {
			continue
		}
		cmdMatches = append(cmdMatches, ranked{res: res, cand: l.candidateFor(key, cmd.title, best, exact, prefix, qText, now)})
	}
	sort.SliceStable(cmdMatches, func(i, j int) bool {
		return Compare(cmdMatches[i].cand, cmdMatches[j].cand, qLength) < 0
	})
	if len(cmdMatches) > 0 {
		cmdMatches[0].res.section = "Commands"
		for _, m := range cmdMatches {
			out = append(out, m.res)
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
		term = string(Text(q).Units)
	}
	VisitOpen(l.table, key, term, l.now())
	l.rankTick.Update(func(v int) int { return v + 1 })
	if l.rankPath != "" {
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
	switch res.kind {
	case kindCalc:
		l.hide()
		l.copyText(res.calcVal)
	case kindCommand:
		l.hide()
		l.record(res.key)
		if cmd := l.commandByID(res.key); cmd != nil {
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

// load lists the installed apps on a goroutine, as at each show, where apps
// may have come or gone since. When apps were already cached, the refresh is
// silent: no scroll reset or selection change while the user works.
func (l *launcher) load() {
	hadApps := len(l.apps.Peek()) > 0
	l.loading.Set(true)
	go func() {
		apps, err := mygo.Shell.InstalledApps()
		if err != nil {
			log.Print(err)
		}
		if len(apps) > 0 && l.appsPath != "" {
			saveAppsCache(l.appsPath, apps)
		}
		l.panel.Update(func() {
			l.apps.Set(apps)
			l.loading.Set(false)
			// The app list arrived after the panel first opened: put the view
			// back at the top so the first app (the new choice) shows without
			// having to scroll past wherever the loading state was.
			if !hadApps && l.list != nil {
				l.list.ScrollTo(0, s.Start)
			}
		})
	}()
}

// show shows the panel on the display with the pointer, a third of the way
// down, with an empty query.
func (l *launcher) show() {
	if l.panel == nil {
		return
	}
	d := mygo.Screen.DisplayNearestPoint(mygo.Screen.CursorScreenPoint())
	w, h := l.panel.Size()
	l.panel.SetPosition(d.WorkArea.X+(d.WorkArea.Width-w)/2, d.WorkArea.Y+(d.WorkArea.Height-h)/3)
	l.query.Set("")
	if len(l.apps.Peek()) > 0 && l.results != nil {
		l.chosen.Set(firstSelectable(l.results.Peek()))
	} else {
		l.chosen.Set("")
	}
	l.load()
	if l.list != nil {
		l.list.ScrollTo(0, s.Start)
	}
	l.input.Focus()
	l.panel.Show()
}

func (l *launcher) toggle() {
	if l.panel == nil {
		return
	}
	if l.panel.IsVisible() {
		l.panel.Hide()
	} else {
		l.show()
	}
}

func (l *launcher) ready(hidden, measure bool) {
	go l.iconWorker()
	if !measure {
		// Register before the view is made, so the footer shows the shortcut
		// the app actually got.
		for _, s := range shortcuts {
			if err := mygo.GlobalShortcut.Register(s, l.toggle); err == nil {
				l.shortcut = s
				break
			} else {
				log.Printf("shortcut %s: %v", s, err)
			}
		}
	}
	l.panel = mygo.NewWindow(mygo.WindowOptions{
		Title:         "NanoCast MyGo",
		Panel:         true,
		Hidden:        true,
		Frameless:     true,
		Transparent:   true,
		Vibrancy:      mygo.VibrancyGlass,
		CornerRadius:  16,
		Width:         width,
		Height:        height,
		DisableResize: true,
		Content:       ui.View(l.view),
	})
	l.panel.OnClose(func(e *mygo.CloseEvent) {
		if e.Quitting {
			return
		}
		e.PreventDefault()
		l.panel.Hide()
	})
	l.panel.OnBlur(l.panel.Hide)

	if measure {
		// Keep the window hidden; preload apps so idle memory includes the index.
		l.load()
		return
	}
	l.setUpTray()
	if !hidden && !mygo.App.WasOpenedAtLogin() {
		l.show()
	}
}

func (l *launcher) setUpTray() {
	var err error
	l.tray, err = mygo.NewTray(mygo.TrayOptions{
		Icon: trayIcon(), IconIsTemplate: true, ToolTip: "NanoCast MyGo",
	})
	if err != nil {
		log.Print("no tray icon: ", err)
		return
	}
	menu := mygo.NewMenu([]*mygo.MenuItem{
		{Label: "Open NanoCast", Accelerator: l.shortcut, Click: func(*mygo.MenuItem, *mygo.Window) { l.show() }},
		mygo.Separator(),
		{Label: "Open at Login", Type: mygo.MenuItemCheckbox, ID: "login", Checked: mygo.App.OpenAtLogin(),
			Click: func(it *mygo.MenuItem, _ *mygo.Window) {
				if err := mygo.App.SetOpenAtLogin(it.Checked); err != nil {
					log.Print(err)
				}
			}},
		mygo.Separator(),
		{Role: mygo.RoleQuit},
	})
	l.tray.SetMenu(menu)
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
	hidden, measure := false, false
	for _, a := range os.Args[1:] {
		switch a {
		case "--hidden":
			hidden = true
		case "--measure":
			measure = true
		}
	}
	if !measure && !mygo.App.RequestSingleInstanceLock() {
		return // the running launcher shows itself (OnSecondInstance)
	}
	l := newLauncher()
	mygo.App.SetName("NanoCast MyGo")
	mygo.App.SetActivationPolicy(mygo.ActivationPolicyAccessory)
	mygo.App.OnWindowAllClosed(func() {})
	mygo.App.OnSecondInstance(func([]string, string) { l.show() })
	mygo.App.WhenReady(func() { l.ready(hidden, measure) })
	if err := mygo.App.Run(); err != nil {
		log.Fatal(err)
	}
}
