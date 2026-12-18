package main

import (
	"math"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

func TestCurrencyParity(t *testing.T) {
	expectQuery := func(q string, amount float64, from, to string, local ...string) {
		t.Helper()
		loc := "EUR"
		if len(local) > 0 {
			loc = local[0]
		}
		got, ok := currencyParseQuery(q, loc)
		if !ok {
			t.Errorf("%q -> no query, want %s to %s", q, from, to)
			return
		}
		if math.Abs(got.amount-amount) > 1e-9 || got.from != from || got.to != to {
			t.Errorf("%q -> %g %s to %s, want %g %s to %s", q, got.amount, got.from, got.to, amount, from, to)
		}
	}
	expectNone := func(q string) {
		t.Helper()
		if got, ok := currencyParseQuery(q, "EUR"); ok {
			t.Errorf("%q -> %g %s to %s, want no query", q, got.amount, got.from, got.to)
		}
	}

	xml := `<?xml version="1.0" encoding="UTF-8"?>
<gesmes:Envelope xmlns:gesmes="http://www.gesmes.org/xml/2002-08-01">
  <Cube>
    <Cube time='2026-01-15'>
      <Cube currency='USD' rate='1.25'/>
      <Cube currency='JPY' rate="150"/>
      <Cube currency='GBP' rate='0.8'/>
      <Cube currency='IDR' rate='16000'/>
      <Cube currency='BAD' rate='-1'/>
      <Cube currency='XXX' rate='nope'/>
    </Cube>
  </Cube>
</gesmes:Envelope>
`
	rates, ok := currencyParseEcbXML(xml)
	if !ok || rates.date != "2026-01-15" || len(rates.rates) != 4 {
		t.Fatalf("parseEcbXml = %+v, %v", rates, ok)
	}
	if usd, ok := rates.rateFor("USD"); !ok || math.Abs(usd-1.25) >= 1e-12 {
		t.Errorf("USD rate = %v, %v", usd, ok)
	}
	if jpy, ok := rates.rateFor("JPY"); !ok || math.Abs(jpy-150) >= 1e-12 {
		t.Errorf("JPY rate = %v, %v", jpy, ok)
	}
	if eur, ok := rates.rateFor("EUR"); !ok || eur != 1.0 {
		t.Errorf("EUR rate = %v, %v", eur, ok)
	}
	if _, ok := rates.rateFor("RUB"); ok {
		t.Error("RUB unexpectedly present")
	}
	if _, ok := currencyParseEcbXML("<Envelope><Cube/></Envelope>"); ok {
		t.Error("empty envelope parsed")
	}
	if _, ok := currencyParseEcbXML("<Cube time='2026-01-15'><Cube currency='USD' rate='0'/></Cube>"); ok {
		t.Error("zero rate parsed")
	}

	rates.checked = 1790000000
	restored, ok := currencyParseCache(currencySerializeRates(rates))
	if !ok || restored.checked != 1790000000 || restored.date != "2026-01-15" {
		t.Fatalf("cache roundtrip = %+v, %v", restored, ok)
	}
	if !restored.usable() || len(restored.rates) != 4 {
		t.Errorf("restored usable=%v rates=%d", restored.usable(), len(restored.rates))
	}
	if v, ok := restored.convert(100, "USD", "EUR"); !ok || v != 80.0 {
		t.Errorf("100 USD->EUR = %v, %v", v, ok)
	}
	if v, ok := restored.convert(100, "USD", "JPY"); !ok || v != 12000.0 {
		t.Errorf("100 USD->JPY = %v, %v", v, ok)
	}
	if v, ok := restored.convert(20, "EUR", "USD"); !ok || v != 25.0 {
		t.Errorf("20 EUR->USD = %v, %v", v, ok)
	}
	if _, ok := restored.convert(1, "RUB", "USD"); ok {
		t.Error("RUB conversion succeeded")
	}
	if _, ok := currencyParseCache("not a cache"); ok {
		t.Error("invalid cache parsed")
	}
	marker, ok := currencyParseCache("nanocast-currency 1\nchecked 123\n")
	if !ok || marker.checked != 123 || marker.usable() {
		t.Errorf("marker = %+v, %v", marker, ok)
	}

	// Query parsing: order, connectors, symbols, names, case, arithmetic and pairs.
	expectQuery("100 usd to eur", 100, "USD", "EUR")
	expectQuery("50 eur in jpy", 50, "EUR", "JPY")
	expectQuery("€20 to $", 20, "EUR", "USD")
	expectQuery("20€ to GBP", 20, "EUR", "GBP")
	expectQuery("$100 to yen", 100, "USD", "JPY")
	expectQuery("£50 in dollars", 50, "GBP", "USD")
	expectQuery("100 DOLLARS TO EUROS", 100, "USD", "EUR")
	expectQuery("100 dollars to yen", 100, "USD", "JPY")
	expectQuery("1 euro to dollars", 1, "EUR", "USD")
	expectQuery("2*50 usd to eur", 100, "USD", "EUR")
	expectQuery("-5 pounds to euros", -5, "GBP", "EUR")
	expectQuery("100 usd -> eur", 100, "USD", "EUR")
	expectQuery("100 usd → eur", 100, "USD", "EUR")
	expectQuery("100 usd eur", 100, "USD", "EUR")
	expectQuery("usd to eur", 1, "USD", "EUR")
	expectQuery("100 Canadian dollars to usd", 100, "CAD", "USD")
	expectQuery("100 € to £", 100, "EUR", "GBP")
	expectQuery("100 usd to eur?", 100, "USD", "EUR")

	// Bare amount goes to the user's regional currency, swapping on a same-currency match.
	expectQuery("100 usd", 100, "USD", "EUR", "EUR")
	expectQuery("100 usd", 100, "USD", "GBP", "GBP")
	expectQuery("1 usd", 1, "USD", "EUR", "USD")
	expectQuery("1 eur", 1, "EUR", "USD", "EUR")
	expectQuery("100 usd", 100, "USD", "USD", "ZZZ")
	expectQuery("€20", 20, "EUR", "USD", "EUR")

	// Searches, unit queries and malformed amounts stay silent.
	expectNone("usd")
	expectNone("try all")
	expectNone("code")
	expectNone("42")
	expectNone("100 usd to nonsense")
	expectNone("100 usd to kg")
	expectNone("10 km to mi")
	expectNone("100 xofx to eur")
	expectNone("100 usd to")
	expectNone("100 usd to eur extra")

	// Conversion output: 2 decimals, widening below a cent, grouping in display only.
	result := currencyMoneyResult(12000, "JPY")
	if result.display != "12,000.00 JPY" || result.copy != "12000.00 JPY" {
		t.Errorf("moneyResult = %+v", result)
	}
	small := currencyMoneyResult(0.00005539, "USD")
	if small.display != "0.00005539 USD" || small.copy != "0.00005539 USD" {
		t.Errorf("small moneyResult = %+v", small)
	}
	expectMoney := func(value float64, want string) {
		t.Helper()
		if got := currencyFormatMoney(value); got != want {
			t.Errorf("formatMoney(%g) = %q, want %q", value, got, want)
		}
	}
	expectMoney(100, "100.00")
	expectMoney(-5.82, "-5.82")
	expectMoney(0.005, "0.005")
	expectMoney(0.0000000000001, "0.00")
	expectMoney(math.Copysign(0, -1), "0.00")

	// At most once a day: 24h since the last attempt, clock skew retries.
	if !currencyFetchDue(0, 1000, 86400) {
		t.Error("fetchDue(0) = false")
	}
	if currencyFetchDue(1000, 1000+86400-1, 86400) {
		t.Error("fetchDue before day = true")
	}
	if !currencyFetchDue(1000, 1000+86400, 86400) {
		t.Error("fetchDue at day = false")
	}
	if !currencyFetchDue(2000, 1000, 86400) {
		t.Error("fetchDue clock skew = false")
	}

	// Notes carry the ECB date; offline notes say the age.
	if got := currencyRateNote("2026-01-15", false, "2026-01-15"); got != "ECB rates 2026-01-15" {
		t.Errorf("rateNote online = %q", got)
	}
	if got := currencyRateNote("2026-01-15", true, "2026-01-15"); got != "Offline \u00b7 ECB rates 2026-01-15 (today)" {
		t.Errorf("rateNote today = %q", got)
	}
	if got := currencyRateNote("2026-01-14", true, "2026-01-15"); got != "Offline \u00b7 ECB rates 2026-01-14 (1 day old)" {
		t.Errorf("rateNote 1 day = %q", got)
	}
	if got := currencyRateNote("2026-01-12", true, "2026-01-15"); got != "Offline \u00b7 ECB rates 2026-01-12 (3 days old)" {
		t.Errorf("rateNote 3 days = %q", got)
	}
	if got := currencyRateAgeDays("2026-02-28", "2026-03-01"); got != 1 {
		t.Errorf("ageDays non-leap = %d", got)
	}
	if got := currencyRateAgeDays("2024-02-28", "2024-03-01"); got != 2 {
		t.Errorf("ageDays leap = %d", got)
	}

	// [Calculator] currency defaults on, explicit off values turn it off.
	if !currencySettingEnabled("") || !currencySettingEnabled("1") || !currencySettingEnabled("on") {
		t.Error("currency setting should default on")
	}
	for _, off := range []string{"0", " off ", "FALSE", "no"} {
		if currencySettingEnabled(off) {
			t.Errorf("currency setting %q should be off", off)
		}
	}
}

func TestCurrencyFeatureAndCache(t *testing.T) {
	savedFetch, savedNow := currencyFetchFn, currencyNowFn
	defer func() { currencyFetchFn, currencyNowFn = savedFetch, savedNow }()
	currencyNowFn = func() int64 { return 1790000000 }
	currencyFetchFn = func() (currencyRates, bool) {
		t.Error("unexpected network fetch")
		return currencyRates{}, false
	}

	dir := t.TempDir()
	cache := `nanocast-currency 1
checked 1790000000
date 2026-01-15
USD 1.25
JPY 150
`
	if err := os.WriteFile(filepath.Join(dir, "currency-rates.txt"), []byte(cache), 0o644); err != nil {
		t.Fatal(err)
	}
	l := newLauncherWith(dir)
	l.apps.Set(installed())
	l.query.Set("100 usd to eur")
	rs := l.filterResults()
	if len(rs) == 0 || rs[0].kind != kindCalc || rs[0].section != "Calculator" {
		t.Fatalf("currency results = %+v", rs)
	}
	if rs[0].calcVal != "80.00 EUR" || !strings.Contains(rs[0].title, "80.00 EUR") ||
		rs[0].calcUnit != "Euro" || rs[0].calcNote != "ECB rates 2026-01-15" {
		t.Errorf("currency row = %+v", rs[0])
	}

	// [Calculator] currency=0 turns currency answers off.
	if err := setSetting("Calculator", "currency", "0"); err != nil {
		t.Fatal(err)
	}
	l.query.Set("100 usd to eur")
	for _, r := range l.filterResults() {
		if r.kind == kindCalc && strings.Contains(r.title, "EUR") {
			t.Errorf("currency answer shown while disabled: %+v", r)
		}
	}

	// A checked-only marker with a recent attempt reports unavailable offline.
	dir2 := t.TempDir()
	if err := os.WriteFile(filepath.Join(dir2, "currency-rates.txt"),
		[]byte("nanocast-currency 1\nchecked 1790000000\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	l2 := newLauncherWith(dir2)
	l2.apps.Set(installed())
	l2.query.Set("100 usd to eur")
	rs2 := l2.filterResults()
	if len(rs2) == 0 || !strings.Contains(rs2[0].title, "unavailable") || rs2[0].calcVal != "" {
		t.Errorf("unavailable row = %+v", rs2)
	}

	// A background fetch shows "Fetching rates..." first, then applies the
	// parsed feed, writes the cache and answers on the next filter.
	dir3 := t.TempDir()
	fetchStarted := make(chan struct{}, 1)
	release := make(chan struct{})
	currencyFetchFn = func() (currencyRates, bool) {
		fetchStarted <- struct{}{}
		<-release
		return currencyRates{date: "2026-01-16", rates: []currencyRate{{"USD", 1.5}, {"GBP", 0.75}}}, true
	}
	l3 := newLauncherWith(dir3)
	l3.apps.Set(installed())
	l3.query.Set("100 usd to eur")
	rs3 := l3.filterResults()
	if len(rs3) == 0 || !strings.Contains(rs3[0].title, "Fetching rates...") || rs3[0].calcVal != "" {
		t.Fatalf("fetching row = %+v", rs3)
	}
	<-fetchStarted
	close(release)
	st3 := currencyStateFor(dir3)
	deadline := time.Now().Add(2 * time.Second)
	for {
		st3.mu.Lock()
		busy := st3.busy
		st3.mu.Unlock()
		if !busy {
			break
		}
		if time.Now().After(deadline) {
			t.Fatal("fetch state stayed busy")
		}
		time.Sleep(time.Millisecond)
	}
	rs3 = l3.filterResults()
	if len(rs3) == 0 || rs3[0].calcVal != "66.67 EUR" {
		t.Errorf("fetched row = %+v", rs3)
	}
	cacheBytes, err := os.ReadFile(filepath.Join(dir3, "currency-rates.txt"))
	if err != nil || !strings.Contains(string(cacheBytes), "date 2026-01-16") {
		t.Errorf("cache file = %q, %v", cacheBytes, err)
	}
}
