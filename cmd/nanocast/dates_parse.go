package main

import (
	"math"
	"strconv"
	"strings"
	"unicode"
)

// dates_parse.go ports the moment/date grammar, interval/span/arithmetic
// queries and date facts from C++ src/dates.h.

type dateBoundary struct {
	atEnd  bool
	offset int
	month  bool
}

func dateParseBoundary(query string) (dateBoundary, bool) {
	words := dateWordsOf(query)
	filtered := words[:0]
	for _, w := range words {
		if w != "the" {
			filtered = append(filtered, w)
		}
	}
	words = filtered
	if len(words) < 3 || words[1] != "of" {
		return dateBoundary{}, false
	}
	atEnd := false
	switch words[0] {
	case "end":
		atEnd = true
	case "start", "beginning":
		atEnd = false
	default:
		return dateBoundary{}, false
	}
	at := 2
	offset := 0
	if at < len(words) {
		switch words[at] {
		case "next":
			offset = 1
			at++
		case "last":
			offset = -1
			at++
		case "this":
			at++
		}
	}
	if at >= len(words) {
		return dateBoundary{}, false
	}
	month := false
	switch words[at] {
	case "month":
		month = true
	case "year":
		month = false
	default:
		return dateBoundary{}, false
	}
	at++
	if at != len(words) {
		return dateBoundary{}, false
	}
	return dateBoundary{atEnd, offset, month}, true
}

func dateBoundaryDate(edge dateBoundary, zones dateTimeZones, now float64, zone dateZoneRef) (dateYMD, bool) {
	local, ok := zones.toLocal(now, zone)
	if !ok {
		return dateYMD{}, false
	}
	today := dateOfCivil(local)
	if edge.month {
		anchor := dateYMD{today.y, today.m, 1}
		first, ok := dateAddMonths(anchor, int64(edge.offset))
		if !ok {
			return dateYMD{}, false
		}
		if !edge.atEnd {
			return first, true
		}
		next, ok := dateAddMonths(first, 1)
		if !ok {
			return dateYMD{}, false
		}
		return dateAddDays(next, -1)
	}
	y := today.y + edge.offset
	if y < 1 || y > 9999 {
		return dateYMD{}, false
	}
	if edge.atEnd {
		return dateYMD{y, 12, 31}, true
	}
	return dateYMD{y, 1, 1}, true
}

func dateMakeDateChecked(year, month, day int) (dateYMD, bool) {
	return dateMake(year, month, day)
}

func dateFullYear(year int) int {
	if year >= 100 {
		return year
	}
	if year <= 68 {
		return 2000 + year
	}
	return 1900 + year
}

func dateClockMoment(hour, minute int, zones dateTimeZones, now float64, zone dateZoneRef, bias dateBias) (dateMoment, bool) {
	if hour < 0 || hour > 23 || minute < 0 || minute > 59 {
		return dateMoment{}, false
	}
	local, ok := zones.toLocal(now, zone)
	if !ok {
		return dateMoment{}, false
	}
	date := dateOfCivil(local)
	makeAt := func(d dateYMD) (dateMoment, bool) {
		utc, ok := zones.fromLocal(dateCivilAt(d, hour, minute, 0), zone)
		if !ok {
			return dateMoment{}, false
		}
		return dateMoment{utc, true}, true
	}
	candidate, ok := makeAt(date)
	if !ok {
		return dateMoment{}, false
	}
	if bias == dateBiasFuture && candidate.utc <= now {
		next, ok := dateAddDays(date, 1)
		if !ok {
			return dateMoment{}, false
		}
		return makeAt(next)
	}
	if bias == dateBiasPast && candidate.utc > now {
		prev, ok := dateAddDays(date, -1)
		if !ok {
			return dateMoment{}, false
		}
		return makeAt(prev)
	}
	return candidate, true
}

func dateMonthDayMoment(month, day int, zones dateTimeZones, now float64, zone dateZoneRef, bias dateBias) (dateMoment, bool) {
	local, ok := zones.toLocal(now, zone)
	if !ok {
		return dateMoment{}, false
	}
	year := local.year
	today := dateOfCivil(local)
	thisYear, ok := dateMakeDateChecked(year, month, day)
	if !ok {
		return dateMoment{}, false
	}
	var chosen dateYMD
	var hasChosen bool
	switch bias {
	case dateBiasFuture:
		if !thisYear.less(today) {
			chosen, hasChosen = thisYear, true
		} else {
			chosen, hasChosen = dateMakeDateChecked(year+1, month, day)
		}
	case dateBiasPast:
		if thisYear.lessEqual(today) {
			chosen, hasChosen = thisYear, true
		} else {
			chosen, hasChosen = dateMakeDateChecked(year-1, month, day)
		}
	default:
		chosen, hasChosen = thisYear, true
	}
	if !hasChosen {
		return dateMoment{}, false
	}
	return dateMomentAt(zones, chosen, false, zone, 0, 0, 0)
}

func dateNextWeekdayMoment(wantedDay int, offsetToFuture, past bool, zones dateTimeZones, now float64, zone dateZoneRef) (dateMoment, bool) {
	local, ok := zones.toLocal(now, zone)
	if !ok {
		return dateMoment{}, false
	}
	today := dateOfCivil(local)
	ahead := 0
	if past {
		ahead = (dateWeekday(today) - wantedDay + 7) % 7
		if ahead == 0 {
			ahead = 7
		}
		ahead = -ahead
	} else {
		ahead = (wantedDay - dateWeekday(today) + 7) % 7
		if ahead == 0 && offsetToFuture {
			ahead = 7
		}
	}
	d, ok := dateAddDays(today, int64(ahead))
	if !ok {
		return dateMoment{}, false
	}
	return dateMomentAt(zones, d, false, zone, 0, 0, 0)
}

func dateParseDateAtom(atom string, zones dateTimeZones, now float64, zone dateZoneRef, bias dateBias) (dateMoment, bool) {
	if strings.Contains(atom, ":") {
		hour, minute, ok := datesParseClockAtom(atom)
		if !ok {
			return dateMoment{}, false
		}
		return dateClockMoment(hour, minute, zones, now, zone, bias)
	}
	separator := rune('.')
	if strings.Contains(atom, "-") {
		separator = '-'
	} else if strings.Contains(atom, "/") {
		separator = '/'
	}
	var parts []string
	start := 0
	r := []rune(atom)
	for i := 0; i <= len(r); i++ {
		if i == len(r) || r[i] == separator {
			if i > start {
				parts = append(parts, string(r[start:i]))
			}
			start = i + 1
		}
	}
	if len(parts) < 2 || len(parts) > 3 {
		return dateMoment{}, false
	}
	first, ok1 := datesParseIntFull(parts[0])
	second, ok2 := datesParseIntFull(parts[1])
	if !ok1 || !ok2 {
		return dateMoment{}, false
	}
	if separator == '/' && len(parts) == 2 {
		return dateMonthDayMoment(first, second, zones, now, zone, bias)
	}
	if len(parts) != 3 {
		return dateMoment{}, false
	}
	third, ok := datesParseIntFull(parts[2])
	if !ok {
		return dateMoment{}, false
	}
	var year, month, day int
	switch separator {
	case '-':
		if first <= 31 {
			return dateMoment{}, false
		}
		year, month, day = first, second, third
	case '/':
		year, month, day = dateFullYear(third), first, second
	default:
		if len(parts[2]) != 2 && len(parts[2]) != 4 {
			return dateMoment{}, false
		}
		year, month, day = dateFullYear(third), second, first
	}
	date, ok := dateMakeDateChecked(year, month, day)
	if !ok {
		return dateMoment{}, false
	}
	return dateMomentAt(zones, date, false, zone, 0, 0, 0)
}

func dateParseSingle(atom string, zones dateTimeZones, now float64, zone dateZoneRef, bias dateBias) (dateMoment, bool) {
	local, ok := zones.toLocal(now, zone)
	if !ok {
		return dateMoment{}, false
	}
	today := dateOfCivil(local)
	switch atom {
	case "now":
		return dateMoment{now, true}, true
	case "today":
		return dateMomentAt(zones, today, false, zone, 0, 0, 0)
	case "tomorrow":
		d, ok := dateAddDays(today, 1)
		if !ok {
			return dateMoment{}, false
		}
		return dateMomentAt(zones, d, false, zone, 0, 0, 0)
	case "yesterday":
		d, ok := dateAddDays(today, -1)
		if !ok {
			return dateMoment{}, false
		}
		return dateMomentAt(zones, d, false, zone, 0, 0, 0)
	case "noon":
		return dateClockMoment(12, 0, zones, now, zone, bias)
	case "midnight":
		return dateClockMoment(0, 0, zones, now, zone, bias)
	}
	if w := dateWeekdayByName(atom); w != 0 {
		return dateNextWeekdayMoment(w, false, bias == dateBiasPast, zones, now, zone)
	}
	if m := dateMonthByName(atom); m != 0 {
		return dateMonthDayMoment(m, 1, zones, now, zone, bias)
	}
	return dateParseDateAtom(atom, zones, now, zone, bias)
}

func dateParsePair(a, b string, zones dateTimeZones, now float64, zone dateZoneRef, bias dateBias) (dateMoment, bool) {
	if m := dateMonthByName(b); m != 0 && dateOrdinalDay(a) > 0 {
		return dateMonthDayMoment(m, dateOrdinalDay(a), zones, now, zone, bias)
	}
	if m := dateMonthByName(a); m != 0 && dateOrdinalDay(b) > 0 {
		return dateMonthDayMoment(m, dateOrdinalDay(b), zones, now, zone, bias)
	}
	if b == "am" || b == "pm" {
		if hour, minute, ok := datesParseClockAtom(a); ok {
			if hour < 1 || hour > 12 {
				return dateMoment{}, false
			}
			adjusted := hour % 12
			if b == "pm" {
				adjusted = (hour % 12) + 12
			}
			return dateClockMoment(adjusted, minute, zones, now, zone, bias)
		}
	}
	if a == "this" {
		if w := dateWeekdayByName(b); w != 0 {
			return dateNextWeekdayMoment(w, false, false, zones, now, zone)
		}
		if m := dateMonthByName(b); m != 0 {
			return dateMonthDayMoment(m, 1, zones, now, zone, dateBiasNearest)
		}
	}
	if a == "next" || a == "last" {
		local, ok := zones.toLocal(now, zone)
		if !ok {
			return dateMoment{}, false
		}
		today := dateOfCivil(local)
		direction := int64(1)
		if a == "last" {
			direction = -1
		}
		if b == "week" || b == "month" || b == "year" {
			var d dateYMD
			var okShift bool
			switch b {
			case "week":
				d, okShift = dateAddDays(today, 7*direction)
			case "month":
				d, okShift = dateAddMonths(today, direction)
			default:
				d, okShift = dateAddYears(today, direction)
			}
			if !okShift {
				return dateMoment{}, false
			}
			return dateMomentAt(zones, d, false, zone, 0, 0, 0)
		}
		if w := dateWeekdayByName(b); w != 0 {
			return dateNextWeekdayMoment(w, a == "next", a == "last", zones, now, zone)
		}
		if m := dateMonthByName(b); m != 0 {
			biasMonth := dateBiasFuture
			if a == "last" {
				biasMonth = dateBiasPast
			}
			return dateMonthDayMoment(m, 1, zones, now, zone, biasMonth)
		}
	}
	return dateMoment{}, false
}

func dateParseTriple(a, b, c string, zones dateTimeZones, zone dateZoneRef) (dateMoment, bool) {
	year, ok := datesParseIntFull(c)
	if !ok {
		return dateMoment{}, false
	}
	var month, day int
	if m := dateMonthByName(a); m != 0 && dateOrdinalDay(b) > 0 {
		month, day = m, dateOrdinalDay(b)
	} else {
		m := dateMonthByName(b)
		if m == 0 || dateOrdinalDay(a) <= 0 {
			return dateMoment{}, false
		}
		month, day = m, dateOrdinalDay(a)
	}
	date, ok := dateMakeDateChecked(dateFullYear(year), month, day)
	if !ok {
		return dateMoment{}, false
	}
	return dateMomentAt(zones, date, false, zone, 0, 0, 0)
}

func dateWithoutApostrophes(phrase string) string {
	var out strings.Builder
	for _, c := range phrase {
		if c != '\'' && c != 0x2019 {
			out.WriteRune(c)
		}
	}
	return out.String()
}

func dateHolidayMoment(name string, zones dateTimeZones, now float64, zone dateZoneRef, bias dateBias) (dateMoment, bool) {
	local, ok := zones.toLocal(now, zone)
	if !ok {
		return dateMoment{}, false
	}
	year := local.year
	thisYear, ok := dateHolidayDate(name, year)
	if !ok {
		return dateMoment{}, false
	}
	today := dateOfCivil(local)
	var chosen dateYMD
	var hasChosen bool
	switch bias {
	case dateBiasFuture:
		if !thisYear.less(today) {
			chosen, hasChosen = thisYear, true
		} else {
			chosen, hasChosen = dateHolidayDate(name, year+1)
		}
	case dateBiasPast:
		if thisYear.lessEqual(today) {
			chosen, hasChosen = thisYear, true
		} else {
			chosen, hasChosen = dateHolidayDate(name, year-1)
		}
	default:
		chosen, hasChosen = thisYear, true
	}
	if !hasChosen {
		return dateMoment{}, false
	}
	return dateMomentAt(zones, chosen, false, zone, 0, 0, 0)
}

func dateHolidayYear(phrase string) (string, int, bool) {
	space := strings.LastIndexByte(phrase, ' ')
	if space < 0 {
		return "", 0, false
	}
	name := phrase[:space]
	year, ok := datesParseIntFull(phrase[space+1:])
	if !ok || year < 1000 || year > 9999 {
		return "", 0, false
	}
	if _, ok := dateFindHoliday(name); !ok {
		return "", 0, false
	}
	return name, year, true
}

func dateNamesADay(query string) bool {
	atoms := dateAtomize(query)
	if len(atoms) == 1 {
		return dateIsDottedDate(atoms)
	}
	if len(atoms) != 2 && len(atoms) != 3 {
		return false
	}
	months, days := 0, 0
	for _, atom := range atoms {
		if dateMonthByName(atom) != 0 {
			months++
		}
		if dateOrdinalDay(atom) >= 0 {
			days++
		}
	}
	return months == 1 && days == len(atoms)-1
}

func dateParseMoment(phrase string, zones dateTimeZones, now float64, zone dateZoneRef, bias dateBias) (dateMoment, bool) {
	if iso, ok := datesISOToEpoch(phrase); ok {
		return dateMoment{iso, true}, true
	}
	if epoch, ok := datesEpochDate(phrase); ok {
		return dateMoment{epoch, true}, true
	}
	if edge, ok := dateParseBoundary(phrase); ok {
		d, ok := dateBoundaryDate(edge, zones, now, zone)
		if !ok {
			return dateMoment{}, false
		}
		return dateMomentAt(zones, d, false, zone, 0, 0, 0)
	}
	{
		name := dateWithoutApostrophes(phrase)
		if _, ok := dateFindHoliday(name); ok {
			return dateHolidayMoment(name, zones, now, zone, bias)
		}
		if holidayName, year, ok := dateHolidayYear(name); ok {
			d, ok := dateHolidayDate(holidayName, year)
			if !ok {
				return dateMoment{}, false
			}
			return dateMomentAt(zones, d, false, zone, 0, 0, 0)
		}
	}
	if at := strings.Index(phrase, " at "); at >= 0 {
		dayPhrase := phrase[:at]
		clockText := phrase[at+4:]
		hour, minute, ok := datesParseMeridiemClock(clockText)
		if !ok {
			return dateMoment{}, false
		}
		atoms := dateAtomize(dayPhrase)
		_, dayIsHoliday := dateFindHoliday(dateWithoutApostrophes(dayPhrase))
		recurring := dateWeekdayByName(dayPhrase) != 0 || dateMonthByName(dayPhrase) != 0 ||
			dayIsHoliday || (len(atoms) == 2 && dateNamesADay(dayPhrase))
		if len(atoms) == 1 {
			slash := strings.IndexByte(dayPhrase, '/')
			if slash >= 0 && !strings.Contains(dayPhrase[slash+1:], "/") {
				recurring = true
			}
		}
		dayBias := bias
		if recurring && bias != dateBiasNearest {
			dayBias = dateBiasFuture
		}
		day, ok := dateParseMoment(dayPhrase, zones, now, zone, dayBias)
		if !ok {
			return dateMoment{}, false
		}
		dayLocal, ok := zones.toLocal(day.utc, zone)
		if !ok {
			return dateMoment{}, false
		}
		anchor := dateOfCivil(dayLocal)
		if recurring && bias != dateBiasNearest {
			candidateUtc, ok := zones.fromLocal(dateCivilAt(anchor, hour, minute, 0), zone)
			if !ok {
				return dateMoment{}, false
			}
			if (bias == dateBiasFuture && candidateUtc <= now) || (bias == dateBiasPast && candidateUtc > now) {
				sign := 1
				if bias == dateBiasPast {
					sign = -1
				}
				reference, ok := dateShiftMoment(zones, dateMoment{now, false}, []dateDur{{1, dateDurDays}}, sign, zone)
				if !ok {
					return dateMoment{}, false
				}
				shifted, ok := dateParseMoment(dayPhrase, zones, reference.utc, zone, bias)
				if !ok {
					return dateMoment{}, false
				}
				shiftedLocal, ok := zones.toLocal(shifted.utc, zone)
				if !ok {
					return dateMoment{}, false
				}
				anchor = dateOfCivil(shiftedLocal)
			}
		}
		utc, ok := zones.fromLocal(dateCivilAt(anchor, hour, minute, 0), zone)
		if !ok {
			return dateMoment{}, false
		}
		back, ok := zones.toLocal(utc, zone)
		if !ok || !back.equals(dateCivilAt(anchor, hour, minute, 0)) {
			return dateMoment{}, false
		}
		return dateMoment{utc, true}, true
	}
	atoms := dateAtomize(phrase)
	switch len(atoms) {
	case 1:
		return dateParseSingle(atoms[0], zones, now, zone, bias)
	case 2:
		return dateParsePair(atoms[0], atoms[1], zones, now, zone, bias)
	case 3:
		return dateParseTriple(atoms[0], atoms[1], atoms[2], zones, zone)
	}
	return dateMoment{}, false
}

// --- Date grammar ---

const (
	dateSigDigit      = 1 << 0
	dateSigUntil      = 1 << 1
	dateSigSince      = 1 << 2
	dateSigArithmetic = 1 << 3
	dateSigFromAgo    = 1 << 4
	dateSigIn         = 1 << 5
	dateSigAt         = 1 << 6
	dateSigNextOrLast = 1 << 7
	dateSigTimestamp  = 1 << 8
	dateSigMoment     = 1 << 9
	dateSigDayName    = 1 << 10
	dateSigSpan       = 1 << 11
	dateSigSynonym    = 1 << 12
)

func dateLowerText(s string) string {
	var out strings.Builder
	for _, c := range s {
		out.WriteRune(unicode.ToLower(c))
	}
	return out.String()
}

func dateKeywordSignals(query string) uint32 {
	var signals uint32
	words := dateWordsOf(query)
	for index, word := range words {
		isFirst := index == 0
		isLast := index+1 == len(words)
		switch {
		case (word == "till" || word == "until" || word == "til") && !isFirst && !isLast:
			signals |= dateSigUntil
		case word == "since" && !isFirst && !isLast:
			signals |= dateSigSince
		case (word == "+" || word == "-") && !isFirst && !isLast:
			signals |= dateSigArithmetic
		case (word == "from" || word == "after" || word == "before") && !isFirst && !isLast:
			signals |= dateSigFromAgo
		case (word == "to" || word == "through" || word == "between") && !isLast:
			signals |= dateSigSpan
		case word == "ago" && !isFirst:
			signals |= dateSigFromAgo
		case word == "in" && !isFirst && !isLast:
			signals |= dateSigIn
		case word == "at" && !isFirst && !isLast:
			signals |= dateSigAt
		case word == "new":
			if index+1 < len(words) && strings.HasPrefix(words[index+1], "year") {
				signals |= dateSigMoment
			}
		case (word == "next" || word == "last" || word == "this") && isFirst:
			signals |= dateSigNextOrLast
		case word == "previous":
			signals |= dateSigSynonym
			if isFirst {
				signals |= dateSigNextOrLast
			}
		case word == "midday":
			signals |= dateSigSynonym | dateSigMoment
		case word == "unix" || word == "timestamp":
			signals |= dateSigTimestamp | dateSigMoment
		case (word == "date" || word == "iso" || word == "iso8601") && isLast && index > 0 && words[index-1] == "to":
			signals |= dateSigTimestamp
		}
		dots, dashes := 0, 0
		for _, c := range word {
			if c >= '0' && c <= '9' {
				signals |= dateSigDigit
			}
			if c == '.' {
				dots++
			}
			if c == '-' {
				dashes++
			}
			if c == ':' || c == '/' {
				signals |= dateSigMoment
			}
		}
		if dots >= 2 {
			signals |= dateSigDayName | dateSigMoment
			if strings.HasSuffix(word, ".m.") {
				signals |= dateSigSynonym
			}
		}
		if dashes >= 2 {
			signals |= dateSigMoment
		}
		r := []rune(word)
		i := 0
		for i < len(r) {
			for i < len(r) && !(r[i] >= 'a' && r[i] <= 'z') {
				i++
			}
			start := i
			for i < len(r) && r[i] >= 'a' && r[i] <= 'z' {
				i++
			}
			if i == start {
				continue
			}
			name := string(r[start:i])
			if dateMonthByName(name) != 0 {
				signals |= dateSigDayName | dateSigMoment
			}
			if dateWeekdayByName(name) != 0 {
				signals |= dateSigMoment
			}
			if name == "now" || name == "today" || name == "tomorrow" || name == "yesterday" ||
				name == "noon" || name == "midnight" || name == "am" || name == "pm" {
				signals |= dateSigMoment
			} else if dateIsHolidaySignalWord(name) {
				signals |= dateSigMoment
			}
		}
	}
	return signals
}

func dateCanonicalWords(query string) string {
	text := query
	replaceAll := func(from, to string) {
		at := 0
		for {
			idx := strings.Index(text[at:], from)
			if idx < 0 {
				return
			}
			at += idx
			text = text[:at] + to + text[at+len(from):]
			at += len(to)
		}
	}
	replaceAll("a.m.", "am")
	replaceAll("p.m.", "pm")
	words := dateWordsOf(text)
	for i := range words {
		if words[i] == "previous" {
			words[i] = "last"
		} else if words[i] == "midday" {
			words[i] = "noon"
		}
	}
	return dateJoinWords(words, " ")
}

func dateFromNow(query string) string {
	if !strings.HasPrefix(query, "in ") {
		return query
	}
	rest := query[3:]
	if _, ok := dateParseDurations(rest); !ok {
		return query
	}
	return rest + " from now"
}

func dateHasLetter(s string) bool {
	for _, c := range s {
		if unicode.IsLetter(c) {
			return true
		}
	}
	return false
}

type dateSplitResult struct {
	term      string
	op        rune
	remainder string
}

func dateSplitTerm(text string) dateSplitResult {
	plus := strings.Index(text, " + ")
	minus := strings.Index(text, " - ")
	at := -1
	var op rune
	if plus >= 0 && minus >= 0 {
		if plus < minus {
			at, op = plus, '+'
		} else {
			at, op = minus, '-'
		}
	} else if plus >= 0 {
		at, op = plus, '+'
	} else if minus >= 0 {
		at, op = minus, '-'
	}
	if at < 0 {
		return dateSplitResult{term: text}
	}
	return dateSplitResult{text[:at], op, text[at+3:]}
}

func dateShiftByTerm(zones dateTimeZones, moment dateMoment, term string, op rune, zone dateZoneRef) (dateMoment, bool) {
	trimmed := dateTrim(term)
	phrase := trimmed
	if _, ok := datesParseDoubleFull(trimmed); ok {
		if moment.hasTime {
			phrase = trimmed + " hours"
		} else {
			phrase = trimmed + " days"
		}
	}
	durations, ok := dateParseDurations(phrase)
	if !ok {
		return dateMoment{}, false
	}
	sign := 1
	if op == '-' {
		sign = -1
	}
	return dateShiftMoment(zones, moment, durations, sign, zone)
}

func dateApplyShifts(zones dateTimeZones, firstOp rune, tail string, base dateMoment, zone dateZoneRef) (dateMoment, bool) {
	moment := base
	op := firstOp
	rest := tail
	for {
		piece := dateSplitTerm(rest)
		shifted, ok := dateShiftByTerm(zones, moment, piece.term, op, zone)
		if !ok {
			return dateMoment{}, false
		}
		moment = shifted
		if piece.op == 0 {
			return moment, true
		}
		op = piece.op
		rest = piece.remainder
	}
}

func dateShiftedMoment(source string, zones dateTimeZones, now float64, zone dateZoneRef) (dateMoment, bool) {
	piece := dateSplitTerm(source)
	moment, ok := dateParseMoment(piece.term, zones, now, zone, dateBiasNearest)
	if !ok {
		return dateMoment{}, false
	}
	if piece.op == 0 {
		return moment, true
	}
	return dateApplyShifts(zones, piece.op, piece.remainder, moment, zone)
}

func dateParseTimestampQuery(phrase string, zones dateTimeZones, now float64, zone dateZoneRef, ctx dateContext) (calcResult, bool) {
	query := phrase
	if query == "current timestamp" || query == "current unix timestamp" || query == "new timestamp" {
		query = "now to unix"
	}
	if at := strings.LastIndex(query, " to "); at >= 0 {
		target := query[at+4:]
		if target == "iso" || target == "iso8601" {
			moment, ok := dateShiftedMoment(query[:at], zones, now, zone)
			if !ok {
				return calcResult{}, false
			}
			local, ok := zones.toLocal(moment.utc, zone)
			if !ok {
				return calcResult{}, false
			}
			offset := zones.offsetSeconds(moment.utc, zone)
			text := dateIsoWithOffset(local, offset)
			return calcResult{text, text}, true
		}
		if scale, ok := datesTimestampScale(target); ok {
			moment, ok := dateShiftedMoment(query[:at], zones, now, zone)
			if !ok {
				return calcResult{}, false
			}
			timestamp := moment.utc * scale
			rounded := math.Round(timestamp)
			tolerance := 1e-6 * scale
			whole := math.Floor(timestamp)
			if math.Abs(timestamp-rounded) <= tolerance {
				whole = rounded
			}
			if math.IsNaN(whole) || math.IsInf(whole, 0) || whole < -9.0e18 || whole > 9.0e18 {
				return calcResult{}, false
			}
			value := int64(whole)
			text := strconv.FormatInt(value, 10)
			return calcResult{calcGrouped(text), text}, true
		}
	}
	source := query
	askedDate := false
	if strings.HasSuffix(query, " to date") {
		source = query[:len(query)-8]
		askedDate = true
	}
	if askedDate {
		if seconds, ok := datesParseDoubleFull(source); ok {
			if math.Abs(seconds) >= 1e11 {
				source = "unix " + source + " ms"
			} else {
				source = "unix " + source
			}
		}
	}
	if _, ok := datesISOToEpoch(source); !ok {
		if _, ok := datesEpochDate(source); !ok {
			return calcResult{}, false
		}
	}
	moment, ok := dateParseMoment(source, zones, now, zone, dateBiasNearest)
	if !ok {
		return calcResult{}, false
	}
	return dateMomentResult(zones, moment, zone, ctx)
}

func dateParseDayAndMonth(phrase string, zones dateTimeZones, now float64, zone dateZoneRef, bias dateBias) (dateMoment, bool) {
	text := phrase
	if strings.HasSuffix(text, ".") {
		text = text[:len(text)-1]
	}
	sep := "."
	if strings.Contains(text, "/") {
		sep = "/"
	}
	parts := strings.Split(text, sep)
	if len(parts) != 2 {
		return dateMoment{}, false
	}
	if len(parts[0]) == 0 || len(parts[0]) > 2 || len(parts[1]) == 0 || len(parts[1]) > 2 {
		return dateMoment{}, false
	}
	day, ok1 := datesParseIntFull(parts[0])
	month, ok2 := datesParseIntFull(parts[1])
	if !ok1 || !ok2 {
		return dateMoment{}, false
	}
	return dateMonthDayMoment(month, day, zones, now, zone, bias)
}

func dateParseIntervalQuery(query, connector string, past bool, zones dateTimeZones, now float64, zone dateZoneRef, ctx dateContext) (calcResult, bool) {
	parts := strings.Split(query, connector)
	if len(parts) != 2 {
		return calcResult{}, false
	}
	unit, ok := dateDurationUnit(parts[0])
	if !ok {
		return calcResult{}, false
	}
	bias := dateBiasFuture
	if past {
		bias = dateBiasPast
	}
	moment, ok := dateParseMoment(parts[1], zones, now, zone, bias)
	if !ok {
		moment, ok = dateParseDayAndMonth(parts[1], zones, now, zone, bias)
	}
	if !ok {
		return calcResult{}, false
	}
	startMoment := moment
	endMoment := dateMoment{now, false}
	if past {
		startMoment, endMoment = moment, dateMoment{now, false}
	} else {
		startMoment, endMoment = dateMoment{now, false}, moment
	}
	var value float64
	if !unit.subDay() {
		s, ok1 := zones.toLocal(startMoment.utc, zone)
		e, ok2 := zones.toLocal(endMoment.utc, zone)
		if !ok1 || !ok2 {
			return calcResult{}, false
		}
		days := float64(dateDaysFromCivil(dateOfCivil(e)) - dateDaysFromCivil(dateOfCivil(s)))
		if unit.kind == dateDurUnitWeek {
			value = days / 7.0
		} else {
			value = days
		}
	} else {
		value = (endMoment.utc - startMoment.utc) / unit.seconds
	}
	word := unit.plural
	if math.Abs(value) == 1.0 {
		word = unit.singular
	}
	text := dateNumberWithSuffix(value, " "+word)
	return calcResult{text, text}, true
}

func dateDifferenceResult(start, end dateMoment, zones dateTimeZones, zone dateZoneRef) (calcResult, bool) {
	if start.hasTime || end.hasTime {
		text := dateTimespanText(end.utc - start.utc)
		return calcResult{text, text}, true
	}
	s, ok1 := zones.toLocal(start.utc, zone)
	e, ok2 := zones.toLocal(end.utc, zone)
	if !ok1 || !ok2 {
		return calcResult{}, false
	}
	days := dateDaysFromCivil(dateOfCivil(e)) - dateDaysFromCivil(dateOfCivil(s))
	word := " days"
	if days == 1 || days == -1 {
		word = " day"
	}
	text := strconv.FormatInt(days, 10) + word
	return calcResult{text, text}, true
}

type dateTargetUnit struct {
	seconds   float64
	shortName string
}

func dateTargetUnitByName(name string) (dateTargetUnit, bool) {
	n := dateTrim(name)
	switch n {
	case "s", "sec", "secs", "second", "seconds":
		return dateTargetUnit{1, "s"}, true
	case "min", "mins", "minute", "minutes":
		return dateTargetUnit{60, "min"}, true
	case "h", "hr", "hrs", "hour", "hours":
		return dateTargetUnit{3600, "hr"}, true
	case "d", "day", "days":
		return dateTargetUnit{86400, "day"}, true
	case "wk", "week", "weeks":
		return dateTargetUnit{604800, "wk"}, true
	}
	return dateTargetUnit{}, false
}

func dateParseArithmeticQuery(query string, zones dateTimeZones, now float64, zone dateZoneRef, ctx dateContext) (calcResult, bool) {
	expression := query
	var targetUnit *dateTargetUnit
	for _, connector := range []string{" to ", " in "} {
		at := strings.LastIndex(expression, connector)
		if at < 0 {
			continue
		}
		if unit, ok := dateTargetUnitByName(expression[at+len(connector):]); ok {
			targetUnit = &unit
			expression = expression[:at]
			break
		}
	}
	leftSplit := dateSplitTerm(expression)
	if leftSplit.op == 0 {
		return calcResult{}, false
	}
	op := leftSplit.op
	left := leftSplit.term
	right := leftSplit.remainder
	tailSplit := dateSplitTerm(right)
	firstTerm := tailSplit.term
	shifts := false
	if _, ok := dateParseDurations(firstTerm); ok {
		shifts = true
	} else if _, ok := datesParseDoubleFull(firstTerm); ok {
		shifts = true
	}
	baseBias := dateBiasFuture
	if shifts {
		baseBias = dateBiasNearest
	}
	baseOpt, ok := dateParseMoment(left, zones, now, zone, baseBias)
	if !ok {
		return calcResult{}, false
	}
	base := baseOpt
	if !shifts && base.hasTime {
		local, ok := dateParseMoment(left, zones, now, zone, dateBiasNearest)
		if !ok {
			return calcResult{}, false
		}
		base = local
	}
	if targetUnit == nil {
		if shifted, ok := dateApplyShifts(zones, op, right, base, zone); ok {
			return dateMomentResult(zones, shifted, zone, ctx)
		}
	}
	guard := op == '-' && (targetUnit != nil || base.hasTime || dateHasLetter(left) || dateHasLetter(right) ||
		strings.Contains(left, "-") || dateIsDottedDate(dateAtomize(left)))
	if !guard {
		return calcResult{}, false
	}
	otherBias := dateBiasFuture
	if base.hasTime {
		otherBias = dateBiasNearest
	}
	other, ok := dateParseMoment(firstTerm, zones, now, zone, otherBias)
	if !ok {
		return calcResult{}, false
	}
	end := base
	if tailSplit.op != 0 {
		shifted, ok := dateApplyShifts(zones, tailSplit.op, tailSplit.remainder, base, zone)
		if !ok {
			return calcResult{}, false
		}
		end = shifted
	}
	if targetUnit != nil {
		value := (end.utc - other.utc) / targetUnit.seconds
		text := dateNumberWithSuffix(value, " "+targetUnit.shortName)
		return calcResult{text, text}, true
	}
	return dateDifferenceResult(other, end, zones, zone)
}

func dateParseWeekdayInQuery(query string, zones dateTimeZones, now float64, zone dateZoneRef, ctx dateContext) (calcResult, bool) {
	at := strings.Index(query, " in ")
	if at < 0 {
		return calcResult{}, false
	}
	head := dateTrim(query[:at])
	wanted := dateWeekdayByName(head)
	if wanted == 0 {
		return calcResult{}, false
	}
	durations, ok := dateParseDurations(query[at+4:])
	if !ok || len(durations) != 1 {
		return calcResult{}, false
	}
	duration := durations[0]
	if duration.subDay() || duration.kind == dateDurBusinessDays {
		return calcResult{}, false
	}
	local, ok := zones.toLocal(now, zone)
	if !ok {
		return calcResult{}, false
	}
	today := dateMoment{dateEpochFromCivil(dateCivilAt(dateOfCivil(local), 0, 0, 0)), false}
	landing, ok := dateShiftMoment(zones, today, durations, 1, zone)
	if !ok {
		return calcResult{}, false
	}
	landingLocal, ok := zones.toLocal(landing.utc, zone)
	if !ok {
		return calcResult{}, false
	}
	week := dateWeekStart(dateOfCivil(landingLocal))
	result, ok := dateAddDays(week, int64(wanted-1))
	if !ok {
		return calcResult{}, false
	}
	moment, ok := dateMomentAt(zones, result, false, zone, 0, 0, 0)
	if !ok {
		return calcResult{}, false
	}
	return dateMomentResult(zones, moment, zone, ctx)
}

func dateParseOffsetQuery(query string, zones dateTimeZones, now float64, zone dateZoneRef, ctx dateContext) (calcResult, bool) {
	durationText, anchorText := "", ""
	sign := 1
	found := false
	for _, c := range []struct {
		text string
		sign int
	}{{" from ", 1}, {" after ", 1}, {" before ", -1}} {
		at := strings.Index(query, c.text)
		if at >= 0 {
			durationText = query[:at]
			anchorText = query[at+len(c.text):]
			sign = c.sign
			found = true
			break
		}
	}
	if !found {
		if strings.HasSuffix(query, " ago") {
			durationText = query[:len(query)-4]
			anchorText = ""
			sign = -1
			found = true
		}
	}
	if !found {
		return calcResult{}, false
	}
	durations, ok := dateParseDurations(durationText)
	if !ok {
		return calcResult{}, false
	}
	subDay := false
	for _, d := range durations {
		if d.subDay() {
			subDay = true
		}
	}
	anchorPhrase := anchorText
	if anchorPhrase == "" {
		if subDay {
			anchorPhrase = "now"
		} else {
			anchorPhrase = "today"
		}
	}
	anchor, ok := dateParseMoment(anchorPhrase, zones, now, zone, dateBiasFuture)
	if !ok {
		return calcResult{}, false
	}
	shifted, ok := dateShiftMoment(zones, anchor, durations, sign, zone)
	if !ok {
		return calcResult{}, false
	}
	shifted.hasTime = shifted.hasTime && (subDay || anchorPhrase != "now")
	return dateMomentResult(zones, shifted, zone, ctx)
}

// --- Spans between two moments ---

type dateSpanUnit struct {
	workdays bool
	dur      dateDurUnit
}

func dateSpanUnitByName(name string) (dateSpanUnit, bool) {
	compact := strings.ReplaceAll(name, " ", "")
	if dateBusinessDayPhrase(compact) {
		return dateSpanUnit{workdays: true}, true
	}
	if strings.Contains(name, " ") {
		return dateSpanUnit{}, false
	}
	if unit, ok := dateDurationUnit(name); ok {
		return dateSpanUnit{dur: unit}, true
	}
	return dateSpanUnit{}, false
}

type dateSpanEnds struct {
	start, end string
	inclusive  bool
}

func dateSplitTwo(text, sep string) (string, string, bool) {
	at := strings.Index(text, sep)
	if at < 0 {
		return "", "", false
	}
	if strings.Contains(text[at+len(sep):], sep) {
		return "", "", false
	}
	return text[:at], text[at+len(sep):], true
}

func dateSpanEndsOf(phrase string, led bool) (dateSpanEnds, bool) {
	if strings.HasPrefix(phrase, "between ") {
		if a, b, ok := dateSplitTwo(phrase[8:], " and "); ok {
			return dateSpanEnds{a, b, false}, true
		}
	}
	if strings.HasPrefix(phrase, "from ") {
		if a, b, ok := dateSplitTwo(phrase[5:], " to "); ok {
			return dateSpanEnds{a, b, false}, true
		}
		if a, b, ok := dateSplitTwo(phrase[5:], " through "); ok {
			return dateSpanEnds{a, b, true}, true
		}
	}
	if led {
		return dateSpanEnds{}, false
	}
	if a, b, ok := dateSplitTwo(phrase, " through "); ok {
		return dateSpanEnds{a, b, true}, true
	}
	if a, b, ok := dateSplitTwo(phrase, " to "); ok {
		return dateSpanEnds{a, b, false}, true
	}
	return dateSpanEnds{}, false
}

func dateIsBareClock(phrase string) bool {
	atoms := dateAtomize(phrase)
	if len(atoms) == 1 {
		if atoms[0] == "noon" || atoms[0] == "midnight" {
			return true
		}
		if strings.Contains(atoms[0], ":") {
			_, _, ok := datesParseClockAtom(atoms[0])
			return ok
		}
		return false
	}
	if len(atoms) == 2 {
		if atoms[1] == "am" || atoms[1] == "pm" {
			_, _, ok := datesParseClockAtom(atoms[0])
			return ok
		}
	}
	return false
}

func dateParseSpanQuery(query string, zones dateTimeZones, now float64, zone dateZoneRef, ctx dateContext) (calcResult, bool) {
	phrase := query
	midpoint := strings.HasPrefix(phrase, "halfway ") || strings.HasPrefix(phrase, "midpoint ")
	if midpoint {
		if space := strings.IndexByte(phrase, ' '); space >= 0 {
			phrase = phrase[space+1:]
		}
	}
	whole := !midpoint && strings.HasPrefix(phrase, "whole ")
	if whole {
		phrase = phrase[6:]
	}
	var unit *dateSpanUnit
	led := false
	if at := strings.LastIndex(phrase, " in "); at >= 0 {
		if named, ok := dateSpanUnitByName(phrase[at+4:]); ok {
			unit = &named
			phrase = phrase[:at]
		}
	}
	if unit == nil {
		if space := strings.IndexByte(phrase, ' '); space >= 0 {
			if named, ok := dateSpanUnitByName(phrase[:space]); ok {
				unit = &named
				led = true
				phrase = phrase[space+1:]
			}
		}
	}
	ends, ok := dateSpanEndsOf(phrase, led)
	if !ok {
		return calcResult{}, false
	}
	start, ok := dateParseMoment(ends.start, zones, now, zone, dateBiasNearest)
	if !ok {
		return calcResult{}, false
	}
	end, ok := dateParseMoment(ends.end, zones, now, zone, dateBiasNearest)
	if !ok {
		return calcResult{}, false
	}
	combined := ends.start + ends.end
	if unit == nil && !start.hasTime && !end.hasTime && !dateHasLetter(combined) &&
		!strings.Contains(combined, "-") && !dateIsDottedDate(dateAtomize(ends.start)) {
		return calcResult{}, false
	}
	if dateIsBareClock(ends.start) && dateIsBareClock(ends.end) {
		sLocal, ok1 := zones.toLocal(start.utc, zone)
		eLocal, ok2 := zones.toLocal(end.utc, zone)
		nowLocal, ok3 := zones.toLocal(now, zone)
		if !ok1 || !ok2 || !ok3 {
			return calcResult{}, false
		}
		today := dateOfCivil(nowLocal)
		opening, ok1 := zones.fromLocal(dateCivilAt(today, sLocal.hour, sLocal.minute, 0), zone)
		closing, ok2 := zones.fromLocal(dateCivilAt(today, eLocal.hour, eLocal.minute, 0), zone)
		if !ok1 || !ok2 {
			return calcResult{}, false
		}
		if closing <= opening {
			nextDate, ok := dateAddDays(today, 1)
			if !ok {
				return calcResult{}, false
			}
			nextClosing, ok := zones.fromLocal(dateCivilAt(nextDate, eLocal.hour, eLocal.minute, 0), zone)
			if !ok {
				return calcResult{}, false
			}
			closing = nextClosing
		}
		start = dateMoment{opening, true}
		end = dateMoment{closing, true}
	}
	if midpoint {
		if unit != nil || ends.inclusive {
			return calcResult{}, false
		}
		if start.hasTime || end.hasTime {
			middle := dateMoment{start.utc + (end.utc-start.utc)/2.0, true}
			return dateMomentResult(zones, middle, zone, ctx)
		}
		sLocal, ok1 := zones.toLocal(start.utc, zone)
		eLocal, ok2 := zones.toLocal(end.utc, zone)
		if !ok1 || !ok2 {
			return calcResult{}, false
		}
		days := float64(dateDaysFromCivil(dateOfCivil(eLocal)) - dateDaysFromCivil(dateOfCivil(sLocal)))
		middleDate, ok := dateAddDays(dateOfCivil(sLocal), int64(math.Round(days/2.0)))
		if !ok {
			return calcResult{}, false
		}
		middle, ok := dateMomentAt(zones, middleDate, false, zone, 0, 0, 0)
		if !ok {
			return calcResult{}, false
		}
		return dateMomentResult(zones, middle, zone, ctx)
	}
	if ends.inclusive && !start.hasTime && !end.hasTime {
		shifted, ok := dateShiftMoment(zones, end, []dateDur{{1, dateDurDays}}, 1, zone)
		if !ok {
			return calcResult{}, false
		}
		end = dateMoment{shifted.utc, false}
	}
	if whole && unit == nil {
		return calcResult{}, false
	}
	if unit == nil {
		return dateDifferenceResult(start, end, zones, zone)
	}
	sLocal, ok1 := zones.toLocal(start.utc, zone)
	eLocal, ok2 := zones.toLocal(end.utc, zone)
	if !ok1 || !ok2 {
		return calcResult{}, false
	}
	sd, ed := dateOfCivil(sLocal), dateOfCivil(eLocal)
	if unit.workdays {
		count, ok := dateBusinessDaysBetween(sd, ed)
		if !ok {
			return calcResult{}, false
		}
		suffix := " workdays"
		if count == 1 || count == -1 {
			suffix = " workday"
		}
		text := dateNumberWithSuffix(float64(count), suffix)
		return calcResult{text, text}, true
	}
	var measured float64
	if unit.dur.subDay() {
		measured = (end.utc - start.utc) / unit.dur.seconds
	} else {
		days := float64(dateDaysFromCivil(ed) - dateDaysFromCivil(sd))
		if unit.dur.kind == dateDurUnitWeek {
			measured = days / 7.0
		} else {
			measured = days
		}
	}
	value := measured
	if whole {
		value = math.Trunc(measured)
	}
	word := unit.dur.plural
	if math.Abs(value) == 1.0 {
		word = unit.dur.singular
	}
	text := dateNumberWithSuffix(value, " "+word)
	return calcResult{text, text}, true
}

func dateHasAnyHolidayYear(lowered string) bool {
	_, _, ok := dateHolidayYear(lowered)
	return ok
}

func dateNamesBoundary(query string) bool {
	if !(strings.HasPrefix(query, "end ") || strings.HasPrefix(query, "start ") || strings.HasPrefix(query, "beginning ")) {
		return false
	}
	_, ok := dateParseBoundary(query)
	return ok
}

func dateBareMomentQuery(query string, zones dateTimeZones, now float64, zone dateZoneRef, ctx dateContext) (calcResult, bool) {
	moment, ok := dateParseMoment(query, zones, now, zone, dateBiasNearest)
	if !ok {
		return calcResult{}, false
	}
	return dateMomentResult(zones, moment, zone, ctx)
}

func dateEvaluateDateTime(raw string, zones dateTimeZones, ctx dateContext, home dateZoneRef) (calcResult, bool) {
	echo := dateTrim(raw)
	now := ctx.now
	lowered := dateFromNow(dateWithoutApostrophes(dateLowerText(echo)))
	if lowered == "" {
		return calcResult{}, false
	}
	signals := dateKeywordSignals(lowered)
	if signals&dateSigSynonym != 0 {
		lowered = dateCanonicalWords(lowered)
	}
	hasDigit := signals&dateSigDigit != 0
	hasUntil := signals&dateSigUntil != 0
	hasSince := signals&dateSigSince != 0
	hasArith := signals&dateSigArithmetic != 0 && signals&dateSigMoment != 0
	hasFromAgo := signals&dateSigFromAgo != 0
	hasIn := signals&dateSigIn != 0
	hasTimestamp := signals&dateSigTimestamp != 0
	hasSpan := signals&dateSigSpan != 0 && signals&dateSigMoment != 0
	isBareMoment := signals&dateSigAt != 0 || signals&dateSigNextOrLast != 0 ||
		(hasDigit && signals&dateSigMoment != 0 && dateHasAnyHolidayYear(lowered)) ||
		(hasDigit && signals&dateSigDayName != 0 && dateNamesADay(lowered)) ||
		datesLooksLikeISO(lowered) || dateNamesBoundary(lowered)
	if !(hasUntil || hasSince || hasArith || hasFromAgo || hasIn || isBareMoment || hasTimestamp || hasSpan) {
		return calcResult{}, false
	}
	query := dateJoinWords(dateWordsOf(lowered), " ")
	if hasTimestamp || (strings.HasSuffix(query, " to date") && datesLooksLikeISO(query)) {
		if result, ok := dateParseTimestampQuery(query, zones, now, home, ctx); ok {
			return result, true
		}
	}
	if hasUntil {
		for _, c := range []string{" until ", " till ", " til "} {
			if strings.Contains(query, c) {
				if result, ok := dateParseIntervalQuery(query, c, false, zones, now, home, ctx); ok {
					return result, true
				}
				break
			}
		}
	}
	if hasSince {
		if result, ok := dateParseIntervalQuery(query, " since ", true, zones, now, home, ctx); ok {
			return result, true
		}
	}
	if hasArith {
		if result, ok := dateParseArithmeticQuery(query, zones, now, home, ctx); ok {
			return result, true
		}
	}
	if hasSpan {
		if result, ok := dateParseSpanQuery(query, zones, now, home, ctx); ok {
			return result, true
		}
	}
	if hasFromAgo {
		if result, ok := dateParseOffsetQuery(query, zones, now, home, ctx); ok {
			return result, true
		}
	}
	if hasIn {
		if result, ok := dateParseWeekdayInQuery(query, zones, now, home, ctx); ok {
			return result, true
		}
	}
	if isBareMoment {
		if result, ok := dateBareMomentQuery(query, zones, now, home, ctx); ok {
			return result, true
		}
	}
	return calcResult{}, false
}

// --- Date facts ---

type datePeriodUnit int

const (
	datePeriodSeconds datePeriodUnit = iota
	datePeriodMinutes
	datePeriodHours
	datePeriodDays
	datePeriodWeeks
	datePeriodWorkdays
)

func datePeriodUnitByName(w string) (datePeriodUnit, bool) {
	switch w {
	case "seconds", "second":
		return datePeriodSeconds, true
	case "minutes", "minute", "mins":
		return datePeriodMinutes, true
	case "hours", "hour", "hrs":
		return datePeriodHours, true
	case "days", "day":
		return datePeriodDays, true
	case "weeks", "week":
		return datePeriodWeeks, true
	case "workdays", "workday", "weekdays", "businessdays":
		return datePeriodWorkdays, true
	}
	return 0, false
}

func dateWeekYearOf(d dateYMD) int {
	y := d.y
	if d.less(dateWeekStart(dateYMD{y, 1, 1})) {
		y--
	} else if !d.less(dateWeekStart(dateYMD{y + 1, 1, 1})) {
		y++
	}
	return y
}

func dateWeeksInWeekYear(y int) int {
	return int((dateDaysFromCivil(dateWeekStart(dateYMD{y + 1, 1, 1})) -
		dateDaysFromCivil(dateWeekStart(dateYMD{y, 1, 1}))) / 7)
}

func dateEvaluateFacts(raw string, zones dateTimeZones, ctx dateContext, zone dateZoneRef) (calcResult, bool) {
	if len([]rune(raw)) > 64 || !strings.Contains(raw, " ") {
		return calcResult{}, false
	}
	const starters = "wdabchmsWDABCHMS"
	rr := []rune(raw)
	if len(rr) > 0 && !strings.ContainsRune(starters, rr[0]) {
		return calcResult{}, false
	}
	query := dateJoinWords(dateWordsOf(dateLowerText(raw)), " ")
	var nowLocal dateCivil
	var today dateYMD
	haveNow := false
	ensureNow := func() bool {
		if !haveNow {
			c, ok := zones.toLocal(ctx.now, zone)
			if !ok {
				return false
			}
			nowLocal = c
			today = dateOfCivil(c)
			haveNow = true
		}
		return true
	}
	formatCard := func(value float64, suffix string) (calcResult, bool) {
		text := dateNumberWithSuffix(value, suffix)
		return calcResult{text, text}, true
	}

	// Counts over a period: "hours left in today", "days in february", "workdays in this month".
	{
		words := dateWordsOf(query)
		if len(words) >= 3 {
			if unit, ok := datePeriodUnitByName(words[0]); ok {
				at := 1
				remaining := words[at] == "left" || words[at] == "remaining"
				if remaining {
					at++
				}
				if at+1 < len(words) && words[at] == "in" {
					if !ensureNow() {
						return calcResult{}, false
					}
					phrase := dateJoinWordsRange(words, at+1, len(words), " ")
					var start, end dateYMD
					haveStart, haveEnd := false, false
					switch phrase {
					case "the year", "this year", "year":
						start = dateYMD{nowLocal.year, 1, 1}
						end = dateYMD{nowLocal.year + 1, 1, 1}
						haveStart, haveEnd = true, true
					case "the month", "this month", "month":
						start = dateYMD{nowLocal.year, nowLocal.month, 1}
						haveStart = true
						if next, ok := dateAddMonths(start, 1); ok {
							end, haveEnd = next, true
						}
					case "today", "the day":
						start = today
						haveStart = true
						if next, ok := dateAddDays(today, 1); ok {
							end, haveEnd = next, true
						}
					default:
						if len(phrase) == 4 && dateAllDigits(phrase) {
							if year, ok := datesParseIntFull(phrase); ok {
								start = dateYMD{year, 1, 1}
								end = dateYMD{year + 1, 1, 1}
								haveStart, haveEnd = true, true
							}
						} else {
							if first, ok := dateParseMoment("1 "+phrase, zones, ctx.now, zone, dateBiasNearest); ok {
								if firstLocal, ok := zones.toLocal(first.utc, zone); ok {
									start = dateYMD{firstLocal.year, firstLocal.month, 1}
									haveStart = true
									if next, ok := dateAddMonths(start, 1); ok {
										end, haveEnd = next, true
									}
								}
							}
						}
					}
					if haveStart && haveEnd {
						countsDays := unit == datePeriodDays || unit == datePeriodWeeks || unit == datePeriodWorkdays
						valid := true
						countStart := start
						if remaining {
							endInstant := dateEpochFromCivil(dateCivilAt(end, 0, 0, 0))
							if ctx.now >= endInstant {
								valid = false
							} else if countsDays {
								tomorrow, ok := dateAddDays(today, 1)
								if !ok {
									valid = false
								} else {
									countStart = tomorrow
								}
							} else {
								countStart = today
							}
						}
						if valid {
							var value float64
							if unit == datePeriodSeconds || unit == datePeriodMinutes || unit == datePeriodHours {
								factor := 1.0
								if unit == datePeriodMinutes {
									factor = 60
								} else if unit == datePeriodHours {
									factor = 3600
								}
								startInstant := dateEpochFromCivil(dateCivilAt(start, 0, 0, 0))
								if remaining {
									startInstant = ctx.now
								}
								endInstant := dateEpochFromCivil(dateCivilAt(end, 0, 0, 0))
								value = (endInstant - startInstant) / factor
								if value < 0 {
									value = 0
								}
							} else {
								days := float64(dateDaysFromCivil(end) - dateDaysFromCivil(countStart))
								if days < 0 {
									days = 0
								}
								if unit == datePeriodWorkdays {
									count, ok := dateBusinessDaysBetween(countStart, end)
									if !ok {
										return calcResult{}, false
									}
									value = float64(count)
								} else if unit == datePeriodWeeks {
									value = days / 7.0
								} else {
									value = days
								}
							}
							singular := "workday"
							switch unit {
							case datePeriodSeconds:
								singular = "second"
							case datePeriodMinutes:
								singular = "minute"
							case datePeriodHours:
								singular = "hour"
							case datePeriodDays:
								singular = "day"
							case datePeriodWeeks:
								singular = "week"
							}
							suffix := " " + singular
							if value != 1.0 {
								suffix += "s"
							}
							return formatCard(value, suffix)
						}
					}
				}
			}
		}
	}

	if strings.HasPrefix(query, "week ") {
		words := dateWordsOf(query)
		if len(words) == 2 || len(words) == 3 {
			if !ensureNow() {
				return calcResult{}, false
			}
			year := dateWeekYearOf(today)
			if week, ok := datesParseIntFull(words[1]); ok && week >= 1 && week <= 53 {
				yearOK := len(words) == 2
				if len(words) == 3 {
					var y int
					y, yearOK = datesParseIntFull(words[2])
					if yearOK {
						year = y
						yearOK = year >= 1 && year <= 9999
					}
				}
				if yearOK && week <= dateWeeksInWeekYear(year) {
					start, okStart := dateAddDays(dateWeekStart(dateYMD{year, 1, 1}), int64(week-1)*7)
					var end dateYMD
					okEnd := false
					if okStart {
						end, okEnd = dateAddDays(start, 6)
					}
					if okStart && okEnd {
						sc := dateCivilAt(start, 0, 0, 0)
						ec := dateCivilAt(end, 0, 0, 0)
						display := dateLocaleDateFormat(sc, 0, "ddd, d MMM", ctx) + " - " +
							dateLocaleDateFormat(ec, 0, "ddd, d MMM yyyy", ctx)
						copied := dateIsoDate(start) + " - " + dateIsoDate(end)
						return dateMakeResult(display, copied), true
					}
				}
			}
		}
	}

	phrases := []struct {
		phrase string
		fact   int
	}{
		{"what day of the year is it", 1}, {"what day of year is it", 1}, {"what week number is it", 0},
		{"what week of the year is it", 0}, {"what week is it", 0}, {"current week number", 0},
		{"week of the year", 0}, {"week of year", 0}, {"week of the month", 4}, {"week of month", 4},
		{"day of the month", 5}, {"day of month", 5}, {"day of the year", 1}, {"day of the week", 3},
		{"week number", 0}, {"day of year", 1}, {"day number", 1}, {"weekday", 3}, {"born on", 2},
		{"born", 2}, {"age of", 2}, {"age", 2},
	}
	fact := -1
	phraseLength := 0
	for _, p := range phrases {
		if query == p.phrase || (len(query) > len(p.phrase) && strings.HasPrefix(query, p.phrase) && query[len(p.phrase)] == ' ') {
			fact = p.fact
			phraseLength = len(p.phrase)
			break
		}
	}
	if fact < 0 {
		return calcResult{}, false
	}
	if !ensureNow() {
		return calcResult{}, false
	}
	rest := dateTrim(query[phraseLength:])
	if fact != 2 {
		for _, lead := range []string{"of ", "for ", "on "} {
			if strings.HasPrefix(rest, lead) {
				rest = rest[len(lead):]
				break
			}
		}
	}
	date := today
	if rest == "" {
		if fact == 2 {
			return calcResult{}, false
		}
	} else {
		named, ok := dateParseMoment(rest, zones, ctx.now, zone, dateBiasNearest)
		if !ok {
			return calcResult{}, false
		}
		namedLocal, ok := zones.toLocal(named.utc, zone)
		if !ok {
			return calcResult{}, false
		}
		date = dateOfCivil(namedLocal)
	}
	if fact == 3 {
		name := dateWeekdayName(dateCivilAt(date, 0, 0, 0), ctx)
		return dateMakeResult(name, name), true
	}
	if fact == 2 {
		run := 0
		writesYear := false
		for _, c := range rest {
			if c >= '0' && c <= '9' {
				run++
			} else {
				run = 0
			}
			if run == 4 {
				writesYear = true
				break
			}
		}
		if !writesYear || date.greater(today) {
			return calcResult{}, false
		}
		years := today.y - date.y
		if today.m < date.m || (today.m == date.m && today.d < date.d) {
			years--
		}
		suffix := " years"
		if years == 1 {
			suffix = " year"
		}
		return formatCard(float64(years), suffix)
	}
	value := 0
	switch fact {
	case 0:
		value = dateWeekOfYear(date)
	case 1:
		value = dateDayOfYear(date)
	case 4:
		first := dateYMD{date.y, date.m, 1}
		value = (dateDayOfYear(date)-1+dateWeekday(first)-1)/7 + 1
	default:
		value = date.d
	}
	return formatCard(float64(value), "")
}
