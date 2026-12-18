//go:build windows

package main

import (
	"strings"
	"sync"
	"syscall"
	"time"
	"unsafe"
)

// dates_windows.go implements the Windows time zone database and locale
// date/time formatting used by the date calculator, mirroring C++ dates.h.

const (
	dateTimeZoneIDInvalid = 0xFFFFFFFF
	dateLongDateFlag      = 0x00000002
	dateTimeNoSecondsFlag = 0x00000002
)

type winSystemTime struct {
	Year, Month, DayOfWeek, Day, Hour, Minute, Second, Milliseconds uint16
}

type winDynamicTimeZoneInformation struct {
	Bias                        int32
	StandardName                [32]uint16
	StandardDate                winSystemTime
	StandardBias                int32
	DaylightName                [32]uint16
	DaylightDate                winSystemTime
	DaylightBias                int32
	TimeZoneKeyName             [128]uint16
	DynamicDaylightTimeDisabled byte
	_                           [3]byte
}

var (
	dateKernel32                        = syscall.NewLazyDLL("kernel32.dll")
	dateAdvapi32                        = syscall.NewLazyDLL("advapi32.dll")
	procDateGetDynamicTimeZoneInfo      = dateKernel32.NewProc("GetDynamicTimeZoneInformation")
	procDateEnumDynamicTimeZoneInfo     = dateAdvapi32.NewProc("EnumDynamicTimeZoneInformation")
	procDateSystemTimeToTzSpecificLocal = dateKernel32.NewProc("SystemTimeToTzSpecificLocalTimeEx")
	procDateTzSpecificLocalToSystemTime = dateKernel32.NewProc("TzSpecificLocalTimeToSystemTimeEx")
	procDateGetDateFormatEx             = dateKernel32.NewProc("GetDateFormatEx")
	procDateGetTimeFormatEx             = dateKernel32.NewProc("GetTimeFormatEx")
)

func dateKeyName(info *winDynamicTimeZoneInformation) string {
	return syscall.UTF16ToString(info.TimeZoneKeyName[:])
}

func dateSystemTimeOf(c dateCivil) winSystemTime {
	return winSystemTime{
		Year:   uint16(c.year),
		Month:  uint16(c.month),
		Day:    uint16(c.day),
		Hour:   uint16(c.hour),
		Minute: uint16(c.minute),
		Second: uint16(c.second),
	}
}

func dateCivilOfSystemTime(st winSystemTime) dateCivil {
	return dateCivil{
		year:   int(st.Year),
		month:  int(st.Month),
		day:    int(st.Day),
		hour:   int(st.Hour),
		minute: int(st.Minute),
		second: int(st.Second),
	}
}

type winTimeZones struct {
	mu    sync.Mutex
	cache []winDynamicTimeZoneInformation
}

var dateWinZones = &winTimeZones{}

func dateFindZoneInfo(key string) (winDynamicTimeZoneInformation, bool) {
	var local winDynamicTimeZoneInformation
	result, _, _ := procDateGetDynamicTimeZoneInfo.Call(uintptr(unsafe.Pointer(&local)))
	if uint32(result) != dateTimeZoneIDInvalid && strings.EqualFold(dateKeyName(&local), key) {
		return local, true
	}
	dateWinZones.mu.Lock()
	for i := range dateWinZones.cache {
		if strings.EqualFold(dateKeyName(&dateWinZones.cache[i]), key) {
			info := dateWinZones.cache[i]
			dateWinZones.mu.Unlock()
			return info, true
		}
	}
	dateWinZones.mu.Unlock()
	for i := uintptr(0); ; i++ {
		var candidate winDynamicTimeZoneInformation
		r, _, _ := procDateEnumDynamicTimeZoneInfo.Call(i, uintptr(unsafe.Pointer(&candidate)))
		if uint32(r) != 0 {
			return winDynamicTimeZoneInformation{}, false
		}
		if strings.EqualFold(dateKeyName(&candidate), key) {
			dateWinZones.mu.Lock()
			if len(dateWinZones.cache) >= 32 {
				dateWinZones.cache = dateWinZones.cache[1:]
			}
			dateWinZones.cache = append(dateWinZones.cache, candidate)
			dateWinZones.mu.Unlock()
			return candidate, true
		}
	}
}

func (z *winTimeZones) home() dateZoneRef {
	var info winDynamicTimeZoneInformation
	result, _, _ := procDateGetDynamicTimeZoneInfo.Call(uintptr(unsafe.Pointer(&info)))
	key := dateKeyName(&info)
	return dateHomeZoneFrom(uint32(result) != dateTimeZoneIDInvalid, key)
}

func dateLocalFixed(utcSeconds float64, offset int) (dateCivil, bool) {
	return dateCivilFromEpoch(float64(int64(utcSeconds)) + float64(offset))
}

func (z *winTimeZones) toLocal(utcSeconds float64, zone dateZoneRef) (dateCivil, bool) {
	if strings.EqualFold(zone.key, "UTC") {
		return dateCivilFromEpoch(floorDate(utcSeconds))
	}
	if offset, ok := datesParseCanonicalOffsetKey(zone.key); ok {
		return dateCivilFromEpoch(floorDate(utcSeconds) + float64(offset))
	}
	info, ok := dateFindZoneInfo(zone.key)
	if !ok {
		return dateCivil{}, false
	}
	utc, ok := dateCivilFromEpoch(floorDate(utcSeconds))
	if !ok || utc.year < 1601 || utc.year > 30827 {
		return dateCivil{}, false
	}
	us := dateSystemTimeOf(utc)
	var ls winSystemTime
	r, _, _ := procDateSystemTimeToTzSpecificLocal.Call(
		uintptr(unsafe.Pointer(&info)), uintptr(unsafe.Pointer(&us)), uintptr(unsafe.Pointer(&ls)))
	if r == 0 {
		return dateCivil{}, false
	}
	return dateCivilOfSystemTime(ls), true
}

func (z *winTimeZones) fromLocal(local dateCivil, zone dateZoneRef) (float64, bool) {
	date := dateYMD{local.year, local.month, local.day}
	if !dateValid(date) || local.hour < 0 || local.hour > 23 || local.minute < 0 || local.minute > 59 ||
		local.second < 0 || local.second > 59 {
		return 0, false
	}
	if strings.EqualFold(zone.key, "UTC") {
		return dateEpochFromCivil(local), true
	}
	if offset, ok := datesParseCanonicalOffsetKey(zone.key); ok {
		return dateEpochFromCivil(local) - float64(offset), true
	}
	info, ok := dateFindZoneInfo(zone.key)
	if !ok {
		return 0, false
	}
	if local.year < 1601 || local.year > 30827 {
		return 0, false
	}
	ls := dateSystemTimeOf(local)
	var us winSystemTime
	r, _, _ := procDateTzSpecificLocalToSystemTime.Call(
		uintptr(unsafe.Pointer(&info)), uintptr(unsafe.Pointer(&ls)), uintptr(unsafe.Pointer(&us)))
	if r == 0 {
		return 0, false
	}
	resolved := dateCivilOfSystemTime(us)
	utc := dateEpochFromCivil(resolved)
	// Reject a wall clock that falls in a spring-forward gap (it would silently move).
	back, ok := z.toLocal(utc, zone)
	if !ok || !back.equals(local) {
		return 0, false
	}
	return utc, true
}

func (z *winTimeZones) offsetSeconds(utcSeconds float64, zone dateZoneRef) int {
	if strings.EqualFold(zone.key, "UTC") {
		return 0
	}
	if offset, ok := datesParseCanonicalOffsetKey(zone.key); ok {
		return offset
	}
	local, ok := z.toLocal(utcSeconds, zone)
	if !ok {
		return 0
	}
	return int(dateEpochFromCivil(local) - floorDate(utcSeconds))
}

func floorDate(v float64) float64 {
	i := int64(v)
	if v < 0 && v != float64(i) {
		i--
	}
	return float64(i)
}

func platformTimeZones() dateTimeZones { return dateWinZones }

func defaultDateContext() dateContext {
	return dateContext{now: float64(time.Now().Unix()), zones: platformTimeZones()}
}

func datePlainSpaces(text string) string {
	return strings.NewReplacer("\u202f", " ", "\u00a0", " ").Replace(text)
}

func dateLocaleDateFormat(c dateCivil, flags uint32, format string, ctx dateContext) string {
	st := dateSystemTimeOf(c)
	var localePtr uintptr
	if ctx.locale != "" {
		if p, err := syscall.UTF16PtrFromString(ctx.locale); err == nil {
			localePtr = uintptr(unsafe.Pointer(p))
		}
	}
	var formatPtr uintptr
	if format != "" {
		if p, err := syscall.UTF16PtrFromString(format); err == nil {
			formatPtr = uintptr(unsafe.Pointer(p))
		}
	}
	n, _, _ := procDateGetDateFormatEx.Call(localePtr, uintptr(flags), uintptr(unsafe.Pointer(&st)),
		formatPtr, 0, 0, 0)
	if int32(n) <= 0 {
		return ""
	}
	buf := make([]uint16, int(n))
	r, _, _ := procDateGetDateFormatEx.Call(localePtr, uintptr(flags), uintptr(unsafe.Pointer(&st)),
		formatPtr, uintptr(unsafe.Pointer(&buf[0])), n, 0)
	if r == 0 {
		return ""
	}
	return datePlainSpaces(syscall.UTF16ToString(buf))
}

func dateLocaleTimeFormat(c dateCivil, flags uint32, format string, ctx dateContext) string {
	st := dateSystemTimeOf(c)
	var localePtr uintptr
	if ctx.locale != "" {
		if p, err := syscall.UTF16PtrFromString(ctx.locale); err == nil {
			localePtr = uintptr(unsafe.Pointer(p))
		}
	}
	var formatPtr uintptr
	if format != "" {
		if p, err := syscall.UTF16PtrFromString(format); err == nil {
			formatPtr = uintptr(unsafe.Pointer(p))
		}
	}
	n, _, _ := procDateGetTimeFormatEx.Call(localePtr, uintptr(flags), uintptr(unsafe.Pointer(&st)),
		formatPtr, 0, 0)
	if int32(n) <= 0 {
		return ""
	}
	buf := make([]uint16, int(n))
	r, _, _ := procDateGetTimeFormatEx.Call(localePtr, uintptr(flags), uintptr(unsafe.Pointer(&st)),
		formatPtr, uintptr(unsafe.Pointer(&buf[0])), n)
	if r == 0 {
		return ""
	}
	return datePlainSpaces(syscall.UTF16ToString(buf))
}

func dateLongDate(c dateCivil, ctx dateContext) string {
	return dateLocaleDateFormat(c, dateLongDateFlag, "", ctx)
}

func dateClockLocale(c dateCivil, withSeconds bool, ctx dateContext) string {
	flags := uint32(dateTimeNoSecondsFlag)
	if withSeconds {
		flags = 0
	}
	return dateLocaleTimeFormat(c, flags, "", ctx)
}

func dateWeekdayName(c dateCivil, ctx dateContext) string {
	return dateLocaleDateFormat(c, 0, "dddd", ctx)
}
