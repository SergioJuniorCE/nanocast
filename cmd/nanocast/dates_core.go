package main

import (
	"fmt"
	"math"
	"strconv"
	"strings"
	"unicode"
)

// dates_core.go ports the date arithmetic, holidays, durations, clocks,
// timestamp parsing and formatting core of C++ src/dates.h.

type dateYMD struct {
	y, m, d int
}

func (a dateYMD) equals(b dateYMD) bool { return a.y == b.y && a.m == b.m && a.d == b.d }
func (a dateYMD) less(b dateYMD) bool {
	if a.y != b.y {
		return a.y < b.y
	}
	if a.m != b.m {
		return a.m < b.m
	}
	return a.d < b.d
}
func (a dateYMD) lessEqual(b dateYMD) bool { return !b.less(a) }
func (a dateYMD) greater(b dateYMD) bool   { return b.less(a) }

type dateCivil struct {
	year, month, day, hour, minute, second int
}

func dateOfCivil(c dateCivil) dateYMD { return dateYMD{c.year, c.month, c.day} }
func dateCivilAt(d dateYMD, hour, minute, second int) dateCivil {
	return dateCivil{d.y, d.m, d.d, hour, minute, second}
}
func (a dateCivil) equals(b dateCivil) bool {
	return a.year == b.year && a.month == b.month && a.day == b.day &&
		a.hour == b.hour && a.minute == b.minute && a.second == b.second
}

type dateZoneRef struct {
	key   string // Windows time zone key, "UTC" or canonical "UTC+HH:MM"
	label string // city name as Tinycast shows it
}

type dateTimeZones interface {
	home() dateZoneRef
	toLocal(utcSeconds float64, zone dateZoneRef) (dateCivil, bool)
	fromLocal(local dateCivil, zone dateZoneRef) (float64, bool)
	offsetSeconds(utcSeconds float64, zone dateZoneRef) int
}

type dateContext struct {
	now    float64
	zones  dateTimeZones
	locale string // empty: the user's locale
}

func dateLeapYear(y int) bool { return y%4 == 0 && (y%100 != 0 || y%400 == 0) }

func dateDaysInMonth(y, m int) int {
	days := [...]int{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}
	if m == 2 && dateLeapYear(y) {
		return 29
	}
	if m < 1 || m > 12 {
		return 0
	}
	return days[m-1]
}

func dateValid(d dateYMD) bool {
	return d.y >= 1 && d.y <= 9999 && d.m >= 1 && d.m <= 12 && d.d >= 1 && d.d <= dateDaysInMonth(d.y, d.m)
}

func dateMake(y, m, d int) (dateYMD, bool) {
	candidate := dateYMD{y, m, d}
	if !dateValid(candidate) {
		return dateYMD{}, false
	}
	return candidate, true
}

// Howard Hinnant's civil date algorithms: days relative to 1970-01-01, proleptic Gregorian.
func dateDaysFromCivil(d dateYMD) int64 {
	y, m, day := d.y, d.m, d.d
	if m <= 2 {
		y--
	}
	era := y / 400
	if y < 0 {
		era = (y - 399) / 400
	}
	yoe := y - era*400
	mAdj := m - 3
	if m <= 2 {
		mAdj = m + 9
	}
	doy := (153*mAdj+2)/5 + day - 1
	doe := yoe*365 + yoe/4 - yoe/100 + doy
	return int64(era)*146097 + int64(doe) - 719468
}

func dateCivilFromDays(z int64) dateYMD {
	z += 719468
	era := z / 146097
	if z < 0 {
		era = (z - 146096) / 146097
	}
	doe := int(z - era*146097)
	yoe := (doe - doe/1460 + doe/36524 - doe/146096) / 365
	y := yoe + int(era)*400
	doy := doe - (365*yoe + yoe/4 - yoe/100)
	mp := (5*doy + 2) / 153
	d := doy - (153*mp+2)/5 + 1
	m := mp - 9
	if mp < 10 {
		m = mp + 3
	}
	if m <= 2 {
		y++
	}
	return dateYMD{y, m, d}
}

func dateAddDays(d dateYMD, n int64) (dateYMD, bool) {
	if !dateValid(d) {
		return dateYMD{}, false
	}
	base := dateDaysFromCivil(d)
	if n > 0 && base > math.MaxInt64-n {
		return dateYMD{}, false
	}
	if n < 0 && base < math.MinInt64-n {
		return dateYMD{}, false
	}
	result := dateCivilFromDays(base + n)
	if result.y < 1 || result.y > 9999 {
		return dateYMD{}, false
	}
	return result, true
}

func dateAddMonths(d dateYMD, n int64) (dateYMD, bool) {
	if !dateValid(d) || n < -100000000 || n > 100000000 {
		return dateYMD{}, false
	}
	month := int64(d.y)*12 + int64(d.m-1) + n
	y := month / 12
	m := month % 12
	if m < 0 {
		m += 12
		y--
	}
	if y < 1 || y > 9999 {
		return dateYMD{}, false
	}
	ny, nm := int(y), int(m)+1
	nd := d.d
	if lim := dateDaysInMonth(ny, nm); nd > lim {
		nd = lim
	}
	return dateYMD{ny, nm, nd}, true
}

func dateAddYears(d dateYMD, n int64) (dateYMD, bool) {
	if !dateValid(d) || n < -100000 || n > 100000 {
		return dateYMD{}, false
	}
	y := int64(d.y) + n
	if y < 1 || y > 9999 {
		return dateYMD{}, false
	}
	nd := d.d
	if lim := dateDaysInMonth(int(y), d.m); nd > lim {
		nd = lim
	}
	return dateYMD{int(y), d.m, nd}, true
}

// Sunday = 1 through Saturday = 7.
func dateWeekday(d dateYMD) int {
	days := dateDaysFromCivil(d)
	w := int((days + 4) % 7)
	if w < 0 {
		w += 7
	}
	return w + 1
}

func dateIsWeekend(d dateYMD) bool {
	w := dateWeekday(d)
	return w == 1 || w == 7
}

func dateDayOfYear(d dateYMD) int {
	return int(dateDaysFromCivil(d)-dateDaysFromCivil(dateYMD{d.y, 1, 1})) + 1
}

// Weeks start on Sunday and week 1 contains January 1.
func dateWeekOfYear(d dateYMD) int {
	jan1 := dateWeekday(dateYMD{d.y, 1, 1})
	return (dateDayOfYear(d)-1+(jan1-1))/7 + 1
}

func dateWeeksInYear(y int) int { return dateWeekOfYear(dateYMD{y, 12, 31}) }

func dateWeekStart(d dateYMD) dateYMD {
	offset := dateWeekday(d) - 1
	if shifted, ok := dateAddDays(d, int64(-offset)); ok {
		return shifted
	}
	return d
}

func dateBlank(c rune) bool {
	return c == ' ' || (c >= 9 && c <= 13) || c == 0xA0 || (c >= 0x2000 && c <= 0x200A) ||
		c == 0x202F || c == 0x205F || c == 0x3000
}

func dateEpochFromCivil(c dateCivil) float64 {
	return float64(dateDaysFromCivil(dateYMD{c.year, c.month, c.day}))*86400 +
		float64(c.hour*3600+c.minute*60+c.second)
}

func dateCivilFromEpoch(seconds float64) (dateCivil, bool) {
	if math.IsNaN(seconds) || math.IsInf(seconds, 0) || math.Abs(seconds) > 4.0e11 {
		return dateCivil{}, false
	}
	total := int64(math.Floor(seconds))
	days := total / 86400
	rem := total % 86400
	if rem < 0 {
		rem += 86400
		days--
	}
	d := dateCivilFromDays(days)
	if d.y < 1 || d.y > 9999 {
		return dateCivil{}, false
	}
	return dateCivil{
		year: d.y, month: d.m, day: d.d,
		hour:   int(rem / 3600),
		minute: int((rem % 3600) / 60),
		second: int(rem % 60),
	}, true
}

func dateClockSeconds(c dateCivil) int64 {
	return int64(c.hour)*3600 + int64(c.minute)*60 + int64(c.second)
}

func dateFoldChar(c rune) rune {
	if c >= 'A' && c <= 'Z' {
		return c - 'A' + 'a'
	}
	switch c {
	case 0x00E0, 0x00E1, 0x00E2, 0x00E3, 0x00E4, 0x00E5, 0x0101, 0x0103, 0x0105:
		return 'a'
	case 0x00E7, 0x0107, 0x0109, 0x010B, 0x010D:
		return 'c'
	case 0x010F, 0x0111:
		return 'd'
	case 0x00E8, 0x00E9, 0x00EA, 0x00EB, 0x0113, 0x0115, 0x0117, 0x0119, 0x011B:
		return 'e'
	case 0x011F, 0x0123:
		return 'g'
	case 0x00EC, 0x00ED, 0x00EE, 0x00EF, 0x0129, 0x012B, 0x012D, 0x012F, 0x0131:
		return 'i'
	case 0x0142, 0x013A, 0x013C, 0x013E:
		return 'l'
	case 0x00F1, 0x0144, 0x0146, 0x0148:
		return 'n'
	case 0x00F2, 0x00F3, 0x00F4, 0x00F5, 0x00F6, 0x00F8, 0x014D, 0x014F, 0x0151:
		return 'o'
	case 0x0155, 0x0157, 0x0159:
		return 'r'
	case 0x015B, 0x015D, 0x015F, 0x0161:
		return 's'
	case 0x0163, 0x0165, 0x0167:
		return 't'
	case 0x00F9, 0x00FA, 0x00FB, 0x00FC, 0x0169, 0x016B, 0x016D, 0x016F, 0x0171, 0x0173:
		return 'u'
	case 0x00FD, 0x00FF, 0x0177:
		return 'y'
	case 0x017A, 0x017C, 0x017E:
		return 'z'
	case 0x00DF:
		return 's'
	}
	return c
}

func dateFoldLower(s string) string {
	var out strings.Builder
	for _, c := range s {
		out.WriteRune(dateFoldChar(unicode.ToLower(c)))
	}
	return out.String()
}

func dateTrim(s string) string {
	r := []rune(s)
	a, b := 0, len(r)
	for a < b && dateBlank(r[a]) {
		a++
	}
	for b > a && dateBlank(r[b-1]) {
		b--
	}
	return string(r[a:b])
}

func dateTrimRunes(r []rune) []rune {
	a, b := 0, len(r)
	for a < b && dateBlank(r[a]) {
		a++
	}
	for b > a && dateBlank(r[b-1]) {
		b--
	}
	return r[a:b]
}

func dateWordsOf(s string) []string {
	var out []string
	r := []rune(s)
	i := 0
	for i < len(r) {
		for i < len(r) && dateBlank(r[i]) {
			i++
		}
		start := i
		for i < len(r) && !dateBlank(r[i]) {
			i++
		}
		if i > start {
			out = append(out, string(r[start:i]))
		}
	}
	return out
}

func dateJoinWordsRange(words []string, from, to int, sep string) string {
	return strings.Join(words[from:to], sep)
}

func dateJoinWords(words []string, sep string) string { return strings.Join(words, sep) }

// --- Holidays ---

type dateHolidayKind int

const (
	dateHolidayFixed dateHolidayKind = iota
	dateHolidayEaster
	dateHolidayOrthodoxEaster
)

type dateHolidayDef struct {
	name       string
	kind       dateHolidayKind
	month, day int
	offset     int
}

var dateHolidays = []dateHolidayDef{
	{"christmas", dateHolidayFixed, 12, 25, 0},
	{"christmas day", dateHolidayFixed, 12, 25, 0},
	{"xmas", dateHolidayFixed, 12, 25, 0},
	{"christmas eve", dateHolidayFixed, 12, 24, 0},
	{"boxing day", dateHolidayFixed, 12, 26, 0},
	{"new year", dateHolidayFixed, 1, 1, 0},
	{"new years", dateHolidayFixed, 1, 1, 0},
	{"new years day", dateHolidayFixed, 1, 1, 0},
	{"new years eve", dateHolidayFixed, 12, 31, 0},
	{"nye", dateHolidayFixed, 12, 31, 0},
	{"halloween", dateHolidayFixed, 10, 31, 0},
	{"valentines", dateHolidayFixed, 2, 14, 0},
	{"valentines day", dateHolidayFixed, 2, 14, 0},
	{"valentine", dateHolidayFixed, 2, 14, 0},
	{"valentine day", dateHolidayFixed, 2, 14, 0},
	{"orthodox christmas", dateHolidayFixed, 1, 7, 0},
	{"orthodox christmas day", dateHolidayFixed, 1, 7, 0},
	{"easter", dateHolidayEaster, 0, 0, 0},
	{"easter sunday", dateHolidayEaster, 0, 0, 0},
	{"good friday", dateHolidayEaster, 0, 0, -2},
	{"holy friday", dateHolidayEaster, 0, 0, -2},
	{"holy saturday", dateHolidayEaster, 0, 0, -1},
	{"easter saturday", dateHolidayEaster, 0, 0, -1},
	{"easter eve", dateHolidayEaster, 0, 0, -1},
	{"easter monday", dateHolidayEaster, 0, 0, 1},
	{"orthodox easter", dateHolidayOrthodoxEaster, 0, 0, 0},
	{"orthodox easter sunday", dateHolidayOrthodoxEaster, 0, 0, 0},
	{"orthodox pascha", dateHolidayOrthodoxEaster, 0, 0, 0},
	{"orthodox good friday", dateHolidayOrthodoxEaster, 0, 0, -2},
	{"christmas eve day", dateHolidayFixed, 12, 24, 0},
}

func dateFindHoliday(name string) (dateHolidayDef, bool) {
	for _, h := range dateHolidays {
		if name == h.name {
			return h, true
		}
	}
	return dateHolidayDef{}, false
}

func dateGregorianEaster(year int) (month, day int) {
	a := year % 19
	b := year / 100
	c := year % 100
	d := b / 4
	e := b % 4
	g := (b - (b+8)/25 + 1) / 3
	h := (19*a + b - d - g + 15) % 30
	i := c / 4
	k := c % 4
	l := (32 + 2*e + 2*i - h - k) % 7
	m := (a + 11*h + 22*l) / 451
	f := h + l - 7*m + 114
	return f / 31, f%31 + 1
}

func dateJulianEaster(year int) (month, day int) {
	a := year % 4
	b := year % 7
	c := year % 19
	d := (19*c + 15) % 30
	e := (2*a + 4*b - d + 34) % 7
	f := d + e + 114
	return f / 31, f%31 + 1
}

func dateHolidayDate(name string, year int) (dateYMD, bool) {
	h, ok := dateFindHoliday(name)
	if !ok || year < 1583 || year > 9999 {
		return dateYMD{}, false
	}
	if h.kind == dateHolidayFixed {
		return dateMake(year, h.month, h.day)
	}
	var month, day, shift int
	if h.kind == dateHolidayEaster {
		month, day = dateGregorianEaster(year)
		shift = h.offset
	} else {
		month, day = dateJulianEaster(year)
		shift = year/100 - year/400 - 2 + h.offset
	}
	d, ok := dateMake(year, month, day)
	if !ok {
		return dateYMD{}, false
	}
	return dateAddDays(d, int64(shift))
}

func dateIsHolidaySignalWord(word string) bool {
	switch word {
	case "christmas", "xmas", "boxing", "nye", "halloween",
		"valentines", "valentine", "orthodox", "easter", "pascha":
		return true
	}
	return false
}

// --- Month, weekday and atom helpers ---

func dateMonthByName(w string) int {
	switch w {
	case "january", "jan":
		return 1
	case "february", "feb":
		return 2
	case "march", "mar":
		return 3
	case "april", "apr":
		return 4
	case "may":
		return 5
	case "june", "jun":
		return 6
	case "july", "jul":
		return 7
	case "august", "aug":
		return 8
	case "september", "sep", "sept":
		return 9
	case "october", "oct":
		return 10
	case "november", "nov":
		return 11
	case "december", "dec":
		return 12
	}
	return 0
}

func dateWeekdayByName(w string) int {
	switch w {
	case "sunday", "sun":
		return 1
	case "monday", "mon":
		return 2
	case "tuesday", "tue", "tues":
		return 3
	case "wednesday", "wed":
		return 4
	case "thursday", "thu", "thurs":
		return 5
	case "friday", "fri":
		return 6
	case "saturday", "sat":
		return 7
	}
	return 0
}

func dateBusinessDayPhrase(name string) bool {
	switch name {
	case "businessday", "businessdays", "workday", "workdays", "workingday", "workingdays", "weekday", "weekdays":
		return true
	}
	return false
}

func dateAllDigits(s string) bool {
	if s == "" {
		return false
	}
	for _, c := range s {
		if c < '0' || c > '9' {
			return false
		}
	}
	return true
}

// dateAtomize splits into letter runs and number runs; ":", "/", "-", "."
// stay inside a number run.
func dateAtomize(text string) []string {
	var atoms []string
	var current []rune
	currentIsNumber := false
	flush := func() {
		if len(current) > 0 {
			atoms = append(atoms, string(current))
		}
		current = current[:0]
	}
	for _, ch := range text {
		if dateBlank(ch) {
			flush()
			continue
		}
		isNumeric := (ch >= '0' && ch <= '9') || ch == ':' || ch == '/' || ch == '-' || ch == '.'
		isLetter := unicode.IsLetter(ch)
		if len(current) == 0 {
			current = append(current, ch)
			currentIsNumber = isNumeric && !isLetter
		} else if isLetter && currentIsNumber {
			flush()
			current = append(current, ch)
			currentIsNumber = false
		} else if isNumeric && !isLetter && !currentIsNumber {
			flush()
			current = append(current, ch)
			currentIsNumber = true
		} else {
			current = append(current, ch)
		}
	}
	flush()
	var folded []string
	for index, atom := range atoms {
		var next string
		hasNext := index+1 < len(atoms)
		if hasNext {
			next = atoms[index+1]
		}
		afterDay := len(folded) > 0 && dateAllDigits(folded[len(folded)-1])
		if afterDay && (atom == "st" || atom == "nd" || atom == "rd" || atom == "th") {
			continue
		}
		if afterDay && atom == "of" && hasNext && dateMonthByName(next) != 0 {
			continue
		}
		if atom == "the" && hasNext && len(next) > 0 && next[0] >= '0' && next[0] <= '9' {
			continue
		}
		folded = append(folded, atom)
	}
	return folded
}

func dateOrdinalDay(atom string) int {
	text := strings.TrimSuffix(atom, ".")
	if v, ok := datesParseIntFull(text); ok && v >= 0 {
		return v
	}
	return -1
}

func dateIsDottedDate(atoms []string) bool {
	if len(atoms) != 1 {
		return false
	}
	parts := strings.Split(atoms[0], ".")
	if len(parts) != 3 {
		return false
	}
	if len(parts[2]) != 2 && len(parts[2]) != 4 {
		return false
	}
	for _, p := range parts {
		if _, ok := datesParseIntFull(p); !ok {
			return false
		}
	}
	return true
}

// --- Durations ---

type dateDurKind int

const (
	dateDurSeconds dateDurKind = iota
	dateDurDays
	dateDurMonths
	dateDurYears
	dateDurBusinessDays
)

type dateDur struct {
	count int
	kind  dateDurKind
}

func (d dateDur) subDay() bool { return d.kind == dateDurSeconds }

func datesParseDoubleFull(s string) (float64, bool) {
	if s == "" {
		return 0, false
	}
	out, err := strconv.ParseFloat(s, 64)
	if err != nil || math.IsNaN(out) || math.IsInf(out, 0) {
		return 0, false
	}
	return out, true
}

func datesParseIntFull(s string) (int, bool) {
	if s == "" {
		return 0, false
	}
	i := 0
	neg := false
	if s[0] == '-' || s[0] == '+' {
		neg = s[0] == '-'
		i = 1
	}
	if i >= len(s) {
		return 0, false
	}
	var v int64
	for ; i < len(s); i++ {
		if s[i] < '0' || s[i] > '9' {
			return 0, false
		}
		v = v*10 + int64(s[i]-'0')
		if v > 1000000000000 {
			return 0, false
		}
	}
	if neg {
		v = -v
	}
	if v < math.MinInt32 || v > math.MaxInt32 {
		return 0, false
	}
	return int(v), true
}

func dateParseDurations(phrase string) ([]dateDur, bool) {
	atoms := dateAtomize(phrase)
	var durations []dateDur
	index := 0
	for index+1 < len(atoms) {
		amount, ok := datesParseDoubleFull(atoms[index])
		if !ok {
			return nil, false
		}
		name := atoms[index+1]
		index += 2
		if index < len(atoms) && dateBusinessDayPhrase(name+atoms[index]) {
			name += atoms[index]
			index++
		}
		var d dateDur
		if dateBusinessDayPhrase(name) {
			d.kind = dateDurBusinessDays
			if amount != math.Trunc(amount) || amount < -100000000 || amount > 100000000 {
				return nil, false
			}
			d.count = int(amount)
		} else if name == "mo" || name == "month" || name == "months" || name == "yr" || name == "year" || name == "years" {
			if amount != math.Trunc(amount) || amount < -100000000 || amount > 100000000 {
				return nil, false
			}
			if strings.HasPrefix(name, "mo") {
				d.kind = dateDurMonths
			} else {
				d.kind = dateDurYears
			}
			d.count = int(amount)
			if d.count == math.MinInt32 {
				return nil, false
			}
		} else {
			seconds := 0.0
			subDay := false
			switch name {
			case "s", "sec", "secs", "second", "seconds":
				seconds, subDay = 1, true
			case "min", "mins", "minute", "minutes":
				seconds, subDay = 60, true
			case "h", "hr", "hrs", "hour", "hours":
				seconds, subDay = 3600, true
			case "d", "day", "days":
				seconds = 86400
			case "wk", "week", "weeks":
				seconds = 604800
			default:
				return nil, false
			}
			var count float64
			if subDay {
				count = amount * seconds
			} else {
				count = amount * (seconds / 86400.0)
			}
			if math.IsNaN(count) || math.IsInf(count, 0) || count != math.Trunc(count) ||
				count < -100000000 || count > 100000000 {
				return nil, false
			}
			if subDay {
				d.kind = dateDurSeconds
			} else {
				d.kind = dateDurDays
			}
			d.count = int(count)
			if d.count == math.MinInt32 {
				return nil, false
			}
		}
		durations = append(durations, d)
	}
	if index != len(atoms) || len(durations) == 0 {
		return nil, false
	}
	return durations, true
}

func dateAddBusinessDays(count int, date dateYMD) (dateYMD, bool) {
	if count < -10000 || count > 10000 {
		return dateYMD{}, false
	}
	step := int64(1)
	if count < 0 {
		step = -1
	}
	remaining := count
	if remaining < 0 {
		remaining = -remaining
	}
	cursor := date
	for remaining > 0 && dateIsWeekend(cursor) {
		next, ok := dateAddDays(cursor, step)
		if !ok {
			return dateYMD{}, false
		}
		cursor = next
		if !dateIsWeekend(cursor) {
			remaining--
		}
	}
	jumped, ok := dateAddDays(cursor, int64(remaining/5)*7*step)
	if !ok {
		return dateYMD{}, false
	}
	cursor = jumped
	remaining %= 5
	for remaining > 0 {
		next, ok := dateAddDays(cursor, step)
		if !ok {
			return dateYMD{}, false
		}
		cursor = next
		if !dateIsWeekend(cursor) {
			remaining--
		}
	}
	return cursor, true
}

func dateBusinessDaysBetween(start, end dateYMD) (int, bool) {
	first, last := start, end
	flipped := false
	if end.less(start) {
		first, last = end, start
		flipped = true
	}
	if !dateValid(first) || !dateValid(last) {
		return 0, false
	}
	length := dateDaysFromCivil(last) - dateDaysFromCivil(first)
	if length > 10000 {
		return 0, false
	}
	cursor, ok := dateAddDays(first, length/7*7)
	if !ok {
		return 0, false
	}
	count := int(length/7) * 5
	for i := 0; i < int(length%7); i++ {
		if !dateIsWeekend(cursor) {
			count++
		}
		next, ok := dateAddDays(cursor, 1)
		if !ok {
			return 0, false
		}
		cursor = next
	}
	if flipped {
		return -count, true
	}
	if start.equals(end) {
		return count, true
	}
	// C++ returns start <= end ? count : -count; equality is handled above.
	if !start.lessEqual(end) {
		return -count, true
	}
	return count, true
}

type dateMoment struct {
	utc     float64
	hasTime bool
}

type dateBias int

const (
	dateBiasFuture dateBias = iota
	dateBiasPast
	dateBiasNearest
)

func dateLocalOf(zones dateTimeZones, utc float64, zone dateZoneRef) (dateCivil, bool) {
	return zones.toLocal(utc, zone)
}

func dateMomentAt(zones dateTimeZones, d dateYMD, hasTime bool, zone dateZoneRef, hour, minute, second int) (dateMoment, bool) {
	utc, ok := zones.fromLocal(dateCivilAt(d, hour, minute, second), zone)
	if !ok {
		return dateMoment{}, false
	}
	return dateMoment{utc, hasTime}, true
}

func dateMomentAtCivil(zones dateTimeZones, c dateCivil, hasTime bool, zone dateZoneRef) (dateMoment, bool) {
	utc, ok := zones.fromLocal(c, zone)
	if !ok {
		return dateMoment{}, false
	}
	return dateMoment{utc, hasTime}, true
}

func dateMomentInRange(zones dateTimeZones, utc float64, zone dateZoneRef) bool {
	c, ok := zones.toLocal(utc, zone)
	return ok && c.year >= 1 && c.year <= 9999
}

func dateShiftMoment(zones dateTimeZones, base dateMoment, durations []dateDur, sign int, zone dateZoneRef) (dateMoment, bool) {
	result := base
	for _, duration := range durations {
		signedCount := duration.count
		if sign < 0 {
			signedCount = -duration.count
		}
		if duration.kind == dateDurSeconds {
			result.utc += float64(signedCount)
			result.hasTime = true
		} else {
			local, ok := zones.toLocal(result.utc, zone)
			if !ok {
				return dateMoment{}, false
			}
			date := dateOfCivil(local)
			var shifted dateYMD
			var okShift bool
			switch duration.kind {
			case dateDurBusinessDays:
				shifted, okShift = dateAddBusinessDays(signedCount, date)
			case dateDurDays:
				shifted, okShift = dateAddDays(date, int64(signedCount))
			case dateDurMonths:
				shifted, okShift = dateAddMonths(date, int64(signedCount))
			default:
				shifted, okShift = dateAddYears(date, int64(signedCount))
			}
			if !okShift {
				return dateMoment{}, false
			}
			c := dateCivilAt(shifted, local.hour, local.minute, local.second)
			utc, ok := zones.fromLocal(c, zone)
			if !ok {
				return dateMoment{}, false
			}
			result.utc = utc
			result.hasTime = result.hasTime || duration.subDay()
		}
		if !dateMomentInRange(zones, result.utc, zone) {
			return dateMoment{}, false
		}
	}
	return result, true
}

// --- Clocks and small parsers ---

func datesParseClockAtom(atom string) (int, int, bool) {
	if strings.Contains(atom, ":") {
		parts := strings.Split(atom, ":")
		if len(parts) != 2 {
			return 0, 0, false
		}
		hour, ok1 := datesParseIntFull(parts[0])
		minute, ok2 := datesParseIntFull(parts[1])
		if !ok1 || !ok2 || minute < 0 || minute > 59 {
			return 0, 0, false
		}
		return hour, minute, true
	}
	hour, ok := datesParseIntFull(atom)
	if !ok {
		return 0, 0, false
	}
	return hour, 0, true
}

func datesParseMeridiemClock(text string) (int, int, bool) {
	if text == "noon" {
		return 12, 0, true
	}
	if text == "midnight" {
		return 0, 0, true
	}
	body := text
	meridiem := ""
	if strings.HasSuffix(body, "am") {
		meridiem = "am"
		body = body[:len(body)-2]
	}
	if strings.HasSuffix(body, "pm") {
		meridiem = "pm"
		body = body[:len(body)-2]
	}
	body = dateTrim(body)
	hour, minute, ok := datesParseClockAtom(body)
	if !ok {
		return 0, 0, false
	}
	if meridiem == "" {
		if hour < 0 || hour > 23 {
			return 0, 0, false
		}
		return hour, minute, true
	}
	if hour < 1 || hour > 12 {
		return 0, 0, false
	}
	adjusted := hour % 12
	if meridiem == "pm" {
		adjusted = (hour % 12) + 12
	}
	return adjusted, minute, true
}

type dateDurUnitKind int

const (
	dateDurUnitSubSecond dateDurUnitKind = iota
	dateDurUnitDay
	dateDurUnitWeek
)

type dateDurUnit struct {
	seconds          float64
	singular, plural string
	kind             dateDurUnitKind
}

func (u dateDurUnit) subDay() bool { return u.kind == dateDurUnitSubSecond }

func dateDurationUnit(phrase string) (dateDurUnit, bool) {
	words := dateWordsOf(phrase)
	if len(words) == 0 {
		return dateDurUnit{}, false
	}
	last := words[len(words)-1]
	switch last {
	case "s", "sec", "secs", "second", "seconds":
		return dateDurUnit{1, "second", "seconds", dateDurUnitSubSecond}, true
	case "min", "mins", "minute", "minutes":
		return dateDurUnit{60, "minute", "minutes", dateDurUnitSubSecond}, true
	case "h", "hr", "hrs", "hour", "hours":
		return dateDurUnit{3600, "hour", "hours", dateDurUnitSubSecond}, true
	case "d", "day", "days":
		return dateDurUnit{86400, "day", "days", dateDurUnitDay}, true
	case "wk", "week", "weeks":
		return dateDurUnit{604800, "week", "weeks", dateDurUnitWeek}, true
	}
	return dateDurUnit{}, false
}

// --- Timestamps ---

func datesLooksLikeISO(text string) bool {
	r := []rune(text)
	return len(r) >= 20 && (r[10] == 'T' || r[10] == 't')
}

func datesISOToEpoch(text string) (float64, bool) {
	if !datesLooksLikeISO(text) {
		return 0, false
	}
	r := []rune(text)
	n := len(r)
	digits := func(at, count int) (int, bool) {
		if at+count > n {
			return 0, false
		}
		v := 0
		for i := 0; i < count; i++ {
			c := r[at+i]
			if c < '0' || c > '9' {
				return 0, false
			}
			v = v*10 + int(c-'0')
		}
		return v, true
	}
	if r[4] != '-' || r[7] != '-' || r[13] != ':' || r[16] != ':' {
		return 0, false
	}
	var year, month, day, hour, minute, second int
	var ok bool
	if year, ok = digits(0, 4); !ok {
		return 0, false
	}
	if month, ok = digits(5, 2); !ok {
		return 0, false
	}
	if day, ok = digits(8, 2); !ok {
		return 0, false
	}
	if hour, ok = digits(11, 2); !ok {
		return 0, false
	}
	if minute, ok = digits(14, 2); !ok {
		return 0, false
	}
	if second, ok = digits(17, 2); !ok {
		return 0, false
	}
	if year < 1 || year > 9999 || hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59 {
		return 0, false
	}
	date, ok := dateMake(year, month, day)
	if !ok {
		return 0, false
	}
	pos := 19
	fraction := 0.0
	if pos < n && r[pos] == '.' {
		pos++
		start := pos
		scale := 0.1
		for pos < n && r[pos] >= '0' && r[pos] <= '9' {
			fraction += float64(r[pos]-'0') * scale
			scale *= 0.1
			pos++
		}
		if pos == start || pos-start > 9 {
			return 0, false
		}
	}
	if pos >= n {
		return 0, false
	}
	offset := 0
	if r[pos] == 'Z' || r[pos] == 'z' {
		pos++
	} else if r[pos] == '+' || r[pos] == '-' {
		sign := r[pos]
		pos++
		if pos+5 > n || r[pos+2] != ':' {
			return 0, false
		}
		oh, ok1 := digits(pos, 2)
		om, ok2 := digits(pos+3, 2)
		if !ok1 || !ok2 || oh > 23 || om > 59 {
			return 0, false
		}
		offset = (oh*3600 + om*60)
		if sign == '-' {
			offset = -offset
		}
		pos += 5
	} else {
		return 0, false
	}
	if pos != n {
		return 0, false
	}
	c := dateCivil{date.y, date.m, date.d, hour, minute, second}
	return dateEpochFromCivil(c) - float64(offset) + fraction, true
}

func datesEpochDate(text string) (float64, bool) {
	if !strings.Contains(text, "unix") && !strings.Contains(text, "timestamp") {
		return 0, false
	}
	words := dateWordsOf(text)
	if len(words) < 2 || len(words) > 3 {
		return 0, false
	}
	number := ""
	if words[0] == "unix" || words[0] == "timestamp" {
		number = words[1]
	} else if words[1] == "unix" || words[1] == "timestamp" {
		number = words[0]
	} else {
		return 0, false
	}
	milliseconds := len(words) == 3 && (words[2] == "ms" || words[2] == "milliseconds")
	if len(words) == 3 && !milliseconds && words[2] != "s" && words[2] != "seconds" {
		return 0, false
	}
	value, ok := datesParseDoubleFull(number)
	if !ok {
		return 0, false
	}
	seconds := value
	if milliseconds {
		seconds /= 1000.0
	}
	if !(seconds >= -62135596800.0 && seconds < 253402300800.0) {
		return 0, false
	}
	return seconds, true
}

func datesTimestampScale(target string) (float64, bool) {
	switch target {
	case "unix", "timestamp", "unix timestamp", "unix s", "unix seconds":
		return 1.0, true
	case "unix ms", "unix milliseconds", "timestamp ms", "timestamp milliseconds":
		return 1000.0, true
	}
	return 0, false
}

// --- Formatting results ---

func dateMakeResult(display, copy string) calcResult {
	return calcResult{display: display, copy: copy}
}

func dateMomentResult(zones dateTimeZones, moment dateMoment, zone dateZoneRef, ctx dateContext) (calcResult, bool) {
	local, ok := zones.toLocal(moment.utc, zone)
	if !ok {
		return calcResult{}, false
	}
	display := dateLongDate(local, ctx)
	if moment.hasTime {
		display += " " + dateClockLocale(local, local.second != 0, ctx)
	}
	copied := datePlainMoment(local, moment.hasTime, local.second != 0)
	return dateMakeResult(display, copied), true
}

func dateNumberWithSuffix(value float64, suffix string) string {
	text := calcCopyText(value)
	return calcGrouped(text) + suffix
}

func dateTimespanText(seconds float64) string {
	sign := ""
	if seconds < 0 {
		sign = "-"
	}
	remainder := math.Round(math.Abs(seconds))
	steps := []struct {
		seconds float64
		symbol  string
	}{{604800, "wk"}, {86400, "day"}, {3600, "hr"}, {60, "min"}, {1, "s"}}
	var out strings.Builder
	for _, step := range steps {
		if remainder >= step.seconds {
			count := math.Floor(remainder / step.seconds)
			remainder -= count * step.seconds
			if out.Len() > 0 {
				out.WriteString(" ")
			}
			buf := fmt.Sprintf("%.0f", count)
			out.WriteString(calcGrouped(buf))
			out.WriteString(" ")
			out.WriteString(step.symbol)
		}
	}
	if out.Len() == 0 {
		return sign + calcGrouped(calcCopyText(seconds)) + " s"
	}
	return sign + out.String()
}

func dateIsoDate(d dateYMD) string {
	return fmt.Sprintf("%04d-%02d-%02d", d.y, d.m, d.d)
}

func dateIsoTime(c dateCivil, withSeconds bool) string {
	if withSeconds {
		return fmt.Sprintf("%02d:%02d:%02d", c.hour, c.minute, c.second)
	}
	return fmt.Sprintf("%02d:%02d", c.hour, c.minute)
}

func datePlainMoment(c dateCivil, withTime, withSeconds bool) string {
	if !withTime {
		return dateIsoDate(dateOfCivil(c))
	}
	return dateIsoDate(dateOfCivil(c)) + " " + dateIsoTime(c, withSeconds)
}

func dateIsoWithOffset(c dateCivil, offsetSeconds int) string {
	out := dateIsoDate(dateOfCivil(c)) + "T" + dateIsoTime(c, true)
	minutes := offsetSeconds / 60
	sign := byte('+')
	if minutes < 0 {
		sign = '-'
		minutes = -minutes
	}
	out += string(sign) + fmt.Sprintf("%02d:%02d", minutes/60, minutes%60)
	return out
}
