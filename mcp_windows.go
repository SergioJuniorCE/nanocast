//go:build windows

package main

import "syscall"

const createNoWindow = 0x08000000

func mcpHideWindowAttr() *syscall.SysProcAttr {
	return &syscall.SysProcAttr{CreationFlags: createNoWindow}
}
