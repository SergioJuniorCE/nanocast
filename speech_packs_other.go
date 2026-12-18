//go:build !windows

package main

func (in *speechPackInstallation) start(owner uintptr, locale string) uint32 {
	return 120 // ERROR_CALL_NOT_IMPLEMENTED
}

func (in *speechPackInstallation) poll() bool { return false }

func speechPacksAvailable() ([]string, bool) { return nil, false }
