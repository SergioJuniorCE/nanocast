package main

import (
	"errors"
	"strings"
)

// suiIniStore is the Settings window's view of settings.ini through
// settings.go: Set buffers edits, Save writes them in one pass (keeping
// comments and unknown keys) and fires the reload hooks.
type suiIniStore struct {
	pending []suiPending
}

type suiPending struct{ section, key, value string }

func (s *suiIniStore) Get(section, key string) (string, bool) {
	for i := len(s.pending) - 1; i >= 0; i-- {
		if p := s.pending[i]; strings.EqualFold(p.section, section) && strings.EqualFold(p.key, key) {
			return p.value, true
		}
	}
	return lookupSetting(settingsSnapshot(), section, key)
}

func (s *suiIniStore) Set(section, key, value string) {
	s.pending = append(s.pending, suiPending{section, key, value})
}

func (s *suiIniStore) Save() error {
	pending := s.pending
	s.pending = nil
	return editSettingsFile(func(lines *[]string) {
		for _, p := range pending {
			iniSetSectionKey(lines, p.section, p.key, p.value)
		}
	})
}

func (s *suiIniStore) Reload() error {
	s.pending = nil
	reloadSettingsFile()
	return nil
}

func (s *suiIniStore) Entries(section string) []suiEntry {
	var out []suiEntry
	for _, kv := range settingSection(section) {
		out = append(out, suiEntry{Key: kv[0], Value: kv[1]})
	}
	return out
}

// ReplaceSection swaps a section's key=value lines for entries, keeping its
// comments and blank lines in place.
func (s *suiIniStore) ReplaceSection(section string, entries []suiEntry) error {
	return editSettingsFile(func(lines *[]string) { replaceIniSection(lines, section, entries) })
}

func replaceIniSection(lines *[]string, section string, entries []suiEntry) {
	ls := *lines
	header, end := -1, len(ls)
	for i, line := range ls {
		if name, ok := iniSectionHeader(line); ok {
			if header != -1 {
				end = i
				break
			}
			if strings.EqualFold(name, section) {
				header = i
			}
		}
	}
	add := make([]string, 0, len(entries))
	for _, e := range entries {
		add = append(add, e.Key+"="+e.Value)
	}
	if header == -1 {
		if len(ls) > 0 && trimIni(ls[len(ls)-1]) != "" {
			ls = append(ls, "")
		}
		*lines = append(append(ls, "["+section+"]"), add...)
		return
	}
	kept := append([]string(nil), ls[:header+1]...)
	for _, line := range ls[header+1 : end] {
		if _, _, ok := iniKeyValue(line); !ok {
			kept = append(kept, line)
		}
	}
	// New entries go after the section's comments, before trailing blank lines.
	at := len(kept)
	for at > header+1 && trimIni(kept[at-1]) == "" {
		at--
	}
	tail := append([]string(nil), kept[at:]...)
	kept = append(append(kept[:at], add...), tail...)
	*lines = append(kept, ls[end:]...)
}

// editSettingsFile applies edit to settings.ini's lines, writes it atomically,
// refreshes the cache and notifies onSettingsReload listeners.
func editSettingsFile(edit func(lines *[]string)) error {
	settingsMu.RLock()
	path := settingsFilePath
	settingsMu.RUnlock()
	if path == "" {
		return errors.New("settings path is not configured")
	}
	text, exists, err := readSettingsFile(path)
	if err != nil {
		return err
	}
	if !exists {
		text = settingsSnapshot()
	}
	lines := splitIniLines(text)
	edit(&lines)
	updated := joinIniLines(lines)
	if err := writeSettingsFileAtomic(path, updated); err != nil {
		return err
	}
	settingsMu.Lock()
	settingsCacheText = updated
	settingsMu.Unlock()
	notifySettingsReload()
	return nil
}
