//go:build !windows

package main

func calendarLocaleDateFormat(c calendarCivil, flags uint32, format string, ctx calendarContext) string {
	return calendarGoDateFormat(c, flags, format)
}

func calendarLocaleTimeFormat(c calendarCivil, flags uint32, format string, ctx calendarContext) string {
	return calendarGoTimeFormat(c, flags, format)
}
