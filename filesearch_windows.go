//go:build windows

package main

import (
	"runtime"
	"strings"
	"syscall"
	"unicode/utf16"
	"unsafe"
)

var (
	fileOle32                           = syscall.NewLazyDLL("ole32.dll")
	procFileCoInitializeEx              = fileOle32.NewProc("CoInitializeEx")
	procFileCoUninitialize              = fileOle32.NewProc("CoUninitialize")
	procFileCoCreateInstance            = fileOle32.NewProc("CoCreateInstance")
	procFileCoTaskMemFree               = fileOle32.NewProc("CoTaskMemFree")
	procFileCoFreeUnusedLibrariesEx     = fileOle32.NewProc("CoFreeUnusedLibrariesEx")
)

var (
	clsidWindowsSearchCollator = comGUID{0x9e175b8b, 0xf52a, 0x11d8, [8]byte{0xb9, 0xa5, 0x50, 0x50, 0x54, 0x50, 0x30, 0x30}}
	iidFileIDBInitialize       = comGUID{0x0c733a8b, 0x2a1c, 0x11ce, [8]byte{0xad, 0xe5, 0x00, 0xaa, 0x00, 0x44, 0x77, 0x3d}}
	iidFileIDBCreateSession    = comGUID{0x0c733a5d, 0x2a1c, 0x11ce, [8]byte{0xad, 0xe5, 0x00, 0xaa, 0x00, 0x44, 0x77, 0x3d}}
	iidFileIDBCreateCommand    = comGUID{0x0c733a1d, 0x2a1c, 0x11ce, [8]byte{0xad, 0xe5, 0x00, 0xaa, 0x00, 0x44, 0x77, 0x3d}}
	iidFileICommandText        = comGUID{0x0c733a27, 0x2a1c, 0x11ce, [8]byte{0xad, 0xe5, 0x00, 0xaa, 0x00, 0x44, 0x77, 0x3d}}
	iidFileIRowset             = comGUID{0x0c733a7c, 0x2a1c, 0x11ce, [8]byte{0xad, 0xe5, 0x00, 0xaa, 0x00, 0x44, 0x77, 0x3d}}
	iidFileIAccessor           = comGUID{0x0c733a8c, 0x2a1c, 0x11ce, [8]byte{0xad, 0xe5, 0x00, 0xaa, 0x00, 0x44, 0x77, 0x3d}}
	dbguidFileDefault          = comGUID{0xc8b521fb, 0x5cf3, 0x11ce, [8]byte{0xad, 0xe5, 0x00, 0xaa, 0x00, 0x44, 0x77, 0x3d}}
)

// fileDBBinding matches the 64-bit layout of DBBINDING in oledb.h. The fields
// typed DBBYTEOFFSET/DBORDINAL/DBLENGTH are 8 bytes on Windows x64.
type fileDBBinding struct {
	IOrdinal   uint64
	ObValue    uint64
	ObLength   uint64
	ObStatus   uint64
	PTypeInfo  uintptr
	PObject    uintptr
	PBindExt   uintptr
	DwPart     uint32
	DwMemOwner uint32
	EParamIO   uint32
	_          uint32
	CbMaxLen   uint64
	DwFlags    uint32
	WType      uint16
	BPrecision uint8
	BScale     uint8
}

type fileDBRow struct {
	Path       [2048]uint16
	Name       [512]uint16
	PathLen    uint64
	NameLen    uint64
	PathStatus uint32
	NameStatus uint32
}

func fileHRFailed(r uintptr) bool { return int32(uint32(r)) < 0 }

func fileColumnText(buf []uint16, lengthBytes uint64, capacity int) string {
	chars := int(lengthBytes / 2)
	if chars >= capacity {
		chars = capacity - 1
	}
	if chars <= 0 {
		return ""
	}
	if chars > len(buf) {
		chars = len(buf)
	}
	n := 0
	for n < chars && buf[n] != 0 {
		n++
	}
	return string(utf16.Decode(buf[:n]))
}

// queryFileIndex runs one Windows Search query on the calling goroutine, which
// is pinned to an OS thread for the lifetime of its COM apartment. Every OLE DB
// object is released before returning.
func queryFileIndex(userQuery, profile string, limit int) fileQueryResult {
	var result fileQueryResult
	sql := buildFileQuery(userQuery, profile)
	if sql == "" {
		return result
	}
	if limit <= 0 || limit > fileSearchMaxResults {
		limit = fileSearchMaxResults
	}
	sql16, err := syscall.UTF16PtrFromString(sql)
	if err != nil {
		return result
	}

	runtime.LockOSThread()
	defer runtime.UnlockOSThread()
	const coinitApartmentThreaded = 0x2
	hr, _, _ := procFileCoInitializeEx.Call(0, coinitApartmentThreaded)
	if fileHRFailed(hr) {
		return result
	}
	defer procFileCoUninitialize.Call()
	defer procFileCoFreeUnusedLibrariesEx.Call(0, 0)

	var init uintptr
	hr, _, _ = procFileCoCreateInstance.Call(
		uintptr(unsafe.Pointer(&clsidWindowsSearchCollator)), 0, 1,
		uintptr(unsafe.Pointer(&iidFileIDBInitialize)), uintptr(unsafe.Pointer(&init)),
	)
	if fileHRFailed(hr) || init == 0 {
		return result
	}
	defer comRelease(init)

	initialized := false
	defer func() {
		if initialized {
			comCall(init, 4) // IDBInitialize::Uninitialize
		}
	}()
	if fileHRFailed(comCall(init, 3)) { // Initialize
		return result
	}
	initialized = true

	var session, create, command, rowset, accessor uintptr
	hr = comCall(init, 0, uintptr(unsafe.Pointer(&iidFileIDBCreateSession)), uintptr(unsafe.Pointer(&session)))
	if fileHRFailed(hr) || session == 0 {
		return result
	}
	defer comRelease(session)
	hr = comCall(session, 3, 0, uintptr(unsafe.Pointer(&iidFileIDBCreateCommand)), uintptr(unsafe.Pointer(&create)))
	if fileHRFailed(hr) || create == 0 {
		return result
	}
	defer comRelease(create)
	hr = comCall(create, 3, 0, uintptr(unsafe.Pointer(&iidFileICommandText)), uintptr(unsafe.Pointer(&command)))
	if fileHRFailed(hr) || command == 0 {
		return result
	}
	defer comRelease(command)
	hr = comCall(command, 7, uintptr(unsafe.Pointer(&dbguidFileDefault)), uintptr(unsafe.Pointer(sql16)))
	runtime.KeepAlive(sql16)
	if fileHRFailed(hr) {
		return result
	}
	hr = comCall(command, 4, 0, uintptr(unsafe.Pointer(&iidFileIRowset)), 0, 0, uintptr(unsafe.Pointer(&rowset)))
	if fileHRFailed(hr) || rowset == 0 {
		return result
	}
	defer comRelease(rowset)
	hr = comCall(rowset, 0, uintptr(unsafe.Pointer(&iidFileIAccessor)), uintptr(unsafe.Pointer(&accessor)))
	if fileHRFailed(hr) || accessor == 0 {
		return result
	}
	var hAccessor uint64
	defer func() {
		if hAccessor != 0 {
			comCall(accessor, 6, uintptr(hAccessor), 0) // ReleaseAccessor
		}
	}()
	defer comRelease(accessor)

	var bindings [2]fileDBBinding
	var zero fileDBRow
	for i := range bindings {
		b := &bindings[i]
		b.IOrdinal = uint64(i + 1)
		if i == 0 {
			b.ObValue = uint64(unsafe.Offsetof(zero.Path))
			b.ObLength = uint64(unsafe.Offsetof(zero.PathLen))
			b.ObStatus = uint64(unsafe.Offsetof(zero.PathStatus))
			b.CbMaxLen = uint64(unsafe.Sizeof(zero.Path))
		} else {
			b.ObValue = uint64(unsafe.Offsetof(zero.Name))
			b.ObLength = uint64(unsafe.Offsetof(zero.NameLen))
			b.ObStatus = uint64(unsafe.Offsetof(zero.NameStatus))
			b.CbMaxLen = uint64(unsafe.Sizeof(zero.Name))
		}
		b.DwPart = 1 | 2 | 4 // DBPART_VALUE | DBPART_LENGTH | DBPART_STATUS
		b.DwMemOwner = 0     // DBMEMOWNER_CLIENTOWNED
		b.EParamIO = 0       // DBPARAMIO_NOTPARAM
		b.WType = 130        // DBTYPE_WSTR
	}
	hr = comCall(accessor, 4, 2 /* DBACCESSOR_ROWDATA */, 2,
		uintptr(unsafe.Pointer(&bindings[0])), unsafe.Sizeof(fileDBRow{}),
		uintptr(unsafe.Pointer(&hAccessor)), 0)
	if fileHRFailed(hr) || hAccessor == 0 {
		return result
	}
	result.OK = true

	var obtained uint64
	var rows uintptr
	hr = comCall(rowset, 5, 0, 0, uintptr(limit), uintptr(unsafe.Pointer(&obtained)), uintptr(unsafe.Pointer(&rows)))
	if fileHRFailed(hr) || rows == 0 {
		return result
	}
	defer procFileCoTaskMemFree.Call(rows)
	hrows := unsafe.Slice((*uintptr)(nativePtr(rows)), int(obtained))
	defer comCall(rowset, 6, uintptr(obtained), rows, 0, 0, 0) // ReleaseRows

	for i := uint64(0); i < obtained && len(result.Hits) < limit; i++ {
		var row fileDBRow
		if fileHRFailed(comCall(rowset, 4, hrows[i], uintptr(hAccessor), uintptr(unsafe.Pointer(&row)))) {
			continue
		}
		if row.PathStatus != 0 || row.NameStatus != 0 {
			continue
		}
		// shortcut: indexed paths over 2047 characters are cut off, use DBTYPE_BYREF if long paths matter.
		var hit fileHit
		hit.Path = fileColumnText(row.Path[:], row.PathLen, len(row.Path))
		hit.Name = fileColumnText(row.Name[:], row.NameLen, len(row.Name))
		if hit.Path == "" {
			continue
		}
		if hit.Name == "" {
			if sep := strings.LastIndexAny(hit.Path, `\/`); sep >= 0 {
				hit.Name = hit.Path[sep+1:]
			} else {
				hit.Name = hit.Path
			}
		}
		hit.Parent = abbreviateHome(parentFolder(hit.Path), profile)
		result.Hits = append(result.Hits, hit)
	}
	return result
}
