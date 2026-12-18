//go:build windows

package ext

import (
	"os/exec"
	"syscall"
)

// hideProcessWindow starts the helper with no console window, like
// CREATE_NO_WINDOW in the C++ host.
func hideProcessWindow(cmd *exec.Cmd) {
	const createNoWindow = 0x08000000
	cmd.SysProcAttr = &syscall.SysProcAttr{HideWindow: true, CreationFlags: createNoWindow}
}
