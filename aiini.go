package main

import (
	"os"
	"strings"
)

// Minimal settings.ini helper until the shared settings layer lands. Names are
// prefixed so they do not collide with the helper another feature is adding.

func ncReadText(path string) string {
	data, err := os.ReadFile(path)
	if err != nil {
		return ""
	}
	return string(data)
}

func ncIniSectionLines(text, section string) []string {
	var out []string
	in := false
	for _, line := range strings.Split(strings.ReplaceAll(text, "\r\n", "\n"), "\n") {
		trimmed := strings.TrimSpace(line)
		if strings.HasPrefix(trimmed, "[") && strings.HasSuffix(trimmed, "]") {
			name := strings.TrimSpace(trimmed[1 : len(trimmed)-1])
			in = strings.EqualFold(name, section)
			continue
		}
		if in && trimmed != "" && !strings.HasPrefix(trimmed, ";") && !strings.HasPrefix(trimmed, "#") {
			out = append(out, trimmed)
		}
	}
	return out
}

func ncIniValueFromLines(lines []string, key string) (string, bool) {
	for _, line := range lines {
		eq := strings.IndexByte(line, '=')
		if eq < 0 {
			continue
		}
		if strings.EqualFold(strings.TrimSpace(line[:eq]), key) {
			return strings.TrimSpace(line[eq+1:]), true
		}
	}
	return "", false
}

func ncIniValue(text, section, key string) string {
	v, _ := ncIniValueFromLines(ncIniSectionLines(text, section), key)
	return v
}

func ncIniSetSectionKey(text, section, key, value string) string {
	newline := "\n"
	if strings.Contains(text, "\r\n") {
		newline = "\r\n"
	}
	trailing := text == "" || strings.HasSuffix(text, "\n")
	body := strings.ReplaceAll(text, "\r\n", "\n")
	body = strings.TrimSuffix(body, "\n")
	var lines []string
	if body != "" {
		lines = strings.Split(body, "\n")
	}
	start, end := -1, len(lines)
	for i, line := range lines {
		trimmed := strings.TrimSpace(line)
		if strings.HasPrefix(trimmed, "[") && strings.HasSuffix(trimmed, "]") {
			name := strings.TrimSpace(trimmed[1 : len(trimmed)-1])
			if start >= 0 {
				end = i
				break
			}
			if strings.EqualFold(name, section) {
				start = i
			}
		}
	}
	entry := strings.TrimSpace(key) + "=" + value
	updated := false
	if start >= 0 {
		for i := start + 1; i < end; i++ {
			trimmed := strings.TrimSpace(lines[i])
			if strings.HasPrefix(trimmed, ";") || strings.HasPrefix(trimmed, "#") {
				continue
			}
			eq := strings.IndexByte(trimmed, '=')
			if eq >= 0 && strings.EqualFold(strings.TrimSpace(trimmed[:eq]), key) {
				lines[i] = entry
				updated = true
				break
			}
		}
		if !updated {
			rest := append([]string{entry}, lines[start+1:]...)
			lines = append(append([]string{}, lines[:start+1]...), rest...)
		}
	} else {
		if len(lines) > 0 && strings.TrimSpace(lines[len(lines)-1]) != "" {
			lines = append(lines, "")
		}
		lines = append(lines, "["+section+"]", entry)
	}
	out := strings.Join(lines, newline)
	if trailing {
		out += newline
	}
	return out
}
