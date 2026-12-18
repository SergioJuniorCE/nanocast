//go:build windows

package main

import (
	"syscall"
	"unsafe"
)

var (
	weatherKernel32  = syscall.NewLazyDLL("kernel32.dll")
	weatherProcLocal = weatherKernel32.NewProc("GetLocaleInfoW")
)

func weatherLocaleUsesFahrenheit() bool {
	const (
		localeUserDefault = 0x400
		localeIMeasure    = 0x0D
	)
	var buf [4]uint16
	n, _, _ := weatherProcLocal.Call(localeUserDefault, localeIMeasure, uintptr(unsafe.Pointer(&buf[0])), uintptr(len(buf)))
	if n == 0 {
		return false
	}
	return syscall.UTF16ToString(buf[:]) == "1"
}
