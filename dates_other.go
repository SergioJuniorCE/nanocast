//go:build !windows

package main

import (
	"fmt"
	"strings"
	"time"
)

// dates_other.go provides a minimal fallback for non-Windows builds; the
// real time zone database and locale formatting are in dates_windows.go.

type otherTimeZones struct{}

var dateOtherZones = otherTimeZones{}

func (otherTimeZones) home() dateZoneRef { return dateZoneRef{"UTC", "UTC"} }

func (otherTimeZones) toLocal(utcSeconds float64, zone dateZoneRef) (dateCivil, bool) {
	if strings.EqualFold(zone.key, "UTC") {
		return dateCivilFromEpoch(floorDateOther(utcSeconds))
	}
	if offset, ok := datesParseCanonicalOffsetKey(zone.key); ok {
		return dateCivilFromEpoch(floorDateOther(utcSeconds) + float64(offset))
	}
	return dateCivil{}, false
}

func (otherTimeZones) fromLocal(local dateCivil, zone dateZoneRef) (float64, bool) {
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
	return 0, false
}

func (otherTimeZones) offsetSeconds(utcSeconds float64, zone dateZoneRef) int {
	if strings.EqualFold(zone.key, "UTC") {
		return 0
	}
	if offset, ok := datesParseCanonicalOffsetKey(zone.key); ok {
		return offset
	}
	return 0
}

func floorDateOther(v float64) float64 {
	i := int64(v)
	if v < 0 && v != float64(i) {
		i--
	}
	return float64(i)
}

func platformTimeZones() dateTimeZones { return dateOtherZones }

func defaultDateContext() dateContext {
	return dateContext{now: float64(time.Now().Unix()), zones: platformTimeZones()}
}

var dateMonthNames = [...]string{
	"January", "February", "March", "April", "May", "June",
	"July", "August", "September", "October", "November", "December",
}

var dateWeekdayNames = [...]string{"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"}

func dateWeekdayIndex(d dateYMD) int { return dateWeekday(d) - 1 }

func dateLocaleDateFormat(c dateCivil, flags uint32, format string, ctx dateContext) string {
	d := dateOfCivil(c)
	month := ""
	if c.month >= 1 && c.month <= 12 {
		month = dateMonthNames[c.month-1]
	}
	weekday := dateWeekdayNames[dateWeekdayIndex(d)]
	switch format {
	case "":
		return fmt.Sprintf("%s, %s %d, %04d", weekday, month, c.day, c.year)
	case "dddd":
		return weekday
	case "ddd, d MMM":
		return fmt.Sprintf("%s, %d %s", dateWeekdayNames[dateWeekdayIndex(d)][:3], c.day, shortMonth(c.month))
	case "ddd, d MMM yyyy":
		return fmt.Sprintf("%s, %d %s %04d", dateWeekdayNames[dateWeekdayIndex(d)][:3], c.day, shortMonth(c.month), c.year)
	}
	return dateIsoDate(d)
}

func shortMonth(m int) string {
	if m >= 1 && m <= 12 {
		return dateMonthNames[m-1][:3]
	}
	return ""
}

func dateLocaleTimeFormat(c dateCivil, flags uint32, format string, ctx dateContext) string {
	hour := c.hour % 12
	if hour == 0 {
		hour = 12
	}
	meridiem := "AM"
	if c.hour >= 12 {
		meridiem = "PM"
	}
	if flags&dateTimeNoSecondsFlag != 0 {
		return fmt.Sprintf("%d:%02d %s", hour, c.minute, meridiem)
	}
	return fmt.Sprintf("%d:%02d:%02d %s", hour, c.minute, c.second, meridiem)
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

const (
	dateLongDateFlag      = 0x00000002
	dateTimeNoSecondsFlag = 0x00000002
)
