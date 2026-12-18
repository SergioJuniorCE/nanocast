package main

import "github.com/SergioJuniorCE/nanocast/internal/fuzzy"

// Aliases keep the launcher's call sites terse while the matching engine lives
// in internal/fuzzy.
type SearchText = fuzzy.SearchText
type Outcome = fuzzy.Outcome

func Normalized(s string) string                         { return fuzzy.Normalized(s) }
func Text(raw string) SearchText                         { return fuzzy.Text(raw) }
func Match(query, target SearchText) (Outcome, bool)     { return fuzzy.Match(query, target) }
func MatchView(q, t []rune, humps []int) (Outcome, bool) { return fuzzy.MatchView(q, t, humps) }
func Accepts(o Outcome, queryLength int) bool            { return fuzzy.Accepts(o, queryLength) }
func RoughSubsequenceASCII(q, t string) bool             { return fuzzy.RoughSubsequenceASCII(q, t) }
func AlignASCII(q, t string, humpMask uint64, humps []int, letters int) (Outcome, bool) {
	return fuzzy.AlignASCII(q, t, humpMask, humps, letters)
}
func countLetters(q []rune) int { return fuzzy.CountLetters(q) }
