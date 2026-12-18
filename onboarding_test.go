package main

import (
	"os"
	"path/filepath"
	"testing"
)

// Port of tests/onboarding_test.cpp: page order, navigation, marker files and
// fresh-profile detection.
func TestOnboardingStateAndMarkers(t *testing.T) {
	// Steps advance and clamp at the ends.
	if got := onboardingWelcome.onboardingNext(); got != onboardingImport {
		t.Errorf("next(Welcome) = %v", got)
	}
	if got := onboardingImport.onboardingNext(); got != onboardingShortcut {
		t.Errorf("next(Import) = %v", got)
	}
	if got := onboardingShortcut.onboardingNext(); got != onboardingShortcut {
		t.Errorf("next(Shortcut) = %v", got)
	}
	if got := onboardingWelcome.onboardingPrevious(); got != onboardingWelcome {
		t.Errorf("previous(Welcome) = %v", got)
	}
	if got := onboardingShortcut.onboardingPrevious(); got != onboardingImport {
		t.Errorf("previous(Shortcut) = %v", got)
	}
	if got := onboardingImport.onboardingPrevious(); got != onboardingWelcome {
		t.Errorf("previous(Import) = %v", got)
	}
	if !onboardingShortcut.onboardingIsLast() || onboardingImport.onboardingIsLast() || onboardingWelcome.onboardingIsLast() {
		t.Error("only Shortcut is last")
	}
	if !onboardingImport.onboardingShowsSkip() || onboardingWelcome.onboardingShowsSkip() || onboardingShortcut.onboardingShowsSkip() {
		t.Error("only Import shows Skip")
	}

	// Missing paths stay safe.
	if onboardingHasOnboarded("") {
		t.Error("hasOnboarded(\"\") reported true")
	}
	if onboardingMarkOnboarded("") {
		t.Error("markOnboarded(\"\") reported true")
	}
	if onboardingIsFreshProfile("", "") {
		t.Error("isFreshProfile(\"\", \"\") reported true")
	}
	if onboardingNeeded("", "") {
		t.Error("needsOnboarding(\"\", \"\") reported true")
	}

	dir := t.TempDir()
	settings := filepath.Join(dir, "settings.ini")
	marker := filepath.Join(dir, onboardingMarkerName)
	pending := filepath.Join(dir, onboardingPendingName)

	// Brand-new profile: no settings.ini and no marker.
	if onboardingHasOnboarded(dir) {
		t.Fatal("fresh dir has onboarded marker")
	}
	if !onboardingIsFreshProfile(settings, dir) {
		t.Error("fresh profile not detected")
	}
	if !onboardingNeeded(settings, dir) {
		t.Error("fresh profile does not need onboarding")
	}
	// The first launch records a pending marker before writing the settings.ini template.
	if !onboardingBegin(dir) || !onboardingIsPending(dir) {
		t.Fatal("beginOnboarding did not record the pending marker")
	}
	if err := os.WriteFile(settings, nil, 0o644); err != nil {
		t.Fatal(err)
	}
	if onboardingIsFreshProfile(settings, dir) {
		t.Error("profile with settings.ini counted as fresh")
	}
	// Quitting with the wizard still open leaves settings.ini and the pending marker:
	// the next launch asks for onboarding again from the start.
	if onboardingHasOnboarded(dir) {
		t.Error("pending first run already has onboarded marker")
	}
	if !onboardingNeeded(settings, dir) {
		t.Error("pending first run does not need onboarding")
	}
	// Closing the wizard writes the onboarded marker and clears the pending one.
	if !onboardingFinish(dir) {
		t.Fatal("finishOnboarding failed")
	}
	if !onboardingHasOnboarded(dir) || onboardingIsPending(dir) {
		t.Errorf("after finish: onboarded=%v pending=%v", onboardingHasOnboarded(dir), onboardingIsPending(dir))
	}
	if onboardingNeeded(settings, dir) {
		t.Error("finished profile still needs onboarding")
	}
	// Deleting settings.ini alone does not count as fresh once the marker exists.
	if err := os.Remove(settings); err != nil {
		t.Fatal(err)
	}
	if onboardingIsFreshProfile(settings, dir) {
		t.Error("missing settings.ini made an onboarded profile fresh")
	}
	if onboardingNeeded(settings, dir) {
		t.Error("missing settings.ini made an onboarded profile need onboarding")
	}
	// Fresh again only when the marker is gone too (a wiped profile).
	if err := os.Remove(marker); err != nil {
		t.Fatal(err)
	}
	if onboardingHasOnboarded(dir) {
		t.Error("marker still reported after removal")
	}
	if !onboardingIsFreshProfile(settings, dir) || !onboardingNeeded(settings, dir) {
		t.Error("wiped profile not detected as fresh")
	}
	// An existing profile without a marker (every v0.2.1 install) is not fresh and
	// does not auto-open, but finishing a wizard opened from the tray or Settings
	// still writes the marker.
	if err := os.WriteFile(settings, nil, 0o644); err != nil {
		t.Fatal(err)
	}
	if onboardingIsFreshProfile(settings, dir) {
		t.Error("existing profile without marker counted as fresh")
	}
	if onboardingNeeded(settings, dir) {
		t.Error("existing profile without marker auto-opened onboarding")
	}
	if !onboardingFinish(dir) || !onboardingHasOnboarded(dir) {
		t.Error("finishing a manually opened wizard did not write the marker")
	}
	if onboardingNeeded(settings, dir) {
		t.Error("manually finished profile still needs onboarding")
	}

	// A ranking from an earlier install (before settings.ini existed) also marks
	// an existing profile, so updates are never interrupted.
	old := t.TempDir()
	oldSettings := filepath.Join(old, "settings.ini")
	if err := os.WriteFile(filepath.Join(old, "ranking.tsv"), []byte("app:/x\t1\t0\t0\t\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	if onboardingIsFreshProfile(oldSettings, old) {
		t.Error("profile with ranking.tsv counted as fresh")
	}
	if onboardingNeeded(oldSettings, old) {
		t.Error("profile with ranking.tsv was interrupted by onboarding")
	}
	// A pending marker on top of existing files still resumes onboarding.
	if !onboardingBegin(old) {
		t.Fatal("beginOnboarding failed")
	}
	if !onboardingNeeded(oldSettings, old) {
		t.Error("pending onboarding was not resumed")
	}
	_ = os.Remove(pending)
}

// The settings template written at startup must not hide a fresh profile.
func TestFreshProfileSurvivesSettingsTemplate(t *testing.T) {
	dir := t.TempDir()
	newLauncherWith(dir)
	if !onboardingNeeded(filepath.Join(dir, "settings.ini"), dir) {
		t.Fatal("fresh profile not flagged for onboarding after the settings template was written")
	}
	existing := t.TempDir()
	os.WriteFile(filepath.Join(existing, "settings.ini"), []byte("[General]\n"), 0o644)
	newLauncherWith(existing)
	if onboardingNeeded(filepath.Join(existing, "settings.ini"), existing) {
		t.Fatal("existing profile was flagged for onboarding")
	}
}

func TestOnboardingLauncherDepsSaveHotkey(t *testing.T) {
	l := testLauncher(t)
	fake := &fakeHotkeys{taken: map[string]bool{}}
	fake.install(l)
	l.registerLauncherHotkey()
	deps := newOnboardingLauncherDeps(l)
	if deps.ReadHotkey() != "Alt+Space" {
		t.Fatalf("initial ReadHotkey = %q", deps.ReadHotkey())
	}

	// A new shortcut is written in the C++ settings.ini spelling and registered at once.
	if msg := deps.SaveHotkey("Ctrl+Alt+K"); msg != "" {
		t.Fatalf("SaveHotkey(Ctrl+Alt+K) = %q", msg)
	}
	if got := settingString("General", "hotkey", ""); got != "Ctrl+Alt+K" {
		t.Errorf("saved hotkey = %q", got)
	}
	if l.shortcut != "Ctrl+Alt+K" || fake.registered["Ctrl+Alt+K"] == nil {
		t.Errorf("registered = %q %v", l.shortcut, fake.registered)
	}
	if fake.registered["Alt+Space"] != nil {
		t.Error("old launcher hotkey stayed registered")
	}
	if got := deps.ReadHotkey(); got != "Ctrl+Alt+K" {
		t.Errorf("ReadHotkey after save = %q", got)
	}

	// Recorder accelerators use Super/Escape; settings.ini keeps Win/Esc.
	if msg := deps.SaveHotkey("Super+Shift+K"); msg != "" {
		t.Fatalf("SaveHotkey(Super+Shift+K) = %q", msg)
	}
	if got := settingString("General", "hotkey", ""); got != "Shift+Win+K" {
		t.Errorf("Super spelling saved as %q, want Shift+Win+K", got)
	}
	if l.shortcut != "Shift+Win+K" {
		t.Errorf("shortcut after Super save = %q", l.shortcut)
	}

	// Clipboard History sharing the key is refused.
	if err := setSetting("General", "clipboardHotkey", "Alt+Shift+V"); err != nil {
		t.Fatal(err)
	}
	if msg := deps.SaveHotkey("Alt+Shift+V"); msg != "Already used by Clipboard History." {
		t.Errorf("clipboard conflict = %q", msg)
	}

	// A hotkey another app holds is refused without changing settings.
	fake.taken["Ctrl+Alt+T"] = true
	if msg := deps.SaveHotkey("Ctrl+Alt+T"); msg != "That hotkey is taken by another app." {
		t.Errorf("taken = %q", msg)
	}
	if got := settingString("General", "hotkey", ""); got != "Shift+Win+K" {
		t.Errorf("failed save changed hotkey to %q", got)
	}

	if msg := deps.SaveHotkey("Hyper+Space"); msg != "Not a hotkey NanoCast can read." {
		t.Errorf("invalid = %q", msg)
	}
	if msg := deps.SaveHotkey(""); msg != "Not a hotkey NanoCast can read." {
		t.Errorf("empty = %q", msg)
	}
}
