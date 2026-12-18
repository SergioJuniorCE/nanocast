//go:build !windows

package main

func loadCalendarPlatform(nowUtc float64, spanDays int) calendarResult {
	return calendarResult{
		Notice: "No calendar available. Add a calendar account in Windows Settings or install Outlook.",
	}
}
