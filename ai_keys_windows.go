//go:build windows

package main

import (
	"unsafe"

	"golang.org/x/sys/windows"
)

const cryptProtectUIFORBIDDEN = 0x1

func dpapiBlob(data []byte) windows.DataBlob {
	if len(data) == 0 {
		return windows.DataBlob{}
	}
	return windows.DataBlob{Size: uint32(len(data)), Data: &data[0]}
}

func dpapiProtect(data []byte, description string) ([]byte, bool) {
	desc, err := windows.UTF16PtrFromString(description)
	if err != nil {
		return nil, false
	}
	in := dpapiBlob(data)
	var out windows.DataBlob
	if err := windows.CryptProtectData(&in, desc, nil, 0, nil, cryptProtectUIFORBIDDEN, &out); err != nil {
		return nil, false
	}
	defer windows.LocalFree(windows.Handle(unsafe.Pointer(out.Data)))
	if out.Data == nil || out.Size == 0 {
		return nil, false
	}
	blob := unsafe.Slice(out.Data, out.Size)
	result := append([]byte(nil), blob...)
	return result, true
}

func dpapiUnprotect(blob []byte) ([]byte, bool) {
	in := dpapiBlob(blob)
	var out windows.DataBlob
	if err := windows.CryptUnprotectData(&in, nil, nil, 0, nil, cryptProtectUIFORBIDDEN, &out); err != nil {
		return nil, false
	}
	defer windows.LocalFree(windows.Handle(unsafe.Pointer(out.Data)))
	if out.Data == nil || out.Size == 0 {
		return nil, false
	}
	result := append([]byte(nil), unsafe.Slice(out.Data, out.Size)...)
	return result, true
}
