package main

import (
	"math"
	"strings"
	"unicode"
)

// units.go ports the C++ units.h catalog, alias matching, metric/data unit
// synthesis and conversion rules.

type unitResolved struct {
	symbol   string
	category unitCategory
	factor   float64
	offset   float64
}

type unitPrefix struct {
	key        string
	labelLower string
	factor     float64
}

var unitMetricPrefixes = []unitPrefix{
	{"p", "pico", 1e-12}, {"n", "nano", 1e-9}, {"µ", "micro", 1e-6}, {"m", "milli", 1e-3},
	{"c", "centi", 1e-2}, {"d", "deci", 1e-1}, {"k", "kilo", 1e3}, {"M", "mega", 1e6},
	{"G", "giga", 1e9}, {"T", "tera", 1e12}, {"P", "peta", 1e15},
}

type unitMetricBase struct {
	symbol    string
	nounLower string
	category  unitCategory
	factor    float64
}

var unitMetricBases = []unitMetricBase{
	{"m", "meters", unitCatLength, 1.0},
	{"g", "grams", unitCatWeight, 0.001},
	{"s", "seconds", unitCatTime, 1.0},
	{"Hz", "hertz", unitCatFrequency, 1.0},
	{"N", "newtons", unitCatForce, 1.0},
	{"J", "joules", unitCatEnergy, 1.0},
	{"W", "watts", unitCatPower, 1.0},
	{"Pa", "pascals", unitCatPressure, 1.0},
}

type unitDataPrefix struct {
	key    string
	label  string
	factor float64
}

var unitDataPrefixes = []unitDataPrefix{
	{"", "", 1.0}, {"k", "Kilo", 1e3}, {"M", "Mega", 1e6}, {"G", "Giga", 1e9},
	{"T", "Tera", 1e12}, {"Ki", "Kibi", 1024.0}, {"Mi", "Mebi", 1048576.0},
	{"Gi", "Gibi", 1073741824.0}, {"Ti", "Tebi", 1099511627776.0},
}

func unitIsASCIILetter(c rune) bool {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
}

func unitLowerChar(c rune) rune {
	if c >= 'A' && c <= 'Z' {
		return c - 'A' + 'a'
	}
	switch c {
	case 0x00C5:
		return 0x00E5
	case 0x039C:
		return 0x03BC
	case 0x03A9:
		return 0x03C9
	}
	return unicode.ToLower(c)
}

func unitLower(text string) string {
	var out strings.Builder
	for _, c := range text {
		out.WriteRune(unitLowerChar(c))
	}
	return out.String()
}

func unitTrimRunes(text []rune) []rune {
	a, b := 0, len(text)
	for a < b && calcBlank(text[a]) {
		a++
	}
	for b > a && calcBlank(text[b-1]) {
		b--
	}
	return text[a:b]
}

func unitTrim(text string) string { return string(unitTrimRunes([]rune(text))) }

// unitNormalize trims, collapses blanks and folds ² ³ to 2 3 for lookup.
func unitNormalize(text string) string {
	var out []rune
	pendingSpace := false
	for _, c := range text {
		if calcBlank(c) {
			if len(out) > 0 {
				pendingSpace = true
			}
			continue
		}
		if pendingSpace {
			out = append(out, ' ')
			pendingSpace = false
		}
		switch c {
		case 0x00B2:
			out = append(out, '2')
		case 0x00B3:
			out = append(out, '3')
		default:
			out = append(out, c)
		}
	}
	return string(out)
}

var unitAliasIndex map[string]unitResolved

func init() {
	index := make(map[string]unitResolved, 782)
	for i := range unitTable {
		r := &unitTable[i]
		resolved := unitResolved{r.symbol, r.category, r.factor, r.offset}
		for at := 0; at < len(r.aliases); {
			end := at
			for end < len(r.aliases) && r.aliases[end] != ',' {
				end++
			}
			alias := r.aliases[at:end]
			if _, exists := index[alias]; !exists {
				index[alias] = resolved
			}
			at = end + 1
		}
	}
	unitAliasIndex = index
}

func unitExplicit(name string) (unitResolved, bool) {
	if name == "" {
		return unitResolved{}, false
	}
	u, ok := unitAliasIndex[name]
	return u, ok
}

func unitMetric(name string) (unitResolved, bool) {
	if len(name) < 2 {
		return unitResolved{}, false
	}
	for _, prefix := range unitMetricPrefixes {
		var rest string
		symPrefix := false
		if prefix.key[0] == 0x00B5 {
			switch {
			case strings.HasPrefix(name, "µ"):
				rest, symPrefix = name[2:], true
			case strings.HasPrefix(name, "μ"):
				rest, symPrefix = name[2:], true
			case strings.HasPrefix(name, "u"):
				rest, symPrefix = name[1:], true
			}
		} else if strings.HasPrefix(name, prefix.key) {
			rest, symPrefix = name[len(prefix.key):], true
		}
		if symPrefix {
			for _, base := range unitMetricBases {
				if rest == base.symbol {
					return unitResolved{prefix.key + base.symbol, base.category, base.factor * prefix.factor, 0}, true
				}
			}
		}
		if len(name) > len(prefix.labelLower) && strings.HasPrefix(name, prefix.labelLower) {
			rest = name[len(prefix.labelLower):]
			for _, base := range unitMetricBases {
				noun := base.nounLower
				if rest == noun || (len(noun) > 1 && strings.HasSuffix(noun, "s") && rest == noun[:len(noun)-1]) {
					return unitResolved{prefix.key + base.symbol, base.category, base.factor * prefix.factor, 0}, true
				}
			}
		}
	}
	return unitResolved{}, false
}

func unitData(name string) (unitResolved, bool) {
	if strings.HasSuffix(name, "B/s") {
		head := strings.TrimSuffix(name, "B/s")
		for _, prefix := range unitDataPrefixes {
			if head == prefix.key {
				return unitResolved{name, unitCatDataRate, prefix.factor, 0}, true
			}
		}
	} else if strings.HasSuffix(name, "bit") {
		head := strings.TrimSuffix(name, "bit")
		if head != "" {
			for _, prefix := range unitDataPrefixes {
				if prefix.key != "" && head == prefix.key {
					return unitResolved{name, unitCatDigitalStorage, prefix.factor / 8, 0}, true
				}
			}
		}
	} else if strings.HasSuffix(name, "bit/s") {
		head := strings.TrimSuffix(name, "bit/s")
		if head != "" {
			for _, prefix := range unitDataPrefixes {
				if prefix.key != "" && head == prefix.key {
					return unitResolved{name, unitCatDataRate, prefix.factor / 8, 0}, true
				}
			}
		}
	}
	return unitResolved{}, false
}

func unitLookupCombined(name string) (unitResolved, bool) {
	if u, ok := unitData(name); ok {
		return u, true
	}
	if u, ok := unitExplicit(name); ok {
		return u, true
	}
	return unitMetric(name)
}

func unitFind(text string) (unitResolved, bool) {
	trimmed := strings.TrimFunc(text, func(r rune) bool { return calcBlank(r) })
	if trimmed == "" {
		return unitResolved{}, false
	}
	needsNorm, needsLower, prevBlank := false, false, false
	for _, c := range trimmed {
		if calcBlank(c) {
			if c != ' ' || prevBlank {
				needsNorm = true
			}
			prevBlank = true
		} else {
			prevBlank = false
			if c == 0x00B2 || c == 0x00B3 {
				needsNorm = true
			}
			if (c >= 'A' && c <= 'Z') || c >= 0x80 {
				needsLower = true
			}
		}
	}
	normalized := trimmed
	if needsNorm {
		normalized = unitNormalize(trimmed)
		if normalized == "" {
			return unitResolved{}, false
		}
	}
	if u, ok := unitLookupCombined(normalized); ok {
		return u, true
	}
	if !needsLower {
		return unitResolved{}, false
	}
	lowered := unitLower(normalized)
	if lowered == normalized {
		return unitResolved{}, false
	}
	return unitLookupCombined(lowered)
}

type unitDim struct {
	length, mass, time, data, electricCurrent, pixels, substance int
}

func unitCategoryDim(c unitCategory) unitDim {
	switch c {
	case unitCatLength:
		return unitDim{1, 0, 0, 0, 0, 0, 0}
	case unitCatWeight:
		return unitDim{0, 1, 0, 0, 0, 0, 0}
	case unitCatTime:
		return unitDim{0, 0, 1, 0, 0, 0, 0}
	case unitCatArea:
		return unitDim{2, 0, 0, 0, 0, 0, 0}
	case unitCatVolume:
		return unitDim{3, 0, 0, 0, 0, 0, 0}
	case unitCatDigitalStorage:
		return unitDim{0, 0, 0, 1, 0, 0, 0}
	case unitCatSpeed:
		return unitDim{1, 0, -1, 0, 0, 0, 0}
	case unitCatPressure:
		return unitDim{-1, 1, -2, 0, 0, 0, 0}
	case unitCatDataRate:
		return unitDim{0, 0, -1, 1, 0, 0, 0}
	case unitCatAcceleration:
		return unitDim{1, 0, -2, 0, 0, 0, 0}
	case unitCatForce:
		return unitDim{1, 1, -2, 0, 0, 0, 0}
	case unitCatEnergy:
		return unitDim{2, 1, -2, 0, 0, 0, 0}
	case unitCatPower:
		return unitDim{2, 1, -3, 0, 0, 0, 0}
	case unitCatFrequency:
		return unitDim{0, 0, -1, 0, 0, 0, 0}
	case unitCatElectricCurrent:
		return unitDim{0, 0, 0, 0, 1, 0, 0}
	case unitCatVoltage:
		return unitDim{2, 1, -3, 0, -1, 0, 0}
	case unitCatResistance:
		return unitDim{2, 1, -3, 0, -2, 0, 0}
	case unitCatElectricCharge:
		return unitDim{0, 0, 1, 0, 1, 0, 0}
	case unitCatVolumeFlow:
		return unitDim{3, 0, -1, 0, 0, 0, 0}
	case unitCatCapacitance:
		return unitDim{-2, -1, 4, 0, 2, 0, 0}
	case unitCatInductance:
		return unitDim{2, 1, -2, 0, -2, 0, 0}
	case unitCatConductance:
		return unitDim{-2, -1, 3, 0, 2, 0, 0}
	case unitCatMagneticFlux:
		return unitDim{2, 1, -2, 0, -1, 0, 0}
	case unitCatMagneticFluxDensity:
		return unitDim{0, 1, -2, 0, -1, 0, 0}
	case unitCatTorque:
		return unitDim{2, 1, -2, 0, 0, 0, 0}
	case unitCatSubstance:
		return unitDim{0, 0, 0, 0, 0, 0, 1}
	case unitCatFuelEconomy:
		return unitDim{-2, 0, 0, 0, 0, 0, 0}
	case unitCatFuelConsumption:
		return unitDim{2, 0, 0, 0, 0, 0, 0}
	case unitCatPixels:
		return unitDim{0, 0, 0, 0, 0, 1, 0}
	case unitCatPixelArea:
		return unitDim{0, 0, 0, 0, 0, 2, 0}
	case unitCatPixelDensity:
		return unitDim{-1, 0, 0, 0, 0, 1, 0}
	case unitCatTemperature, unitCatAngle, unitCatCompound:
		return unitDim{}
	}
	return unitDim{}
}

func unitHasDimension(c unitCategory) bool {
	return c != unitCatTemperature && c != unitCatAngle && c != unitCatCompound
}

func unitCompatible(from, to unitCategory) bool {
	if from != unitCatCompound && from == to {
		return true
	}
	if !unitHasDimension(from) || !unitHasDimension(to) {
		return false
	}
	return unitCategoryDim(from) == unitCategoryDim(to)
}

func unitIsFuel(c unitCategory) bool {
	return c == unitCatFuelEconomy || c == unitCatFuelConsumption
}

func unitReciprocal(from, to unitResolved) bool {
	return from.category != to.category && unitIsFuel(from.category) && unitIsFuel(to.category)
}

func unitMeasurement(amount float64, unit unitResolved) (calcResult, bool) {
	if math.IsNaN(amount) || math.IsInf(amount, 0) {
		return calcResult{}, false
	}
	copied := calcCopyText(amount)
	display := calcGrouped(copied) + " " + unit.symbol
	// CSS lengths copy unspaced, so the answer pastes into a stylesheet.
	spacer := " "
	if unit.category == unitCatPixels {
		spacer = ""
	}
	return calcResult{display: display, copy: copied + spacer + unit.symbol}, true
}

func unitConvert(from, to unitResolved, input float64) (calcResult, bool) {
	var output float64
	if unitReciprocal(from, to) {
		base := input * from.factor
		if base == 0 {
			return calcResult{}, false
		}
		output = 1 / base / to.factor
	} else {
		if !unitCompatible(from.category, to.category) {
			return calcResult{}, false
		}
		output = (input*from.factor + from.offset - to.offset) / to.factor
	}
	if math.IsNaN(output) || math.IsInf(output, 0) {
		return calcResult{}, false
	}
	return unitMeasurement(output, to)
}

func unitScalar(text string) (float64, int, bool) {
	tokens, ok := calcTokenize(text)
	if !ok || len(tokens) == 0 {
		return 0, 0, false
	}
	p := &calcParser{tokens: tokens}
	value, ok := p.expression(0)
	if !ok || p.pos != len(tokens) || math.IsNaN(value.effective()) || math.IsInf(value.effective(), 0) {
		return 0, 0, false
	}
	return value.effective(), p.operations, true
}

type unitSplit struct {
	prefix  string
	rawUnit string
	unit    unitResolved
}

func unitStartChar(c rune) bool { return unitIsASCIILetter(c) || c >= 0x80 }

func unitSplitTrailingUnit(text string, allowEmptyPrefix bool) (unitSplit, bool) {
	s := unitTrimRunes([]rune(text))
	startAt := 1
	if allowEmptyPrefix {
		startAt = 0
	}
	for start := startAt; start < len(s); start++ {
		boundary := start == 0 || (calcBlank(s[start-1]) && !calcBlank(s[start])) ||
			(unitStartChar(s[start]) && !calcBlank(s[start]) &&
				(calcDigit(s[start-1]) || s[start-1] == ')'))
		if !boundary {
			continue
		}
		unitText := string(unitTrimRunes(s[start:]))
		if unitText == "" {
			continue
		}
		unit, ok := unitFind(unitText)
		if !ok {
			continue
		}
		prefix := string(unitTrimRunes(s[:start]))
		if prefix == "" {
			if !allowEmptyPrefix {
				continue
			}
			return unitSplit{"", unitText, unit}, true
		}
		if _, _, ok := unitScalar(prefix); !ok {
			continue
		}
		return unitSplit{prefix, unitText, unit}, true
	}
	return unitSplit{}, false
}

func unitConnectorWord(s []rune, at int, word string) bool {
	w := []rune(word)
	if at+len(w) > len(s) {
		return false
	}
	if at > 0 && unitStartChar(s[at-1]) {
		return false
	}
	if at+len(w) < len(s) && unitStartChar(s[at+len(w)]) {
		return false
	}
	for i := range w {
		if unitLowerChar(s[at+i]) != w[i] {
			return false
		}
	}
	return true
}

func unitsExplicitConversion(query string) (calcResult, bool) {
	s := unitTrimRunes([]rune(query))
	for at := len(s); at > 0; at-- {
		pos, length := 0, 0
		if s[at-1] == 0x2192 { // →
			pos, length = at-1, 1
		} else if at >= 2 && s[at-2] == '-' && s[at-1] == '>' {
			pos, length = at-2, 2
		} else if unitConnectorWord(s, at-1, "to") {
			pos, length = at-1, 2
		} else if unitConnectorWord(s, at-1, "in") {
			pos, length = at-1, 2
		} else if unitConnectorWord(s, at-1, "as") {
			pos, length = at-1, 2
		} else {
			continue
		}
		to, ok := unitFind(string(unitTrimRunes(s[pos+length:])))
		if !ok {
			continue
		}
		from, ok := unitSplitTrailingUnit(string(s[:pos]), true)
		if !ok {
			continue
		}
		input := 1.0
		if from.prefix != "" {
			value, _, ok := unitScalar(from.prefix)
			if !ok {
				continue
			}
			input = value
		}
		if res, ok := unitConvert(from.unit, to, input); ok {
			return res, true
		}
	}
	return calcResult{}, false
}

func unitsBareConversion(query string) (calcResult, bool) {
	split, ok := unitSplitTrailingUnit(query, false)
	if !ok {
		return calcResult{}, false
	}
	// A spaced `k` stays an app search, as upstream keeps Kelvin for a conversion target instead.
	if unitLower(unitNormalize(split.rawUnit)) == "k" {
		return calcResult{}, false
	}
	value, ops, ok := unitScalar(split.prefix)
	if !ok {
		return calcResult{}, false
	}
	if ops > 0 {
		return unitMeasurement(value, split.unit) // typed units are kept
	}
	for _, target := range unitAutoTargets {
		if split.unit.symbol != target.from {
			continue
		}
		to, ok := unitFind(target.to)
		if !ok {
			return calcResult{}, false
		}
		if target.compound {
			feet := (value*split.unit.factor + split.unit.offset - to.offset) / to.factor
			if math.IsNaN(feet) || math.IsInf(feet, 0) {
				return calcResult{}, false
			}
			sign := ""
			if feet < 0 {
				sign = "-"
			}
			magnitude := math.Abs(feet)
			wholeFeet := math.Trunc(magnitude)
			inches := (magnitude - wholeFeet) * 12
			feetPart := ""
			if wholeFeet != 0 {
				whole := calcCopyText(wholeFeet)
				word := "feet"
				if wholeFeet == 1 {
					word = "foot"
				}
				feetPart = sign + calcGrouped(whole) + " " + word
			}
			inchText := calcGrouped(calcCopyText(inches))
			inchWord := "inches"
			if inchText == "1" {
				inchWord = "inch"
			}
			inchPart := inchText + " " + inchWord
			text := sign + inchPart
			if feetPart != "" {
				text = feetPart + " " + inchPart
			}
			return calcResult{display: text, copy: text}, true
		}
		return unitConvert(split.unit, to, value)
	}
	return calcResult{}, false
}

func unitsPairConversion(query string) (calcResult, bool) {
	s := unitTrimRunes([]rune(query))
	for i := 0; i < len(s); i++ {
		if !calcBlank(s[i]) {
			continue
		}
		left := string(unitTrimRunes(s[:i]))
		right := string(unitTrimRunes(s[i:]))
		if left == "" || right == "" {
			continue
		}
		from, okFrom := unitFind(left)
		if !okFrom {
			continue
		}
		to, okTo := unitFind(right)
		if !okTo || from.category != to.category {
			continue
		}
		if res, ok := unitConvert(from, to, 1); ok {
			return res, true
		}
	}
	return calcResult{}, false
}

func unitsEvaluate(query string) (calcResult, bool) {
	if len([]rune(query)) > 256 {
		return calcResult{}, false
	}
	s := unitTrim(query)
	if s == "" {
		return calcResult{}, false
	}
	if res, ok := unitsExplicitConversion(s); ok {
		return res, true
	}
	if res, ok := unitsBareConversion(s); ok {
		return res, true
	}
	return unitsPairConversion(s)
}
