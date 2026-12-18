package ext

import (
	"os"
	"strings"
)

// ExtensionsEnabled reads [Extensions] enabled from settings.ini. The feature
// is off unless the value is 1, on or true (case-insensitive).
func ExtensionsEnabled(settingsPath string) bool {
	data, err := os.ReadFile(settingsPath)
	if err != nil {
		return false
	}
	section := ""
	for _, line := range strings.Split(strings.ReplaceAll(string(data), "\r\n", "\n"), "\n") {
		line = strings.TrimSpace(line)
		if line == "" || strings.HasPrefix(line, ";") || strings.HasPrefix(line, "#") {
			continue
		}
		if strings.HasPrefix(line, "[") && strings.HasSuffix(line, "]") {
			section = strings.TrimSpace(line[1 : len(line)-1])
			continue
		}
		if !strings.EqualFold(section, "Extensions") {
			continue
		}
		eq := strings.IndexByte(line, '=')
		if eq < 0 {
			continue
		}
		key := strings.TrimSpace(line[:eq])
		if !strings.EqualFold(key, "enabled") {
			continue
		}
		value := strings.TrimSpace(line[eq+1:])
		value = strings.Trim(value, `"`)
		value = strings.ToLower(strings.TrimSpace(value))
		return value == "1" || value == "on" || value == "true"
	}
	return false
}
