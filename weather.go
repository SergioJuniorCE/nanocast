package main

import (
	"fmt"
	"io"
	"net/http"
	"strings"
	"sync"
	"time"

	"github.com/egoist/mygo/ui"
)

// Weather lookup: `weather` / `clima [city]` via wttr.in, ported from
// NanoCast's src/weather.h. Fetched on a goroutine, cached 10 minutes
// (failures 15 seconds) and copied on Enter.
type weatherQuery struct {
	location string // empty: approximate location from the public IP
}

type weatherCurrent struct {
	location   string
	conditions string
}

func weatherTrimView(s string) string {
	return strings.Trim(s, " \t")
}

func weatherLowerAscii(c byte) byte {
	if c >= 'A' && c <= 'Z' {
		return c - 'A' + 'a'
	}
	return c
}

func weatherEqualsWord(text, word string) bool {
	if len(text) != len(word) {
		return false
	}
	for i := 0; i < len(text); i++ {
		if weatherLowerAscii(text[i]) != word[i] {
			return false
		}
	}
	return true
}

func weatherHasWordPrefix(text, word string) bool {
	if len(text) <= len(word) || !weatherEqualsWord(text[:len(word)], word) {
		return false
	}
	return text[len(word)] == ' ' || text[len(word)] == '\t'
}

func weatherSkipWord(text, word string) string {
	return weatherTrimView(text[len(word):])
}

// weatherParseQuery accepts weather/clima [in|at|for|en|de|del] [city],
// keeping the city's original spelling.
func weatherParseQuery(query string) (weatherQuery, bool) {
	text := weatherTrimView(query)
	for _, article := range []string{"the", "el"} {
		if weatherHasWordPrefix(text, article) {
			text = weatherSkipWord(text, article)
			break
		}
	}
	if weatherEqualsWord(text, "weather") || weatherEqualsWord(text, "clima") {
		return weatherQuery{}, true
	}
	keyword := false
	for _, word := range []string{"weather", "clima"} {
		if weatherHasWordPrefix(text, word) {
			keyword = true
			text = weatherSkipWord(text, word)
			break
		}
	}
	if !keyword {
		return weatherQuery{}, false
	}
	for _, connector := range []string{"in", "at", "for", "en", "de", "del"} {
		if weatherEqualsWord(text, connector) {
			return weatherQuery{}, false
		}
		if weatherHasWordPrefix(text, connector) {
			text = weatherSkipWord(text, connector)
			break
		}
	}
	if text == "" {
		return weatherQuery{}, false
	}
	return weatherQuery{location: text}, true
}

func weatherMatches(query string) bool {
	_, ok := weatherParseQuery(query)
	return ok
}

func weatherURL(query weatherQuery, fahrenheit bool) string {
	target := ""
	if query.location != "" {
		target = quicklinksPercentEncode(query.location)
	}
	unit := "m"
	if fahrenheit {
		unit = "u"
	}
	return "https://wttr.in/" + target + "?format=%25l%7C%25C%7C%25t&" + unit
}

// weatherParse parses wttr.in custom format %l|%C|%t (location, description,
// signed temperature).
func weatherParse(body string) weatherCurrent {
	body = strings.TrimRight(body, "\r\n")
	if strings.ContainsAny(body, "\r\n<>") || strings.ContainsRune(body, '\x00') {
		return weatherCurrent{}
	}
	first := strings.IndexByte(body, '|')
	if first <= 0 {
		return weatherCurrent{}
	}
	rel := strings.IndexByte(body[first+1:], '|')
	if rel < 0 {
		return weatherCurrent{}
	}
	second := first + 1 + rel
	if second == first+1 {
		return weatherCurrent{}
	}
	temp := body[second+1:]
	if !strings.HasSuffix(temp, "\u00b0C") && !strings.HasSuffix(temp, "\u00b0F") {
		return weatherCurrent{}
	}
	if strings.HasPrefix(temp, "+") {
		temp = temp[1:]
	}
	runes := []rune(temp)
	start := 0
	if len(runes) > 0 && runes[0] == '-' {
		start = 1
	}
	if len(runes) <= start+2 {
		return weatherCurrent{}
	}
	for _, r := range runes[start : len(runes)-2] {
		if r < '0' || r > '9' {
			return weatherCurrent{}
		}
	}
	return weatherCurrent{location: body[:first], conditions: temp + " " + body[first+1:second]}
}

// --- Launcher integration ---

type weatherCacheEntry struct {
	current weatherCurrent
	expires time.Time
}

type weatherService struct {
	mu    sync.Mutex
	cache map[string]weatherCacheEntry
	busy  bool
	tick  *ui.Signal[int]
	now   func() time.Time
	fetch func(weatherQuery) (weatherCurrent, error)
}

var weatherServices sync.Map // *launcher -> *weatherService

func weatherServiceFor(l *launcher) *weatherService {
	if v, ok := weatherServices.Load(l); ok {
		return v.(*weatherService)
	}
	svc := &weatherService{
		cache: map[string]weatherCacheEntry{},
		tick:  ui.NewSignal(0),
		now:   time.Now,
		fetch: weatherFetch,
	}
	actual, _ := weatherServices.LoadOrStore(l, svc)
	return actual.(*weatherService)
}

func weatherFetch(query weatherQuery) (weatherCurrent, error) {
	client := &http.Client{Timeout: 10 * time.Second}
	resp, err := client.Get(weatherURL(query, weatherLocaleUsesFahrenheit()))
	if err != nil {
		return weatherCurrent{}, err
	}
	defer resp.Body.Close()
	if resp.StatusCode < 200 || resp.StatusCode >= 300 {
		return weatherCurrent{}, fmt.Errorf("wttr.in: %s", resp.Status)
	}
	data, err := io.ReadAll(io.LimitReader(resp.Body, 1024))
	if err != nil {
		return weatherCurrent{}, err
	}
	return weatherParse(string(data)), nil
}

func (s *weatherService) cached(key string) (weatherCurrent, bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	entry, ok := s.cache[key]
	if !ok || !s.now().Before(entry.expires) {
		return weatherCurrent{}, false
	}
	return entry.current, true
}

func (s *weatherService) store(key string, current weatherCurrent) {
	ttl := 10 * time.Minute
	if current.conditions == "" {
		ttl = 15 * time.Second
	}
	s.mu.Lock()
	if len(s.cache) >= 32 {
		clear(s.cache)
	}
	s.cache[key] = weatherCacheEntry{current: current, expires: s.now().Add(ttl)}
	s.mu.Unlock()
}

func (s *weatherService) startFetch(l *launcher, query weatherQuery, key string) {
	s.mu.Lock()
	if s.busy {
		s.mu.Unlock()
		return
	}
	s.busy = true
	fetch := s.fetch
	s.mu.Unlock()
	go func() {
		current, err := fetch(query)
		if err != nil {
			current = weatherCurrent{}
		}
		s.store(key, current)
		s.mu.Lock()
		s.busy = false
		s.mu.Unlock()
		if l.panel != nil {
			l.panel.Update(func() {
				s.tick.Update(func(v int) int { return v + 1 })
			})
		}
	}()
}

func weatherResultRow(key string, current weatherCurrent, request weatherQuery) result {
	if current.conditions == "" {
		return result{
			key: key, section: "Weather", kind: kindItem, title: "Weather unavailable",
			right: "Current weather", action: "Weather", keepOpen: true,
			run: func() error { return nil },
		}
	}
	location := current.location
	chip := "Location"
	if request.location == "" {
		if location == "" {
			location = "Local weather"
		}
		chip = "Approximate location by IP"
	}
	return result{
		key: key, section: "Weather", kind: kindCalc, title: current.conditions,
		right: "Current weather", calcExpr: location, calcChip: chip,
		calcVal:  current.location + ": " + current.conditions,
		calcUnit: "Current weather", calcNote: "wttr.in",
	}
}

func weatherResults(l *launcher, query string) []result {
	request, ok := weatherParseQuery(query)
	if !ok {
		return nil
	}
	svc := weatherServiceFor(l)
	_ = svc.tick.Get() // let the results memo recompute when the fetch lands
	key := Normalized(request.location)
	if current, found := svc.cached(key); found {
		return []result{weatherResultRow("weather:"+key, current, request)}
	}
	svc.startFetch(l, request, key)
	return []result{{
		key: "weather:" + key, section: "Weather", kind: kindItem,
		title: "Fetching weather...", right: "Current weather", action: "Weather",
		keepOpen: true, run: func() error { return nil },
	}}
}

func init() {
	registerFeature(feature{
		name:    "weather",
		results: weatherResults,
		start: func(l *launcher) {
			_ = weatherServiceFor(l)
		},
	})
}
