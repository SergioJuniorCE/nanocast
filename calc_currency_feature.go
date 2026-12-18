package main

import (
	"io"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"time"
)

// calc_currency_feature.go wires the currency parser into the palette as a
// kindCalc row, with lazy disk cache and a background ECB fetch at most once a day.

type currencyState struct {
	mu          sync.Mutex
	loaded      bool
	rates       currencyRates
	offline     bool
	busy        bool
	configDir   string
	localCode   string
	localLoaded bool
}

var (
	currencyStatesMu sync.Mutex
	currencyStates   = map[string]*currencyState{}
	currencyFetchFn  = fetchCurrencyXML
	currencyNowFn    = func() int64 { return time.Now().Unix() }
)

func currencyStateFor(configDir string) *currencyState {
	currencyStatesMu.Lock()
	defer currencyStatesMu.Unlock()
	st := currencyStates[configDir]
	if st == nil {
		st = &currencyState{configDir: configDir}
		currencyStates[configDir] = st
	}
	return st
}

func currencyCachePath(configDir string) string {
	if configDir == "" {
		return ""
	}
	return filepath.Join(configDir, "currency-rates.txt")
}

func readCurrencyCache(path string) currencyRates {
	if path == "" {
		return currencyRates{}
	}
	data, err := os.ReadFile(path)
	if err != nil {
		return currencyRates{}
	}
	if len(data) > 64*1024 {
		data = data[:64*1024]
	}
	rates, ok := currencyParseCache(string(data))
	if !ok {
		return currencyRates{}
	}
	return rates
}

func writeCurrencyCache(path string, rates currencyRates) {
	if path == "" {
		return
	}
	_ = os.WriteFile(path, []byte(currencySerializeRates(rates)), 0o644)
}

func fetchCurrencyXML() (currencyRates, bool) {
	client := &http.Client{Timeout: 10 * time.Second}
	resp, err := client.Get(currencyEcbURL)
	if err != nil {
		return currencyRates{}, false
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		return currencyRates{}, false
	}
	body, err := io.ReadAll(io.LimitReader(resp.Body, 1<<20))
	if err != nil {
		return currencyRates{}, false
	}
	return currencyParseEcbXML(string(body))
}

// currencyConfigEnabled reads [Calculator] currency from settings.ini. This is
// a tiny local helper until settings.go exposes the shared settings API.
func currencyConfigEnabled(configDir string) bool {
	if configDir == "" {
		return true
	}
	data, err := os.ReadFile(filepath.Join(configDir, "settings.ini"))
	if err != nil {
		return true
	}
	text := strings.TrimPrefix(string(data), "\ufeff")
	section := ""
	value := ""
	found := false
	for _, raw := range strings.Split(text, "\n") {
		line := strings.TrimSpace(strings.TrimSuffix(raw, "\r"))
		if line == "" || strings.HasPrefix(line, ";") || strings.HasPrefix(line, "#") {
			continue
		}
		if strings.HasPrefix(line, "[") && strings.HasSuffix(line, "]") {
			section = strings.ToLower(strings.TrimSpace(line[1 : len(line)-1]))
			continue
		}
		eq := strings.IndexByte(line, '=')
		if eq < 0 || section != "calculator" {
			continue
		}
		if strings.ToLower(strings.TrimSpace(line[:eq])) == "currency" {
			value = strings.TrimSpace(line[eq+1:])
			found = true
		}
	}
	if !found {
		return true
	}
	return currencySettingEnabled(value)
}

func currencyTodayISO() string {
	return time.Now().Format("2006-01-02")
}

func startCurrencyFetch(l *launcher, st *currencyState) {
	go func() {
		rates, ok := currencyFetchFn()
		now := currencyNowFn()
		enabled := currencyConfigEnabled(st.configDir)
		st.mu.Lock()
		st.busy = false
		if enabled {
			if ok {
				rates.checked = now
				st.rates = rates
				st.offline = false
			} else {
				st.rates.checked = now
				st.offline = true
			}
			writeCurrencyCache(currencyCachePath(st.configDir), st.rates)
		}
		st.mu.Unlock()
		if enabled && l != nil && l.panel != nil {
			l.panel.Update(func() {
				if l.rankTick != nil {
					l.rankTick.Update(func(v int) int { return v + 1 })
				}
			})
		}
	}()
}

// currencyLooksPossible is a cheap gate for ordinary app searches.
func currencyLooksPossible(q string) bool {
	if strings.Contains(q, " to ") || strings.Contains(q, " in ") || strings.Contains(q, " as ") ||
		strings.Contains(q, " into ") || strings.Contains(q, "->") {
		return true
	}
	for _, c := range q {
		if (c >= '0' && c <= '9') || c >= 0x80 {
			return true
		}
	}
	return false
}

func currencyFeatureResults(l *launcher, q string) []result {
	if l == nil || !currencyLooksPossible(q) {
		return nil
	}
	if !currencyConfigEnabled(l.configDir) {
		st := currencyStateFor(l.configDir)
		st.mu.Lock()
		if st.loaded || st.offline || len(st.rates.rates) > 0 || st.rates.date != "" {
			st.loaded = false
			st.rates = currencyRates{}
			st.offline = false
		}
		st.mu.Unlock()
		return nil
	}
	st := currencyStateFor(l.configDir)
	st.mu.Lock()
	if !st.localLoaded {
		st.localCode = currencyLocalCode()
		st.localLoaded = true
	}
	localCode := st.localCode
	st.mu.Unlock()

	query, ok := currencyParseQuery(q, localCode)
	if !ok {
		return nil
	}

	st.mu.Lock()
	if !st.loaded {
		st.rates = readCurrencyCache(currencyCachePath(l.configDir))
		if !st.rates.usable() && st.rates.checked > 0 {
			st.offline = true
		}
		st.loaded = true
	}
	now := currencyNowFn()
	if currencyFetchDue(st.rates.checked, now, 86400) && !st.busy {
		st.busy = true
		startCurrencyFetch(l, st)
	}
	busy := st.busy
	rates := st.rates
	st.mu.Unlock()

	var res calcResult
	if !rates.usable() {
		if busy {
			res = calcResult{display: "Fetching rates...", copy: ""}
		} else {
			res = calcResult{display: "Exchange rates unavailable \u2014 check your connection.", copy: ""}
		}
	} else if output, ok := rates.convert(query.amount, query.from, query.to); ok {
		res = currencyMoneyResult(output, query.to)
	} else {
		missing := query.to
		if _, ok := rates.rateFor(query.from); !ok {
			missing = query.from
		}
		res = calcResult{display: "No exchange rate for " + missing + ".", copy: ""}
	}
	return []result{{
		key:     "calc",
		section: "Calculator",
		kind:    kindCalc,
		title:   q + " = " + res.display,
		right:   "Copy Result",
		calcVal: res.copy,
	}}
}

func init() {
	registerFeature(feature{name: "currency", results: currencyFeatureResults})
}
