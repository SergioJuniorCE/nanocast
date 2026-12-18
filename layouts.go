// Window layouts: saved arrangements of windows on displays. Pure model,
// geometry, matching and layouts.ini format (src/layouts.h).
package main

import (
	"math"
	"os"
	"slices"
	"sort"
	"strconv"
	"strings"
	"unicode/utf8"
)

const (
	layMaxEntries = 64
	layMaxLayouts = 128
)

type layState int

const (
	layNormal layState = iota
	layMaximized
	layMinimized
)

func layStateName(s layState) string {
	switch s {
	case layMaximized:
		return "maximized"
	case layMinimized:
		return "minimized"
	default:
		return "normal"
	}
}

func layParseState(text string) layState {
	if strings.EqualFold(text, "maximized") {
		return layMaximized
	}
	if strings.EqualFold(text, "minimized") {
		return layMinimized
	}
	return layNormal
}

// layLaunchTarget is the ShellExecute target for a missing app: packaged
// AppUserModelIDs open through AppsFolder, classic apps by path with an
// AppsFolder fallback.
func layLaunchTarget(entry layEntry) string {
	if entry.AppID != "" && strings.Contains(entry.AppID, "!") {
		return "shell:AppsFolder\\" + entry.AppID
	}
	if entry.App != "" {
		return entry.App
	}
	if entry.AppID != "" {
		return "shell:AppsFolder\\" + entry.AppID
	}
	return ""
}

func layTrim(s string) string {
	return strings.Trim(s, " \t\r\n")
}

func layFolded(s string) string {
	return strings.ToLower(s)
}

// layNormRect is a rect relative to a work area, as fractions of its width
// and height.
type layNormRect struct {
	X0, Y0, X1, Y1 float64
}

func laySanitize(n layNormRect) layNormRect {
	clamp := func(v, fallback float64) float64 {
		if math.IsNaN(v) || math.IsInf(v, 0) {
			return fallback
		}
		return min(1.0, max(0.0, v))
	}
	r := layNormRect{clamp(n.X0, 0), clamp(n.Y0, 0), clamp(n.X1, 1), clamp(n.Y1, 1)}
	if r.X1 < r.X0 {
		r.X0, r.X1 = r.X1, r.X0
	}
	if r.Y1 < r.Y0 {
		r.Y0, r.Y1 = r.Y1, r.Y0
	}
	return r
}

func layNormalize(r wlRect, work wlRect) layNormRect {
	if wlWidth(work) <= 0 || wlHeight(work) <= 0 {
		return layNormRect{0, 0, 1, 1}
	}
	w, h := float64(wlWidth(work)), float64(wlHeight(work))
	return laySanitize(layNormRect{
		float64(r.Left-work.Left) / w,
		float64(r.Top-work.Top) / h,
		float64(r.Right-work.Left) / w,
		float64(r.Bottom-work.Top) / h,
	})
}

func layDenormalize(n layNormRect, work wlRect) wlRect {
	if wlWidth(work) <= 0 || wlHeight(work) <= 0 {
		return wlRect{}
	}
	f := laySanitize(n)
	w, h := float64(wlWidth(work)), float64(wlHeight(work))
	r := wlRounded(float64(work.Left)+f.X0*w, float64(work.Top)+f.Y0*h,
		float64(work.Left)+f.X1*w, float64(work.Top)+f.Y1*h)
	if r.Right <= r.Left {
		r.Right = r.Left + 1
	}
	if r.Bottom <= r.Top {
		r.Bottom = r.Top + 1
	}
	return wlClamped(r, work)
}

type layEntry struct {
	App     string // executable path
	AppID   string // AppUserModelID, when the window exposes one
	Title   string
	Display string // monitor device name, such as \\.\DISPLAY1
	Work    wlRect // work area when saved
	X0, Y0  float64
	X1, Y1  float64
	State   layState
}

func (e layEntry) rect() layNormRect {
	return laySanitize(layNormRect{e.X0, e.Y0, e.X1, e.Y1})
}

func (e *layEntry) setRect(n layNormRect) {
	r := laySanitize(n)
	e.X0, e.Y0, e.X1, e.Y1 = r.X0, r.Y0, r.X1, r.Y1
}

type layLayout struct {
	Name    string
	Entries []layEntry
}

type layDisplay struct {
	Device string
	Work   wlRect
}

// layMatchDisplay maps a saved entry to a connected display: exact identity,
// then same device at a new resolution, then same work area, then the nearest
// display by centre; -1 when nothing is connected.
func layMatchDisplay(entry layEntry, displays []layDisplay) int {
	if len(displays) == 0 {
		return -1
	}
	if entry.Display != "" {
		for i := range displays {
			if strings.EqualFold(displays[i].Device, entry.Display) && displays[i].Work == entry.Work {
				return i
			}
		}
		for i := range displays {
			if strings.EqualFold(displays[i].Device, entry.Display) {
				return i
			}
		}
	}
	for i := range displays {
		if displays[i].Work == entry.Work {
			return i
		}
	}
	ex := int64(entry.Work.Left) + int64(entry.Work.Right)
	ey := int64(entry.Work.Top) + int64(entry.Work.Bottom)
	best := int64(math.MaxInt64)
	bestIndex := 0
	for i := range displays {
		dx := ex - (int64(displays[i].Work.Left) + int64(displays[i].Work.Right))
		dy := ey - (int64(displays[i].Work.Top) + int64(displays[i].Work.Bottom))
		distance := absInt64(dx) + absInt64(dy)
		if distance < best {
			best = distance
			bestIndex = i
		}
	}
	return bestIndex
}

func absInt64(v int64) int64 {
	if v < 0 {
		return -v
	}
	return v
}

func layDisplayForRect(r wlRect, displays []layDisplay) int {
	if len(displays) == 0 {
		return -1
	}
	best := -1
	var bestArea int64
	for i := range displays {
		o := wlIntersect(displays[i].Work, r)
		area := int64(wlWidth(o)) * int64(wlHeight(o))
		if area > bestArea {
			best = i
			bestArea = area
		}
	}
	if best >= 0 {
		return best
	}
	cx := r.Left + wlWidth(r)/2
	cy := r.Top + wlHeight(r)/2
	for i := range displays {
		if wlContains(displays[i].Work, cx, cy) {
			return i
		}
	}
	ex := int64(cx) * 2
	ey := int64(cy) * 2
	nearest := int64(math.MaxInt64)
	index := 0
	for i := range displays {
		dx := ex - (int64(displays[i].Work.Left) + int64(displays[i].Work.Right))
		dy := ey - (int64(displays[i].Work.Top) + int64(displays[i].Work.Bottom))
		d := absInt64(dx) + absInt64(dy)
		if d < nearest {
			nearest = d
			index = i
		}
	}
	return index
}

func laySameIdentity(appA, appIdA, appB, appIdB string) bool {
	if appIdA != "" && appIdB != "" && strings.EqualFold(appIdA, appIdB) {
		return true
	}
	return appA != "" && appB != "" && strings.EqualFold(appA, appB)
}

func laySameApp(entry, other layEntry) bool {
	return laySameIdentity(entry.App, entry.AppID, other.App, other.AppID)
}

type layLiveWindow struct {
	Handle int // opaque to the pure layer, such as a Win32 HWND cast to intptr_t
	App    string
	AppID  string
	Title  string
}

type layWindow struct {
	hwnd  uintptr
	live  layLiveWindow
	frame wlRect // normal frame in virtual-screen coordinates
	state layState
}

func laySameAppLive(entry layEntry, window layLiveWindow) bool {
	return laySameIdentity(entry.App, entry.AppID, window.App, window.AppID)
}

// laySimilarTitle is a port of RoomWindowMatcher.isSimilar: titles sharing a
// meaningful part, folded for case, diacritics and width.
func laySimilarTitle(lhs, rhs string) bool {
	left := []rune(Normalized(lhs))
	right := []rune(Normalized(rhs))
	if len(left) < 4 || len(right) < 4 {
		return false
	}
	ls, rs := string(left), string(right)
	if strings.Contains(ls, rs) || strings.Contains(rs, ls) {
		return true
	}
	common := 0
	for common < len(left) && common < len(right) && left[common] == right[common] {
		common++
	}
	return common >= min(12, min(len(left), len(right))*2/3)
}

// layMatchAll is a greedy multi-pass assignment: exact title, then similar
// title, then any window of the app. Every entry and live window is used at
// most once; preclaimed live windows are already taken.
func layMatchAll(entries []layEntry, live []layLiveWindow, preclaimed []bool) []int {
	result := make([]int, len(entries))
	for i := range result {
		result[i] = -1
	}
	used := make([]bool, len(live))
	for i := range live {
		if i < len(preclaimed) {
			used[i] = preclaimed[i]
		}
	}
	pass := func(accepts func(layEntry, layLiveWindow) bool) {
		for e := range entries {
			if result[e] >= 0 {
				continue
			}
			for l := range live {
				if used[l] || !laySameAppLive(entries[e], live[l]) || !accepts(entries[e], live[l]) {
					continue
				}
				result[e] = l
				used[l] = true
				break
			}
		}
	}
	pass(func(entry layEntry, live layLiveWindow) bool {
		return entry.Title != "" && entry.Title == live.Title
	})
	pass(func(entry layEntry, live layLiveWindow) bool {
		return laySimilarTitle(entry.Title, live.Title)
	})
	pass(func(layEntry, layLiveWindow) bool { return true })
	return result
}

// layFindWindow looks up a single entry against unclaimed live windows in the
// same pass order as layMatchAll.
func layFindWindow(entry layEntry, live []layLiveWindow, used []bool) int {
	isUsed := func(l int) bool { return l < len(used) && used[l] }
	for pass := 0; pass < 3; pass++ {
		for l := range live {
			if isUsed(l) || !laySameAppLive(entry, live[l]) {
				continue
			}
			var ok bool
			if pass == 0 {
				ok = entry.Title != "" && entry.Title == live[l].Title
			} else if pass == 1 {
				ok = laySimilarTitle(entry.Title, live[l].Title)
			} else {
				ok = true
			}
			if ok {
				return l
			}
		}
	}
	return -1
}

type layPlanItem struct {
	Entry   int
	Display int
	Target  wlRect
	State   layState
	Live    int // index into the live vector; -1: launch the app
}

// layPlan decides every write before any Win32 call. Missing displays map to
// the closest one.
func layPlan(layout layLayout, displays []layDisplay, live []layLiveWindow) []layPlanItem {
	if len(displays) == 0 {
		return nil
	}
	matched := layMatchAll(layout.Entries, live, nil)
	out := make([]layPlanItem, 0, len(layout.Entries))
	for i := range layout.Entries {
		entry := layout.Entries[i]
		d := layMatchDisplay(entry, displays)
		if d < 0 {
			continue
		}
		out = append(out, layPlanItem{i, d, layDenormalize(entry.rect(), displays[d].Work), entry.State, matched[i]})
	}
	return out
}

// ---- layouts.ini -------------------------------------------------------------

func layOneLine(s string) string {
	s = strings.ReplaceAll(s, "\x00", "")
	s = strings.NewReplacer("\r", " ", "\n", " ").Replace(s)
	return layTrim(s)
}

func layParseNumber(text string) (float64, bool) {
	s := layTrim(text)
	if s == "" {
		return 0, false
	}
	v, err := strconv.ParseFloat(s, 64)
	if err != nil || math.IsNaN(v) || math.IsInf(v, 0) {
		return 0, false
	}
	return v, true
}

func layParseInt(text string) (int, bool) {
	s := layTrim(text)
	if s == "" {
		return 0, false
	}
	v, err := strconv.ParseInt(s, 10, 64)
	if err != nil || v < math.MinInt32 || v > math.MaxInt32 {
		return 0, false
	}
	return int(v), true
}

func layCommaFields(text string) []string {
	var parts []string
	for start := 0; start <= len(text); {
		comma := strings.IndexByte(text[start:], ',')
		if comma < 0 {
			comma = len(text)
		} else {
			comma += start
		}
		parts = append(parts, layTrim(text[start:comma]))
		if comma == len(text) {
			break
		}
		start = comma + 1
	}
	return parts
}

func layParseRect(text string) (x0, y0, x1, y1 float64, ok bool) {
	parts := layCommaFields(text)
	if len(parts) != 4 {
		return 0, 0, 0, 0, false
	}
	var v [4]float64
	for i := 0; i < 4; i++ {
		var good bool
		v[i], good = layParseNumber(parts[i])
		if !good {
			return 0, 0, 0, 0, false
		}
	}
	return v[0], v[1], v[2], v[3], true
}

func layParseWork(text string) (wlRect, bool) {
	parts := layCommaFields(text)
	if len(parts) != 4 {
		return wlRect{}, false
	}
	var v [4]int
	for i := 0; i < 4; i++ {
		var ok bool
		v[i], ok = layParseInt(parts[i])
		if !ok {
			return wlRect{}, false
		}
	}
	work := wlRect{v[0], v[1], v[2], v[3]}
	if wlWidth(work) <= 0 || wlHeight(work) <= 0 {
		return wlRect{}, false
	}
	return work, true
}

func layFormatFraction(v float64) string {
	if math.IsNaN(v) || math.IsInf(v, 0) {
		return "0"
	}
	if v == 0 {
		v = 0
	}
	s := strconv.FormatFloat(v, 'f', 6, 64)
	for len(s) > 1 && s[len(s)-1] == '0' && s[len(s)-2] != '.' {
		s = s[:len(s)-1]
	}
	if len(s) > 0 && s[len(s)-1] == '.' {
		s = s[:len(s)-1]
	}
	return s
}

func layWrite(all []layLayout) string {
	var out strings.Builder
	out.WriteString("; NanoCast window layouts. One layout per [Name] section.\n" +
		"; Each window has app (exe path) and/or appId, optional title, display,\n" +
		"; work=left,top,right,bottom, rect=x0,y0,x1,y1 (fractions of the work area)\n" +
		"; and state=normal|maximized|minimized.\n")
	for _, layout := range all {
		out.WriteString("\n[" + layOneLine(layout.Name) + "]\n")
		for i, e := range layout.Entries {
			r := laySanitize(e.rect())
			p := strconv.Itoa(i+1) + "."
			if e.App != "" {
				out.WriteString(p + "app=" + layOneLine(e.App) + "\n")
			}
			if e.AppID != "" {
				out.WriteString(p + "appId=" + layOneLine(e.AppID) + "\n")
			}
			if e.Title != "" {
				out.WriteString(p + "title=" + layOneLine(e.Title) + "\n")
			}
			if e.Display != "" {
				out.WriteString(p + "display=" + layOneLine(e.Display) + "\n")
			}
			out.WriteString(p + "work=" + strconv.Itoa(e.Work.Left) + "," + strconv.Itoa(e.Work.Top) + "," +
				strconv.Itoa(e.Work.Right) + "," + strconv.Itoa(e.Work.Bottom) + "\n")
			out.WriteString(p + "rect=" + layFormatFraction(r.X0) + "," + layFormatFraction(r.Y0) + "," +
				layFormatFraction(r.X1) + "," + layFormatFraction(r.Y1) + "\n")
			out.WriteString(p + "state=" + layStateName(e.State) + "\n")
		}
	}
	return out.String()
}

func layParse(input string) []layLayout {
	type builder struct {
		name    string
		entries map[int]*layEntry
	}
	var raw []builder
	current := -1
	pos := 0
	if strings.HasPrefix(input, "\uFEFF") {
		pos = len("\uFEFF")
	}
	for pos < len(input) {
		end := pos
		for end < len(input) && input[end] != '\n' && input[end] != '\r' {
			end++
		}
		line := layTrim(input[pos:end])
		last := end >= len(input)
		pos = end
		if !last {
			pos = end + 1
			if input[end] == '\r' && pos < len(input) && input[pos] == '\n' {
				pos++
			}
		}
		if line == "" || line[0] == ';' || line[0] == '#' {
			if last {
				break
			}
			continue
		}
		if len(line) >= 2 && line[0] == '[' && line[len(line)-1] == ']' {
			name := layTrim(line[1 : len(line)-1])
			if name != "" && !strings.ContainsRune(name, 0) {
				raw = append(raw, builder{name: name, entries: map[int]*layEntry{}})
				current = len(raw) - 1
			} else {
				current = -1
			}
			continue
		}
		if current < 0 {
			continue
		}
		eq := strings.IndexByte(line, '=')
		if eq < 0 {
			continue
		}
		key := layTrim(line[:eq])
		value := layTrim(line[eq+1:])
		if strings.ContainsRune(value, 0) {
			continue
		}
		dot := strings.IndexByte(key, '.')
		if dot < 0 {
			continue
		}
		numberText := key[:dot]
		field := key[dot+1:]
		number, ok := layParseInt(numberText)
		if !ok || number < 1 || number > layMaxEntries {
			continue
		}
		entries := raw[current].entries
		entry := entries[number]
		if entry == nil {
			entry = &layEntry{X1: 1, Y1: 1}
			entries[number] = entry
		}
		switch {
		case strings.EqualFold(field, "app"):
			entry.App = value
		case strings.EqualFold(field, "appId") || strings.EqualFold(field, "aumid"):
			entry.AppID = value
		case strings.EqualFold(field, "title"):
			entry.Title = value
		case strings.EqualFold(field, "display"):
			entry.Display = value
		case strings.EqualFold(field, "work"):
			if work, ok := layParseWork(value); ok {
				entry.Work = work
			}
		case strings.EqualFold(field, "rect"):
			if x0, y0, x1, y1, ok := layParseRect(value); ok {
				entry.setRect(layNormRect{x0, y0, x1, y1})
			}
		case strings.EqualFold(field, "state"):
			entry.State = layParseState(value)
		}
	}

	cleaned := make([]layLayout, 0, len(raw))
	names := map[string]bool{}
	for _, b := range raw {
		layout := layLayout{Name: layTrim(b.name)}
		numbers := make([]int, 0, len(b.entries))
		for number := range b.entries {
			numbers = append(numbers, number)
		}
		sort.Ints(numbers)
		for _, number := range numbers {
			entry := *b.entries[number]
			entry.App = layOneLine(entry.App)
			entry.AppID = layOneLine(entry.AppID)
			entry.Title = layOneLine(entry.Title)
			entry.Display = layOneLine(entry.Display)
			if entry.App == "" && entry.AppID == "" {
				continue
			}
			if wlWidth(entry.Work) <= 0 || wlHeight(entry.Work) <= 0 {
				continue
			}
			entry.setRect(entry.rect())
			layout.Entries = append(layout.Entries, entry)
		}
		if layout.Name == "" || strings.ContainsRune(layout.Name, 0) || len(layout.Entries) == 0 {
			continue
		}
		key := layFolded(layout.Name)
		if names[key] {
			continue
		}
		names[key] = true
		cleaned = append(cleaned, layout)
	}
	slices.SortStableFunc(cleaned, func(a, b layLayout) int {
		return strings.Compare(layFolded(a.Name), layFolded(b.Name))
	})
	if len(cleaned) > layMaxLayouts {
		cleaned = cleaned[:layMaxLayouts]
	}
	return cleaned
}

func laySummary(layout layLayout) string {
	displays := map[string]bool{}
	for _, entry := range layout.Entries {
		displays[layFolded(entry.Display)] = true
	}
	text := strconv.Itoa(len(layout.Entries)) + " windows"
	if len(displays) > 1 {
		text += " \u00B7 " + strconv.Itoa(len(displays)) + " displays"
	}
	return text
}

func layID(name string) string { return "layout:" + name }

func layFindByName(all []layLayout, name string) int {
	for i := range all {
		if strings.EqualFold(all[i].Name, name) {
			return i
		}
	}
	return -1
}

func layFindByID(all []layLayout, commandID string) int {
	for i := range all {
		if strings.EqualFold(layID(all[i].Name), commandID) {
			return i
		}
	}
	return -1
}

func laySearch(all []layLayout, query string) []int {
	if layTrim(query) == "" {
		out := make([]int, len(all))
		for i := range all {
			out[i] = i
		}
		return out
	}
	q := Text(query)
	type hit struct {
		score int64
		index int
	}
	var hits []hit
	for i := range all {
		if o, ok := Match(q, Text(all[i].Name)); ok && Accepts(o, q.Len()) {
			hits = append(hits, hit{o.Value(), i})
		}
	}
	slices.SortStableFunc(hits, func(a, b hit) int {
		if a.score > b.score {
			return -1
		}
		if a.score < b.score {
			return 1
		}
		return 0
	})
	out := make([]int, len(hits))
	for i, hit := range hits {
		out[i] = hit.index
	}
	return out
}

// ---- Text files --------------------------------------------------------------

// layReadTextFile reads UTF-8 text with an optional BOM, capped so a stray huge
// file cannot cost memory.
func layReadTextFile(path string) string {
	const maxBytes = 1 << 20
	if path == "" {
		return ""
	}
	data, err := os.ReadFile(path)
	if err != nil || len(data) == 0 || len(data) > maxBytes {
		return ""
	}
	text := string(data)
	if !utf8.ValidString(text) {
		text = strings.ToValidUTF8(text, "\uFFFD")
	}
	return strings.TrimPrefix(text, "\uFEFF")
}

func layWriteTextFile(path, text string) bool {
	if path == "" {
		return false
	}
	data := make([]byte, 0, 3+len(text))
	data = append(data, 0xEF, 0xBB, 0xBF)
	data = append(data, text...)
	tmp := path + ".tmp"
	if err := os.WriteFile(tmp, data, 0o644); err != nil {
		return false
	}
	if err := os.Rename(tmp, path); err != nil {
		_ = os.Remove(tmp)
		return false
	}
	return true
}

// shortcut: layouts.ini is capped at 1 MB; move to a streaming format if
// layouts ever get huge.
func layLoad(path string) []layLayout {
	return layParse(layReadTextFile(path))
}

func laySave(all []layLayout, path string) bool {
	return layWriteTextFile(path, layWrite(all))
}

func laySortLayouts(all []layLayout) {
	slices.SortStableFunc(all, func(a, b layLayout) int {
		return strings.Compare(layFolded(a.Name), layFolded(b.Name))
	})
}
