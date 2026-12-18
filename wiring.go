package main

import (
	"errors"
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
}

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
