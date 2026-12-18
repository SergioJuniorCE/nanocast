// Notes model: Markdown block/inline ranges, title and file naming, UTF-8
// storage, search, find, reveal policy and edit plans. Port of the C++ notes.h
// (which itself ports Tinycast's Notes model). Pure logic plus UTF-8 files;
// offsets count runes.
package main

import (
	"fmt"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"unicode"
	"unicode/utf8"

	"github.com/egoist/mygo"
)

type noteRange struct {
	location, length int
}

func (r noteRange) end() int   { return r.location + r.length }
func (r noteRange) empty() bool { return r.length == 0 }

func noteRangeOf(start, end int) noteRange { return noteRange{start, end - start} }

func noteIsSpaceOrTab(c rune) bool { return c == ' ' || c == '\t' }
func noteIsDigit(c rune) bool      { return c >= '0' && c <= '9' }

func noteIsASCIIPunctuation(c rune) bool {
	return (c >= 0x21 && c <= 0x2F) || (c >= 0x3A && c <= 0x40) || (c >= 0x5B && c <= 0x60) ||
		(c >= 0x7B && c <= 0x7E)
}

func noteIsAlphanumeric(c rune) bool {
	if c < 0x80 {
		return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
	}
	if c >= 0xD800 && c <= 0xDFFF {
		return false
	}
	return unicode.IsLetter(c) || unicode.IsDigit(c)
}

func noteIsWhitespace(c rune) bool {
	if c == ' ' || (c >= 0x09 && c <= 0x0D) {
		return true
	}
	if c < 0x80 {
		return false
	}
	if c == 0x85 || c == 0x2028 || c == 0x2029 {
		return true
	}
	return unicode.IsSpace(c)
}

func noteIsSpace(c rune) bool {
	if noteIsWhitespace(c) {
		return true
	}
	return c == 0x0B || c == 0x0C
}

func noteTrim(s string) string {
	r := []rune(s)
	a, b := 0, len(r)
	for a < b && noteIsSpace(r[a]) {
		a++
	}
	for b > a && noteIsSpace(r[b-1]) {
		b--
	}
	return string(r[a:b])
}

func noteReplaceRange(source string, r noteRange, with string) string {
	s := []rune(source)
	a, b := max(0, min(r.location, len(s))), max(0, min(r.end(), len(s)))
	if b < a {
		b = a
	}
	return string(s[:a]) + with + string(s[b:])
}

// ---- Markdown blocks -----------------------------------------------------

type noteLineType int

const (
	noteLineBlank noteLineType = iota
	noteLineParagraph
	noteLineHeading
	noteLineBullet
	noteLineOrdered
	noteLineTask
	noteLineQuote
	noteLineRule
	noteLineFenceOpen
	noteLineFenceClose
	noteLineCode
	noteLineTable
)

type noteLineKind struct {
	typ           noteLineType
	headingLevel  int
	orderedNumber int
	checked       bool
	quoteDepth    int
	language      string
}

func (k noteLineKind) isList() bool {
	return k.typ == noteLineBullet || k.typ == noteLineOrdered || k.typ == noteLineTask
}

func (k noteLineKind) isFenced() bool {
	return k.typ == noteLineFenceOpen || k.typ == noteLineFenceClose || k.typ == noteLineCode
}

type noteLine struct {
	kind     noteLineKind
	rng      noteRange
	content  noteRange
	marker   *noteRange
	checkbox *noteRange
	level    int
}

type noteInlineType int

const (
	noteInlineStrong noteInlineType = iota
	noteInlineEmphasis
	noteInlineStrongEmphasis
	noteInlineStrikethrough
	noteInlineCode
	noteInlineLink
	noteInlineAutolink
)

type noteInline struct {
	typ         noteInlineType
	rng         noteRange
	content     noteRange
	markers     []noteRange
	destination string
}

type noteMarkdown struct {
	units       []rune
	lines       []noteLine
	fenceBlocks [][2]int // inclusive line index ranges
}

func (md *noteMarkdown) lineIndex(location int) (int, bool) {
	if len(md.lines) == 0 {
		return 0, false
	}
	total := md.lines[len(md.lines)-1].rng.end()
	if location < 0 || location > total {
		return 0, false
	}
	low, high := 0, len(md.lines)-1
	for low < high {
		middle := (low + high + 1) / 2
		if md.lines[middle].rng.location <= location {
			low = middle
		} else {
			high = middle - 1
		}
	}
	return low, true
}

// lineIndexes returns the range of lines [first,last) a selection touches.
// An empty range touches its own line; a range ending at a line start does
// not reach that line.
func (md *noteMarkdown) lineIndexes(r noteRange) (int, int) {
	first, ok := md.lineIndex(r.location)
	if !ok {
		return 0, 0
	}
	if r.length <= 0 {
		return first, first + 1
	}
	last, ok := md.lineIndex(r.end() - 1)
	high := first + 1
	if ok {
		high = max(first, last) + 1
	}
	return first, high
}

func (md *noteMarkdown) inlinesOf(line *noteLine) []noteInline {
	switch line.kind.typ {
	case noteLineParagraph, noteLineHeading, noteLineQuote, noteLineBullet, noteLineOrdered, noteLineTask:
	default:
		return nil
	}
	content := line.content
	if content.length <= 0 {
		return nil
	}
	may := false
	for i := content.location; i < content.end(); i++ {
		if noteMayStartInline(md.units[i]) {
			may = true
			break
		}
	}
	if !may {
		return nil
	}
	out := noteScanInlines(md.units, content, false)
	sort.SliceStable(out, func(i, j int) bool {
		if out[i].rng.location != out[j].rng.location {
			return out[i].rng.location < out[j].rng.location
		}
		return out[i].rng.length > out[j].rng.length
	})
	return out
}

func noteRunEnd(u []rune, unit rune, from int, content noteRange) int {
	i := from
	for i < content.end() && u[i] == unit {
		i++
	}
	return i
}

func noteMatchesIgnoringCase(u []rune, prefix string, start int, content noteRange) (int, bool) {
	i := start
	for _, p := range prefix {
		if i >= content.end() || (u[i]|0x20) != (p|0x20) {
			return 0, false
		}
		i++
	}
	return i, true
}

func noteHasUnmatchedCloser(u []rune, start, end int) bool {
	opens, closes := 0, 0
	for i := start; i < end; i++ {
		if u[i] == '(' {
			opens++
		} else if u[i] == ')' {
			closes++
		}
	}
	return closes > opens
}

func noteAutolinkEnd(u []rune, start int, content noteRange) (int, bool) {
	if (u[start] | 0x20) != 'h' {
		return 0, false
	}
	if start > content.location && noteIsAlphanumeric(u[start-1]) {
		return 0, false
	}
	schemeEnd, ok := noteMatchesIgnoringCase(u, "https://", start, content)
	if !ok {
		schemeEnd, ok = noteMatchesIgnoringCase(u, "http://", start, content)
	}
	if !ok {
		return 0, false
	}
	end := schemeEnd
	for end < content.end() && !noteIsWhitespace(u[end]) {
		end++
	}
	trailing := ".,;:!?*_~"
	for end > schemeEnd {
		last := u[end-1]
		if strings.ContainsRune(trailing, last) {
			end--
		} else if last == ')' && noteHasUnmatchedCloser(u, start, end) {
			end--
		} else {
			break
		}
	}
	if end > schemeEnd {
		return end, true
	}
	return 0, false
}

func noteCodeSpan(u []rune, start int, content noteRange) (noteInline, int, bool) {
	openEnd := noteRunEnd(u, '`', start, content)
	length := openEnd - start
	index := openEnd
	for index < content.end() {
		if u[index] != '`' {
			index++
			continue
		}
		closeEnd := noteRunEnd(u, '`', index, content)
		if closeEnd-index == length {
			return noteInline{
				typ:     noteInlineCode,
				rng:     noteRangeOf(start, closeEnd),
				content: noteRangeOf(openEnd, index),
				markers: []noteRange{noteRangeOf(start, openEnd), noteRangeOf(index, closeEnd)},
			}, closeEnd, true
		}
		index = closeEnd
	}
	return noteInline{}, openEnd, false
}

type noteLinkScan struct {
	labelEnd    int
	end         int
	destination string
}

func noteScanLink(u []rune, open int, content noteRange) (noteLinkScan, bool) {
	depth, index := 0, open
	labelEnd, hasLabel := 0, false
	for index < content.end() && !hasLabel {
		switch u[index] {
		case '\\':
			index++
		case '[':
			depth++
		case ']':
			depth--
			if depth == 0 {
				labelEnd, hasLabel = index, true
			}
		}
		index++
	}
	if !hasLabel || labelEnd+1 >= content.end() || u[labelEnd+1] != '(' {
		return noteLinkScan{}, false
	}
	parentheses := 0
	index = labelEnd + 2
	for index < content.end() {
		unit := u[index]
		if noteIsWhitespace(unit) {
			return noteLinkScan{}, false
		}
		if unit == '\\' {
			index += 2
			continue
		}
		if unit == '(' {
			parentheses++
		}
		if unit == ')' {
			if parentheses == 0 {
				return noteLinkScan{
					labelEnd:    labelEnd,
					end:         index + 1,
					destination: string(u[labelEnd+2 : index]),
				}, true
			}
			parentheses--
			index++
			continue
		}
		index++
	}
	return noteLinkScan{}, false
}

func noteEmphasisKind(marker rune, length int) noteInlineType {
	if marker == '~' {
		return noteInlineStrikethrough
	}
	if length == 1 {
		return noteInlineEmphasis
	}
	if length == 2 {
		return noteInlineStrong
	}
	return noteInlineStrongEmphasis
}

type noteDelimiterRun struct {
	marker   rune
	start    int
	end      int
}

func (r noteDelimiterRun) length() int { return r.end - r.start }

func noteEmphasis(u []rune, content noteRange, blocked []bool) []noteInline {
	var found []noteInline
	var openers []noteDelimiterRun
	index := content.location
	for index < content.end() {
		marker := u[index]
		if blocked[index-content.location] || (marker != '*' && marker != '_' && marker != '~') {
			index++
			continue
		}
		end := index + 1
		for end < content.end() && u[end] == marker && !blocked[end-content.location] {
			end++
		}
		next := end
		if marker == '~' && end-index != 2 {
			index = next
			continue
		}
		var before, after rune
		hasBefore := index > content.location
		if hasBefore {
			before = u[index-1]
		}
		hasAfter := end < content.end()
		if hasAfter {
			after = u[end]
		}
		canOpen := hasAfter && !noteIsWhitespace(after)
		canClose := hasBefore && !noteIsWhitespace(before)
		if marker == '_' {
			canOpen = canOpen && !(hasBefore && noteIsAlphanumeric(before))
			canClose = canClose && !(hasAfter && noteIsAlphanumeric(after))
		}
		run := noteDelimiterRun{marker, index, end}
		if run.length() > 3 && canOpen != canClose {
			if canOpen {
				run.start = run.end - 3
			} else {
				run.end = run.start + 3
			}
		}
		for canClose && run.length() > 0 {
			openerIndex := -1
			for i := len(openers) - 1; i >= 0; i-- {
				if openers[i].marker == marker {
					openerIndex = i
					break
				}
			}
			if openerIndex < 0 {
				break
			}
			opener := openers[openerIndex]
			use := min(min(opener.length(), run.length()), 3)
			if marker == '~' {
				use = 2
			}
			openStart, openEnd := opener.end-use, opener.end
			closeStart, closeEnd := run.start, run.start+use
			found = append(found, noteInline{
				typ:     noteEmphasisKind(marker, use),
				rng:     noteRangeOf(openStart, closeEnd),
				content: noteRangeOf(openEnd, closeStart),
				markers: []noteRange{noteRangeOf(openStart, openEnd), noteRangeOf(closeStart, closeEnd)},
			})
			opener.end -= use
			run.start += use
			openers = openers[:openerIndex+1]
			if opener.length() > 0 {
				openers[openerIndex] = opener
			} else {
				openers = append(openers[:openerIndex], openers[openerIndex+1:]...)
			}
		}
		if canOpen && run.length() > 0 {
			openers = append(openers, run)
		}
		index = next
	}
	return found
}

func noteScanInlines(u []rune, content noteRange, inLabel bool) []noteInline {
	var found []noteInline
	blocked := make([]bool, content.length)
	block := func(r noteRange) {
		a := max(r.location, content.location)
		b := min(r.end(), content.end())
		for i := a; i < b; i++ {
			blocked[i-content.location] = true
		}
	}
	index := content.location
	for index < content.end() {
		unit := u[index]
		if unit == '\\' && index+1 < content.end() && noteIsASCIIPunctuation(u[index+1]) {
			block(noteRangeOf(index, index+2))
			index += 2
		} else if unit == '`' {
			span, end, ok := noteCodeSpan(u, index, content)
			if ok {
				found = append(found, span)
			}
			block(noteRangeOf(index, end))
			index = end
		} else if unit == '[' && !inLabel {
			link, ok := noteScanLink(u, index, content)
			if ok {
				isImage := index > content.location && u[index-1] == '!'
				if isImage {
					block(noteRangeOf(index-1, link.end))
				} else {
					label := noteRangeOf(index+1, link.labelEnd)
					found = append(found, noteInline{
						typ:         noteInlineLink,
						rng:         noteRangeOf(index, link.end),
						content:     label,
						markers:     []noteRange{noteRangeOf(index, index+1), noteRangeOf(link.labelEnd, link.end)},
						destination: link.destination,
					})
					found = append(found, noteScanInlines(u, label, true)...)
					block(noteRangeOf(index, link.end))
				}
				index = link.end
			} else {
				index++
			}
		} else if !inLabel && (unit|0x20) == 'h' {
			end, ok := noteAutolinkEnd(u, index, content)
			if ok {
				r := noteRangeOf(index, end)
				found = append(found, noteInline{typ: noteInlineAutolink, rng: r, content: r})
				block(r)
				index = end
			} else {
				index++
			}
		} else {
			index++
		}
	}
	found = append(found, noteEmphasis(u, content, blocked)...)
	return found
}

func noteMayStartInline(unit rune) bool {
	return unit == '*' || unit == '_' || unit == '~' || unit == '`' || unit == '[' || unit == '\\' || unit == ':'
}

type noteFence struct {
	marker    rune
	length    int
	language  string
	lineIndex int
}

type noteLineScan struct {
	u          []rune
	start, end int
}

func (s noteLineScan) indentEnd() int {
	i := s.start
	for i < s.end && noteIsSpaceOrTab(s.u[i]) {
		i++
	}
	return i
}

func (s noteLineScan) indentColumns() int {
	i, cols := s.start, 0
	for i < s.end && noteIsSpaceOrTab(s.u[i]) {
		if s.u[i] == '\t' {
			cols += 4
		} else {
			cols++
		}
		i++
	}
	return cols
}

func noteWholeLine(kind noteLineKind, start, contentEnd, lineEnd int) noteLine {
	line := noteLine{kind: kind, rng: noteRangeOf(start, lineEnd), content: noteRange{contentEnd, 0}}
	m := noteRangeOf(start, contentEnd)
	line.marker = &m
	return line
}

func notePlainLine(kind noteLineKind, start, lineEnd, contentStart, contentEnd int) noteLine {
	return noteLine{kind: kind, rng: noteRangeOf(start, lineEnd), content: noteRangeOf(contentStart, contentEnd)}
}

func noteMarkedLine(kind noteLineKind, start, lineEnd, markerEnd, contentEnd int) noteLine {
	line := noteLine{kind: kind, rng: noteRangeOf(start, lineEnd), content: noteRangeOf(markerEnd, contentEnd)}
	m := noteRangeOf(start, markerEnd)
	line.marker = &m
	return line
}

func noteSeparatedAfter(u []rune, index, end int) (int, bool) {
	if index == end {
		return index, true
	}
	if noteIsSpaceOrTab(u[index]) {
		return index + 1, true
	}
	return 0, false
}

func noteScanCloses(scan noteLineScan, fence noteFence) bool {
	if scan.indentColumns() > 3 {
		return false
	}
	runEnd := noteRunEnd(scan.u, fence.marker, scan.indentEnd(), noteRangeOf(scan.start, scan.end))
	if runEnd-scan.indentEnd() < fence.length {
		return false
	}
	for i := runEnd; i < scan.end; i++ {
		if !noteIsSpaceOrTab(scan.u[i]) {
			return false
		}
	}
	return true
}

func noteScanOpensFence(scan noteLineScan, lineIndex int) (noteFence, bool) {
	if scan.indentColumns() > 3 {
		return noteFence{}, false
	}
	first := scan.indentEnd()
	if first >= scan.end {
		return noteFence{}, false
	}
	marker := scan.u[first]
	if marker != '`' && marker != '~' {
		return noteFence{}, false
	}
	runEnd := noteRunEnd(scan.u, marker, first, noteRangeOf(scan.start, scan.end))
	if runEnd-first < 3 {
		return noteFence{}, false
	}
	if marker == '`' {
		for i := runEnd; i < scan.end; i++ {
			if scan.u[i] == '`' {
				return noteFence{}, false
			}
		}
	}
	wordStart := runEnd
	for wordStart < scan.end && noteIsSpaceOrTab(scan.u[wordStart]) {
		wordStart++
	}
	wordEnd := wordStart
	for wordEnd < scan.end && !noteIsSpaceOrTab(scan.u[wordEnd]) {
		wordEnd++
	}
	return noteFence{
		marker:    marker,
		length:    runEnd - first,
		language:  string(scan.u[wordStart:wordEnd]),
		lineIndex: lineIndex,
	}, true
}

func noteScanBlock(u []rune, start, end, lineEnd int) noteLine {
	scan := noteLineScan{u, start, end}
	allSpace := true
	for i := start; i < end; i++ {
		if !noteIsSpaceOrTab(u[i]) {
			allSpace = false
			break
		}
	}
	if allSpace {
		return notePlainLine(noteLineKind{typ: noteLineBlank}, start, lineEnd, start, end)
	}

	cols := scan.indentColumns()
	if cols <= 3 {
		var marks []rune
		for i := start; i < end; i++ {
			if !noteIsSpaceOrTab(u[i]) {
				marks = append(marks, u[i])
			}
		}
		if len(marks) >= 3 && (marks[0] == '-' || marks[0] == '*' || marks[0] == '_') {
			allSame := true
			for _, c := range marks {
				if c != marks[0] {
					allSame = false
					break
				}
			}
			if allSame {
				return noteWholeLine(noteLineKind{typ: noteLineRule}, start, end, lineEnd)
			}
		}
	}
	first := scan.indentEnd()
	if cols <= 3 {
		hashesEnd := noteRunEnd(u, '#', first, noteRangeOf(start, end))
		level := hashesEnd - first
		if level >= 1 && level <= 6 {
			if markerEnd, ok := noteSeparatedAfter(u, hashesEnd, end); ok {
				return noteMarkedLine(noteLineKind{typ: noteLineHeading, headingLevel: level}, start, lineEnd, markerEnd, end)
			}
		}
		if first < end && u[first] == '>' {
			index, depth := first, 0
			for index < end && u[index] == '>' {
				depth++
				index++
				if index < end && u[index] == ' ' {
					index++
				}
			}
			if depth > 0 {
				return noteMarkedLine(noteLineKind{typ: noteLineQuote, quoteDepth: depth}, start, lineEnd, index, end)
			}
		}
	}
	if first < end {
		unit := u[first]
		if unit == '-' || unit == '*' || unit == '+' {
			if first+1 < end {
				if markerEnd, ok := noteSeparatedAfter(u, first+1, end); ok {
					open := first + 1 + 1
					if markerEnd == open && open+2 < end && u[open] == '[' && u[open+2] == ']' &&
						(u[open+1] == ' ' || u[open+1] == 'x' || u[open+1] == 'X') {
						if taskEnd, ok := noteSeparatedAfter(u, open+3, end); ok {
							line := noteMarkedLine(noteLineKind{
								typ:     noteLineTask,
								checked: u[open+1] != ' ',
							}, start, lineEnd, taskEnd, end)
							cb := noteRangeOf(open, open+3)
							line.checkbox = &cb
							return line
						}
					}
					return noteMarkedLine(noteLineKind{typ: noteLineBullet}, start, lineEnd, markerEnd, end)
				}
			}
		} else {
			digitsEnd := first
			for digitsEnd < end && noteIsDigit(u[digitsEnd]) {
				digitsEnd++
			}
			digits := digitsEnd - first
			if digits >= 1 && digits <= 9 && digitsEnd < end &&
				(u[digitsEnd] == '.' || u[digitsEnd] == ')') {
				if digitsEnd+1 < end {
					if markerEnd, ok := noteSeparatedAfter(u, digitsEnd+1, end); ok {
						number := 0
						for i := first; i < digitsEnd; i++ {
							number = number*10 + int(u[i]-'0')
						}
						return noteMarkedLine(noteLineKind{typ: noteLineOrdered, orderedNumber: number}, start, lineEnd, markerEnd, end)
					}
				}
			}
		}
	}
	return notePlainLine(noteLineKind{typ: noteLineParagraph}, start, lineEnd, start, end)
}

func noteLineBounds(u []rune, start int) (int, int) {
	index := start
	for index < len(u) {
		c := u[index]
		if c == '\n' || c == 0x85 || c == 0x2028 || c == 0x2029 {
			return index, index + 1
		}
		if c == '\r' {
			crlf := index+1 < len(u) && u[index+1] == '\n'
			if crlf {
				return index, index + 2
			}
			return index, index + 1
		}
		index++
	}
	return index, index
}

func noteTableCells(line noteLine, u []rune) ([][2]int, bool) {
	rowStart, rowEnd := line.content.location, line.content.end()
	for rowStart < rowEnd && noteIsSpaceOrTab(u[rowStart]) {
		rowStart++
	}
	for rowEnd > rowStart && noteIsSpaceOrTab(u[rowEnd-1]) {
		rowEnd--
	}
	if rowStart == rowEnd {
		return nil, false
	}
	var cells [][2]int
	cellStart := rowStart
	sawPipe := false
	index := rowStart
	for index < rowEnd {
		if u[index] == '\\' {
			index += 2
			continue
		}
		if u[index] == '|' {
			sawPipe = true
			cells = append(cells, [2]int{cellStart, index})
			cellStart = index + 1
		}
		index++
	}
	if !sawPipe {
		return nil, false
	}
	cells = append(cells, [2]int{min(cellStart, rowEnd), rowEnd})
	if u[rowStart] == '|' {
		cells = cells[1:]
	}
	if u[rowEnd-1] == '|' && rowEnd-rowStart > 1 && len(cells) > 0 {
		cells = cells[:len(cells)-1]
	}
	return cells, true
}

func noteIsDelimiterCell(cell [2]int, u []rune) bool {
	a, b := cell[0], cell[1]
	for a < b && noteIsSpaceOrTab(u[a]) {
		a++
	}
	for b > a && noteIsSpaceOrTab(u[b-1]) {
		b--
	}
	if a < b && u[a] == ':' {
		a++
	}
	if b > a && u[b-1] == ':' {
		b--
	}
	if a >= b {
		return false
	}
	for i := a; i < b; i++ {
		if u[i] != '-' {
			return false
		}
	}
	return true
}

func noteTabled(lines []noteLine, u []rune) []noteLine {
	result := append([]noteLine(nil), lines...)
	for index := 0; index+1 < len(lines); {
		if lines[index].kind.typ != noteLineParagraph || lines[index+1].kind.typ != noteLineParagraph {
			index++
			continue
		}
		header, okHeader := noteTableCells(lines[index], u)
		delimiter, okDelimiter := noteTableCells(lines[index+1], u)
		ok := okHeader && okDelimiter && len(header) == len(delimiter)
		if ok {
			for _, cell := range delimiter {
				if !noteIsDelimiterCell(cell, u) {
					ok = false
					break
				}
			}
		}
		if !ok {
			index++
			continue
		}
		end := index + 2
		for end < len(lines) && lines[end].kind.typ == noteLineParagraph {
			if _, has := noteTableCells(lines[end], u); !has {
				break
			}
			end++
		}
		for row := index; row < end; row++ {
			line := lines[row]
			line.kind = noteLineKind{typ: noteLineTable}
			line.marker = nil
			line.checkbox = nil
			line.level = 0
			result[row] = line
		}
		index = end
	}
	return result
}

func noteLeveled(lines []noteLine, indents []int) []noteLine {
	var stack []int
	for index := range lines {
		line := &lines[index]
		if line.kind.typ == noteLineBlank {
			continue
		}
		if line.kind.isList() {
			indent := 0
			if index < len(indents) {
				indent = indents[index]
			}
			for len(stack) > 0 && stack[len(stack)-1] > indent {
				stack = stack[:len(stack)-1]
			}
			if len(stack) == 0 || stack[len(stack)-1] < indent {
				stack = append(stack, indent)
			}
			line.level = min(len(stack)-1, 6)
		} else {
			stack = nil
		}
	}
	return lines
}

func parseNoteMarkdown(source string) noteMarkdown {
	md := noteMarkdown{units: []rune(source)}
	var lines []noteLine
	var indents []int
	var fence *noteFence
	start, count := 0, len(md.units)
	for start < count {
		contentEnd, end := noteLineBounds(md.units, start)
		scan := noteLineScan{md.units, start, contentEnd}
		if fence != nil {
			if noteScanCloses(scan, *fence) {
				lines = append(lines, noteWholeLine(noteLineKind{typ: noteLineFenceClose}, start, contentEnd, end))
				md.fenceBlocks = append(md.fenceBlocks, [2]int{fence.lineIndex, len(lines) - 1})
				fence = nil
			} else {
				lines = append(lines, noteLine{
					kind:    noteLineKind{typ: noteLineCode},
					rng:     noteRangeOf(start, end),
					content: noteRangeOf(start, contentEnd),
				})
			}
			indents = append(indents, 0)
		} else if opened, ok := noteScanOpensFence(scan, len(lines)); ok {
			kind := noteLineKind{typ: noteLineFenceOpen, language: opened.language}
			lines = append(lines, noteWholeLine(kind, start, contentEnd, end))
			indents = append(indents, 0)
			fence = &opened
		} else {
			lines = append(lines, noteScanBlock(md.units, start, contentEnd, end))
			indents = append(indents, scan.indentColumns())
		}
		start = end
	}
	if fence != nil {
		md.fenceBlocks = append(md.fenceBlocks, [2]int{fence.lineIndex, len(lines) - 1})
	}
	addEmpty := len(lines) == 0 || lines[len(lines)-1].content.end() < lines[len(lines)-1].rng.end()
	if addEmpty {
		lines = append(lines, noteLine{
			kind:    noteLineKind{typ: noteLineBlank},
			rng:     noteRange{count, 0},
			content: noteRange{count, 0},
		})
		indents = append(indents, 0)
	}
	md.lines = noteLeveled(noteTabled(lines, md.units), indents)
	return md
}

// ---- Title ---------------------------------------------------------------

const (
	noteTitleHeadBytes    = 4096
	noteTitleScanLimit    = 1024
	noteTitleDisplayLimit = 120
)

func noteIsUnnamed(title string) bool {
	const prefix = "Untitled"
	if !strings.HasPrefix(title, prefix) {
		return false
	}
	suffix := []rune(title[len(prefix):])
	if len(suffix) == 0 {
		return true
	}
	if suffix[0] != ' ' || len(suffix) == 1 {
		return false
	}
	for i := 1; i < len(suffix); i++ {
		if suffix[i] < '0' || suffix[i] > '9' {
			return false
		}
	}
	return true
}

func noteDisplayName(title string) string {
	if noteIsUnnamed(title) {
		return "Untitled" + title[8:]
	}
	return title
}

func noteVisibleText(line *noteLine, md *noteMarkdown) string {
	switch line.kind.typ {
	case noteLineBlank, noteLineRule, noteLineFenceOpen, noteLineFenceClose:
		return ""
	}
	inlines := md.inlinesOf(line)
	var markers []noteRange
	for _, span := range inlines {
		markers = append(markers, span.markers...)
	}
	sort.Slice(markers, func(i, j int) bool { return markers[i].location < markers[j].location })
	var visible []rune
	cursor := line.content.location
	for _, marker := range markers {
		if marker.location > cursor {
			visible = append(visible, md.units[cursor:min(marker.location, line.content.end())]...)
		}
		cursor = marker.end()
	}
	if cursor < line.content.end() {
		visible = append(visible, md.units[cursor:line.content.end()]...)
	}
	return noteTrim(string(visible))
}

func noteFirstLine(source string) (string, bool) {
	head := []rune(source)
	if len(head) > noteTitleScanLimit {
		head = head[:noteTitleScanLimit]
	}
	md := parseNoteMarkdown(string(head))
	for i := range md.lines {
		title := []rune(noteVisibleText(&md.lines[i], &md))
		if len(title) == 0 {
			continue
		}
		if len(title) > noteTitleDisplayLimit {
			title = title[:noteTitleDisplayLimit]
		}
		return string(title), true
	}
	return "", false
}

// ---- File naming ---------------------------------------------------------

func noteFoldName(s string) string { return Normalized(s) }

func noteValidatedTitle(raw string) (string, bool) {
	title := noteTrim(raw)
	if r := []rune(title); len(r) >= 3 && noteFoldName(string(r[len(r)-3:])) == ".md" {
		title = string(r[:len(r)-3])
	}
	title = noteTrim(title)
	r := []rune(title)
	if len(r) == 0 || title == "." || title == ".." || r[0] == '.' {
		return "", false
	}
	for _, c := range r {
		if c == '/' || c == '\\' || c == 0 || c == ':' || c == '*' || c == '?' || c == '"' ||
			c == '<' || c == '>' || c == '|' || c < 0x20 {
			return "", false
		}
	}
	folded := noteFoldName(title)
	reserved := []string{
		"con", "prn", "aux", "nul",
		"com1", "com2", "com3", "com4", "com5", "com6", "com7", "com8", "com9",
		"lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9",
	}
	for _, name := range reserved {
		if folded == name {
			return "", false
		}
	}
	return title, true
}

func noteUniqueCandidate(base string, suffix int) string {
	if suffix == 1 {
		return base + ".md"
	}
	return base + " " + strconv.Itoa(suffix) + ".md"
}

func noteChooseUniqueName(base string, existingIDs []string, renamingID string) string {
	occupied := make([]string, 0, len(existingIDs))
	for _, id := range existingIDs {
		if id != renamingID {
			occupied = append(occupied, noteFoldName(id))
		}
	}
	selfFolded := ""
	if renamingID != "" {
		selfFolded = noteFoldName(renamingID)
	}
	for suffix := 1; ; suffix++ {
		candidate := noteUniqueCandidate(base, suffix)
		folded := noteFoldName(candidate)
		self := renamingID != "" && folded == selfFolded
		taken := false
		for _, id := range occupied {
			if id == folded {
				taken = true
				break
			}
		}
		if self || !taken {
			return candidate
		}
	}
}

func noteValidNoteID(id string) bool {
	if id == "" || id == "." || id == ".." {
		return false
	}
	for _, c := range id {
		if c == '/' || c == '\\' || c == ':' || c == 0 || c < 0x20 {
			return false
		}
	}
	r := []rune(id)
	if len(r) < 4 || noteFoldName(string(r[len(r)-3:])) != ".md" {
		return false
	}
	return true
}

// ---- Storage -------------------------------------------------------------

type noteSummary struct {
	id            string
	title         string
	firstLine     string
	hasFirstLine  bool
	modified      int64 // nanoseconds since the Unix epoch
}

func (s noteSummary) displayTitle() string {
	if s.hasFirstLine {
		return s.firstLine
	}
	return noteDisplayName(s.title)
}

type noteDocument struct {
	id     string
	source string
}

func noteJoinPath(dir, name string) string {
	if dir == "" {
		return name
	}
	return filepath.Join(dir, name)
}

func noteEnsureDir(dir string) bool {
	if dir == "" {
		return false
	}
	return os.MkdirAll(dir, 0o755) == nil
}

func noteReadBytes(path string, maxBytes int) ([]byte, bool) {
	file, err := os.Open(path)
	if err != nil {
		return nil, false
	}
	defer file.Close()
	info, err := file.Stat()
	if err != nil || info.IsDir() {
		return nil, false
	}
	size := info.Size()
	if size < 0 {
		return nil, false
	}
	want := size
	if maxBytes >= 0 && want > int64(maxBytes) {
		want = int64(maxBytes)
	}
	buf := make([]byte, want)
	got, err := readFull(file, buf)
	if err != nil && got == 0 && want > 0 {
		return nil, false
	}
	return buf[:got], true
}

func readFull(file *os.File, buf []byte) (int, error) {
	got := 0
	for got < len(buf) {
		n, err := file.Read(buf[got:])
		got += n
		if err != nil {
			return got, err
		}
		if n == 0 {
			break
		}
	}
	return got, nil
}

func noteWriteBytesAtomic(dir, id string, bytes []byte, replace bool) bool {
	if !noteEnsureDir(dir) || !noteValidNoteID(id) {
		return false
	}
	dest := noteJoinPath(dir, id)
	temp := noteJoinPath(dir, fmt.Sprintf(".~%s.%d.tmp", id, os.Getpid()))
	file, err := os.OpenFile(temp, os.O_CREATE|os.O_WRONLY|os.O_TRUNC, 0o644)
	if err != nil {
		return false
	}
	ok := true
	if _, err := file.Write(bytes); err != nil {
		ok = false
	}
	if ok {
		_ = file.Sync()
	}
	if err := file.Close(); err != nil {
		ok = false
	}
	if !ok {
		_ = os.Remove(temp)
		return false
	}
	if err := noteMoveFile(temp, dest, replace); err != nil {
		_ = os.Remove(temp)
		return false
	}
	return true
}

func noteSave(dir, id, source string) bool {
	return noteWriteBytesAtomic(dir, id, []byte(source), true)
}

func noteRead(dir, id string) (string, bool) {
	if !noteValidNoteID(id) {
		return "", false
	}
	bytes, ok := noteReadBytes(noteJoinPath(dir, id), -1)
	if !ok || !utf8.Valid(bytes) {
		return "", false
	}
	return string(bytes), true
}

func noteReadFirstLine(path string) (string, bool) {
	head, ok := noteReadBytes(path, noteTitleHeadBytes)
	if !ok || len(head) == 0 {
		return "", false
	}
	for dropped := 0; dropped <= 3 && dropped < len(head); dropped++ {
		part := head[:len(head)-dropped]
		if utf8.Valid(part) {
			return noteFirstLine(string(part))
		}
	}
	return "", false
}

func noteList(dir string) []noteSummary {
	var out []noteSummary
	if !noteEnsureDir(dir) {
		return out
	}
	entries, err := os.ReadDir(dir)
	if err != nil {
		return out
	}
	for _, entry := range entries {
		if entry.IsDir() {
			continue
		}
		id := entry.Name()
		if !noteValidNoteID(id) {
			continue
		}
		info, err := entry.Info()
		if err != nil {
			continue
		}
		summary := noteSummary{
			id:       id,
			title:    id[:len(id)-3],
			modified: info.ModTime().UnixNano(),
		}
		if noteIsUnnamed(summary.title) {
			if first, ok := noteReadFirstLine(noteJoinPath(dir, id)); ok {
				summary.firstLine, summary.hasFirstLine = first, true
			}
		}
		out = append(out, summary)
	}
	sort.Slice(out, func(i, j int) bool {
		if out[i].modified != out[j].modified {
			return out[i].modified > out[j].modified
		}
		return noteFoldName(out[i].displayTitle()) < noteFoldName(out[j].displayTitle())
	})
	return out
}

func noteCreate(dir, title, source string) (noteDocument, bool) {
	base, ok := noteValidatedTitle(title)
	if !ok || !noteEnsureDir(dir) {
		return noteDocument{}, false
	}
	existing := noteList(dir)
	ids := make([]string, 0, len(existing))
	for _, s := range existing {
		ids = append(ids, s.id)
	}
	for suffix := 1; suffix < 100000; suffix++ {
		candidate := noteUniqueCandidate(base, suffix)
		folded := noteFoldName(candidate)
		taken := false
		for _, id := range ids {
			if noteFoldName(id) == folded {
				taken = true
				break
			}
		}
		if taken {
			continue
		}
		if _, err := os.Stat(noteJoinPath(dir, candidate)); err == nil {
			continue
		}
		if noteWriteBytesAtomic(dir, candidate, []byte(source), false) {
			return noteDocument{id: candidate, source: source}, true
		}
		if _, err := os.Stat(noteJoinPath(dir, candidate)); err != nil {
			return noteDocument{}, false
		}
	}
	return noteDocument{}, false
}

func noteRename(dir, oldID, rawTitle string) (string, bool) {
	if !noteValidNoteID(oldID) {
		return "", false
	}
	base, ok := noteValidatedTitle(rawTitle)
	if !ok {
		return "", false
	}
	oldPath := noteJoinPath(dir, oldID)
	if _, err := os.Stat(oldPath); err != nil {
		return "", false
	}
	existing := noteList(dir)
	ids := make([]string, 0, len(existing))
	for _, s := range existing {
		ids = append(ids, s.id)
	}
	candidate := noteChooseUniqueName(base, ids, oldID)
	if candidate == oldID {
		return oldID, true
	}
	if err := noteMoveFile(oldPath, noteJoinPath(dir, candidate), false); err != nil {
		return "", false
	}
	return candidate, true
}

func noteTrash(dir, id string) bool {
	if !noteValidNoteID(id) {
		return false
	}
	path, err := filepath.Abs(noteJoinPath(dir, id))
	if err != nil {
		return false
	}
	return mygo.Shell.TrashItem(path) == nil
}

// ---- Reveal policy -------------------------------------------------------

func noteRevealedLines(selection noteRange, md *noteMarkdown, focused bool) []bool {
	revealed := make([]bool, len(md.lines))
	if !focused || selection.location < 0 || selection.location > len(md.units) {
		return revealed
	}
	first, last := md.lineIndexes(selection)
	if first >= last {
		return revealed
	}
	for i := first; i < last && i < len(revealed); i++ {
		revealed[i] = true
	}
	low, high := first, last-1
	for _, block := range md.fenceBlocks {
		if block[1] < low || block[0] > high {
			continue
		}
		if block[0] >= 0 && block[0] < len(revealed) {
			revealed[block[0]] = true
		}
		if block[1] >= 0 && block[1] < len(revealed) {
			revealed[block[1]] = true
		}
	}
	return revealed
}

func noteHidesMarker(line *noteLine, revealed bool) bool {
	return line.marker != nil && (!revealed || line.kind.typ == noteLineBullet)
}

// ---- Search --------------------------------------------------------------

type noteQuery struct {
	terms []string
}

func (q noteQuery) empty() bool { return len(q.terms) == 0 }

func noteMakeQuery(raw string) noteQuery {
	var q noteQuery
	var current []rune
	for _, c := range raw {
		if noteIsSpace(c) {
			if len(current) > 0 {
				q.terms = append(q.terms, string(current))
				current = nil
			}
		} else {
			current = append(current, c)
		}
	}
	if len(current) > 0 {
		q.terms = append(q.terms, string(current))
	}
	return q
}

type noteSearchText struct {
	units  []rune
	humps  []int
	folded string
}

func noteSearchTextOf(raw string) noteSearchText {
	t := Text(raw)
	if t.Units != nil {
		return noteSearchText{units: t.Units, humps: t.Humps, folded: t.Folded()}
	}
	return noteSearchText{units: []rune(t.Folded()), humps: t.Humps, folded: t.Folded()}
}

func noteScoreTerm(term noteSearchText, target noteSearchText) (noteOutcome, bool) {
	if len(term.units) == 0 {
		return noteOutcome{}, false
	}
	o, ok := MatchView(term.units, target.units, target.humps)
	if !ok || !Accepts(o, len(term.units)) {
		return noteOutcome{}, false
	}
	return noteOutcome{exact: o.Exact, score: o.Score}, true
}

type noteOutcome struct {
	exact bool
	score int
}

func noteScoreNote(query noteQuery, summary noteSummary, source string, hasSource bool) (int64, bool) {
	if query.empty() {
		return 0, false
	}
	var titleScore int64
	titleMatches := 0
	titleText := noteSearchTextOf(summary.displayTitle())
	var bodyText noteSearchText
	bodyReady := false
	for _, term := range query.terms {
		termText := noteSearchTextOf(term)
		qLen := len(termText.units)
		qLetters := countLetters(termText.units)
		_ = qLetters
		if o, ok := noteScoreTerm(termText, titleText); ok {
			titleMatches++
			if o.exact {
				titleScore += 100000
			} else {
				titleScore += min(int64(o.score)*100, 500000)
			}
			continue
		}
		if !hasSource {
			return 0, false
		}
		if !bodyReady {
			bodyText = noteSearchTextOf(source)
			bodyReady = true
		}
		if !strings.Contains(bodyText.folded, termText.folded) {
			o, ok := MatchView(termText.units, bodyText.units, bodyText.humps)
			if !ok || !Accepts(o, qLen) {
				return 0, false
			}
		}
	}
	var band int64
	switch {
	case titleMatches == len(query.terms):
		band = 2000000
	case titleMatches > 0:
		band = 1000000
	}
	return band + titleScore, true
}

type noteSearchResult struct {
	summary noteSummary
	score   int64
}

type noteCachedNote struct {
	summary     noteSummary
	titleText   noteSearchText
	foldedTitle string
	bodyLoaded  bool
	bodyOK      bool
	bodyText    noteSearchText
}

type noteSearchCache struct {
	loaded bool
	notes  []noteCachedNote
}

func (c *noteSearchCache) clear() {
	c.loaded = false
	c.notes = nil
}

func (c *noteSearchCache) ensureLoaded(dir string) {
	if c.loaded {
		return
	}
	c.loaded = true
	summaries := noteList(dir)
	c.notes = make([]noteCachedNote, 0, len(summaries))
	for _, s := range summaries {
		display := s.displayTitle()
		titleText := noteSearchTextOf(display)
		c.notes = append(c.notes, noteCachedNote{
			summary:     s,
			titleText:   titleText,
			foldedTitle: titleText.folded,
		})
	}
}

func noteSearchCachedLimit(dir string, cache *noteSearchCache, rawQuery string, limit int) []noteSummary {
	cache.ensureLoaded(dir)
	query := noteMakeQuery(rawQuery)
	if query.empty() {
		out := make([]noteSummary, 0, len(cache.notes))
		for _, cn := range cache.notes {
			out = append(out, cn.summary)
		}
		return out
	}
	if limit == 0 {
		return nil
	}
	type preparedTerm struct {
		text noteSearchText
		len  int
	}
	terms := make([]preparedTerm, 0, len(query.terms))
	for _, term := range query.terms {
		t := noteSearchTextOf(term)
		terms = append(terms, preparedTerm{text: t, len: len(t.units)})
	}
	type hit struct {
		index int
		score int64
	}
	var hits []hit
	for i := range cache.notes {
		cn := &cache.notes[i]
		var titleScore int64
		titleMatches := 0
		matched := true
		for _, term := range terms {
			o, ok := noteScoreTerm(term.text, cn.titleText)
			if ok {
				titleMatches++
				if o.exact {
					titleScore += 100000
				} else {
					titleScore += min(int64(o.score)*100, 500000)
				}
				continue
			}
			if !cn.bodyLoaded {
				cn.bodyLoaded = true
				if text, ok := noteRead(dir, cn.summary.id); ok {
					cn.bodyText = noteSearchTextOf(text)
					cn.bodyOK = true
				}
			}
			if !cn.bodyOK {
				matched = false
				break
			}
			if !strings.Contains(cn.bodyText.folded, term.text.folded) {
				bo, ok := MatchView(term.text.units, cn.bodyText.units, cn.bodyText.humps)
				if !ok || !Accepts(bo, term.len) {
					matched = false
					break
				}
			}
		}
		if !matched {
			continue
		}
		var band int64
		switch {
		case titleMatches == len(terms):
			band = 2000000
		case titleMatches > 0:
			band = 1000000
		}
		hits = append(hits, hit{i, band + titleScore})
	}
	sort.Slice(hits, func(i, j int) bool {
		a, b := hits[i], hits[j]
		if a.score != b.score {
			return a.score > b.score
		}
		na, nb := &cache.notes[a.index], &cache.notes[b.index]
		if na.summary.modified != nb.summary.modified {
			return na.summary.modified > nb.summary.modified
		}
		return na.foldedTitle < nb.foldedTitle
	})
	if len(hits) > limit {
		hits = hits[:limit]
	}
	out := make([]noteSummary, 0, len(hits))
	for _, h := range hits {
		out = append(out, cache.notes[h.index].summary)
	}
	return out
}

func noteSearchCached(dir string, cache *noteSearchCache, rawQuery string) []noteSummary {
	return noteSearchCachedLimit(dir, cache, rawQuery, 200)
}

func noteSearchLimit(dir, rawQuery string, limit int) []noteSearchResult {
	var results []noteSearchResult
	query := noteMakeQuery(rawQuery)
	if query.empty() || limit == 0 {
		return results
	}
	for _, summary := range noteList(dir) {
		text, hasSource := noteRead(dir, summary.id)
		if score, ok := noteScoreNote(query, summary, text, hasSource); ok {
			results = append(results, noteSearchResult{summary, score})
		}
	}
	sort.Slice(results, func(i, j int) bool {
		a, b := results[i], results[j]
		if a.score != b.score {
			return a.score > b.score
		}
		if a.summary.modified != b.summary.modified {
			return a.summary.modified > b.summary.modified
		}
		return noteFoldName(a.summary.displayTitle()) < noteFoldName(b.summary.displayTitle())
	})
	if len(results) > limit {
		results = results[:limit]
	}
	return results
}

func noteSearch(dir, rawQuery string) []noteSearchResult {
	return noteSearchLimit(dir, rawQuery, 200)
}

// ---- Find in note --------------------------------------------------------

func noteFindMatches(source, query string) []noteRange {
	var out []noteRange
	if query == "" {
		return out
	}
	src := []rune(strings.ToLower(source))
	q := []rune(strings.ToLower(query))
	if len(q) > len(src) || len(q) == 0 {
		return out
	}
	for from := 0; from+len(q) <= len(src); {
		at := -1
		for i := from; i+len(q) <= len(src); i++ {
			match := true
			for j := range q {
				if src[i+j] != q[j] {
					match = false
					break
				}
			}
			if match {
				at = i
				break
			}
		}
		if at < 0 {
			break
		}
		out = append(out, noteRangeOf(at, at+len(q)))
		from = at + len(q)
	}
	return out
}

func noteFindNextIndex(matches []noteRange, from int, backward bool) int {
	if len(matches) == 0 {
		return -1
	}
	if !backward {
		for i := range matches {
			if matches[i].location >= from {
				return i
			}
		}
		return 0
	}
	for i := len(matches) - 1; i >= 0; i-- {
		if matches[i].location <= from {
			return i
		}
	}
	return len(matches) - 1
}

// ---- Edit plans ----------------------------------------------------------

type noteInlineStyle int

const (
	noteInlineBold noteInlineStyle = iota
	noteInlineItalic
	noteInlineStrikethroughStyle
	noteInlineCodeStyle
)

type noteListStyle int

const (
	noteListBulletStyle noteListStyle = iota
	noteListOrderedStyle
	noteListTaskStyle
)

type noteEditPlan struct {
	valid       bool
	rng         noteRange
	replacement string
	selection   noteRange
}

type noteEdit struct {
	rng         noteRange
	replacement string
}

func noteMakePlan(r noteRange, replacement string, selection noteRange) (noteEditPlan, bool) {
	return noteEditPlan{valid: true, rng: r, replacement: replacement, selection: selection}, true
}

func noteHeadingMarker(level int) string {
	if level > 0 {
		return strings.Repeat("#", level) + " "
	}
	return ""
}

func noteDelimiter(style noteInlineStyle) string {
	switch style {
	case noteInlineBold:
		return "**"
	case noteInlineItalic:
		return "_"
	case noteInlineStrikethroughStyle:
		return "~~"
	case noteInlineCodeStyle:
		return "`"
	}
	return ""
}

func noteMatchesStyle(kind noteInlineType, style noteInlineStyle) bool {
	switch kind {
	case noteInlineStrong, noteInlineStrongEmphasis:
		return style == noteInlineBold
	case noteInlineEmphasis:
		return style == noteInlineItalic
	case noteInlineStrikethrough:
		return style == noteInlineStrikethroughStyle
	case noteInlineCode:
		return style == noteInlineCodeStyle
	}
	return false
}

func noteIsWebURL(s string) bool {
	lower := strings.ToLower(s)
	scheme := 0
	if strings.HasPrefix(lower, "https://") {
		scheme = 8
	} else if strings.HasPrefix(lower, "http://") {
		scheme = 7
	} else {
		return false
	}
	if len(s) <= scheme {
		return false
	}
	for _, c := range s {
		if noteIsWhitespace(c) {
			return false
		}
	}
	return true
}

type noteDocEdit struct {
	text []rune
	md   *noteMarkdown
}

func (d *noteDocEdit) indentEnd(line *noteLine) int {
	i := line.rng.location
	for i < line.content.end() && noteIsSpaceOrTab(d.text[i]) {
		i++
	}
	return i
}

func (d *noteDocEdit) digitsEnd(start int) int {
	i := start
	for i < len(d.text) && noteIsDigit(d.text[i]) {
		i++
	}
	return i
}

func (d *noteDocEdit) trimmingWhitespace(r noteRange) noteRange {
	a, b := r.location, r.end()
	for a < b && noteIsWhitespace(d.text[a]) {
		a++
	}
	for b > a && noteIsWhitespace(d.text[b-1]) {
		b--
	}
	return noteRangeOf(a, b)
}

func (d *noteDocEdit) styledLine(selection noteRange) (noteLine, noteRange, bool) {
	first, last := d.md.lineIndexes(selection)
	if last-first != 1 {
		return noteLine{}, noteRange{}, false
	}
	line := d.md.lines[first]
	if line.kind.isFenced() || line.kind.typ == noteLineRule || line.kind.typ == noteLineTable {
		return noteLine{}, noteRange{}, false
	}
	end := min(selection.end(), line.content.end())
	if selection.location > end {
		return noteLine{}, noteRange{}, false
	}
	return line, noteRangeOf(selection.location, end), true
}

func (d *noteDocEdit) wordAt(caret int, line noteLine) noteRange {
	start, end := caret, caret
	for start > line.content.location && noteIsAlphanumeric(d.text[start-1]) {
		start--
	}
	for end < line.content.end() && noteIsAlphanumeric(d.text[end]) {
		end++
	}
	return noteRangeOf(start, end)
}

func (d *noteDocEdit) removableSpan(style noteInlineStyle, r noteRange, line noteLine) (noteInline, bool) {
	inlines := d.md.inlinesOf(&line)
	if r.length <= 0 {
		for i := len(inlines) - 1; i >= 0; i-- {
			in := inlines[i]
			if noteMatchesStyle(in.typ, style) && in.content.location <= r.location && r.location <= in.content.end() {
				return in, true
			}
		}
		return noteInline{}, false
	}
	trimmed := d.trimmingWhitespace(r)
	if trimmed.length <= 0 {
		return noteInline{}, false
	}
	for i := len(inlines) - 1; i >= 0; i-- {
		in := inlines[i]
		if noteMatchesStyle(in.typ, style) && (in.content == trimmed || in.rng == trimmed) {
			return in, true
		}
	}
	return noteInline{}, false
}

func (d *noteDocEdit) removableLink(r noteRange, line noteLine) (noteInline, bool) {
	inlines := d.md.inlinesOf(&line)
	for i := len(inlines) - 1; i >= 0; i-- {
		in := inlines[i]
		if in.typ != noteInlineLink {
			continue
		}
		if in.rng.location <= r.location && r.end() <= in.rng.end() {
			return in, true
		}
	}
	return noteInline{}, false
}

func noteMapPosition(position int, edits []noteEdit) int {
	offset := 0
	for _, edit := range edits {
		written := len([]rune(edit.replacement))
		if position >= edit.rng.end() {
			offset += written - edit.rng.length
		} else {
			if position <= edit.rng.location {
				break
			}
			return edit.rng.location + offset + min(position-edit.rng.location, written)
		}
	}
	return position + offset
}

func (d *noteDocEdit) planEdits(edits []noteEdit, selection noteRange) (noteEditPlan, bool) {
	filtered := edits[:0]
	for _, e := range edits {
		if e.rng.length <= 0 && e.replacement == "" {
			continue
		}
		filtered = append(filtered, e)
	}
	edits = filtered
	if len(edits) == 0 {
		return noteEditPlan{}, false
	}
	first, last := edits[0], edits[len(edits)-1]
	var replacement strings.Builder
	cursor := first.rng.location
	for _, edit := range edits {
		if edit.rng.location > cursor {
			replacement.WriteString(string(d.text[cursor:edit.rng.location]))
		}
		replacement.WriteString(edit.replacement)
		cursor = edit.rng.end()
	}
	start := noteMapPosition(selection.location, edits)
	end := noteMapPosition(selection.end(), edits)
	return noteMakePlan(noteRangeOf(first.rng.location, last.rng.end()),
		replacement.String(), noteRangeOf(start, max(start, end)))
}

func (d *noteDocEdit) renumbering(around noteRange) []noteEdit {
	lines := d.md.lines
	if len(lines) == 0 {
		return nil
	}
	touchedFirst, touchedLastEx := d.md.lineIndexes(around)
	if touchedFirst >= touchedLastEx || touchedFirst >= len(lines) {
		return nil
	}
	first := touchedFirst
	last := min(touchedLastEx-1, len(lines)-1)
	continuesRun := func(line noteLine) bool {
		return line.kind.isList() || line.kind.typ == noteLineBlank
	}
	for first > 0 && continuesRun(lines[first-1]) {
		first--
	}
	for last+1 < len(lines) && continuesRun(lines[last+1]) {
		last++
	}
	nextNumber := map[int]int{}
	order := []int{}
	filter := func(keepLessOrEqual int) {
		kept := order[:0]
		for _, k := range order {
			if k <= keepLessOrEqual {
				kept = append(kept, k)
			} else {
				delete(nextNumber, k)
			}
		}
		order = kept
	}
	var edits []noteEdit
	for i := first; i <= last; i++ {
		line := lines[i]
		if line.kind.typ == noteLineBlank {
			continue
		}
		if line.kind.typ == noteLineBullet || line.kind.typ == noteLineTask {
			filter(line.level - 1)
		} else if line.kind.typ == noteLineOrdered {
			filter(line.level)
			expected := line.kind.orderedNumber
			if v, ok := nextNumber[line.level]; ok {
				expected = v
			}
			nextNumber[line.level] = expected + 1
			found := false
			for _, k := range order {
				if k == line.level {
					found = true
					break
				}
			}
			if !found {
				order = append(order, line.level)
			}
			if expected != line.kind.orderedNumber {
				start := d.indentEnd(&line)
				digits := noteRangeOf(start, d.digitsEnd(start))
				edits = append(edits, noteEdit{digits, strconv.Itoa(expected)})
			}
		} else {
			nextNumber = map[int]int{}
			order = nil
		}
	}
	return edits
}

func (d *noteDocEdit) renumbered(plan noteEditPlan, ok bool) (noteEditPlan, bool) {
	if !ok {
		return noteEditPlan{}, false
	}
	edited := noteReplaceRange(string(d.text), plan.rng, plan.replacement)
	written := noteRangeOf(plan.rng.location, plan.rng.location+len([]rune(plan.replacement)))
	editedRunes := []rune(edited)
	afterMD := parseNoteMarkdown(edited)
	after := noteDocEdit{text: editedRunes, md: &afterMD}
	fixes, okFixes := after.planEdits(after.renumbering(written), plan.selection)
	if !okFixes {
		return plan, true
	}
	finalText := noteReplaceRange(edited, fixes.rng, fixes.replacement)
	delta := len([]rune(plan.replacement)) - plan.rng.length
	start := min(plan.rng.location, fixes.rng.location)
	end := plan.rng.end()
	if fixes.rng.end() > plan.rng.end() {
		end = fixes.rng.end() - delta
	}
	fixesDelta := len([]rune(fixes.replacement)) - fixes.rng.length
	length := end - start + delta + fixesDelta
	if length < 0 {
		length = 0
	}
	finalRunes := []rune(finalText)
	a := min(max(0, start), len(finalRunes))
	b := min(max(a, a+length), len(finalRunes))
	return noteEditPlan{
		valid:       true,
		rng:         noteRangeOf(start, end),
		replacement: string(finalRunes[a:b]),
		selection:   fixes.selection,
	}, true
}

func (d *noteDocEdit) inserting(s string, caret int) (noteEditPlan, bool) {
	n := len([]rune(s))
	return noteMakePlan(noteRange{caret, 0}, s, noteRange{caret + n, 0})
}

func (d *noteDocEdit) renumberedInserting(s string, caret int) (noteEditPlan, bool) {
	plan, ok := d.inserting(s, caret)
	return d.renumbered(plan, ok)
}

func (d *noteDocEdit) renumberedRemoving(r noteRange, caret int) (noteEditPlan, bool) {
	plan, _ := noteMakePlan(r, "", noteRange{caret, 0})
	return d.renumbered(plan, true)
}

func (d *noteDocEdit) markerStart(line noteLine) int { return d.indentEnd(&line) }

func (d *noteDocEdit) newlineAt(selection noteRange) (noteEditPlan, bool) {
	if selection.length != 0 {
		return noteEditPlan{}, false
	}
	index, ok := d.md.lineIndex(selection.location)
	if !ok {
		return noteEditPlan{}, false
	}
	line := &d.md.lines[index]
	caret := selection.location
	if line.marker == nil || caret < line.content.location {
		return noteEditPlan{}, false
	}
	isEmptyItem := true
	for i := line.content.location; i < line.content.end(); i++ {
		if !noteIsWhitespace(d.text[i]) {
			isEmptyItem = false
			break
		}
	}
	switch line.kind.typ {
	case noteLineBullet, noteLineOrdered, noteLineTask:
		if isEmptyItem {
			if line.level == 0 {
				return d.renumberedRemoving(*line.marker, line.rng.location)
			}
			return d.outdent(selection)
		}
		lineStart := line.rng.location
		continuation := "\n" + string(d.text[lineStart:d.indentEnd(line)])
		if line.kind.typ == noteLineOrdered {
			start := d.indentEnd(line)
			delim := d.text[d.digitsEnd(start)]
			continuation += strconv.Itoa(line.kind.orderedNumber+1) + string(delim) + " "
		} else if line.kind.typ == noteLineTask {
			continuation += string(d.text[d.markerStart(*line)]) + " [ ] "
		} else {
			continuation += string(d.text[d.markerStart(*line)]) + " "
		}
		return d.renumberedInserting(continuation, caret)
	case noteLineQuote:
		if isEmptyItem {
			return noteMakePlan(*line.marker, "", noteRange{line.rng.location, 0})
		}
		return d.inserting("\n"+string(d.text[line.marker.location:line.marker.end()]), caret)
	default:
		return noteEditPlan{}, false
	}
}

func (d *noteDocEdit) deleteBackwardAt(selection noteRange) (noteEditPlan, bool) {
	if selection.length != 0 {
		return noteEditPlan{}, false
	}
	index, ok := d.md.lineIndex(selection.location)
	if !ok {
		return noteEditPlan{}, false
	}
	line := d.md.lines[index]
	if line.marker == nil || selection.location != line.content.location ||
		selection.location <= line.rng.location {
		return noteEditPlan{}, false
	}
	switch line.kind.typ {
	case noteLineBullet, noteLineOrdered, noteLineTask:
		if line.level == 0 {
			return d.renumberedRemoving(*line.marker, line.rng.location)
		}
		return d.outdent(selection)
	case noteLineQuote:
		return noteMakePlan(*line.marker, "", noteRange{line.rng.location, 0})
	default:
		return noteEditPlan{}, false
	}
}

func (d *noteDocEdit) indent(selection noteRange) (noteEditPlan, bool) {
	first, last := d.md.lineIndexes(selection)
	if first >= last {
		return noteEditPlan{}, false
	}
	for i := first; i < last; i++ {
		if !d.md.lines[i].kind.isList() || d.md.lines[i].level >= 6 {
			return noteEditPlan{}, false
		}
	}
	parent := -2
	for i := first - 1; i >= 0; i-- {
		if d.md.lines[i].kind.typ == noteLineBlank {
			continue
		}
		if d.md.lines[i].kind.isList() {
			parent = i
		} else {
			parent = -1
		}
		break
	}
	if parent < 0 || d.md.lines[first].level > d.md.lines[parent].level {
		return noteEditPlan{}, false
	}
	var edits []noteEdit
	for i := first; i < last; i++ {
		edits = append(edits, noteEdit{noteRange{d.md.lines[i].rng.location, 0}, "    "})
	}
	plan, ok := d.planEdits(edits, selection)
	return d.renumbered(plan, ok)
}

func (d *noteDocEdit) outdent(selection noteRange) (noteEditPlan, bool) {
	first, last := d.md.lineIndexes(selection)
	if first >= last {
		return noteEditPlan{}, false
	}
	for i := first; i < last; i++ {
		if !d.md.lines[i].kind.isList() {
			return noteEditPlan{}, false
		}
	}
	var edits []noteEdit
	for i := first; i < last; i++ {
		line := d.md.lines[i]
		startP := line.rng.location
		endP := d.indentEnd(&line)
		if endP <= startP {
			continue
		}
		isTab := d.text[startP] == '\t'
		spaces := 0
		for startP+spaces < endP && d.text[startP+spaces] == ' ' {
			spaces++
		}
		length := min(spaces, 4)
		if isTab {
			length = 1
		}
		if length > 0 {
			edits = append(edits, noteEdit{noteRangeOf(startP, startP+length), ""})
		}
	}
	plan, ok := d.planEdits(edits, selection)
	return d.renumbered(plan, ok)
}

func noteStyleOf(kind noteLineKind) (noteListStyle, bool) {
	switch kind.typ {
	case noteLineBullet:
		return noteListBulletStyle, true
	case noteLineOrdered:
		return noteListOrderedStyle, true
	case noteLineTask:
		return noteListTaskStyle, true
	}
	return 0, false
}

func noteListMarker(style noteListStyle, bullet string) string {
	switch style {
	case noteListBulletStyle:
		return bullet + " "
	case noteListOrderedStyle:
		return "1. "
	case noteListTaskStyle:
		return bullet + " [ ] "
	}
	return ""
}

func (d *noteDocEdit) toggleList(style noteListStyle, selection noteRange) (noteEditPlan, bool) {
	first, last := d.md.lineIndexes(selection)
	count := last - first
	var edits []noteEdit
	handled := false
	for i := first; i < last; i++ {
		line := d.md.lines[i]
		startP := d.indentEnd(&line)
		if line.kind.typ == noteLineBlank {
			if count > 1 {
				continue
			}
			handled = true
			edits = append(edits, noteEdit{noteRange{startP, 0}, noteListMarker(style, "-")})
		} else if line.kind.typ == noteLineParagraph {
			handled = true
			edits = append(edits, noteEdit{noteRange{startP, 0}, noteListMarker(style, "-")})
		} else if line.kind.isList() {
			handled = true
			markerRange := noteRangeOf(startP, line.content.location)
			current, _ := noteStyleOf(line.kind)
			bullet := "-"
			if current != noteListOrderedStyle {
				bullet = string(d.text[startP : startP+1])
			}
			replacement := ""
			if current != style {
				replacement = noteListMarker(style, bullet)
			}
			edits = append(edits, noteEdit{markerRange, replacement})
		}
	}
	if !handled {
		return noteEditPlan{}, false
	}
	plan, ok := d.planEdits(edits, selection)
	return d.renumbered(plan, ok)
}

func (d *noteDocEdit) toggleTask(lineIndex int, keeping noteRange) (noteEditPlan, bool) {
	if lineIndex < 0 || lineIndex >= len(d.md.lines) {
		return noteEditPlan{}, false
	}
	line := d.md.lines[lineIndex]
	if line.kind.typ != noteLineTask || line.checkbox == nil {
		return noteEditPlan{}, false
	}
	at := line.checkbox.location + 1
	with := "x"
	if line.kind.checked {
		with = " "
	}
	return noteMakePlan(noteRange{at, 1}, with, keeping)
}

func (d *noteDocEdit) typedSpaceAt(selection noteRange) (noteEditPlan, bool) {
	if selection.length != 0 {
		return noteEditPlan{}, false
	}
	index, ok := d.md.lineIndex(selection.location)
	if !ok {
		return noteEditPlan{}, false
	}
	line := d.md.lines[index]
	if line.kind.typ != noteLineParagraph {
		return noteEditPlan{}, false
	}
	startP := d.indentEnd(&line)
	typed := selection.location - startP
	if typed != 2 && typed != 3 {
		return noteEditPlan{}, false
	}
	prefix := string(d.text[startP : startP+typed])
	if prefix != "[]" && prefix != "[ ]" {
		return noteEditPlan{}, false
	}
	task := "- [ ] "
	n := len([]rune(task))
	return noteMakePlan(noteRangeOf(startP, selection.location), task, noteRange{startP + n, 0})
}

func (d *noteDocEdit) setHeading(level int, selection noteRange) (noteEditPlan, bool) {
	first, last := d.md.lineIndexes(selection)
	var edits []noteEdit
	handled := false
	for i := first; i < last; i++ {
		line := d.md.lines[i]
		if line.kind.typ == noteLineHeading {
			handled = true
			if line.marker == nil {
				continue
			}
			replacement := ""
			if line.kind.headingLevel != level {
				replacement = noteHeadingMarker(level)
			}
			edits = append(edits, noteEdit{*line.marker, replacement})
		} else if line.kind.typ == noteLineParagraph {
			handled = true
			if level <= 0 {
				continue
			}
			indentationEnd := d.indentEnd(&line)
			edits = append(edits, noteEdit{noteRangeOf(line.rng.location, indentationEnd), noteHeadingMarker(level)})
		}
	}
	if !handled {
		return noteEditPlan{}, false
	}
	return d.planEdits(edits, selection)
}

func (d *noteDocEdit) wrap(r noteRange, style noteInlineStyle, caret *int) (noteEditPlan, bool) {
	inner := string(d.text[r.location:r.end()])
	open := noteDelimiter(style)
	closeMark := open
	if style == noteInlineCodeStyle && strings.ContainsRune(inner, '`') {
		open = "`` "
		closeMark = " ``"
	}
	shift := len([]rune(open))
	sel := noteRangeOf(r.location+shift, r.location+shift+r.length)
	if caret != nil {
		sel = noteRange{*caret + shift, 0}
	}
	return noteMakePlan(r, open+inner+closeMark, sel)
}

func (d *noteDocEdit) unwrap(span noteInline, style noteInlineStyle, selection noteRange) (noteEditPlan, bool) {
	var edits []noteEdit
	for _, marker := range span.markers {
		length := marker.length
		if span.typ == noteInlineStrongEmphasis {
			if style == noteInlineBold {
				length = 2
			} else {
				length = 1
			}
		}
		edits = append(edits, noteEdit{noteRangeOf(marker.location, marker.location+length), ""})
	}
	return d.planEdits(edits, selection)
}

func (d *noteDocEdit) toggleInline(style noteInlineStyle, selection noteRange) (noteEditPlan, bool) {
	line, r, ok := d.styledLine(selection)
	if !ok {
		return noteEditPlan{}, false
	}
	if r.length <= 0 {
		if span, ok := d.removableSpan(style, r, line); ok {
			return d.unwrap(span, style, r)
		}
		caret := r.location
		return d.wrap(d.wordAt(r.location, line), style, &caret)
	}
	trimmed := d.trimmingWhitespace(r)
	if trimmed.length <= 0 {
		return noteEditPlan{}, false
	}
	if span, ok := d.removableSpan(style, r, line); ok {
		return d.unwrap(span, style, trimmed)
	}
	return d.wrap(trimmed, style, nil)
}

func (d *noteDocEdit) toggleLink(selection noteRange) (noteEditPlan, bool) {
	line, r, ok := d.styledLine(selection)
	if !ok {
		return noteEditPlan{}, false
	}
	if enclosing, ok := d.removableLink(r, line); ok {
		var edits []noteEdit
		for _, marker := range enclosing.markers {
			edits = append(edits, noteEdit{marker, ""})
		}
		return d.planEdits(edits, r)
	}
	selected := string(d.text[r.location:r.end()])
	if r.length > 0 && !noteIsWebURL(selected) {
		replacement := "[" + selected + "](url)"
		urlStart := r.location + 1 + r.length + 2
		return noteMakePlan(r, replacement, noteRangeOf(urlStart, urlStart+3))
	}
	target := selected
	if target == "" {
		target = "url"
	}
	replacement := "[](" + target + ")"
	return noteMakePlan(r, replacement, noteRange{r.location + 1, 0})
}

func (d *noteDocEdit) pasteURL(s string, selection noteRange) (noteEditPlan, bool) {
	url := noteTrim(s)
	if !noteIsWebURL(url) || selection.length <= 0 {
		return noteEditPlan{}, false
	}
	line, r, ok := d.styledLine(selection)
	if !ok || r != selection {
		return noteEditPlan{}, false
	}
	for _, span := range d.md.inlinesOf(&line) {
		if span.typ != noteInlineLink && span.typ != noteInlineCode {
			continue
		}
		a := max(span.rng.location, selection.location)
		b := min(span.rng.end(), selection.end())
		if b > a {
			return noteEditPlan{}, false
		}
	}
	replacement := "[" + string(d.text[selection.location:selection.end()]) + "](" + url + ")"
	n := len([]rune(replacement))
	return noteMakePlan(selection, replacement, noteRange{selection.location + n, 0})
}

func (d *noteDocEdit) toggleQuote(selection noteRange) (noteEditPlan, bool) {
	first, last := d.md.lineIndexes(selection)
	count := last - first
	var candidates []int
	for i := first; i < last; i++ {
		t := d.md.lines[i].kind.typ
		if t == noteLineBlank {
			if count == 1 {
				candidates = append(candidates, i)
			}
			continue
		}
		if !d.md.lines[i].kind.isFenced() && t != noteLineRule && t != noteLineTable {
			candidates = append(candidates, i)
		}
	}
	if len(candidates) == 0 {
		return noteEditPlan{}, false
	}
	removing := true
	for _, i := range candidates {
		if d.md.lines[i].kind.typ != noteLineQuote {
			removing = false
			break
		}
	}
	var edits []noteEdit
	for _, i := range candidates {
		line := d.md.lines[i]
		startP := d.indentEnd(&line)
		if !removing {
			if line.kind.typ == noteLineQuote {
				continue
			}
			edits = append(edits, noteEdit{noteRange{startP, 0}, "> "})
		} else {
			spaced := startP+1 < len(d.text) && d.text[startP+1] == ' '
			length := 1
			if spaced {
				length = 2
			}
			edits = append(edits, noteEdit{noteRangeOf(startP, startP+length), ""})
		}
	}
	return d.planEdits(edits, selection)
}

func (d *noteDocEdit) unfence(block [2]int, selection noteRange) (noteEditPlan, bool) {
	open := d.md.lines[block[0]]
	closeLine := d.md.lines[block[1]]
	if block[1] <= block[0] || closeLine.kind.typ != noteLineFenceClose {
		return d.planEdits([]noteEdit{{open.rng, ""}}, selection)
	}
	terminated := closeLine.content.end() < closeLine.rng.end()
	closeRange := closeLine.rng
	if !terminated {
		closeRange = noteRangeOf(closeLine.rng.location-1, closeLine.rng.end())
	}
	if closeRange.location < open.rng.end() {
		return d.planEdits([]noteEdit{{noteRangeOf(open.rng.location, closeLine.rng.end()), ""}}, selection)
	}
	return d.planEdits([]noteEdit{{open.rng, ""}, {closeRange, ""}}, selection)
}

func (d *noteDocEdit) toggleCodeBlock(selection noteRange) (noteEditPlan, bool) {
	first, lastEx := d.md.lineIndexes(selection)
	if first >= lastEx {
		return noteEditPlan{}, false
	}
	last := lastEx - 1
	for _, block := range d.md.fenceBlocks {
		if block[0] <= first && last <= block[1] {
			return d.unfence(block, selection)
		}
	}
	for i := first; i < lastEx; i++ {
		if d.md.lines[i].kind.isFenced() {
			return noteEditPlan{}, false
		}
	}
	opening := d.md.lines[first]
	fence := "```"
	if lastEx-first == 1 && opening.kind.typ == noteLineBlank {
		at := opening.rng.location
		return noteMakePlan(noteRange{at, 0}, fence+"\n\n"+fence, noteRange{at + len(fence) + 1, 0})
	}
	body := noteRangeOf(opening.rng.location, d.md.lines[last].content.end())
	shift := len(fence) + 1
	after := noteRange{selection.location + shift, 0}
	if selection.length != 0 {
		after = noteRangeOf(body.location+shift, body.location+shift+body.length)
	}
	replacement := fence + "\n" + string(d.text[body.location:body.end()]) + "\n" + fence
	return noteMakePlan(body, replacement, after)
}

func noteParseForEdit(source string) (*noteDocEdit, *noteMarkdown) {
	md := parseNoteMarkdown(source)
	return &noteDocEdit{text: md.units, md: &md}, &md
}

func notePlanResult(plan noteEditPlan, ok bool) noteEditPlan {
	if !ok {
		return noteEditPlan{}
	}
	return plan
}

func notePlanNewline(source string, caret int) noteEditPlan {
	d, _ := noteParseForEdit(source)
	p, ok := d.newlineAt(noteRange{caret, 0})
	return notePlanResult(p, ok)
}

func notePlanDeleteBackward(source string, caret int) noteEditPlan {
	d, _ := noteParseForEdit(source)
	p, ok := d.deleteBackwardAt(noteRange{caret, 0})
	return notePlanResult(p, ok)
}

func notePlanIndent(source string, selection noteRange) noteEditPlan {
	d, _ := noteParseForEdit(source)
	p, ok := d.indent(selection)
	return notePlanResult(p, ok)
}

func notePlanOutdent(source string, selection noteRange) noteEditPlan {
	d, _ := noteParseForEdit(source)
	p, ok := d.outdent(selection)
	return notePlanResult(p, ok)
}

func notePlanToggleInline(source string, selection noteRange, style noteInlineStyle) noteEditPlan {
	d, _ := noteParseForEdit(source)
	p, ok := d.toggleInline(style, selection)
	return notePlanResult(p, ok)
}

func notePlanToggleLink(source string, selection noteRange) noteEditPlan {
	d, _ := noteParseForEdit(source)
	p, ok := d.toggleLink(selection)
	return notePlanResult(p, ok)
}

func notePlanToggleTask(source string, lineIndex int, selection noteRange) noteEditPlan {
	d, _ := noteParseForEdit(source)
	p, ok := d.toggleTask(lineIndex, selection)
	return notePlanResult(p, ok)
}

func notePlanTypedSpace(source string, caret int) noteEditPlan {
	d, _ := noteParseForEdit(source)
	p, ok := d.typedSpaceAt(noteRange{caret, 0})
	return notePlanResult(p, ok)
}

func notePlanSetHeading(source string, selection noteRange, level int) noteEditPlan {
	d, _ := noteParseForEdit(source)
	p, ok := d.setHeading(level, selection)
	return notePlanResult(p, ok)
}

func notePlanToggleList(source string, selection noteRange, style noteListStyle) noteEditPlan {
	d, _ := noteParseForEdit(source)
	p, ok := d.toggleList(style, selection)
	return notePlanResult(p, ok)
}

func notePlanToggleQuote(source string, selection noteRange) noteEditPlan {
	d, _ := noteParseForEdit(source)
	p, ok := d.toggleQuote(selection)
	return notePlanResult(p, ok)
}

func notePlanToggleCodeBlock(source string, selection noteRange) noteEditPlan {
	d, _ := noteParseForEdit(source)
	p, ok := d.toggleCodeBlock(selection)
	return notePlanResult(p, ok)
}

func notePlanPasteURL(source string, selection noteRange, url string) noteEditPlan {
	d, _ := noteParseForEdit(source)
	p, ok := d.pasteURL(url, selection)
	return notePlanResult(p, ok)
}
