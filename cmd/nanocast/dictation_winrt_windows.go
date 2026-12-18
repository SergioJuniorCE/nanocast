//go:build windows

package main

import (
	"strings"
	"sync"
	"syscall"
	"unicode/utf16"
	"unsafe"
)

type dictGUID struct {
	Data1 uint32
	Data2 uint16
	Data3 uint16
	Data4 [8]byte
}

func dictGuid(s string) dictGUID {
	var g dictGUID
	hex := strings.ReplaceAll(s, "-", "")
	if len(hex) != 32 {
		return g
	}
	val := func(a, b int) uint64 {
		var v uint64
		for _, c := range hex[a:b] {
			v <<= 4
			switch {
			case c >= '0' && c <= '9':
				v |= uint64(c - '0')
			case c >= 'a' && c <= 'f':
				v |= uint64(c - 'a' + 10)
			case c >= 'A' && c <= 'F':
				v |= uint64(c - 'A' + 10)
			}
		}
		return v
	}
	g.Data1 = uint32(val(0, 8))
	g.Data2 = uint16(val(8, 12))
	g.Data3 = uint16(val(12, 16))
	for i := 0; i < 8; i++ {
		g.Data4[i] = byte(val(16+i*2, 18+i*2))
	}
	return g
}

const (
	dictSOK             = 0
	dictSFalse          = 1
	dictENoInterface    = 0x80004002
	dictCOINITMulti     = 1
	roInitMultithreaded = 1
)

var (
	dictCombase             = syscall.NewLazyDLL("combase.dll")
	procDictRoInitialize    = dictCombase.NewProc("RoInitialize")
	procDictRoUninitialize  = dictCombase.NewProc("RoUninitialize")
	procDictGetFactory      = dictCombase.NewProc("RoGetActivationFactory")
	procDictActivate        = dictCombase.NewProc("RoActivateInstance")
	procDictCreateString    = dictCombase.NewProc("WindowsCreateString")
	procDictDeleteString    = dictCombase.NewProc("WindowsDeleteString")
	procDictStringRawBuffer = dictCombase.NewProc("WindowsGetStringRawBuffer")

	dictIIDISpeechRecognizerStatics = dictGuid("87a35eac-a7dc-4b0b-bcc9-24f47c0b7ebf")
	dictIIDIUnknown                 = dictGuid("00000000-0000-0000-c000-000000000046")
	dictIIDIAsyncInfo               = dictGuid("00000036-0000-0000-c000-000000000046")
	dictIIDIClosable                = dictGuid("30d5a829-7fa4-4026-83bb-d75bae4ea99e")
	dictIIDIMarshal                 = dictGuid("00000003-0000-0000-c000-000000000046")
	dictIIDIAgileObject             = dictGuid("94ea2b94-e9cc-49e0-c0ff-ee64ca8f5b90")
	dictIIDINoMarshal               = dictGuid("ecc8691b-c1db-4dc0-855e-65f6c551af49")
)

func dictFailed(hr uintptr) bool { return int32(uint32(hr)) < 0 }

func dictNative(addr uintptr) unsafe.Pointer {
	return *(*unsafe.Pointer)(unsafe.Pointer(&addr))
}

//go:uintptrescapes
func dictCOMCall(obj uintptr, index int, args ...uintptr) uintptr {
	vtable := *(*uintptr)(dictNative(obj))
	fn := *(*uintptr)(dictNative(vtable + uintptr(index)*unsafe.Sizeof(uintptr(0))))
	callArgs := make([]uintptr, 1, len(args)+1)
	callArgs[0] = obj
	callArgs = append(callArgs, args...)
	hr, _, _ := syscall.SyscallN(fn, callArgs...)
	return hr
}

func dictCOMRelease(obj uintptr) {
	if obj != 0 {
		dictCOMCall(obj, 2)
	}
}

func dictCOMQI(obj uintptr, iid *dictGUID) uintptr {
	ptr, _ := dictCOMQIHR(obj, iid)
	return ptr
}

func dictCOMQIHR(obj uintptr, iid *dictGUID) (uintptr, uintptr) {
	if obj == 0 {
		return 0, dictENoInterface
	}
	var out uintptr
	hr := dictCOMCall(obj, 0, uintptr(unsafe.Pointer(iid)), uintptr(unsafe.Pointer(&out)))
	if dictFailed(hr) {
		return 0, hr
	}
	return out, 0
}

func dictRoInitialize() uintptr {
	hr, _, _ := procDictRoInitialize.Call(roInitMultithreaded)
	return hr
}

func dictRoUninitialize() {
	procDictRoUninitialize.Call()
}

func dictHString(s string) uintptr {
	if s == "" {
		return 0
	}
	units := utf16.Encode([]rune(s))
	var h uintptr
	hr, _, _ := procDictCreateString.Call(uintptr(unsafe.Pointer(&units[0])), uintptr(len(units)),
		uintptr(unsafe.Pointer(&h)))
	if dictFailed(hr) {
		return 0
	}
	return h
}

func dictDeleteHString(h uintptr) {
	if h != 0 {
		procDictDeleteString.Call(h)
	}
}

func dictHStringText(h uintptr) string {
	if h == 0 {
		return ""
	}
	var length uint32
	raw, _, _ := procDictStringRawBuffer.Call(h, uintptr(unsafe.Pointer(&length)))
	if raw == 0 || length == 0 {
		procDictDeleteString.Call(h)
		return ""
	}
	units := unsafe.Slice((*uint16)(dictNative(raw)), int(length))
	out := string(utf16.Decode(units))
	procDictDeleteString.Call(h)
	return out
}

func dictWithHString(s string, fn func(h uintptr)) {
	h := dictHString(s)
	defer dictDeleteHString(h)
	fn(h)
}

func dictActivationFactory(class string, iid *dictGUID) uintptr {
	factory, _ := dictActivationFactoryHR(class, iid)
	return factory
}

func dictActivationFactoryHR(class string, iid *dictGUID) (uintptr, uintptr) {
	var factory uintptr
	var result uintptr = 0x8007000E // E_OUTOFMEMORY when CreateString fails
	dictWithHString(class, func(h uintptr) {
		if h == 0 {
			return
		}
		hr, _, _ := procDictGetFactory.Call(h, uintptr(unsafe.Pointer(iid)), uintptr(unsafe.Pointer(&factory)))
		result = hr
		if dictFailed(hr) {
			factory = 0
		}
	})
	if dictFailed(result) {
		return 0, result
	}
	return factory, result
}

func dictActivateInstance(class string) uintptr {
	instance, _ := dictActivateInstanceHR(class)
	return instance
}

func dictActivateInstanceHR(class string) (uintptr, uintptr) {
	var instance uintptr
	var result uintptr = 0x8007000E
	dictWithHString(class, func(h uintptr) {
		if h == 0 {
			return
		}
		hr, _, _ := procDictActivate.Call(h, uintptr(unsafe.Pointer(&instance)))
		result = hr
		if dictFailed(hr) {
			instance = 0
		}
	})
	if dictFailed(result) {
		return 0, result
	}
	return instance, result
}

// A handler is a COM object with IUnknown and one Invoke method, used for the
// speech recognition events. Each object routes Invoke to its Go function and
// stays reachable until COM releases its last reference.
type dictCOMHandler struct {
	vtbl *[4]uintptr
	refs int32
	fn   func(a, b uintptr)
}

var (
	dictHandlerVtbl [4]uintptr
	dictHandlersMu  sync.Mutex
	dictHandlers    = map[uintptr]*dictCOMHandler{}
)

func init() {
	dictHandlerVtbl = [4]uintptr{
		syscall.NewCallback(func(this, riid, out uintptr) uintptr {
			iid := *(*dictGUID)(dictNative(riid))
			if iid == dictIIDIMarshal || iid == dictIIDIAgileObject || iid == dictIIDINoMarshal {
				*(*uintptr)(dictNative(out)) = 0
				return dictENoInterface
			}
			*(*uintptr)(dictNative(out)) = this
			dictHandlerRef(this, 1)
			return dictSOK
		}),
		syscall.NewCallback(func(this uintptr) uintptr { return uintptr(dictHandlerRef(this, 1)) }),
		syscall.NewCallback(func(this uintptr) uintptr { return uintptr(dictHandlerRef(this, -1)) }),
		syscall.NewCallback(func(this, a, b uintptr) uintptr {
			dictHandlersMu.Lock()
			h := dictHandlers[this]
			dictHandlersMu.Unlock()
			if h != nil {
				h.fn(a, b)
			}
			return dictSOK
		}),
	}
}

func dictHandlerRef(this uintptr, delta int32) int32 {
	dictHandlersMu.Lock()
	defer dictHandlersMu.Unlock()
	h := dictHandlers[this]
	if h == nil {
		return 0
	}
	h.refs += delta
	if h.refs <= 0 {
		delete(dictHandlers, this)
		return 0
	}
	return h.refs
}

func dictNewHandler(fn func(a, b uintptr)) uintptr {
	h := &dictCOMHandler{vtbl: &dictHandlerVtbl, refs: 1, fn: fn}
	p := uintptr(unsafe.Pointer(h))
	dictHandlersMu.Lock()
	dictHandlers[p] = h
	dictHandlersMu.Unlock()
	return p
}
