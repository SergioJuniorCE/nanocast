//go:build !windows

package main

func confirmSystem(string, string) bool   { return false }
func messageBoxYesNo(string, string) bool { return false }
func lockScreen()                         {}
func sleepPC()                            {}
func hibernatePC()                        {}
func shutDownPC()                         {}
func restartPC()                          {}
func signOutPC()                          {}
func emptyRecycleBin()                    {}
func showDesktop()                        {}
func toggleMute()                         {}
func volumeUp()                           {}
func volumeDown()                         {}
func toggleDarkMode()                     {}
func openWindowsSettings()                {}
func turnOffDisplay()                     {}
func sleepEnabled() bool                  { return false }
func hibernateEnabled() bool              { return false }
