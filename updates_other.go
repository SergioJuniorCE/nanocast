//go:build !windows

package main

import "os/exec"

func updLaunchOnQuit(path string) {
	if path == "" || !updFileExists(path) {
		return
	}
	_ = exec.Command(path).Start()
}
