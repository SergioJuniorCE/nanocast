//go:build !windows

package main

func uninstallConfirmDialog(string) bool { return false }
func uninstallCollect() []uninstallEntry  { return nil }
func uninstallRunCommand(string) bool     { return false }
