package main

import (
	"fmt"
	"math"
	"strconv"
	"strings"
	"unicode"
)

// calc_currency.go ports the pure currency parsing, ECB XML parsing, cache
// text format and formatting logic from C++ src/currency.h.

const currencyEcbURL = "https://www.ecb.europa.eu/stats/eurofxref/eurofxref-daily.xml"

type currencyDef struct {
	code    string
	name    string
	aliases string // '|' separated lower-case names and symbols
}

// Codes, CLDR-style names and unambiguous nouns/signs. Contested words go to
// the one people mean (`dollars` USD, `pounds` GBP, `francs` CHF, `pesos` MXN,
// `lira` TRY), as upstream's table does.
var currencyDefs = []currencyDef{
	{"EUR", "Euro", "€|eur|euro|euros"},
	{"USD", "US Dollar", "$|usd|dollar|dollars|us dollar|us dollars"},
	{"JPY", "Japanese Yen", "¥|jpy|yen|japanese yen"},
	{"GBP", "British Pound", "£|gbp|pound|pounds|sterling|british pound|british pounds|pound sterling"},
	{"CHF", "Swiss Franc", "chf|franc|francs|swiss franc|swiss francs"},
	{"AUD", "Australian Dollar", "a$|aud|australian dollar|australian dollars"},
	{"CAD", "Canadian Dollar", "c$|cad|canadian dollar|canadian dollars"},
	{"NZD", "New Zealand Dollar", "nz$|nzd|new zealand dollar|new zealand dollars"},
	{"CNY", "Chinese Yuan", "cny|yuan|renminbi|rmb|chinese yuan"},
	{"HKD", "Hong Kong Dollar", "hk$|hkd|hong kong dollar|hong kong dollars"},
	{"SGD", "Singapore Dollar", "s$|sgd|singapore dollar|singapore dollars"},
	{"INR", "Indian Rupee", "₹|inr|rupee|rupees|indian rupee|indian rupees"},
	{"KRW", "South Korean Won", "₩|krw|won|south korean won"},
	{"MXN", "Mexican Peso", "mxn|mexican peso|mexican pesos|peso|pesos"},
	{"BRL", "Brazilian Real", "r$|brl|brazilian real|brazilian reals|real|reals"},
	{"ZAR", "South African Rand", "zar|rand|south african rand"},
	{"SEK", "Swedish Krona", "sek|swedish krona|swedish kronor"},
	{"NOK", "Norwegian Krone", "nok|norwegian krone|norwegian kroner"},
	{"DKK", "Danish Krone", "dkk|danish krone|danish kroner"},
	{"PLN", "Polish Zloty", "zł|pln|zloty|zlotys|polish zloty"},
	{"CZK", "Czech Koruna", "kč|czk|czech koruna|czech korunas|koruna|korunas"},
	{"HUF", "Hungarian Forint", "huf|forint|forints"},
	{"RON", "Romanian Leu", "ron|romanian leu|romanian lei|leu|lei"},
	{"TRY", "Turkish Lira", "₺|try|turkish lira|turkish liras|lira|liras"},
	{"ILS", "Israeli New Shekel", "₪|ils|shekel|shekels|israeli shekel|israeli new shekel"},
	{"THB", "Thai Baht", "฿|thb|baht"},
	{"PHP", "Philippine Peso", "₱|php|philippine peso|philippine pesos"},
	{"IDR", "Indonesian Rupiah", "idr|rupiah|rupiahs|indonesian rupiah"},
	{"MYR", "Malaysian Ringgit", "myr|ringgit|ringgits|malaysian ringgit"},
	{"ISK", "Icelandic Krona", "isk|icelandic krona|icelandic kronur|króna|krónur|kronur"},
	{"BGN", "Bulgarian Lev", "bgn|lev|leva|bulgarian lev"},
	// Common codes outside the ECB feed: recognised so a conversion says there is no rate.
	{"RUB", "Russian Ruble", "₽|rub|ruble|rubles|russian ruble|russian rubles"},
	{"AED", "UAE Dirham", "aed|dirham|dirhams|uae dirham"},
	{"SAR", "Saudi Riyal", "sar|riyal|riyals|saudi riyal"},
	{"TWD", "New Taiwan Dollar", "ntd|twd|taiwan dollar|new taiwan dollar"},
	{"VND", "Vietnamese Dong", "₫|vnd|dong|vietnamese dong"},
	{"UAH", "Ukrainian Hryvnia", "₴|uah|hryvnia|hryvnias"},
	{"NGN", "Nigerian Naira", "₦|ngn|naira"},
	{"KES", "Kenyan Shilling", "kes|shilling|shillings"},
	{"BDT", "Bangladeshi Taka", "৳|bdt|taka"},
	{"ZMW", "Zambian Kwacha", "zmw|zambian kwacha"},
}

type currencyRate struct {
	code  string
	value float64
}

type currencyRates struct {
	date    string // ECB reference date, YYYY-MM-DD; empty until a feed lands
	checked int64  // unix time of the last fetch attempt, success or failure
	rates   []currencyRate
}

func (r currencyRates) usable() bool { return r.date != "" && len(r.rates) > 0 }

func (r currencyRates) rateFor(code string) (float64, bool) {
	if code == "EUR" {
		return 1.0, true
	}
	for _, entry := range r.rates {
		if entry.code == code && entry.value > 0 && !math.IsNaN(entry.value) && !math.IsInf(entry.value, 0) {
			return entry.value, true
		}
	}
	return 0, false
}

func (r currencyRates) convert(amount float64, from, to string) (float64, bool) {
	if math.IsNaN(amount) || math.IsInf(amount, 0) {
		return 0, false
	}
	if from == to {
		return amount, true
	}
	source, ok1 := r.rateFor(from)
	target, ok2 := r.rateFor(to)
	if !ok1 || !ok2 {
		return 0, false
	}
	output := amount / source * target
	if math.IsNaN(output) || math.IsInf(output, 0) {
		return 0, false
	}
	return output, true
}

type currencyQuery struct {
	amount   float64
	from, to string
}

func currencyBlank(c rune) bool { return calcBlank(c) }

func currencyASCIILetter(c rune) bool {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
}

func currencyASCIIDigit(c rune) bool { return c >= '0' && c <= '9' }

func currencyTrim(text string) string {
	r := []rune(text)
	a, b := 0, len(r)
	for a < b && currencyBlank(r[a]) {
		a++
	}
	for b > a && currencyBlank(r[b-1]) {
		b--
	}
	return string(r[a:b])
}

// currencyNormalize trims, collapses blanks, lowercases and drops a trailing question mark.
func currencyNormalize(text string) string {
	var out []rune
	pendingSpace := false
	for _, c := range text {
		if currencyBlank(c) {
			if len(out) > 0 {
				pendingSpace = true
			}
			continue
		}
		if pendingSpace {
			out = append(out, ' ')
			pendingSpace = false
		}
		out = append(out, unicode.ToLower(c))
	}
	if len(out) > 0 && out[len(out)-1] == '?' {
		out = out[:len(out)-1]
		for len(out) > 0 && out[len(out)-1] == ' ' {
			out = out[:len(out)-1]
		}
	}
	return string(out)
}

func currencyAliasEqual(aliases, text string) bool {
	for i := 0; i < len(aliases); {
		j := i
		for j < len(aliases) && aliases[j] != '|' {
			j++
		}
		if aliases[i:j] == text {
			return true
		}
		i = j + 1
	}
	return false
}

// currencyByText takes lower-case normalized text.
func currencyByText(text string) (currencyDef, bool) {
	if text == "" {
		return currencyDef{}, false
	}
	for _, def := range currencyDefs {
		code := strings.ToLower(def.code)
		if text == code || currencyAliasEqual(def.aliases, text) {
			return def, true
		}
	}
	return currencyDef{}, false
}

func currencyScalarAmount(text string) (float64, bool) {
	value, _, ok := unitScalar(text)
	if !ok || math.IsNaN(value) || math.IsInf(value, 0) {
		return 0, false
	}
	return value, true
}

type currencyMoney struct {
	amount    float64
	code      string
	hasAmount bool
}

// currencyPrefixMoney matches one currency alias at the start of text, followed by an amount.
func currencyPrefixMoney(text string) (currencyMoney, bool) {
	for _, def := range currencyDefs {
		for at := 0; at < len(def.aliases); {
			end := at
			for end < len(def.aliases) && def.aliases[end] != '|' {
				end++
			}
			alias := def.aliases[at:end]
			at = end + 1
			if alias == "" || len(text) < len(alias) || text[:len(alias)] != alias {
				continue
			}
			if len(text) > len(alias) {
				after := []rune(text[len(alias):])[0]
				if !currencyBlank(after) && !currencyASCIIDigit(after) && after != '(' && after != '-' && after != '+' {
					continue
				}
			}
			rest := currencyTrim(text[len(alias):])
			if rest != "" {
				if amount, ok := currencyScalarAmount(rest); ok {
					return currencyMoney{amount, def.code, true}, true
				}
			}
		}
	}
	return currencyMoney{}, false
}

// currencySuffixMoney matches one currency alias at the end of text, preceded by an amount.
func currencySuffixMoney(text string) (currencyMoney, bool) {
	for _, def := range currencyDefs {
		for at := 0; at < len(def.aliases); {
			end := at
			for end < len(def.aliases) && def.aliases[end] != '|' {
				end++
			}
			alias := def.aliases[at:end]
			at = end + 1
			if alias == "" || len(text) < len(alias) || !strings.HasSuffix(text, alias) {
				continue
			}
			before := len(text) - len(alias)
			if before > 0 {
				prev := []rune(text[:before])
				if currencyASCIILetter(prev[len(prev)-1]) {
					continue
				}
			}
			rest := currencyTrim(text[:before])
			if rest != "" {
				if amount, ok := currencyScalarAmount(rest); ok {
					return currencyMoney{amount, def.code, true}, true
				}
			}
		}
	}
	return currencyMoney{}, false
}

func currencyParseMoney(raw string, allowEmptyAmount bool) (currencyMoney, bool) {
	text := currencyNormalize(raw)
	if text == "" {
		return currencyMoney{}, false
	}
	if money, ok := currencySuffixMoney(text); ok {
		return money, true
	}
	if money, ok := currencyPrefixMoney(text); ok {
		return money, true
	}
	if allowEmptyAmount {
		if def, ok := currencyByText(text); ok {
			return currencyMoney{1, def.code, false}, true
		}
	}
	return currencyMoney{}, false
}

func currencyOnly(raw string) (string, bool) {
	text := currencyNormalize(raw)
	def, ok := currencyByText(text)
	if !ok {
		return "", false
	}
	return def.code, true
}

// currencyRegionTarget picks the other side of USD/EUR when the local currency
// equals the source, rather than returning the same amount unchanged.
func currencyRegionTarget(localCode, from string) string {
	normalized := currencyNormalize(localCode)
	local, ok := currencyByText(normalized)
	if !ok {
		return from
	}
	code := local.code
	if code != from {
		return code
	}
	if from == "USD" {
		return "EUR"
	}
	return "USD"
}

func currencyConversionFrom(left, right string) (currencyQuery, bool) {
	to, ok := currencyOnly(right)
	if !ok {
		return currencyQuery{}, false
	}
	from, ok := currencyParseMoney(left, true)
	if !ok {
		return currencyQuery{}, false
	}
	return currencyQuery{from.amount, from.code, to}, true
}

// currencyConnected handles connector words as whole tokens plus -> and → anywhere.
func currencyConnected(text string) (currencyQuery, bool) {
	runes := []rune(text)
	for at := len(runes); at > 0; at-- {
		pos, length := 0, 0
		if runes[at-1] == 0x2192 {
			pos, length = at-1, 1
		} else if at >= 2 && runes[at-2] == '-' && runes[at-1] == '>' {
			pos, length = at-2, 2
		} else {
			continue
		}
		if query, ok := currencyConversionFrom(string(runes[:pos]), string(runes[pos+length:])); ok {
			return query, true
		}
	}
	words := strings.Split(text, " ")
	filtered := words[:0]
	for _, w := range words {
		if w != "" {
			filtered = append(filtered, w)
		}
	}
	words = filtered
	for i := len(words); i > 0; i-- {
		index := i - 1
		token := words[index]
		if token != "to" && token != "in" && token != "as" && token != "into" {
			continue
		}
		left := strings.Join(words[:index], " ")
		right := strings.Join(words[index+1:], " ")
		if query, ok := currencyConversionFrom(left, right); ok {
			return query, true
		}
	}
	return currencyQuery{}, false
}

// currencyPair handles `100 usd eur`: amount required, as bare codes double as words.
func currencyPair(text string) (currencyQuery, bool) {
	for _, def := range currencyDefs {
		for at := 0; at < len(def.aliases); {
			end := at
			for end < len(def.aliases) && def.aliases[end] != '|' {
				end++
			}
			alias := def.aliases[at:end]
			at = end + 1
			if alias == "" || len(text) <= len(alias) || !strings.HasSuffix(text, alias) {
				continue
			}
			before := len(text) - len(alias)
			if text[before-1] != ' ' {
				continue
			}
			left := currencyTrim(text[:before])
			from, ok := currencyParseMoney(left, false)
			if ok && from.hasAmount {
				return currencyQuery{from.amount, from.code, def.code}, true
			}
		}
	}
	return currencyQuery{}, false
}

func currencyParseISO(raw string, y, m, d *int) bool {
	if len(raw) != 10 || raw[4] != '-' || raw[7] != '-' {
		return false
	}
	for _, i := range []int{0, 1, 2, 3, 5, 6, 8, 9} {
		if raw[i] < '0' || raw[i] > '9' {
			return false
		}
	}
	yy := int(raw[0]-'0')*1000 + int(raw[1]-'0')*100 + int(raw[2]-'0')*10 + int(raw[3]-'0')
	mm := int(raw[5]-'0')*10 + int(raw[6]-'0')
	dd := int(raw[8]-'0')*10 + int(raw[9]-'0')
	if yy < 1 || yy > 9999 || mm < 1 || mm > 12 || dd < 1 || dd > 31 {
		return false
	}
	days := [...]int{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}
	limit := days[mm-1]
	if mm == 2 && yy%4 == 0 && (yy%100 != 0 || yy%400 == 0) {
		limit = 29
	}
	if dd > limit {
		return false
	}
	if y != nil {
		*y = yy
	}
	if m != nil {
		*m = mm
	}
	if d != nil {
		*d = dd
	}
	return true
}

func currencyUpperCode(text string) string {
	var out strings.Builder
	for i := 0; i < len(text); i++ {
		c := text[i]
		if c >= 'a' && c <= 'z' {
			c = c - 'a' + 'A'
		}
		if c < 'A' || c > 'Z' {
			return ""
		}
		out.WriteByte(c)
	}
	return out.String()
}

func currencyTrimSpace(text string) string {
	text = strings.TrimLeft(text, " \t\r")
	return strings.TrimRight(text, " \t\r")
}

func currencyParseNumber(text string) (float64, bool) {
	text = currencyTrimSpace(text)
	if text == "" {
		return 0, false
	}
	value, err := strconv.ParseFloat(text, 64)
	if err != nil || math.IsNaN(value) || math.IsInf(value, 0) {
		return 0, false
	}
	return value, true
}

func currencyParseSigned(text string) (int64, bool) {
	text = currencyTrimSpace(text)
	if text == "" {
		return 0, false
	}
	value, err := strconv.ParseInt(text, 10, 64)
	if err != nil {
		return 0, false
	}
	return value, true
}

func currencyXMLAttr(attrs, key string) (string, bool) {
	pos := 0
	for pos < len(attrs) {
		idx := strings.Index(attrs[pos:], key)
		if idx < 0 {
			return "", false
		}
		p := pos + idx
		leftOK := p == 0 || attrs[p-1] == ' ' || attrs[p-1] == '\t' || attrs[p-1] == '\n' || attrs[p-1] == '\r'
		j := p + len(key)
		for j < len(attrs) && (attrs[j] == ' ' || attrs[j] == '\t' || attrs[j] == '\n' || attrs[j] == '\r') {
			j++
		}
		if !leftOK || j >= len(attrs) || attrs[j] != '=' {
			pos = p + len(key)
			continue
		}
		j++
		for j < len(attrs) && (attrs[j] == ' ' || attrs[j] == '\t' || attrs[j] == '\n' || attrs[j] == '\r') {
			j++
		}
		if j >= len(attrs) || (attrs[j] != '\'' && attrs[j] != '"') {
			pos = p + len(key)
			continue
		}
		quote := attrs[j]
		j++
		end := strings.IndexByte(attrs[j:], quote)
		if end < 0 {
			return "", false
		}
		return attrs[j : j+end], true
	}
	return "", false
}

// currencyCodeOf maps a lower-case ISO code, symbol or name to its canonical
// upper-case code.
func currencyCodeOf(name string) (string, bool) {
	def, ok := currencyByText(currencyNormalize(name))
	if !ok {
		return "", false
	}
	return def.code, true
}

// currencyParseQuery parses the calculator query, if it reads as money.
// localCode is the user's regional currency; a bare amount converts into it.
func currencyParseQuery(raw, localCode string) (currencyQuery, bool) {
	if len([]rune(raw)) > 256 {
		return currencyQuery{}, false
	}
	text := currencyNormalize(raw)
	if text == "" {
		return currencyQuery{}, false
	}
	if query, ok := currencyConnected(text); ok {
		return query, true
	}
	if query, ok := currencyPair(text); ok {
		return query, true
	}
	money, ok := currencyParseMoney(text, false)
	if !ok || !money.hasAmount {
		return currencyQuery{}, false
	}
	return currencyQuery{money.amount, money.code, currencyRegionTarget(localCode, money.code)}, true
}

func currencyAddRate(parsed []currencyRate, code string, value float64) []currencyRate {
	for i := range parsed {
		if parsed[i].code == code {
			parsed[i].value = value
			return parsed
		}
	}
	return append(parsed, currencyRate{code, value})
}

// currencyParseEcbXML parses the ECB eurofxref-daily XML.
func currencyParseEcbXML(xml string) (currencyRates, bool) {
	var result currencyRates
	var parsed []currencyRate
	sawDate := false
	pos := 0
	for {
		idx := strings.Index(xml[pos:], "<Cube")
		if idx < 0 {
			break
		}
		start := pos + idx
		endRel := strings.IndexByte(xml[start+5:], '>')
		if endRel < 0 {
			return currencyRates{}, false
		}
		attrs := xml[start+5 : start+5+endRel]
		pos = start + 5 + endRel + 1
		if timeText, ok := currencyXMLAttr(attrs, "time"); ok {
			var y, m, d int
			if !currencyParseISO(timeText, &y, &m, &d) {
				return currencyRates{}, false
			}
			if !sawDate {
				result.date = timeText
				sawDate = true
			}
		}
		currency, ok1 := currencyXMLAttr(attrs, "currency")
		rate, ok2 := currencyXMLAttr(attrs, "rate")
		if !ok1 || !ok2 {
			continue
		}
		if len(currency) != 3 {
			continue
		}
		code := currencyUpperCode(currency)
		if code == "" || code == "EUR" {
			continue
		}
		value, ok := currencyParseNumber(rate)
		if !ok || value <= 0 || math.IsNaN(value) || math.IsInf(value, 0) {
			continue
		}
		parsed = currencyAddRate(parsed, code, value)
	}
	if !sawDate || len(parsed) == 0 {
		return currencyRates{}, false
	}
	result.rates = parsed
	return result, true
}

func currencySerializeRates(rates currencyRates) string {
	var out strings.Builder
	out.WriteString("nanocast-currency 1\n")
	out.WriteString("checked " + strconv.FormatInt(rates.checked, 10) + "\n")
	if rates.date != "" {
		out.WriteString("date " + rates.date + "\n")
	}
	for _, rate := range rates.rates {
		out.WriteString(rate.code + " " + strconv.FormatFloat(rate.value, 'g', -1, 64) + "\n")
	}
	return out.String()
}

func currencyParseCache(text string) (currencyRates, bool) {
	var result currencyRates
	header := false
	lines := strings.Split(text, "\n")
	for _, line := range lines {
		if len(line) > 0 && line[len(line)-1] == '\r' {
			line = line[:len(line)-1]
		}
		if line == "" {
			continue
		}
		if !header {
			if line != "nanocast-currency 1" {
				return currencyRates{}, false
			}
			header = true
			continue
		}
		switch {
		case strings.HasPrefix(line, "checked "):
			if checked, ok := currencyParseSigned(line[8:]); ok && checked >= 0 {
				result.checked = checked
			}
		case strings.HasPrefix(line, "date "):
			dateText := line[5:]
			if currencyParseISO(dateText, nil, nil, nil) {
				result.date = dateText
			}
		case len(line) >= 5 && line[3] == ' ':
			code := currencyUpperCode(line[:3])
			if code == "" || code == "EUR" {
				continue
			}
			value, ok := currencyParseNumber(line[4:])
			if !ok || value <= 0 || math.IsNaN(value) || math.IsInf(value, 0) {
				continue
			}
			result.rates = currencyAddRate(result.rates, code, value)
		}
	}
	if !header {
		return currencyRates{}, false
	}
	if len(result.rates) == 0 {
		result.date = ""
	}
	return result, true
}

func currencyFetchDue(checked, now, intervalSeconds int64) bool {
	if checked <= 0 {
		return true
	}
	if checked > now {
		return true // clock moved back; do not wait out the skew
	}
	return now-checked >= intervalSeconds
}

// currencyFormatMoney prints two decimals, widening below a cent, matching
// upstream's CalcFormatter.currency.
func currencyFormatMoney(value float64) string {
	magnitude := math.Abs(value)
	if math.IsNaN(value) || math.IsInf(value, 0) || magnitude < 1e-9 {
		return "0.00"
	}
	if magnitude >= 0.01 {
		return fmt.Sprintf("%.2f", value)
	}
	decimals := 3 - int(math.Floor(math.Log10(magnitude)))
	if decimals < 3 {
		decimals = 3
	}
	if decimals > 15 {
		decimals = 15
	}
	text := fmt.Sprintf("%.*f", decimals, value)
	text = strings.TrimRight(text, "0")
	if strings.HasSuffix(text, ".") {
		text += "0"
	}
	return text
}

func currencyMoneyResult(value float64, code string) calcResult {
	copied := currencyFormatMoney(value) + " " + code
	return calcResult{display: calcGrouped(copied), copy: copied}
}

func currencyRateAgeDays(sourceDate, todayDate string) int {
	var sy, sm, sd, ty, tm, td int
	if !currencyParseISO(sourceDate, &sy, &sm, &sd) || !currencyParseISO(todayDate, &ty, &tm, &td) {
		return 0
	}
	difference := dateDaysFromCivil(dateYMD{ty, tm, td}) - dateDaysFromCivil(dateYMD{sy, sm, sd})
	if difference <= 0 {
		return 0
	}
	if difference > 100000 {
		difference = 100000
	}
	return int(difference)
}

func currencyNameFor(code string) string {
	for _, def := range currencyDefs {
		if def.code == code {
			return def.name
		}
	}
	return ""
}

func currencyRateNote(sourceDate string, offline bool, todayDate string) string {
	if sourceDate == "" {
		return "Currency"
	}
	if !offline {
		return "ECB rates " + sourceDate
	}
	days := currencyRateAgeDays(sourceDate, todayDate)
	age := "today"
	if days == 1 {
		age = "1 day old"
	} else if days > 1 {
		age = strconv.Itoa(days) + " days old"
	}
	return "Offline \u00b7 ECB rates " + sourceDate + " (" + age + ")"
}

// currencySettingEnabled is true unless the value is 0/off/false/no
// (blank or missing stays on).
func currencySettingEnabled(value string) bool {
	v := currencyNormalize(value)
	return !(v == "0" || v == "off" || v == "false" || v == "no")
}
