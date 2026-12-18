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
