//go:build windows

package main

import (
	"syscall"
	"time"
	"unsafe"

	"golang.org/x/sys/windows"
)

type snippetSystemTime struct {
	Year, Month, DayOfWeek, Day, Hour, Minute, Second, Milliseconds uint16
}

func snippetToSystemTime(st time.Time) snippetSystemTime {
	return snippetSystemTime{
		Year:         uint16(st.Year()),
		Month:        uint16(st.Month()),
		DayOfWeek:    uint16(st.Weekday()),
		Day:          uint16(st.Day()),
		Hour:         uint16(st.Hour()),
		Minute:       uint16(st.Minute()),
		Second:       uint16(st.Second()),
		Milliseconds: uint16(st.Nanosecond() / 1e6),
	}
}

var (
	snippetKernel32        = windows.NewLazySystemDLL("kernel32.dll")
	snippetGetDateFormatEx = snippetKernel32.NewProc("GetDateFormatEx")
	snippetGetTimeFormatEx = snippetKernel32.NewProc("GetTimeFormatEx")
)

func snippetLocalePtr(locale string) *uint16 {
	if locale == "" {
		return nil
	}
	p, err := windows.UTF16PtrFromString(locale)
	if err != nil {
		return nil
	}
	return p
}

func snippetFormatPtr(format string) *uint16 {
	if format == "" {
		return nil
	}
	p, err := windows.UTF16PtrFromString(format)
	if err != nil {
		return nil
	}
	return p
}

func snippetDateName(st time.Time, locale, format string) string {
	sys := snippetToSystemTime(st)
	var buf [128]uint16
	n, _, _ := snippetGetDateFormatEx.Call(
		uintptr(unsafe.Pointer(snippetLocalePtr(locale))),
		0,
		uintptr(unsafe.Pointer(&sys)),
		uintptr(unsafe.Pointer(snippetFormatPtr(format))),
		uintptr(unsafe.Pointer(&buf[0])),
		uintptr(len(buf)),
		0,
	)
	if int32(n) <= 0 {
		return ""
	}
	return syscall.UTF16ToString(buf[:n-1])
}

func snippetTimeName(st time.Time, locale, format string, flags uint32) string {
	sys := snippetToSystemTime(st)
	var buf [128]uint16
	n, _, _ := snippetGetTimeFormatEx.Call(
		uintptr(unsafe.Pointer(snippetLocalePtr(locale))),
		uintptr(flags),
		uintptr(unsafe.Pointer(&sys)),
		uintptr(unsafe.Pointer(snippetFormatPtr(format))),
		uintptr(unsafe.Pointer(&buf[0])),
		uintptr(len(buf)),
	)
	if int32(n) <= 0 {
		return ""
	}
	return syscall.UTF16ToString(buf[:n-1])
}
