//go:build !windows

package main

import "time"

func qaNowMs() uint64                          { return uint64(time.Now().UnixMilli()) }
func qaStartForegroundTracker()                {}
func qaPreviousAppWindow() uintptr             { return 0 }
func qaSetForeground(uintptr) bool             { return false }
func qaAnchorPoint(uintptr) qaPoint            { return qaPoint{} }
func qaSendCtrlC() bool                        { return false }
func qaSendCtrlV() bool                        { return false }
func qaClipboardWriteText(string)              {}
func qaReplaceInPrevious(uintptr, string) bool { return false }

func qaClipboard() quickClipboard {
	return quickClipboard{
		Snapshot:  func() (string, bool, bool) { return "", false, false },
		ReadText:  func() (string, bool) { return "", false },
		WriteText: func(string) {},
		Clear:     func() {},
		Sequence:  func() uint64 { return 0 },
	}
}
