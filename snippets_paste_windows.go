//go:build windows

package main

import (
	"log"
	"path/filepath"
	"strings"
	"sync"
	"sync/atomic"
	"syscall"
	"time"
	"unicode/utf16"
	"unsafe"

	"github.com/egoist/mygo"
	"golang.org/x/sys/windows"
)

// ---- Previous-app tracking and paste ----

var (
	snippetUser32 = windows.NewLazySystemDLL("user32.dll")
	snippetKernel = windows.NewLazySystemDLL("kernel32.dll")
	snippetOle32  = windows.NewLazySystemDLL("ole32.dll")

	snippetProcSetForegroundWindow   = snippetUser32.NewProc("SetForegroundWindow")
	snippetProcGetAncestor           = snippetUser32.NewProc("GetAncestor")
	snippetProcKeybdEvent            = snippetUser32.NewProc("keybd_event")
	snippetProcGetAsyncKeyState      = snippetUser32.NewProc("GetAsyncKeyState")
	snippetProcGetKeyState           = snippetUser32.NewProc("GetKeyState")
	snippetProcGetWindowLongPtr      = snippetUser32.NewProc("GetWindowLongPtrW")
	snippetProcSetWindowsHookEx      = snippetUser32.NewProc("SetWindowsHookExW")
	snippetProcUnhookWindowsHookEx   = snippetUser32.NewProc("UnhookWindowsHookEx")
	snippetProcCallNextHookEx        = snippetUser32.NewProc("CallNextHookEx")
	snippetProcClipboardFormatAvail  = snippetUser32.NewProc("IsClipboardFormatAvailable")
	snippetProcClipboardSequence     = snippetUser32.NewProc("GetClipboardSequenceNumber")
	snippetProcGetModuleHandle       = snippetKernel.NewProc("GetModuleHandleW")
	snippetProcCoCreateInstance      = snippetOle32.NewProc("CoCreateInstance")
	snippetProcCoFreeUnusedLibraries = snippetOle32.NewProc("CoFreeUnusedLibraries")
)

var (
	snippetPreviousHWND    uintptr
	snippetLastForeground  uintptr
	snippetLastFocus       uintptr
	snippetElevationCached struct {
		pid      uint32
		elevated bool
		valid    bool
	}
	snippetSelfElevated = -1
)

// snippetRememberPreviousApp records whatever app had focus before NaNoCast's
// panel opened; rows paste into it after hiding the panel.
func snippetRememberPreviousApp() {
	hwnd := uintptr(windows.GetForegroundWindow())
	if hwnd == 0 {
		return
	}
	var pid uint32
	_, _ = windows.GetWindowThreadProcessId(windows.HWND(hwnd), &pid)
	if pid == windows.GetCurrentProcessId() {
		return
	}
	snippetPreviousHWND = hwnd
}

func snippetPreviousApp() uintptr { return snippetPreviousHWND }

func snippetSetForegroundWindow(hwnd uintptr) bool {
	r, _, _ := snippetProcSetForegroundWindow.Call(hwnd)
	return r != 0
}

func snippetGetAncestor(hwnd uintptr, flags uint32) uintptr {
	r, _, _ := snippetProcGetAncestor.Call(hwnd, uintptr(flags))
	return r
}

func snippetKeyEvent(vk uintptr, flags uint32) {
	snippetProcKeybdEvent.Call(vk, 0, uintptr(flags), 0)
}

// snippetPasteInto hands focus to target, hides the panel and sends
// backspaces + Ctrl+V + left arrows. It returns false when focus could not be
// handed back, leaving the clipboard text copied.
func snippetPasteInto(target uintptr, leftArrows, backspaces int, hide func()) bool {
	isWindow := target != 0 && windows.IsWindow(windows.HWND(target))
	back := isWindow && (uintptr(windows.GetForegroundWindow()) == target || snippetSetForegroundWindow(target))
	if hide != nil {
		hide()
	}
	if !back {
		return false
	}
	fg := uintptr(windows.GetForegroundWindow())
	if snippetGetAncestor(fg, 3) != snippetGetAncestor(target, 3) { // GA_ROOTOWNER
		return false
	}
	for i := 0; i < backspaces; i++ {
		snippetKeyEvent(vkBack, 0)
		snippetKeyEvent(vkBack, 0x0002)
	}
	snippetKeyEvent(vkControl, 0)
	snippetKeyEvent('V', 0)
	snippetKeyEvent('V', 0x0002)
	snippetKeyEvent(vkControl, 0x0002)
	for i := 0; i < leftArrows; i++ {
		snippetKeyEvent(vkLeft, 0x0001)        // KEYEVENTF_EXTENDEDKEY
		snippetKeyEvent(vkLeft, 0x0001|0x0002) // up
	}
	return true
}

func snippetPastePrevious(l *launcher, leftArrows, backspaces int) {
	snippetPasteInto(snippetPreviousApp(), leftArrows, backspaces, func() {
		if l.hide != nil {
			l.hide()
		}
	})
}

// ---- Clipboard restore ----

func snippetReadClipboardWin() (string, bool) {
	if r, _, _ := snippetProcClipboardFormatAvail.Call(13); r == 0 { // CF_UNICODETEXT
		return "", false
	}
	return mygo.Clipboard.ReadText(), true
}

func snippetClipboardSequence() uint32 {
	r, _, _ := snippetProcClipboardSequence.Call()
	return uint32(r)
}

// snippetCopyForPaste copies text for a paste, optionally restoring the
// previous plain-text clipboard after 400 ms if nothing else replaced it.
// shortcut: only plain-text clipboard contents are restored; snapshot all
// formats through OLE if images matter.
func snippetCopyForPaste(l *launcher, text string, restore bool) {
	saved, hadSaved := "", false
	if restore {
		saved, hadSaved = snippetReadClipboardWin()
	}
	if l.copyText != nil {
		l.copyText(text)
	}
	if restore && hadSaved {
		seq := snippetClipboardSequence()
		time.AfterFunc(400*time.Millisecond, func() {
			if snippetClipboardSequence() == seq && l.copyText != nil {
				l.copyText(saved)
			}
		})
	}
}

// ---- Keyword hook ----

type snippetHookState struct {
	mu             sync.Mutex
	l              *launcher
	snippets       []Snippet
	matcher        snippetKeywordMatcher
	pendingIndex   int
	pendingDeletes int
	pendingTarget  uintptr
	pendingTimer   *time.Timer
	lastForeground uintptr
	lastFocus      uintptr
}

var snippetUIATouched atomic.Bool

var (
	snippetHook         = snippetHookState{pendingIndex: -1}
	snippetKeyboardHook uintptr
	snippetMouseHook    uintptr
	snippetKeyboardProc uintptr
	snippetMouseProc    uintptr
	snippetInstallHooks = snippetInstallKeywordsHooks
	snippetRemoveHooks  = snippetRemoveKeywordsHooks
)

func snippetHooksEnable(l *launcher) {
	if snippetInstallHooks == nil {
		return
	}
	snippets := snippetLoad(filepath.Join(l.configDir, "snippets.ini"))
	list := make([]snippetKeyword, 0, len(snippets))
	for i := range snippets {
		if snippets[i].Keyword != "" {
			list = append(list, snippetKeyword{snippet: i, value: snippets[i].Keyword})
		}
	}
	snippetHook.mu.Lock()
	snippetHook.l = l
	snippetHook.snippets = snippets
	snippetHook.matcher.update(list)
	snippetHook.pendingIndex = -1
	snippetHook.pendingTarget = 0
	if snippetHook.pendingTimer != nil {
		snippetHook.pendingTimer.Stop()
		snippetHook.pendingTimer = nil
	}
	snippetHook.mu.Unlock()
	_ = windows.CoInitializeEx(0, 2) // COINIT_APARTMENTTHREADED; ignore already-initialized
	if !snippetInstallHooks() {
		snippetHook.mu.Lock()
		snippetHook.snippets = nil
		snippetHook.matcher.update(nil)
		snippetHook.mu.Unlock()
		return
	}
	mygo.App.OnWillQuit(func(*mygo.QuitEvent) { snippetHooksDisable() })
}

func snippetHooksDisable() {
	if snippetRemoveHooks != nil {
		snippetRemoveHooks()
	}
	snippetHook.mu.Lock()
	snippetHook.snippets = nil
	snippetHook.matcher.update(nil)
	snippetHook.pendingIndex = -1
	snippetHook.pendingTarget = 0
	if snippetHook.pendingTimer != nil {
		snippetHook.pendingTimer.Stop()
		snippetHook.pendingTimer = nil
	}
	snippetHook.lastForeground = 0
	snippetHook.lastFocus = 0
	touched := snippetUIATouched.Swap(false)
	snippetHook.mu.Unlock()
	if touched {
		snippetProcCoFreeUnusedLibraries.Call()
	}
}

func snippetInstallKeywordsHooks() bool {
	if snippetKeyboardHook != 0 {
		return true
	}
	snippetKeyboardProc = syscall.NewCallback(snippetKeyboardHookProc)
	snippetMouseProc = syscall.NewCallback(snippetMouseHookProc)
	hmod, _, _ := snippetProcGetModuleHandle.Call(0)
	key, _, _ := snippetProcSetWindowsHookEx.Call(13, snippetKeyboardProc, hmod, 0) // WH_KEYBOARD_LL
	if key == 0 {
		return false
	}
	mouse, _, _ := snippetProcSetWindowsHookEx.Call(14, snippetMouseProc, hmod, 0) // WH_MOUSE_LL
	if mouse == 0 {
		snippetProcUnhookWindowsHookEx.Call(key)
		return false
	}
	snippetKeyboardHook = key
	snippetMouseHook = mouse
	return true
}

func snippetRemoveKeywordsHooks() {
	if snippetKeyboardHook != 0 {
		snippetProcUnhookWindowsHookEx.Call(snippetKeyboardHook)
		snippetKeyboardHook = 0
	}
	if snippetMouseHook != 0 {
		snippetProcUnhookWindowsHookEx.Call(snippetMouseHook)
		snippetMouseHook = 0
	}
}

func snippetCallNextHook(code, wparam, lparam uintptr) uintptr {
	r, _, _ := snippetProcCallNextHookEx.Call(0, code, wparam, lparam)
	return r
}

type snippetKbdLLHookStruct struct {
	VkCode    uint32
	ScanCode  uint32
	Flags     uint32
	Time      uint32
	ExtraInfo uintptr
}

type snippetMouseLLHookStruct struct {
	X         int32
	Y         int32
	MouseData uint32
	Flags     uint32
	Time      uint32
	ExtraInfo uintptr
}

func snippetCancelPending() {
	snippetHook.mu.Lock()
	if snippetHook.pendingIndex >= 0 {
		if snippetHook.pendingTimer != nil {
			snippetHook.pendingTimer.Stop()
			snippetHook.pendingTimer = nil
		}
		snippetHook.pendingIndex = -1
		snippetHook.pendingTarget = 0
	}
	snippetHook.mu.Unlock()
}

func snippetKeyboardHookProc(code, wparam uintptr, lparam unsafe.Pointer) (ret uintptr) {
	lp := uintptr(lparam)
	defer func() {
		if r := recover(); r != nil {
			log.Printf("snippet hook: %v", r)
			ret = snippetCallNextHook(code, wparam, lp)
		}
	}()
	if code != 0 || (wparam != 0x0100 && wparam != 0x0104) || lparam == nil { // HC_ACTION, key down
		return snippetCallNextHook(code, wparam, lp)
	}
	k := (*snippetKbdLLHookStruct)(lparam)
	if k.Flags&0x10 != 0 { // LLKHF_INJECTED
		return snippetCallNextHook(code, wparam, lp)
	}
	snippetCancelPending()

	fg, focus, tid, blocked := snippetForegroundBlocked()
	snippetHook.mu.Lock()
	defer snippetHook.mu.Unlock()
	if fg != snippetHook.lastForeground || focus != snippetHook.lastFocus {
		snippetHook.matcher.reset()
		snippetHook.lastForeground = fg
		snippetHook.lastFocus = focus
	}
	if blocked {
		snippetHook.matcher.reset()
		return snippetCallNextHook(code, wparam, lp)
	}
	vk := k.VkCode
	shortcut := snippetAsyncDown(vkControl) || snippetAsyncDown(vkMenu) ||
		snippetAsyncDown(vkLWin) || snippetAsyncDown(vkRWin) ||
		vk == vkControl || vk == vkLControl || vk == vkRControl ||
		vk == vkMenu || vk == vkLMenu || vk == vkRMenu || vk == vkLWin || vk == vkRWin
	var match snippetKeywordMatch
	matched := false
	if shortcut {
		snippetHook.matcher.process(snippetResetInput(), snippetHookNow())
	} else if snippetIsModifierKey(vk) {
		// modifier: untouched
	} else if vk == vkBack {
		snippetHook.matcher.process(snippetDeleteInput(), snippetHookNow())
	} else if snippetIsKeywordResetKey(vk) {
		snippetHook.matcher.process(snippetResetInput(), snippetHookNow())
	} else {
		var state [256]byte
		if snippetAsyncDown(vkShift) {
			state[vkShift] = 0x80
		}
		if snippetKeyToggled(vkCapital) {
			state[vkCapital] = 1
		}
		var buf [8]uint16
		layout := windows.GetKeyboardLayout(tid)
		n := windows.ToUnicodeEx(vk, k.ScanCode, &state[0], &buf[0], 8, 4, layout)
		if n > 0 {
			decoded := utf16.Decode(buf[:n])
			var b strings.Builder
			for _, r := range decoded {
				if r >= 0x20 && r != 0x7F {
					b.WriteRune(r)
				}
			}
			if b.Len() > 0 {
				match, matched = snippetHook.matcher.process(snippetTextInput(b.String()), snippetHookNow())
			}
		} else if n < 0 {
			snippetHook.matcher.process(snippetResetInput(), snippetHookNow()) // dead key
		}
	}
	if matched && fg != 0 && !snippetUIAPassword() {
		snippetHook.pendingIndex = match.snippet
		snippetHook.pendingDeletes = match.deletionCount
		snippetHook.pendingTarget = fg
		snippetHook.pendingTimer = time.AfterFunc(30*time.Millisecond, snippetKeywordFire)
	}
	return snippetCallNextHook(code, wparam, lp)
}

func snippetMouseHookProc(code, wparam uintptr, lparam unsafe.Pointer) uintptr {
	lp := uintptr(lparam)
	if code == 0 && lparam != nil {
		switch wparam {
		case 0x0201, 0x0204, 0x0207: // left, right, middle button down
			m := (*snippetMouseLLHookStruct)(lparam)
			if m.Flags&0x01 == 0 { // LLMHF_INJECTED
				snippetHook.mu.Lock()
				snippetHook.matcher.reset()
				snippetHook.mu.Unlock()
				snippetCancelPending()
			}
		}
	}
	return snippetCallNextHook(code, wparam, lp)
}

func snippetHookNow() float64 {
	return float64(time.Now().UnixNano()) / 1e9
}

func snippetKeywordFire() {
	snippetHook.mu.Lock()
	index := snippetHook.pendingIndex
	deletes := snippetHook.pendingDeletes
	target := snippetHook.pendingTarget
	l := snippetHook.l
	snippetHook.pendingIndex = -1
	snippetHook.pendingTarget = 0
	snippetHook.pendingTimer = nil
	var snippet Snippet
	ok := index >= 0 && index < len(snippetHook.snippets)
	if ok {
		snippet = snippetHook.snippets[index]
	}
	snippetHook.mu.Unlock()
	if !ok || target == 0 || l == nil || !windows.IsWindow(windows.HWND(target)) {
		return
	}
	fg, _, _, blocked := snippetForegroundBlocked()
	if blocked || fg != target {
		return
	}
	ctx := snippetContextForLauncher(l)
	expanded := snippetExpand(snippet, ctx)
	arrows := 0
	if expanded.CursorOffsetFromEnd != nil {
		arrows = min(*expanded.CursorOffsetFromEnd, 200)
	}
	snippetCopyForPaste(l, expanded.Text, true)
	snippetPasteInto(target, arrows, min(deletes, 256), nil)
}

// ---- Focus / password checks ----

func snippetAsyncDown(vk uint32) bool {
	r, _, _ := snippetProcGetAsyncKeyState.Call(uintptr(vk))
	return uint16(r)&0x8000 != 0
}

func snippetKeyToggled(vk uint32) bool {
	r, _, _ := snippetProcGetKeyState.Call(uintptr(vk))
	return r&1 != 0
}

func snippetProcessElevated(pid uint32) bool {
	process, err := windows.OpenProcess(0x1000, false, pid) // PROCESS_QUERY_LIMITED_INFORMATION
	if err != nil {
		return true
	}
	defer windows.CloseHandle(process)
	var token windows.Token
	elevated := true
	if err := windows.OpenProcessToken(process, 0x0008, &token); err == nil { // TOKEN_QUERY
		var info uint32
		var size uint32
		err := windows.GetTokenInformation(token, 20, (*byte)(unsafe.Pointer(&info)), 4, &size) // TokenElevation
		elevated = err != nil || info != 0
		_ = windows.CloseHandle(windows.Handle(token))
	}
	return elevated
}

func snippetForegroundBlocked() (foreground, focus uintptr, threadID uint32, blocked bool) {
	foreground = uintptr(windows.GetForegroundWindow())
	if foreground == 0 {
		return 0, 0, 0, true
	}
	var pid uint32
	threadID, _ = windows.GetWindowThreadProcessId(windows.HWND(foreground), &pid)
	if pid == windows.GetCurrentProcessId() {
		return foreground, 0, threadID, true
	}
	if !snippetElevationCached.valid || snippetElevationCached.pid != pid {
		snippetElevationCached.pid = pid
		snippetElevationCached.valid = true
		if snippetSelfElevated < 0 {
			if snippetProcessElevated(windows.GetCurrentProcessId()) {
				snippetSelfElevated = 1
			} else {
				snippetSelfElevated = 0
			}
		}
		snippetElevationCached.elevated = snippetSelfElevated == 0 && snippetProcessElevated(pid)
	}
	if snippetElevationCached.elevated {
		return foreground, 0, threadID, true
	}
	var gti windows.GUIThreadInfo
	gti.Size = uint32(unsafe.Sizeof(gti))
	focus = foreground
	if threadID != 0 {
		if err := windows.GetGUIThreadInfo(threadID, &gti); err == nil && gti.Focus != 0 {
			focus = uintptr(gti.Focus)
		}
	}
	var cls [32]uint16
	n, _ := windows.GetClassName(windows.HWND(focus), &cls[0], int32(len(cls)))
	className := syscall.UTF16ToString(cls[:max(0, int(n))])
	style, _, _ := snippetProcGetWindowLongPtr.Call(focus, ^uintptr(15)) // GWL_STYLE = -16
	// shortcut: only Win32 edit controls report a password field; browsers and
	// XAML apps do not, so UI Automation IsPassword covers them below.
	blocked = strings.EqualFold(className, "Edit") && style&0x20 != 0 // ES_PASSWORD
	return foreground, focus, threadID, blocked
}

// ---- UI Automation IsPassword ----

var (
	guidCLSIDCUIAutomation  = windows.GUID{Data1: 0xff48dba4, Data2: 0x60ef, Data3: 0x4201, Data4: [8]byte{0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e}}
	guidCLSIDCUIAutomation8 = windows.GUID{Data1: 0xe22ad333, Data2: 0xb25f, Data3: 0x460c, Data4: [8]byte{0x83, 0xd0, 0x05, 0x81, 0x10, 0x73, 0x95, 0xc9}}
	guidIIDIUIAutomation    = windows.GUID{Data1: 0x30cbe57d, Data2: 0xd9d0, Data3: 0x452a, Data4: [8]byte{0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee}}
	guidIIDIUIAutomation2   = windows.GUID{Data1: 0x34723aff, Data2: 0x0c9d, Data3: 0x49d0, Data4: [8]byte{0x98, 0x96, 0x7a, 0xb5, 0x2d, 0xf8, 0xcd, 0x8a}}
)

func snippetCOMVTable(obj unsafe.Pointer, index int) uintptr {
	vtbl := *(**[1 << 16]uintptr)(obj)
	return vtbl[index]
}

func snippetCOMCall(obj unsafe.Pointer, index int, args ...uintptr) uintptr {
	if obj == nil {
		return 0x80004003
	}
	fn := snippetCOMVTable(obj, index)
	all := make([]uintptr, 0, len(args)+1)
	all = append(all, uintptr(obj))
	all = append(all, args...)
	r, _, _ := syscall.SyscallN(fn, all...)
	return r
}

func snippetCOMFailed(hr uintptr) bool { return int32(uint32(hr)) < 0 }

// snippetUIAPassword asks UI Automation whether the focused element is a
// password field. Created per check and released, so UIA is never held while
// snippets are off.
func snippetCreateUIAutomation() unsafe.Pointer {
	var uia unsafe.Pointer
	for _, clsid := range []*windows.GUID{&guidCLSIDCUIAutomation8, &guidCLSIDCUIAutomation} {
		r, _, _ := snippetProcCoCreateInstance.Call(
			uintptr(unsafe.Pointer(clsid)),
			0,
			1, // CLSCTX_INPROC_SERVER
			uintptr(unsafe.Pointer(&guidIIDIUIAutomation)),
			uintptr(unsafe.Pointer(&uia)),
		)
		if !snippetCOMFailed(r) && uia != nil {
			return uia
		}
	}
	return nil
}

func snippetUIAPassword() bool {
	// CUIAutomation8 supports IUIAutomation2 (the connection/transaction
	// timeouts); the legacy CUIAutomation class is the fallback.
	uia := snippetCreateUIAutomation()
	if uia == nil {
		return false
	}
	snippetUIATouched.Store(true)
	defer snippetCOMCall(uia, 2) // Release

	var timed unsafe.Pointer
	if hr := snippetCOMCall(uia, 0, uintptr(unsafe.Pointer(&guidIIDIUIAutomation2)), uintptr(unsafe.Pointer(&timed))); !snippetCOMFailed(hr) && timed != nil {
		snippetCOMCall(timed, 61, 200) // put_ConnectionTimeout
		snippetCOMCall(timed, 63, 200) // put_TransactionTimeout
		snippetCOMCall(timed, 2)       // Release
	}
	var element unsafe.Pointer
	if hr := snippetCOMCall(uia, 8, uintptr(unsafe.Pointer(&element))); snippetCOMFailed(hr) || element == nil {
		return false
	}
	defer snippetCOMCall(element, 2) // Release
	var value int32
	if hr := snippetCOMCall(element, 35, uintptr(unsafe.Pointer(&value))); snippetCOMFailed(hr) { // get_CurrentIsPassword
		return false
	}
	return value != 0
}

// ---- Test seam: hook functions call this so headless tests avoid installing hooks ----
