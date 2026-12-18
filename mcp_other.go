//go:build !windows

package main

import "syscall"

func mcpHideWindowAttr() *syscall.SysProcAttr { return nil }
func mcpAttachJob(int) uintptr                { return 0 }
func mcpCloseJob(uintptr)                     {}
