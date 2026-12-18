// Port of NanoCast's frecency/term ranking (src/ranking.h), itself a port of
// Tinycast's LauncherRankingStore.swift and the parts of LauncherOrder.swift
// an app list needs. Pure besides the small TSV persistence.
package main

import (
	"bufio"
	"math"
	"os"
	"sort"
	"strconv"
	"strings"
	"unicode"
	"unicode/utf8"
)

const (
	kHalfLife        = 10 * 86400.0
	kVisitWeight     = 100.0
	kTermWindow      = 408 * 3600.0
	kTermLimit       = 3
	kQueryLimit      = 64
	kOverboundsReach = 3
	kOverboundsFloor = 3
	kDecay           = math.Ln2 / kHalfLife
)

// Visit is when an entry was last opened and the search terms that opened it.
type Visit struct {
	Anchor   float64
	OpenedAt float64
	Terms    []string // folded, distinct, most recent last
}

type Table map[string]*Visit

// Frecency decays each visit's score by half every ten days, never below 1.
func Frecency(anchor, now float64) float64 {
	return math.Max(1.0, math.Exp(math.Min(kDecay*(anchor-now), 709.78)))
}

// Visit records opening key, with term the folded query (empty when not a search).
func VisitOpen(table Table, key, term string, now float64) {
	if key == "" {
		return
	}
	v := table[key]
	if v == nil {
		v = &Visit{}
		table[key] = v
	}
	score := 1.0
	if v.Anchor != 0 {
		score = Frecency(v.Anchor, now)
	}
	if term != "" && len(term) <= kQueryLimit && !strings.ContainsAny(term, "\t\r\n") {
		v.Terms = removeString(v.Terms, term)
		v.Terms = append(v.Terms, term)
		if len(v.Terms) > kTermLimit {
			v.Terms = v.Terms[len(v.Terms)-kTermLimit:]
		}
	}
	v.Anchor = now + math.Log(score+kVisitWeight)/kDecay
	v.OpenedAt = now
}

func removeString(xs []string, s string) []string {
	out := xs[:0]
	for _, x := range xs {
		if x != s {
			out = append(out, x)
		}
	}
	return out
}

// RecentTerms returns the terms only while the entry was opened recently enough.
func RecentTerms(v *Visit, now float64) []string {
	if v == nil || Frecency(v.Anchor, now) <= 1 || now-v.OpenedAt >= kTermWindow {
		return nil
	}
	return v.Terms
}

// MostRecent lists opened keys, newest first.
func MostRecent(table Table) []string {
	type opened struct {
		at  float64
		key string
	}
	var list []opened
	for key, v := range table {
		if v.OpenedAt > 0 {
			list = append(list, opened{v.OpenedAt, key})
		}
	}
	sort.Slice(list, func(i, j int) bool {
		if list[i].at != list[j].at {
			return list[i].at > list[j].at
		}
		return list[i].key < list[j].key
	})
	keys := make([]string, len(list))
	for i, e := range list {
		keys[i] = e.key
	}
	return keys
}

// LoadRanking reads the TSV, dropping unreadable or expired lines.
func LoadRanking(path string, now float64) Table {
	table := Table{}
	f, err := os.Open(path)
	if err != nil {
		return table
	}
	defer f.Close()
	sc := bufio.NewScanner(f)
	for sc.Scan() {
		line := strings.TrimPrefix(strings.TrimRight(sc.Text(), "\r"), "\uFEFF") // the C++ app wrote a BOM
		fields := strings.Split(line, "\t")
		if len(fields) < 3 || fields[2] == "" {
			continue
		}
		anchor, err1 := strconv.ParseFloat(fields[0], 64)
		openedAt, err2 := strconv.ParseFloat(fields[1], 64)
		if err1 != nil || err2 != nil || anchor <= now || math.IsNaN(anchor) || math.IsNaN(openedAt) {
			continue
		}
		v := &Visit{Anchor: anchor, OpenedAt: openedAt}
		for i := 3; i < len(fields) && len(v.Terms) < kTermLimit; i++ {
			if fields[i] != "" {
				v.Terms = append(v.Terms, fields[i])
			}
		}
		table[fields[2]] = v
	}
	return table
}

// SaveRanking writes the TSV whole and swaps it in, so a crash mid-write
// keeps the old file.
func SaveRanking(table Table, path string) error {
	tmp := path + ".tmp"
	f, err := os.Create(tmp)
	if err != nil {
		return err
	}
	ok := true
	for key, v := range table {
		if strings.ContainsAny(key, "\t\r\n") {
			continue
		}
		var b strings.Builder
		b.WriteString(strconv.FormatFloat(v.Anchor, 'f', 3, 64))
		b.WriteByte('\t')
		b.WriteString(strconv.FormatFloat(v.OpenedAt, 'f', 3, 64))
		b.WriteByte('\t')
		b.WriteString(key)
		for _, term := range v.Terms {
			if strings.ContainsAny(term, "\t\r\n") {
				continue
			}
			b.WriteByte('\t')
			b.WriteString(term)
		}
		b.WriteByte('\n')
		if _, err := f.WriteString(b.String()); err != nil {
			ok = false
			break
		}
	}
	if err := f.Close(); err != nil {
		ok = false
	}
	if !ok {
		_ = os.Remove(tmp)
		return err
	}
	return os.Rename(tmp, path)
}

type TermKind int

const (
	TermNone TermKind = iota
	TermOverbounds
	TermPrefix
	TermExact
)

// TermHit is how a past search term relates to the query.
type TermHit struct {
	Kind   TermKind
	Length int // the stored term's
}

func (t TermHit) LongOverbounds() bool {
	return t.Kind == TermOverbounds && t.Length >= kOverboundsFloor
}

// TermHitOf checks newest term first: an exact one wins outright, then the newest prefix.
func TermHitOf(terms []string, q string) TermHit {
	var best TermHit
	for i := len(terms) - 1; i >= 0; i-- {
		s := terms[i]
		if s == "" {
			continue
		}
		switch {
		case len(s) > len(q):
			if !strings.HasPrefix(s, q) {
				continue
			}
			if best.Kind != TermPrefix {
				best = TermHit{TermPrefix, len(s)}
			}
		case len(s) == len(q):
			if s == q {
				return TermHit{TermExact, len(s)}
			}
		case strings.HasPrefix(q, s) && len(q)-len(s) <= kOverboundsReach:
			if best.Kind == TermNone || (best.Kind == TermOverbounds && len(s) > best.Length) {
				best = TermHit{TermOverbounds, len(s)}
			}
		}
	}
	return best
}

type AliasHit int

const (
	AliasNone AliasHit = iota
	AliasPrefix
	AliasExact
)

// AliasHitOf checks a folded alias against a folded query.
func AliasHitOf(alias, query string) AliasHit {
	if len(alias) > len(query) {
		if strings.HasPrefix(alias, query) {
			return AliasPrefix
		}
		return AliasNone
	}
	if alias == query {
		return AliasExact
	}
	return AliasNone
}

// Candidate is one match being ordered.
type Candidate struct {
	Title       int64 // match.Outcome.Value(), exact is math.MaxInt64
	TitleExact  bool
	TitlePrefix bool
	Term        TermHit
	Frecency    float64
	Name        string
	Alias       AliasHit
	HasAlias    bool
}

func descendingI64(a, b int64) int {
	if a == b {
		return 0
	}
	if a > b {
		return -1
	}
	return 1
}

func descendingFloat(a, b float64) int {
	if a == b {
		return 0
	}
	if a > b {
		return -1
	}
	return 1
}

func descendingInt(a, b int) int {
	if a == b {
		return 0
	}
	if a > b {
		return -1
	}
	return 1
}

// naturalCompare is numeric and case-blind: "Item 2" before "Item 10".
func naturalCompare(a, b string) int {
	i, j := 0, 0
	for i < len(a) && j < len(b) {
		ba, bb := a[i], b[j]
		if ba < 0x80 && bb < 0x80 {
			if ba == bb && (ba < '0' || ba > '9') {
				i++
				j++
				continue
			}
			if ba >= '0' && ba <= '9' && bb >= '0' && bb <= '9' {
				i0, j0 := i, j
				for i < len(a) && a[i] == '0' {
					i++
				}
				si := i
				for i < len(a) && a[i] >= '0' && a[i] <= '9' {
					i++
				}
				for j < len(b) && b[j] == '0' {
					j++
				}
				sj := j
				for j < len(b) && b[j] >= '0' && b[j] <= '9' {
					j++
				}
				// If a non-ASCII rune immediately follows, fall back to Unicode
				// digit handling so mixed ASCII/Unicode digit runs match exactly.
				if (i < len(a) && a[i] >= 0x80) || (j < len(b) && b[j] >= 0x80) {
					return naturalCompareUnicode(a[i0:], b[j0:])
				}
				la, lb := i-si, j-sj
				if la != lb {
					if la < lb {
						return -1
					}
					return 1
				}
				if a[si:i] != b[sj:j] {
					if a[si:i] < b[sj:j] {
						return -1
					}
					return 1
				}
				continue
			}
			if ba >= 'A' && ba <= 'Z' {
				ba += 'a' - 'A'
			}
			if bb >= 'A' && bb <= 'Z' {
				bb += 'a' - 'A'
			}
			if ba != bb {
				if ba < bb {
					return -1
				}
				return 1
			}
			i++
			j++
			continue
		}
		return naturalCompareUnicode(a[i:], b[j:])
	}
	switch {
	case i == len(a) && j == len(b):
		return 0
	case i == len(a):
		return -1
	default:
		return 1
	}
}

func naturalCompareUnicode(a, b string) int {
	for len(a) > 0 && len(b) > 0 {
		ra, sa := utf8.DecodeRuneInString(a)
		rb, sb := utf8.DecodeRuneInString(b)
		if unicode.IsDigit(ra) && unicode.IsDigit(rb) {
			i := sa
			for i < len(a) {
				r, sz := utf8.DecodeRuneInString(a[i:])
				if !unicode.IsDigit(r) {
					break
				}
				i += sz
			}
			j := sb
			for j < len(b) {
				r, sz := utf8.DecodeRuneInString(b[j:])
				if !unicode.IsDigit(r) {
					break
				}
				j += sz
			}
			na := strings.TrimLeft(a[:i], "0")
			nb := strings.TrimLeft(b[:j], "0")
			if len(na) != len(nb) {
				if len(na) < len(nb) {
					return -1
				}
				return 1
			}
			if na != nb {
				if na < nb {
					return -1
				}
				return 1
			}
			a, b = a[i:], b[j:]
			continue
		}
		ca, cb := unicode.ToLower(ra), unicode.ToLower(rb)
		if ca != cb {
			if ca < cb {
				return -1
			}
			return 1
		}
		a, b = a[sa:], b[sb:]
	}
	switch {
	case len(a) == 0 && len(b) == 0:
		return 0
	case len(a) == 0:
		return -1
	default:
		return 1
	}
}

func collate(a, b Candidate) int {
	return naturalCompare(a.Name, b.Name)
}

func tiebreakRank(a, b Candidate) int {
	if o := descendingFloat(a.Frecency, b.Frecency); o != 0 {
		return o
	}
	ah, bh := 0, 0
	if a.HasAlias {
		ah = 1
	}
	if b.HasAlias {
		bh = 1
	}
	if o := descendingInt(ah, bh); o != 0 {
		return o
	}
	return collate(a, b)
}

// Compare orders candidates; negative puts x first. length is the query's.
func Compare(x, y Candidate, length int) int {
	if x.Alias != y.Alias && (x.Alias == AliasExact || y.Alias == AliasExact) {
		if x.Alias == AliasExact {
			return -1
		}
		return 1
	}
	if length > 3 && (x.TitleExact || y.TitleExact) {
		if x.TitleExact != y.TitleExact {
			if x.TitleExact {
				return -1
			}
			return 1
		}
		if o := descendingInt(int(x.Term.Kind), int(y.Term.Kind)); o != 0 {
			return o
		}
		if x.Term.Kind == TermOverbounds && y.Term.Kind == TermOverbounds {
			if o := descendingInt(x.Term.Length, y.Term.Length); o != 0 {
				return o
			}
		}
		return tiebreakRank(x, y)
	}
	if x.Term.Kind == TermExact || y.Term.Kind == TermExact {
		if x.Term.Kind != y.Term.Kind {
			if x.Term.Kind == TermExact {
				return -1
			}
			return 1
		}
		return tiebreakRank(x, y)
	}
	if (x.Alias == AliasPrefix) != (y.Alias == AliasPrefix) {
		if x.Alias == AliasPrefix {
			return -1
		}
		return 1
	}
	if (x.Term.Kind == TermPrefix) != (y.Term.Kind == TermPrefix) {
		if x.Term.Kind == TermPrefix {
			return -1
		}
		return 1
	}
	if x.Term.Kind != TermNone && y.Term.Kind != TermNone {
		if x.Term.Kind == TermPrefix && y.Term.Kind == TermPrefix {
			if o := descendingFloat(x.Frecency, y.Frecency); o != 0 {
				return o
			}
		}
		if x.Term.Kind == TermOverbounds && y.Term.Kind == TermOverbounds && x.Term.Length != y.Term.Length &&
			(x.Term.Length >= kOverboundsFloor || y.Term.Length >= kOverboundsFloor) {
			if o := descendingInt(x.Term.Length, y.Term.Length); o != 0 {
				return o
			}
		}
		if x.Term.LongOverbounds() != y.Term.LongOverbounds() {
			if x.Term.LongOverbounds() {
				return -1
			}
			return 1
		}
	}
	if x.Term.LongOverbounds() && y.Term.Kind == TermNone {
		return -1
	}
	if y.Term.LongOverbounds() && x.Term.Kind == TermNone {
		return 1
	}
	if o := descendingI64(x.Title, y.Title); o != 0 {
		return o
	}
	if o := descendingFloat(x.Frecency, y.Frecency); o != 0 {
		return o
	}
	if x.TitlePrefix != y.TitlePrefix {
		if x.TitlePrefix {
			return -1
		}
		return 1
	}
	return collate(x, y)
}
