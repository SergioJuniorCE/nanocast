//go:build windows

package main

import (
	"sync"
	"unsafe"

	"golang.org/x/sys/windows"
)

const (
	vkControl      = 0x11
	vkV            = 'V'
	keyEventFKeyUp = 0x0002
	gaRootOwner    = 3
)

var (
	user32                  = windows.NewLazySystemDLL("user32.dll")
	procSetForegroundWindow = user32.NewProc("SetForegroundWindow")
	procGetAncestor         = user32.NewProc("GetAncestor")
	procSendInput           = user32.NewProc("SendInput")
)

// Seams swapped in headless tests so they never touch the real desktop.
var (
	winGetForegroundWindow = func() uintptr { return uintptr(windows.GetForegroundWindow()) }
	winSetForegroundWindow = func(hwnd uintptr) bool {
		r, _, _ := procSetForegroundWindow.Call(hwnd)
		return r != 0
	}
	winIsWindow = func(hwnd uintptr) bool {
		return windows.IsWindow(windows.HWND(hwnd))
	}
	winRootOwner = func(hwnd uintptr) uintptr {
		r, _, _ := procGetAncestor.Call(hwnd, gaRootOwner)
		return r
	}
	winSendCtrlV = sendCtrlV
)

var previousForeground struct {
	mu   sync.Mutex
	hwnd uintptr
}

// rememberPreviousForeground stores the window focused before the palette
// opens, so pasteIntoPreviousApp can hand focus and a paste back to it.
// Called from launcher.show before the panel takes the foreground.
func rememberPreviousForeground(self uintptr) {
	fg := winGetForegroundWindow()
	if fg == self {
		return
	}
	previousForeground.mu.Lock()
	previousForeground.hwnd = fg
	previousForeground.mu.Unlock()
}

func previousForegroundWindow() uintptr {
	previousForeground.mu.Lock()
	defer previousForeground.mu.Unlock()
	return previousForeground.hwnd
}

// pasteIntoPreviousApp hides the palette, restores focus to the app that had
// focus before the palette opened, and sends Ctrl+V so the clipboard contents
// land there. Reusable by snippets/AI: write the clipboard first, keep the
// palette open (keepOpen) until calling this, and treat false as "left on the
// clipboard, no paste happened".
func pasteIntoPreviousApp(l *launcher) bool {
	target := previousForegroundWindow()
	back := winIsWindow(target) && (winGetForegroundWindow() == target || winSetForegroundWindow(target))
	if l != nil {
		if l.hide != nil {
			l.hide()
		} else {
			l.hidePanel()
		}
	}
	if !back {
		return false
	}
	if winRootOwner(winGetForegroundWindow()) != winRootOwner(target) {
		return false
	}
	winSendCtrlV()
	return true
}

// union pads keyboard input to Windows' 64-bit INPUT size (MOUSEINPUT is 32 bytes).
type winKeybdInput struct {
	wVk         uint16
	wScan       uint16
	dwFlags     uint32
	time        uint32
	dwExtraInfo uintptr
}

type winInput struct {
	typ uint32
	_   uint32
	ki  winKeybdInput
	_   [8]byte
}

func sendCtrlV() {
	key := func(vk uint16, flags uint32) winInput {
		var in winInput
		in.typ = 1 // INPUT_KEYBOARD
		in.ki.wVk = vk
		in.ki.dwFlags = flags
		return in
	}
	inputs := [4]winInput{
		key(vkControl, 0),
		key(vkV, 0),
		key(vkV, keyEventFKeyUp),
		key(vkControl, keyEventFKeyUp),
	}
	_, _, _ = procSendInput.Call(uintptr(len(inputs)), uintptr(unsafe.Pointer(&inputs[0])), unsafe.Sizeof(inputs[0]))
}
