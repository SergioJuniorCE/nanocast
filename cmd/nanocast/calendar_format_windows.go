//go:build windows

package main

import (
	"runtime"
	"strings"
	"syscall"
	"unicode/utf16"
	"unsafe"
)

var (
	calendarFormatKernel32      = syscall.NewLazyDLL("kernel32.dll")
	procCalendarGetDateFormatEx = calendarFormatKernel32.NewProc("GetDateFormatEx")
	procCalendarGetTimeFormatEx = calendarFormatKernel32.NewProc("GetTimeFormatEx")
)

type calendarSystemTime struct {
	Year         uint16
	Month        uint16
	DayOfWeek    uint16
	Day          uint16
	Hour         uint16
	Minute       uint16
	Second       uint16
	Milliseconds uint16
}

func calendarSystemTimeOf(c calendarCivil) calendarSystemTime {
	return calendarSystemTime{
		Year: uint16(c.Year), Month: uint16(c.Month), Day: uint16(c.Day),
		Hour: uint16(c.Hour), Minute: uint16(c.Minute), Second: uint16(c.Second),
	}
}

func calendarLocaleDateFormat(c calendarCivil, flags uint32, format string, ctx calendarContext) string {
	if s, ok := calendarWindowsDateFormat(c, flags, format, ctx.Locale); ok {
		return s
	}
	return calendarGoDateFormat(c, flags, format)
}

func calendarLocaleTimeFormat(c calendarCivil, flags uint32, format string, ctx calendarContext) string {
	if s, ok := calendarWindowsTimeFormat(c, flags, format, ctx.Locale); ok {
		return s
	}
	return calendarGoTimeFormat(c, flags, format)
}

func calendarUTF16Arg(s string) (*uint16, bool) {
	if s == "" {
		return nil, false
	}
	p, err := syscall.UTF16PtrFromString(s)
	if err != nil {
		return nil, false
	}
	return p, true
}

func calendarFormatCall(proc *syscall.LazyProc, flags uint32, st *calendarSystemTime, format, locale string) (string, bool) {
	var locP, fmtP *uint16
	var locOK, fmtOK bool
	locP, locOK = calendarUTF16Arg(locale)
	fmtP, fmtOK = calendarUTF16Arg(format)
	var locArg, fmtArg uintptr
	if locOK {
		locArg = uintptr(unsafe.Pointer(locP))
	}
	if fmtOK {
		fmtArg = uintptr(unsafe.Pointer(fmtP))
	}
	n, _, _ := proc.Call(locArg, uintptr(flags), uintptr(unsafe.Pointer(st)), fmtArg, 0, 0)
	if int32(n) <= 0 {
		return "", false
	}
	buf := make([]uint16, int(n))
	got, _, _ := proc.Call(locArg, uintptr(flags), uintptr(unsafe.Pointer(st)), fmtArg,
		uintptr(unsafe.Pointer(&buf[0])), uintptr(len(buf)))
	runtime.KeepAlive(locP)
	runtime.KeepAlive(fmtP)
	if int32(got) <= 0 {
		return "", false
	}
	count := int(got)
	if count > len(buf) {
		count = len(buf)
	}
	text := string(utf16.Decode(buf[:count]))
	text = strings.TrimRight(text, "\x00")
	text = strings.NewReplacer("\u202f", " ", "\u00a0", " ").Replace(text)
	return text, true
}

func calendarWindowsDateFormat(c calendarCivil, flags uint32, format, locale string) (string, bool) {
	st := calendarSystemTimeOf(c)
	return calendarFormatCall(procCalendarGetDateFormatEx, flags, &st, format, locale)
}

func calendarWindowsTimeFormat(c calendarCivil, flags uint32, format, locale string) (string, bool) {
	st := calendarSystemTimeOf(c)
	return calendarFormatCall(procCalendarGetTimeFormatEx, flags, &st, format, locale)
}
