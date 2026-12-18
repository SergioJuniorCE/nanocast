//go:build windows

package main

import (
	"testing"
	"unsafe"
)

func TestFileSearchBindingLayout(t *testing.T) {
	if unsafe.Sizeof(fileDBRow{}) != 5144 {
		t.Fatalf("fileDBRow size = %d, want 5144", unsafe.Sizeof(fileDBRow{}))
	}
	if unsafe.Sizeof(fileDBBinding{}) != 88 {
		t.Fatalf("fileDBBinding size = %d, want 88", unsafe.Sizeof(fileDBBinding{}))
	}
	// Check the offsets the bindings point at.
	var row fileDBRow
	if unsafe.Offsetof(row.Path) != 0 || unsafe.Offsetof(row.Name) != 4096 ||
		unsafe.Offsetof(row.PathLen) != 5120 || unsafe.Offsetof(row.NameLen) != 5128 ||
		unsafe.Offsetof(row.PathStatus) != 5136 || unsafe.Offsetof(row.NameStatus) != 5140 {
		t.Fatalf("fileDBRow offsets wrong")
	}
}
