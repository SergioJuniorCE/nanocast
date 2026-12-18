// Port of NanoCast's LauncherMatch/FuzzyMatch (src/match.h), itself a port of
// Tinycast's Features/Launcher/Model/LauncherMatch.swift and FuzzyMatch.normalized.
// Pure: no UI, no I/O.
package fuzzy

import (
	"math"
	"slices"
	"strings"
	"unicode"

	"golang.org/x/text/unicode/norm"
)

// SearchText is a target folded once, never per keystroke.
type SearchText struct {
	Units    []rune // populated for non-ASCII targets and direct MatchView callers
	Humps    []int  // word starts at index >= 64 (or when populated directly)
	humpMask uint64 // bitmask of word starts for indices 0..63 (zero allocs)
	folded   string // normalized UTF-8 text (same length as Units when ascii is true)
	mask     uint64 // bitmask of non-separator characters for O(1) rejection
	letters  int    // count of non-separator units
	ascii    bool   // true when folded is pure ASCII
}

// Folded returns the normalized text without allocating.
func (s SearchText) Folded() string {
	if s.folded != "" || len(s.Units) == 0 {
		return s.folded
	}
	return string(s.Units)
}

// ASCII reports whether the folded text fits the ASCII fast path.
func (s SearchText) ASCII() bool { return s.ascii }

// Letters returns the number of non-separator runes.
func (s SearchText) Letters() int { return s.letters }

// Mask returns the non-separator character bitmask for O(1) rejection.
func (s SearchText) Mask() uint64 { return s.mask }

// Len returns the number of folded units (runes).
func (s SearchText) Len() int {
	if s.ascii {
		return len(s.folded)
	}
	return len(s.Units)
}

// Outcome is the best alignment of a query over a target.
type Outcome struct {
	Exact   bool
	Score   int
	Skipped int // query separators with nothing to land on
}

func (o Outcome) Value() int64 {
	if o.Exact {
		return math.MaxInt64
	}
	return int64(o.Score)
}

func charBit(r rune) uint64 {
	switch {
	case r >= 'a' && r <= 'z':
		return 1 << uint(r-'a')
	case r >= '0' && r <= '9':
		return 1 << uint(26+r-'0')
	case r < 0x80:
		if isSeparatorByte(byte(r)) {
			return 0
		}
		return 1 << 36
	default:
		return 1 << 37
	}
}

func isSeparatorByte(u byte) bool {
	switch u {
	case 0x09, 0x0A, 0x20, 0x28, 0x29, 0x2D, 0x2E, 0x2F, 0x5B, 0x5D:
		return true
	default:
		return false
	}
}

// Normalized folds case, diacritics and width, locale-independent.
func Normalized(s string) string {
	hasUpper := false
	for i := 0; i < len(s); i++ {
		c := s[i]
		if c >= 0x80 {
			return normalizedUnicode(s)
		}
		if c >= 'A' && c <= 'Z' {
			hasUpper = true
		}
	}
	if !hasUpper {
		return s
	}
	b := make([]byte, len(s))
	for i := 0; i < len(s); i++ {
		c := s[i]
		if c >= 'A' && c <= 'Z' {
			c += 'a' - 'A'
		}
		b[i] = c
	}
	return string(b)
}

func normalizedUnicode(s string) string {
	var b strings.Builder
	b.Grow(len(s))
	decomposed := norm.NFKD.String(s)
	for _, r := range decomposed {
		if unicode.Is(unicode.Mn, r) || unicode.Is(unicode.Cf, r) || r == 0xAD {
			continue
		}
		b.WriteRune(unicode.ToLower(r))
	}
	return b.String()
}

// humpsInASCII finds camel-case and digit-to-letter word starts on a pure-ASCII string.
// Indices 0..63 are packed into mask without heap allocation; overflow goes to slice.
func humpsInASCII(raw string) (uint64, []int) {
	var mask uint64
	var humps []int
	var before, prev byte
	for i := 0; i < len(raw); i++ {
		c := raw[i]
		prevLower := prev >= 'a' && prev <= 'z'
		prevUpper := prev >= 'A' && prev <= 'Z'
		prevDigit := prev >= '0' && prev <= '9'
		cLower := c >= 'a' && c <= 'z'
		cUpper := c >= 'A' && c <= 'Z'
		if (prevLower && cUpper) || (prevDigit && (cLower || cUpper)) {
			if i < 64 {
				mask |= 1 << uint(i)
			} else {
				humps = append(humps, i)
			}
		} else if before >= 'A' && before <= 'Z' && prevUpper && cLower {
			idx := i - 1
			if idx < 64 {
				mask |= 1 << uint(idx)
			} else {
				humps = append(humps, idx)
			}
		}
		before, prev = prev, c
	}
	return mask, humps
}

// Text folds raw into a SearchText.
//
// shortcut: no transliteration (Tinycast reads 微信 as "wei xin"); add when CJK names matter.
func Text(raw string) SearchText {
	hasUpper := false
	for i := 0; i < len(raw); i++ {
		c := raw[i]
		if c >= 0x80 {
			folded := normalizedUnicode(raw)
			units := []rune(folded)
			var mask uint64
			letters := 0
			for _, u := range units {
				if !isSeparator(u) {
					letters++
					mask |= charBit(u)
				}
			}
			return SearchText{
				Units:   units,
				folded:  folded,
				mask:    mask,
				letters: letters,
			}
		}
		if c >= 'A' && c <= 'Z' {
			hasUpper = true
		}
	}
	folded := raw
	if hasUpper {
		b := make([]byte, len(raw))
		for i := 0; i < len(raw); i++ {
			c := raw[i]
			if c >= 'A' && c <= 'Z' {
				c += 'a' - 'A'
			}
			b[i] = c
		}
		folded = string(b)
	}
	var mask uint64
	letters := 0
	for i := 0; i < len(folded); i++ {
		c := folded[i]
		if !isSeparatorByte(c) {
			letters++
			mask |= charBit(rune(c))
		}
	}
	humpMask, humps := humpsInASCII(raw)
	return SearchText{
		Humps:    humps,
		humpMask: humpMask,
		folded:   folded,
		mask:     mask,
		letters:  letters,
		ascii:    true,
	}
}

func isSeparator(u rune) bool {
	switch u {
	case 0x09, 0x0A, 0x20, 0x28, 0x29, 0x2D, 0x2E, 0x2F, 0x5B, 0x5D:
		return true
	default:
		return false
	}
}

// roughSubsequence rules out letters the text lacks; a query separator may
// skip ahead.
func roughSubsequence(q, t []rune) bool {
	if len(q) == 1 && !isSeparator(q[0]) {
		for _, r := range t {
			if r == q[0] {
				return true
			}
		}
		return false
	}
	pos := 0
	for _, u := range q {
		if isSeparator(u) {
			if pos < len(t) && isSeparator(t[pos]) {
				pos++
			}
			continue
		}
		found := -1
		for i := pos; i < len(t); i++ {
			if t[i] == u {
				found = i
				break
			}
		}
		if found < 0 {
			return false
		}
		pos = found + 1
	}
	return true
}

func wordPoints(t []rune, column int, humps []int) int {
	if isSeparator(t[column-1]) && !isSeparator(t[column]) {
		return 3
	}
	for _, h := range humps {
		if h == column {
			return 3
		}
	}
	return 2
}

const negInf = math.MinInt

// align runs one DP row per query character; a running maximum keeps a row
// linear in the text.
func align(q, t []rune, humps []int, letters int) (Outcome, bool) {
	width := len(t)
	var prevStack, currStack [256]int
	var prevHeap, currHeap []int
	previous, current := prevStack[:], currStack[:]
	if width <= len(prevStack) {
		for i := 0; i < width; i++ {
			previous[i], current[i] = negInf, negInf
		}
	} else {
		prevHeap = make([]int, width)
		currHeap = make([]int, width)
		for i := range prevHeap {
			prevHeap[i], currHeap[i] = negInf, negInf
		}
		previous, current = prevHeap, currHeap
	}
	anchor, rowStart, rowEnd, matched, skipped := -1, 0, 0, 0, 0
	for _, unit := range q {
		unitSep := isSeparator(unit)
		lower := anchor + 1
		upper := min(width, width-(letters-1-matched))
		first := -1
		gapBest := negInf
		for column := lower; column < upper; column++ {
			if anchor >= 0 && column-2 >= anchor {
				gapBest = max(gapBest, previous[column-2])
			}
			candidate := t[column]
			same := candidate == unit
			bothSep := !same && unitSep && isSeparator(candidate)
			if !same && !bothSep {
				current[column] = negInf
				continue
			}
			points := 1
			if !bothSep {
				if anchor < 0 && column == 0 {
					points = 4
				} else {
					points = wordPoints(t, column, humps)
				}
			}
			if anchor < 0 {
				current[column] = points
			} else {
				best := negInf
				if previous[column-1] != negInf {
					best = previous[column-1] + points
				}
				if gapBest != negInf {
					best = max(best, gapBest+points-1)
				}
				current[column] = best
			}
			if first < 0 {
				first = column
			}
		}
		if first >= 0 {
			anchor = first
			matched++
			rowStart, rowEnd = lower, upper
			previous, current = current, previous
		} else if unitSep {
			skipped++
		} else {
			return Outcome{}, false
		}
	}
	if anchor < 0 {
		return Outcome{}, false
	}
	best := negInf
	for i := rowStart; i < rowEnd; i++ {
		best = max(best, previous[i])
	}
	if best == negInf {
		return Outcome{}, false
	}
	return Outcome{Score: best, Skipped: skipped}, true
}

// CountLetters counts the non-separator runes in q.
func CountLetters(q []rune) int {
	letters := 0
	for _, u := range q {
		if !isSeparator(u) {
			letters++
		}
	}
	return letters
}

// RoughSubsequenceASCII rejects ASCII queries whose letters the target lacks.
func RoughSubsequenceASCII(q, t string) bool {
	if len(q) == 1 && !isSeparatorByte(q[0]) {
		return strings.IndexByte(t, q[0]) >= 0
	}
	pos := 0
	for qi := 0; qi < len(q); qi++ {
		u := q[qi]
		if isSeparatorByte(u) {
			if pos < len(t) && isSeparatorByte(t[pos]) {
				pos++
			}
			continue
		}
		found := strings.IndexByte(t[pos:], u)
		if found < 0 {
			return false
		}
		pos += found + 1
	}
	return true
}

func wordPointsASCII(t string, column int, humpMask uint64, humps []int) int {
	if isSeparatorByte(t[column-1]) && !isSeparatorByte(t[column]) {
		return 3
	}
	if column < 64 {
		if humpMask&(1<<uint(column)) != 0 {
			return 3
		}
		return 2
	}
	for _, h := range humps {
		if h == column {
			return 3
		}
	}
	return 2
}

// AlignASCII aligns an ASCII query over an ASCII target.
func AlignASCII(q, t string, humpMask uint64, humps []int, letters int) (Outcome, bool) {
	if len(q) == 1 && !isSeparatorByte(q[0]) {
		ch := q[0]
		if t[0] == ch {
			return Outcome{Score: 4}, true
		}
		best := 0
		for col := 1; col < len(t); col++ {
			if t[col] != ch {
				continue
			}
			pts := wordPointsASCII(t, col, humpMask, humps)
			if pts == 3 {
				return Outcome{Score: 3}, true
			}
			best = pts
		}
		if best == 0 {
			return Outcome{}, false
		}
		return Outcome{Score: best}, true
	}
	width := len(t)
	var prevStack, currStack [64]int
	var previous, current []int
	if width <= len(prevStack) {
		previous, current = prevStack[:width], currStack[:width]
	} else {
		previous = make([]int, width)
		current = make([]int, width)
	}
	for i := 0; i < width; i++ {
		previous[i], current[i] = negInf, negInf
	}
	anchor, rowStart, rowEnd, matched, skipped := -1, 0, 0, 0, 0
	for qi := 0; qi < len(q); qi++ {
		unit := q[qi]
		unitSep := isSeparatorByte(unit)
		lower := anchor + 1
		upper := min(width, width-(letters-1-matched))
		first := -1
		gapBest := negInf
		for column := lower; column < upper; column++ {
			if anchor >= 0 && column-2 >= anchor {
				gapBest = max(gapBest, previous[column-2])
			}
			candidate := t[column]
			same := candidate == unit
			bothSep := !same && unitSep && isSeparatorByte(candidate)
			if !same && !bothSep {
				current[column] = negInf
				continue
			}
			points := 1
			if !bothSep {
				if anchor < 0 && column == 0 {
					points = 4
				} else {
					points = wordPointsASCII(t, column, humpMask, humps)
				}
			}
			if anchor < 0 {
				current[column] = points
			} else {
				best := negInf
				if previous[column-1] != negInf {
					best = previous[column-1] + points
				}
				if gapBest != negInf {
					best = max(best, gapBest+points-1)
				}
				current[column] = best
			}
			if first < 0 {
				first = column
			}
		}
		if first >= 0 {
			anchor = first
			matched++
			rowStart, rowEnd = lower, upper
			previous, current = current, previous
		} else if unitSep {
			skipped++
		} else {
			return Outcome{}, false
		}
	}
	if anchor < 0 {
		return Outcome{}, false
	}
	best := negInf
	for i := rowStart; i < rowEnd; i++ {
		best = max(best, previous[i])
	}
	if best == negInf {
		return Outcome{}, false
	}
	return Outcome{Score: best, Skipped: skipped}, true
}

// MatchView matches q over t directly (read-only tables, already folded).
func MatchView(q []rune, t []rune, humps []int) (Outcome, bool) {
	if len(q) == 0 {
		return Outcome{}, false
	}
	if slices.Equal(q, t) {
		return Outcome{Exact: true}, true
	}
	letters := CountLetters(q)
	if letters > len(t) {
		return Outcome{}, false
	}
	if letters >= 1 && !roughSubsequence(q, t) {
		return Outcome{}, false
	}
	return align(q, t, humps, letters)
}

// Match returns the best alignment of a folded query over a folded target.
func Match(query, target SearchText) (Outcome, bool) {
	if query.ascii && target.ascii {
		if len(query.folded) == 0 {
			return Outcome{}, false
		}
		if query.mask&^target.mask != 0 {
			return Outcome{}, false
		}
		if query.folded == target.folded {
			return Outcome{Exact: true}, true
		}
		if query.letters > len(target.folded) {
			return Outcome{}, false
		}
		if query.letters >= 1 && !RoughSubsequenceASCII(query.folded, target.folded) {
			return Outcome{}, false
		}
		return AlignASCII(query.folded, target.folded, target.humpMask, target.Humps, query.letters)
	}
	if query.mask != 0 && target.mask != 0 && query.mask&^target.mask != 0 {
		return Outcome{}, false
	}
	qUnits := query.Units
	if len(qUnits) == 0 && query.ascii {
		qUnits = []rune(query.folded)
	}
	if len(qUnits) == 0 {
		return Outcome{}, false
	}
	tUnits := target.Units
	if len(tUnits) == 0 && target.ascii {
		tUnits = []rune(target.folded)
	}
	tHumps := target.Humps
	if target.humpMask != 0 {
		expanded := make([]int, 0, len(target.Humps)+8)
		for m := target.humpMask; m != 0; {
			bit := m & -m
			idx := 0
			for b := bit; b > 1; b >>= 1 {
				idx++
			}
			expanded = append(expanded, idx)
			m &^= bit
		}
		tHumps = append(expanded, target.Humps...)
	}
	return MatchView(qUnits, tUnits, tHumps)
}

// Accepts is SearchSensitivity.medium, Tinycast's default. queryLength is
// len(folded query units), separators included.
func Accepts(o Outcome, queryLength int) bool {
	if o.Exact {
		return true
	}
	length := queryLength - o.Skipped
	return float64(o.Score) >= 1.5*float64(length-2)+4
}
