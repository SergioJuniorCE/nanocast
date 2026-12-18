//go:build windows

package main

import "syscall"

var (
	memKernel32                 = syscall.NewLazyDLL("kernel32.dll")
	procMemGetCurrentProcess    = memKernel32.NewProc("GetCurrentProcess")
	procSetProcessWorkingSetSz  = memKernel32.NewProc("SetProcessWorkingSetSize")
)

// trimWorkingSet asks Windows to release unused physical pages from the
// process working set back to the system standby list while the launcher is
// hidden, matching standard Win32 background-tray behavior.
func trimWorkingSet() {
	h, _, _ := procMemGetCurrentProcess.Call()
	if h != 0 {
		const negOne = ^uintptr(0)
		procSetProcessWorkingSetSz.Call(h, negOne, negOne)
	}
}
