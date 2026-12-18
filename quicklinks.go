package main

import (
	"strconv"
	"strings"
	"time"

	"github.com/egoist/mygo"
)

// Quicklinks: user-defined URL/path templates from settings.ini [Quicklinks],
// ported from NanoCast's src/quicklinks.h. Pure parsing and expansion plus the
// launcher wiring at the bottom.
type quicklinkEntry struct {
	name   string
	target string
	id     string
}

type quicklinkContext struct {
	argument  string
	clipboard string
	now       time.Time
}

func quicklinksTrim(s string) string {
	return strings.Trim(s, " \t\r\n")
}

func parseQuicklinks(section string) []quicklinkEntry {
	var entries []quicklinkEntry
	start := 0
	for start <= len(section) {
		end := start
		for end < len(section) && section[end] != 0 && section[end] != '\n' {
			end++
		}
		line := quicklinksTrim(section[start:end])
		start = end + 1
		if line == "" || line[0] == ';' || line[0] == '#' {
			continue
		}
		eq := strings.IndexByte(line, '=')
		if eq < 0 {
			continue
		}
		key := quicklinksTrim(line[:eq])
		value := quicklinksTrim(line[eq+1:])
		if key != "" && value != "" {
			entries = append(entries, quicklinkEntry{name: key, target: value, id: "quicklink:" + key})
		}
	}
	return entries
}

func quicklinksIsWebTarget(target string) bool {
	t := quicklinksTrim(target)
	return (len(t) >= 7 && strings.EqualFold(t[:7], "http://")) ||
		(len(t) >= 8 && strings.EqualFold(t[:8], "https://"))
}

// quicklinksPercentEncode is UTF-8 percent-encoding with space as %20; RFC 3986
// unreserved characters stay literal.
func quicklinksPercentEncode(s string) string {
	if s == "" {
		return ""
	}
	const hex = "0123456789ABCDEF"
	var b strings.Builder
	b.Grow(len(s) * 2)
	for i := 0; i < len(s); i++ {
		c := s[i]
		if (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
			c == '-' || c == '_' || c == '.' || c == '~' {
			b.WriteByte(c)
		} else {
			b.WriteByte('%')
			b.WriteByte(hex[c>>4])
			b.WriteByte(hex[c&15])
		}
	}
	return b.String()
}

// quicklinksArgumentFor splits a launcher query of the form "name argument"
// against one quicklink name. ok is false when the query is neither the name
// nor the name followed by whitespace.
func quicklinksArgumentFor(query, name string) (arg string, ok bool) {
	q := []rune(quicklinksTrim(query))
	n := []rune(quicklinksTrim(name))
	if len(n) == 0 || len(q) < len(n) {
		return "", false
	}
	if !strings.EqualFold(string(q[:len(n)]), string(n)) {
		return "", false
	}
	if len(q) == len(n) {
		return "", true
	}
	if q[len(n)] != ' ' && q[len(n)] != '\t' && q[len(n)] != '\r' && q[len(n)] != '\n' {
		return "", false
	}
	return quicklinksTrim(string(q[len(n):])), true
}

type quicklinkToken struct {
	command   string
	params    [][2]string
	modifiers []string
	valid     bool
}

func quicklinksSplitPipes(body string) []string {
	parts := []string{""}
	quoted := false
	for _, c := range body {
		if c == '"' {
			quoted = !quoted
		}
		if c == '|' && !quoted {
			parts = append(parts, "")
		} else {
			parts[len(parts)-1] += string(c)
		}
	}
	return parts
}

func quicklinksParamAllowed(command, key string) bool {
	switch command {
	case "argument", "query":
		return key == "name" || key == "default" || key == "options"
	case "clipboard":
		return key == "offset"
	case "date", "time", "datetime", "day":
		return key == "offset" || key == "format" || key == "locale"
	}
	return false
}

func quicklinksParseToken(body string) quicklinkToken {
	var token quicklinkToken
	parts := quicklinksSplitPipes(body)
	head := quicklinksTrim(parts[0])
	if head == "" {
		return token
	}
	isSpace := func(c byte) bool { return c == ' ' || c == '\t' || c == '\r' || c == '\n' }
	i := 0
	for i < len(head) && !isSpace(head[i]) {
		i++
	}
	token.command = strings.ToLower(head[:i])
	switch token.command {
	case "argument", "query", "clipboard", "date", "time", "datetime", "day":
	default:
		return token
	}
	for i < len(head) {
		for i < len(head) && isSpace(head[i]) {
			i++
		}
		if i >= len(head) {
			break
		}
		keyStart := i
		for i < len(head) && head[i] != '=' && !isSpace(head[i]) {
			i++
		}
		key := strings.ToLower(head[keyStart:i])
		if i >= len(head) || head[i] != '=' {
			return token
		}
		i++
		var value string
		if i < len(head) && head[i] == '"' {
			close := strings.IndexByte(head[i+1:], '"')
			if close < 0 {
				return token
			}
			close += i + 1
			value = head[i+1 : close]
			i = close + 1
			if i < len(head) && !isSpace(head[i]) {
				return token
			}
		} else {
			valueStart := i
			for i < len(head) && !isSpace(head[i]) {
				i++
			}
			value = head[valueStart:i]
		}
		if !quicklinksParamAllowed(token.command, key) {
			return token
		}
		token.params = append(token.params, [2]string{key, value})
	}
	for p := 1; p < len(parts); p++ {
		m := strings.ToLower(quicklinksTrim(parts[p]))
		if m != "raw" && m != "percent-encode" && m != "uppercase" && m != "lowercase" && m != "trim" {
			return token
		}
		token.modifiers = append(token.modifiers, m)
	}
	token.valid = true
	return token
}

func (t quicklinkToken) param(key string) string {
	for _, p := range t.params {
		if p[0] == key {
			return p[1]
		}
	}
	return ""
}

func (t quicklinkToken) hasParam(key string) bool {
	for _, p := range t.params {
		if p[0] == key {
			return true
		}
	}
	return false
}

func quicklinksZeroPad(v, width int) string {
	s := strconv.Itoa(v)
	if len(s) < width {
		s = strings.Repeat("0", width-len(s)) + s
	}
	return s
}

func quicklinksMonthName(month int, abbreviated bool) string {
	if month < 1 || month > 12 {
		return ""
	}
	return quicklinksLocaleName(false, month, abbreviated)
}

func quicklinksWeekdayName(weekday int, abbreviated bool) string {
	return quicklinksLocaleName(true, (weekday+6)%7+1, abbreviated)
}

// quicklinksFormatDate uses Windows-style picture strings: yyyy, yy, MMMM, MMM,
// MM, M, dd, d, HH, H, hh, h, mm, m, ss, s.
func quicklinksFormatDate(command, pattern string, now time.Time) string {
	if pattern == "" {
		switch command {
		case "day":
			return quicklinksWeekdayName(int(now.Weekday()), false)
		case "time":
			return quicklinksFormatDate(command, "HH:mm", now)
		case "datetime":
			return quicklinksFormatDate(command, "yyyy-MM-dd HH:mm", now)
		default:
			return quicklinksFormatDate(command, "yyyy-MM-dd", now)
		}
	}
	var b strings.Builder
	runes := []rune(pattern)
	for i := 0; i < len(runes); {
		c := runes[i]
		run := 1
		for i+run < len(runes) && runes[i+run] == c {
			run++
		}
		switch c {
		case 'y':
			if run == 2 {
				b.WriteString(quicklinksZeroPad(now.Year()%100, 2))
			} else {
				b.WriteString(quicklinksZeroPad(now.Year(), 4))
			}
		case 'M':
			if run >= 4 {
				b.WriteString(quicklinksMonthName(int(now.Month()), false))
			} else if run == 3 {
				b.WriteString(quicklinksMonthName(int(now.Month()), true))
			} else if run == 2 {
				b.WriteString(quicklinksZeroPad(int(now.Month()), 2))
			} else {
				b.WriteString(strconv.Itoa(int(now.Month())))
			}
		case 'd':
			if run >= 4 {
				b.WriteString(quicklinksWeekdayName(int(now.Weekday()), false))
			} else if run == 3 {
				b.WriteString(quicklinksWeekdayName(int(now.Weekday()), true))
			} else if run == 2 {
				b.WriteString(quicklinksZeroPad(now.Day(), 2))
			} else {
				b.WriteString(strconv.Itoa(now.Day()))
			}
		case 'H':
			if run == 2 {
				b.WriteString(quicklinksZeroPad(now.Hour(), 2))
			} else {
				b.WriteString(strconv.Itoa(now.Hour()))
			}
		case 'h':
			hour := now.Hour() % 12
			if hour == 0 {
				hour = 12
			}
			if run == 2 {
				b.WriteString(quicklinksZeroPad(hour, 2))
			} else {
				b.WriteString(strconv.Itoa(hour))
			}
		case 'm':
			if run == 2 {
				b.WriteString(quicklinksZeroPad(now.Minute(), 2))
			} else {
				b.WriteString(strconv.Itoa(now.Minute()))
			}
		case 's':
			if run == 2 {
				b.WriteString(quicklinksZeroPad(now.Second(), 2))
			} else {
				b.WriteString(strconv.Itoa(now.Second()))
			}
		default:
			b.WriteString(strings.Repeat(string(c), run))
		}
		i += run
	}
	return b.String()
}

// quicklinksExpand replaces known {token} placeholders; unknown or malformed
// tokens stay literal.
func quicklinksExpand(target string, ctx quicklinkContext) string {
	web := quicklinksIsWebTarget(target)
	var b strings.Builder
	i := 0
	for i < len(target) {
		if target[i] != '{' {
			b.WriteByte(target[i])
			i++
			continue
		}
		rel := strings.IndexByte(target[i+1:], '}')
		if rel < 0 {
			b.WriteString(target[i:])
			break
		}
		close := i + 1 + rel
		body := target[i+1 : close]
		token := quicklinksParseToken(body)
		if !token.valid {
			b.WriteString(target[i : close+1])
			i = close + 1
			continue
		}
		var value string
		switch token.command {
		case "query", "argument":
			value = ctx.argument
			if value == "" && token.hasParam("default") {
				value = token.param("default")
			}
		case "clipboard":
			value = ctx.clipboard
		default:
			value = quicklinksFormatDate(token.command, token.param("format"), ctx.now)
		}
		raw, alreadyEncoded := false, false
		for _, m := range token.modifiers {
			switch m {
			case "uppercase":
				value = strings.ToUpper(value)
			case "lowercase":
				value = strings.ToLower(value)
			case "trim":
				value = quicklinksTrim(value)
			case "percent-encode":
				value = quicklinksPercentEncode(value)
				alreadyEncoded = true
			case "raw":
				raw = true
			}
		}
		if web && !raw && !alreadyEncoded {
			value = quicklinksPercentEncode(value)
		}
		b.WriteString(value)
		i = close + 1
	}
	return b.String()
}

func quicklinksUsesToken(target, command string) bool {
	i := 0
	for i < len(target) {
		open := strings.IndexByte(target[i:], '{')
		if open < 0 {
			return false
		}
		open += i
		rel := strings.IndexByte(target[open+1:], '}')
		if rel < 0 {
			return false
		}
		close := open + 1 + rel
		token := quicklinksParseToken(target[open+1 : close])
		if token.valid && token.command == command {
			return true
		}
		i = close + 1
	}
	return false
}

// quicklinksHasQuery is true when the target needs a {query}/{argument} value.
func quicklinksHasQuery(target string) bool {
	return quicklinksUsesToken(target, "query") || quicklinksUsesToken(target, "argument")
}

// quicklinksHasClipboard is true when expansion reads the clipboard.
func quicklinksHasClipboard(target string) bool {
	return quicklinksUsesToken(target, "clipboard")
}

// --- Launcher integration ---

func quicklinksPromptArgument(l *launcher, name string) {
	l.query.Set(name + " ")
	l.input.Focus()
	if l.results != nil {
		l.chosen.Set(firstSelectable(l.results.Get()))
	}
}

func quicklinksOpen(l *launcher, q quicklinkEntry, arg string) error {
	ctx := quicklinkContext{argument: arg, now: time.Now()}
	if quicklinksHasClipboard(q.target) {
		ctx.clipboard = mygo.Clipboard.ReadText()
	}
	target := quicklinksExpand(q.target, ctx)
	if target == "" {
		return nil
	}
	return mygo.Shell.OpenExternal(target)
}

func quicklinkCommands(l *launcher) []command {
	var out []command
	for _, q := range featureConfigFor(l).quicklinks {
		q := q
		c := command{id: q.id, title: q.name}
		if quicklinksHasQuery(q.target) {
			c.keepOpen = true
			c.run = func() error {
				quicklinksPromptArgument(l, q.name)
				return nil
			}
		} else {
			c.run = func() error { return quicklinksOpen(l, q, "") }
		}
		out = append(out, c)
	}
	return out
}

func quicklinkResults(l *launcher, query string) []result {
	var out []result
	for _, q := range featureConfigFor(l).quicklinks {
		if !quicklinksHasQuery(q.target) {
			continue
		}
		arg, ok := quicklinksArgumentFor(query, q.name)
		if !ok || arg == "" {
			continue
		}
		q := q
		r := result{
			key: q.id, kind: kindItem, title: q.name, right: "Quicklink", action: "Open Quicklink",
			record: true,
			run:    func() error { return quicklinksOpen(l, q, arg) },
		}
		if len(out) == 0 {
			r.section = "Quicklinks"
		}
		out = append(out, r)
		break
	}
	return out
}

func init() {
	registerFeature(feature{
		name:     "quicklinks",
		commands: quicklinkCommands,
		results:  quicklinkResults,
	})
}
