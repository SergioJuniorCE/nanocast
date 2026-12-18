package main

// Calendar source result shared by the Windows appointments / Outlook loader
// and the non-Windows stub.
type calendarResult struct {
	Events      []calendarEvent
	Source      string // "Windows appointments", "Outlook", or empty
	Notice      string // one-line status for the screen when no events are shown
	HasCalendar bool
}
