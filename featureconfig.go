package main

import "sync"

// featureConfig caches settings.ini-derived configuration per launcher so
// root results never touch disk on every keystroke.
type featureConfig struct {
	quicklinks []quicklinkEntry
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
	cfg.quicklinks = parseQuicklinks(localIniSectionText(l, "Quicklinks"))
	return cfg
}
