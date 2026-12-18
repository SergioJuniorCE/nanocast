//go:build !windows

package ext

import "os/exec"

func hideProcessWindow(*exec.Cmd) {}
