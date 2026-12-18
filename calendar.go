package main

// Calendar events and meeting links, ported from src/calendar.h and the
// My Schedule / Join Next Meeting screens in src/main.cpp. The pure model is
// injected with clocks and locale context so tests need no real calendar.

import (
	"math"
	"slices"
	"strconv"
	"strings"
	"time"
	"unicode"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

const (
	calendarSpanDays   = 7
	calendarJoinLead   = 15
	calendarScheduleID = "nanocast:calendar"
	calendarJoinID     = "nanocast:join-next-meeting"
)

type calendarProvider int

const (
	calendarProviderZoom calendarProvider = iota
	calendarProviderGoogleMeet
	calendarProviderTeams
	calendarProviderWebex
	calendarProviderJitsi
	calendarProviderWhereby
	calendarProviderChime
	calendarProviderGoToMeeting
	calendarProviderBlueJeans
	calendarProviderSkype
	calendarProviderTelemost
	calendarProviderGeneric
)

func calendarProviderTitle(provider calendarProvider) string {
	switch provider {
	case calendarProviderZoom:
		return "Zoom"
	case calendarProviderGoogleMeet:
		return "Google Meet"
	case calendarProviderTeams:
		return "Microsoft Teams"
	case calendarProviderWebex:
		return "Webex"
	case calendarProviderJitsi:
		return "Jitsi"
	case calendarProviderWhereby:
		return "Whereby"
	case calendarProviderChime:
		return "Amazon Chime"
	case calendarProviderGoToMeeting:
		return "GoTo Meeting"
	case calendarProviderBlueJeans:
		return "BlueJeans"
	case calendarProviderSkype:
		return "Skype"
	case calendarProviderTelemost:
		return "Yandex Telemost"
	default:
		return "Meeting Link"
	}
}

type calendarLink struct {
	Provider calendarProvider
	URL      string
}

type calendarCivil struct {
	Year, Month, Day, Hour, Minute, Second int
}

type calendarEvent struct {
	ID           string
	Title        string
	Location     string
	CalendarName string
	Start        float64 // Unix UTC seconds
	End          float64
	LocalStart   calendarCivil
	LocalEnd     calendarCivil
	AllDay       bool
	Declined     bool
	Link         *calendarLink
}

type calendarContext struct {
	Now    float64
	Locale string // empty means the user's locale
}

type calendarURLParts struct {
	Scheme string
	Host   string
	Path   string
}

func calendarASCIILower(text string) string {
	var b strings.Builder
	b.Grow(len(text))
	for _, c := range text {
		if c >= 'A' && c <= 'Z' {
			c += 'a' - 'A'
		} else if c > 0x7f {
			c = unicode.ToLower(c)
		}
		b.WriteRune(c)
	}
	return b.String()
}

func calendarIsURLTerminator(c rune) bool {
	switch c {
	case ' ', '\t', '\n', '\r', '"', '\'', '<', '>', 0x00A0, 0x2018, 0x2019, 0x201C, 0x201D:
		return true
	}
	return false
}

func calendarIsTrailingNoise(c rune) bool {
	switch c {
	case '.', ',', ';', ':', ')', ']', '}', '!', '?':
		return true
	}
	return false
}

func calendarParseHTTPURL(url string) (calendarURLParts, bool) {
	schemeEnd := strings.Index(url, "://")
	if schemeEnd < 0 {
		return calendarURLParts{}, false
	}
	parts := calendarURLParts{Scheme: calendarASCIILower(url[:schemeEnd])}
	if parts.Scheme != "http" && parts.Scheme != "https" {
		return calendarURLParts{}, false
	}
	hostStart := schemeEnd + 3
	hostEnd := len(url)
	if rel := strings.IndexAny(url[hostStart:], "/?#"); rel >= 0 {
		hostEnd = hostStart + rel
	}
	authority := url[hostStart:hostEnd]
	if at := strings.LastIndexByte(authority, '@'); at >= 0 {
		authority = authority[at+1:]
	}
	if colon := strings.IndexByte(authority, ':'); colon >= 0 {
		authority = authority[:colon]
	}
	if authority == "" {
		return calendarURLParts{}, false
	}
	parts.Host = calendarASCIILower(authority)
	if hostEnd < len(url) && url[hostEnd] == '/' {
		pathEnd := len(url)
		if rel := strings.IndexAny(url[hostEnd:], "?#"); rel >= 0 {
			pathEnd = hostEnd + rel
		}
		parts.Path = url[hostEnd:pathEnd]
	}
	return parts, true
}

// calendarWebURLs is the upstream hand-rolled scan for http(s) URLs in text.
func calendarWebURLs(text string) []string {
	runes := []rune(text)
	var found []string
	cursor := 0
	for cursor < len(runes) {
		start := -1
		for i := cursor; i+4 <= len(runes); i++ {
			if calendarASCIILower(string(runes[i:i+4])) == "http" {
				start = i
				break
			}
		}
		if start < 0 {
			break
		}
		end := start
		for end < len(runes) && !calendarIsURLTerminator(runes[end]) {
			end++
		}
		trimmed := end
		for trimmed > start && calendarIsTrailingNoise(runes[trimmed-1]) {
			trimmed--
		}
		candidate := string(runes[start:trimmed])
		lowered := calendarASCIILower(candidate)
		if (strings.HasPrefix(lowered, "http://") || strings.HasPrefix(lowered, "https://")) && func() bool {
			_, ok := calendarParseHTTPURL(candidate)
			return ok
		}() {
			found = append(found, candidate)
		}
		if end > start {
			cursor = end
		} else {
			cursor = start + 1
		}
	}
	return found
}

func calendarPathSegments(path string) []string {
	var segments []string
	i := 0
	for i < len(path) {
		for i < len(path) && path[i] == '/' {
			i++
		}
		start := i
		for i < len(path) && path[i] != '/' {
			i++
		}
		if i > start {
			segments = append(segments, calendarASCIILower(path[start:i]))
		}
	}
	return segments
}

type calendarHostGroup struct {
	Provider calendarProvider
	Suffixes []string
}

var calendarHostGroups = []calendarHostGroup{
	{calendarProviderZoom, []string{"zoom.us", "zoom.com", "zoomgov.com"}},
	{calendarProviderGoogleMeet, []string{"meet.google.com"}},
	{calendarProviderTeams, []string{"teams.microsoft.com", "teams.microsoft.us", "teams.live.com"}},
	{calendarProviderWebex, []string{"webex.com", "webex.com.cn"}},
	{calendarProviderJitsi, []string{"meet.jit.si", "8x8.vc"}},
	{calendarProviderWhereby, []string{"whereby.com"}},
	{calendarProviderChime, []string{"chime.aws"}},
	{calendarProviderGoToMeeting, []string{"gotomeeting.com", "gotomeet.me", "app.goto.com"}},
	{calendarProviderBlueJeans, []string{"bluejeans.com"}},
	{calendarProviderSkype, []string{"join.skype.com"}},
	{calendarProviderTelemost, []string{"telemost.yandex.ru", "telemost.yandex.com", "telemost.360.yandex.ru"}},
}

func calendarHostMatches(host, suffix string) bool {
	if host == suffix {
		return true
	}
	return len(host) > len(suffix) && host[len(host)-len(suffix)-1] == '.' && strings.HasSuffix(host, suffix)
}

func calendarAdmitsPath(provider calendarProvider, segments []string) bool {
	contains := func(value string) bool {
		return slices.Contains(segments, value)
	}
	switch provider {
	case calendarProviderZoom:
		return contains("j") || contains("w") || contains("s") || contains("my")
	case calendarProviderGoogleMeet:
		return len(segments) == 1 && segments[0] != "tel"
	case calendarProviderTeams:
		return contains("meetup-join") || contains("meet")
	case calendarProviderTelemost:
		return len(segments) > 1 && segments[0] == "j"
	default:
		return len(segments) > 0
	}
}

// calendarClassifyLink rejects a known host that fails its path rule instead of
// demoting it to a generic link.
func calendarClassifyLink(url string) (calendarLink, bool) {
	parts, ok := calendarParseHTTPURL(url)
	if !ok {
		return calendarLink{}, false
	}
	known := false
	var provider calendarProvider
	for _, group := range calendarHostGroups {
		for _, suffix := range group.Suffixes {
			if calendarHostMatches(parts.Host, suffix) {
				provider = group.Provider
				known = true
				break
			}
		}
		if known {
			break
		}
	}
	if !known {
		return calendarLink{Provider: calendarProviderGeneric, URL: url}, true
	}
	if !calendarAdmitsPath(provider, calendarPathSegments(parts.Path)) {
		return calendarLink{}, false
	}
	return calendarLink{Provider: provider, URL: url}, true
}

// calendarDetectLink picks the first named provider, else the first generic link.
func calendarDetectLink(fields []string) (calendarLink, bool) {
	var fallback calendarLink
	hasFallback := false
	for _, field := range fields {
		if field == "" {
			continue
		}
		for _, url := range calendarWebURLs(field) {
			link, ok := calendarClassifyLink(url)
			if !ok {
				continue
			}
			if link.Provider != calendarProviderGeneric {
				return link, true
			}
			if !hasFallback {
				fallback = link
				hasFallback = true
			}
		}
	}
	return fallback, hasFallback
}

func calendarIsInProgress(event calendarEvent, now float64) bool {
	return event.Start <= now && now < event.End
}

func calendarDaysFromCivil(y, m, d int) int64 {
	y -= boolToInt(m <= 2)
	era := y / 400
	if y < 0 {
		era = (y - 399) / 400
	}
	yoe := y - era*400
	mp := m - 3
	if m <= 2 {
		mp = m + 9
	}
	doy := (153*mp+2)/5 + d - 1
	doe := yoe*365 + yoe/4 - yoe/100 + doy
	return int64(era)*146097 + int64(doe) - 719468
}

func boolToInt(v bool) int {
	if v {
		return 1
	}
	return 0
}

func calendarCivilFromDays(z int64) (int, int, int) {
	z += 719468
	var era int64
	if z >= 0 {
		era = z / 146097
	} else {
		era = (z - 146096) / 146097
	}
	doe := int(z - era*146097)
	yoe := (doe - doe/1460 + doe/36524 - doe/146096) / 365
	y := yoe + int(era)*400
	doy := doe - (365*yoe + yoe/4 - yoe/100)
	mp := (5*doy + 2) / 153
	d := doy - (153*mp+2)/5 + 1
	m := mp + 3
	if mp >= 10 {
		m = mp - 9
	}
	if m <= 2 {
		y++
	}
	return y, m, d
}

func calendarEpochFromCivil(c calendarCivil) float64 {
	return float64(calendarDaysFromCivil(c.Year, c.Month, c.Day))*86400 +
		float64(c.Hour*3600+c.Minute*60+c.Second)
}

func calendarUnixToLocalCivil(utc float64) calendarCivil {
	t := time.Unix(int64(math.Floor(utc)), 0).Local()
	return calendarCivil{t.Year(), int(t.Month()), t.Day(), t.Hour(), t.Minute(), t.Second()}
}

func calendarUnixFromLocalCivil(c calendarCivil) float64 {
	t := time.Date(c.Year, time.Month(c.Month), c.Day, c.Hour, c.Minute, c.Second, 0, time.Local)
	return float64(t.Unix())
}

func calendarLocalDay(c calendarCivil) int64 {
	return calendarDaysFromCivil(c.Year, c.Month, c.Day)
}

func calendarTodayIndexAt(nowUTC float64) int64 {
	return calendarLocalDay(calendarUnixToLocalCivil(nowUTC))
}

type calendarDay struct {
	DayIndex int64
	Offset   int
}

type calendarDayGroup struct {
	Day      calendarDay
	Meetings []calendarEvent
}

type calendarIndexDayGroup struct {
	Day      calendarDay
	Meetings []int
}

func calendarAgendaIndices(events []calendarEvent, now float64) []int {
	var order []int
	for i := range events {
		e := &events[i]
		if e.AllDay || e.Declined || e.End <= now {
			continue
		}
		order = append(order, i)
	}
	slices.SortStableFunc(order, func(a, b int) int {
		if events[a].Start < events[b].Start {
			return -1
		}
		if events[a].Start > events[b].Start {
			return 1
		}
		return 0
	})
	return order
}

func calendarAgenda(events []calendarEvent, now float64) []calendarEvent {
	var out []calendarEvent
	for _, i := range calendarAgendaIndices(events, now) {
		out = append(out, events[i])
	}
	return out
}

func calendarContainsFolded(text, foldedNeedle string) bool {
	return strings.Contains(Normalized(text), foldedNeedle)
}

// calendarRowIndicesFor narrows the agenda to title or calendar name when a
// query is typed.
func calendarRowIndicesFor(events []calendarEvent, now float64, query string) []int {
	needle := Normalized(strings.TrimSpace(query))
	var out []int
	for _, i := range calendarAgendaIndices(events, now) {
		event := &events[i]
		if needle != "" && !calendarContainsFolded(event.Title, needle) &&
			!calendarContainsFolded(event.CalendarName, needle) {
			continue
		}
		out = append(out, i)
	}
	return out
}

func calendarRowsFor(events []calendarEvent, now float64, query string) []calendarEvent {
	var out []calendarEvent
	for _, i := range calendarRowIndicesFor(events, now, query) {
		out = append(out, events[i])
	}
	return out
}

func calendarMeetingDay(event calendarEvent, todayIndex int64) calendarDay {
	day := calendarLocalDay(event.LocalStart)
	if day <= todayIndex {
		return calendarDay{todayIndex, 0}
	}
	return calendarDay{day, int(day - todayIndex)}
}

func calendarGroupByDay(ordered []calendarEvent, todayIndex int64) []calendarDayGroup {
	var groups []calendarDayGroup
	for _, event := range ordered {
		day := calendarMeetingDay(event, todayIndex)
		if len(groups) > 0 && groups[len(groups)-1].Day == day {
			groups[len(groups)-1].Meetings = append(groups[len(groups)-1].Meetings, event)
		} else {
			groups = append(groups, calendarDayGroup{Day: day, Meetings: []calendarEvent{event}})
		}
	}
	return groups
}

func calendarGroupIndicesByDay(events []calendarEvent, ordered []int, todayIndex int64) []calendarIndexDayGroup {
	var groups []calendarIndexDayGroup
	for _, index := range ordered {
		day := calendarMeetingDay(events[index], todayIndex)
		if len(groups) > 0 && groups[len(groups)-1].Day == day {
			groups[len(groups)-1].Meetings = append(groups[len(groups)-1].Meetings, index)
		} else {
			groups = append(groups, calendarIndexDayGroup{Day: day, Meetings: []int{index}})
		}
	}
	return groups
}

func calendarDayTitle(day calendarDay, ctx calendarContext) string {
	y, m, d := calendarCivilFromDays(day.DayIndex)
	civil := calendarCivil{Year: y, Month: m, Day: d}
	if day.Offset == 0 {
		return "Today, " + calendarLocaleDateFormat(civil, 0, "MMM d", ctx)
	}
	if day.Offset == 1 {
		return "Tomorrow, " + calendarLocaleDateFormat(civil, 0, "MMM d", ctx)
	}
	return calendarWeekdayName(civil, ctx)
}

func calendarWeekdayName(c calendarCivil, ctx calendarContext) string {
	return calendarLocaleDateFormat(c, 0, "dddd", ctx)
}

func calendarClockLocale(c calendarCivil, withSeconds bool, ctx calendarContext) string {
	var flags uint32
	if !withSeconds {
		flags = 2 // TIME_NOSECONDS
	}
	return calendarLocaleTimeFormat(c, flags, "", ctx)
}

// calendarTimeRange is two clocks rather than an interval, in the user's locale.
func calendarTimeRange(event calendarEvent, ctx calendarContext) string {
	return calendarClockLocale(event.LocalStart, false, ctx) + " \u2013 " +
		calendarClockLocale(event.LocalEnd, false, ctx)
}

func calendarCardedIndex(events []calendarEvent, now float64, leadMinutes int) (int, bool) {
	lead := float64(leadMinutes) * 60.0
	for _, i := range calendarAgendaIndices(events, now) {
		event := &events[i]
		if event.Link == nil {
			continue
		}
		if now >= event.Start-lead && now < math.Min(event.Start+lead, event.End) {
			return i, true
		}
	}
	return 0, false
}

// calendarJoinableIndex: carded pick first, then in-progress meeting, then next future one.
func calendarJoinableIndex(events []calendarEvent, now float64, leadMinutes int) (int, bool) {
	if i, ok := calendarCardedIndex(events, now, leadMinutes); ok {
		return i, true
	}
	order := calendarAgendaIndices(events, now)
	for _, i := range order {
		if events[i].Link != nil && calendarIsInProgress(events[i], now) {
			return i, true
		}
	}
	for _, i := range order {
		if events[i].Link != nil && events[i].Start > now {
			return i, true
		}
	}
	return 0, false
}

// calendarNextMeetingIndex: only a meeting starting inside the lead window (or
// just under way) qualifies.
func calendarNextMeetingIndex(events []calendarEvent, now float64, leadMinutes int) (int, bool) {
	return calendarCardedIndex(events, now, leadMinutes)
}

// --- locale formatting fallbacks (used by platform files and non-Windows) ---

func calendarGoDateFormat(c calendarCivil, flags uint32, format string) string {
	t := time.Date(c.Year, time.Month(c.Month), c.Day, 0, 0, 0, 0, time.UTC)
	switch format {
	case "MMM d":
		return t.Format("Jan 2")
	case "dddd":
		return t.Format("Monday")
	}
	if flags&2 != 0 { // DATE_LONGDATE
		return t.Format("Monday, January 2, 2006")
	}
	return t.Format("1/2/2006")
}

func calendarGoTimeFormat(c calendarCivil, flags uint32, format string) string {
	t := time.Date(c.Year, time.Month(c.Month), c.Day, c.Hour, c.Minute, c.Second, 0, time.UTC)
	if flags&2 != 0 { // TIME_NOSECONDS
		return t.Format("3:04 PM")
	}
	return t.Format("3:04:05 PM")
}

// --- feature registration and screens ---

var (
	calendarLoadSource = loadCalendarPlatform
	calendarOpenURL    = mygo.Shell.OpenExternal
	calendarNotify     = func(message string) {
		_, _ = mygo.Dialog.Message(mygo.MessageOptions{
			Type: mygo.MessageInfo, Title: "NanoCast", Message: message,
		})
	}

	calendarCmdIcon     = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect width="18" height="18" x="3" y="4" rx="2"/><path d="M8 2v4"/><path d="M16 2v4"/><path d="M3 10h18"/></svg>`))
	calendarJoinIcon    = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="m22 8-6 4 6 4V8Z"/><rect width="14" height="12" x="2" y="6" rx="2"/></svg>`))
	calendarRowLinkIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M10 13a5 5 0 0 0 7.54.54l3-3a5 5 0 0 0-7.07-7.07l-1.72 1.71"/><path d="M14 11a5 5 0 0 0-7.54-.54l-3 3a5 5 0 0 0 7.07 7.07l1.71-1.71"/></svg>`))
)

func init() {
	registerFeature(feature{
		name: "calendar",
		commands: func(l *launcher) []command {
			return []command{
				{
					id:       calendarScheduleID,
					title:    "My Schedule",
					keywords: "calendar schedule meetings events agenda",
					icon:     calendarCmdIcon,
					keepOpen: true,
					run: func() error {
						l.showSchedule()
						return nil
					},
				},
				{
					id:       calendarJoinID,
					title:    "Join Next Meeting",
					keywords: "meeting join call zoom teams calendar",
					icon:     calendarJoinIcon,
					run: func() error {
						l.joinNextMeeting()
						return nil
					},
				},
			}
		},
	})
}

type calendarScheduleState struct {
	l         *launcher
	tick      *ui.Signal[int]
	events    []calendarEvent
	notice    string
	available bool
	loading   bool
	loaded    bool
	gen       uint64
	closed    bool
}

func (l *launcher) showSchedule() {
	st := &calendarScheduleState{l: l, tick: ui.NewSignal(0)}
	sc := &screen{
		title:       "My Schedule",
		placeholder: "Search calendar\u2026",
		tick:        st.tick,
		items:       st.items,
		keys: func(mods ui.Modifiers, key ui.Key) bool {
			if mods == ui.Ctrl && key == ui.KeyEnter {
				return st.copySelectedLink(l)
			}
			return false
		},
		onClose: st.close,
	}
	l.push(sc)
}

func (st *calendarScheduleState) close() {
	st.closed = true
	st.gen++
	st.events = nil
	st.loading = false
	st.loaded = false
}

func (st *calendarScheduleState) startLoad() {
	st.loading = true
	st.gen++
	gen := st.gen
	now := st.l.now()
	if st.l.panel == nil {
		// Headless/test path: load synchronously.
		st.apply(calendarLoadSource(now, calendarSpanDays), gen)
		return
	}
	go func() {
		result := calendarLoadSource(now, calendarSpanDays)
		st.l.panel.Update(func() {
			st.apply(result, gen)
		})
	}()
}

func (st *calendarScheduleState) apply(result calendarResult, gen uint64) {
	if st.closed || gen != st.gen {
		return
	}
	st.loading = false
	st.loaded = true
	st.available = result.HasCalendar
	st.events = result.Events
	st.notice = result.Notice
	if st.tick != nil {
		st.tick.Update(func(v int) int { return v + 1 })
	}
}

func calendarInfoRow(key, title string) result {
	return result{key: key, kind: kindItem, title: title, keepOpen: true}
}

func (st *calendarScheduleState) copySelectedLink(l *launcher) bool {
	if l.results == nil {
		return false
	}
	res, _ := l.selected()
	idxText, ok := strings.CutPrefix(res.key, "calendar:event:")
	if !ok {
		return false
	}
	idx, err := strconv.Atoi(idxText)
	if err != nil || idx < 0 || idx >= len(st.events) {
		return false
	}
	link := st.events[idx].Link
	if link == nil {
		return false
	}
	if l.copyText != nil {
		l.copyText(link.URL)
	}
	if l.hide != nil {
		l.hide()
	}
	return true
}

func (st *calendarScheduleState) items(q string) []result {
	if st.closed {
		return nil
	}
	if !st.loaded && !st.loading {
		st.startLoad()
	}
	if !st.loaded {
		return []result{calendarInfoRow("calendar:loading", "Loading calendar\u2026")}
	}
	now := st.l.now()
	trimmed := strings.TrimSpace(q)
	indices := calendarRowIndicesFor(st.events, now, trimmed)
	if len(indices) == 0 {
		message := ""
		if !st.available {
			message = st.notice
		} else if trimmed != "" {
			message = "No matching meetings"
		} else if st.notice != "" {
			message = st.notice
		} else {
			message = "Nothing scheduled in the next 7 days"
		}
		return []result{calendarInfoRow("calendar:empty", message)}
	}
	groups := calendarGroupIndicesByDay(st.events, indices, calendarTodayIndexAt(now))
	ctx := calendarContext{Now: now}
	var out []result
	for _, group := range groups {
		out = append(out, calendarInfoRow(
			"calendar:day:"+strconv.FormatInt(group.Day.DayIndex, 10),
			calendarDayTitle(group.Day, ctx),
		))
		for _, index := range group.Meetings {
			event := st.events[index]
			right := event.Location
			if event.Link != nil {
				right = calendarProviderTitle(event.Link.Provider)
			}
			row := result{
				key:    "calendar:event:" + strconv.Itoa(index),
				kind:   kindItem,
				title:  calendarTimeRange(event, ctx) + "  " + event.Title,
				right:  right,
				action: "Open",
			}
			if event.Link != nil {
				row.icon = calendarRowLinkIcon
				linkURL := event.Link.URL
				row.run = func() error { return calendarOpenURL(linkURL) }
				row.actions = []action{
					{id: "join-meeting", label: "Join meeting", icon: actionOpenIcon, keys: "↵", group: 0, run: func() error {
						st.l.hide()
						return calendarOpenURL(linkURL)
					}},
					{id: "copy-meeting-link", label: "Copy meeting link", icon: actionCopyIcon, keys: "Ctrl ↵", group: 1, run: func() error {
						st.l.hide()
						if st.l.copyText != nil {
							st.l.copyText(linkURL)
						}
						return nil
					}},
				}
			} else {
				row.keepOpen = true // nothing to open; Enter must not dismiss the screen
			}
			out = append(out, row)
		}
	}
	return out
}

func (l *launcher) joinNextMeeting() {
	go func() {
		now := l.now()
		result := calendarLoadSource(now, calendarSpanDays)
		pick, ok := calendarNextMeetingIndex(result.Events, l.now(), calendarJoinLead)
		if !ok {
			calendarNotify("Nothing to join right now.")
			return
		}
		if link := result.Events[pick].Link; link != nil {
			_ = calendarOpenURL(link.URL)
		}
	}()
}
