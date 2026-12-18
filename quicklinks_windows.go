//go:build windows

package main

import (
	"syscall"
	"unsafe"
)

var (
	qlKernel32          = syscall.NewLazyDLL("kernel32.dll")
	qlProcGetLocaleInfo = qlKernel32.NewProc("GetLocaleInfoW")
)

const (
	qlLocaleUserDefault = 0x400
	qlLocaleSMonthName1 = 0x38
	qlLocaleSAbbrevMon1 = 0x44
	qlLocaleSDayName1   = 0x2A
	qlLocaleSAbbrevDay1 = 0x31
)

var (
	qlEnglishMonths = [...]string{"January", "February", "March", "April", "May", "June",
		"July", "August", "September", "October", "November", "December"}
	qlEnglishMonthsShort = [...]string{"Jan", "Feb", "Mar", "Apr", "May", "Jun",
		"Jul", "Aug", "Sep", "Oct", "Nov", "Dec"}
	// Index 1..7 maps to LOCALE_SDAYNAME1..7, which start at Monday.
	qlEnglishDays      = [...]string{"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"}
	qlEnglishDaysShort = [...]string{"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"}
)

func quicklinksLocaleName(weekday bool, index int, abbreviated bool) string {
	var constant uintptr
	var english string
	if weekday {
		if index < 1 || index > 7 {
			return ""
		}
		if abbreviated {
			constant = qlLocaleSAbbrevDay1 + uintptr(index-1)
			english = qlEnglishDaysShort[index-1]
		} else {
			constant = qlLocaleSDayName1 + uintptr(index-1)
			english = qlEnglishDays[index-1]
		}
	} else {
		if index < 1 || index > 12 {
			return ""
		}
		if abbreviated {
			constant = qlLocaleSAbbrevMon1 + uintptr(index-1)
			english = qlEnglishMonthsShort[index-1]
		} else {
			constant = qlLocaleSMonthName1 + uintptr(index-1)
			english = qlEnglishMonths[index-1]
		}
	}
	var buf [64]uint16
	n, _, _ := qlProcGetLocaleInfo.Call(qlLocaleUserDefault, constant, uintptr(unsafe.Pointer(&buf[0])), uintptr(len(buf)))
	if n == 0 {
		return english
	}
	return syscall.UTF16ToString(buf[:])
}
