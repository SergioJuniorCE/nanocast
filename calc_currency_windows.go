//go:build windows

package main

import (
	"strings"
	"syscall"
	"unsafe"
)

var (
	procCurrencyGetLocaleInfoEx = syscall.NewLazyDLL("kernel32.dll").NewProc("GetLocaleInfoEx")
)

// currencyLocalCode reads LOCALE_SINTLSYMBOL (the regional 3-letter currency
// code) for the user's default locale.
func currencyLocalCode() string {
	const localeSIntlSymbol = 0x00000015
	var buf [16]uint16
	n, _, _ := procCurrencyGetLocaleInfoEx.Call(0, localeSIntlSymbol,
		uintptr(unsafe.Pointer(&buf[0])), uintptr(len(buf)))
	if n == 0 {
		return ""
	}
	raw := syscall.UTF16ToString(buf[:])
	raw = strings.ToUpper(raw)
	if len(raw) != 3 {
		return ""
	}
	for i := 0; i < 3; i++ {
		if raw[i] < 'A' || raw[i] > 'Z' {
			return ""
		}
	}
	return raw
}
