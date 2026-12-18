//go:build windows

package main

import (
	"errors"
	"fmt"
	"runtime"
	"sync"
	"syscall"
	"unsafe"
)

// Keyboard layout lookups for hotkey parsing and formatting.
var (
	user32Hotkey            = syscall.NewLazyDLL("user32.dll")
	procMapVirtualKeyW      = user32Hotkey.NewProc("MapVirtualKeyW")
	procVkKeyScanW          = user32Hotkey.NewProc("VkKeyScanW")
	procSetWindowsHookExW   = user32Hotkey.NewProc("SetWindowsHookExW")
	procCallNextHookEx      = user32Hotkey.NewProc("CallNextHookEx")
	procUnhookWindowsHookEx = user32Hotkey.NewProc("UnhookWindowsHookEx")
	procSendInput           = user32Hotkey.NewProc("SendInput")
	procGetAsyncKeyState    = user32Hotkey.NewProc("GetAsyncKeyState")
	procGetMessageW         = user32Hotkey.NewProc("GetMessageW")
	procPeekMessageW        = user32Hotkey.NewProc("PeekMessageW")
	procPostThreadMessageW  = user32Hotkey.NewProc("PostThreadMessageW")
	kernel32Hotkey          = syscall.NewLazyDLL("kernel32.dll")
	procGetModuleHandleW    = kernel32Hotkey.NewProc("GetModuleHandleW")
	procGetCurrentThreadID  = kernel32Hotkey.NewProc("GetCurrentThreadId")
)

func init() {
	charToVK = windowsCharToVK
	vkToChar = windowsVKToChar
}

func windowsCharToVK(r rune) (uint32, bool) {
	if r < 0 || r > 0xFFFF {
		return 0, false
	}
	scan, _, _ := procVkKeyScanW.Call(uintptr(uint16(r)))
	s := int16(scan)
	if s == -1 || uint16(s)&0x0600 != 0 {
		return 0, false
	}
	return uint32(uint8(scan)), true
}

func windowsVKToChar(vk uint32) rune {
	ch, _, _ := procMapVirtualKeyW.Call(uintptr(vk), 2) // MAPVK_VK_TO_CHAR
	return rune(ch & 0xFFFF)
}

const (
	whKeyboardLL   = 13
	wmKeyDown      = 0x0100
	wmKeyUp        = 0x0101
	wmSysKeyDown   = 0x0104
	wmSysKeyUp     = 0x0105
	wmQuit         = 0x0012
	llkhfInjected  = 0x10
	keyEventKeyUp  = 0x0002
	keyEventExtend = 0x0001
	hcAction       = 0
)

type kbdLLHookStruct struct {
	VkCode      uint32
	ScanCode    uint32
	Flags       uint32
	Time        uint32
	DwExtraInfo uintptr
}

type winKeybdInput struct {
	Vk          uint16
	Scan        uint16
	Flags       uint32
	Time        uint32
	DwExtraInfo uintptr
}

type winInput struct {
	Type  uint32
	Ki    winKeybdInput
	Extra [8]byte
}

var (
	winHookMu      sync.Mutex
	winHookThread  uint32
	winHookHandle  uintptr
	winHookFn      func()
	winHookDone    chan struct{}
	winHookTap     winTap
	winHookProcPtr = syscall.NewCallback(winKeyProc)
)

func lparamPointer(p uintptr) unsafe.Pointer {
	return *(*unsafe.Pointer)(unsafe.Pointer(&p))
}

func winKeyProc(code, wparam, lparam uintptr) uintptr {
	if code == hcAction && lparam != 0 {
		k := (*kbdLLHookStruct)(lparamPointer(lparam))
		down := wparam == wmKeyDown || wparam == wmSysKeyDown
		win := k.VkCode == vkLWin || k.VkCode == vkRWin
		modified := false
		if down && win {
			ctrl, _, _ := procGetAsyncKeyState.Call(uintptr(vkControl))
			shift, _, _ := procGetAsyncKeyState.Call(uintptr(vkShift))
			alt, _, _ := procGetAsyncKeyState.Call(uintptr(vkMenu))
			modified = (ctrl|shift|alt)&0x8000 != 0
		}
		if k.Flags&llkhfInjected == 0 && winHookTap.event(k.VkCode, down, modified) {
			// Mask the Start menu with an unused key before the Win key up arrives.
			var inputs [3]winInput
			for i := range inputs {
				inputs[i].Type = 1 // INPUT_KEYBOARD
			}
			inputs[0].Ki.Vk = 0xE8
			inputs[1].Ki.Vk = 0xE8
			inputs[1].Ki.Flags = keyEventKeyUp
			inputs[2].Ki.Vk = uint16(k.VkCode)
			inputs[2].Ki.Flags = keyEventExtend | keyEventKeyUp
			if r, _, _ := procSendInput.Call(3, uintptr(unsafe.Pointer(&inputs[0])), unsafe.Sizeof(inputs[0])); r == 3 {
				winHookMu.Lock()
				fn := winHookFn
				winHookMu.Unlock()
				if fn != nil {
					go fn()
				}
				return 1
			}
		}
	}
	r, _, _ := procCallNextHookEx.Call(0, code, wparam, lparam)
	return r
}

// startWinTapHook listens for a lone Win key press through WH_KEYBOARD_LL.
func startWinTapHook(fn func()) error {
	winHookMu.Lock()
	if winHookThread != 0 {
		winHookMu.Unlock()
		return errors.New("Win key listener is already running")
	}
	done := make(chan struct{})
	winHookFn = fn
	winHookTap = winTap{}
	winHookDone = done
	winHookMu.Unlock()

	ready := make(chan error, 1)
	go func() {
		runtime.LockOSThread()
		defer runtime.UnlockOSThread()
		defer close(done)
		var msg [64]byte // at least sizeof(MSG) on every architecture
		procPeekMessageW.Call(uintptr(unsafe.Pointer(&msg[0])), 0, 0, 0, 0)
		tid, _, _ := procGetCurrentThreadID.Call()
		hmod, _, _ := procGetModuleHandleW.Call(0)
		hhk, _, callErr := procSetWindowsHookExW.Call(whKeyboardLL, winHookProcPtr, hmod, 0)
		if hhk == 0 {
			winHookMu.Lock()
			winHookFn = nil
			winHookDone = nil
			winHookMu.Unlock()
			ready <- fmt.Errorf("SetWindowsHookEx: %v", callErr)
			return
		}
		winHookMu.Lock()
		winHookThread = uint32(tid)
		winHookHandle = hhk
		winHookMu.Unlock()
		ready <- nil
		for {
			r, _, _ := procGetMessageW.Call(uintptr(unsafe.Pointer(&msg[0])), 0, 0, 0)
			if int32(r) <= 0 {
				break
			}
		}
		procUnhookWindowsHookEx.Call(hhk)
		winHookMu.Lock()
		if winHookHandle == hhk {
			winHookThread = 0
			winHookHandle = 0
			winHookDone = nil
		}
		winHookMu.Unlock()
	}()
	return <-ready
}

func stopWinTapHook() {
	winHookMu.Lock()
	tid := winHookThread
	done := winHookDone
	winHookFn = nil
	winHookMu.Unlock()
	if tid != 0 {
		procPostThreadMessageW.Call(uintptr(tid), wmQuit, 0, 0)
	}
	if done != nil {
		<-done
	}
}
