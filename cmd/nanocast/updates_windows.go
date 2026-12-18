//go:build windows

package main

import (
	"os/exec"
	"strings"
	"syscall"
)

// updLaunchOnQuit starts the staged installer in the background after the app
// exits. A short delay lets this process and its single-instance lock go away
// before NSIS's CloseApp checks for running copies.
func updLaunchOnQuit(path string) {
	if path == "" || !updFileExists(path) {
		return
	}
	var args string
	if strings.HasSuffix(strings.ToLower(path), ".msi") {
		args = `/c ping -n 2 127.0.0.1 >nul & start "" msiexec.exe /i "` + path + `" /passive`
	} else {
		args = `/c ping -n 2 127.0.0.1 >nul & start "" "` + path + `" /S`
	}
	cmd := exec.Command("cmd.exe", args)
	cmd.SysProcAttr = &syscall.SysProcAttr{HideWindow: true, CreationFlags: 0x08000000}
	_ = cmd.Start()
}
