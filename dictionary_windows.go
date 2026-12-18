//go:build windows

package main

import (
	"unsafe"

	"golang.org/x/sys/windows"
)

type mappedDictionary struct {
	file    windows.Handle
	mapping windows.Handle
	view    uintptr
	data    []byte
	dict    Dictionary
}

func dictPtrFromUintptr(p uintptr) unsafe.Pointer {
	return *(*unsafe.Pointer)(unsafe.Pointer(&p))
}

func (m *mappedDictionary) open(path string) bool {
	m.close()
	pathPtr, err := windows.UTF16PtrFromString(path)
	if err != nil {
		return false
	}
	file, err := windows.CreateFile(pathPtr, windows.GENERIC_READ,
		windows.FILE_SHARE_READ|windows.FILE_SHARE_DELETE, nil, windows.OPEN_EXISTING,
		windows.FILE_ATTRIBUTE_NORMAL|windows.FILE_FLAG_RANDOM_ACCESS, 0)
	if err != nil {
		return false
	}
	var info windows.ByHandleFileInformation
	if err := windows.GetFileInformationByHandle(file, &info); err != nil {
		_ = windows.CloseHandle(file)
		return false
	}
	size := uint64(info.FileSizeHigh)<<32 | uint64(info.FileSizeLow)
	if size == 0 || size > 0xFFFFFFFF {
		_ = windows.CloseHandle(file)
		return false
	}
	mapping, err := windows.CreateFileMapping(file, nil, windows.PAGE_READONLY, 0, 0, nil)
	if err != nil {
		_ = windows.CloseHandle(file)
		return false
	}
	view, err := windows.MapViewOfFile(mapping, windows.FILE_MAP_READ, 0, 0, 0)
	if err != nil {
		_ = windows.CloseHandle(mapping)
		_ = windows.CloseHandle(file)
		return false
	}
	data := unsafe.Slice((*byte)(dictPtrFromUintptr(view)), int(size))
	if !m.dict.openView(data) {
		_ = windows.UnmapViewOfFile(view)
		_ = windows.CloseHandle(mapping)
		_ = windows.CloseHandle(file)
		return false
	}
	m.file = file
	m.mapping = mapping
	m.view = view
	m.data = data
	return true
}

func (m *mappedDictionary) close() {
	if m.view != 0 {
		_ = windows.UnmapViewOfFile(m.view)
		m.view = 0
	}
	if m.mapping != 0 {
		_ = windows.CloseHandle(m.mapping)
		m.mapping = 0
	}
	if m.file != 0 && m.file != windows.InvalidHandle {
		_ = windows.CloseHandle(m.file)
	}
	m.file = 0
	m.data = nil
	m.dict.reset()
}

func (m *mappedDictionary) isOpen() bool {
	return m.dict.valid()
}

func (m *mappedDictionary) dictionary() *Dictionary {
	return &m.dict
}
