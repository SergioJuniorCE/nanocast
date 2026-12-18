//go:build !windows

package main

import "syscall"

func mcpHideWindowAttr() *syscall.SysProcAttr { return nil }
