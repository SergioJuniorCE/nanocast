//go:build windows

package main

import (
	"unsafe"

	"golang.org/x/sys/windows"
)

func bkProtectData(plain []byte) ([]byte, bool) {
	if len(plain) > 0xffffffff {
		return nil, false
	}
	var in windows.DataBlob
	if len(plain) > 0 {
		in.Size = uint32(len(plain))
		in.Data = &plain[0]
	}
	desc, _ := windows.UTF16PtrFromString("NanoCast clipboard")
	var out windows.DataBlob
	if err := windows.CryptProtectData(&in, desc, nil, 0, nil, 1, &out); err != nil {
		return nil, false
	}
	defer windows.LocalFree(windows.Handle(uintptr(unsafe.Pointer(out.Data))))
	if out.Size == 0 || out.Data == nil {
		return []byte{}, true
	}
	return append([]byte(nil), unsafe.Slice(out.Data, out.Size)...), true
}

func bkUnprotectData(data []byte) ([]byte, bool) {
	if len(data) == 0 || len(data) > 0xffffffff {
		return nil, false
	}
	in := windows.DataBlob{Size: uint32(len(data)), Data: &data[0]}
	var out windows.DataBlob
	if err := windows.CryptUnprotectData(&in, nil, nil, 0, nil, 1, &out); err != nil {
		return nil, false
	}
	defer windows.LocalFree(windows.Handle(uintptr(unsafe.Pointer(out.Data))))
	if out.Size == 0 || out.Data == nil {
		return []byte{}, true
	}
	return append([]byte(nil), unsafe.Slice(out.Data, out.Size)...), true
}
