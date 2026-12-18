//go:build !windows

package main

import (
	"fmt"
	"time"
)

var snippetMonthNames = [...]string{"January", "February", "March", "April", "May", "June",
	"July", "August", "September", "October", "November", "December"}
var snippetWeekdayNames = [...]string{"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"}

func snippetDateName(st time.Time, locale, format string) string {
	switch format {
	case "MMMM":
		return snippetMonthNames[st.Month()-1]
	case "MMM":
		return snippetMonthNames[st.Month()-1][:3]
	case "dddd":
		return snippetWeekdayNames[st.Weekday()]
	case "ddd":
		return snippetWeekdayNames[st.Weekday()][:3]
	case "MMM d, yyyy":
		return fmt.Sprintf("%s %d, %d", snippetMonthNames[st.Month()-1][:3], st.Day(), st.Year())
	}
	return ""
}

func snippetTimeName(st time.Time, locale, format string, flags uint32) string {
	if format == "tt" {
		if st.Hour() < 12 {
			return "AM"
		}
		return "PM"
	}
	h := st.Hour() % 12
	if h == 0 {
		h = 12
	}
	ampm := "AM"
	if st.Hour() >= 12 {
		ampm = "PM"
	}
	return fmt.Sprintf("%d:%02d %s", h, st.Minute(), ampm)
}
