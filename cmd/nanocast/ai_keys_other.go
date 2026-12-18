//go:build !windows

package main

// AI key storage uses Windows DPAPI; other platforms keep no keys.
func dpapiProtect([]byte, string) ([]byte, bool) { return nil, false }
func dpapiUnprotect([]byte) ([]byte, bool)       { return nil, false }
