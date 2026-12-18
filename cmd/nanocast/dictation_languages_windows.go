//go:build windows

package main

import (
	"syscall"
	"unsafe"
)

var (
	dictLangKernel32        = syscall.NewLazyDLL("kernel32.dll")
	procDictGetLocaleInfoEx = dictLangKernel32.NewProc("GetLocaleInfoEx")
)

const (
	localeSNativeDisplayName  = 0x00000073
	localeSEnglishDisplayName = 0x00000072
)

func localeDisplayNames(tag string) (native, english string) {
	native = dictLocaleInfo(tag, localeSNativeDisplayName)
	english = dictLocaleInfo(tag, localeSEnglishDisplayName)
	return native, english
}

func dictLocaleInfo(tag string, lctype uint32) string {
	tagPtr, err := syscall.UTF16PtrFromString(tag)
	if err != nil || tag == "" {
		return ""
	}
	var buf [128]uint16
	n, _, _ := procDictGetLocaleInfoEx.Call(
		uintptr(unsafe.Pointer(tagPtr)), uintptr(lctype),
		uintptr(unsafe.Pointer(&buf[0])), uintptr(len(buf)))
	if n == 0 || n > uintptr(len(buf)) {
		return ""
	}
	return syscall.UTF16ToString(buf[:n])
}
