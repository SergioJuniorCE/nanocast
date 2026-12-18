package main

import (
	"errors"
	"math"
	"strconv"
	"strings"
	"unicode"
)

var calcReplacer = strings.NewReplacer("×", "*", "÷", "/", "−", "-")

// calcEval evaluates a plain arithmetic expression: numbers, + - * / % ^,
// parentheses and unary signs. It reports false for anything else, so the
// palette only shows a result when the query really is arithmetic.
func calcEval(input string) (string, bool) {
	trimmed := strings.TrimSpace(input)
	if trimmed == "" {
		return "", false
	}
	hasOp := false
	ascii := true
	for i := 0; i < len(trimmed); i++ {
		c := trimmed[i]
		if c >= 0x80 {
			ascii = false
			break
		}
		switch c {
		case '+', '-', '*', '/', '%', '^', '(', ')':
			hasOp = true
		case '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', '.', ' ', '\t', '\r', '\n':
		default:
			return "", false
		}
	}
	src := trimmed
	if !ascii {
		src = calcReplacer.Replace(trimmed)
		hasOp = false
		for _, r := range src {
			switch r {
			case '+', '-', '*', '/', '%', '^', '(', ')':
				hasOp = true
			default:
				if !(unicode.IsDigit(r) || r == '.' || unicode.IsSpace(r)) {
					return "", false
				}
			}
		}
	}
	if !hasOp {
		return "", false
	}
	p := &parser{src: src}
	v, err := p.expr()
	if err != nil {
		return "", false
	}
	p.space()
	if p.pos != len(p.src) || math.IsNaN(v) || math.IsInf(v, 0) {
		return "", false
	}
	return formatCalc(v), true
}

func formatCalc(v float64) string {
	if v == 0 {
		return "0"
	}
	if v == math.Trunc(v) && math.Abs(v) < 1e15 {
		return strconv.FormatFloat(v, 'f', 0, 64)
	}
	return strconv.FormatFloat(v, 'g', 12, 64)
}

type parser struct {
	src string
	pos int
}

func (p *parser) space() {
	for p.pos < len(p.src) && unicode.IsSpace(rune(p.src[p.pos])) {
		p.pos++
	}
}

func (p *parser) peek() byte {
	p.space()
	if p.pos >= len(p.src) {
		return 0
	}
	return p.src[p.pos]
}

func (p *parser) expr() (float64, error) {
	v, err := p.term()
	if err != nil {
		return 0, err
	}
	for {
		switch p.peek() {
		case '+':
			p.pos++
			r, err := p.term()
			if err != nil {
				return 0, err
			}
			v += r
		case '-':
			p.pos++
			r, err := p.term()
			if err != nil {
				return 0, err
			}
			v -= r
		default:
			return v, nil
		}
	}
}

func (p *parser) term() (float64, error) {
	v, err := p.power()
	if err != nil {
		return 0, err
	}
	for {
		switch p.peek() {
		case '*':
			p.pos++
			r, err := p.power()
			if err != nil {
				return 0, err
			}
			v *= r
		case '/':
			p.pos++
			r, err := p.power()
			if err != nil {
				return 0, err
			}
			if r == 0 {
				return 0, errors.New("division by zero")
			}
			v /= r
		case '%':
			p.pos++
			r, err := p.power()
			if err != nil {
				return 0, err
			}
			if r == 0 {
				return 0, errors.New("division by zero")
			}
			v = math.Mod(v, r)
		default:
			return v, nil
		}
	}
}

func (p *parser) power() (float64, error) {
	v, err := p.unary()
	if err != nil {
		return 0, err
	}
	if p.peek() == '^' {
		p.pos++
		exp, err := p.power()
		if err != nil {
			return 0, err
		}
		return math.Pow(v, exp), nil
	}
	return v, nil
}

func (p *parser) unary() (float64, error) {
	switch p.peek() {
	case '+':
		p.pos++
		return p.unary()
	case '-':
		p.pos++
		v, err := p.unary()
		return -v, err
	}
	return p.primary()
}

func (p *parser) primary() (float64, error) {
	c := p.peek()
	if c == '(' {
		p.pos++
		v, err := p.expr()
		if err != nil {
			return 0, err
		}
		if p.peek() != ')' {
			return 0, errors.New("missing )")
		}
		p.pos++
		return v, nil
	}
	start := p.pos
	dot := false
	for p.pos < len(p.src) {
		ch := p.src[p.pos]
		if ch >= '0' && ch <= '9' {
			p.pos++
		} else if ch == '.' && !dot {
			dot = true
			p.pos++
		} else {
			break
		}
	}
	if start == p.pos {
		return 0, errors.New("number expected")
	}
	return strconv.ParseFloat(p.src[start:p.pos], 64)
}
