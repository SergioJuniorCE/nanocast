package main

import "testing"

func TestCalcEval(t *testing.T) {
	cases := map[string]string{
		"2+2":           "4",
		" 10 / 4 ":      "2.5",
		"2^10":          "1024",
		"(1+2)*3":       "9",
		"2*-3":          "-6",
		"10%3":          "1",
		"0.1+0.2":       "0.3",
		"2^3^2":         "512",
		"6×7":           "42",
		" -4 + 10":      "6",
		"((2+3)*(4-1))": "15",
	}
	for in, want := range cases {
		got, ok := calcEval(in)
		if !ok || got != want {
			t.Errorf("calcEval(%q) = %q, %v; want %q", in, got, ok, want)
		}
	}
	for _, bad := range []string{"", "2", "2+", "1/0", "5%0", "settings", "--", "2a", "(2+3", "1.2.3"} {
		if got, ok := calcEval(bad); ok {
			t.Errorf("calcEval(%q) = %q, want rejection", bad, got)
		}
	}
}

// TestCalcParity ports the arithmetic cases from the C++ tests/calc_test.cpp.
func TestCalcParity(t *testing.T) {
	display := func(q string) string {
		res, ok := arithmeticEvaluate(q)
		if !ok {
			return "<none>"
		}
		return res.display
	}
	expect := func(q, want string) {
		t.Helper()
		if got := display(q); got != want {
			t.Errorf("arithmeticEvaluate(%q).display = %q, want %q", q, got, want)
		}
	}
	copyOf := func(q string) string {
		res, ok := arithmeticEvaluate(q)
		if !ok {
			return "<none>"
		}
		return res.copy
	}

	expect("2+2", "4")
	expect("5*7", "35")
	expect("100/4", "25")
	expect("2^10", "1,024")
	expect("2^3^2", "512")
	expect("2\u00a0+\u20092", "4")
	expect("2**2", "4")
	expect("2**3**2", "512")
	expect("(5+2)*3", "21")
	expect("5!", "120")
	expect("3!!", "720")
	expect("-5+3", "-2")
	expect("-2^2", "-4")
	expect("10/4", "2.5")
	expect("1/3", "0.3333333333")
	expect("2.5 * 4", "10")
	expect("1,000 + 234", "1,234")
	if got := copyOf("-9007199254740992 + 0"); got != "-9007199254740992" {
		t.Errorf("large copy = %q", got)
	}
	if got := copyOf("-0 * 1234"); got != "0" {
		t.Errorf("negative zero copy = %q", got)
	}

	expect("100 + 10%", "110")
	expect("100 - 10%", "90")
	expect("20% of 50", "10")
	expect("12 % 5", "2")
	expect("7 mod 4", "3")
	expect("3 times 4 plus 1", "13")
	expect("5 squared", "25")
	expect("2x3", "6")
	expect("2 x 3", "6")
	expect("2(3+4)", "14")
	expect("2pi", "6.283185307")

	expect("sqrt 16", "4")
	expect("sqrt(16) + 1", "5")
	expect("log2(8)", "3")
	expect("max(3, 9, 4)", "9")
	expect("round(3.14159, 2)", "3.14")
	expect("gcd(12, 18)", "6")
	expect("stddev(2, 4, 4, 4, 5, 5, 7, 9)", "2.138089935")
	expect("1e3 + 1", "1,001")
	expect("1000000 * 1000", "1,000,000,000")

	for _, q := range []string{"42", "pi", "code", "7zip", "2+", "1/0", "x", "Steps Recorder"} {
		expect(q, "<none>")
	}
}
