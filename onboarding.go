package main

import (
	"os"
	"path/filepath"
)

// Onboarding state: step order, navigation and the first-run marker files.
// Port of src/onboarding.h.

type onboardingStep int

const (
	onboardingWelcome onboardingStep = iota
	onboardingImport
	onboardingShortcut
	onboardingStepCount = 3
)

const (
	onboardingMarkerName  = "onboarded"
	onboardingPendingName = "onboarding-pending"
)

func onboardingMarkerPath(dataDir string) string {
	if dataDir == "" {
		return ""
	}
	return filepath.Join(dataDir, onboardingMarkerName)
}

func onboardingPendingPath(dataDir string) string {
	if dataDir == "" {
		return ""
	}
	return filepath.Join(dataDir, onboardingPendingName)
}

func onboardingCreateMarker(path string) bool {
	if path == "" {
		return false
	}
	file, err := os.OpenFile(path, os.O_CREATE|os.O_WRONLY|os.O_TRUNC, 0o644)
	if err != nil {
		return false
	}
	_ = file.Close()
	return true
}

func onboardingFileExists(path string) bool {
	if path == "" {
		return false
	}
	_, err := os.Stat(path)
	return err == nil
}

// Upstream keeps the first-run marker as a file, not a setting, so deleting
// settings.ini is not enough to make the wizard appear again.
func onboardingHasOnboarded(dataDir string) bool {
	return onboardingFileExists(onboardingMarkerPath(dataDir))
}

func onboardingMarkOnboarded(dataDir string) bool {
	return onboardingCreateMarker(onboardingMarkerPath(dataDir))
}

// The pending marker remembers a first run that began but did not close the
// wizard. The settings.ini template is written on that same first launch, so
// without it quitting halfway would look like an existing install next launch.
func onboardingIsPending(dataDir string) bool {
	return onboardingFileExists(onboardingPendingPath(dataDir))
}

func onboardingBegin(dataDir string) bool {
	return onboardingCreateMarker(onboardingPendingPath(dataDir))
}

func onboardingFinish(dataDir string) bool {
	marked := onboardingMarkOnboarded(dataDir)
	if dataDir != "" {
		_ = os.Remove(onboardingPendingPath(dataDir))
	}
	return marked
}

// onboardingHasProfileData reports files written by earlier installs (the
// launcher ranking) that predate the onboarded marker. Such an install is
// existing even when settings.ini has not been created yet.
func onboardingHasProfileData(dataDir string) bool {
	if dataDir == "" {
		return false
	}
	for _, name := range []string{"ranking.tsv", "launcher-ranking.tsv"} {
		if onboardingFileExists(filepath.Join(dataDir, name)) {
			return true
		}
	}
	return false
}

// A brand-new profile is one with no settings.ini before the first-launch
// template is written, no earlier profile data, and no marker. Existing
// installs already have settings.ini (or a ranking), so updates never
// interrupt them with the wizard.
func onboardingIsFreshProfile(settingsPath, dataDir string) bool {
	if settingsPath == "" {
		return false
	}
	if onboardingFileExists(settingsPath) {
		return false
	}
	if onboardingHasProfileData(dataDir) {
		return false
	}
	return !onboardingHasOnboarded(dataDir)
}

// onboardingNeeded reports whether the wizard should open automatically on
// this launch: a brand-new profile, or a first-run profile whose wizard was
// left open when the app quit (pending marker, no onboarded marker yet).
func onboardingNeeded(settingsPath, dataDir string) bool {
	if settingsPath == "" || dataDir == "" {
		return false
	}
	if onboardingHasOnboarded(dataDir) {
		return false
	}
	if !onboardingFileExists(settingsPath) && !onboardingHasProfileData(dataDir) {
		return true
	}
	return onboardingIsPending(dataDir)
}

func (s onboardingStep) onboardingNext() onboardingStep {
	if int(s)+1 < onboardingStepCount {
		return s + 1
	}
	return s
}

func (s onboardingStep) onboardingPrevious() onboardingStep {
	if s > 0 {
		return s - 1
	}
	return s
}

func (s onboardingStep) onboardingIsLast() bool { return s == onboardingShortcut }

// The import page is the only optional page; its Skip button moves on to the
// shortcut page.
func (s onboardingStep) onboardingShowsSkip() bool { return s == onboardingImport }
