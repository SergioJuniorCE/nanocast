//go:build windows

package main

import (
	"os"
	"sync"
	"sync/atomic"
	"time"
	"unsafe"

	"github.com/egoist/mygo"
	"golang.org/x/sys/windows"
)

var (
	qaUser32 = windows.NewLazySystemDLL("user32.dll")

	procGetForegroundWindow      = qaUser32.NewProc("GetForegroundWindow")
	procSetForegroundWindow      = qaUser32.NewProc("SetForegroundWindow")
	procGetWindowThreadProcessId = qaUser32.NewProc("GetWindowThreadProcessId")
	procIsWindow                 = qaUser32.NewProc("IsWindow")
	procGetGUIThreadInfo         = qaUser32.NewProc("GetGUIThreadInfo")
	procClientToScreen           = qaUser32.NewProc("ClientToScreen")
	procGetCursorPos             = qaUser32.NewProc("GetCursorPos")
	procSendInput                = qaUser32.NewProc("SendInput")
	procOpenClipboard            = qaUser32.NewProc("OpenClipboard")
	procCloseClipboard           = qaUser32.NewProc("CloseClipboard")
	procGetClipboardSequenceNum  = qaUser32.NewProc("GetClipboardSequenceNumber")
)

const (
	inputKeyboard     = 1
	keyEventKeyUp     = 0x0002
	vkControl         = 0x11
	vkC               = 0x43
	vkV               = 0x56
	qaTrackerInterval = 250 * time.Millisecond
)

type qaWinPoint struct{ X, Y int32 }

type qaWinRect struct{ Left, Top, Right, Bottom int32 }

type qaGuiThreadInfo struct {
	CbSize        uint32
	Flags         uint32
	HwndActive    uintptr
	HwndFocus     uintptr
	HwndCapture   uintptr
	HwndMenuOwner uintptr
	HwndMoveSize  uintptr
	HwndCaret     uintptr
	RcCaret       qaWinRect
}

type qaKeybdInput struct {
	Vk        uint16
	Scan      uint16
	Flags     uint32
	Time      uint32
	ExtraInfo uintptr
}

// qaInput matches the Windows INPUT struct for keyboard events (40 bytes on x64).
type qaInput struct {
	Type uint32
	_    uint32
	Ki   qaKeybdInput
	_    [8]byte
}

func qaCall(proc *windows.LazyProc, args ...uintptr) uintptr {
	r, _, _ := proc.Call(args...)
	return r
}

func qaNowMs() uint64 { return uint64(time.Now().UnixMilli()) }

func qaCurrentForeground() uintptr {
	return qaCall(procGetForegroundWindow)
}

func qaWindowPID(hwnd uintptr) uint32 {
	if hwnd == 0 {
		return 0
	}
	var pid uint32
	qaCall(procGetWindowThreadProcessId, hwnd, uintptr(unsafe.Pointer(&pid)))
	return pid
}

func qaIsOwnWindow(hwnd uintptr) bool {
	return qaWindowPID(hwnd) == uint32(os.Getpid())
}

var (
	qaPrevForeground atomic.Uintptr
	qaTrackerOnce    sync.Once
)

func qaStartForegroundTracker() {
	qaTrackerOnce.Do(func() {
		go func() {
			ticker := time.NewTicker(qaTrackerInterval)
			defer ticker.Stop()
			for range ticker.C {
				h := qaCurrentForeground()
				if h != 0 && !qaIsOwnWindow(h) {
					qaPrevForeground.Store(h)
				}
			}
		}()
	})
}

func qaPreviousAppWindow() uintptr {
	h := qaCurrentForeground()
	if h != 0 && !qaIsOwnWindow(h) {
		return h
	}
	return qaPrevForeground.Load()
}

func qaSetForeground(hwnd uintptr) bool {
	if hwnd == 0 || qaCall(procIsWindow, hwnd) == 0 {
		return false
	}
	return qaCall(procSetForegroundWindow, hwnd) != 0
}

func qaAnchorPoint(prev uintptr) qaPoint {
	if prev != 0 && qaCall(procIsWindow, prev) != 0 {
		var pid uint32
		tid := qaCall(procGetWindowThreadProcessId, prev, uintptr(unsafe.Pointer(&pid)))
		if tid != 0 {
			var info qaGuiThreadInfo
			info.CbSize = uint32(unsafe.Sizeof(info))
			if qaCall(procGetGUIThreadInfo, tid, uintptr(unsafe.Pointer(&info))) != 0 && info.HwndCaret != 0 &&
				(info.RcCaret.Right > info.RcCaret.Left || info.RcCaret.Bottom > info.RcCaret.Top) {
				pt := qaWinPoint{X: info.RcCaret.Left, Y: info.RcCaret.Bottom}
				if qaCall(procClientToScreen, info.HwndCaret, uintptr(unsafe.Pointer(&pt))) != 0 {
					return qaPoint{X: int(pt.X), Y: int(pt.Y)}
				}
			}
		}
	}
	var pt qaWinPoint
	if qaCall(procGetCursorPos, uintptr(unsafe.Pointer(&pt))) != 0 {
		return qaPoint{X: int(pt.X), Y: int(pt.Y)}
	}
	return qaPoint{}
}

func qaSendCtrlKey(vk byte) bool {
	var inputs [4]qaInput
	for i := range inputs {
		inputs[i].Type = inputKeyboard
	}
	inputs[0].Ki.Vk = vkControl
	inputs[1].Ki.Vk = uint16(vk)
	inputs[2].Ki.Vk = uint16(vk)
	inputs[2].Ki.Flags = keyEventKeyUp
	inputs[3].Ki.Vk = vkControl
	inputs[3].Ki.Flags = keyEventKeyUp
	r := qaCall(procSendInput, 4, uintptr(unsafe.Pointer(&inputs[0])), unsafe.Sizeof(inputs[0]))
	return r == 4
}

func qaSendCtrlC() bool { return qaSendCtrlKey(vkC) }
func qaSendCtrlV() bool { return qaSendCtrlKey(vkV) }

func qaClipboardOpen() bool {
	for i := 0; i < 5; i++ {
		if qaCall(procOpenClipboard, 0) != 0 {
			return true
		}
		time.Sleep(5 * time.Millisecond)
	}
	return false
}

// qaClipboardReadSnapshot borrows mygo's clipboard reader/writer for the text
// transfer and uses OpenClipboard only to detect an unopenable clipboard.
func qaClipboardReadSnapshot() (string, bool, bool) {
	if !qaClipboardOpen() {
		return "", false, false
	}
	qaCall(procCloseClipboard)
	text := mygo.Clipboard.ReadText()
	if text == "" {
		return "", false, true
	}
	return text, true, true
}

func qaClipboardReadText() (string, bool) {
	text := mygo.Clipboard.ReadText()
	if text == "" {
		return "", false
	}
	return text, true
}

func qaClipboardWriteText(text string) {
	mygo.Clipboard.WriteText(text)
}

func qaClipboardClear() {
	mygo.Clipboard.Clear()
}

func qaClipboardSequence() uint64 {
	return uint64(qaCall(procGetClipboardSequenceNum))
}

func qaClipboard() quickClipboard {
	return quickClipboard{
		Snapshot:  qaClipboardReadSnapshot,
		ReadText:  qaClipboardReadText,
		WriteText: qaClipboardWriteText,
		Clear:     qaClipboardClear,
		Sequence:  qaClipboardSequence,
	}
}

// qaReplaceInPrevious is a minimal private paste-into-previous-app helper:
// focus the target, put the result on the clipboard and send Ctrl+V.
func qaReplaceInPrevious(prev uintptr, text string) bool {
	if prev == 0 || qaCall(procIsWindow, prev) == 0 {
		return false
	}
	qaCall(procSetForegroundWindow, prev)
	time.Sleep(30 * time.Millisecond)
	if qaCurrentForeground() != prev {
		return false
	}
	qaClipboardWriteText(text)
	time.Sleep(20 * time.Millisecond)
	return qaSendCtrlV()
}
