//go:build windows

package main

import "testing"

// TestWindowsTimeZones checks the real Windows dynamic time zone calls used
// by the calculator, both conversion directions and the home zone round trip.
func TestWindowsTimeZones(t *testing.T) {
	zones := platformTimeZones()
	tokyo := dateZoneRef{"Tokyo Standard Time", "Tokyo"}
	utc := dateEpochFromCivil(dateCivil{2026, 1, 15, 12, 0, 0})
	local, ok := zones.toLocal(utc, tokyo)
	if !ok || local.year != 2026 || local.month != 1 || local.day != 15 || local.hour != 21 || local.minute != 0 {
		t.Fatalf("Tokyo local = %+v, ok=%v", local, ok)
	}
	if off := zones.offsetSeconds(utc, tokyo); off != 9*3600 {
		t.Errorf("Tokyo offset = %d", off)
	}
	back, ok := zones.fromLocal(local, tokyo)
	if !ok || back != utc {
		t.Errorf("Tokyo roundtrip = %v, ok=%v, want %v", back, ok, utc)
	}
	home := zones.home()
	if home.key == "" {
		t.Fatal("home zone key is empty")
	}
	h, ok := zones.toLocal(utc, home)
	if !ok {
		t.Fatalf("home zone toLocal failed for %+v", home)
	}
	hb, ok := zones.fromLocal(h, home)
	if !ok || hb != utc {
		t.Errorf("home roundtrip = %v, ok=%v, want %v", hb, ok, utc)
	}
}
