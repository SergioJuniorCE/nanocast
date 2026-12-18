//go:build windows

package main

import (
	"time"
	"unsafe"

	"github.com/egoist/mygo"
	"golang.org/x/sys/windows"
)

var (
	qaUser32 = windows.NewLazySystemDLL("user32.dll")

	qaSetForegroundWindowProc      = qaUser32.NewProc("SetForegroundWindow")
	qaGetWindowThreadProcessIdProc = qaUser32.NewProc("GetWindowThreadProcessId")
	qaIsWindowProc                 = qaUser32.NewProc("IsWindow")
	qaGetGUIThreadInfoProc         = qaUser32.NewProc("GetGUIThreadInfo")
	qaClientToScreenProc           = qaUser32.NewProc("ClientToScreen")
	qaGetCursorPosProc             = qaUser32.NewProc("GetCursorPos")
	qaOpenClipboardProc            = qaUser32.NewProc("OpenClipboard")
	qaCloseClipboardProc           = qaUser32.NewProc("CloseClipboard")
	qaGetClipboardSequenceNumProc  = qaUser32.NewProc("GetClipboardSequenceNumber")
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

func qaCall(proc *windows.LazyProc, args ...uintptr) uintptr {
	r, _, _ := proc.Call(args...)
	return r
}

func qaNowMs() uint64 { return uint64(time.Now().UnixMilli()) }

func qaSetForeground(hwnd uintptr) bool {
	if hwnd == 0 || qaCall(qaIsWindowProc, hwnd) == 0 {
		return false
	}
	return qaCall(qaSetForegroundWindowProc, hwnd) != 0
}

func qaAnchorPoint(prev uintptr) qaPoint {
	if prev != 0 && qaCall(qaIsWindowProc, prev) != 0 {
		var pid uint32
		tid := qaCall(qaGetWindowThreadProcessIdProc, prev, uintptr(unsafe.Pointer(&pid)))
		if tid != 0 {
			var info qaGuiThreadInfo
			info.CbSize = uint32(unsafe.Sizeof(info))
			if qaCall(qaGetGUIThreadInfoProc, tid, uintptr(unsafe.Pointer(&info))) != 0 && info.HwndCaret != 0 &&
				(info.RcCaret.Right > info.RcCaret.Left || info.RcCaret.Bottom > info.RcCaret.Top) {
				pt := qaWinPoint{X: info.RcCaret.Left, Y: info.RcCaret.Bottom}
				if qaCall(qaClientToScreenProc, info.HwndCaret, uintptr(unsafe.Pointer(&pt))) != 0 {
					return qaPoint{X: int(pt.X), Y: int(pt.Y)}
				}
			}
		}
	}
	var pt qaWinPoint
	if qaCall(qaGetCursorPosProc, uintptr(unsafe.Pointer(&pt))) != 0 {
		return qaPoint{X: int(pt.X), Y: int(pt.Y)}
	}
	return qaPoint{}
}

func qaSendCtrlC() bool { return sendCtrlC() }

func qaClipboardOpen() bool {
	for i := 0; i < 5; i++ {
		if qaCall(qaOpenClipboardProc, 0) != 0 {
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
	qaCall(qaCloseClipboardProc)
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
	return uint64(qaCall(qaGetClipboardSequenceNumProc))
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
