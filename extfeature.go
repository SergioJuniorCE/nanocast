package main

// extHelperPathOverride and extHelperEnv let tests point the feature at the
// test binary (re-executed in helper mode) instead of nanocast-ext.exe.
var (
	extHelperPathOverride string
	extHelperEnv          []string
)
