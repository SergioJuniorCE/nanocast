package main

import (
	"os"
	"path/filepath"
	"strings"
)

// Local, minimal settings.ini reader used by the feature files until the
// shared settings package lands; section and key names match case-insensitively
// like the Win32 profile APIs.
type iniEntry struct {
	key, value string
	raw        string
}

func localIniPath(l *launcher) string {
	return filepath.Join(l.configDir, "settings.ini")
}

func parseLocalIni(data string) map[string][]iniEntry {
	out := map[string][]iniEntry{}
	text := strings.TrimPrefix(data, "\ufeff")
	section := ""
	for _, line := range strings.Split(text, "\n") {
		line = strings.TrimSpace(strings.TrimSuffix(line, "\r"))
		if line == "" || line[0] == ';' || line[0] == '#' {
			continue
		}
		if line[0] == '[' {
			if end := strings.IndexByte(line, ']'); end > 1 {
				section = strings.ToLower(strings.TrimSpace(line[1:end]))
				continue
			}
		}
		if section == "" {
			continue
		}
		if eq := strings.IndexByte(line, '='); eq > 0 {
			key := strings.TrimSpace(line[:eq])
			value := strings.TrimSpace(line[eq+1:])
			out[section] = append(out[section], iniEntry{key: key, value: value, raw: line})
		}
	}
	return out
}

func localIniRead(path string) map[string][]iniEntry {
	data, err := os.ReadFile(path)
	if err != nil {
		return map[string][]iniEntry{}
	}
	return parseLocalIni(string(data))
}

// localIniGet returns the first value for key in section.
func localIniGet(l *launcher, section, key string) (string, bool) {
	for _, e := range localIniRead(localIniPath(l))[strings.ToLower(section)] {
		if strings.EqualFold(e.key, key) {
			return e.value, true
		}
	}
	return "", false
}

// localIniSectionText returns the key=value lines of a section, one per line.
func localIniSectionText(l *launcher, section string) string {
	entries := localIniRead(localIniPath(l))[strings.ToLower(section)]
	if len(entries) == 0 {
		return ""
	}
	lines := make([]string, len(entries))
	for i, e := range entries {
		lines[i] = e.raw
	}
	return strings.Join(lines, "\n")
}
