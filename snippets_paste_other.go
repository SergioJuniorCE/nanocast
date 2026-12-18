//go:build !windows

package main

func snippetPastePrevious(l *launcher, leftArrows, backspaces int) {
	if l.hide != nil {
		l.hide()
	}
}

func snippetCopyForPaste(l *launcher, text string, restore bool) {
	if l.copyText != nil {
		l.copyText(text)
	}
}

func snippetHooksEnable(l *launcher) {}
