package main

import (
	"os"
	"testing"
)

func TestDictationLanguages(t *testing.T) {
	if got := dictationSpeechCapability("en-US"); got != "Language.Speech~~~en-US~0.0.1.0" {
		t.Errorf("en-US capability = %q", got)
	}
	if got := dictationSpeechCapability("EN-us"); got != "Language.Speech~~~en-US~0.0.1.0" {
		t.Errorf("case-insensitive capability = %q", got)
	}
	for tag, want := range map[string]string{
		"zh-Hans-CN": "Language.Speech~~~zh-CN~0.0.1.0",
		"zh-Hant-HK": "Language.Speech~~~zh-HK~0.0.1.0",
		"zh-Hant-TW": "Language.Speech~~~zh-TW~0.0.1.0",
	} {
		if got := dictationSpeechCapability(tag); got != want {
			t.Errorf("%s capability = %q, want %q", tag, got, want)
		}
	}
	for _, bad := range []string{"", "xx-XX", "en; calc", "de-DE\nextra"} {
		if got := dictationSpeechCapability(bad); got != "" {
			t.Errorf("capability(%q) = %q, want empty", bad, got)
		}
	}

	choices := dictationLanguageChoices("")
	if len(choices) != 1+len(dictationSpeechLocales) {
		t.Fatalf("choices count = %d", len(choices))
	}
	if choices[0].tag != "" || choices[0].label != "Windows default" {
		t.Errorf("default choice = %+v", choices[0])
	}
	if choices[1].tag != "de-DE" || choices[1].label == "" {
		t.Errorf("first locale = %+v", choices[1])
	}
	if got := dictationLanguageChoices("es-ES"); len(got) != len(choices) {
		t.Errorf("saved known locale added a duplicate: %d", len(got))
	}
	if got := dictationLanguageChoices("xx-XX"); len(got) != len(choices)+1 || got[len(got)-1].tag != "xx-XX" {
		t.Errorf("saved unknown locale not appended: %+v", got[len(got)-1])
	}

	lang := dictationLanguage{tag: "fr-FR", label: "Français (France)", english: "French (France)"}
	for _, q := range []string{"", "fran", "FRENCH", "fr-fr", "France"} {
		if !lang.matches(q) {
			t.Errorf("matches(%q) = false", q)
		}
	}
	for _, q := range []string{"español", "de-DE", "zzz"} {
		if lang.matches(q) {
			t.Errorf("matches(%q) = true", q)
		}
	}
}

func TestSpeechPackInstallationStatus(t *testing.T) {
	recognized := []string{"en-US", "es-ES"}
	var in speechPackInstallation
	if got := in.statusFor("en-US", recognized, true); got != speechPackReady {
		t.Errorf("ready = %v", got)
	}
	if got := in.statusFor("en-US", nil, false); got != speechPackUnknown {
		t.Errorf("unknown with empty install = %v", got)
	}
	in.installed = []string{"es-MX"}
	if got := in.statusFor("ES-MX", recognized, true); got != speechPackInstalled {
		t.Errorf("installed = %v", got)
	}
	in.process = 42
	in.tag = "fr-FR"
	if got := in.statusFor("fr-FR", recognized, true); got != speechPackInstalling {
		t.Errorf("installing = %v", got)
	}
	in.process = 0
	in.result = 3010 // ERROR_SUCCESS_REBOOT_REQUIRED
	if got := in.statusFor("fr-FR", recognized, true); got != speechPackRestartRequired {
		t.Errorf("restart = %v", got)
	}
	in.result = 1
	if got := in.statusFor("fr-FR", recognized, true); got != speechPackFailed {
		t.Errorf("failed = %v", got)
	}
	if got := in.statusFor("de-DE", recognized, true); got != speechPackUnknown {
		t.Errorf("tag mismatch = %v", got)
	}

	label, desc, enabled := (&speechPackInstallation{}).presentation("", nil, false)
	if label != "Default" || desc != "Uses the Windows speech language." || enabled {
		t.Errorf("default presentation = %q %q %v", label, desc, enabled)
	}
	label, desc, enabled = (&speechPackInstallation{}).presentation("en-US", nil, false)
	if label != "Retry" || enabled != true || desc == "" {
		t.Errorf("recognized nil presentation = %q %q %v", label, desc, enabled)
	}
	label, desc, enabled = (&speechPackInstallation{}).presentation("en-US", nil, true)
	if label != "Install" || !enabled || desc != "Download from Windows Update as administrator." {
		t.Errorf("installable presentation = %q %q %v", label, desc, enabled)
	}
	label, _, enabled = (&speechPackInstallation{}).presentation("xx-XX", nil, true)
	if label != "Install" || enabled {
		t.Errorf("unsupported locale presentation = %q %v", label, enabled)
	}
	if label, _, _ := (&speechPackInstallation{}).presentation("en-US", recognized, true); label != "Installed" {
		t.Errorf("installed presentation = %q", label)
	}
	in = speechPackInstallation{tag: "es-MX", result: 1}
	if label, desc, enabled := in.presentation("es-MX", recognized, true); label != "Retry install" || !enabled || desc != "Windows Update failed (0x00000001)." {
		t.Errorf("failed presentation = %q %q %v", label, desc, enabled)
	}
}

func TestDictationIniReading(t *testing.T) {
	dir := t.TempDir()
	path := localIniSettingsPath(dir)
	text := "\uFEFF; comment\r\n[DICTATION]\r\nEnabled = YES\r\nlanguage= de-DE \r\n[Camera]\r\nenabled=1\r\n"
	if err := writeTestFile(path, text); err != nil {
		t.Fatal(err)
	}
	settings := dictationParseSettings(localIniSectionFromText(text, "Dictation"))
	if !settings.enabled || settings.language != "de-DE" {
		t.Errorf("parsed settings = %+v", settings)
	}
	if got := localIniSection(path, "Camera"); got != "enabled=1" {
		t.Errorf("camera section = %q", got)
	}
	if got := localIniSection(path, "Missing"); got != "" {
		t.Errorf("missing section = %q", got)
	}
}

func writeTestFile(path, text string) error { return os.WriteFile(path, []byte(text), 0o644) }
