//go:build windows

package main

import (
	"math"
	"testing"
	"unsafe"
)

func TestCalendarWindowsLayouts(t *testing.T) {
	if unsafe.Sizeof(calendarSystemTime{}) != 16 {
		t.Fatalf("SYSTEMTIME size = %d", unsafe.Sizeof(calendarSystemTime{}))
	}
	if unsafe.Sizeof(calVariant{}) != 24 {
		t.Fatalf("VARIANT size = %d", unsafe.Sizeof(calVariant{}))
	}
	if unsafe.Offsetof(calVariant{}.val) != 8 {
		t.Fatalf("VARIANT value offset = %d", unsafe.Offsetof(calVariant{}.val))
	}
	if unsafe.Sizeof(calDispParams{}) != 24 {
		t.Fatalf("DISPPARAMS size = %d", unsafe.Sizeof(calDispParams{}))
	}
}

func TestCalOleDateToCivil(t *testing.T) {
	c, ok := calOleDateToCivil(25569)
	if !ok || c.Year != 1970 || c.Month != 1 || c.Day != 1 || c.Hour != 0 || c.Minute != 0 || c.Second != 0 {
		t.Fatalf("25569 -> %+v ok=%v", c, ok)
	}
	c, ok = calOleDateToCivil(25569.5)
	if !ok || c.Year != 1970 || c.Month != 1 || c.Day != 1 || c.Hour != 12 {
		t.Fatalf("25569.5 -> %+v ok=%v", c, ok)
	}
	days := calendarDaysFromCivil(2026, 12, 14) - calendarDaysFromCivil(1899, 12, 30)
	c, ok = calOleDateToCivil(float64(days) + 9.0/24.0)
	if !ok || c.Year != 2026 || c.Month != 12 || c.Day != 14 || c.Hour != 9 {
		t.Fatalf("2026-12-14 09:00 -> %+v ok=%v", c, ok)
	}
	if _, ok := calOleDateToCivil(math.Inf(1)); ok {
		t.Error("inf should fail")
	}
}
