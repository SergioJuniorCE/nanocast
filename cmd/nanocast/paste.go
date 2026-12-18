package main

// pasteRequest describes one paste into another application. When text is
// non-nil the helper writes it to the clipboard first (optionally restoring
// the previous plain-text clipboard afterwards); otherwise it pastes the
// clipboard as-is.
type pasteRequest struct {
	l          *launcher
	target     uintptr
	text       *string
	restore    bool
	hide       func()
	backspaces int
	leftArrows int
}

// pasteTextIntoPrevious pastes text into the window remembered before the
// palette opened, hiding the panel through l.hide.
func pasteTextIntoPrevious(l *launcher, text string, restore bool, leftArrows, backspaces int) bool {
	if l == nil {
		return false
	}
	return pasteInto(pasteRequest{
		l:       l,
		target:  l.previousWindow(),
		text:    &text,
		restore: restore,
		hide: func() {
			if l.hide != nil {
				l.hide()
			}
		},
		backspaces: backspaces,
		leftArrows: leftArrows,
	})
}

// pasteKey is one synthetic keyboard input: a virtual key and KEYEVENTF flags.
type pasteKey struct {
	vk    uint16
	flags uint32
}

const (
	pasteKeyUp       = 0x0002 // KEYEVENTF_KEYUP
	pasteKeyExtended = 0x0001 // KEYEVENTF_EXTENDEDKEY
)

const vkV = 'V'

// ctrlKeySequence returns the four key events for Ctrl+<vk>.
func ctrlKeySequence(vk uint16) []pasteKey {
	return []pasteKey{
		{vkControl, 0},
		{vk, 0},
		{vk, pasteKeyUp},
		{vkControl, pasteKeyUp},
	}
}

// pasteKeySequence returns the backspaces, Ctrl+V and left arrows in the order
// snippets and dictation have always used.
func pasteKeySequence(backspaces, leftArrows int) []pasteKey {
	backspaces = max(0, backspaces)
	leftArrows = max(0, leftArrows)
	out := make([]pasteKey, 0, backspaces*2+4+leftArrows*2)
	for i := 0; i < backspaces; i++ {
		out = append(out, pasteKey{vkBack, 0}, pasteKey{vkBack, pasteKeyUp})
	}
	out = append(out, ctrlKeySequence(vkV)...)
	for i := 0; i < leftArrows; i++ {
		out = append(out, pasteKey{vkLeft, pasteKeyExtended}, pasteKey{vkLeft, pasteKeyExtended | pasteKeyUp})
	}
	return out
}
