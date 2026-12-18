package main

import (
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
)

// Minimal local settings.ini reader/writer for palette features that need
// [Favorites] and [Hotkeys] before the full settings helpers land.

type palettePair struct {
	key, value string
}

func paletteSettingsPath(configDir string) string {
	return filepath.Join(configDir, "settings.ini")
}

func paletteReadFile(path string) string {
	data, err := os.ReadFile(path)
	if err != nil {
		return ""
	}
	return string(data)
}

// paletteSection returns key=value entries of an INI section, skipping blank
// and comment lines. Text may use newlines or NUL separators.
func paletteSection(text, section string) []palettePair {
	var out []palettePair
	in := false
	for _, raw := range strings.FieldsFunc(text, func(r rune) bool { return r == '\n' || r == '\r' || r == 0 }) {
		line := strings.TrimSpace(raw)
		if line == "" || line[0] == ';' || line[0] == '#' {
			continue
		}
		if line[0] == '[' && line[len(line)-1] == ']' {
			in = strings.EqualFold(strings.TrimSpace(line[1:len(line)-1]), section)
			continue
		}
		if !in {
			continue
		}
		eq := strings.IndexByte(line, '=')
		if eq < 0 {
			continue
		}
		key := strings.TrimSpace(line[:eq])
		value := strings.TrimSpace(line[eq+1:])
		if key != "" && value != "" {
			out = append(out, palettePair{key, value})
		}
	}
	return out
}

// paletteParseFavorites returns [Favorites] values in numeric key order.
func paletteParseFavorites(text string) []string {
	type numbered struct {
		n     int
		value string
	}
	var list []numbered
	for _, p := range paletteSection(text, "Favorites") {
		if len(p.key) == 0 || len(p.key) > 9 {
			continue
		}
		digits := true
		for i := 0; i < len(p.key); i++ {
			if p.key[i] < '0' || p.key[i] > '9' {
				digits = false
				break
			}
		}
		if !digits {
			continue
		}
		n, err := strconv.Atoi(p.key)
		if err != nil || n <= 0 {
			continue
		}
		list = append(list, numbered{n, p.value})
	}
	sort.SliceStable(list, func(i, j int) bool { return list[i].n < list[j].n })
	out := make([]string, len(list))
	for i, entry := range list {
		out[i] = entry.value
	}
	return out
}

// paletteParseHotkeys returns [Hotkeys] targets and their hotkey text. In the
// file the hotkey is the key: "Ctrl+Alt+T=Windows Terminal".
func paletteParseHotkeys(text string) (targets, keys []string) {
	for _, p := range paletteSection(text, "Hotkeys") {
		if p.key == "" || p.value == "" {
			continue
		}
		targets = append(targets, p.value)
		keys = append(keys, p.key)
	}
	return targets, keys
}

// paletteFavoriteValue reports whether line is a numbered favorite entry and
// returns its app target.
func paletteFavoriteValue(line string) (string, bool) {
	line = strings.TrimSpace(line)
	if line == "" || line[0] == ';' || line[0] == '#' {
		return "", false
	}
	eq := strings.IndexByte(line, '=')
	if eq < 0 {
		return "", false
	}
	key := strings.TrimSpace(line[:eq])
	if len(key) == 0 || len(key) > 9 {
		return "", false
	}
	for i := 0; i < len(key); i++ {
		if key[i] < '0' || key[i] > '9' {
			return "", false
		}
	}
	n, err := strconv.Atoi(key)
	if err != nil || n <= 0 {
		return "", false
	}
	value := strings.TrimSpace(line[eq+1:])
	if value == "" {
		return "", false
	}
	return value, true
}

// paletteWriteFavorite adds or removes an app from [Favorites], preserving
// comments and other sections. Other lines are left byte-for-byte intact.
func paletteWriteFavorite(path, appName, appID string, add bool) error {
	text := paletteReadFile(path)
	crlf := strings.Contains(text, "\r\n")
	text = strings.ReplaceAll(text, "\r\n", "\n")
	lines := strings.Split(text, "\n")
	if len(lines) == 1 && lines[0] == "" {
		lines = nil
	}
	matches := func(value string) bool {
		return strings.EqualFold(value, appName) || (appID != "" && strings.EqualFold(value, appID))
	}

	sectionStart, sectionEnd := -1, len(lines)
	for i, line := range lines {
		trimmed := strings.TrimSpace(line)
		if len(trimmed) >= 2 && trimmed[0] == '[' && trimmed[len(trimmed)-1] == ']' {
			name := strings.TrimSpace(trimmed[1 : len(trimmed)-1])
			if sectionStart >= 0 {
				sectionEnd = i
				break
			}
			if strings.EqualFold(name, "Favorites") {
				sectionStart = i
			}
		}
	}
	if sectionStart >= 0 {
		for i := sectionStart + 1; i < sectionEnd; i++ {
			if value, ok := paletteFavoriteValue(lines[i]); ok && matches(value) {
				if add {
					return nil
				}
				lines = append(lines[:i], lines[i+1:]...)
				return paletteWriteLines(path, lines, crlf)
			}
		}
		if !add {
			return nil
		}
		maxKey := 0
		insertAt := sectionStart + 1
		for i := sectionStart + 1; i < sectionEnd; i++ {
			if _, ok := paletteFavoriteValue(lines[i]); ok {
				eq := strings.IndexByte(lines[i], '=')
				if n, err := strconv.Atoi(strings.TrimSpace(lines[i][:eq])); err == nil && n > maxKey {
					maxKey = n
				}
				insertAt = i + 1
			} else if strings.TrimSpace(lines[i]) != "" && !strings.HasPrefix(strings.TrimSpace(lines[i]), ";") && !strings.HasPrefix(strings.TrimSpace(lines[i]), "#") {
				insertAt = i + 1
			}
		}
		line := strconv.Itoa(maxKey+1) + "=" + appName
		lines = append(lines[:insertAt], append([]string{line}, lines[insertAt:]...)...)
		return paletteWriteLines(path, lines, crlf)
	}
	if !add {
		return nil
	}
	if len(lines) > 0 && strings.TrimSpace(lines[len(lines)-1]) != "" {
		lines = append(lines, "")
	}
	lines = append(lines, "[Favorites]", "1="+appName)
	return paletteWriteLines(path, lines, crlf)
}

func paletteWriteLines(path string, lines []string, crlf bool) error {
	sep := "\n"
	if crlf {
		sep = "\r\n"
	}
	out := strings.Join(lines, sep)
	if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
		return err
	}
	tmp := path + ".tmp"
	if err := os.WriteFile(tmp, []byte(out), 0o644); err != nil {
		return err
	}
	return os.Rename(tmp, path)
}

// reloadUserLists reads [Favorites] and [Hotkeys] from settings.ini. Invalid
// [Hotkeys] lines are not bound, so they show no row keycap.
func (l *launcher) reloadUserLists() {
	text := settingsSnapshot() // no disk read on every show
	l.favorites = paletteParseFavorites(text)
	var section strings.Builder
	for _, entry := range settingSection("Hotkeys") {
		section.WriteString(entry[0])
		section.WriteByte('=')
		section.WriteString(entry[1])
		section.WriteByte('\n')
	}
	parsed := parseBindingsSection(section.String())
	l.hotkeyTargets = l.hotkeyTargets[:0]
	l.hotkeyKeys = l.hotkeyKeys[:0]
	for _, b := range parsed.Bindings {
		l.hotkeyTargets = append(l.hotkeyTargets, b.Target)
		l.hotkeyKeys = append(l.hotkeyKeys, b.HotkeyText)
	}
}
