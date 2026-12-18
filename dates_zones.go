package main

import "strings"

// dates_zones.go resolves city and time zone phrases to Windows zone keys
// and labels, porting the zone table and generated city lookup from C++.

func dateZoneGroupByKey(key string) (dateZoneGroup, bool) {
	for _, g := range dateZones {
		if strings.EqualFold(g.key, key) {
			return g, true
		}
	}
	return dateZoneGroup{}, false
}

func datesParseOffsetZone(phrase string) (dateZoneRef, bool) {
	if len(phrase) <= 4 {
		return dateZoneRef{}, false
	}
	if !(strings.HasPrefix(phrase, "utc") || strings.HasPrefix(phrase, "gmt")) {
		return dateZoneRef{}, false
	}
	sign := phrase[3]
	if sign != '+' && sign != '-' {
		return dateZoneRef{}, false
	}
	body := phrase[4:]
	hs, ms := body, ""
	hasColon := false
	if colon := strings.IndexByte(body, ':'); colon >= 0 {
		hs, ms, hasColon = body[:colon], body[colon+1:], true
	}
	if hs == "" || len(hs) > 2 {
		return dateZoneRef{}, false
	}
	for i := 0; i < len(hs); i++ {
		if hs[i] < '0' || hs[i] > '9' {
			return dateZoneRef{}, false
		}
	}
	hours := 0
	for i := 0; i < len(hs); i++ {
		hours = hours*10 + int(hs[i]-'0')
	}
	if hours > 14 {
		return dateZoneRef{}, false
	}
	minutes := 0
	if hasColon {
		if len(ms) != 2 {
			return dateZoneRef{}, false
		}
		for i := 0; i < 2; i++ {
			if ms[i] < '0' || ms[i] > '9' {
				return dateZoneRef{}, false
			}
		}
		minutes = int(ms[0]-'0')*10 + int(ms[1]-'0')
		if minutes >= 60 {
			return dateZoneRef{}, false
		}
	}
	pad2 := func(v int) string {
		if v < 10 {
			return "0" + itoaDate(v)
		}
		return itoaDate(v)
	}
	key := "UTC" + string(sign) + pad2(hours) + ":" + pad2(minutes)
	label := "UTC" + string(sign) + itoaDate(hours)
	if minutes != 0 {
		label += ":" + pad2(minutes)
	}
	return dateZoneRef{key: key, label: label}, true
}

func itoaDate(v int) string {
	if v == 0 {
		return "0"
	}
	neg := v < 0
	if neg {
		v = -v
	}
	var buf [20]byte
	i := len(buf)
	for v > 0 {
		i--
		buf[i] = byte('0' + v%10)
		v /= 10
	}
	if neg {
		i--
		buf[i] = '-'
	}
	return string(buf[i:])
}

func datesParseCanonicalOffsetKey(key string) (int, bool) {
	if len(key) < 7 || !strings.HasPrefix(key, "UTC") {
		return 0, false
	}
	sign := key[3]
	if sign != '+' && sign != '-' {
		return 0, false
	}
	rest := key[4:]
	colon := strings.IndexByte(rest, ':')
	if colon <= 0 || colon == len(rest)-1 {
		return 0, false
	}
	h, ok1 := datesParseIntFull(rest[:colon])
	m, ok2 := datesParseIntFull(rest[colon+1:])
	if !ok1 || !ok2 {
		return 0, false
	}
	offset := (h*3600 + m*60)
	if sign == '-' {
		offset = -offset
	}
	return offset, true
}

func datesCityZone(folded string) (dateZoneRef, bool) {
	key := make([]byte, 0, len(folded))
	for _, c := range folded {
		if c > 0x7f {
			return dateZoneRef{}, false
		}
		if c >= 'A' && c <= 'Z' {
			c = c - 'A' + 'a'
		}
		key = append(key, byte(c))
	}
	if len(key) == 0 {
		return dateZoneRef{}, false
	}
	wanted := string(key)
	lo, hi := 0, zoneCityCount
	for lo < hi {
		mid := lo + (hi-lo)/2
		start := zoneCityOffsets[mid]
		end := zoneCityOffsets[mid+1]
		name := zoneCityNames[start : end-1]
		if wanted < name {
			hi = mid
		} else if name < wanted {
			lo = mid + 1
		} else {
			label := make([]byte, 0, len(key))
			capital := true
			for _, ch := range key {
				if capital && ch >= 'a' && ch <= 'z' {
					label = append(label, ch-'a'+'A')
				} else {
					label = append(label, ch)
				}
				capital = ch == ' ' || ch == '-'
			}
			return dateZoneRef{zoneCityKeys[zoneCityZones[mid]], string(label)}, true
		}
	}
	return dateZoneRef{}, false
}

func dateZoneAliasMatch(aliases, p string) bool {
	for i := 0; i < len(aliases); {
		j := i
		for j < len(aliases) && aliases[j] != '|' {
			j++
		}
		if p == aliases[i:j] {
			return true
		}
		i = j + 1
	}
	return false
}

func dateZoneAliasHasSuffix(aliases, suffix string) bool {
	for i := 0; i < len(aliases); {
		j := i
		for j < len(aliases) && aliases[j] != '|' {
			j++
		}
		if j-i > len(suffix) && strings.HasSuffix(aliases[i:j], suffix) {
			return true
		}
		i = j + 1
	}
	return false
}

func datesResolveZone(phrase string) (dateZoneRef, bool) {
	p := dateFoldLower(dateTrim(phrase))
	if p == "" {
		return dateZoneRef{}, false
	}
	if offset, ok := datesParseOffsetZone(p); ok {
		return offset, true
	}
	if p == "utc" || p == "gmt" || p == "zulu" || p == "coordinated universal time" {
		return dateZoneRef{"UTC", "UTC"}, true
	}
	for _, g := range dateZones {
		if dateZoneAliasMatch(g.aliases, p) {
			return dateZoneRef{g.key, g.label}, true
		}
	}
	return datesCityZone(p)
}

func dateZoneAliasEndsWith(foldedWord string) bool {
	suffix := " " + foldedWord
	for _, g := range dateZones {
		if dateZoneAliasHasSuffix(g.aliases, suffix) {
			return true
		}
	}
	return false
}

func dateLabelForKey(key string) string {
	if strings.EqualFold(key, "UTC") {
		return "UTC"
	}
	for _, g := range dateZones {
		if strings.EqualFold(g.key, key) {
			return g.label
		}
	}
	p := dateFoldLower(key)
	if offset, ok := datesParseOffsetZone(p); ok {
		return offset.label
	}
	label := key
	for _, suffix := range []string{" Standard Time", " Time"} {
		if len(label) > len(suffix) && strings.EqualFold(label[len(label)-len(suffix):], suffix) {
			label = label[:len(label)-len(suffix)]
		}
	}
	return label
}

// dateHomeZoneFrom formats the home zone from a Windows time zone key. A
// zero/unknown result is valid for zones without DST; only an invalid result
// falls back to UTC.
func dateHomeZoneFrom(valid bool, key string) dateZoneRef {
	if !valid || key == "" {
		return dateZoneRef{"UTC", "UTC"}
	}
	return dateZoneRef{key, dateLabelForKey(key)}
}
