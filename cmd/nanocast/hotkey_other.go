//go:build !windows

package main

import "errors"

func startWinTapHook(func()) error {
	return errors.New("Win key hotkey is only supported on Windows")
}

func stopWinTapHook() {}
