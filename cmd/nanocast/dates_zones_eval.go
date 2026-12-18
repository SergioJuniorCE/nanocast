package main

import (
	"strconv"
	"strings"
)

// dates_zones_eval.go ports the named-moment and time-zone query evaluators
// plus the top-level dates evaluate entry point from C++ src/dates.h.

func dateEvaluateNamedMoment(raw string, zones dateTimeZones, ctx dateContext, home dateZoneRef) (calcResult, bool) {
	for _, c := range raw {
		if !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
			return calcResult{}, false
		}
	}
	lowered := dateLowerText(raw)
	switch lowered {
	case "now", "today", "tomorrow", "yesterday":
		moment, ok := dateParseMoment(lowered, zones, ctx.now, home, dateBiasNearest)
		if !ok {
			return calcResult{}, false
		}
		return dateMomentResult(zones, moment, home, ctx)
	case "time":
		local, ok := zones.toLocal(ctx.now, home)
		if !ok {
			return calcResult{}, false
		}
		display := dateClockLocale(local, false, ctx)
		copied := dateIsoTime(local, false)
		return dateMakeResult(display, copied), true
	}
	return calcResult{}, false
}

// --- Time zones ---

func dateHasBlankChar(s string) bool {
	for _, c := range s {
		if dateBlank(c) {
			return true
		}
	}
	return false
}

// datesTzParseClock requires a colon unless an am/pm suffix is attached.
func datesTzParseClock(word string) (int, int, bool) {
	text := word
	meridiem := ""
	for _, suffix := range []string{"am", "pm"} {
		if strings.HasSuffix(text, suffix) {
			meridiem = suffix
			text = text[:len(text)-2]
		}
	}
	if text == "" {
		return 0, 0, false
	}
	colon := strings.IndexByte(text, ':')
	first, second := text, ""
	if colon >= 0 {
		first, second = text[:colon], text[colon+1:]
	}
	hour, ok := datesParseIntFull(first)
	if !ok {
		return 0, 0, false
	}
	minute := 0
	if colon >= 0 {
		minute, ok = datesParseIntFull(second)
		if !ok || minute < 0 || minute > 59 {
			return 0, 0, false
		}
	}
	if meridiem == "" {
		if !strings.Contains(text, ":") || hour < 0 || hour > 23 {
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

type dateTzDuration struct {
	count       int
	unitSeconds float64
}

func datesTzParseDuration(text string, impliesHours bool) (dateTzDuration, bool) {
	var compact []rune
	for _, c := range text {
		if !dateBlank(c) {
			compact = append(compact, c)
		}
	}
	digits := 0
	for digits < len(compact) && compact[digits] >= '0' && compact[digits] <= '9' {
		digits++
	}
	if digits == 0 {
		return dateTzDuration{}, false
	}
	count, ok := datesParseIntFull(string(compact[:digits]))
	if !ok || count >= 100000 {
		return dateTzDuration{}, false
	}
	suffix := string(compact[digits:])
	switch suffix {
	case "h", "hr", "hrs", "hour", "hours":
		return dateTzDuration{count, 3600}, true
	case "m", "min", "mins", "minute", "minutes":
		return dateTzDuration{count, 60}, true
	case "s", "sec", "secs", "second", "seconds":
		return dateTzDuration{count, 1}, true
	case "":
		if impliesHours {
			return dateTzDuration{count, 3600}, true
		}
	}
	return dateTzDuration{}, false
}

func dateIsDurationUnitWord(word string) bool {
	switch word {
	case "h", "hr", "hrs", "hour", "hours", "m", "min", "mins", "minute", "minutes",
		"s", "sec", "secs", "second", "seconds":
		return true
	}
	return false
}

func dateEndsInZoneOrDuration(tail string) bool {
	folded := dateFoldLower(tail)
	if _, ok := datesResolveZone(folded); ok {
		return true
	}
	if dateIsDurationUnitWord(folded) {
		return true
	}
	if _, ok := datesTzParseDuration(folded, true); ok {
		return true
	}
	return dateZoneAliasEndsWith(folded)
}

func dateEndsInZonePhrase(words []string) bool {
	maxLength := len(words)
	if maxLength > 6 {
		maxLength = 6
	}
	for length := 2; length <= maxLength; length++ {
		if _, ok := datesResolveZone(dateJoinWordsRange(words, len(words)-length, len(words), " ")); ok {
			return true
		}
	}
	return false
}

func dateWithoutFillers(words []string) []string {
	out := append([]string(nil), words...)
	if len(out) <= 2 {
		return out
	}
	if out[0] == "local" && out[1] == "time" {
		out = out[1:]
	} else if len(out) >= 2 && out[len(out)-2] == "local" && out[len(out)-1] == "time" {
		out = out[:len(out)-2]
	}
	if len(out) > 0 && out[0] == "time" && len(out) > 2 {
		if len(out) > 1 && out[1] == "now" {
			out = append(out[:1], out[2:]...)
		} else if out[len(out)-1] == "now" {
			out = out[:len(out)-1]
		}
	}
	return out
}

func dateStripsZoneConnector(lead, next string) bool {
	if lead == "timezone" {
		return next == "in"
	}
	if lead == "hora" {
		return next == "in" || next == "en" || next == "de"
	}
	return false
}

func dateCurrentTimeQuery(words []string) (string, bool) {
	if len(words) > 0 && (words[0] == "time" || words[0] == "timezone" || words[0] == "hora") {
		place := append([]string(nil), words[1:]...)
		if len(place) > 0 && dateStripsZoneConnector(words[0], place[0]) {
			place = place[1:]
		}
		if _, ok := datesResolveZone(dateJoinWords(place, " ")); ok {
			return "time in " + dateJoinWords(place, " "), true
		}
	}
	toAt := -1
	for i, w := range words {
		if w == "to" {
			toAt = i
			break
		}
	}
	destination := len(words)
	if toAt >= 0 {
		destination = toAt
	}
	place := append([]string(nil), words[:destination]...)
	if len(place) >= 2 && place[len(place)-2] == "time" && place[len(place)-1] == "zone" {
		place = place[:len(place)-2]
	} else if len(place) > 0 && (place[len(place)-1] == "time" || place[len(place)-1] == "timezone") {
		place = place[:len(place)-1]
	} else {
		return "", false
	}
	if _, ok := datesResolveZone(dateJoinWords(place, " ")); !ok {
		return "", false
	}
	if destination >= len(words) {
		return "time in " + dateJoinWords(place, " "), true
	}
	target := append([]string(nil), words[destination+1:]...)
	if _, ok := datesResolveZone(dateJoinWords(target, " ")); !ok {
		return "", false
	}
	return "time " + dateJoinWords(place, " ") + " to " + dateJoinWords(target, " "), true
}

func dateWhenQuery(words []string) (string, bool) {
	when := -1
	for i, w := range words {
		if w == "when" {
			when = i
			break
		}
	}
	if when < 0 {
		return "", false
	}
	isFiller := func(w string) bool {
		return w == "what" || w == "whats" || w == "is" || w == "it" || w == "its" || w == "it's" || w == "it\u2019s"
	}
	var asked []string
	for i := 0; i < when; i++ {
		if !isFiller(words[i]) {
			asked = append(asked, words[i])
		}
	}
	if len(asked) == 0 || asked[0] != "time" {
		return "", false
	}
	asked = asked[1:]
	if len(asked) > 0 && (asked[0] == "in" || asked[0] == "at") {
		asked = asked[1:]
	}
	var given []string
	for i := when + 1; i < len(words); i++ {
		if !isFiller(words[i]) && words[i] != "in" && words[i] != "at" {
			given = append(given, words[i])
		}
	}
	if len(asked) == 0 || len(given) < 2 {
		return "", false
	}
	if _, ok := datesResolveZone(dateJoinWords(asked, " ")); !ok {
		return "", false
	}
	return dateJoinWords(given, " ") + " in " + dateJoinWords(asked, " "), true
}

func dateCurrentDateQuery(words []string, zones dateTimeZones, ctx dateContext) (calcResult, bool) {
	place := append([]string(nil), words...)
	if len(place) > 0 && place[0] == "date" {
		place = place[1:]
		if len(place) > 0 && (place[0] == "in" || place[0] == "at") {
			place = place[1:]
		}
	} else if len(place) > 0 && place[len(place)-1] == "date" {
		place = place[:len(place)-1]
	} else {
		return calcResult{}, false
	}
	if len(place) == 0 {
		return calcResult{}, false
	}
	zone, ok := datesResolveZone(dateJoinWords(place, " "))
	if !ok {
		return calcResult{}, false
	}
	local, ok := zones.toLocal(ctx.now, zone)
	if !ok {
		return calcResult{}, false
	}
	display := dateLongDate(local, ctx)
	copied := dateIsoDate(dateOfCivil(local))
	return dateMakeResult(display, copied), true
}

func dateZonePair(words []string) (dateZoneRef, dateZoneRef, bool) {
	joiner := -1
	for i, w := range words {
		if w == "and" || w == "&" {
			joiner = i
			break
		}
	}
	if joiner >= 0 {
		first, ok1 := datesResolveZone(dateJoinWordsRange(words, 0, joiner, " "))
		second, ok2 := datesResolveZone(dateJoinWordsRange(words, joiner+1, len(words), " "))
		if ok1 && ok2 {
			return first, second, true
		}
		return dateZoneRef{}, dateZoneRef{}, false
	}
	if len(words) < 2 {
		return dateZoneRef{}, dateZoneRef{}, false
	}
	for split := 1; split < len(words); split++ {
		first, ok1 := datesResolveZone(dateJoinWordsRange(words, 0, split, " "))
		second, ok2 := datesResolveZone(dateJoinWordsRange(words, split, len(words), " "))
		if ok1 && ok2 {
			return first, second, true
		}
	}
	return dateZoneRef{}, dateZoneRef{}, false
}

func dateOffsetBetweenQuery(query string, zones dateTimeZones, ctx dateContext, home dateZoneRef) (calcResult, bool) {
	words := dateWordsOf(query)
	if len(words) > 0 && words[0] == "time" {
		words = words[1:]
	}
	if len(words) < 2 || (words[0] != "diff" && words[0] != "difference") {
		return calcResult{}, false
	}
	words = words[1:]
	if len(words) > 0 && words[0] == "between" {
		words = words[1:]
	}
	from := home
	var to dateZoneRef
	if first, second, ok := dateZonePair(words); ok {
		from, to = first, second
	} else if single, ok := datesResolveZone(dateJoinWords(words, " ")); ok {
		to = single
	} else {
		return calcResult{}, false
	}
	minutes := (zones.offsetSeconds(ctx.now, to) - zones.offsetSeconds(ctx.now, from)) / 60
	sign := "+"
	if minutes < 0 {
		sign = "-"
	}
	absMinutes := minutes
	if absMinutes < 0 {
		absMinutes = -absMinutes
	}
	whole := absMinutes / 60
	part := absMinutes % 60
	text := sign + strconv.Itoa(whole) + "h"
	if part != 0 {
		text += " " + strconv.Itoa(part) + "m"
	}
	targetLocal, ok := zones.toLocal(ctx.now, to)
	if !ok {
		return calcResult{}, false
	}
	display := dateClockLocale(targetLocal, false, ctx) + " (" + text + ")"
	return dateMakeResult(display, text), true
}

type dateSourceMoment struct {
	utc  float64
	zone dateZoneRef
}

func dateSourceMomentOf(input []string, allowZoneConnector bool, zones dateTimeZones, ctx dateContext, home dateZoneRef) (dateSourceMoment, bool) {
	var words []string
	for _, w := range input {
		if w == "what" || w == "whats" || w == "the" || w == "is" || w == "it" || w == "current" {
			continue
		}
		words = append(words, w)
	}
	var ahead *dateTzDuration
	for i := len(words); i > 0; i-- {
		if words[i-1] != "in" && words[i-1] != "at" {
			continue
		}
		if i < len(words) {
			if duration, ok := datesTzParseDuration(dateJoinWordsRange(words, i, len(words), " "), false); ok {
				ahead = &duration
				words = words[:i-1]
			}
		}
		break
	}
	if len(words) == 0 {
		return dateSourceMoment{}, false
	}
	head := words[0]
	rest := append([]string(nil), words[1:]...)
	if len(rest) > 0 && (rest[0] == "am" || rest[0] == "pm") {
		if strings.HasSuffix(head, "am") || strings.HasSuffix(head, "pm") {
			return dateSourceMoment{}, false
		}
		head += rest[0]
		rest = rest[1:]
	}
	if !(head == "time" || head == "now" || head == "clock") {
		if _, _, ok := datesTzParseClock(head); !ok {
			return dateSourceMoment{}, false
		}
	}
	if allowZoneConnector && len(rest) > 0 && (rest[0] == "in" || rest[0] == "at") {
		rest = rest[1:]
		if len(rest) == 0 {
			return dateSourceMoment{}, false
		}
	}
	zone := home
	if len(rest) > 0 {
		resolved, ok := datesResolveZone(dateJoinWords(rest, " "))
		if !ok {
			return dateSourceMoment{}, false
		}
		zone = resolved
	}
	if head == "time" || head == "now" || head == "clock" {
		utc := ctx.now
		if ahead != nil {
			utc += float64(ahead.count) * ahead.unitSeconds
		}
		return dateSourceMoment{utc, zone}, true
	}
	hour, minute, ok := datesTzParseClock(head)
	if !ok {
		return dateSourceMoment{}, false
	}
	nowLocal, ok := zones.toLocal(ctx.now, zone)
	if !ok {
		return dateSourceMoment{}, false
	}
	today := dateOfCivil(nowLocal)
	utc, ok := zones.fromLocal(dateCivilAt(today, hour, minute, 0), zone)
	if !ok {
		return dateSourceMoment{}, false
	}
	back, ok := zones.toLocal(utc, zone)
	if !ok || back.year != today.y || back.month != today.m || back.day != today.d ||
		back.hour != hour || back.minute != minute {
		return dateSourceMoment{}, false
	}
	if ahead != nil {
		utc += float64(ahead.count) * ahead.unitSeconds
	}
	return dateSourceMoment{utc, zone}, true
}

func dateSplitOffsetQuery(query string) (string, float64) {
	for _, separator := range []string{" + ", " - "} {
		at := strings.LastIndex(query, separator)
		if at < 0 {
			continue
		}
		tail := query[at+len(separator):]
		if duration, ok := datesTzParseDuration(tail, true); ok {
			sign := 1.0
			if separator == " - " {
				sign = -1
			}
			return query[:at], sign * float64(duration.count) * duration.unitSeconds
		}
	}
	return query, 0
}

func dateDayOffsetNote(sourceLocal, targetLocal dateCivil) string {
	days := dateDaysFromCivil(dateOfCivil(targetLocal)) - dateDaysFromCivil(dateOfCivil(sourceLocal))
	switch {
	case days == 0:
		return ""
	case days == 1:
		return " (tomorrow)"
	case days == -1:
		return " (yesterday)"
	case days > 1:
		return " (in " + strconv.FormatInt(days, 10) + " days)"
	default:
		return " (" + strconv.FormatInt(-days, 10) + " days ago)"
	}
}

func dateHintsAtClock(text string) bool {
	lower := dateLowerText(text)
	var previous, beforePrevious rune
	for _, c := range lower {
		if c == ':' {
			return true
		}
		if c == 'm' && (previous == 'a' || previous == 'p') &&
			((beforePrevious >= '0' && beforePrevious <= '9') || beforePrevious == ' ') {
			return true
		}
		beforePrevious = previous
		previous = c
	}
	return false
}

func dateSplitTarget(words []string, home dateZoneRef) ([]string, dateZoneRef) {
	for i := len(words); i > 0; i-- {
		if words[i-1] != "in" && words[i-1] != "to" {
			continue
		}
		if i == 1 {
			continue
		}
		tail := words[i:]
		if zone, ok := datesResolveZone(dateJoinWords(tail, " ")); ok {
			head := append([]string(nil), words[:i-1]...)
			return head, zone
		}
		break
	}
	return words, home
}

func dateClockTokens(words []string) []string {
	var tokens []string
	for _, word := range words {
		if word == "at" || word == "on" {
			continue
		}
		if (word == "am" || word == "pm") && len(tokens) > 0 {
			last := tokens[len(tokens)-1]
			if _, _, ok1 := datesTzParseClock(last); ok1 {
				if _, _, ok2 := datesTzParseClock(last + word); ok2 {
					tokens[len(tokens)-1] += word
					continue
				}
			}
		}
		tokens = append(tokens, word)
	}
	return tokens
}

func dateSplitHyphen(word string) []string {
	r := []rune(word)
	at := -1
	var sep rune
	for i, c := range r {
		if c == '-' || c == 0x2013 {
			at, sep = i, c
			break
		}
	}
	if at < 0 {
		return []string{word}
	}
	if strings.ContainsRune(string(r[at+1:]), sep) {
		return []string{word}
	}
	left, right := string(r[:at]), string(r[at+1:])
	if _, _, ok := datesTzParseClock(left); !ok {
		return []string{word}
	}
	if _, _, ok := datesTzParseClock(right); !ok {
		return []string{word}
	}
	return []string{left, "-", right}
}

func dateExtractZone(tokens []string, minimumRest int, accept func(dateZoneRef, []string) (calcResult, bool)) (calcResult, bool) {
	if len(tokens) <= minimumRest {
		return calcResult{}, false
	}
	maxLength := len(tokens) - minimumRest
	if maxLength > 3 {
		maxLength = 3
	}
	for length := maxLength; length >= 1; length-- {
		for start := len(tokens) - length + 1; start > 0; start-- {
			at := start - 1
			zone, ok := datesResolveZone(dateJoinWordsRange(tokens, at, at+length, " "))
			if !ok {
				continue
			}
			var rest []string
			for i := 0; i < len(tokens); i++ {
				if i < at || i >= at+length {
					rest = append(rest, tokens[i])
				}
			}
			if result, ok := accept(zone, rest); ok {
				return result, true
			}
		}
	}
	return calcResult{}, false
}

func dateDayAndClock(words []string) (string, bool) {
	if len(words) == 0 {
		return "", false
	}
	clock := ""
	var day []string
	if _, _, ok := datesTzParseClock(words[len(words)-1]); ok {
		clock = words[len(words)-1]
		day = append([]string(nil), words[:len(words)-1]...)
	} else if _, _, ok := datesTzParseClock(words[0]); ok {
		clock = words[0]
		day = append([]string(nil), words[1:]...)
	} else {
		return "", false
	}
	if len(day) == 0 {
		return "", false
	}
	return dateJoinWords(day, " ") + " at " + clock, true
}

func dateDatedMomentQuery(query string, zones dateTimeZones, ctx dateContext, home dateZoneRef) (calcResult, bool) {
	zoneQuery, offsetSeconds := dateSplitOffsetQuery(query)
	words := dateWordsOf(zoneQuery)
	if len(words) < 3 {
		return calcResult{}, false
	}
	head, target := dateSplitTarget(words, home)
	tokens := dateClockTokens(head)
	if len(tokens) < 3 {
		return calcResult{}, false
	}
	hasClock := false
	for _, token := range tokens {
		if _, _, ok := datesTzParseClock(token); ok {
			hasClock = true
		}
	}
	if !hasClock {
		return calcResult{}, false
	}
	return dateExtractZone(tokens, 2, func(sourceZone dateZoneRef, rest []string) (calcResult, bool) {
		phrase, ok := dateDayAndClock(rest)
		if !ok {
			return calcResult{}, false
		}
		moment, ok := dateParseMoment(phrase, zones, ctx.now, sourceZone, dateBiasNearest)
		if !ok || !moment.hasTime {
			return calcResult{}, false
		}
		instant := moment.utc + offsetSeconds
		if _, ok1 := zones.toLocal(instant, sourceZone); !ok1 {
			return calcResult{}, false
		}
		targetLocal, ok2 := zones.toLocal(instant, target)
		if !ok2 {
			return calcResult{}, false
		}
		display := dateLongDate(targetLocal, ctx) + " " + dateClockLocale(targetLocal, false, ctx)
		copied := datePlainMoment(targetLocal, true, false)
		return dateMakeResult(display, copied), true
	})
}

func dateClockRangeQuery(query string, zones dateTimeZones, ctx dateContext, home dateZoneRef) (calcResult, bool) {
	var words []string
	for _, w := range dateWordsOf(query) {
		words = append(words, dateSplitHyphen(w)...)
	}
	if len(words) < 3 {
		return calcResult{}, false
	}
	head, target := dateSplitTarget(words, home)
	tokens := dateClockTokens(head)
	start := -1
	for i := 0; i+2 < len(tokens); i++ {
		_, _, ok1 := datesTzParseClock(tokens[i])
		_, _, ok3 := datesTzParseClock(tokens[i+2])
		if ok1 && (tokens[i+1] == "-" || tokens[i+1] == "to" || tokens[i+1] == "until") && ok3 {
			start = i
			break
		}
	}
	if start < 0 {
		return calcResult{}, false
	}
	firstClock, lastClock := tokens[start], tokens[start+2]
	tokens = append(append([]string(nil), tokens[:start]...), tokens[start+3:]...)
	span := func(sourceZone dateZoneRef, day []string) (calcResult, bool) {
		if sourceZone.key == target.key {
			return calcResult{}, false
		}
		phrase := "today"
		if len(day) > 0 {
			phrase = dateJoinWords(day, " ")
		}
		beginMoment, ok := dateParseMoment(phrase+" at "+firstClock, zones, ctx.now, sourceZone, dateBiasNearest)
		if !ok {
			return calcResult{}, false
		}
		endMoment, ok := dateParseMoment(phrase+" at "+lastClock, zones, ctx.now, sourceZone, dateBiasNearest)
		if !ok || !beginMoment.hasTime || !endMoment.hasTime {
			return calcResult{}, false
		}
		beginUtc, endUtc := beginMoment.utc, endMoment.utc
		if endUtc <= beginUtc {
			endLocal, ok := zones.toLocal(endUtc, sourceZone)
			if !ok {
				return calcResult{}, false
			}
			nextDate, ok := dateAddDays(dateOfCivil(endLocal), 1)
			if !ok {
				return calcResult{}, false
			}
			nextUtc, ok := zones.fromLocal(dateCivilAt(nextDate, endLocal.hour, endLocal.minute, 0), sourceZone)
			if !ok {
				return calcResult{}, false
			}
			wantedHour, wantedMinute, okWanted := datesTzParseClock(lastClock)
			check, ok := zones.toLocal(nextUtc, sourceZone)
			if !ok || !okWanted || check.hour != wantedHour || check.minute != wantedMinute {
				return calcResult{}, false
			}
			endUtc = nextUtc
		}
		beginSource, ok1 := zones.toLocal(beginUtc, sourceZone)
		beginTarget, ok2 := zones.toLocal(beginUtc, target)
		endTarget, ok3 := zones.toLocal(endUtc, target)
		if !ok1 || !ok2 || !ok3 {
			return calcResult{}, false
		}
		note := dateDayOffsetNote(beginSource, beginTarget)
		lead := ""
		if len(day) > 0 {
			lead = dateLongDate(beginTarget, ctx) + ", "
		}
		answer := lead + dateClockLocale(beginTarget, false, ctx) + " \u2013 " + dateClockLocale(endTarget, false, ctx)
		copied := ""
		if len(day) > 0 {
			copied = dateIsoDate(dateOfCivil(beginTarget)) + " "
		}
		copied += dateIsoTime(beginTarget, false) + " - " + dateIsoTime(endTarget, false)
		if len(day) == 0 {
			return dateMakeResult(answer+note, copied), true
		}
		return dateMakeResult(answer, copied), true
	}
	if result, ok := dateExtractZone(tokens, 0, span); ok {
		return result, true
	}
	return span(home, tokens)
}

func dateWorldClockQuery(query string, zones dateTimeZones, ctx dateContext, home dateZoneRef) (calcResult, bool) {
	if len([]rune(query)) > 128 || !strings.Contains(query, ",") {
		return calcResult{}, false
	}
	connector := -1
	for _, sep := range []string{" in ", " to "} {
		at := strings.LastIndex(query, sep)
		if at >= 0 && (connector < 0 || at > connector) {
			connector = at
		}
	}
	if connector < 0 {
		return calcResult{}, false
	}
	head := query[:connector]
	body := query[connector+4:]
	replaced := strings.ReplaceAll(body, " and ", ",")
	rawPlaces := strings.Split(replaced, ",")
	places := make([]string, len(rawPlaces))
	for i, p := range rawPlaces {
		places[i] = dateTrim(p)
	}
	if len(places) < 2 || len(places) > 6 {
		return calcResult{}, false
	}
	shown, copied := "", ""
	for _, place := range places {
		if place == "" {
			return calcResult{}, false
		}
		answer, ok := dateEvaluateTimeZone(head+" in "+place, zones, ctx, home)
		if !ok {
			return calcResult{}, false
		}
		zone, ok := datesResolveZone(place)
		label := place
		if ok {
			label = zone.label
		}
		if shown != "" {
			shown += " \u00b7 "
			copied += ", "
		}
		shown += answer.display
		copied += label + " " + answer.copy
	}
	return dateMakeResult(shown, copied), true
}

func dateEvaluateTimeZone(rawIn string, zones dateTimeZones, ctx dateContext, home dateZoneRef) (calcResult, bool) {
	raw := dateTrim(rawIn)
	if len([]rune(raw)) > 128 || !dateHasBlankChar(raw) {
		return calcResult{}, false
	}
	inputWords := dateWordsOf(raw)
	typedWords := make([]string, len(inputWords))
	for i, w := range inputWords {
		typedWords[i] = dateLowerText(w)
	}
	lowerWords := dateWithoutFillers(typedWords)
	if !slicesEqualStrings(lowerWords, typedWords) {
		return dateEvaluateTimeZone(dateJoinWords(lowerWords, " "), zones, ctx, home)
	}
	if q, ok := dateWhenQuery(lowerWords); ok {
		return dateEvaluateTimeZone(q, zones, ctx, home)
	}
	if q, ok := dateCurrentTimeQuery(lowerWords); ok {
		return dateEvaluateTimeZone(q, zones, ctx, home)
	}
	if date, ok := dateCurrentDateQuery(lowerWords, zones, ctx); ok {
		return date, true
	}
	if strings.Contains(raw, ",") {
		if list, ok := dateWorldClockQuery(dateLowerText(raw), zones, ctx, home); ok {
			return list, true
		}
	}
	if dateHintsAtClock(raw) {
		if r, ok := dateClockRangeQuery(dateLowerText(raw), zones, ctx, home); ok {
			return r, true
		}
		if dated, ok := dateDatedMomentQuery(dateLowerText(raw), zones, ctx, home); ok {
			return dated, true
		}
	}
	if len(inputWords) < 2 {
		return calcResult{}, false
	}
	hasConnector := false
	for _, w := range lowerWords {
		if w == "in" || w == "to" || w == "at" || w == "diff" || w == "difference" {
			hasConnector = true
		}
	}
	_, _, clockOK := datesTzParseClock(lowerWords[0])
	startsClock := clockOK
	if !startsClock && len(lowerWords) >= 2 {
		_, _, startsClock = datesTzParseClock(lowerWords[0] + lowerWords[1])
	}
	if !hasConnector && !startsClock {
		return calcResult{}, false
	}
	if !dateEndsInZoneOrDuration(lowerWords[len(lowerWords)-1]) && !dateEndsInZonePhrase(lowerWords) {
		return calcResult{}, false
	}
	query := dateLowerText(raw)
	if query == "" {
		return calcResult{}, false
	}
	if diff, ok := dateOffsetBetweenQuery(query, zones, ctx, home); ok {
		return diff, true
	}
	zoneQuery, offsetSeconds := dateSplitOffsetQuery(query)
	words := dateWordsOf(zoneQuery)
	if len(words) < 2 {
		return calcResult{}, false
	}
	var target dateZoneRef
	var leading []string
	var ahead *dateTzDuration
	connector := len(words)
	for i := len(words); i > 0; i-- {
		if words[i-1] == "in" || words[i-1] == "to" || words[i-1] == "at" {
			connector = i - 1
			break
		}
	}
	if connector < len(words) {
		targetWords := words[connector+1:]
		if len(targetWords) == 0 {
			return calcResult{}, false
		}
		if zone, ok := datesResolveZone(dateJoinWords(targetWords, " ")); ok {
			target = zone
		} else if duration, ok := datesTzParseDuration(dateJoinWords(targetWords, " "), false); ok {
			target = home
			ahead = &duration
		} else {
			return calcResult{}, false
		}
		leading = append([]string(nil), words[:connector]...)
	} else {
		sourceWords := append([]string(nil), words...)
		if len(sourceWords) >= 2 && (sourceWords[1] == "am" || sourceWords[1] == "pm") {
			meridiem := sourceWords[1]
			sourceWords = append(sourceWords[:1], sourceWords[2:]...)
			sourceWords[0] += meridiem
		}
		if _, _, ok := datesTzParseClock(sourceWords[0]); !ok {
			return calcResult{}, false
		}
		zoneWords := sourceWords[1:]
		if _, ok := datesResolveZone(dateJoinWords(zoneWords, " ")); !ok {
			return calcResult{}, false
		}
		leading = sourceWords
		target = home
	}
	source, ok := dateSourceMomentOf(leading, ahead == nil, zones, ctx, home)
	if !ok {
		return calcResult{}, false
	}
	if ahead != nil {
		source.utc += float64(ahead.count) * ahead.unitSeconds
	}
	source.utc += offsetSeconds
	sourceLocal, ok1 := zones.toLocal(source.utc, source.zone)
	targetLocal, ok2 := zones.toLocal(source.utc, target)
	if !ok1 || !ok2 {
		return calcResult{}, false
	}
	note := dateDayOffsetNote(sourceLocal, targetLocal)
	display := dateClockLocale(targetLocal, false, ctx) + note
	copied := dateIsoTime(targetLocal, false)
	return dateMakeResult(display, copied), true
}

func slicesEqualStrings(a, b []string) bool {
	if len(a) != len(b) {
		return false
	}
	for i := range a {
		if a[i] != b[i] {
			return false
		}
	}
	return true
}

var dateVocab = map[string]bool{
	"now": true, "today": true, "tomorrow": true, "yesterday": true, "time": true, "timezone": true, "hora": true, "date": true, "clock": true,
	"what": true, "whats": true, "when": true, "is": true, "it": true, "its": true, "it's": true, "it\u2019s": true, "current": true,
	"next": true, "last": true, "this": true, "previous": true, "end": true, "start": true, "beginning": true, "new": true,
	"of": true, "for": true, "on": true, "in": true, "at": true, "to": true, "till": true, "until": true, "til": true, "since": true, "from": true,
	"after": true, "before": true, "between": true, "through": true, "ago": true, "and": true, "local": true, "zone": true, "diff": true, "difference": true,
	"week": true, "weeks": true, "day": true, "days": true, "month": true, "months": true, "year": true, "years": true, "hour": true, "hours": true,
	"minute": true, "minutes": true, "min": true, "mins": true, "second": true, "seconds": true, "sec": true, "secs": true, "mo": true, "yr": true, "wk": true,
	"weekday": true, "weekdays": true, "weekend": true, "workday": true, "workdays": true, "businessday": true, "businessdays": true,
	"left": true, "remaining": true, "number": true, "born": true, "age": true, "unix": true, "timestamp": true, "iso": true, "iso8601": true,
	"noon": true, "midnight": true, "midday": true, "am": true, "pm": true,
	"sunday": true, "monday": true, "tuesday": true, "wednesday": true, "thursday": true, "friday": true, "saturday": true,
	"sun": true, "mon": true, "tue": true, "tues": true, "wed": true, "thu": true, "thurs": true, "fri": true, "sat": true,
	"january": true, "february": true, "march": true, "april": true, "may": true, "june": true, "july": true, "august": true,
	"september": true, "october": true, "november": true, "december": true,
	"jan": true, "feb": true, "mar": true, "apr": true, "jun": true, "jul": true, "aug": true, "sep": true, "sept": true, "oct": true, "nov": true, "dec": true,
	"christmas": true, "xmas": true, "boxing": true, "nye": true, "halloween": true, "valentine": true, "valentines": true,
	"orthodox": true, "easter": true, "pascha": true, "good": true, "holy": true,
	"en": true, "de": true,
}

// dateQueryLooksLikely is a cheap conservative gate: it rejects ordinary app
// searches before paying for the home-zone syscall or grammar checks. It must
// only return false when no date/duration/time-zone evaluator can match.
func dateQueryLooksLikely(query string) bool {
	for _, c := range query {
		if (c >= '0' && c <= '9') || c == ':' || c == '/' || c == '-' || c == '+' || c == '.' || c == ',' {
			return true
		}
	}
	var word [32]byte
	n := 0
	checkWord := func() bool {
		if n == 0 {
			return false
		}
		return dateVocab[string(word[:n])]
	}
	for _, c := range query {
		if dateBlank(c) {
			if checkWord() {
				return true
			}
			n = 0
			continue
		}
		if c >= 'A' && c <= 'Z' {
			c = c - 'A' + 'a'
		}
		if n >= len(word) {
			return true // very long word: let the full parser decide
		}
		word[n] = byte(c)
		n++
	}
	return checkWord()
}

// datesEvaluate is the calculator's answer for a date, duration, timestamp or
// time zone phrase.
func datesEvaluate(query string, ctx dateContext) (calcResult, bool) {
	trimmed := dateTrim(query)
	if trimmed == "" {
		return calcResult{}, false
	}
	allLetters := true
	for _, c := range trimmed {
		if !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
			allLetters = false
			break
		}
	}
	isNamed := false
	if allLetters {
		switch dateLowerText(trimmed) {
		case "now", "today", "tomorrow", "yesterday", "time":
			isNamed = true
		}
	}
	if !isNamed && !dateQueryLooksLikely(trimmed) {
		return calcResult{}, false
	}
	zones := ctx.zones
	if zones == nil {
		zones = platformTimeZones()
		ctx.zones = zones
	}
	home := zones.home()
	if named, ok := dateEvaluateNamedMoment(trimmed, zones, ctx, home); ok {
		return named, true
	}
	if fact, ok := dateEvaluateFacts(trimmed, zones, ctx, home); ok {
		return fact, true
	}
	if date, ok := dateEvaluateDateTime(trimmed, zones, ctx, home); ok {
		return date, true
	}
	if zone, ok := dateEvaluateTimeZone(trimmed, zones, ctx, home); ok {
		return zone, true
	}
	return calcResult{}, false
}
