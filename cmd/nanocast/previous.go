package main

// previousWindow returns the foreground window remembered when the palette
// last opened. Features hand focus and pastes back to it after hiding.
func (l *launcher) previousWindow() uintptr {
	if l == nil {
		return 0
	}
	return l.previousHWND.Load()
}

// rememberPreviousCandidate stores fg as the previous window when it is a
// real window outside NanoCast's own process (or not the panel handle).
func (l *launcher) rememberPreviousCandidate(fg, self uintptr, fgPID, selfPID uint32) {
	if previousWindowCandidate(fg, self, fgPID, selfPID) {
		l.previousHWND.Store(fg)
	}
}

func previousWindowCandidate(fg, self uintptr, fgPID, selfPID uint32) bool {
	if fg == 0 {
		return false
	}
	if self != 0 && fg == self {
		return false
	}
	if fgPID != 0 && fgPID == selfPID {
		return false
	}
	return true
}
