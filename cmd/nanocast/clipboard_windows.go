//go:build windows

package main

import (
	"math"
	"unsafe"

	"golang.org/x/sys/windows"
)

// DPAPI for the current Windows user, compatible with the C++ launcher's
// clipboard.bin and clips/*.bin files.
func clipProtectData(plain []byte) ([]byte, bool) {
	if uint64(len(plain)) > math.MaxUint32 {
		return nil, false
	}
	var in windows.DataBlob
	if len(plain) > 0 {
		in.Size = uint32(len(plain))
		in.Data = &plain[0]
	}
	desc, err := windows.UTF16PtrFromString("NanoCast clipboard")
	if err != nil {
		return nil, false
	}
	var out windows.DataBlob
	if err := windows.CryptProtectData(&in, desc, nil, 0, nil, windows.CRYPTPROTECT_UI_FORBIDDEN, &out); err != nil {
		return nil, false
	}
	if out.Data == nil {
		return []byte{}, true
	}
	res := make([]byte, out.Size)
	copy(res, unsafe.Slice(out.Data, out.Size))
	_, _ = windows.LocalFree(windows.Handle(unsafe.Pointer(out.Data)))
	return res, true
}

func clipUnprotectData(data []byte) ([]byte, bool) {
	if len(data) == 0 || uint64(len(data)) > math.MaxUint32 {
		return nil, false
	}
	in := windows.DataBlob{Size: uint32(len(data)), Data: &data[0]}
	var out windows.DataBlob
	if err := windows.CryptUnprotectData(&in, nil, nil, 0, nil, windows.CRYPTPROTECT_UI_FORBIDDEN, &out); err != nil {
		return nil, false
	}
	if out.Data == nil {
		return []byte{}, true
	}
	res := make([]byte, out.Size)
	copy(res, unsafe.Slice(out.Data, out.Size))
	clear(unsafe.Slice(out.Data, out.Size))
	_, _ = windows.LocalFree(windows.Handle(unsafe.Pointer(out.Data)))
	return res, true
}
