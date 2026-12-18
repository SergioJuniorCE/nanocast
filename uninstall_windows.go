//go:build windows

package main

import (
	"strings"
	"syscall"
	"unsafe"

	"golang.org/x/sys/windows/registry"
)

func uninstallConfirmDialog(name string) bool {
	text := `Uninstall "` + name + `"?` + "\n\nThe app's own uninstaller will open and may ask for confirmation."
	return messageBoxYesNo("Uninstall app", text)
}

var (
	uninstallKernel32  = syscall.NewLazyDLL("kernel32.dll")
	uninstallProcEnv   = uninstallKernel32.NewProc("ExpandEnvironmentStringsW")
)

func uninstallExpandEnv(s string) string {
	if !strings.Contains(s, "%") {
		return s
	}
	in, err := syscall.UTF16PtrFromString(s)
	if err != nil {
		return s
	}
	n, _, _ := uninstallProcEnv.Call(uintptr(unsafe.Pointer(in)), 0, 0)
	if n == 0 {
		return s
	}
	buf := make([]uint16, n)
	r, _, _ := uninstallProcEnv.Call(uintptr(unsafe.Pointer(in)), uintptr(unsafe.Pointer(&buf[0])), n)
	if r == 0 {
		return s
	}
	return syscall.UTF16ToString(buf)
}

func uninstallRegValue(k registry.Key, name string) string {
	value, _, err := k.GetStringValue(name)
	if err != nil {
		return ""
	}
	return uninstallExpandEnv(value)
}

func uninstallCollectFrom(root registry.Key, path string, out []uninstallEntry) []uninstallEntry {
	k, err := registry.OpenKey(root, path, registry.READ)
	if err != nil {
		return out
	}
	defer k.Close()
	names, err := k.ReadSubKeyNames(-1)
	if err != nil {
		return out
	}
	for _, name := range names {
		sub, err := registry.OpenKey(k, name, registry.READ)
		if err != nil {
			continue
		}
		hidden := false
		if v, _, err := sub.GetIntegerValue("SystemComponent"); err == nil && v == 1 {
			hidden = true
		}
		if !hidden {
			entry := uninstallEntry{
				displayName:     uninstallRegValue(sub, "DisplayName"),
				installLocation: uninstallRegValue(sub, "InstallLocation"),
				uninstallString: uninstallRegValue(sub, "UninstallString"),
			}
			if entry.displayName != "" || entry.installLocation != "" {
				out = append(out, entry)
			}
		}
		sub.Close()
	}
	return out
}

func uninstallCollect() []uninstallEntry {
	const (
		uninstall = `Software\Microsoft\Windows\CurrentVersion\Uninstall`
		wow       = `Software\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall`
	)
	var out []uninstallEntry
	out = uninstallCollectFrom(registry.CURRENT_USER, uninstall, out)
	out = uninstallCollectFrom(registry.LOCAL_MACHINE, uninstall, out)
	out = uninstallCollectFrom(registry.CURRENT_USER, wow, out)
	out = uninstallCollectFrom(registry.LOCAL_MACHINE, wow, out)
	return out
}

func uninstallRunCommand(command string) bool {
	cmd := strings.TrimSpace(command)
	if cmd == "" {
		return false
	}
	cmdPtr, err := syscall.UTF16PtrFromString(cmd)
	if err != nil {
		return false
	}
	si := syscall.StartupInfo{Cb: uint32(unsafe.Sizeof(syscall.StartupInfo{}))}
	var pi syscall.ProcessInformation
	if err := syscall.CreateProcess(nil, cmdPtr, nil, nil, false, 0, nil, nil, &si, &pi); err != nil {
		return false
	}
	syscall.CloseHandle(pi.Thread)
	syscall.CloseHandle(pi.Process)
	return true
}
