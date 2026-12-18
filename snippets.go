// Snippets: snippets.ini parsing, fuzzy search, placeholder expansion and
// keyword matching. Port of src/snippets.h plus the palette screen.
package main

import (
	"crypto/rand"
	"fmt"
	"math"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"time"
	"unicode"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

type Snippet struct {
	Name    string
	Keyword string
	Text    string
}

func snippetIsSpace(r rune) bool {
	if r == ' ' || r == '\t' || r == '\n' || r == '\r' || r == '\f' || r == '\v' {
		return true
	}
	return r >= 0x80 && unicode.IsSpace(r)
}

func snippetTrim(s string) string {
	return strings.TrimFunc(s, snippetIsSpace)
}

func snippetLowered(s string) string {
	// ASCII fast path, Unicode-aware for the rest.
	hasUpper := false
	for _, r := range s {
		if r >= 0x80 || (r >= 'a' && r <= 'z') {
			return strings.ToLower(s)
		}
		if r >= 'A' && r <= 'Z' {
			hasUpper = true
		}
	}
	if !hasUpper {
		return s
	}
	b := []byte(s)
	for i := range b {
		if b[i] >= 'A' && b[i] <= 'Z' {
			b[i] += 'a' - 'A'
		}
	}
	return string(b)
}

// snippetParse reads snippets.ini: each snippet is a [Name] line, an optional
// keyword= line, a --- line, the body, and a === line.
func snippetParse(input string) []Snippet {
	var out []Snippet
	if strings.HasPrefix(input, "\uFEFF") {
		input = input[len("\uFEFF"):]
	}
	const (
		outside = iota
		header
		body
	)
	state := outside
	var cur Snippet
	bodyStart := 0
	pos := 0
	lineAt := func(start int) (end, next int) {
		end = start
		for end < len(input) && input[end] != '\n' && input[end] != '\r' {
			end++
		}
		next = end
		if next < len(input) {
			if input[next] == '\r' && next+1 < len(input) && input[next+1] == '\n' {
				next += 2
			} else {
				next++
			}
		}
		return
	}
	finishBody := func(bodyEnd int) {
		text := ""
		if bodyEnd >= bodyStart {
			text = input[bodyStart:bodyEnd]
		}
		if len(text) >= 2 && text[len(text)-2] == '\r' && text[len(text)-1] == '\n' {
			text = text[:len(text)-2]
		} else if len(text) > 0 && (text[len(text)-1] == '\n' || text[len(text)-1] == '\r') {
			text = text[:len(text)-1]
		}
		cur.Text = text
		out = append(out, cur)
		cur = Snippet{}
		state = outside
	}
	for pos < len(input) {
		end, next := lineAt(pos)
		raw := input[pos:end]
		line := snippetTrim(raw)
		lineStart := pos
		pos = next
		switch state {
		case outside:
			if len(line) >= 2 && line[0] == '[' && line[len(line)-1] == ']' {
				name := snippetTrim(line[1 : len(line)-1])
				if name != "" {
					cur = Snippet{Name: name}
					state = header
				}
			}
		case header:
			if line == "" || line[0] == ';' || line[0] == '#' {
				continue
			}
			if line == "---" {
				state = body
				bodyStart = pos
				continue
			}
			if len(line) >= 2 && line[0] == '[' && line[len(line)-1] == ']' {
				cur = Snippet{}
				name := snippetTrim(line[1 : len(line)-1])
				if name != "" {
					cur.Name = name
				} else {
					state = outside
				}
				continue
			}
			if eq := strings.IndexByte(line, '='); eq >= 0 {
				if strings.EqualFold(snippetTrim(line[:eq]), "keyword") {
					cur.Keyword = snippetTrim(line[eq+1:])
				}
			}
		case body:
			if line == "===" {
				finishBody(lineStart)
			}
		}
	}
	if state == body {
		finishBody(len(input))
	}
	return out
}

// shortcut: snippets.ini is capped at 4 MB; stream or split the library if snippets ever get that large.
func snippetLoad(path string) []Snippet {
	st, err := os.Stat(path)
	if err != nil || st.Size() <= 0 || st.Size() > 4<<20 {
		return nil
	}
	data, err := os.ReadFile(path)
	if err != nil || len(data) == 0 {
		return nil
	}
	text := strings.ToValidUTF8(string(data), "\uFFFD")
	text = strings.TrimPrefix(text, "\uFEFF")
	return snippetParse(text)
}

func snippetPreview(text string, max int) string {
	var b strings.Builder
	space := false
	n := 0
	for _, c := range text {
		if n >= max {
			break
		}
		if snippetIsSpace(c) {
			space = b.Len() > 0
			continue
		}
		if space {
			b.WriteByte(' ')
			n++
			space = false
		}
		b.WriteRune(c)
		n++
	}
	return b.String()
}

// snippetSearch fuzzy-matches name or keyword, best score first; an empty query
// lists everything in file order.
func snippetSearch(all []Snippet, query string) []int {
	if snippetTrim(query) == "" {
		out := make([]int, len(all))
		for i := range all {
			out[i] = i
		}
		return out
	}
	q := Text(query)
	qLength := q.Len()
	type hit struct {
		score int64
		index int
	}
	var hits []hit
	for i := range all {
		best := int64(math.MinInt64)
		consider := func(field string) {
			if field == "" {
				return
			}
			if o, ok := Match(q, Text(field)); ok && Accepts(o, qLength) && o.Value() > best {
				best = o.Value()
			}
		}
		consider(all[i].Name)
		consider(all[i].Keyword)
		if best != math.MinInt64 {
			hits = append(hits, hit{best, i})
		}
	}
	sort.SliceStable(hits, func(i, j int) bool { return hits[i].score > hits[j].score })
	out := make([]int, len(hits))
	for i := range hits {
		out[i] = hits[i].index
	}
	return out
}

// ---- Template expansion ----

type snippetContext struct {
	ClipboardHistory []string // newest first: {clipboard} is offset 0
	Now              time.Time
	Locale           string // empty: the user's default locale
	MakeUUID         func() string
}

type snippetExpansion struct {
	Text                string
	CursorOffsetFromEnd *int // in code points, {cursor} is removed
}

type snippetModifier int

const (
	snippetModUppercase snippetModifier = iota
	snippetModLowercase
	snippetModTrim
	snippetModPercentEncode
	snippetModJSONStringify
	snippetModRaw
)

type snippetDateKind int

const (
	snippetDate snippetDateKind = iota
	snippetTime
	snippetDateTime
	snippetWeekday
)

type snippetOffset struct {
	unit  rune
	value int
}

type snippetSegmentKind int

const (
	snippetSegmentLiteral snippetSegmentKind = iota
	snippetSegmentClipboard
	snippetSegmentDateTime
	snippetSegmentUUID
	snippetSegmentCursor
)

type snippetSegment struct {
	kind            snippetSegmentKind
	literal         string
	clipboardOffset int
	dateKind        snippetDateKind
	offsets         []snippetOffset
	format          string
	locale          string
	modifiers       []snippetModifier
}

func snippetClosingQuote(opening rune) rune {
	if opening == '"' {
		return '"'
	}
	if opening == 0x201C {
		return 0x201D
	}
	return 0
}

func snippetSplitOnPipes(body string) ([]string, bool) {
	runes := []rune(body)
	var parts []string
	var current []rune
	var quoteEnd rune
	escaped := false
	for _, c := range runes {
		if escaped {
			escaped = false
		} else if quoteEnd != 0 {
			if c == '\\' {
				escaped = true
			} else if c == quoteEnd {
				quoteEnd = 0
			}
		} else if c == '|' {
			parts = append(parts, snippetTrim(string(current)))
			current = current[:0]
			continue
		} else {
			quoteEnd = snippetClosingQuote(c)
		}
		current = append(current, c)
	}
	if quoteEnd != 0 || escaped {
		return nil, false
	}
	parts = append(parts, snippetTrim(string(current)))
	for _, p := range parts {
		if p == "" {
			return nil, false
		}
	}
	return parts, true
}

type snippetParsedToken struct {
	command string
	params  [][2]string
}

func (t *snippetParsedToken) get(key string) (string, bool) {
	for _, p := range t.params {
		if p[0] == key {
			return p[1], true
		}
	}
	return "", false
}

func (t *snippetParsedToken) hasOnly(allowed ...string) bool {
	for _, p := range t.params {
		ok := false
		for _, a := range allowed {
			if p[0] == a {
				ok = true
				break
			}
		}
		if !ok {
			return false
		}
	}
	return true
}

func snippetStartsParameterAt(s []rune, i int) bool {
	start := i
	for i < len(s) && !snippetIsSpace(s[i]) && s[i] != '=' {
		i++
	}
	if i == start {
		return false
	}
	for i < len(s) && snippetIsSpace(s[i]) {
		i++
	}
	return i < len(s) && s[i] == '='
}

func snippetParseToken(head string) (snippetParsedToken, bool) {
	s := []rune(head)
	i := 0
	skipWs := func() {
		for i < len(s) && snippetIsSpace(s[i]) {
			i++
		}
	}
	skipWs()
	start := i
	for i < len(s) && !snippetIsSpace(s[i]) && s[i] != '=' {
		i++
	}
	if i == start {
		return snippetParsedToken{}, false
	}
	token := snippetParsedToken{command: snippetLowered(string(s[start:i]))}
	for {
		skipWs()
		if i >= len(s) {
			break
		}
		keyStart := i
		for i < len(s) && !snippetIsSpace(s[i]) && s[i] != '=' {
			i++
		}
		if i == keyStart {
			return snippetParsedToken{}, false
		}
		key := string(s[keyStart:i])
		skipWs()
		if i >= len(s) || s[i] != '=' {
			return snippetParsedToken{}, false
		}
		i++
		skipWs()
		for _, p := range token.params {
			if p[0] == key {
				return snippetParsedToken{}, false
			}
		}
		var value string
		if i < len(s) && snippetClosingQuote(s[i]) != 0 {
			close := snippetClosingQuote(s[i])
			i++
			var decoded []rune
			escaped, closed := false, false
			for i < len(s) {
				c := s[i]
				i++
				if escaped {
					switch c {
					case '\\':
						decoded = append(decoded, '\\')
					case '"':
						decoded = append(decoded, '"')
					case 'n':
						decoded = append(decoded, '\n')
					case 'r':
						decoded = append(decoded, '\r')
					case 't':
						decoded = append(decoded, '\t')
					default:
						return snippetParsedToken{}, false
					}
					escaped = false
				} else if c == '\\' {
					escaped = true
				} else if c == close {
					closed = true
					break
				} else {
					decoded = append(decoded, c)
				}
			}
			if !closed {
				return snippetParsedToken{}, false
			}
			value = string(decoded)
		} else {
			j, end := i, i
			for j < len(s) {
				if snippetIsSpace(s[j]) {
					for j < len(s) && snippetIsSpace(s[j]) {
						j++
					}
					if snippetStartsParameterAt(s, j) {
						break
					}
				} else {
					j++
					end = j
				}
			}
			if end <= i {
				return snippetParsedToken{}, false
			}
			value = string(s[i:end])
			i = end
		}
		token.params = append(token.params, [2]string{key, value})
	}
	return token, true
}

func snippetParseIntStrict(s string) (int, bool) {
	if s == "" {
		return 0, false
	}
	i := 0
	neg := false
	if s[0] == '+' || s[0] == '-' {
		neg = s[0] == '-'
		i++
	}
	if i >= len(s) {
		return 0, false
	}
	value := int64(0)
	for ; i < len(s); i++ {
		c := s[i]
		if c < '0' || c > '9' {
			return 0, false
		}
		value = value*10 + int64(c-'0')
		if value > 1000000000 {
			return 0, false
		}
	}
	if neg {
		value = -value
	}
	return int(value), true
}

func snippetParseOffsets(raw string) ([]snippetOffset, bool) {
	var out []snippetOffset
	pieces := strings.FieldsFunc(raw, snippetIsSpace)
	for _, piece := range pieces {
		runes := []rune(piece)
		if len(runes) < 2 {
			return nil, false
		}
		unit := runes[len(runes)-1]
		if unit != 'm' && unit != 'h' && unit != 'd' && unit != 'M' && unit != 'y' {
			return nil, false
		}
		value, ok := snippetParseIntStrict(string(runes[:len(runes)-1]))
		if !ok || value < -100000 || value > 100000 {
			return nil, false
		}
		out = append(out, snippetOffset{unit, value})
	}
	if len(out) == 0 {
		return nil, false
	}
	return out, true
}

func snippetIsLeap(year int) bool {
	return (year%4 == 0 && year%100 != 0) || year%400 == 0
}

func snippetDaysInMonth(year, month int) int {
	days := [12]int{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}
	if month == 2 && snippetIsLeap(year) {
		return 29
	}
	return days[month-1]
}

func snippetAdjustMonths(st time.Time, totalMonths int) time.Time {
	m := int64(st.Year())*12 + int64(st.Month()-1) + int64(totalMonths)
	y := m / 12
	mm := m % 12
	if mm < 0 {
		mm += 12
		y--
	}
	if y < 1 || y > 9999 {
		return st
	}
	year, month := int(y), int(mm)+1
	day := st.Day()
	if dim := snippetDaysInMonth(year, month); day > dim {
		day = dim
	}
	return time.Date(year, time.Month(month), day, st.Hour(), st.Minute(), st.Second(), st.Nanosecond(), time.UTC)
}

func snippetApplyOffset(st time.Time, o snippetOffset) time.Time {
	switch o.unit {
	case 'y':
		st = snippetAdjustMonths(st, o.value*12)
	case 'M':
		st = snippetAdjustMonths(st, o.value)
	case 'm':
		st = st.Add(time.Duration(o.value) * time.Minute)
	case 'h':
		st = st.Add(time.Duration(o.value) * time.Hour)
	case 'd':
		st = st.AddDate(0, 0, o.value)
	}
	return st
}

func snippetAppendNumber(b *strings.Builder, value, width int) {
	digits := fmt.Sprintf("%d", value)
	if width > len(digits) {
		b.WriteString(strings.Repeat("0", width-len(digits)))
	}
	b.WriteString(digits)
}

func snippetFormatPattern(st time.Time, pattern, locale string) string {
	var b strings.Builder
	runes := []rune(pattern)
	for i := 0; i < len(runes); {
		c := runes[i]
		if c == '\'' {
			i++
			for i < len(runes) && runes[i] != '\'' {
				b.WriteRune(runes[i])
				i++
			}
			if i < len(runes) {
				i++
			}
			continue
		}
		if c == '\\' && i+1 < len(runes) {
			b.WriteRune(runes[i+1])
			i += 2
			continue
		}
		if c == 'y' || c == 'M' || c == 'd' || c == 'H' || c == 'h' || c == 'm' || c == 's' || c == 'a' || c == 't' {
			j := i
			for j < len(runes) && runes[j] == c {
				j++
			}
			count := j - i
			width := 0
			if count >= 2 {
				width = 2
			}
			switch c {
			case 'y':
				if count == 2 {
					snippetAppendNumber(&b, st.Year()%100, 2)
				} else {
					w := 0
					if count >= 4 {
						w = 4
					}
					snippetAppendNumber(&b, st.Year(), w)
				}
			case 'M':
				if count >= 4 {
					b.WriteString(snippetDateName(st, locale, "MMMM"))
				} else if count == 3 {
					b.WriteString(snippetDateName(st, locale, "MMM"))
				} else {
					snippetAppendNumber(&b, int(st.Month()), width)
				}
			case 'd':
				if count >= 4 {
					b.WriteString(snippetDateName(st, locale, "dddd"))
				} else if count == 3 {
					b.WriteString(snippetDateName(st, locale, "ddd"))
				} else {
					snippetAppendNumber(&b, st.Day(), width)
				}
			case 'H':
				snippetAppendNumber(&b, st.Hour(), width)
			case 'h':
				hour := st.Hour() % 12
				if hour == 0 {
					hour = 12
				}
				snippetAppendNumber(&b, hour, width)
			case 'm':
				snippetAppendNumber(&b, st.Minute(), width)
			case 's':
				snippetAppendNumber(&b, st.Second(), width)
			case 'a', 't':
				b.WriteString(snippetTimeName(st, locale, "tt", 0))
			}
			i = j
			continue
		}
		b.WriteRune(c)
		i++
	}
	return b.String()
}

func snippetFormatDateTime(ctx snippetContext, kind snippetDateKind, offsets []snippetOffset, format, localeOverride string) string {
	st := time.Date(ctx.Now.Year(), ctx.Now.Month(), ctx.Now.Day(), ctx.Now.Hour(), ctx.Now.Minute(), ctx.Now.Second(), ctx.Now.Nanosecond(), time.UTC)
	for _, o := range offsets {
		st = snippetApplyOffset(st, o)
	}
	locale := localeOverride
	if locale == "" {
		locale = ctx.Locale
	}
	if format != "" {
		return snippetFormatPattern(st, format, locale)
	}
	switch kind {
	case snippetDate:
		return snippetDateName(st, locale, "MMM d, yyyy")
	case snippetTime:
		return snippetTimeName(st, locale, "", 2) // TIME_NOSECONDS
	case snippetDateTime:
		return snippetDateName(st, locale, "MMM d, yyyy") + " " + snippetTimeName(st, locale, "", 2)
	case snippetWeekday:
		return snippetDateName(st, locale, "dddd")
	}
	return ""
}

func snippetSegmentFor(body string) (snippetSegment, bool) {
	parts, ok := snippetSplitOnPipes(body)
	if !ok || len(parts) == 0 {
		return snippetSegment{}, false
	}
	var seg snippetSegment
	for _, raw := range parts[1:] {
		var m snippetModifier
		switch raw {
		case "uppercase":
			m = snippetModUppercase
		case "lowercase":
			m = snippetModLowercase
		case "trim":
			m = snippetModTrim
		case "percent-encode":
			m = snippetModPercentEncode
		case "json-stringify":
			m = snippetModJSONStringify
		case "raw":
			m = snippetModRaw
		default:
			return snippetSegment{}, false
		}
		seg.modifiers = append(seg.modifiers, m)
	}
	head := parts[0]
	if head == "cursor" {
		if len(seg.modifiers) > 0 {
			return snippetSegment{}, false
		}
		seg.kind = snippetSegmentCursor
		return seg, true
	}
	token, ok := snippetParseToken(head)
	if !ok {
		return snippetSegment{}, false
	}
	switch token.command {
	case "clipboard":
		if !token.hasOnly("offset") {
			return snippetSegment{}, false
		}
		offset := 0
		if raw, ok := token.get("offset"); ok {
			parsed, ok := snippetParseIntStrict(raw)
			if !ok || parsed < 0 {
				return snippetSegment{}, false
			}
			offset = parsed
		}
		seg.kind = snippetSegmentClipboard
		seg.clipboardOffset = offset
		return seg, true
	case "uuid":
		if len(token.params) > 0 {
			return snippetSegment{}, false
		}
		seg.kind = snippetSegmentUUID
		return seg, true
	case "date", "time", "datetime", "day":
		if !token.hasOnly("offset", "format", "locale") {
			return snippetSegment{}, false
		}
		format, hasFormat := token.get("format")
		locale, hasLocale := token.get("locale")
		if hasFormat && hasLocale {
			return snippetSegment{}, false
		}
		if hasFormat && format == "" {
			return snippetSegment{}, false
		}
		if hasLocale && locale == "" {
			return snippetSegment{}, false
		}
		if raw, ok := token.get("offset"); ok {
			parsed, ok := snippetParseOffsets(raw)
			if !ok {
				return snippetSegment{}, false
			}
			seg.offsets = parsed
		}
		if hasFormat {
			seg.format = format
		}
		if hasLocale {
			seg.locale = locale
		}
		switch token.command {
		case "date":
			seg.dateKind = snippetDate
		case "time":
			seg.dateKind = snippetTime
		case "datetime":
			seg.dateKind = snippetDateTime
		default:
			seg.dateKind = snippetWeekday
		}
		seg.kind = snippetSegmentDateTime
		return seg, true
	}
	return snippetSegment{}, false
}

func snippetPercentEncode(s string) string {
	if s == "" {
		return ""
	}
	const hexDigits = "0123456789ABCDEF"
	var b strings.Builder
	for i := 0; i < len(s); i++ {
		c := s[i]
		if (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
			c == '-' || c == '.' || c == '_' || c == '~' {
			b.WriteByte(c)
		} else {
			b.WriteByte('%')
			b.WriteByte(hexDigits[c>>4])
			b.WriteByte(hexDigits[c&15])
		}
	}
	return b.String()
}

func snippetJSONStringify(s string) string {
	var b strings.Builder
	for _, c := range s {
		switch c {
		case '"':
			b.WriteString(`\"`)
		case '\\':
			b.WriteString(`\\`)
		case '\n':
			b.WriteString(`\n`)
		case '\r':
			b.WriteString(`\r`)
		case '\t':
			b.WriteString(`\t`)
		default:
			if c < 0x20 {
				fmt.Fprintf(&b, `\u%04x`, c)
			} else {
				b.WriteRune(c)
			}
		}
	}
	return b.String()
}

func snippetApplyModifiers(value string, modifiers []snippetModifier) string {
	for _, m := range modifiers {
		switch m {
		case snippetModUppercase:
			value = strings.ToUpper(value)
		case snippetModLowercase:
			value = strings.ToLower(value)
		case snippetModTrim:
			value = snippetTrim(value)
		case snippetModPercentEncode:
			value = snippetPercentEncode(value)
		case snippetModJSONStringify:
			value = snippetJSONStringify(value)
		case snippetModRaw:
		}
	}
	return value
}

func snippetExpandText(source string, ctx snippetContext) snippetExpansion {
	var out []rune
	cursorPos := 0
	hasCursor := false
	src := []rune(source)
	findRune := func(from int, target rune) int {
		for i := from; i < len(src); i++ {
			if src[i] == target {
				return i
			}
		}
		return -1
	}
	for pos := 0; pos < len(src); {
		opening := findRune(pos, '{')
		if opening < 0 {
			out = append(out, src[pos:]...)
			break
		}
		if pos < opening {
			out = append(out, src[pos:opening]...)
		}
		closing := findRune(opening+1, '}')
		if closing < 0 {
			out = append(out, src[opening:]...)
			break
		}
		body := string(src[opening+1 : closing])
		seg, ok := snippetSegmentFor(body)
		if !ok {
			out = append(out, '{')
			pos = opening + 1
			continue
		}
		pos = closing + 1
		switch seg.kind {
		case snippetSegmentLiteral:
			out = append(out, []rune(seg.literal)...)
		case snippetSegmentClipboard:
			value := ""
			if seg.clipboardOffset >= 0 && seg.clipboardOffset < len(ctx.ClipboardHistory) {
				value = ctx.ClipboardHistory[seg.clipboardOffset]
			}
			out = append(out, []rune(snippetApplyModifiers(value, seg.modifiers))...)
		case snippetSegmentDateTime:
			value := snippetFormatDateTime(ctx, seg.dateKind, seg.offsets, seg.format, seg.locale)
			out = append(out, []rune(snippetApplyModifiers(value, seg.modifiers))...)
		case snippetSegmentUUID:
			id := ""
			if ctx.MakeUUID != nil {
				id = ctx.MakeUUID()
			}
			out = append(out, []rune(snippetApplyModifiers(id, seg.modifiers))...)
		case snippetSegmentCursor:
			if !hasCursor {
				hasCursor = true
				cursorPos = len(out)
			}
		}
	}
	result := snippetExpansion{Text: string(out)}
	if hasCursor {
		count := 0
		for i := cursorPos; i < len(out); i++ {
			c := out[i]
			if c == '\n' && i > cursorPos && out[i-1] == '\r' {
				continue
			}
			count++
		}
		result.CursorOffsetFromEnd = &count
	}
	return result
}

func snippetExpand(snippet Snippet, ctx snippetContext) snippetExpansion {
	return snippetExpandText(snippet.Text, ctx)
}

func snippetMakeUUID() string {
	var b [16]byte
	if _, err := rand.Read(b[:]); err != nil {
		return ""
	}
	b[6] = (b[6] & 0x0f) | 0x40
	b[8] = (b[8] & 0x3f) | 0x80
	return fmt.Sprintf("%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X",
		uint32(b[0])<<24|uint32(b[1])<<16|uint32(b[2])<<8|uint32(b[3]),
		uint16(b[4])<<8|uint16(b[5]), uint16(b[6])<<8|uint16(b[7]),
		b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15])
}

// ---- Keyword expansion ----

func snippetUTF16Len(s string) int {
	n := 0
	for _, r := range s {
		if r >= 0x10000 {
			n += 2
		} else {
			n++
		}
	}
	return n
}

type snippetKeyword struct {
	snippet       int
	value         string
	deletionCount int
}

type snippetKeywordMatch struct {
	snippet       int
	keyword       string
	deletionCount int
}

type snippetInputKind int

const (
	snippetInputText snippetInputKind = iota
	snippetInputDeleteBackward
	snippetInputReset
	snippetInputIgnored
)

type snippetInput struct {
	kind snippetInputKind
	text string
}

func snippetTextInput(text string) snippetInput {
	return snippetInput{kind: snippetInputText, text: text}
}
func snippetDeleteInput() snippetInput  { return snippetInput{kind: snippetInputDeleteBackward} }
func snippetResetInput() snippetInput   { return snippetInput{kind: snippetInputReset} }
func snippetIgnoredInput() snippetInput { return snippetInput{kind: snippetInputIgnored} }

// snippetKeywordMatcher is a port of SnippetKeywordPolicy: a rolling buffer
// matched case-insensitively by longest suffix.
type snippetKeywordMatcher struct {
	keywords     []snippetKeyword
	buffer       []rune
	hasLastInput bool
	lastInputAt  float64
}

const (
	snippetKeywordTimeout             = 15.0
	snippetKeywordMaximumBufferLength = 256
)

func (m *snippetKeywordMatcher) update(list []snippetKeyword) {
	m.keywords = m.keywords[:0]
	for _, k := range list {
		trimmed := snippetTrim(k.value)
		if trimmed == "" || snippetUTF16Len(trimmed) > snippetKeywordMaximumBufferLength {
			continue
		}
		k.value = snippetLowered(trimmed)
		k.deletionCount = snippetUTF16Len(trimmed)
		m.keywords = append(m.keywords, k)
	}
	sort.SliceStable(m.keywords, func(i, j int) bool {
		li, lj := snippetUTF16Len(m.keywords[i].value), snippetUTF16Len(m.keywords[j].value)
		if li != lj {
			return li > lj
		}
		return m.keywords[i].snippet < m.keywords[j].snippet
	})
	m.reset()
}

func (m *snippetKeywordMatcher) process(input snippetInput, now float64) (snippetKeywordMatch, bool) {
	if input.kind == snippetInputIgnored {
		return snippetKeywordMatch{}, false
	}
	if m.hasLastInput && now-m.lastInputAt > snippetKeywordTimeout {
		m.reset()
	}
	switch input.kind {
	case snippetInputIgnored:
		return snippetKeywordMatch{}, false
	case snippetInputReset:
		m.reset()
		return snippetKeywordMatch{}, false
	case snippetInputDeleteBackward:
		m.hasLastInput = true
		m.lastInputAt = now
		if len(m.buffer) > 0 {
			m.buffer = m.buffer[:len(m.buffer)-1]
		}
		return snippetKeywordMatch{}, false
	case snippetInputText:
		m.hasLastInput = true
		m.lastInputAt = now
		m.buffer = append(m.buffer, []rune(input.text)...)
		if len(m.buffer) > snippetKeywordMaximumBufferLength {
			m.buffer = m.buffer[len(m.buffer)-snippetKeywordMaximumBufferLength:]
		}
	}
	folded := snippetLowered(string(m.buffer))
	for _, k := range m.keywords {
		if strings.HasSuffix(folded, k.value) {
			match := snippetKeywordMatch{snippet: k.snippet, keyword: k.value, deletionCount: k.deletionCount}
			m.reset()
			return match, true
		}
	}
	return snippetKeywordMatch{}, false
}

func (m *snippetKeywordMatcher) reset() {
	m.buffer = m.buffer[:0]
	m.hasLastInput = false
	m.lastInputAt = 0
}

// Windows virtual-key codes used by the keyword policy.
const (
	vkShift    = 0x10
	vkControl  = 0x11
	vkMenu     = 0x12
	vkCapital  = 0x14
	vkEscape   = 0x1B
	vkReturn   = 0x0D
	vkTab      = 0x09
	vkPrior    = 0x21
	vkNext     = 0x22
	vkEnd      = 0x23
	vkHome     = 0x24
	vkLeft     = 0x25
	vkUp       = 0x26
	vkRight    = 0x27
	vkDown     = 0x28
	vkDelete   = 0x2E
	vkBack     = 0x08
	vkLWin     = 0x5B
	vkRWin     = 0x5C
	vkNumLock  = 0x90
	vkScroll   = 0x91
	vkLShift   = 0xA0
	vkRShift   = 0xA1
	vkLControl = 0xA2
	vkRControl = 0xA3
	vkLMenu    = 0xA4
	vkRMenu    = 0xA5
)

func snippetIsModifierKey(vk uint32) bool {
	switch vk {
	case vkShift, vkLShift, vkRShift, vkControl, vkLControl, vkRControl,
		vkMenu, vkLMenu, vkRMenu, vkLWin, vkRWin, vkCapital, vkNumLock, vkScroll:
		return true
	}
	return false
}

func snippetIsKeywordResetKey(vk uint32) bool {
	switch vk {
	case vkReturn, vkTab, vkEscape, vkLeft, vkRight, vkUp, vkDown,
		vkHome, vkEnd, vkPrior, vkNext, vkDelete:
		return true
	}
	return false
}

// ---- Dependencies for feature tests ----

var (
	snippetReadClipboard = func() string { return mygo.Clipboard.ReadText() }
	snippetClock         = time.Now
)

// ---- Palette feature ----

var snippetIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M15 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V7Z"/><path d="M14 2v4a2 2 0 0 0 2 2h4"/><path d="M8 13h8"/><path d="M8 17h5"/></svg>`))

func init() {
	registerFeature(feature{
		name: "snippets",
		commands: func(l *launcher) []command {
			return []command{{
				id: "command:snippets", title: "Search Snippets",
				keywords: "snippet snippets text template expand paste",
				icon:     snippetIcon,
				keepOpen: true,
				run:      func() error { l.snippetsOpenScreen(); return nil },
			}}
		},
		start: func(l *launcher) { snippetsStart(l) },
	})
}

const snippetDefaultIni = `; NanoCast snippets. Each snippet starts with its name in [brackets], an optional
; keyword= line, then --- on its own line, the text to paste, and === to end it.
; Placeholders: {clipboard}, {date}, {time}, {datetime}, {day}, {uuid}, {cursor},
; and {date format="yyyy-MM-dd"} or {time offset="+1h"}. For example:
; [Signature]
; keyword=!sig
; ---
; Best,
; Your name
; ===
`

func snippetEnsureIni(path string) {
	f, err := os.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0o644)
	if err != nil {
		return
	}
	_, _ = f.WriteString(snippetDefaultIni)
	_ = f.Close()
}

// snippetSetting reads a key from settings.ini with a small INI reader; it can
// be swapped for the shared settings helper once that lands.
func snippetSetting(configDir, section, key string) string {
	data, err := os.ReadFile(filepath.Join(configDir, "settings.ini"))
	if err != nil {
		return ""
	}
	text := strings.TrimPrefix(strings.ToValidUTF8(string(data), "\uFFFD"), "\uFEFF")
	cur := ""
	for _, raw := range strings.Split(text, "\n") {
		line := snippetTrim(strings.TrimRight(raw, "\r"))
		if line == "" || line[0] == ';' || line[0] == '#' {
			continue
		}
		if len(line) >= 2 && line[0] == '[' && line[len(line)-1] == ']' {
			cur = snippetTrim(line[1 : len(line)-1])
			continue
		}
		if !strings.EqualFold(cur, section) {
			continue
		}
		eq := strings.IndexByte(line, '=')
		if eq < 0 {
			continue
		}
		if !strings.EqualFold(snippetTrim(line[:eq]), key) {
			continue
		}
		value := snippetTrim(line[eq+1:])
		if len(value) >= 2 && ((value[0] == '"' && value[len(value)-1] == '"') ||
			(value[0] == '\'' && value[len(value)-1] == '\'')) {
			value = value[1 : len(value)-1]
		}
		return value
	}
	return ""
}

func snippetSettingEnabled(v string) bool {
	return strings.EqualFold(strings.TrimSpace(v), "1") ||
		strings.EqualFold(strings.TrimSpace(v), "on") ||
		strings.EqualFold(strings.TrimSpace(v), "true")
}

func snippetsStart(l *launcher) {
	snippetEnsureIni(filepath.Join(l.configDir, "snippets.ini"))
	if snippetSettingEnabled(snippetSetting(l.configDir, "General", "snippetKeywords")) {
		snippetHooksEnable(l)
	}
}

type snippetScreenState struct {
	l        *launcher
	snippets []Snippet
}

func (l *launcher) snippetsOpenScreen() {
	path := filepath.Join(l.configDir, "snippets.ini")
	st := &snippetScreenState{l: l, snippets: snippetLoad(path)}
	l.push(&screen{
		title:       "Snippets",
		placeholder: "Search snippets…",
		items:       st.items,
		onClose:     func() { st.snippets = nil },
	})
}

func (st *snippetScreenState) items(q string) []result {
	idxs := snippetSearch(st.snippets, q)
	out := make([]result, 0, len(idxs))
	for _, i := range idxs {
		snippet := st.snippets[i]
		idx := i
		out = append(out, result{
			key:      fmt.Sprintf("snippet:%d", idx),
			kind:     kindItem,
			title:    snippet.Name,
			right:    snippetPreview(snippet.Text, 200),
			action:   "Paste Snippet",
			keepOpen: true,
			run: func() error {
				st.activate(idx)
				return nil
			},
		})
	}
	if len(out) > 0 {
		out[0].section = "Snippets"
	}
	return out
}

func snippetContextForLauncher(l *launcher) snippetContext {
	ctx := snippetContext{
		Now:      snippetClock(),
		MakeUUID: snippetMakeUUID,
	}
	// shortcut: only the current clipboard text is available until clipboard
	// history is wired in; {clipboard offset=N>0} expands empty for now.
	if clip := snippetReadClipboard(); clip != "" {
		ctx.ClipboardHistory = append(ctx.ClipboardHistory, clip)
	}
	return ctx
}

func (st *snippetScreenState) activate(index int) {
	if index < 0 || index >= len(st.snippets) {
		return
	}
	expanded := snippetExpand(st.snippets[index], snippetContextForLauncher(st.l))
	arrows := 0
	if expanded.CursorOffsetFromEnd != nil {
		arrows = min(*expanded.CursorOffsetFromEnd, 200)
	}
	snippetCopyForPaste(st.l, expanded.Text, true)
	snippetPastePrevious(st.l, arrows, 0)
}
