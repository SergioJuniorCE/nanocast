//go:build windows

package main

import (
	"syscall"
	"time"
	"unsafe"

	"github.com/egoist/mygo"
)

var (
	dictPasteUser32           = syscall.NewLazyDLL("user32.dll")
	dictPasteKernel32         = syscall.NewLazyDLL("kernel32.dll")
	procPasteGetForeground    = dictPasteUser32.NewProc("GetForegroundWindow")
	procPasteSetForeground    = dictPasteUser32.NewProc("SetForegroundWindow")
	procPasteIsWindow         = dictPasteUser32.NewProc("IsWindow")
	procPasteGetAncestor      = dictPasteUser32.NewProc("GetAncestor")
	procPasteGetWindowThread  = dictPasteUser32.NewProc("GetWindowThreadProcessId")
	procPasteSendInput        = dictPasteUser32.NewProc("SendInput")
	procPasteGetClipboardSeq  = dictPasteUser32.NewProc("GetClipboardSequenceNumber")
	procPasteOpenClipboard    = dictPasteUser32.NewProc("OpenClipboard")
	procPasteCloseClipboard   = dictPasteUser32.NewProc("CloseClipboard")
	procPasteGetClipboardData = dictPasteUser32.NewProc("GetClipboardData")
	procPasteIsClipFormat     = dictPasteUser32.NewProc("IsClipboardFormatAvailable")
	procPasteGetCurrentPid    = dictPasteKernel32.NewProc("GetCurrentProcessId")
	procPasteGlobalLock       = dictPasteKernel32.NewProc("GlobalLock")
	procPasteGlobalUnlock     = dictPasteKernel32.NewProc("GlobalUnlock")
	procPasteGlobalSize       = dictPasteKernel32.NewProc("GlobalSize")
)

type dictationClipboardRestore struct {
	pending bool
	hasText bool
	text    string
	seq     uint32
	timer   *time.Timer
}

var dictPasteRestore dictationClipboardRestore

func dictForegroundWindow() uintptr {
	h, _, _ := procPasteGetForeground.Call()
	return h
}

func dictIsWindow(h uintptr) bool {
	if h == 0 {
		return false
	}
	r, _, _ := procPasteIsWindow.Call(h)
	return r != 0
}

func dictSetForegroundWindow(h uintptr) bool {
	if h == 0 {
		return false
	}
	r, _, _ := procPasteSetForeground.Call(h)
	return r != 0
}

func dictGetAncestor(h, flags uintptr) uintptr {
	if h == 0 {
		return 0
	}
	r, _, _ := procPasteGetAncestor.Call(h, flags)
	return r
}

func dictOwnsWindow(h uintptr) bool {
	if h == 0 {
		return false
	}
	var pid uint32
	procPasteGetWindowThread.Call(h, uintptr(unsafe.Pointer(&pid)))
	own, _, _ := procPasteGetCurrentPid.Call()
	return pid == uint32(own)
}

func dictReadClipboardText() (string, bool) {
	if r, _, _ := procPasteIsClipFormat.Call(13); r == 0 { // CF_UNICODETEXT
		return "", false
	}
	if r, _, _ := procPasteOpenClipboard.Call(0); r == 0 {
		return "", false
	}
	defer procPasteCloseClipboard.Call()
	h, _, _ := procPasteGetClipboardData.Call(13)
	if h == 0 {
		return "", false
	}
	size, _, _ := procPasteGlobalSize.Call(h)
	if size == 0 {
		return "", false
	}
	ptr, _, _ := procPasteGlobalLock.Call(h)
	if ptr == 0 {
		return "", false
	}
	defer procPasteGlobalUnlock.Call(h)
	maxUnits := size / 2
	units := unsafe.Slice((*uint16)(dictNative(ptr)), int(maxUnits))
	n := 0
	for n < len(units) && units[n] != 0 {
		n++
	}
	return syscall.UTF16ToString(units[:n]), true
}

func dictationFinishClipboardRestore(l *launcher) {
	if dictPasteRestore.timer != nil {
		dictPasteRestore.timer.Stop()
		dictPasteRestore.timer = nil
	}
	if dictPasteRestore.pending {
		seq, _, _ := procPasteGetClipboardSeq.Call()
		if uint32(seq) == dictPasteRestore.seq {
			if l != nil && l.copyText != nil {
				l.copyText(dictPasteRestore.text)
			}
		}
	}
	dictPasteRestore.pending = false
	dictPasteRestore.hasText = false
	dictPasteRestore.text = ""
}

// dictationCopyForPaste lends the clipboard for a paste and restores plain
// text afterwards, as upstream does.
func dictationCopyForPaste(l *launcher, text string, restore bool) {
	if restore {
		if dictPasteRestore.pending {
			dictationFinishClipboardRestore(l)
		}
		if previous, ok := dictReadClipboardText(); ok {
			dictPasteRestore.text = previous
			dictPasteRestore.hasText = true
		} else {
			dictPasteRestore.text = ""
			dictPasteRestore.hasText = false
		}
	}
	if l != nil && l.copyText != nil {
		l.copyText(text)
	} else {
		mygo.Clipboard.WriteText(text)
	}
	if restore && dictPasteRestore.hasText {
		seq, _, _ := procPasteGetClipboardSeq.Call()
		dictPasteRestore.seq = uint32(seq)
		dictPasteRestore.pending = true
		dictPasteRestore.timer = time.AfterFunc(400*time.Millisecond, func() {
			if l != nil && l.panel != nil {
				l.panel.Update(func() { dictationFinishClipboardRestore(l) })
			} else {
				dictationFinishClipboardRestore(l)
			}
		})
	}
}

type dictKeybdInput struct {
	wVk         uint16
	wScan       uint16
	dwFlags     uint32
	time        uint32
	_           uint32
	dwExtraInfo uintptr
}

type dictInput struct {
	typ uint32
	_   uint32
	key dictKeybdInput
	_   [8]byte
}

func dictationSendCtrlV() bool {
	inputs := [4]dictInput{}
	set := func(i int, vk uint16, flags uint32) {
		inputs[i].typ = 1 // INPUT_KEYBOARD
		key := &inputs[i].key
		key.wVk = vk
		key.dwFlags = flags
	}
	set(0, 0x11, 0)
	set(1, 0x56, 0)
	set(2, 0x56, 0x0002)
	set(3, 0x11, 0x0002)
	size := unsafe.Sizeof(dictInput{})
	r, _, _ := procPasteSendInput.Call(uintptr(len(inputs)), uintptr(unsafe.Pointer(&inputs[0])), size)
	return r == uintptr(len(inputs))
}

// dictationPasteInto hands focus back while NanoCast still owns the
// foreground and types Ctrl+V into the target window only.
func dictationPasteInto(l *launcher, target uintptr) bool {
	back := dictIsWindow(target) && (dictForegroundWindow() == target || dictSetForegroundWindow(target))
	if l != nil && l.hide != nil {
		l.hide()
	}
	if !back {
		return false
	}
	root := func(h uintptr) uintptr {
		if a := dictGetAncestor(h, 2); a != 0 { // GA_ROOTOWNER
			return a
		}
		return h
	}
	if root(dictForegroundWindow()) != root(target) {
		return false
	}
	return dictationSendCtrlV()
}
