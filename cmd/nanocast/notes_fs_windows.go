//go:build windows

package main

import (
	"syscall"
	"unsafe"
)

var noteMoveFileExW = syscall.NewLazyDLL("kernel32.dll").NewProc("MoveFileExW")

// noteMoveFile moves a note file atomically, with the write-through flag the
// C++ notes repository used. When replace is false an existing destination
// makes the move fail rather than being overwritten.
func noteMoveFile(src, dst string, replace bool) error {
	from, err := syscall.UTF16PtrFromString(src)
	if err != nil {
		return err
	}
	to, err := syscall.UTF16PtrFromString(dst)
	if err != nil {
		return err
	}
	const (
		moveFileReplaceExisting = 0x1
		moveFileWriteThrough    = 0x8
	)
	flags := uint32(moveFileWriteThrough)
	if replace {
		flags |= moveFileReplaceExisting
	}
	r, _, callErr := noteMoveFileExW.Call(uintptr(unsafe.Pointer(from)), uintptr(unsafe.Pointer(to)), uintptr(flags))
	if r == 0 {
		return callErr
	}
	return nil
}
