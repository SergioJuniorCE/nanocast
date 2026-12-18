package main

import (
	"fmt"
	"strings"
)

type speechPackStatus int

const (
	speechPackReady speechPackStatus = iota
	speechPackInstalled
	speechPackInstalling
	speechPackRestartRequired
	speechPackFailed
	speechPackUnknown
)

// speechPackInstallation keeps the DISM process handle across Settings being
// closed and reopened. Closing it never stops DISM.
type speechPackInstallation struct {
	process   uintptr
	tag       string
	result    uint32
	installed []string
}

func speechPackContains(tags []string, locale string) bool {
	for _, item := range tags {
		if strings.EqualFold(item, locale) {
			return true
		}
	}
	return false
}

func (in *speechPackInstallation) statusFor(locale string, recognized []string, recognizedOK bool) speechPackStatus {
	if recognizedOK && speechPackContains(recognized, locale) {
		return speechPackReady
	}
	if speechPackContains(in.installed, locale) {
		return speechPackInstalled
	}
	if in.process != 0 {
		return speechPackInstalling
	}
	if in.tag == "" || !strings.EqualFold(in.tag, locale) {
		return speechPackUnknown
	}
	if in.result == 3010 { // ERROR_SUCCESS_REBOOT_REQUIRED
		return speechPackRestartRequired
	}
	return speechPackFailed
}

// speechPackPresentation returns the button label, description and whether the
// button is enabled, matching Settings > Features > Dictation.
func (in *speechPackInstallation) presentation(locale string, recognized []string, recognizedOK bool) (label, description string, enabled bool) {
	switch in.statusFor(locale, recognized, recognizedOK) {
	case speechPackReady:
		return "Installed", "Ready for dictation.", false
	case speechPackInstalled:
		return "Installed", "Windows confirmed installation.", false
	case speechPackInstalling:
		return "Installing...", "Installing " + in.tag + " from Windows Update.", false
	case speechPackRestartRequired:
		return "Restart needed", "Restart Windows to finish installation.", false
	case speechPackFailed:
		return "Retry install", fmt.Sprintf("Windows Update failed (0x%08X).", in.result), true
	}
	if locale == "" {
		return "Default", "Uses the Windows speech language.", false
	}
	if !recognizedOK {
		return "Retry", "Could not check Windows speech languages.", true
	}
	if dictationSpeechCapability(locale) == "" {
		return "Install", "Select a supported language above.", false
	}
	return "Install", "Download from Windows Update as administrator.", true
}
