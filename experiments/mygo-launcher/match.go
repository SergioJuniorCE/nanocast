// Port of NanoCast's LauncherMatch/FuzzyMatch (src/match.h), itself a port of
// Tinycast's Features/Launcher/Model/LauncherMatch.swift and FuzzyMatch.normalized.
// Pure: no UI, no I/O.
package main

import (
	"math"
	"strings"
	"unicode"

	"golang.org/x/text/unicode/norm"
)

// SearchText is a target folded once, never per keystroke.
type SearchText struct {
	Units []rune
	Humps []int // word starts no separator marks, such as a capital after a lowercase letter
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

// Normalized folds case, diacritics and width, locale-independent.
func Normalized(s string) string {
	var b strings.Builder
	decomposed := norm.NFKD.String(s)
	for _, r := range decomposed {
		if unicode.Is(unicode.Mn, r) || unicode.Is(unicode.Cf, r) || r == 0xAD {
			continue
		}
		b.WriteRune(unicode.ToLower(r))
	}
	return b.String()
}

// humpsIn finds camel-case and digit-to-letter word starts. ASCII only: its
// fold keeps every index, where a non-ASCII fold can shift them.
func humpsIn(raw []rune) []int {
	lower := func(c rune) bool { return c >= 'a' && c <= 'z' }
	upper := func(c rune) bool { return c >= 'A' && c <= 'Z' }
	digit := func(c rune) bool { return c >= '0' && c <= '9' }
	for _, c := range raw {
		if c >= 0x80 {
			return nil
		}
	}
	var humps []int
	var before, prev rune
	for i, c := range raw {
		if (lower(prev) && upper(c)) || (digit(prev) && (lower(c) || upper(c))) {
			humps = append(humps, i)
		} else if upper(before) && upper(prev) && lower(c) {
			humps = append(humps, i-1)
		}
		before, prev = prev, c
	}
	return humps
}

// Text folds raw into a SearchText.
//
// shortcut: no transliteration (Tinycast reads 微信 as "wei xin"); add when CJK names matter.
func Text(raw string) SearchText {
	return SearchText{Units: []rune(Normalized(raw)), Humps: humpsIn([]rune(raw))}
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

func countLetters(q []rune) int {
	letters := 0
	for _, u := range q {
		if !isSeparator(u) {
			letters++
		}
	}
	return letters
}

// MatchView matches q over t directly (read-only tables, already folded).
func MatchView(q []rune, t []rune, humps []int) (Outcome, bool) {
	if len(q) == 0 {
		return Outcome{}, false
	}
	if string(q) == string(t) {
		return Outcome{Exact: true}, true
	}
	letters := countLetters(q)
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
	if len(query.Units) == 0 {
		return Outcome{}, false
	}
	return MatchView(query.Units, target.Units, target.Humps)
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
