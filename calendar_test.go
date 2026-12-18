package main

import (
	"strings"
	"testing"

	"github.com/egoist/mygo/ui"
	"time"
)

func calTestUTC(y, mo, d, h, mi, s int) float64 {
	return calendarEpochFromCivil(calendarCivil{Year: y, Month: mo, Day: d, Hour: h, Minute: mi, Second: s})
}

func calTestCivil(y, mo, d, h, mi int) calendarCivil {
	return calendarCivil{Year: y, Month: mo, Day: d, Hour: h, Minute: mi}
}

func calTestEvent(title string, day, startHour, startMinute, endHour, endMinute int, linked bool, calendarName string) calendarEvent {
	e := calendarEvent{
		ID:           title,
		Title:        title,
		CalendarName: calendarName,
		LocalStart:   calTestCivil(2026, 12, day, startHour, startMinute),
		LocalEnd:     calTestCivil(2026, 12, day, endHour, endMinute),
		Start:        calTestUTC(2026, 12, day, startHour, startMinute, 0),
		End:          calTestUTC(2026, 12, day, endHour, endMinute, 0),
	}
	if linked {
		e.Link = &calendarLink{Provider: calendarProviderZoom, URL: "https://zoom.us/j/123"}
	}
	return e
}

func TestCalendarLinks(t *testing.T) {
	zoom, ok := calendarDetectLink([]string{"Join https://us02web.zoom.us/j/123456789?pwd=abc."})
	if !ok || zoom.Provider != calendarProviderZoom || zoom.URL != "https://us02web.zoom.us/j/123456789?pwd=abc" {
		t.Fatalf("zoom = %+v ok=%v", zoom, ok)
	}
	if _, ok := calendarDetectLink([]string{"https://zoom.us/download"}); ok {
		t.Error("zoom download should be rejected")
	}
	if l, ok := calendarDetectLink([]string{"https://zoom.us/my/room"}); !ok || l.Provider != calendarProviderZoom {
		t.Errorf("zoom my = %+v %v", l, ok)
	}
	for _, u := range []string{"https://zoom.com/w/123", "https://zoomgov.com/j/1"} {
		if l, ok := calendarDetectLink([]string{u}); !ok || l.Provider != calendarProviderZoom {
			t.Errorf("%s = %+v %v", u, l, ok)
		}
	}
	if l, ok := calendarDetectLink([]string{"https://meet.google.com/abc-defg-hij"}); !ok || l.Provider != calendarProviderGoogleMeet {
		t.Errorf("meet = %+v %v", l, ok)
	}
	for _, u := range []string{"https://meet.google.com/tel", "https://meet.google.com/"} {
		if _, ok := calendarDetectLink([]string{u}); ok {
			t.Errorf("%s should be rejected", u)
		}
	}
	for _, c := range []struct {
		url      string
		provider calendarProvider
	}{
		{"https://teams.microsoft.com/l/meetup-join/19%3ameeting", calendarProviderTeams},
		{"https://teams.live.com/meet/123", calendarProviderTeams},
		{"https://company.webex.com/meet/jdoe", calendarProviderWebex},
		{"https://webex.com.cn/meet/x", calendarProviderWebex},
		{"https://meet.jit.si/Room123", calendarProviderJitsi},
		{"https://whereby.com/room", calendarProviderWhereby},
		{"https://chime.aws/123", calendarProviderChime},
		{"https://app.goto.com/meeting/123", calendarProviderGoToMeeting},
		{"https://bluejeans.com/123", calendarProviderBlueJeans},
		{"https://join.skype.com/abc", calendarProviderSkype},
		{"https://telemost.yandex.ru/j/123", calendarProviderTelemost},
	} {
		l, ok := calendarDetectLink([]string{c.url})
		if !ok || l.Provider != c.provider {
			t.Errorf("%s = %+v %v, want %v", c.url, l, ok, c.provider)
		}
	}
	if _, ok := calendarDetectLink([]string{"https://teams.microsoft.com/downloads"}); ok {
		t.Error("teams downloads should be rejected")
	}
	if l, ok := calendarDetectLink([]string{"https://meet.goto.com/123"}); !ok || l.Provider != calendarProviderGeneric {
		t.Errorf("meet.goto.com = %+v %v", l, ok)
	}
	if _, ok := calendarDetectLink([]string{"https://telemost.yandex.ru/other"}); ok {
		t.Error("telemost other should be rejected")
	}

	generic, ok := calendarDetectLink([]string{"See HTTPS://example.com/call?x=1, thanks"})
	if !ok || generic.Provider != calendarProviderGeneric || generic.URL != "HTTPS://example.com/call?x=1" {
		t.Errorf("generic = %+v %v", generic, ok)
	}
	if calendarProviderTitle(calendarProviderGeneric) != "Meeting Link" ||
		calendarProviderTitle(calendarProviderGoogleMeet) != "Google Meet" ||
		calendarProviderTitle(calendarProviderTeams) != "Microsoft Teams" {
		t.Error("provider titles")
	}

	namedLater, ok := calendarDetectLink([]string{"https://example.com/x", "room: https://zoom.us/j/9"})
	if !ok || namedLater.Provider != calendarProviderZoom {
		t.Errorf("namedLater = %+v %v", namedLater, ok)
	}
	fallback, ok := calendarDetectLink([]string{"https://zoom.us/download https://example.com/talk"})
	if !ok || fallback.Provider != calendarProviderGeneric || fallback.URL != "https://example.com/talk" {
		t.Errorf("fallback = %+v %v", fallback, ok)
	}
	quoted, ok := calendarDetectLink([]string{`"https://meet.google.com/xyz" (https://example.com/a)`})
	if !ok || quoted.Provider != calendarProviderGoogleMeet || quoted.URL != "https://meet.google.com/xyz" {
		t.Errorf("quoted = %+v %v", quoted, ok)
	}
	curly, ok := calendarDetectLink([]string{"\u2018https://example.com/a\u2019"})
	if !ok || curly.URL != "https://example.com/a" {
		t.Errorf("curly = %+v %v", curly, ok)
	}
	if len(calendarWebURLs("no links here")) != 0 || len(calendarWebURLs("http://")) != 0 {
		t.Error("webUrls should find none")
	}
}

func TestCalendarAgendaAndGrouping(t *testing.T) {
	now := calTestUTC(2026, 12, 14, 9, 15, 0)
	events := []calendarEvent{
		calTestEvent("Standup", 14, 9, 0, 9, 30, true, "Work"),
		calTestEvent("Too Early", 14, 8, 0, 8, 30, false, "Work"),
	}
	allDay := calTestEvent("Conference", 14, 0, 0, 23, 59, false, "Work")
	allDay.AllDay = true
	events = append(events, allDay)
	declined := calTestEvent("Declined", 14, 10, 0, 11, 0, false, "Work")
	declined.Declined = true
	events = append(events, declined)
	events = append(events, calTestEvent("Review", 15, 9, 0, 10, 0, false, "Personal"))
	events = append(events, calTestEvent("Planning", 16, 13, 0, 14, 0, false, "Work"))

	today := calendarAgenda(events, now)
	if len(today) != 3 || today[0].Title != "Standup" || today[1].Title != "Review" || today[2].Title != "Planning" {
		t.Fatalf("agenda = %+v", today)
	}
	if !calendarIsInProgress(today[0], now) {
		t.Error("standup should be in progress")
	}
	todayIndex := calendarDaysFromCivil(2026, 12, 14)
	groups := calendarGroupByDay(today, todayIndex)
	if len(groups) != 3 || groups[0].Day.Offset != 0 || groups[0].Day.DayIndex != todayIndex ||
		groups[1].Day.Offset != 1 || groups[2].Day.Offset != 2 {
		t.Fatalf("groups = %+v", groups)
	}
	if len(groups[0].Meetings) != 1 || len(groups[1].Meetings) != 1 || len(groups[2].Meetings) != 1 {
		t.Fatalf("group sizes = %+v", groups)
	}

	if got := calendarRowsFor(events, now, "stand"); len(got) != 1 {
		t.Errorf("row search stand = %+v", got)
	}
	if got := calendarRowsFor(events, now, "PERSONAL"); len(got) != 1 {
		t.Errorf("row search PERSONAL = %+v", got)
	}
	if got := calendarRowsFor(events, now, "nothing"); len(got) != 0 {
		t.Errorf("row search nothing = %+v", got)
	}
	rowIndices := calendarRowIndicesFor(events, now, "")
	if len(rowIndices) != 3 {
		t.Fatalf("rowIndices = %v", rowIndices)
	}
	indexedGroups := calendarGroupIndicesByDay(events, rowIndices, todayIndex)
	if len(indexedGroups) != 3 || len(indexedGroups[0].Meetings) != 1 || indexedGroups[2].Day.Offset != 2 {
		t.Fatalf("indexedGroups = %+v", indexedGroups)
	}

	carried := calTestEvent("Late", 13, 23, 30, 23, 59, false, "Work")
	carried.LocalEnd = calTestCivil(2026, 12, 14, 0, 30)
	carried.End = calTestUTC(2026, 12, 14, 0, 30, 0)
	carriedDay := calendarMeetingDay(carried, todayIndex)
	if carriedDay.Offset != 0 || carriedDay.DayIndex != todayIndex {
		t.Errorf("carried day = %+v", carriedDay)
	}
}

func TestCalendarFormatting(t *testing.T) {
	ctx := calendarContext{Now: calTestUTC(2026, 12, 14, 9, 0, 0), Locale: "en-US"}
	todayIndex := calendarDaysFromCivil(2026, 12, 14)
	if got := calendarDayTitle(calendarDay{todayIndex, 0}, ctx); got != "Today, Dec 14" {
		t.Errorf("today title = %q", got)
	}
	if got := calendarDayTitle(calendarDay{todayIndex + 1, 1}, ctx); got != "Tomorrow, Dec 15" {
		t.Errorf("tomorrow title = %q", got)
	}
	if got := calendarDayTitle(calendarDay{todayIndex + 2, 2}, ctx); got != "Wednesday" {
		t.Errorf("weekday title = %q", got)
	}
	if got := calendarDayTitle(calendarDay{todayIndex + 3, 3}, ctx); got != "Thursday" {
		t.Errorf("weekday title 2 = %q", got)
	}
	e := calTestEvent("Standup", 14, 9, 0, 9, 30, false, "Work")
	rng := calendarTimeRange(e, ctx)
	if !strings.Contains(rng, "9:00") || !strings.Contains(rng, "9:30") || !strings.Contains(rng, "\u2013") {
		t.Errorf("timeRange = %q", rng)
	}
}

func TestCalendarNextMeeting(t *testing.T) {
	now := calTestUTC(2026, 12, 14, 9, 0, 0)
	at := func(minutesFromNow, durationMinutes int, linked bool) calendarEvent {
		e := calTestEvent("Call", 14, 9, 0, 10, 0, linked, "Work")
		e.Start = now + float64(minutesFromNow)*60
		e.End = e.Start + float64(durationMinutes)*60
		return e
	}
	if _, ok := calendarNextMeetingIndex([]calendarEvent{at(20, 30, true)}, now, calendarJoinLead); ok {
		t.Error("20 minutes out must not be next meeting")
	}
	if _, ok := calendarJoinableIndex([]calendarEvent{at(20, 30, true)}, now, calendarJoinLead); !ok {
		t.Error("20 minutes out should be joinable")
	}
	declined := at(5, 30, true)
	declined.Declined = true
	allDay := at(5, 30, true)
	allDay.AllDay = true
	events := []calendarEvent{at(10, 30, true), at(2, 30, false), declined, allDay, at(20, 30, true)}
	pick, ok := calendarNextMeetingIndex(events, now, calendarJoinLead)
	if !ok || events[pick].Start != now+10*60 {
		t.Errorf("next pick = %d %v", pick, ok)
	}
	ongoing := []calendarEvent{at(-5, 60, true)}
	if pick, ok := calendarNextMeetingIndex(ongoing, now, calendarJoinLead); !ok || pick != 0 {
		t.Error("ongoing meeting should be next")
	}
	late := []calendarEvent{at(-20, 60, true)}
	if _, ok := calendarNextMeetingIndex(late, now, calendarJoinLead); ok {
		t.Error("late meeting must not be next")
	}
	if pick, ok := calendarJoinableIndex(late, now, calendarJoinLead); !ok || pick != 0 {
		t.Error("late meeting should stay joinable")
	}
	if pick, ok := calendarNextMeetingIndex([]calendarEvent{at(15, 30, true)}, now, calendarJoinLead); !ok || pick != 0 {
		t.Error("exact boundary should be inside")
	}
	if _, ok := calendarJoinableIndex([]calendarEvent{at(1, 30, false), declined}, now, calendarJoinLead); ok {
		t.Error("unlinked/declined must not join")
	}
}

func TestCalendarScheduleScreenHeadless(t *testing.T) {
	savedLoad := calendarLoadSource
	savedOpen := calendarOpenURL
	savedNotify := calendarNotify
	defer func() {
		calendarLoadSource = savedLoad
		calendarOpenURL = savedOpen
		calendarNotify = savedNotify
	}()

	now := calTestUTC(2026, 12, 14, 9, 0, 0)
	event := calTestEvent("Standup", 14, 9, 0, 9, 30, true, "Work")
	event.ID = "standup-1"
	calendarLoadSource = func(nowUtc float64, spanDays int) calendarResult {
		return calendarResult{
			Events: []calendarEvent{event}, Source: "Windows appointments",
			Notice: "Nothing scheduled in the next 7 days", HasCalendar: true,
		}
	}

	l := testLauncher(t)
	l.apps.Set(installed())
	l.now = func() float64 { return now }
	l.showSchedule()
	if sc := l.topScreen(); sc == nil || sc.title != "My Schedule" {
		t.Fatal("showSchedule did not push screen")
	}
	rs := l.filterResults()
	if len(rs) != 2 {
		t.Fatalf("schedule rows = %+v", rs)
	}
	if !strings.HasPrefix(rs[0].title, "Today, ") || !strings.Contains(rs[1].title, "Standup") ||
		rs[1].right != "Zoom" || rs[1].key == "" {
		t.Fatalf("rows = %+v", rs)
	}
	l.query.Set("stand")
	if rs := l.filterResults(); len(rs) != 2 {
		t.Fatalf("stand query rows = %+v", rs)
	}
	l.query.Set("personal")
	if rs := l.filterResults(); len(rs) != 1 || rs[0].title != "No matching meetings" {
		t.Fatalf("no-match rows = %+v", rs)
	}

	// Unavailable calendar shows the notice; empty calendar shows the 7-day notice.
	calendarLoadSource = func(nowUtc float64, spanDays int) calendarResult {
		return calendarResult{Notice: "No calendar available. Add a calendar account in Windows Settings or install Outlook."}
	}
	l.query.Set("")
	l.pop()
	l.showSchedule()
	if rs := l.filterResults(); len(rs) != 1 || !strings.Contains(rs[0].title, "No calendar available") {
		t.Fatalf("unavailable rows = %+v", rs)
	}
	calendarLoadSource = func(nowUtc float64, spanDays int) calendarResult {
		return calendarResult{HasCalendar: true, Notice: "Nothing scheduled in the next 7 days"}
	}
	l.pop()
	l.showSchedule()
	if rs := l.filterResults(); len(rs) != 1 || rs[0].title != "Nothing scheduled in the next 7 days" {
		t.Fatalf("empty rows = %+v", rs)
	}
}

func TestCalendarJoinNextMeeting(t *testing.T) {
	savedLoad := calendarLoadSource
	savedOpen := calendarOpenURL
	savedNotify := calendarNotify
	defer func() {
		calendarLoadSource = savedLoad
		calendarOpenURL = savedOpen
		calendarNotify = savedNotify
	}()
	now := calTestUTC(2026, 12, 14, 9, 0, 0)
	event := calTestEvent("Call", 14, 9, 0, 10, 0, true, "Work")
	event.Start = now + 5*60
	event.End = now + 35*60
	event.Link = &calendarLink{Provider: calendarProviderZoom, URL: "https://zoom.us/j/123"}
	calendarLoadSource = func(nowUtc float64, spanDays int) calendarResult {
		return calendarResult{Events: []calendarEvent{event}, HasCalendar: true}
	}
	opened := make(chan string, 1)
	calendarOpenURL = func(url string) error { opened <- url; return nil }
	calendarNotify = func(string) {}
	l := testLauncher(t)
	l.now = func() float64 { return now }
	l.joinNextMeeting()
	select {
	case got := <-opened:
		if got != "https://zoom.us/j/123" {
			t.Fatalf("opened = %q", got)
		}
	case <-time.After(2 * time.Second):
		t.Fatal("join next meeting did not open link")
	}

	// No meeting within the lead window: notify instead of opening.
	event.Start = now + 20*60
	event.End = now + 50*60
	notified := make(chan string, 1)
	calendarOpenURL = func(string) error { t.Error("must not open with no meeting"); return nil }
	calendarNotify = func(msg string) { notified <- msg }
	l.joinNextMeeting()
	select {
	case got := <-notified:
		if got != "Nothing to join right now." {
			t.Fatalf("notify = %q", got)
		}
	case <-time.After(2 * time.Second):
		t.Fatal("join next meeting did not notify")
	}
}

func TestCalendarEventActionMenu(t *testing.T) {
	l := testLauncher(t)
	hidden, copied, opened := 0, "", ""
	l.hide = func() { hidden++ }
	l.copyText = func(s string) { copied = s }
	savedOpen := calendarOpenURL
	defer func() { calendarOpenURL = savedOpen }()
	calendarOpenURL = func(url string) error { opened = url; return nil }
	start := l.now() + 3600
	st := &calendarScheduleState{
		l: l, tick: ui.NewSignal(0), loaded: true, available: true,
		events: []calendarEvent{{
			Title: "Standup", Start: start, End: start + 900, LocalStart: calendarCivil{Year: 2026, Month: 1, Day: 1},
			Link: &calendarLink{Provider: calendarProviderTeams, URL: "https://teams.example/meet"},
		}},
	}
	rows := st.items("")
	if len(rows) == 0 {
		t.Fatal("no calendar rows")
	}
	var eventRow *result
	for i := range rows {
		if strings.HasPrefix(rows[i].key, "calendar:event:") {
			eventRow = &rows[i]
			break
		}
	}
	if eventRow == nil {
		t.Fatalf("no event row in %+v", rows)
	}
	acts := eventRow.actions
	if len(acts) != 2 || acts[0].label != "Join meeting" || acts[1].label != "Copy link" {
		t.Fatalf("calendar actions = %v", actionLabels(acts))
	}
	if err := acts[1].run(); err != nil || copied != "https://teams.example/meet" || hidden != 1 {
		t.Errorf("copy link = %q hidden=%d err=%v", copied, hidden, err)
	}
	if err := acts[0].run(); err != nil || opened != "https://teams.example/meet" || hidden != 2 {
		t.Errorf("join = %q hidden=%d err=%v", opened, hidden, err)
	}
}
