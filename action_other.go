//go:build !windows

package main

import (
	"github.com/egoist/mygo"
)

func runAsAdmin(app mygo.InstalledApp) error {
	return nil
}

func openFileLocation(app mygo.InstalledApp) error {
	mygo.Shell.ShowItemInFolder(app.Path)
	return nil
}

// Placeholder hook: the launcher swaps l.uninstall when a real uninstaller
// is available; elsewhere it opens the platform's app list.
func uninstallApp(app mygo.InstalledApp) error {
	return mygo.Shell.OpenExternal("ms-settings:appsfeatures")
}
