//go:build !windows

package main

import "os"

func noteMoveFile(src, dst string, replace bool) error {
	if !replace {
		if _, err := os.Stat(dst); err == nil {
			return os.ErrExist
		}
	}
	return os.Rename(src, dst)
}
