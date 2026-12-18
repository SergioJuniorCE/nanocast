package main

import (
	"errors"
	"fmt"
	"path/filepath"
)

// wireFeatures connects hooks one feature exposes for another, so neither
// feature file imports the other's internals.
func init() {
	registerFeature(feature{name: "wiring", start: wireFeatures})
	// The "Ask Quick AI" fallback row opens Quick AI with the typed query.
	fallbackAIEnabledHook = func(*launcher) bool { return aiEnabled() }
	fallbackQuickAIRunHook = func(l *launcher, q string) error { l.openQuickAI(q); return nil }
	// AI reads [AI] once; registered here, before the settings feature's own
	// hook, so it is re-read before commands rebuild on a reload.
	onSettingsReload(func() {
		aiRT.mu.Lock()
		dir := aiRT.dir
		aiRT.mu.Unlock()
		if dir != "" {
			aiRefreshRuntime(dir)
		}
	})
	// The settings window's dictation language list and speech pack button.
	settingsUIDictationLanguagesHook = func(saved string) []suiLanguage {
		var out []suiLanguage
		for _, c := range dictationLanguageChoices(saved) {
			out = append(out, suiLanguage{Tag: c.tag, Label: c.label})
		}
		return out
	}
	settingsUISpeechPackStatusHook = func(tag string) suiSpeechStatus {
		speechInstall.poll()
		recognized, ok := speechPacksAvailable()
		label, desc, enabled := speechInstall.presentation(tag, recognized, ok)
		return suiSpeechStatus{Label: label, Desc: desc, Enabled: enabled}
	}
	settingsUIInstallSpeechPackHook = func(tag string) error {
		if code := speechInstall.start(0, tag); code != 0 {
			return fmt.Errorf("speech pack install for %s: error %d", tag, code)
		}
		return nil
	}
}

// speechInstall is the one speech pack install the settings window tracks.
var speechInstall speechPackInstallation

func wireFeatures(l *launcher) {
	keysPath := filepath.Join(l.configDir, "ai-keys.bin")
	saveAIKey = func(provider, key string) error {
		if !aiSetStoredKey(keysPath, provider, key) {
			return errAIKeyNotSaved
		}
		aiLoadStoredKey(keysPath)
		return nil
	}
}

var errAIKeyNotSaved = errors.New("could not save the API key")
