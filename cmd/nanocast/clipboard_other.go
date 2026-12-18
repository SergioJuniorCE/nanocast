//go:build !windows

package main

// Stubs for platforms without Windows DPAPI; clipboard persistence is
// unavailable there rather than stored in plain text.
func clipProtectData([]byte) ([]byte, bool)   { return nil, false }
func clipUnprotectData([]byte) ([]byte, bool) { return nil, false }
