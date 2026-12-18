package main

import (
	"math"
	"strconv"
	"strings"
)

// calcResult is a calculator answer: display is the formatted value, copy is
// what Enter puts on the clipboard (ungrouped, plain).
type calcResult struct {
	display string
	copy    string
}

// calcEval returns the copy text for a calculator query. It runs on every
// keystroke, so every matcher rejects ordinary queries quickly.
func calcEval(input string) (string, bool) {
	res, ok := calcEvalFull(input)
	if !ok {
		return "", false
	}
	return res.copy, true
}

// calcEvalFull evaluates dates, unit conversions and arithmetic, in that
// order, matching the C++ launcher. Currency is wired through its feature
// because rates need the launcher's config directory and background fetch.
func calcEvalFull(input string) (calcResult, bool) {
	if res, ok := datesEvaluate(input, defaultDateContext()); ok {
		return res, true
	}
	if res, ok := unitsEvaluate(input); ok {
		return res, true
	}
	return arithmeticEvaluate(input)
}

func calcBlank(c rune) bool {
	return c == ' ' || (c >= 9 && c <= 13) || c == 0xA0 || (c >= 0x2000 && c <= 0x200A) ||
		c == 0x202F || c == 0x205F || c == 0x3000
}

func calcLetter(c rune) bool {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == 0x3C0 || c == 0x3C4
}

func calcDigit(c rune) bool { return c >= '0' && c <= '9' }

type calcTokenKind int

const (
	calcTokNumber calcTokenKind = iota
	calcTokIdent
	calcTokOp
)

type calcToken struct {
	kind   calcTokenKind
	number float64
	ident  string
	op     rune
}

// calcTokenize splits calculator input into numbers, identifiers and
// operators. It returns false for any character that cannot be calculator
// input, so the query is treated as a search rather than an error.
func calcTokenize(s string) ([]calcToken, bool) {
	runes := []rune(s)
	var tokens []calcToken
	endsOperand := func() bool {
		if len(tokens) == 0 {
			return false
		}
		t := tokens[len(tokens)-1]
		return t.kind == calcTokNumber || (t.kind == calcTokOp && (t.op == ')' || t.op == '!' || t.op == '%'))
	}
	n := len(runes)
	depth := 0
	for i := 0; i < n; {
		c := runes[i]
		if calcBlank(c) {
			i++
			continue
		}
		if calcDigit(c) || (c == '.' && i+1 < n && calcDigit(runes[i+1])) {
			var text []rune
			for i < n {
				if calcDigit(runes[i]) || runes[i] == '.' {
					text = append(text, runes[i])
					i++
				} else if runes[i] == ',' && depth == 0 && i+3 < n && calcDigit(runes[i+1]) &&
					calcDigit(runes[i+2]) && calcDigit(runes[i+3]) && (i+4 >= n || !calcDigit(runes[i+4])) &&
					!strings.ContainsRune(string(text), '.') {
					// `1,000` groups thousands only outside parentheses, where a comma separates arguments.
					i++
				} else {
					break
				}
			}
			// Only while the exponent hugs the mantissa: a spaced `2 e` stays 2 × e.
			if i+1 < n && (runes[i] == 'e' || runes[i] == 'E') {
				j := i + 1
				if runes[j] == '+' || runes[j] == '-' {
					j++
				}
				if j < n && calcDigit(runes[j]) {
					mark := i
					i = j
					for i < n && calcDigit(runes[i]) {
						i++
					}
					text = append(text, runes[mark:i]...)
				}
			}
			if strings.Count(string(text), ".") > 1 {
				return nil, false
			}
			raw := string(text)
			num, err := strconv.ParseFloat(raw, 64)
			if err != nil {
				// `1.` parses in C but not always in Go.
				num2, err2 := strconv.ParseFloat(strings.TrimSuffix(raw, "."), 64)
				if err2 != nil {
					return nil, false
				}
				num = num2
			}
			tokens = append(tokens, calcToken{kind: calcTokNumber, number: num})
			continue
		}
		if calcLetter(c) {
			start := i
			for i < n && calcLetter(runes[i]) {
				i++
			}
			word := string(runes[start:i])
			if i < n && runes[i] == '2' && (word == "log" || word == "atan") {
				word += "2"
				i++
			}
			word = strings.ToLower(word)
			// `2x3` and `2 x 3` multiply: an x between two operands.
			if word == "x" && endsOperand() {
				j := i
				for j < n && calcBlank(runes[j]) {
					j++
				}
				if j < n && (calcDigit(runes[j]) || runes[j] == '.' || runes[j] == '(') {
					tokens = append(tokens, calcToken{kind: calcTokOp, op: '*'})
					continue
				}
			}
			switch word {
			case "plus":
				tokens = append(tokens, calcToken{kind: calcTokOp, op: '+'})
			case "minus":
				tokens = append(tokens, calcToken{kind: calcTokOp, op: '-'})
			case "times":
				tokens = append(tokens, calcToken{kind: calcTokOp, op: '*'})
			case "mod":
				tokens = append(tokens, calcToken{kind: calcTokOp, op: 'm'})
			case "percent":
				tokens = append(tokens, calcToken{kind: calcTokOp, op: '%'})
			case "squared", "cubed":
				tokens = append(tokens, calcToken{kind: calcTokOp, op: '^'})
				n := 2.0
				if word == "cubed" {
					n = 3.0
				}
				tokens = append(tokens, calcToken{kind: calcTokNumber, number: n})
			default:
				tokens = append(tokens, calcToken{kind: calcTokIdent, ident: word})
			}
			continue
		}
		var op rune
		switch c {
		case '+', '!', '^', ',', '-', '/':
			op = c
		case '(':
			op = c
			depth++
		case ')':
			op = c
			depth--
		case '*':
			if i+1 < n && runes[i+1] == '*' {
				op = '^'
				i++
			} else {
				op = '*'
			}
		case 0xD7: // ×
			op = '*'
		case 0xF7: // ÷
			op = '/'
		case 0x2212: // −
			op = '-'
		case '%':
			// A percent hugs its number, so only `12 % 5` is a remainder; `12% 5` stays a percent.
			// `10%3` is also accepted as a remainder so plain arithmetic keeps working.
			prevBlank := i > 0 && calcBlank(runes[i-1])
			nextBlank := i+1 >= n || calcBlank(runes[i+1])
			nextValue := i+1 < n && (calcDigit(runes[i+1]) || runes[i+1] == '.' || runes[i+1] == '(')
			if endsOperand() && ((prevBlank && nextBlank) || (!prevBlank && nextValue)) {
				op = 'm'
			} else {
				op = '%'
			}
		default:
			return nil, false
		}
		tokens = append(tokens, calcToken{kind: calcTokOp, op: op})
		i++
	}
	return tokens, true
}

func calcConstant(name string) float64 {
	switch name {
	case "pi", "π":
		return math.Pi
	case "e":
		return math.E
	case "tau", "τ":
		return 2 * math.Pi
	case "phi":
		return math.Phi
	case "half":
		return 0.5
	}
	return math.NaN()
}

var calcUnaryFuncs = map[string]func(float64) float64{
	"sqrt":   math.Sqrt,
	"log":    math.Log10,
	"ln":     math.Log,
	"sin":    math.Sin,
	"cos":    math.Cos,
	"tan":    math.Tan,
	"abs":    math.Abs,
	"floor":  math.Floor,
	"ceil":   math.Ceil,
	"round":  math.Round,
	"cot":    func(v float64) float64 { return 1 / math.Tan(v) },
	"sec":    func(v float64) float64 { return 1 / math.Cos(v) },
	"csc":    func(v float64) float64 { return 1 / math.Sin(v) },
	"asin":   math.Asin,
	"acos":   math.Acos,
	"atan":   math.Atan,
	"arcsin": math.Asin,
	"arccos": math.Acos,
	"arctan": math.Atan,
	"sinh":   math.Sinh,
	"cosh":   math.Cosh,
	"tanh":   math.Tanh,
	"asinh":  math.Asinh,
	"acosh":  math.Acosh,
	"atanh":  math.Atanh,
	"cbrt":   math.Cbrt,
	"exp":    math.Exp,
	"log2":   math.Log2,
	"sign": func(v float64) float64 {
		if v > 0 {
			return 1
		}
		if v < 0 {
			return -1
		}
		return 0
	},
	"trunc": math.Trunc,
}

func calcUnary(name string, x float64) (float64, bool) {
	f, ok := calcUnaryFuncs[name]
	if !ok {
		return 0, false
	}
	return f(x), true
}

func calcIsUnary(name string) bool {
	_, ok := calcUnaryFuncs[name]
	return ok
}

func calcIsMulti(name string) bool {
	switch name {
	case "hypot", "round", "log", "gcd", "lcm", "atan2", "pow", "root", "fmod", "min", "max",
		"sum", "avg", "mean", "average", "median", "count", "stddev", "stdev":
		return true
	}
	return false
}

const calcMaxExact = 9007199254740992.0 // 2^53: every integer below is exact in a double

// calcEvaluateFunction applies a function written with parentheses and commas.
func calcEvaluateFunction(name string, v []float64) (float64, bool) {
	if len(v) == 0 {
		return 0, false
	}
	for _, x := range v {
		if math.IsNaN(x) || math.IsInf(x, 0) {
			return 0, false
		}
	}
	var r float64
	first := v[0]
	count := float64(len(v))
	mean := func() float64 {
		m := 0.0
		for _, x := range v {
			m += x / count
		}
		return m
	}
	switch name {
	case "min":
		r = v[0]
		for _, x := range v[1:] {
			if x < r {
				r = x
			}
		}
	case "max":
		r = v[0]
		for _, x := range v[1:] {
			if x > r {
				r = x
			}
		}
	case "sum":
		for _, x := range v {
			r += x
		}
	case "avg", "mean", "average":
		r = mean()
	case "median":
		sorted := append([]float64(nil), v...)
		for i := 1; i < len(sorted); i++ {
			for j := i; j > 0 && sorted[j] < sorted[j-1]; j-- {
				sorted[j], sorted[j-1] = sorted[j-1], sorted[j]
			}
		}
		mid := len(sorted) / 2
		if len(sorted)%2 == 1 {
			r = sorted[mid]
		} else {
			r = (sorted[mid-1] + sorted[mid]) / 2
		}
	case "count":
		r = count
	case "stddev", "stdev":
		// Sample deviation, as spreadsheets' STDEV: a typed list is a sample.
		if len(v) < 2 {
			return 0, false
		}
		m := mean()
		squares := 0.0
		for _, x := range v {
			d := x - m
			squares += d * d
		}
		r = math.Sqrt(squares / (count - 1))
	case "hypot":
		r = 0
		for _, x := range v {
			r = math.Hypot(r, x)
		}
	case "gcd", "lcm":
		acc := int64(0)
		if name == "lcm" {
			acc = 1
		}
		for _, x := range v {
			if math.Abs(x) >= calcMaxExact || x != math.Trunc(x) {
				return 0, false
			}
			positive := int64(x)
			if positive < 0 {
				positive = -positive
			}
			a, b := acc, positive
			for b != 0 {
				a, b = b, a%b
			}
			if name == "gcd" {
				acc = a
			} else if a == 0 {
				acc = 0
			} else {
				step := acc / a
				if positive != 0 && step > math.MaxInt64/positive {
					return 0, false
				}
				acc = step * positive
			}
		}
		if acc < 0 {
			acc = -acc
		}
		if float64(acc) >= calcMaxExact {
			return 0, false
		}
		return float64(acc), true
	default:
		if len(v) == 1 {
			if out, ok := calcUnary(name, first); ok {
				r = out
			} else {
				return 0, false
			}
		} else if len(v) == 2 {
			second := v[1]
			switch name {
			case "round":
				if second != math.Trunc(second) || math.Abs(second) > 308 {
					return 0, false
				}
				factor := math.Pow(10, second)
				scaled := first * factor
				if !math.IsInf(scaled, 0) && !math.IsNaN(scaled) {
					r = math.Round(scaled) / factor
				} else {
					r = first
				}
			case "log":
				if first <= 0 || second <= 0 || second == 1 {
					return 0, false
				}
				r = math.Log(first) / math.Log(second)
			case "atan2":
				r = math.Atan2(first, second)
			case "pow":
				r = math.Pow(first, second)
			case "root":
				if second == 0 {
					return 0, false
				}
				oddInteger := second == math.Round(second) && math.Mod(second, 2) != 0
				if first < 0 && oddInteger {
					r = -math.Pow(-first, 1/second)
				} else {
					r = math.Pow(first, 1/second)
				}
			case "fmod":
				r = math.Mod(first, second)
			default:
				return 0, false
			}
		} else {
			return 0, false
		}
	}
	if math.IsNaN(r) || math.IsInf(r, 0) {
		return 0, false
	}
	return r, true
}

type calcValue struct {
	amount  float64
	percent bool
}

func (v calcValue) effective() float64 {
	if v.percent {
		return v.amount / 100
	}
	return v.amount
}

// calcParser is a Pratt parser: + - bind 10, * / mod 20, unary minus 25,
// ^ 30 (right associative).
type calcParser struct {
	tokens     []calcToken
	pos        int
	operations int
}

func (p *calcParser) isOp(op rune, at int) bool {
	return at < len(p.tokens) && p.tokens[at].kind == calcTokOp && p.tokens[at].op == op
}

func (p *calcParser) expression(minPower int) (calcValue, bool) {
	left, ok := p.operand()
	if !ok || math.IsNaN(left.effective()) || math.IsInf(left.effective(), 0) {
		return calcValue{}, false
	}
	for p.pos < len(p.tokens) {
		t := p.tokens[p.pos]
		var op rune
		power, rightPower := 0, 0
		consumes := true
		if t.kind == calcTokOp {
			switch t.op {
			case '+', '-':
				power = 10
			case '*', '/', 'm':
				power = 20
			case '^':
				power = 30
			}
			if power != 0 {
				op = t.op
			} else if t.op == '(' {
				op, power, consumes = '*', 20, false // 2(3) is 2 × 3
			}
		} else if t.kind == calcTokIdent {
			if t.ident == "of" {
				op, power = '*', 20 // "20% of 50"
			} else if !math.IsNaN(calcConstant(t.ident)) || calcIsUnary(t.ident) || calcIsMulti(t.ident) {
				op, power, consumes = '*', 20, false // 2pi, 3 sqrt 4
			}
		}
		if op == 0 || power < minPower {
			break
		}
		rightPower = power
		if op != '^' {
			rightPower = power + 1
		}
		if consumes {
			p.pos++
		}
		p.operations++
		right, ok := p.expression(rightPower)
		if !ok {
			return calcValue{}, false
		}
		combined, ok := calcApply(op, left, right)
		if !ok || math.IsNaN(combined.effective()) || math.IsInf(combined.effective(), 0) {
			return calcValue{}, false
		}
		left = combined
	}
	return left, true
}

func calcApply(op rune, l, r calcValue) (calcValue, bool) {
	switch op {
	case '+', '-':
		direction := 1.0
		if op == '-' {
			direction = -1
		}
		// `100 + 10%` is 110: a percent added or taken off scales the left side.
		if r.percent {
			return calcValue{amount: l.effective() * (1 + direction*r.amount/100)}, true
		}
		return calcValue{amount: l.effective() + direction*r.effective()}, true
	case '*':
		return calcValue{amount: l.effective() * r.effective()}, true
	case '/':
		if r.effective() == 0 {
			return calcValue{}, false
		}
		return calcValue{amount: l.effective() / r.effective()}, true
	case 'm':
		return calcValue{amount: math.Mod(l.effective(), r.effective())}, true
	case '^':
		return calcValue{amount: math.Pow(l.effective(), r.effective())}, true
	}
	return calcValue{}, false
}

func (p *calcParser) operand() (calcValue, bool) {
	value, ok := p.prefix()
	if !ok {
		return calcValue{}, false
	}
	for p.pos < len(p.tokens) && p.tokens[p.pos].kind == calcTokOp {
		switch p.tokens[p.pos].op {
		case '%':
			if value.percent {
				return calcValue{}, false
			}
			value.percent = true
		case '!':
			// 170! is the last factorial a double holds.
			x := value.amount
			if value.percent || x < 0 || x != math.Round(x) || x > 170 {
				return calcValue{}, false
			}
			f := 1.0
			for k := 2.0; k <= x; k++ {
				f *= k
			}
			value.amount = f
		default:
			return value, true
		}
		p.pos++
	}
	return value, true
}

func (p *calcParser) prefix() (calcValue, bool) {
	if p.pos >= len(p.tokens) {
		return calcValue{}, false
	}
	t := p.tokens[p.pos]
	if t.kind == calcTokNumber {
		p.pos++
		return calcValue{amount: t.number}, true
	}
	if t.kind == calcTokOp && (t.op == '-' || t.op == '+') {
		p.pos++
		v, ok := p.expression(25)
		if !ok {
			return calcValue{}, false
		}
		if t.op == '-' {
			return calcValue{amount: -v.effective()}, true
		}
		return v, true
	}
	if t.kind == calcTokOp && t.op == '(' {
		p.pos++
		v, ok := p.expression(0)
		if !ok || !p.isOp(')', p.pos) {
			return calcValue{}, false
		}
		p.pos++
		return v, true
	}
	if t.kind != calcTokIdent {
		return calcValue{}, false
	}
	name := t.ident
	if c := calcConstant(name); !math.IsNaN(c) {
		p.pos++
		return calcValue{amount: c}, true
	}
	if calcIsMulti(name) && p.isOp('(', p.pos+1) {
		p.pos += 2
		var args []float64
		for {
			v, ok := p.expression(0)
			if !ok {
				return calcValue{}, false
			}
			args = append(args, v.effective())
			if p.isOp(',', p.pos) {
				p.pos++
				continue
			}
			if !p.isOp(')', p.pos) {
				return calcValue{}, false
			}
			p.pos++
			break
		}
		p.operations++
		r, ok := calcEvaluateFunction(name, args)
		if !ok {
			return calcValue{}, false
		}
		return calcValue{amount: r}, true
	}
	if calcIsUnary(name) {
		p.pos++
		arg, ok := p.operand()
		if !ok {
			return calcValue{}, false
		}
		p.operations++
		out, _ := calcUnary(name, arg.effective())
		return calcValue{amount: out}, true
	}
	return calcValue{}, false
}

// calcCopyText prints every integer up to 2^53 exactly; fractions and larger
// values get ten significant digits.
func calcCopyText(v float64) string {
	if v == 0 {
		v = 0 // no "-0"
	}
	if v == math.Trunc(v) && math.Abs(v) <= calcMaxExact {
		return strconv.FormatFloat(v, 'f', 0, 64)
	}
	return strconv.FormatFloat(v, 'g', 10, 64)
}

// calcGrouped puts a comma every three integer digits; exponent form passes
// through untouched.
func calcGrouped(text string) string {
	if strings.ContainsAny(text, "eE") {
		return text
	}
	sign := 0
	if strings.HasPrefix(text, "-") {
		sign = 1
	}
	integer := strings.IndexByte(text, '.')
	if integer < 0 {
		integer = len(text)
	}
	var out strings.Builder
	for i := 0; i < len(text); i++ {
		if i > sign && i < integer && (integer-i)%3 == 0 {
			out.WriteByte(',')
		}
		out.WriteByte(text[i])
	}
	return out.String()
}

func arithmeticEvaluate(input string) (calcResult, bool) {
	if len([]rune(input)) > 256 {
		return calcResult{}, false
	}
	tokens, ok := calcTokenize(input)
	if !ok || len(tokens) == 0 {
		return calcResult{}, false
	}
	p := &calcParser{tokens: tokens}
	value, ok := p.expression(0)
	if !ok || p.pos != len(tokens) || math.IsNaN(value.effective()) || math.IsInf(value.effective(), 0) {
		return calcResult{}, false
	}
	// A lone literal or constant reads as an app search, so no answer.
	if p.operations == 0 && len(tokens) < 2 {
		return calcResult{}, false
	}
	copied := calcCopyText(value.effective())
	return calcResult{display: calcGrouped(copied), copy: copied}, true
}
