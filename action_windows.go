//go:build windows

package main

import (
	"fmt"
	"strings"
	"syscall"
	"unsafe"

	"github.com/egoist/mygo"
)

var (
	actionShell32           = syscall.NewLazyDLL("shell32.dll")
	procActionShellExecuteW = actionShell32.NewProc("ShellExecuteW")
)

func shellExecuteW(verb, file, params string) error {
	if file == "" {
		return fmt.Errorf("empty shell target")
	}
	var verbPtr uintptr
	if verb != "" {
		p, err := syscall.UTF16PtrFromString(verb)
		if err != nil {
			return err
		}
		verbPtr = uintptr(unsafe.Pointer(p))
	}
	filePtr, err := syscall.UTF16PtrFromString(file)
	if err != nil {
		return err
	}
	var paramsPtr uintptr
	if params != "" {
		p, err := syscall.UTF16PtrFromString(params)
		if err != nil {
			return err
		}
		paramsPtr = uintptr(unsafe.Pointer(p))
	}
	const swShowNormal = 1
	r, _, callErr := procActionShellExecuteW.Call(
		0, verbPtr, uintptr(unsafe.Pointer(filePtr)), paramsPtr, 0, swShowNormal,
	)
	if r <= 32 {
		return fmt.Errorf("ShellExecuteW %q: %v (code %d)", file, callErr, r)
	}
	return nil
}

func appShellTarget(app mygo.InstalledApp) string {
	if app.Path != "" {
		return app.Path
	}
	if app.ID != "" {
		return `shell:AppsFolder\` + app.ID
	}
	return ""
}

// runAsAdmin launches the app elevated through the shell's "runas" verb.
func runAsAdmin(app mygo.InstalledApp) error {
	return shellExecuteW("runas", appShellTarget(app), "")
}

// openFileLocation reveals the app's executable in Explorer, or opens the
// Apps folder for packaged/Start-menu entries that have no filesystem path.
func openFileLocation(app mygo.InstalledApp) error {
	path := app.Path
	lower := strings.ToLower(path)
	if path != "" && !strings.HasPrefix(lower, "shell:") {
		return shellExecuteW("open", "explorer.exe", `/select,"`+path+`"`)
	}
	target := appShellTarget(app)
	if target != "" {
		if err := shellExecuteW("openfilelocation", target, ""); err == nil {
			return nil
		}
	}
	return shellExecuteW("open", "explorer.exe", "shell:AppsFolder")
}

// Placeholder hook: the launcher swaps l.uninstall when a real uninstaller
// is available; the default opens Windows' installed-apps settings.
func uninstallApp(app mygo.InstalledApp) error {
	return shellExecuteW("open", "ms-settings:appsfeatures", "")
}
