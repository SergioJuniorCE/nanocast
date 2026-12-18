//go:build windows

package main

import (
	"strings"
	"syscall"
	"unicode/utf16"
	"unsafe"
)

var (
	menuUser32   = syscall.NewLazyDLL("user32.dll")
	menuKernel32 = syscall.NewLazyDLL("kernel32.dll")

	procMenuIsWindow             = menuUser32.NewProc("IsWindow")
	procMenuGetMenu              = menuUser32.NewProc("GetMenu")
	procMenuGetMenuItemCount     = menuUser32.NewProc("GetMenuItemCount")
	procMenuGetMenuItemInfoW     = menuUser32.NewProc("GetMenuItemInfoW")
	procMenuGetMenuStringW       = menuUser32.NewProc("GetMenuStringW")
	procMenuGetSystemMenu        = menuUser32.NewProc("GetSystemMenu")
	procMenuPostMessageW         = menuUser32.NewProc("PostMessageW")
	procMenuGetForegroundWindow  = menuUser32.NewProc("GetForegroundWindow")
	procMenuGetWindowThreadPID   = menuUser32.NewProc("GetWindowThreadProcessId")
	procMenuIsIconic             = menuUser32.NewProc("IsIconic")
	procMenuShowWindow           = menuUser32.NewProc("ShowWindow")
	procMenuSetForegroundWindow  = menuUser32.NewProc("SetForegroundWindow")
	procMenuOpenProcess          = menuKernel32.NewProc("OpenProcess")
	procMenuQueryFullProcessName = menuKernel32.NewProc("QueryFullProcessImageNameW")
	procMenuCloseHandle          = menuKernel32.NewProc("CloseHandle")
)

const (
	menuitemInfoMask    = 0x1 | 0x2 | 0x4 | 0x100 // MIIM_STATE | MIIM_ID | MIIM_SUBMENU | MIIM_FTYPE
	menuMFTypeSeparator = 0x800
	menuMFStateDisabled = 0x3
	menuMFByPosition    = 0x400
	menuWMSysCommand    = 0x112
	menuWMCommand       = 0x111
	menuSWRestore       = 9
)

// menuItemInfoW matches MENUITEMINFOW on Windows x64.
type menuItemInfoW struct {
	CbSize       uint32
	FMask        uint32
	FType        uint32
	FState       uint32
	WID          uint32
	HSubMenu     uintptr
	HbmChecked   uintptr
	HbmUnchecked uintptr
	DwItemData   uintptr
	DwTypeData   uintptr
	Cch          uint32
	HbmItem      uintptr
}

var menuCapturedTarget uintptr

// captureMenuTargetPlatform remembers the window in front before the palette
// opens, so Search Menu Items can walk and later restore it.
func (l *launcher) captureMenuTarget() {
	fg, _, _ := procMenuGetForegroundWindow.Call()
	if fg != 0 {
		if l.panel != nil && fg == l.panel.NativeHandle() {
			return
		}
		menuCapturedTarget = fg
	}
}

func menuTargetWindowPlatform() uintptr { return menuCapturedTarget }

func menuIsWindowPlatform(hwnd uintptr) bool {
	if hwnd == 0 {
		return false
	}
	r, _, _ := procMenuIsWindow.Call(hwnd)
	return r != 0
}

func menuWindowPIDPlatform(hwnd uintptr) uint32 {
	if hwnd == 0 {
		return 0
	}
	var pid uint32
	procMenuGetWindowThreadPID.Call(hwnd, uintptr(unsafe.Pointer(&pid)))
	return pid
}

func menuProcessNamePlatform(pid uint32) string {
	if pid == 0 {
		return ""
	}
	const processQueryLimitedInformation = 0x1000
	h, _, _ := procMenuOpenProcess.Call(processQueryLimitedInformation, 0, uintptr(pid))
	if h == 0 {
		return ""
	}
	defer procMenuCloseHandle.Call(h)
	var buf [1024]uint16
	size := uint32(len(buf))
	r, _, _ := procMenuQueryFullProcessName.Call(h, 0, uintptr(unsafe.Pointer(&buf[0])), uintptr(unsafe.Pointer(&size)))
	if r == 0 || size == 0 {
		return ""
	}
	path := syscall.UTF16ToString(buf[:size])
	sep := strings.LastIndexAny(path, `\/`)
	if sep < 0 {
		return path
	}
	return path[sep+1:]
}

func activateMenuTargetPlatform(hwnd uintptr) {
	if hwnd == 0 || !menuIsWindowPlatform(hwnd) {
		return
	}
	if iconic, _, _ := procMenuIsIconic.Call(hwnd); iconic != 0 {
		procMenuShowWindow.Call(hwnd, menuSWRestore)
	}
	procMenuSetForegroundWindow.Call(hwnd)
}

func winMenuText(menu uintptr, index uint32) string {
	length, _, _ := procMenuGetMenuStringW.Call(menu, uintptr(index), 0, 0, menuMFByPosition)
	if int32(length) <= 0 {
		return ""
	}
	buf := make([]uint16, int(length)+1)
	copied, _, _ := procMenuGetMenuStringW.Call(menu, uintptr(index), uintptr(unsafe.Pointer(&buf[0])), uintptr(len(buf)), menuMFByPosition)
	limit := int(int32(copied))
	if limit < 0 {
		limit = 0
	}
	if limit > len(buf) {
		limit = len(buf)
	}
	n := 0
	for n < limit && buf[n] != 0 {
		n++
	}
	return string(utf16.Decode(buf[:n]))
}

func walkWin32MenuLevel(menu uintptr, depth int, system bool, out *[]menuNode) {
	if menu == 0 || depth >= menuSearchMaxDepth {
		return
	}
	count, _, _ := procMenuGetMenuItemCount.Call(menu)
	countInt := int(int32(count))
	for i := 0; i < countInt; i++ {
		var info menuItemInfoW
		info.CbSize = uint32(unsafe.Sizeof(info))
		info.FMask = menuitemInfoMask
		r, _, _ := procMenuGetMenuItemInfoW.Call(menu, uintptr(i), 1, uintptr(unsafe.Pointer(&info)))
		if r == 0 {
			continue
		}
		if info.FType&menuMFTypeSeparator != 0 {
			continue
		}
		label := parseMenuLabel(winMenuText(menu, uint32(i)))
		node := menuNode{
			Title:      label.Title,
			Shortcut:   label.Shortcut,
			Enabled:    info.FState&menuMFStateDisabled == 0,
			CommandID:  uint32(info.WID),
			System:     system,
			HasSubmenu: info.HSubMenu != 0,
		}
		node.CanPress = node.Enabled
		if info.HSubMenu != 0 {
			walkWin32MenuLevel(info.HSubMenu, depth+1, system, &node.Children)
		}
		*out = append(*out, node)
	}
}

// walkWin32Menu walks a window's classic Win32 menu: GetMenu plus its system
// menu as "System" when there is a real menu bar.
func walkWin32Menu(hwnd uintptr) ([]menuItem, bool) {
	if !menuIsWindowPlatform(hwnd) {
		return nil, false
	}
	menu, _, _ := procMenuGetMenu.Call(hwnd)
	if menu == 0 {
		return nil, false
	}
	count, _, _ := procMenuGetMenuItemCount.Call(menu)
	if int(int32(count)) <= 0 {
		return nil, false
	}
	var roots []menuNode
	walkWin32MenuLevel(menu, 0, false, &roots)
	if system, _, _ := procMenuGetSystemMenu.Call(hwnd, 0); system != 0 {
		var children []menuNode
		walkWin32MenuLevel(system, 0, true, &children)
		if len(children) > 0 {
			roots = append(roots, menuNode{Title: "System", HasSubmenu: true, Children: children})
		}
	}
	return collectMenuItems(roots), true
}

func invokeWin32Menu(hwnd uintptr, item menuItem) bool {
	if hwnd == 0 || item.UIA || !menuIsWindowPlatform(hwnd) {
		return false
	}
	if item.System {
		r, _, _ := procMenuPostMessageW.Call(hwnd, menuWMSysCommand, uintptr(item.CommandID), 0)
		return r != 0
	}
	r, _, _ := procMenuPostMessageW.Call(hwnd, menuWMCommand, uintptr(item.CommandID&0xffff), 0)
	return r != 0
}

func invokeWin32Platform(hwnd uintptr, item menuItem) bool {
	return invokeWin32Menu(hwnd, item)
}

func walkMenuTargetPlatform(hwnd uintptr) ([]menuItem, bool) {
	items, hasBar := walkWin32Menu(hwnd)
	if len(items) == 0 {
		uiaItems, uiaBar := walkUiaMenu(hwnd)
		if uiaBar {
			hasBar = true
		}
		if len(items) == 0 {
			items = uiaItems
		}
	}
	return items, hasBar
}
