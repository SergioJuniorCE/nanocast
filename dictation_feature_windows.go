//go:build windows

package main

import (
	"log"
	"sync"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

var (
	dictationIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M12 2a3 3 0 0 0-3 3v7a3 3 0 0 0 6 0V5a3 3 0 0 0-3-3Z"/><path d="M19 10v2a7 7 0 0 1-14 0v-2"/><line x1="12" x2="12" y1="19" y2="22"/></svg>`))

	dictationActive   *dictationSource
	dictationTarget   uintptr
	dictationPanel    dictationIndicator
	dictationHookOnce sync.Once
)

func init() {
	registerFeature(feature{
		name: "dictation",
		commands: func(l *launcher) []command {
			settings := dictationLoadSettings()
			if !settings.enabled {
				return nil
			}
			return []command{{
				id:       "nanocast:dictation",
				title:    "Start Dictation",
				keywords: "dictation dictate speech voice microphone",
				icon:     dictationIcon,
				run: func() error {
					dictationToggle(l)
					return nil
				},
			}}
		},
		start: func(l *launcher) {
			dictationHookOnce.Do(func() {
				mygo.App.OnWillQuit(func(*mygo.QuitEvent) {
					if dictationActive != nil {
						dictationActive.cancel()
					}
					dictationPanel.close()
				})
			})
		},
	})
}

func dictationCurrentTarget(l *launcher) uintptr {
	fg := winForegroundWindow()
	panel := uintptr(0)
	if l != nil && l.panel != nil {
		panel = l.panel.NativeHandle()
	}
	if fg != 0 && fg != panel && winThreadProcessID(fg) != winGetCurrentProcessID() {
		return fg
	}
	return l.previousWindow()
}

func dictationRestoreTarget(target uintptr) {
	if wmIsWindow(target) {
		wmSetForegroundWindow(target)
	}
}

func dictationPanelFinish() {
	if dictationActive == nil {
		return
	}
	dictationActive.finish()
	if dictationPanel.visible() {
		dictationPanel.update(dictationIndicatorStatus(dictationStopping), dictationActive.snapshot().display)
	}
}

func dictationPanelCancel() {
	if dictationActive != nil {
		dictationActive.cancel()
	}
}

// applyDictationSettings cancels an active session when settings turn
// dictation off, matching C++ applySettings().
func applyDictationSettings() {
	if dictationActive != nil && !dictationLoadSettings().enabled {
		dictationActive.cancel()
	}
}

func dictationPost(l *launcher, fn func()) {
	if l != nil && l.panel != nil {
		l.panel.Update(fn)
		return
	}
	go mygo.RunOnMain(fn)
}

func dictationApplyUpdate(l *launcher) {
	if dictationActive == nil {
		return
	}
	snap := dictationActive.snapshot()
	if snap.phase != dictationListening && snap.phase != dictationStopping {
		return
	}
	status := dictationIndicatorStatus(snap.phase)
	if !dictationPanel.visible() {
		dictationPanel.show(status, snap.display, dictationPanelFinish, dictationPanelCancel)
	} else {
		dictationPanel.update(status, snap.display)
	}
}

func dictationToggle(l *launcher) {
	if dictationActive != nil {
		dictationPanelFinish()
		return
	}
	settings := dictationLoadSettings()
	if !settings.enabled {
		return
	}
	dictationTarget = dictationCurrentTarget(l)
	source, err := startDictationSource(settings.language,
		func() { dictationPost(l, func() { dictationApplyUpdate(l) }) },
		func(done dictationSourceDone) { dictationPost(l, func() { dictationFinishSession(l, done) }) })
	if err != nil {
		log.Printf("dictation: %v", err)
		dictationTarget = 0
		return
	}
	dictationActive = source
}

func dictationFinishSession(l *launcher, done dictationSourceDone) {
	dictationActive = nil
	dictationPanel.close()
	target := dictationTarget
	dictationTarget = 0
	switch {
	case done.err == dictationErrNone:
		if done.text != "" {
			dictationRestoreTarget(target)
			text := done.text
			pasteInto(pasteRequest{
				l:       l,
				target:  target,
				text:    &text,
				restore: true,
				hide: func() {
					if l != nil && l.hide != nil {
						l.hide()
					}
				},
			})
		} else {
			dictationRestoreTarget(target)
			dictationMessage(mygo.MessageInfo, "No speech was recorded.")
		}
	case done.err != dictationErrCancelled:
		dictationRestoreTarget(target)
		dictationMessage(mygo.MessageWarning, dictationErrorMessage(done.err))
	default:
		dictationRestoreTarget(target)
	}
}

func dictationMessage(kind mygo.MessageType, text string) {
	if _, err := mygo.Dialog.Message(mygo.MessageOptions{
		Type:    kind,
		Title:   "NanoCast",
		Message: text,
	}); err != nil {
		log.Printf("dictation: %v", err)
	}
}
