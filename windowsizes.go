// Custom window sizes and positions from settings.ini [WindowSizes]: pure
// parsing and placement math (src/windowsizes.h).
package main

import (
	"strings"
)

type wsValue struct {
	Amount  float64
	Percent bool
}

type wsPreset struct {
	Name        string
	ID          string // "windowsize:<name>"
	HasPosition bool
	X, Y        wsValue
	Width       wsValue
	Height      wsValue
}

func wsTrim(s string) string {
	return strings.Trim(s, " \t\r\n")
}

func wsIDOf(name string) string { return "windowsize:" + name }

// wsParseNumber accepts a plain non-negative decimal (no sign, exponent or
// locale punctuation).
func wsParseNumber(s string) (float64, bool) {
	if s == "" {
		return 0, false
	}
	i := 0
	digit := false
	value := 0.0
	for i < len(s) && s[i] >= '0' && s[i] <= '9' {
		value = value*10 + float64(s[i]-'0')
		digit = true
		if value > 100000 {
			return 0, false
		}
		i++
	}
	if i < len(s) && s[i] == '.' {
		i++
		place := 0.1
		for i < len(s) && s[i] >= '0' && s[i] <= '9' {
			value += float64(s[i]-'0') * place
			place *= 0.1
			digit = true
			i++
		}
	}
	if !digit || i != len(s) {
		return 0, false
	}
	return value, true
}

// "800" is pixels; "50%" (or "33.3%") is a percentage of the work area's
// matching dimension.
func wsParseValue(raw string) (wsValue, bool) {
	s := wsTrim(raw)
	if s == "" {
		return wsValue{}, false
	}
	percent := false
	if strings.HasSuffix(s, "%") {
		percent = true
		s = s[:len(s)-1]
	}
	amount, ok := wsParseNumber(s)
	if !ok {
		return wsValue{}, false
	}
	if percent && amount > 100 {
		return wsValue{}, false
	}
	if !percent && amount > 100000 {
		return wsValue{}, false
	}
	return wsValue{amount, percent}, true
}

// wsParseSection parses NUL-separated (GetPrivateProfileSection) or newline
// text of "Name=left,top,width,height" or "Name=width,height" (centered).
// Duplicate names are dropped case-insensitively, keeping the first;
// malformed lines are skipped.
func wsParseSection(section string) []wsPreset {
	var out []wsPreset
	for start := 0; start <= len(section); {
		end := start
		for end < len(section) && section[end] != 0 && section[end] != '\n' {
			end++
		}
		line := wsTrim(section[start:end])
		start = end + 1
		if line == "" || line[0] == ';' || line[0] == '#' {
			continue
		}
		eq := strings.IndexByte(line, '=')
		if eq < 0 {
			continue
		}
		name := wsTrim(line[:eq])
		value := wsTrim(line[eq+1:])
		if name == "" || value == "" {
			continue
		}
		duplicate := false
		for i := range out {
			if strings.EqualFold(out[i].Name, name) {
				duplicate = true
				break
			}
		}
		if duplicate {
			continue
		}
		var parts []string
		for pos := 0; pos <= len(value); {
			comma := strings.IndexByte(value[pos:], ',')
			if comma < 0 {
				comma = len(value)
			} else {
				comma += pos
			}
			parts = append(parts, value[pos:comma])
			pos = comma + 1
		}
		if len(parts) != 2 && len(parts) != 4 {
			continue
		}
		p := wsPreset{Name: name, ID: wsIDOf(name)}
		ok := false
		if len(parts) == 4 {
			p.HasPosition = true
			var okX, okY, okW, okH bool
			p.X, okX = wsParseValue(parts[0])
			p.Y, okY = wsParseValue(parts[1])
			p.Width, okW = wsParseValue(parts[2])
			p.Height, okH = wsParseValue(parts[3])
			ok = okX && okY && okW && okH
		} else {
			var okW, okH bool
			p.Width, okW = wsParseValue(parts[0])
			p.Height, okH = wsParseValue(parts[1])
			ok = okW && okH
		}
		if !ok || p.Width.Amount <= 0 || p.Height.Amount <= 0 {
			continue
		}
		out = append(out, p)
	}
	return out
}

// wsResolve maps a preset onto a work area and keeps it inside it.
func wsResolve(p wsPreset, work wlRect) wlRect {
	workW, workH := wlWidth(work), wlHeight(work)
	if workW <= 0 || workH <= 0 {
		return work
	}
	extent := func(v wsValue, base int) float64 {
		if v.Percent {
			return float64(base) * v.Amount / 100.0
		}
		return v.Amount
	}
	w := wlLLRound(extent(p.Width, workW))
	h := wlLLRound(extent(p.Height, workH))
	w = min(max(w, 1), workW)
	h = min(max(h, 1), workH)
	x, y := 0, 0
	if p.HasPosition {
		x = work.Left + wlLLRound(extent(p.X, workW))
		y = work.Top + wlLLRound(extent(p.Y, workH))
	} else {
		x = work.Left + (workW-w)/2
		y = work.Top + (workH-h)/2
	}
	x = min(max(x, work.Left), work.Right-w)
	y = min(max(y, work.Top), work.Bottom-h)
	return wlRect{x, y, x + w, y + h}
}
