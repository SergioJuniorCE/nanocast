//go:build windows

package main

import (
	"sync"
	"syscall"
	"unsafe"

	"golang.org/x/sys/windows/registry"
)

var (
	sysUser32   = syscall.NewLazyDLL("user32.dll")
	sysKernel32 = syscall.NewLazyDLL("kernel32.dll")
	sysAdvapi32 = syscall.NewLazyDLL("advapi32.dll")
	sysShell32  = syscall.NewLazyDLL("shell32.dll")
	sysPowrprof = syscall.NewLazyDLL("powrprof.dll")

	procMessageBoxW           = sysUser32.NewProc("MessageBoxW")
	procLockWorkStation       = sysUser32.NewProc("LockWorkStation")
	procExitWindowsEx         = sysUser32.NewProc("ExitWindowsEx")
	procSendMessageTimeoutW   = sysUser32.NewProc("SendMessageTimeoutW")
	procPostMessageW          = sysUser32.NewProc("PostMessageW")
	procKeybdEvent            = sysUser32.NewProc("keybd_event")
	procGetLastError          = sysKernel32.NewProc("GetLastError")
	procSetLastError          = sysKernel32.NewProc("SetLastError")
	procOpenProcessToken      = sysAdvapi32.NewProc("OpenProcessToken")
	procLookupPrivilegeValueW = sysAdvapi32.NewProc("LookupPrivilegeValueW")
	procAdjustTokenPrivileges = sysAdvapi32.NewProc("AdjustTokenPrivileges")
	procSHEmptyRecycleBinW    = sysShell32.NewProc("SHEmptyRecycleBinW")
	procShellExecuteW         = sysShell32.NewProc("ShellExecuteW")
	procSetSuspendState       = sysPowrprof.NewProc("SetSuspendState")
	procIsPwrSuspendAllowed   = sysPowrprof.NewProc("IsPwrSuspendAllowed")
	procIsPwrHibernateAllowed = sysPowrprof.NewProc("IsPwrHibernateAllowed")
)

func confirmSystem(title, message string) bool {
	t, _ := syscall.UTF16PtrFromString(title)
	m, _ := syscall.UTF16PtrFromString(message)
	// MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2
	r, _, _ := procMessageBoxW.Call(0, uintptr(unsafe.Pointer(m)), uintptr(unsafe.Pointer(t)), 0x131)
	return r == 1 // IDOK
}

func messageBoxYesNo(title, message string) bool {
	t, _ := syscall.UTF16PtrFromString(title)
	m, _ := syscall.UTF16PtrFromString(message)
	// MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2
	r, _, _ := procMessageBoxW.Call(0, uintptr(unsafe.Pointer(m)), uintptr(unsafe.Pointer(t)), 0x134)
	return r == 6 // IDYES
}

func lockScreen() {
	procLockWorkStation.Call()
}

func sleepPC() {
	procSetSuspendState.Call(0, 0, 0)
}

func hibernatePC() {
	procSetSuspendState.Call(1, 0, 0)
}

type luid struct {
	low  uint32
	high int32
}

type tokenPrivileges struct {
	count      uint32
	luid       luid
	attributes uint32
}

func enableShutdownPrivilege() bool {
	self, _ := syscall.GetCurrentProcess()
	var token syscall.Handle
	r, _, _ := procOpenProcessToken.Call(uintptr(self), 0x28 /*TOKEN_ADJUST_PRIVILEGES|TOKEN_QUERY*/, uintptr(unsafe.Pointer(&token)))
	if r == 0 {
		return false
	}
	defer syscall.CloseHandle(token)
	var name, _ = syscall.UTF16PtrFromString("SeShutdownPrivilege")
	tp := tokenPrivileges{count: 1, attributes: 2 /*SE_PRIVILEGE_ENABLED*/}
	r, _, _ = procLookupPrivilegeValueW.Call(0, uintptr(unsafe.Pointer(name)), uintptr(unsafe.Pointer(&tp.luid)))
	if r == 0 {
		return false
	}
	procSetLastError.Call(0)
	r, _, _ = procAdjustTokenPrivileges.Call(uintptr(token), 0, uintptr(unsafe.Pointer(&tp)), 0, 0, 0)
	if r == 0 {
		return false
	}
	last, _, _ := procGetLastError.Call()
	return last == 0
}

func endSession(flags uint32) {
	if enableShutdownPrivilege() {
		procExitWindowsEx.Call(uintptr(flags), 0)
	}
}

func shutDownPC() { endSession(0x1 | 0x8 /*EWX_SHUTDOWN|EWX_POWEROFF*/) }
func restartPC()  { endSession(0x2 /*EWX_REBOOT*/) }
func signOutPC()  { endSession(0 /*EWX_LOGOFF*/) }

func emptyRecycleBin() {
	// SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND
	procSHEmptyRecycleBinW.Call(0, 0, 0x1|0x2|0x4)
}

func keybdEvent(vk byte, flags uintptr) {
	procKeybdEvent.Call(uintptr(vk), 0, flags, 0)
}

func pressKey(vk byte) {
	keybdEvent(vk, 0)
	keybdEvent(vk, 2 /*KEYEVENTF_KEYUP*/)
}

func showDesktop() {
	// Win+D toggles Show Desktop, as IShellDispatch4::ToggleDesktop does.
	keybdEvent(0x5B /*VK_LWIN*/, 0)
	pressKey('D')
	keybdEvent(0x5B, 2)
}

// shortcut: media keys change volume in the OS step instead of exact 5% Core Audio
// steps (SyscallN cannot pass the float scalar argument); use IAudioEndpointVolume
// through a small trampoline if pixel-perfect volume steps are needed.
func toggleMute() { pressKey(0xAD) }
func volumeUp()   { pressKey(0xAF) }
func volumeDown() { pressKey(0xAE) }

func toggleDarkMode() {
	const personalize = `Software\Microsoft\Windows\CurrentVersion\Themes\Personalize`
	k, _, err := registry.CreateKey(registry.CURRENT_USER, personalize, registry.QUERY_VALUE|registry.SET_VALUE)
	if err != nil {
		return
	}
	light := uint32(1)
	if v, _, err := k.GetIntegerValue("AppsUseLightTheme"); err == nil {
		light = uint32(v)
	}
	next := flippedTheme(light)
	_ = k.SetDWordValue("AppsUseLightTheme", next)
	_ = k.SetDWordValue("SystemUsesLightTheme", next)
	k.Close()
	msg, _ := syscall.UTF16PtrFromString("ImmersiveColorSet")
	procSendMessageTimeoutW.Call(0xffff /*HWND_BROADCAST*/, 0x001A /*WM_SETTINGCHANGE*/, 0,
		uintptr(unsafe.Pointer(msg)), 0x2 /*SMTO_ABORTIFHUNG*/, 5000, 0)
}

func openWindowsSettings() {
	verb, _ := syscall.UTF16PtrFromString("open")
	target, _ := syscall.UTF16PtrFromString("ms-settings:")
	procShellExecuteW.Call(0, uintptr(unsafe.Pointer(verb)), uintptr(unsafe.Pointer(target)), 0, 0, 1 /*SW_SHOWNORMAL*/)
}

func turnOffDisplay() {
	// Posted so a hung window cannot freeze the palette.
	procPostMessageW.Call(0xffff /*HWND_BROADCAST*/, 0x112 /*WM_SYSCOMMAND*/, 0xF170 /*SC_MONITORPOWER*/, 2)
}

var (
	sleepAllowedOnce     sync.Once
	sleepAllowedValue    bool
	hibernateAllowedOnce sync.Once
	hibernateValue       bool
)

func sleepEnabled() bool {
	sleepAllowedOnce.Do(func() {
		r, _, _ := procIsPwrSuspendAllowed.Call()
		sleepAllowedValue = r != 0
	})
	return sleepAllowedValue
}

func hibernateEnabled() bool {
	hibernateAllowedOnce.Do(func() {
		r, _, _ := procIsPwrHibernateAllowed.Call()
		hibernateValue = r != 0
	})
	return hibernateValue
}
