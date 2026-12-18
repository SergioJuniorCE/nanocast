//go:build !windows

package main

import "errors"

func customcommandsDecodeLegacy(raw []byte) string {
	return string(raw)
}

func customcommandsRunBackground(string, string) error {
	return errors.New("custom commands are only supported on Windows")
}

func customcommandsCaptureOutput(commandLine, workingDir string, maxBytes int, timeoutMs uint32) (out customcommandsOutputResult) {
	out.errText = "Custom commands are only supported on Windows."
	return
}
