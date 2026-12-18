//go:build windows

package main

// UI Automation fallback for menu bars that are not classic HMENU menus
// (WinForms, WPF), ported from src/menuautomation.h. Runs on a worker thread
// and releases every COM object before returning.

import (
	"syscall"
	"time"
	"unicode/utf16"
	"unsafe"
)

const (
	uiaWalkBudget       = time.Second
	uiaInvokeBudget     = 2 * time.Second
	uiaMaxNodes         = 4000
	uiaMenuBarControl   = 50010
	uiaMenuControl      = 50009
	uiaMenuItemControl  = 50011
	uiaSeparatorControl = 50038
	uiaControlTypeProp  = 30003
	uiaExpandCollapseID = 10005
	uiaInvokePatternID  = 10000
	uiaTreeDescendants  = 4
)

var (
	menuAutoOle32    = syscall.NewLazyDLL("ole32.dll")
	menuAutoOleAut32 = syscall.NewLazyDLL("oleaut32.dll")

	procMenuAutoCoInitializeEx          = menuAutoOle32.NewProc("CoInitializeEx")
	procMenuAutoCoUninitialize          = menuAutoOle32.NewProc("CoUninitialize")
	procMenuAutoCoCreateInstance        = menuAutoOle32.NewProc("CoCreateInstance")
	procMenuAutoCoFreeUnusedLibrariesEx = menuAutoOle32.NewProc("CoFreeUnusedLibrariesEx")
	procMenuAutoSysFreeString           = menuAutoOleAut32.NewProc("SysFreeString")
)

var (
	clsidMenuCUIAutomation8 = comGUID{0xe22ad333, 0xb25f, 0x460c, [8]byte{0x83, 0xd0, 0x05, 0x81, 0x10, 0x73, 0x95, 0xc9}}
	clsidMenuCUIAutomation  = comGUID{0xff48dba4, 0x60ef, 0x4201, [8]byte{0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e}}
	iidMenuIUIAutomation    = comGUID{0x30cbe57d, 0xd9d0, 0x452a, [8]byte{0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee}}
	iidMenuIUIAutomation2   = comGUID{0x34723aff, 0x0c9d, 0x49d0, [8]byte{0x98, 0x96, 0x7a, 0xb5, 0x2d, 0xf8, 0xcd, 0x8a}}
	iidMenuExpandCollapse   = comGUID{0x619be086, 0x1f4e, 0x4ee4, [8]byte{0xba, 0xfa, 0x21, 0x01, 0x28, 0x73, 0x87, 0x30}}
	iidMenuInvoke           = comGUID{0xfb377fbe, 0x8ea6, 0x46d5, [8]byte{0x9c, 0x73, 0x64, 0x99, 0x64, 0x2d, 0x30, 0x59}}
)

// menuVariant matches the 24-byte VARIANT layout on Windows x64; only VT_I4
// is passed to CreatePropertyCondition.
type menuVariant struct {
	vt    uint16
	r1    uint16
	r2    uint16
	r3    uint16
	val   uint64
	extra uint64
}

func menuAutoFailed(r uintptr) bool { return int32(uint32(r)) < 0 }

func menuBSTRText(b uintptr) string {
	if b == 0 {
		return ""
	}
	defer procMenuAutoSysFreeString.Call(b)
	p := nativePtr(b)
	byteLen := *(*uint32)(unsafe.Add(p, -4))
	chars := int(byteLen / 2)
	if chars <= 0 {
		return ""
	}
	return string(utf16.Decode(unsafe.Slice((*uint16)(p), chars)))
}

func menuElementName(el uintptr) string {
	var b uintptr
	if menuAutoFailed(comCall(el, 23, uintptr(unsafe.Pointer(&b)))) {
		return ""
	}
	return menuBSTRText(b)
}

func menuElementAccelerator(el uintptr) string {
	var b uintptr
	if menuAutoFailed(comCall(el, 24, uintptr(unsafe.Pointer(&b)))) {
		return ""
	}
	return menuBSTRText(b)
}

func menuElementType(el uintptr) int32 {
	var typ int32
	if menuAutoFailed(comCall(el, 21, uintptr(unsafe.Pointer(&typ)))) {
		return 0
	}
	return typ
}

func menuElementBool(el uintptr, vtableIndex int, fallback bool) bool {
	var value int32
	if menuAutoFailed(comCall(el, vtableIndex, uintptr(unsafe.Pointer(&value)))) {
		return fallback
	}
	return value != 0
}

func menuCreateAutomation() uintptr {
	var uia uintptr
	hr, _, _ := procMenuAutoCoCreateInstance.Call(
		uintptr(unsafe.Pointer(&clsidMenuCUIAutomation8)), 0, 1,
		uintptr(unsafe.Pointer(&iidMenuIUIAutomation)), uintptr(unsafe.Pointer(&uia)),
	)
	if menuAutoFailed(hr) || uia == 0 {
		uia = 0
		hr, _, _ = procMenuAutoCoCreateInstance.Call(
			uintptr(unsafe.Pointer(&clsidMenuCUIAutomation)), 0, 1,
			uintptr(unsafe.Pointer(&iidMenuIUIAutomation)), uintptr(unsafe.Pointer(&uia)),
		)
		if menuAutoFailed(hr) || uia == 0 {
			return 0
		}
	}
	var timed uintptr
	if hr := comCall(uia, 0, uintptr(unsafe.Pointer(&iidMenuIUIAutomation2)), uintptr(unsafe.Pointer(&timed))); !menuAutoFailed(hr) && timed != 0 {
		comCall(timed, 61, 200) // put_ConnectionTimeout
		comCall(timed, 63, 200) // put_TransactionTimeout
		comRelease(timed)
	}
	return uia
}

func menuFindMenuBar(uia, root uintptr) uintptr {
	variant := menuVariant{vt: 3, val: uint64(uiaMenuBarControl)}
	var condition uintptr
	hr := comCall(uia, 23, uiaControlTypeProp, uintptr(unsafe.Pointer(&variant)), uintptr(unsafe.Pointer(&condition)))
	if menuAutoFailed(hr) || condition == 0 {
		return 0
	}
	var bar uintptr
	hr = comCall(root, 5, uiaTreeDescendants, condition, uintptr(unsafe.Pointer(&bar)))
	comRelease(condition)
	if menuAutoFailed(hr) {
		return 0
	}
	return bar
}

func menuWalkerFirstChild(tree, parent uintptr) uintptr {
	var child uintptr
	if menuAutoFailed(comCall(tree, 4, parent, uintptr(unsafe.Pointer(&child)))) {
		return 0
	}
	return child
}

func menuWalkerNextSibling(tree, element uintptr) uintptr {
	var next uintptr
	if menuAutoFailed(comCall(tree, 6, element, uintptr(unsafe.Pointer(&next)))) {
		return 0
	}
	return next
}

type menuUIAWalker struct {
	tree     uintptr
	deadline time.Time
	nodes    int
}

func (w *menuUIAWalker) done() bool {
	return time.Now().After(w.deadline) || w.nodes >= uiaMaxNodes
}

// menuForEachMenuChild calls visit for each MenuItem/Separator under parent,
// looking through submenu Menu containers without adding a path segment.
func menuForEachMenuChild(tree, parent uintptr, visit func(uintptr) bool, depth int) bool {
	if depth > 4 {
		return true
	}
	child := menuWalkerFirstChild(tree, parent)
	for child != 0 {
		typ := menuElementType(child)
		keepGoing := true
		if typ == uiaMenuControl {
			keepGoing = menuForEachMenuChild(tree, child, visit, depth+1)
		} else if typ == uiaMenuItemControl || typ == uiaSeparatorControl {
			keepGoing = visit(child)
		}
		var next uintptr
		if keepGoing {
			next = menuWalkerNextSibling(tree, child)
		}
		comRelease(child)
		if !keepGoing {
			return false
		}
		child = next
	}
	return true
}

func menuReadItems(w *menuUIAWalker, parent uintptr, depth int, out *[]menuNode) {
	if depth >= menuSearchMaxDepth {
		return
	}
	visit := func(el uintptr) bool {
		if w.done() {
			return false
		}
		w.nodes++
		typ := menuElementType(el)
		enabled := menuElementBool(el, 28, true) // get_CurrentIsEnabled
		node := menuNode{
			Title:     menuElementName(el),
			Shortcut:  menuElementAccelerator(el),
			Enabled:   enabled,
			Hidden:    menuElementBool(el, 38, false), // get_CurrentIsOffscreen
			Separator: typ == uiaSeparatorControl,
			UIA:       true,
			CanPress:  enabled,
		}
		var expandable uintptr
		state := int32(3) // ExpandCollapseState_LeafNode
		hasChildrenRole := false
		if hr := comCall(el, 14, uiaExpandCollapseID, uintptr(unsafe.Pointer(&iidMenuExpandCollapse)), uintptr(unsafe.Pointer(&expandable))); !menuAutoFailed(hr) && expandable != 0 {
			if hr2 := comCall(expandable, 5, uintptr(unsafe.Pointer(&state))); !menuAutoFailed(hr2) && state != 3 {
				hasChildrenRole = true
			}
		}
		node.HasSubmenu = hasChildrenRole
		if hasChildrenRole {
			expandedByUs := false
			if state != 1 && !menuAutoFailed(comCall(expandable, 3)) { // Expand
				expandedByUs = true
				// Some providers populate the submenu just after Expand returns.
				probe := menuWalkerFirstChild(w.tree, el)
				if probe != 0 {
					comRelease(probe)
				} else {
					for attempt := 0; attempt < 4 && !w.done(); attempt++ {
						time.Sleep(10 * time.Millisecond)
						probe = menuWalkerFirstChild(w.tree, el)
						if probe != 0 {
							comRelease(probe)
							break
						}
					}
				}
			}
			menuReadItems(w, el, depth+1, &node.Children)
			if expandedByUs {
				comCall(expandable, 4) // Collapse
			}
		} else if !node.Separator {
			var invoke uintptr
			if hr := comCall(el, 14, uiaInvokePatternID, uintptr(unsafe.Pointer(&iidMenuInvoke)), uintptr(unsafe.Pointer(&invoke))); !menuAutoFailed(hr) && invoke != 0 {
				node.CanPress = true
				comRelease(invoke)
			} else {
				node.CanPress = false
			}
		}
		if expandable != 0 {
			comRelease(expandable)
		}
		*out = append(*out, node)
		return !w.done()
	}
	menuForEachMenuChild(w.tree, parent, visit, 0)
}

func menuGetWalker(uia uintptr) uintptr {
	var tree uintptr
	if hr := comCall(uia, 14, uintptr(unsafe.Pointer(&tree))); menuAutoFailed(hr) || tree == 0 {
		tree = 0
		if hr2 := comCall(uia, 16, uintptr(unsafe.Pointer(&tree))); menuAutoFailed(hr2) {
			tree = 0
		}
	}
	return tree
}

func walkUiaMenu(hwnd uintptr) ([]menuItem, bool) {
	if !menuIsWindowPlatform(hwnd) {
		return nil, false
	}
	menuAutoCoInit, _, _ := procMenuAutoCoInitializeEx.Call(0, 0) // COINIT_MULTITHREADED
	if menuAutoFailed(menuAutoCoInit) {
		return nil, false
	}
	defer procMenuAutoCoUninitialize.Call()
	defer procMenuAutoCoFreeUnusedLibrariesEx.Call(0, 0)

	uia := menuCreateAutomation()
	if uia == 0 {
		return nil, false
	}
	defer comRelease(uia)
	var root uintptr
	if hr := comCall(uia, 6, hwnd, uintptr(unsafe.Pointer(&root))); menuAutoFailed(hr) || root == 0 {
		return nil, false
	}
	defer comRelease(root)
	bar := menuFindMenuBar(uia, root)
	if bar == 0 {
		return nil, false
	}
	defer comRelease(bar)
	tree := menuGetWalker(uia)
	if tree == 0 {
		return nil, true
	}
	defer comRelease(tree)
	w := &menuUIAWalker{tree: tree, deadline: time.Now().Add(uiaWalkBudget)}
	var roots []menuNode
	menuReadItems(w, bar, 0, &roots)
	return collectMenuItems(roots), true
}

func menuFindNamedChild(tree, parent uintptr, want string, visit func(uintptr) bool, depth int) bool {
	if depth > 4 {
		return false
	}
	found := false
	check := func(child uintptr) bool {
		if menuElementName(child) != want {
			return true
		}
		found = visit(child)
		return !found
	}
	el := menuWalkerFirstChild(tree, parent)
	for el != 0 && !found {
		typ := menuElementType(el)
		if typ == uiaMenuControl {
			found = menuFindNamedChild(tree, el, want, visit, depth+1)
		} else if typ == uiaMenuItemControl {
			found = !check(el)
		}
		if found {
			break
		}
		next := menuWalkerNextSibling(tree, el)
		comRelease(el)
		el = next
	}
	if el != 0 {
		comRelease(el)
	}
	return found
}

func menuInvokeFrom(tree, parent uintptr, path []string, index int, deadline time.Time, expanded *[]uintptr) bool {
	if time.Now().After(deadline) {
		return false
	}
	last := index+1 == len(path)
	visit := func(child uintptr) bool {
		if last {
			if !menuElementBool(child, 28, true) {
				return false
			}
			var invoke uintptr
			done := false
			if hr := comCall(child, 14, uiaInvokePatternID, uintptr(unsafe.Pointer(&iidMenuInvoke)), uintptr(unsafe.Pointer(&invoke))); !menuAutoFailed(hr) && invoke != 0 {
				done = !menuAutoFailed(comCall(invoke, 3))
				comRelease(invoke)
			}
			return done
		}
		var ec uintptr
		if hr := comCall(child, 14, uiaExpandCollapseID, uintptr(unsafe.Pointer(&iidMenuExpandCollapse)), uintptr(unsafe.Pointer(&ec))); menuAutoFailed(hr) || ec == 0 {
			return false
		}
		state := int32(3)
		if hr := comCall(ec, 5, uintptr(unsafe.Pointer(&state))); menuAutoFailed(hr) || state == 3 {
			comRelease(ec)
			return false
		}
		expandedByUs := false
		if state != 1 {
			if menuAutoFailed(comCall(ec, 3)) {
				comRelease(ec)
				return false
			}
			expandedByUs = true
			*expanded = append(*expanded, ec)
		} else {
			comRelease(ec)
		}
		if menuInvokeFrom(tree, child, path, index+1, deadline, expanded) {
			return true
		}
		if expandedByUs {
			top := (*expanded)[len(*expanded)-1]
			comCall(top, 4)
			comRelease(top)
			*expanded = (*expanded)[:len(*expanded)-1]
		}
		return false
	}
	return menuFindNamedChild(tree, parent, path[index], visit, 0)
}

func invokeUiaMenu(hwnd uintptr, parents []string, title string) bool {
	if hwnd == 0 || title == "" || !menuIsWindowPlatform(hwnd) {
		return false
	}
	menuAutoCoInit, _, _ := procMenuAutoCoInitializeEx.Call(0, 0)
	if menuAutoFailed(menuAutoCoInit) {
		return false
	}
	defer procMenuAutoCoUninitialize.Call()
	defer procMenuAutoCoFreeUnusedLibrariesEx.Call(0, 0)

	uia := menuCreateAutomation()
	if uia == 0 {
		return false
	}
	defer comRelease(uia)
	var root uintptr
	if hr := comCall(uia, 6, hwnd, uintptr(unsafe.Pointer(&root))); menuAutoFailed(hr) || root == 0 {
		return false
	}
	defer comRelease(root)
	bar := menuFindMenuBar(uia, root)
	if bar == 0 {
		return false
	}
	defer comRelease(bar)
	tree := menuGetWalker(uia)
	if tree == 0 {
		return false
	}
	defer comRelease(tree)
	path := append(append([]string(nil), parents...), title)
	var expanded []uintptr
	ok := menuInvokeFrom(tree, bar, path, 0, time.Now().Add(uiaInvokeBudget), &expanded)
	for i := len(expanded) - 1; i >= 0; i-- {
		comCall(expanded[i], 4)
		comRelease(expanded[i])
	}
	return ok
}

func invokeUIAItemPlatform(hwnd uintptr, parents []string, title string) bool {
	return invokeUiaMenu(hwnd, parents, title)
}
