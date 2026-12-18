package main

import (
	"testing"
	"time"

	"github.com/egoist/mygo/ui"
)

func TestWeatherParseQuery(t *testing.T) {
	for _, q := range []string{"weather", "clima", "clima ensenada", "weather in new york", "Clima M\u00e9rida"} {
		if !weatherMatches(q) {
			t.Errorf("matches(%q) = false", q)
		}
	}
	for _, q := range []string{"weath", "climate", "clima en"} {
		if weatherMatches(q) {
			t.Errorf("matches(%q) = true", q)
		}
	}
	cases := []struct{ query, location string }{
		{"weather", ""},
		{"clima", ""},
		{"weather ensenada", "ensenada"},
		{"clima ensenada", "ensenada"},
		{"clima de ensenada", "ensenada"},
		{"clima en hermosillo", "hermosillo"},
		{"weather in new york", "new york"},
		{"el clima de la paz", "la paz"},
		{"the weather for london", "london"},
		{"Clima M\u00e9rida", "M\u00e9rida"},
		{"CLIMA DE ENSENADA", "ENSENADA"},
	}
	for _, c := range cases {
		got, ok := weatherParseQuery(c.query)
		if !ok || got.location != c.location {
			t.Errorf("parseQuery(%q) = (%q, %v), want %q", c.query, got.location, ok, c.location)
		}
	}
}

func TestWeatherURLAndParse(t *testing.T) {
	if got := weatherURL(weatherQuery{}, false); got != "https://wttr.in/?format=%25l%7C%25C%7C%25t&m" {
		t.Errorf("url empty = %q", got)
	}
	if got := weatherURL(weatherQuery{location: "ensenada"}, true); got != "https://wttr.in/ensenada?format=%25l%7C%25C%7C%25t&u" {
		t.Errorf("url ensenada = %q", got)
	}
	if got := weatherURL(weatherQuery{location: "new york"}, false); got != "https://wttr.in/new%20york?format=%25l%7C%25C%7C%25t&m" {
		t.Errorf("url new york = %q", got)
	}
	if got := weatherURL(weatherQuery{location: "M\u00e9rida"}, false); got != "https://wttr.in/M%C3%A9rida?format=%25l%7C%25C%7C%25t&m" {
		t.Errorf("url merida = %q", got)
	}
	current := weatherParse("Ciudad Obreg\u00f3n, MX|Sunny|+23\u00b0C\r\n")
	if current.location != "Ciudad Obreg\u00f3n, MX" || current.conditions != "23\u00b0C Sunny" {
		t.Errorf("parse sunny = %+v", current)
	}
	if got := weatherParse("Boston|Snow|-1\u00b0F").conditions; got != "-1\u00b0F Snow" {
		t.Errorf("parse snow = %q", got)
	}
	for _, body := range []string{"", "Unavailable", "|Sunny|+23\u00b0C", "City||+23\u00b0C",
		"City|Cloudy|unknown", "City|Rain|+2\u00b0C\nerror"} {
		if got := weatherParse(body); got.conditions != "" {
			t.Errorf("parse(%q) = %+v, want empty", body, got)
		}
	}
}

func TestWeatherCacheTTL(t *testing.T) {
	now := time.Date(2026, 1, 1, 12, 0, 0, 0, time.UTC)
	svc := &weatherService{cache: map[string]weatherCacheEntry{}, now: func() time.Time { return now }}
	svc.store("city", weatherCurrent{location: "City", conditions: "20\u00b0C Sunny"})
	if cur, ok := svc.cached("city"); !ok || cur.conditions != "20\u00b0C Sunny" {
		t.Errorf("cached immediately = %+v %v", cur, ok)
	}
	now = now.Add(9*time.Minute + 59*time.Second)
	if _, ok := svc.cached("city"); !ok {
		t.Error("cache expired before 10 minutes")
	}
	now = now.Add(2 * time.Second)
	if _, ok := svc.cached("city"); ok {
		t.Error("cache did not expire after 10 minutes")
	}

	now = time.Date(2026, 1, 1, 12, 0, 0, 0, time.UTC)
	svc.store("bad", weatherCurrent{})
	if _, ok := svc.cached("bad"); !ok {
		t.Error("failure was not cached")
	}
	now = now.Add(16 * time.Second)
	if _, ok := svc.cached("bad"); ok {
		t.Error("failure cache lasted longer than 15 seconds")
	}
}

func TestWeatherResultCopiesOnEnter(t *testing.T) {
	l := testLauncher(t)
	l.hide = func() {}
	copied := ""
	l.copyText = func(s string) { copied = s }
	tt := ui.NewTester(l.view, width, height)
	tt.Frame()
	l.apps.Set(installed())
	svc := weatherServiceFor(l)
	svc.store("", weatherCurrent{location: "Ciudad Obreg\u00f3n, MX", conditions: "23\u00b0C Sunny"})
	l.query.Set("weather")
	tt.Frame()
	rs := l.results.Peek()
	if len(rs) == 0 {
		t.Fatal("no weather result")
	}
	r := rs[0]
	if r.kind != kindCalc || r.section != "Weather" || r.title != "23\u00b0C Sunny" ||
		r.calcVal != "Ciudad Obreg\u00f3n, MX: 23\u00b0C Sunny" ||
		r.calcExpr != "Ciudad Obreg\u00f3n, MX" || r.calcChip != "Approximate location by IP" ||
		r.calcUnit != "Current weather" || r.calcNote != "wttr.in" {
		t.Fatalf("weather row = %+v", r)
	}
	l.chosen.Set(r.key)
	tt.Frame()
	tt.Key(0, ui.KeyEnter)
	if copied != "Ciudad Obreg\u00f3n, MX: 23\u00b0C Sunny" {
		t.Errorf("copied %q", copied)
	}
}
