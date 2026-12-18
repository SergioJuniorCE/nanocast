//go:build windows

// Low-level Win32 bindings shared by window management, layouts and rooms.
package main

import (
	"fmt"
	"strings"
	"sync"
	"syscall"
	"unsafe"
)

var (
	winUser32   = syscall.NewLazyDLL("user32.dll")
	winDwmapi   = syscall.NewLazyDLL("dwmapi.dll")
	winShell32  = syscall.NewLazyDLL("shell32.dll")
	winKernel32 = syscall.NewLazyDLL("kernel32.dll")
	winOle32    = syscall.NewLazyDLL("ole32.dll")
	winVersion  = syscall.NewLazyDLL("version.dll")

	procGetForegroundWindow         = winUser32.NewProc("GetForegroundWindow")
	procSetForegroundWindow         = winUser32.NewProc("SetForegroundWindow")
	procGetAncestor                 = winUser32.NewProc("GetAncestor")
	procGetWindowThreadProcessId    = winUser32.NewProc("GetWindowThreadProcessId")
	procIsWindow                    = winUser32.NewProc("IsWindow")
	procIsWindowVisible             = winUser32.NewProc("IsWindowVisible")
	procIsIconic                    = winUser32.NewProc("IsIconic")
	procIsZoomed                    = winUser32.NewProc("IsZoomed")
	procGetWindowLongW              = winUser32.NewProc("GetWindowLongW")
	procGetWindowRect               = winUser32.NewProc("GetWindowRect")
	procSetWindowPos                = winUser32.NewProc("SetWindowPos")
	procShowWindow                  = winUser32.NewProc("ShowWindow")
	procGetWindowPlacement          = winUser32.NewProc("GetWindowPlacement")
	procGetWindowTextLengthW        = winUser32.NewProc("GetWindowTextLengthW")
	procGetWindowTextW              = winUser32.NewProc("GetWindowTextW")
	procGetClassNameW               = winUser32.NewProc("GetClassNameW")
	procEnumWindows                 = winUser32.NewProc("EnumWindows")
	procEnumDisplayMonitors         = winUser32.NewProc("EnumDisplayMonitors")
	procGetMonitorInfoW             = winUser32.NewProc("GetMonitorInfoW")
	procMonitorFromWindow           = winUser32.NewProc("MonitorFromWindow")
	procGetCursorPos                = winUser32.NewProc("GetCursorPos")
	procGetDesktopWindow            = winUser32.NewProc("GetDesktopWindow")
	procGetShellWindow              = winUser32.NewProc("GetShellWindow")
	procGetLastActivePopup          = winUser32.NewProc("GetLastActivePopup")
	procPostMessageW                = winUser32.NewProc("PostMessageW")
	procDwmGetWindowAttribute       = winDwmapi.NewProc("DwmGetWindowAttribute")
	procShellExecuteW               = winShell32.NewProc("ShellExecuteW")
	procSHGetPropertyStoreForWindow = winShell32.NewProc("SHGetPropertyStoreForWindow")
	procGetCurrentProcessId         = winKernel32.NewProc("GetCurrentProcessId")
	procOpenProcess                 = winKernel32.NewProc("OpenProcess")
	procQueryFullProcessImageNameW  = winKernel32.NewProc("QueryFullProcessImageNameW")
	procCloseHandle                 = winKernel32.NewProc("CloseHandle")
	procPropVariantClear            = winOle32.NewProc("PropVariantClear")
	procGetFileVersionInfoSizeW     = winVersion.NewProc("GetFileVersionInfoSizeW")
	procGetFileVersionInfoW         = winVersion.NewProc("GetFileVersionInfoW")
	procVerQueryValueW              = winVersion.NewProc("VerQueryValueW")
)

const (
	wlGWLStyle     = ^uintptr(15) // -16
	wlGWLExStyle   = ^uintptr(19) // -20
	wlWSThickFrame = 0x00040000
	wlWSExToolWin  = 0x00000080
	wlWSExAppWin   = 0x00040000

	wlSWHide                  = 0
	wlSWShowNormal            = 1
	wlSWShowMinimized         = 2
	wlSWShowMaximized         = 3
	wlSWShow                  = 5
	wlSWMinimize              = 6
	wlSWRestore               = 9
	wlSWPNoZOrder             = 0x0004
	wlSWPNoActivate           = 0x0010
	wlSWPNoMove               = 0x0002
	wlSWPNoSize               = 0x0001
	wlGA_ROOT                 = 2
	wlGA_ROOTOWNER            = 3
	wlDWMWAExtendedFrame      = 9
	wlDWMWACloaked            = 14
	wlWMClose                 = 0x0010
	wlMONITORDefaultToNearest = 2
)

type winRect struct{ Left, Top, Right, Bottom int32 }
type winPoint struct{ X, Y int32 }

func (r winRect) toWl() wlRect { return wlRect{int(r.Left), int(r.Top), int(r.Right), int(r.Bottom)} }
func winRectFromWl(r wlRect) winRect {
	return winRect{int32(r.Left), int32(r.Top), int32(r.Right), int32(r.Bottom)}
}

type winWindowPlacement struct {
	Length           uint32
	Flags            uint32
	ShowCmd          uint32
	PtMinPosition    winPoint
	PtMaxPosition    winPoint
	RcNormalPosition winRect
}

type winMonitorInfoEx struct {
	CbSize    uint32
	RcMonitor winRect
	RcWork    winRect
	DwFlags   uint32
	SzDevice  [32]uint16
}

func winIsWindow(hwnd uintptr) bool {
	if hwnd == 0 {
		return false
	}
	r, _, _ := procIsWindow.Call(hwnd)
	return r != 0
}

func winIsWindowVisible(hwnd uintptr) bool {
	r, _, _ := procIsWindowVisible.Call(hwnd)
	return r != 0
}

func winIsIconic(hwnd uintptr) bool {
	r, _, _ := procIsIconic.Call(hwnd)
	return r != 0
}

func winIsZoomed(hwnd uintptr) bool {
	r, _, _ := procIsZoomed.Call(hwnd)
	return r != 0
}

func winGetStyle(hwnd uintptr, index uintptr) uintptr {
	r, _, _ := procGetWindowLongW.Call(hwnd, index)
	return uintptr(uint32(r))
}

func winShowWindow(hwnd uintptr, cmd uintptr) {
	procShowWindow.Call(hwnd, cmd)
}

func winSetWindowPos(hwnd, after uintptr, x, y, w, h int, flags uintptr) bool {
	r, _, _ := procSetWindowPos.Call(hwnd, after, uintptr(x), uintptr(y), uintptr(w), uintptr(h), flags)
	return r != 0
}

func winGetWindowRect(hwnd uintptr) (wlRect, bool) {
	var r winRect
	ok, _, _ := procGetWindowRect.Call(hwnd, uintptr(unsafe.Pointer(&r)))
	return r.toWl(), ok != 0
}

func winDwmBounds(hwnd uintptr) (wlRect, bool) {
	var r winRect
	hr, _, _ := procDwmGetWindowAttribute.Call(hwnd, wlDWMWAExtendedFrame, uintptr(unsafe.Pointer(&r)), unsafe.Sizeof(r))
	if int32(uint32(hr)) < 0 {
		return wlRect{}, false
	}
	out := r.toWl()
	if out.Right <= out.Left || out.Bottom <= out.Top {
		return wlRect{}, false
	}
	return out, true
}

// winVisibleBounds returns DWM's extended frame bounds, falling back to
// GetWindowRect when DWM has none.
func winVisibleBounds(hwnd uintptr) wlRect {
	window, _ := winGetWindowRect(hwnd)
	if ext, ok := winDwmBounds(hwnd); ok {
		return ext
	}
	return window
}

func winGetWindowPlacement(hwnd uintptr) (winWindowPlacement, bool) {
	wp := winWindowPlacement{Length: uint32(unsafe.Sizeof(winWindowPlacement{}))}
	ok, _, _ := procGetWindowPlacement.Call(hwnd, uintptr(unsafe.Pointer(&wp)))
	return wp, ok != 0
}

func winGetWindowText(hwnd uintptr) string {
	length, _, _ := procGetWindowTextLengthW.Call(hwnd)
	if length == 0 {
		return ""
	}
	buf := make([]uint16, int(length)+1)
	n, _, _ := procGetWindowTextW.Call(hwnd, uintptr(unsafe.Pointer(&buf[0])), uintptr(len(buf)))
	if n == 0 {
		return ""
	}
	return syscall.UTF16ToString(buf[:n])
}

func winGetClassName(hwnd uintptr) string {
	var buf [64]uint16
	n, _, _ := procGetClassNameW.Call(hwnd, uintptr(unsafe.Pointer(&buf[0])), uintptr(len(buf)))
	if n == 0 {
		return ""
	}
	return syscall.UTF16ToString(buf[:n])
}

func winThreadProcessID(hwnd uintptr) uint32 {
	var pid uint32
	procGetWindowThreadProcessId.Call(hwnd, uintptr(unsafe.Pointer(&pid)))
	return pid
}

func winGetCurrentProcessID() uint32 {
	r, _, _ := procGetCurrentProcessId.Call()
	return uint32(r)
}

// winEnumMu serializes EnumWindows/EnumDisplayMonitors, whose callbacks share
// one Go function pointer.
var winEnumMu sync.Mutex

var (
	winEnumWindowsFn func(hwnd uintptr) bool
	winEnumMonitorFn func(mon uintptr) bool
	winEnumWindowsCB = syscall.NewCallback(func(hwnd, lparam uintptr) uintptr {
		if winEnumWindowsFn != nil && !winEnumWindowsFn(hwnd) {
			return 0
		}
		return 1
	})
	winEnumMonitorCB = syscall.NewCallback(func(mon, hdc, rect, lparam uintptr) uintptr {
		if winEnumMonitorFn != nil && !winEnumMonitorFn(mon) {
			return 0
		}
		return 1
	})
)

func winEnumWindows(fn func(hwnd uintptr) bool) {
	winEnumMu.Lock()
	defer winEnumMu.Unlock()
	winEnumWindowsFn = fn
	procEnumWindows.Call(winEnumWindowsCB, 0)
	winEnumWindowsFn = nil
}

func winMonitorDisplay(mon uintptr) (winDisplay, bool) {
	var info winMonitorInfoEx
	info.CbSize = uint32(unsafe.Sizeof(info))
	ok, _, _ := procGetMonitorInfoW.Call(mon, uintptr(unsafe.Pointer(&info)))
	if ok == 0 {
		return winDisplay{}, false
	}
	device := syscall.UTF16ToString(info.SzDevice[:])
	return winDisplay{device: device, frame: info.RcMonitor.toWl(), work: info.RcWork.toWl()}, true
}

// winDisplay is one connected monitor: device name plus frame and work area.
type winDisplay struct {
	device string
	frame  wlRect
	work   wlRect
}

func winDisplays() []winDisplay {
	var out []winDisplay
	winEnumMu.Lock()
	winEnumMonitorFn = func(mon uintptr) bool {
		if d, ok := winMonitorDisplay(mon); ok {
			out = append(out, d)
		}
		return true
	}
	procEnumDisplayMonitors.Call(0, 0, winEnumMonitorCB, 0)
	winEnumMonitorFn = nil
	winEnumMu.Unlock()
	return out
}

// winNearestDisplay returns the monitor nearest hwnd.
func winNearestDisplay(hwnd uintptr) (winDisplay, bool) {
	mon, _, _ := procMonitorFromWindow.Call(hwnd, wlMONITORDefaultToNearest)
	if mon == 0 {
		return winDisplay{}, false
	}
	return winMonitorDisplay(mon)
}

// winNearestDisplayWork returns the work area of the monitor nearest hwnd.
func winNearestDisplayWork(hwnd uintptr) (wlRect, bool) {
	d, ok := winNearestDisplay(hwnd)
	return d.work, ok
}

func winCursorPoint() (int, int, bool) {
	var p winPoint
	ok, _, _ := procGetCursorPos.Call(uintptr(unsafe.Pointer(&p)))
	return int(p.X), int(p.Y), ok != 0
}

func winIsDesktopOrShell(hwnd uintptr) bool {
	desktop, _, _ := procGetDesktopWindow.Call()
	shell, _, _ := procGetShellWindow.Call()
	if hwnd == desktop || hwnd == shell {
		return true
	}
	name := winGetClassName(hwnd)
	for _, shellClass := range []string{"Progman", "WorkerW", "Shell_TrayWnd", "Shell_SecondaryTrayWnd"} {
		if strings.EqualFold(name, shellClass) {
			return true
		}
	}
	return false
}

func winOwnedByAnother(hwnd uintptr) bool {
	walk, _, _ := procGetAncestor.Call(hwnd, wlGA_ROOTOWNER)
	if walk == 0 {
		return true
	}
	for {
		popup, _, _ := procGetLastActivePopup.Call(walk)
		if popup == walk {
			break
		}
		if winIsWindowVisible(popup) {
			break
		}
		walk = popup
	}
	return walk != hwnd
}

func winGetAncestorRoot(hwnd uintptr) uintptr {
	a, _, _ := procGetAncestor.Call(hwnd, wlGA_ROOT)
	if a != 0 {
		return a
	}
	return hwnd
}

func winForegroundWindow() uintptr {
	h, _, _ := procGetForegroundWindow.Call()
	return h
}

func winSetForegroundWindow(hwnd uintptr) {
	if hwnd != 0 {
		procSetForegroundWindow.Call(hwnd)
	}
}

func winProcessPath(pid uint32) string {
	if pid == 0 {
		return ""
	}
	h, _, _ := procOpenProcess.Call(0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */, 0, uintptr(pid))
	if h == 0 {
		return ""
	}
	defer procCloseHandle.Call(h)
	var buf [2048]uint16
	size := uint32(len(buf))
	ok, _, _ := procQueryFullProcessImageNameW.Call(h, 0, uintptr(unsafe.Pointer(&buf[0])), uintptr(unsafe.Pointer(&size)))
	if ok == 0 || size == 0 {
		return ""
	}
	return syscall.UTF16ToString(buf[:size])
}

var (
	iidIPropertyStore = comGUID{
		0x886d8eeb, 0x8cf2, 0x4446,
		[8]byte{0x8d, 0x02, 0xcd, 0xba, 0x1d, 0xbd, 0xcf, 0x99},
	}
	pkeyAppUserModelID = struct {
		FmtID comGUID
		PID   uint32
	}{
		FmtID: comGUID{0x9f4c2855, 0x9f79, 0x4b39, [8]byte{0xa8, 0xd0, 0xe1, 0xd4, 0x2d, 0xe1, 0xd5, 0xf3}},
		PID:   5,
	}
)

type winPropVariant struct {
	Vt  uint16
	R1  uint16
	R2  uint16
	R3  uint16
	Val uintptr
}

func winUTF16PtrString(p uintptr, limit int) string {
	if p == 0 {
		return ""
	}
	var out []uint16
	for i := 0; i < limit; i++ {
		c := *(*uint16)(unsafe.Add(nativePtr(p), i*2))
		if c == 0 {
			break
		}
		out = append(out, c)
	}
	return string(syscall.UTF16ToString(out))
}

// winAppUserModelID reads PKEY_AppUserModel_ID from the window's property
// store. Errors or absent values yield "".
func winAppUserModelID(hwnd uintptr) string {
	var store uintptr
	hr, _, _ := procSHGetPropertyStoreForWindow.Call(hwnd,
		uintptr(unsafe.Pointer(&iidIPropertyStore)), uintptr(unsafe.Pointer(&store)))
	if int32(uint32(hr)) < 0 || store == 0 {
		return ""
	}
	defer comRelease(store)
	var pv winPropVariant
	hr = comCall(store, 5, /* IPropertyStore::GetValue */
		uintptr(unsafe.Pointer(&pkeyAppUserModelID)), uintptr(unsafe.Pointer(&pv)))
	result := ""
	if int32(uint32(hr)) >= 0 && pv.Vt == 31 /* VT_LPWSTR */ && pv.Val != 0 {
		result = winUTF16PtrString(pv.Val, 2048)
	}
	procPropVariantClear.Call(uintptr(unsafe.Pointer(&pv)))
	return result
}

func winFileDescription(path string) string {
	result := ""
	if path != "" {
		p, err := syscall.UTF16PtrFromString(path)
		if err == nil {
			var unused uint32
			bytes, _, _ := procGetFileVersionInfoSizeW.Call(uintptr(unsafe.Pointer(p)), uintptr(unsafe.Pointer(&unused)))
			if bytes != 0 {
				data := make([]byte, bytes)
				ok, _, _ := procGetFileVersionInfoW.Call(uintptr(unsafe.Pointer(p)), 0, bytes, uintptr(unsafe.Pointer(&data[0])))
				if ok != 0 {
					var transPtr uintptr
					var transLen uint32
					transKey, _ := syscall.UTF16PtrFromString(`\VarFileInfo\Translation`)
					qok, _, _ := procVerQueryValueW.Call(uintptr(unsafe.Pointer(&data[0])),
						uintptr(unsafe.Pointer(transKey)), uintptr(unsafe.Pointer(&transPtr)), uintptr(unsafe.Pointer(&transLen)))
					if qok != 0 && transPtr != 0 && transLen >= 4 {
						lang := *(*uint16)(nativePtr(transPtr))
						codepage := *(*uint16)(unsafe.Add(nativePtr(transPtr), 2))
						key, _ := syscall.UTF16PtrFromString(fmt.Sprintf(`\StringFileInfo\%04x%04x\FileDescription`, lang, codepage))
						var descPtr uintptr
						var descLen uint32
						dok, _, _ := procVerQueryValueW.Call(uintptr(unsafe.Pointer(&data[0])),
							uintptr(unsafe.Pointer(key)), uintptr(unsafe.Pointer(&descPtr)), uintptr(unsafe.Pointer(&descLen)))
						if dok != 0 && descPtr != 0 && descLen != 0 {
							result = winUTF16PtrString(descPtr, 1024)
						}
					}
				}
			}
		}
	}
	if result == "" {
		slash := strings.LastIndexAny(path, `\/`)
		start := 0
		if slash >= 0 {
			start = slash + 1
		}
		dot := strings.LastIndexByte(path, '.')
		if dot < start {
			dot = len(path)
		}
		result = path[start:dot]
	}
	return result
}

func winShellExecuteOpen(target string) bool {
	if target == "" {
		return false
	}
	verb, _ := syscall.UTF16PtrFromString("open")
	file, err := syscall.UTF16PtrFromString(target)
	if err != nil {
		return false
	}
	r, _, _ := procShellExecuteW.Call(0, uintptr(unsafe.Pointer(verb)), uintptr(unsafe.Pointer(file)), 0, 0, 1 /* SW_SHOWNORMAL */)
	return r > 32
}

func winPostClose(hwnd uintptr) {
	if hwnd != 0 {
		procPostMessageW.Call(hwnd, wlWMClose, 0, 0)
	}
}

func winDwmCloaked(hwnd uintptr) bool {
	var cloaked uint32
	hr, _, _ := procDwmGetWindowAttribute.Call(hwnd, wlDWMWACloaked, uintptr(unsafe.Pointer(&cloaked)), unsafe.Sizeof(cloaked))
	return int32(uint32(hr)) >= 0 && cloaked != 0
}
