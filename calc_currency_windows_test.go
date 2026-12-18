//go:build windows

package main

import "testing"

func TestCurrencyLocalCode(t *testing.T) {
	code := currencyLocalCode()
	if code != "" && len(code) != 3 {
		t.Errorf("local currency code = %q", code)
	}
}
