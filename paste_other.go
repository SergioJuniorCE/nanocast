//go:build !windows

package main

// pasteInto is unavailable outside Windows; text still reaches the clipboard
// and the panel hides as the feature expects.
func pasteInto(req pasteRequest) bool {
	if req.l != nil && req.text != nil && req.l.copyText != nil {
		req.l.copyText(*req.text)
	}
	if req.hide != nil {
		req.hide()
	}
	return false
}

// pasteIntoPreviousApp is unavailable outside Windows; callers keep the
// content on the clipboard.
func pasteIntoPreviousApp(*launcher) bool { return false }
