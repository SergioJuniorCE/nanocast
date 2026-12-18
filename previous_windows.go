//go:build windows

package main

// capturePreviousWindow records the foreground window before the palette
// takes focus. It runs once from (*launcher).show; features read the stored
// HWND through l.previousWindow().
func (l *launcher) capturePreviousWindow() {
	fg := winForegroundWindow()
	if fg == 0 {
		return
	}
	var self uintptr
	if l.panel != nil {
		self = l.panel.NativeHandle()
	}
	l.rememberPreviousCandidate(fg, self, winThreadProcessID(fg), winGetCurrentProcessID())
}
