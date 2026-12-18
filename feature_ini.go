package main

import (
	"os"
	"path/filepath"
	"strings"
)

// Local tiny settings.ini reader for this feature group until settings.go
// lands. It returns a section like GetPrivateProfileSectionW: entries joined
// by NUL bytes, without a trailing NUL.
func localIniSection(path, section string) string {
	data, err := os.ReadFile(path)
	if err != nil {
		return ""
	}
	return localIniSectionFromText(string(data), section)
}

func localIniSectionFromText(text, section string) string {
	text = strings.TrimPrefix(text, "\uFEFF")
	var entries []string
	in := false
	for _, line := range strings.Split(strings.ReplaceAll(text, "\r\n", "\n"), "\n") {
		line = strings.TrimSpace(strings.TrimSuffix(line, "\r"))
		if line == "" || strings.HasPrefix(line, ";") {
			continue
		}
		if strings.HasPrefix(line, "[") {
			if end := strings.IndexByte(line, ']'); end > 0 {
				in = strings.EqualFold(strings.TrimSpace(line[1:end]), section)
			}
			continue
		}
		if in {
			entries = append(entries, line)
		}
	}
	return strings.Join(entries, "\x00")
}

func localIniSettingsPath(configDir string) string {
	return filepath.Join(configDir, "settings.ini")
}

func dictationLoadSettings(configDir string) dictationSettings {
	return dictationParseSettings(localIniSection(localIniSettingsPath(configDir), "Dictation"))
}
