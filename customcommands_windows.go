//go:build windows

package main

import (
	"fmt"
	"syscall"
	"time"
	"unsafe"
)

var (
	ccKernel32         = syscall.NewLazyDLL("kernel32.dll")
	ccProcPeekNamed    = ccKernel32.NewProc("PeekNamedPipe")
	ccProcMultiByteToW = ccKernel32.NewProc("MultiByteToWideChar")
)

// customcommandsDecodeLegacy decodes non-UTF-8 bytes with the OEM or ANSI code
// page, as NanoCast did.
func customcommandsDecodeLegacy(raw []byte) string {
	if len(raw) == 0 {
		return ""
	}
	for _, cp := range []uintptr{1 /*CP_OEMCP*/, 0 /*CP_ACP*/} {
		n, _, _ := ccProcMultiByteToW.Call(cp, 0, uintptr(unsafe.Pointer(&raw[0])), uintptr(len(raw)), 0, 0)
		if n == 0 {
			continue
		}
		buf := make([]uint16, n)
		r, _, _ := ccProcMultiByteToW.Call(cp, 0, uintptr(unsafe.Pointer(&raw[0])), uintptr(len(raw)),
			uintptr(unsafe.Pointer(&buf[0])), n)
		if r != 0 {
			return syscall.UTF16ToString(buf)
		}
	}
	return ""
}

func customcommandsRunBackground(commandLine, workingDir string) error {
	if commandLine == "" {
		return nil
	}
	cmd, err := syscall.UTF16PtrFromString(commandLine)
	if err != nil {
		return err
	}
	var dirPtr *uint16
	if workingDir != "" {
		dirPtr, _ = syscall.UTF16PtrFromString(workingDir)
	}
	si := syscall.StartupInfo{Cb: uint32(unsafe.Sizeof(syscall.StartupInfo{}))}
	var pi syscall.ProcessInformation
	if err := syscall.CreateProcess(nil, cmd, nil, nil, false, 0x08000000 /*CREATE_NO_WINDOW*/, nil, dirPtr, &si, &pi); err != nil {
		return err
	}
	syscall.CloseHandle(pi.Thread)
	syscall.CloseHandle(pi.Process)
	return nil
}

func customcommandsCaptureOutput(commandLine, workingDir string, maxBytes int, timeoutMs uint32) (out customcommandsOutputResult) {
	if commandLine == "" {
		out.errText = "The command is empty."
		return
	}
	sa := syscall.SecurityAttributes{Length: uint32(unsafe.Sizeof(syscall.SecurityAttributes{})), InheritHandle: 1}
	var readH, writeH syscall.Handle
	if err := syscall.CreatePipe(&readH, &writeH, &sa, 0); err != nil {
		out.errText = "Could not create a pipe for the script output."
		return
	}
	_ = syscall.SetHandleInformation(readH, syscall.HANDLE_FLAG_INHERIT, 0)
	nul, _ := syscall.Open("NUL", syscall.O_RDONLY, 0)
	si := syscall.StartupInfo{
		Cb:         uint32(unsafe.Sizeof(syscall.StartupInfo{})),
		Flags:      0x100 | 0x1, // STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW
		ShowWindow: 0,           // SW_HIDE
		StdInput:   nul,
		StdOutput:  writeH,
		StdErr:     writeH,
	}
	cmd, _ := syscall.UTF16PtrFromString(commandLine)
	var dirPtr *uint16
	if workingDir != "" {
		dirPtr, _ = syscall.UTF16PtrFromString(workingDir)
	}
	var pi syscall.ProcessInformation
	createErr := syscall.CreateProcess(nil, cmd, nil, nil, true, 0x08000000 /*CREATE_NO_WINDOW*/, nil, dirPtr, &si, &pi)
	syscall.CloseHandle(writeH)
	if nul != 0 {
		syscall.CloseHandle(nul)
	}
	if createErr != nil {
		syscall.CloseHandle(readH)
		code := uintptr(0)
		if errno, ok := createErr.(syscall.Errno); ok {
			code = uintptr(errno)
		}
		out.errText = fmt.Sprintf("Could not run the command (error %d).", code)
		return
	}
	out.started = true
	syscall.CloseHandle(pi.Thread)
	defer syscall.CloseHandle(pi.Process)
	defer syscall.CloseHandle(readH)

	raw := make([]byte, 0, min(maxBytes, 8192))
	drain := func() {
		for {
			var avail uint32
			r, _, _ := ccProcPeekNamed.Call(uintptr(readH), 0, 0, 0, uintptr(unsafe.Pointer(&avail)), 0)
			if r == 0 || avail == 0 {
				return
			}
			var buf [4096]byte
			want := uint32(len(buf))
			if avail < want {
				want = avail
			}
			var got uint32
			if err := syscall.ReadFile(readH, buf[:want], &got, nil); err != nil || got == 0 {
				return
			}
			raw = append(raw, buf[:got]...)
			if len(raw) > maxBytes {
				raw = append(raw[:0], raw[len(raw)-maxBytes:]...)
			}
		}
	}
	deadline := time.Now().Add(time.Duration(timeoutMs) * time.Millisecond)
	for {
		drain()
		ev, _ := syscall.WaitForSingleObject(pi.Process, 0)
		if ev == 0 {
			drain()
			var code uint32
			if syscall.GetExitCodeProcess(pi.Process, &code) == nil {
				out.exitCode = code
			}
			break
		}
		if time.Now().After(deadline) {
			out.timedOut = true
			_ = syscall.TerminateProcess(pi.Process, 1)
			_, _ = syscall.WaitForSingleObject(pi.Process, 1000)
			drain()
			break
		}
		pause := uint32(time.Until(deadline) / time.Millisecond)
		if pause > 20 {
			pause = 20
		}
		if pause == 0 {
			pause = 1
		}
		_, _ = syscall.WaitForSingleObject(pi.Process, pause)
	}
	out.lines = customcommandsPrepareOutput(string(raw), maxBytes, customcommandsOutputLines)
	return
}
