package main

import (
	"math"
	"strconv"
	"strings"
	"testing"
)

// fakeZones mirrors the C++ tests' FakeZones: fixed offsets injected per test,
// so no test depends on the wall clock or the machine's zone database.
type fakeZones struct {
	homeZone dateZoneRef
	offsets  map[string]int
}

func (z *fakeZones) offsetFor(key string) (int, bool) {
	if key == "UTC" {
		return 0, true
	}
	if parsed, ok := datesParseCanonicalOffsetKey(key); ok {
		return parsed, true
	}
	v, ok := z.offsets[key]
	return v, ok
}

func (z *fakeZones) home() dateZoneRef { return z.homeZone }

func (z *fakeZones) toLocal(utc float64, zone dateZoneRef) (dateCivil, bool) {
	off, ok := z.offsetFor(zone.key)
	if !ok {
		return dateCivil{}, false
	}
	return dateCivilFromEpoch(math.Floor(utc) + float64(off))
}

func (z *fakeZones) fromLocal(local dateCivil, zone dateZoneRef) (float64, bool) {
	off, ok := z.offsetFor(zone.key)
	if !ok {
		return 0, false
	}
	return dateEpochFromCivil(local) - float64(off), true
}

func (z *fakeZones) offsetSeconds(utc float64, zone dateZoneRef) int {
	off, ok := z.offsetFor(zone.key)
	if !ok {
		return 0
	}
	return off
}

func fakeWinterZones() *fakeZones {
	return &fakeZones{
		homeZone: dateZoneRef{"UTC", "UTC"},
		offsets: map[string]int{
			"Tokyo Standard Time":             9 * 3600,
			"Eastern Standard Time":           -5 * 3600,
			"GMT Standard Time":               0,
			"Romance Standard Time":           3600,
			"Pacific Standard Time":           -8 * 3600,
			"India Standard Time":             5*3600 + 30*60,
			"AUS Eastern Standard Time":       11 * 3600,
			"Central Standard Time (Mexico)":  -6 * 3600,
			"Pacific Standard Time (Mexico)":  -8 * 3600,
			"US Mountain Standard Time":       -7 * 3600,
			"Mountain Standard Time (Mexico)": -7 * 3600,
			"Eastern Standard Time (Mexico)":  -5 * 3600,
		},
	}
}

func fakeUTC(y, mo, d, h, mi, s int) float64 {
	return dateEpochFromCivil(dateCivil{y, mo, d, h, mi, s})
}

func fakeSummerContext(z *fakeZones) dateContext {
	return dateContext{now: fakeUTC(2026, 7, 24, 0, 18, 0), zones: z, locale: "en-US"}
}

func fakeWinterContext(z *fakeZones) dateContext {
	return dateContext{now: fakeUTC(2026, 1, 15, 12, 0, 0), zones: z, locale: "en-US"}
}

func fakeContextAt(z *fakeZones, now float64) dateContext {
	return dateContext{now: now, zones: z, locale: "en-US"}
}

func TestDatesParity(t *testing.T) {
	expectCopy := func(q, want string, ctx dateContext) {
		t.Helper()
		res, ok := datesEvaluate(q, ctx)
		got := "<none>"
		if ok {
			got = res.copy
		}
		if got != want {
			t.Errorf("%q -> copy %q, want %q", q, got, want)
		}
	}
	expectDisplayContains := func(q, part string, ctx dateContext) {
		t.Helper()
		res, ok := datesEvaluate(q, ctx)
		got := "<none>"
		if ok {
			got = res.display
		}
		if !strings.Contains(got, part) {
			t.Errorf("%q -> display %q, want it to contain %q", q, got, part)
		}
	}
	expectDisplayLacks := func(q, part string, ctx dateContext) {
		t.Helper()
		res, ok := datesEvaluate(q, ctx)
		got := "<none>"
		if ok {
			got = res.display
		}
		if strings.Contains(got, part) {
			t.Errorf("%q -> display %q, did not want %q", q, got, part)
		}
	}
	expectNone := func(q string, ctx dateContext) {
		t.Helper()
		if res, ok := datesEvaluate(q, ctx); ok {
			t.Errorf("%q -> %q, want none", q, res.copy)
		}
	}

	summer := fakeWinterZones()
	summer.offsets = map[string]int{
		"Tokyo Standard Time":   9 * 3600,
		"Eastern Standard Time": -4 * 3600,
		"GMT Standard Time":     3600,
		"Romance Standard Time": 2 * 3600,
		"Pacific Standard Time": -7 * 3600,
		"India Standard Time":   5*3600 + 30*60,
	}
	summerCtx := fakeSummerContext(summer)

	// Named moments and relative dates.
	expectCopy("today", "2026-07-24", summerCtx)
	expectCopy("tomorrow", "2026-07-25", summerCtx)
	expectCopy("yesterday", "2026-07-23", summerCtx)
	expectCopy("now", "2026-07-24 00:18", summerCtx)
	expectCopy("today + 3 days", "2026-07-27", summerCtx)
	expectCopy("in 2 weeks", "2026-08-07", summerCtx)
	expectCopy("in 3 days", "2026-07-27", summerCtx)
	expectCopy("in 90 min", "2026-07-24 01:48", summerCtx)
	expectCopy("3 days ago", "2026-07-21", summerCtx)
	expectCopy("2 weeks ago", "2026-07-10", summerCtx)
	expectCopy("3 days from today", "2026-07-27", summerCtx)
	expectCopy("next week", "2026-07-31", summerCtx)
	expectCopy("last month", "2026-06-24", summerCtx)
	expectCopy("next year", "2027-07-24", summerCtx)
	expectCopy("end of month", "2026-07-31", summerCtx)
	expectCopy("start of the month", "2026-07-01", summerCtx)
	expectCopy("end of next month", "2026-08-31", summerCtx)
	expectCopy("beginning of year", "2026-01-01", summerCtx)
	expectCopy("end of year", "2026-12-31", summerCtx)
	expectCopy("next monday", "2026-07-27", summerCtx)
	expectCopy("last friday", "2026-07-17", summerCtx)
	expectCopy("tomorrow at 9am", "2026-07-25 09:00", summerCtx)
	expectCopy("monday in 3 weeks", "2026-08-10", summerCtx)
	expectCopy("oct 28th at 1pm", "2026-10-28 13:00", summerCtx)
	expectCopy("25. aug", "2026-08-25", summerCtx)
	expectCopy("august 26 2027 + 1 day", "2027-08-27", summerCtx)
	expectCopy("28. aug + 3", "2026-08-31", summerCtx)
	expectCopy("today + 5 business days", "2026-07-31", summerCtx)
	expectCopy("today + 1 business day", "2026-07-27", summerCtx)
	expectCopy("tomorrow - 1 business day", "2026-07-24", summerCtx)
	expectCopy("19.2.27 + 3", "2027-02-22", summerCtx)
	expectCopy("31.1.26 at 7:30 + 1 month", "2026-02-28 07:30", summerCtx)
	expectCopy("29.2.24 + 1 year", "2025-02-28", summerCtx)
	expectCopy("now + 90 min", "2026-07-24 01:48", summerCtx)

	// Date differences, counts and holidays.
	expectCopy("days until christmas", "154 days", summerCtx)
	expectCopy("days until 2027-01-01", "161 days", summerCtx)
	expectCopy("days since 2026-07-09", "15 days", summerCtx)
	expectCopy("days since yesterday", "1 day", summerCtx)
	expectCopy("days until tomorrow", "1 day", summerCtx)
	expectCopy("2026-12-25 - today", "154 days", summerCtx)
	expectCopy("today - 2026-12-25", "-154 days", summerCtx)
	expectCopy("2026-08-01 - 2026-07-24", "8 days", summerCtx)
	expectCopy("days until new years eve", "160 days", summerCtx)
	expectCopy("days until valentine's day", "205 days", summerCtx)
	expectCopy("days since halloween", "266 days", summerCtx)
	expectCopy("christmas + 3 days", "2026-12-28", summerCtx)
	expectCopy("new year's eve + 3 days", "2027-01-03", summerCtx)
	expectCopy("days until 29.10", "97 days", summerCtx)
	expectCopy("days until 29th of october", "97 days", summerCtx)
	expectCopy("weeks till 2027-04-09", "37 weeks", summerCtx)
	expectCopy("from 2026-07-24 to 2026-08-01", "8 days", summerCtx)
	expectCopy("week 44 2026", "2026-10-25 - 2026-10-31", summerCtx)
	expectCopy("today at 9:30 - today at 7:00 to minutes", "150 min", summerCtx)
	expectCopy("today at 9:30 - today at 7:00 to hours", "2.5 hr", summerCtx)
	expectCopy("next monday at 9:30 - next monday at 7:00", "2 hr 30 min", summerCtx)
	expectCopy("9am to 11am", "2 hr", summerCtx)
	expectCopy("today to tomorrow in hours", "24 hours", summerCtx)

	// Date facts.
	expectCopy("week number", "30", summerCtx)
	expectCopy("what week is it", "30", summerCtx)
	expectCopy("week number of christmas", "52", summerCtx)
	expectCopy("day of year", "205", summerCtx)
	expectCopy("day of the year for dec 31", "365", summerCtx)
	expectCopy("age 1990-05-03", "36 years", summerCtx)
	expectCopy("born 3 may 1990", "36 years", summerCtx)
	expectCopy("age 1990-08-03", "35 years", summerCtx)
	expectCopy("day of the week", "Friday", summerCtx)
	expectCopy("hours in today", "24 hours", summerCtx)
	expectCopy("hours left in today", "23.7 hours", summerCtx)

	// Timestamps.
	expectCopy("now to unix", strconv.FormatInt(int64(fakeUTC(2026, 7, 24, 0, 18, 0)), 10), summerCtx)
	expectCopy("1700000000 to date", "2023-11-14 22:13:20", summerCtx)
	expectCopy("unix 0 to date", "1970-01-01 00:00", summerCtx)
	expectCopy("1000 unix ms", "1970-01-01 00:00:01", summerCtx)
	expectCopy("unix -1", "1969-12-31 23:59:59", summerCtx)
	expectCopy("1970-01-01T00:00:00Z to unix", "0", summerCtx)
	expectCopy("1970-01-01T01:00:00+01:00 to unix", "0", summerCtx)
	expectCopy("1970-01-01T00:00:00.125Z to unix ms", "125", summerCtx)
	expectCopy("1969-12-31T23:59:59.999Z to unix ms", "-1", summerCtx)
	expectCopy("unix 1234567890.125 to unix ms", "1234567890125", summerCtx)
	expectCopy("1970-01-01T00:00:00Z + 1h to unix", "3600", summerCtx)
	expectDisplayContains("1970-01-01T00:00:00Z + 1h to unix", "3,600", summerCtx)
	expectCopy("2026-07-24T07:30:00+02:00 + 30min", "2026-07-24 06:00", summerCtx)
	expectCopy("now to iso", "2026-07-24T00:18:00+00:00", summerCtx)

	// Date/time shows the locale's long date and time; copy stays plain.
	expectDisplayContains("today", "July", summerCtx)
	expectDisplayContains("now", "2026", summerCtx)
	expectDisplayContains("time", "12:18", summerCtx)

	// Time zones in winter: UTC home, London 0, New York -5, Los Angeles -8, Paris +1, Tokyo +9.
	winter := fakeWinterZones()
	winterCtx := fakeWinterContext(winter)
	expectCopy("time in Tokyo", "21:00", winterCtx)
	expectDisplayContains("time in Tokyo", "9:00", winterCtx)
	expectCopy("what time is it in london", "12:00", winterCtx)
	expectCopy("time in kolkata", "17:30", winterCtx)
	expectCopy("time in utc", "12:00", winterCtx)
	expectCopy("time in sf", "04:00", winterCtx)
	expectCopy("5pm London in New York", "12:00", winterCtx)
	expectDisplayContains("5pm London in New York", "12:00", winterCtx)
	expectCopy("3pm PST to CET", "00:00", winterCtx)
	expectDisplayContains("3pm PST to CET", "(tomorrow)", winterCtx)
	expectCopy("9:30am in nyc", "04:30", winterCtx)
	expectCopy("5pm in tokyo", "02:00", winterCtx)
	expectCopy("5 pm in Tokyo", "02:00", winterCtx)
	expectCopy("5:30 pm SF to London", "01:30", winterCtx)
	expectCopy("17:30 SF to London", "01:30", winterCtx)
	expectCopy("5pm london in sf + 2h", "11:00", winterCtx)
	expectCopy("5pm london in sf - 1 hour", "08:00", winterCtx)
	expectCopy("10am utc+5", "05:00", winterCtx)
	expectCopy("10am utc+5:30 in london", "04:30", winterCtx)
	expectCopy("SF time", "04:00", winterCtx)
	expectCopy("Tokyo time", "21:00", winterCtx)
	expectCopy("hora CDMX", "06:00", winterCtx)
	expectCopy("hora en CDMX", "06:00", winterCtx)
	expectCopy("hora de CDMX", "06:00", winterCtx)
	expectCopy("hora Montreal", "07:00", winterCtx)
	expectCopy("hora Ensenada", "04:00", winterCtx)
	expectCopy("hora Hermosillo", "05:00", winterCtx)
	expectCopy("hora Tepic", "05:00", winterCtx)
	expectCopy("hora Queretaro", "06:00", winterCtx)
	expectCopy("hora Cancun", "07:00", winterCtx)
	expectCopy("hora Bahia Banderas", "06:00", winterCtx)
	expectCopy("hora Ciudad de Mexico", "06:00", winterCtx)

	// A home zone without DST must not fall back to UTC, and same-zone cities need no day note.
	if z := dateHomeZoneFrom(true, "US Mountain Standard Time"); z.key != "US Mountain Standard Time" {
		t.Errorf("homeZoneFrom valid = %+v", z)
	}
	if z := dateHomeZoneFrom(false, "US Mountain Standard Time"); z.key != "UTC" {
		t.Errorf("homeZoneFrom invalid = %+v", z)
	}
	arizona := fakeWinterZones()
	arizona.homeZone = dateZoneRef{"US Mountain Standard Time", "Phoenix"}
	arizonaCtx := fakeContextAt(arizona, fakeUTC(2026, 1, 15, 12, 0, 0))
	expectCopy("time", "05:00", arizonaCtx)
	expectCopy("hora hermosillo", "05:00", arizonaCtx)
	expectDisplayLacks("hora hermosillo", "(yesterday)", arizonaCtx)
	expectCopy("hora ensenada", "04:00", arizonaCtx)
	expectDisplayLacks("hora ensenada", "(yesterday)", arizonaCtx)
	expectCopy("current time to Tokyo", "21:00", winterCtx)
	expectCopy("time in 4 hours", "16:00", winterCtx)
	expectCopy("time in 90 min", "13:30", winterCtx)
	expectCopy("time in tokyo + 2", "23:00", winterCtx)
	expectCopy("diff paris", "+1h", winterCtx)
	expectCopy("time diff kolkata", "+5h 30m", winterCtx)
	expectCopy("time diff tokyo", "+9h", winterCtx)
	expectCopy("time in 4 hours in sf", "08:00", winterCtx)
	expectCopy("time in sf", "17:18", summerCtx)
	expectDisplayContains("time in sf", "(yesterday)", summerCtx)
	expectCopy("date in Tokyo", "2026-01-15", winterCtx)
	expectCopy("9am-5pm et in cet", "15:00 - 23:00", winterCtx)
	expectDisplayContains("9am-5pm et in cet", "3:00", winterCtx)
	expectCopy("9am to 5pm et in tokyo", "23:00 - 07:00", winterCtx)
	expectCopy("oct 28 at 1pm et", "2026-10-28 18:00", winterCtx)
	expectCopy("tomorrow at 1:30 pm et in tokyo", "2026-01-17 03:30", winterCtx)
	expectCopy("1pm et in london, tokyo, sydney",
		"London 18:00, Tokyo 03:00, Sydney 05:00", winterCtx)
	expectCopy("time in london, tokyo and sydney",
		"London 12:00, Tokyo 21:00, Sydney 23:00", winterCtx)

	// Not dates: stay launcher searches (and arithmetic still belongs to calc).
	expectNone("monday", summerCtx)
	expectNone("july", summerCtx)
	expectNone("noon", summerCtx)
	expectNone("christmas", summerCtx)
	expectNone("time in xyzzy", winterCtx)
	expectNone("hora xyzzy", winterCtx)
	expectNone("in tokyo", winterCtx)
	expectNone("tomorrow at 7:99", summerCtx)
	expectNone("today + 3 weeks - kg", summerCtx)
	expectNone("in 5 cm", summerCtx)
	expectNone("5/2 - 1/2", summerCtx)
	expectNone("10 - 3", summerCtx)
	expectNone("1.5 + 3", summerCtx)
	expectNone("99.99 + 0.01", summerCtx)
	expectNone("1.2.3 + 1", summerCtx)
	expectNone("30.2.27 + 1", summerCtx)
	expectNone("5pm london in sf + 2 kg", winterCtx)
	expectNone("oct 28 at 1pm junk", winterCtx)
	expectNone("9am-5pm", winterCtx)
	expectNone("9am-5pm et in new york", winterCtx)
	expectNone("unix 1e30", summerCtx)
	expectNone("2026-02-30T00:00:00Z", summerCtx)
	expectNone("2026-07-24T00:00:00Z junk", summerCtx)

	// Daylight saving and invalid clocks against injected offsets.
	dst := fakeWinterZones()
	dst.offsets = map[string]int{
		"GMT Standard Time":     3600,
		"Romance Standard Time": 2 * 3600,
	}
	dstCtx := fakeContextAt(dst, fakeUTC(2026, 7, 24, 12, 0, 0))
	expectCopy("5pm London in Paris", "18:00", dstCtx)
	expectCopy("2026-07-24T12:00:00Z to date", "2026-07-24 12:00", dstCtx)
}
