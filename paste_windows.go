//go:build windows

package main

import (
	"syscall"
	"time"
	"unsafe"

	"github.com/egoist/mygo"
	"golang.org/x/sys/windows"
)

const pasteFocusTimeout = 30 * time.Millisecond
const pasteFocusPoll = 5 * time.Millisecond

var (
	user32                       = windows.NewLazySystemDLL("user32.dll")
	procSetForegroundWindow      = user32.NewProc("SetForegroundWindow")
	procGetAncestor              = user32.NewProc("GetAncestor")
	procClipboardFormatAvailable = user32.NewProc("IsClipboardFormatAvailable")
	procClipboardSequence        = user32.NewProc("GetClipboardSequenceNumber")
	procOpenClipboard            = user32.NewProc("OpenClipboard")
	procCloseClipboard           = user32.NewProc("CloseClipboard")
	procGetClipboardData         = user32.NewProc("GetClipboardData")
	procGlobalLock               = winKernel32.NewProc("GlobalLock")
	procGlobalUnlock             = winKernel32.NewProc("GlobalUnlock")
	procGlobalSize               = winKernel32.NewProc("GlobalSize")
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
		r, _, _ := procGetAncestor.Call(hwnd, wlGA_ROOTOWNER)
		return r
	}
	winSendInputs        = sendPasteInputs
	winWaitForFocus      = waitPasteFocus
	winClipboardSequence = func() uint32 {
		r, _, _ := procClipboardSequence.Call()
		return uint32(r)
	}
	winClipboardReadText  = readClipboardTextWin
	winClipboardWriteText = func(l *launcher, text string) {
		if l != nil && l.copyText != nil {
			l.copyText(text)
		} else {
			mygo.Clipboard.WriteText(text)
		}
	}
	winClipboardAfterFunc = time.AfterFunc
)

var pasteClipboardBorrow clipboardBorrow

// readClipboardTextWin reads CF_UNICODETEXT through OpenClipboard and
// GlobalLock rather than normalizing line endings, as upstream's clipboard
// restore does. It reports false when the clipboard holds no text.
func readClipboardTextWin() (string, bool) {
	if r, _, _ := procClipboardFormatAvailable.Call(13); r == 0 { // CF_UNICODETEXT
		return "", false
	}
	if r, _, _ := procOpenClipboard.Call(0); r == 0 {
		return "", false
	}
	defer procCloseClipboard.Call()
	h, _, _ := procGetClipboardData.Call(13)
	if h == 0 {
		return "", false
	}
	size, _, _ := procGlobalSize.Call(h)
	if size == 0 {
		return "", false
	}
	ptr, _, _ := procGlobalLock.Call(h)
	if ptr == 0 {
		return "", false
	}
	defer procGlobalUnlock.Call(h)
	units := unsafe.Slice((*uint16)(nativePtr(ptr)), int(size/2))
	n := 0
	for n < len(units) && units[n] != 0 {
		n++
	}
	return syscall.UTF16ToString(units[:n]), true
}

// copyTextForPaste writes text to the clipboard for a paste. When restore is
// true it borrows the previous plain-text clipboard and restores it after
// clipboardRestoreDelay if nothing else replaced the clipboard.
func copyTextForPaste(l *launcher, text string, restore bool) {
	write := func(s string) { winClipboardWriteText(l, s) }
	if restore {
		if saved, ok := pasteClipboardBorrow.settle(winClipboardSequence()); ok {
			write(saved)
		}
		previous, hasPrevious := "", false
		if readPrevious, ok := winClipboardReadText(); ok {
			previous, hasPrevious = readPrevious, true
		}
		pasteClipboardBorrow.remember(previous, hasPrevious)
	}
	write(text)
	if restore {
		gen, ok := pasteClipboardBorrow.arm(winClipboardSequence())
		if !ok {
			return
		}
		winClipboardAfterFunc(clipboardRestoreDelay, func() {
			run := func() {
				if saved, ok := pasteClipboardBorrow.expire(gen, winClipboardSequence()); ok {
					write(saved)
				}
			}
			if l != nil && l.panel != nil {
				l.panel.Update(run)
			} else {
				run()
			}
		})
	}
}

func pasteRootOwner(hwnd uintptr) uintptr {
	if root := winRootOwner(hwnd); root != 0 {
		return root
	}
	return hwnd
}

func samePasteRoot(a, b uintptr) bool {
	return pasteRootOwner(a) == pasteRootOwner(b)
}

// waitPasteFocus polls briefly for Windows to hand focus to target (or a
// window in the same root) after SetForegroundWindow.
func waitPasteFocus(target uintptr) bool {
	deadline := time.Now().Add(pasteFocusTimeout)
	for {
		fg := winGetForegroundWindow()
		if fg != 0 && (fg == target || samePasteRoot(fg, target)) {
			return true
		}
		if !time.Now().Before(deadline) {
			return false
		}
		time.Sleep(pasteFocusPoll)
	}
}

func winInputFor(k pasteKey) winInput {
	var in winInput
	in.Type = 1 // INPUT_KEYBOARD
	in.Ki.Vk = k.vk
	in.Ki.Flags = k.flags
	return in
}

func encodePasteKeys(keys []pasteKey) []winInput {
	inputs := make([]winInput, len(keys))
	for i, k := range keys {
		inputs[i] = winInputFor(k)
	}
	return inputs
}

func pasteKeyInputs(backspaces, leftArrows int) []winInput {
	return encodePasteKeys(pasteKeySequence(backspaces, leftArrows))
}

func sendPasteInputs(inputs []winInput) bool {
	if len(inputs) == 0 {
		return false
	}
	r, _, _ := procSendInput.Call(uintptr(len(inputs)), uintptr(unsafe.Pointer(&inputs[0])), unsafe.Sizeof(inputs[0]))
	return r == uintptr(len(inputs))
}

func sendCtrlKey(vk uint16) bool {
	return winSendInputs(encodePasteKeys(ctrlKeySequence(vk)))
}

func sendCtrlC() bool { return sendCtrlKey('C') }

// pasteInto is the single paste path for clipboard history, snippets, quick
// actions and dictation. When req.text is set it copies the text first (with
// optional clipboard restore), focuses the target and waits briefly for
// focus, hides the palette when requested, verifies the foreground still
// belongs to the target's root, then sends the key sequence through SendInput.
func pasteInto(req pasteRequest) bool {
	if req.text != nil {
		copyTextForPaste(req.l, *req.text, req.restore)
	}
	target := req.target
	focused := target != 0 && winIsWindow(target)
	if focused && winGetForegroundWindow() != target {
		winSetForegroundWindow(target)
		focused = winWaitForFocus(target)
	}
	if req.hide != nil {
		req.hide()
	}
	if !focused {
		return false
	}
	fg := winGetForegroundWindow()
	if fg == 0 || !samePasteRoot(fg, target) {
		return false
	}
	return winSendInputs(pasteKeyInputs(req.backspaces, req.leftArrows))
}

// pasteIntoPreviousApp hides the palette, restores focus to the app that had
// focus before the palette opened, and sends Ctrl+V so the clipboard contents
// land there. Reusable by clipboard history/AI: write the clipboard first,
// keep the palette open (keepOpen) until calling this, and treat false as
// "left on the clipboard, no paste happened".
func pasteIntoPreviousApp(l *launcher) bool {
	if l == nil {
		return false
	}
	return pasteInto(pasteRequest{
		l:      l,
		target: l.previousWindow(),
		hide: func() {
			if l.hide != nil {
				l.hide()
			} else {
				l.hidePanel()
			}
		},
	})
}
