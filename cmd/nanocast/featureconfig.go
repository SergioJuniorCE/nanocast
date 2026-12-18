package main

import (
	"os"
	"path/filepath"
	"sync"
)

// featureConfig caches settings.ini-derived configuration per launcher so
// root results never touch disk on every keystroke.
type featureConfig struct {
	quicklinks    []quicklinkEntry
	custom        []customCommandEntry
	fallbackItems string
}

var featureConfigs sync.Map // *launcher -> *featureConfig

func featureConfigFor(l *launcher) *featureConfig {
	if v, ok := featureConfigs.Load(l); ok {
		return v.(*featureConfig)
	}
	cfg := loadFeatureConfig(l)
	actual, _ := featureConfigs.LoadOrStore(l, cfg)
	return actual.(*featureConfig)
}

func loadFeatureConfig(l *launcher) *featureConfig {
	cfg := &featureConfig{}
	cfg.quicklinks = parseQuicklinks(settingSectionText("Quicklinks"))
	cfg.custom = customcommandsParseSection(settingSectionText("Commands"))
	scriptsDir := filepath.Join(l.configDir, "scripts")
	_ = os.MkdirAll(scriptsDir, 0o755)
	cfg.custom = customcommandsAppendScripts(cfg.custom, scriptsDir)
	cfg.fallbackItems = settingString("Fallbacks", "items", "")
	return cfg
}
