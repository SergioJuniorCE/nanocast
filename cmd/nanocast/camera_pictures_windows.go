//go:build windows

package main

import "golang.org/x/sys/windows"

func cameraKnownPicturesDir() string {
	dir, err := windows.KnownFolderPath(windows.FOLDERID_Pictures, 0)
	if err != nil {
		return ""
	}
	return dir
}
