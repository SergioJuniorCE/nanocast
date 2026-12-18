//go:build !windows

package main

var (
	quicklinksEnglishMonths = [...]string{"January", "February", "March", "April", "May", "June",
		"July", "August", "September", "October", "November", "December"}
	quicklinksEnglishMonthsShort = [...]string{"Jan", "Feb", "Mar", "Apr", "May", "Jun",
		"Jul", "Aug", "Sep", "Oct", "Nov", "Dec"}
	// Index 1..7 matches Windows LOCALE_SDAYNAME1..7, which start at Monday.
	quicklinksEnglishDays      = [...]string{"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"}
	quicklinksEnglishDaysShort = [...]string{"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"}
)

func quicklinksLocaleName(weekday bool, index int, abbreviated bool) string {
	if weekday {
		if index < 1 || index > 7 {
			return ""
		}
		if abbreviated {
			return quicklinksEnglishDaysShort[index-1]
		}
		return quicklinksEnglishDays[index-1]
	}
	if index < 1 || index > 12 {
		return ""
	}
	if abbreviated {
		return quicklinksEnglishMonthsShort[index-1]
	}
	return quicklinksEnglishMonths[index-1]
}
