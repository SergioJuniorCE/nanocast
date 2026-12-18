//go:build windows

package main

import (
	"syscall"
	"unsafe"
)

var (
	speechPackKernel32     = syscall.NewLazyDLL("kernel32.dll")
	speechPackShell32      = syscall.NewLazyDLL("shell32.dll")
	procSpeechGetSysDir    = speechPackKernel32.NewProc("GetSystemDirectoryW")
	procSpeechShellExecExW = speechPackShell32.NewProc("ShellExecuteExW")
	procSpeechWaitObject   = speechPackKernel32.NewProc("WaitForSingleObject")
	procSpeechGetExitCode  = speechPackKernel32.NewProc("GetExitCodeProcess")
	procSpeechCloseHandle  = speechPackKernel32.NewProc("CloseHandle")
)

type speechShellExecuteInfo struct {
	cbSize       uint32
	fMask        uint32
	hwnd         uintptr
	lpVerb       *uint16
	lpFile       *uint16
	lpParameters *uint16
	lpDirectory  *uint16
	nShow        int32
	hInstApp     uintptr
	lpIDList     uintptr
	lpClass      *uint16
	hkeyClass    uintptr
	dwHotKey     uint32
	_            uint32
	hIconMonitor uintptr
	hProcess     uintptr
}

func (in *speechPackInstallation) start(owner uintptr, locale string) uint32 {
	capability := dictationSpeechCapability(locale)
	if capability == "" || in.process != 0 {
		return 87 // ERROR_INVALID_PARAMETER
	}
	var systemBuf [260]uint16
	length, _, _ := procSpeechGetSysDir.Call(uintptr(unsafe.Pointer(&systemBuf[0])), uintptr(len(systemBuf)))
	if length == 0 || length >= uintptr(len(systemBuf)) {
		return 3 // ERROR_PATH_NOT_FOUND
	}
	system := syscall.UTF16ToString(systemBuf[:length])
	exe, _ := syscall.UTF16PtrFromString(system + `\dism.exe`)
	args, _ := syscall.UTF16PtrFromString("/Online /Quiet /NoRestart /Add-Capability /CapabilityName:" + capability)
	verb, _ := syscall.UTF16PtrFromString("runas")
	dir, _ := syscall.UTF16PtrFromString(system)
	request := speechShellExecuteInfo{
		cbSize:       uint32(unsafe.Sizeof(speechShellExecuteInfo{})),
		fMask:        0x00000040 | 0x00000400 | 0x00000100, // NOCLOSEPROCESS | FLAG_NO_UI | NOASYNC
		hwnd:         owner,
		lpVerb:       verb,
		lpFile:       exe,
		lpParameters: args,
		lpDirectory:  dir,
		nShow:        0, // SW_HIDE
	}
	r, _, err := procSpeechShellExecExW.Call(uintptr(unsafe.Pointer(&request)))
	if r == 0 {
		if errno, ok := err.(syscall.Errno); ok && errno != 0 {
			return uint32(errno)
		}
		return 0
	}
	if request.hProcess == 0 {
		return 6 // ERROR_INVALID_HANDLE
	}
	in.process = request.hProcess
	in.tag = locale
	in.result = 0
	return 0
}

func (in *speechPackInstallation) poll() bool {
	if in.process == 0 {
		return false
	}
	wait, _, _ := procSpeechWaitObject.Call(in.process, 0)
	if wait == 0x102 { // WAIT_TIMEOUT
		return false
	}
	var result uint32
	ok, _, _ := procSpeechGetExitCode.Call(in.process, uintptr(unsafe.Pointer(&result)))
	if ok == 0 {
		result = 1
	}
	in.result = result
	if result == 0 {
		in.installed = append(in.installed, in.tag)
	}
	procSpeechCloseHandle.Call(in.process)
	in.process = 0
	return true
}

func speechPacksAvailable() ([]string, bool) {
	ro := dictRoInitialize()
	if ro == dictSOK || ro == dictSFalse {
		defer dictRoUninitialize()
	}
	factory := dictActivationFactory("Windows.Media.SpeechRecognition.SpeechRecognizer", &dictIIDISpeechRecognizerStatics)
	if factory == 0 {
		return nil, false
	}
	defer dictCOMRelease(factory)
	var languages uintptr
	if dictFailed(dictCOMCall(factory, 7, uintptr(unsafe.Pointer(&languages)))) || languages == 0 {
		return nil, false
	}
	defer dictCOMRelease(languages)
	var count uint32
	if dictFailed(dictCOMCall(languages, 7, uintptr(unsafe.Pointer(&count)))) {
		return nil, false
	}
	tags := make([]string, 0, count)
	for i := uint32(0); i < count; i++ {
		var language uintptr
		if dictFailed(dictCOMCall(languages, 6, uintptr(i), uintptr(unsafe.Pointer(&language)))) || language == 0 {
			return nil, false
		}
		var tag uintptr
		hr := dictCOMCall(language, 6, uintptr(unsafe.Pointer(&tag)))
		dictCOMRelease(language)
		if dictFailed(hr) {
			return nil, false
		}
		tags = append(tags, dictHStringText(tag))
	}
	return tags, true
}
