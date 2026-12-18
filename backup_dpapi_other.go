//go:build !windows

package main

// Non-Windows builds have no DPAPI; clipboard history blobs are unavailable,
// while every other backup slice still loads and saves.
func bkProtectData(plain []byte) ([]byte, bool)  { return nil, false }
func bkUnprotectData(data []byte) ([]byte, bool) { return nil, false }
