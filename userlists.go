// [Aliases] and [Favorites] from settings.ini: section parsing and app/command
// resolution, ported from src/userlists.h. Pure logic.
package main

import (
	"sort"
	"strconv"
	"strings"

	"github.com/egoist/mygo"
)

type userAlias struct {
	Name   string
	Target string // app name, app ID, command ID or command title
}

// parseUserEntries reads "key=value" entries separated by NUL or newlines.
// Blank and comment lines are skipped; only the first '=' separates.
func parseUserEntries(text string) [][2]string {
	var entries [][2]string
	for start := 0; start < len(text); {
		end := start
		for end < len(text) && text[end] != 0 && text[end] != '\n' {
			end++
		}
		line := strings.TrimSpace(text[start:end])
		if line != "" && line[0] != ';' && line[0] != '#' {
			if eq := strings.IndexByte(line, '='); eq >= 0 {
				key := strings.TrimSpace(line[:eq])
				value := strings.TrimSpace(line[eq+1:])
				if key != "" && value != "" {
					entries = append(entries, [2]string{key, value})
				}
			}
		}
		if end >= len(text) {
			break
		}
		start = end + 1
	}
	return entries
}

func parseAliases(text string) []userAlias {
	var aliases []userAlias
	for _, entry := range parseUserEntries(text) {
		aliases = append(aliases, userAlias{Name: entry[0], Target: entry[1]})
	}
	return aliases
}

// parseFavorites orders `1=target`, `2=target` by numeric key; non-positive
// or non-numeric keys are ignored.
func parseFavorites(text string) []string {
	type numbered struct {
		n      int
		target string
	}
	var list []numbered
	for _, entry := range parseUserEntries(text) {
		key := entry[0]
		if len(key) == 0 || len(key) > 9 {
			continue
		}
		digits := true
		for i := 0; i < len(key); i++ {
			if key[i] < '0' || key[i] > '9' {
				digits = false
				break
			}
		}
		if !digits {
			continue
		}
		n, _ := strconv.Atoi(key)
		if n > 0 {
			list = append(list, numbered{n: n, target: entry[1]})
		}
	}
	sort.SliceStable(list, func(i, j int) bool { return list[i].n < list[j].n })
	favorites := make([]string, len(list))
	for i, item := range list {
		favorites[i] = item.target
	}
	return favorites
}

// resolveUserListTarget resolves an alias/favorite target to the palette row
// key: app ID then display name (case-insensitive), then command ID/title.
func resolveUserListTarget(target string, apps []mygo.InstalledApp, cmds []command) (string, bool) {
	for i := range apps {
		if strings.EqualFold(apps[i].ID, target) {
			return "app:" + apps[i].Path, true
		}
	}
	for i := range apps {
		if strings.EqualFold(apps[i].Name, target) {
			return "app:" + apps[i].Path, true
		}
	}
	for i := range cmds {
		if strings.EqualFold(cmds[i].id, target) || strings.EqualFold(cmds[i].title, target) {
			return cmds[i].id, true
		}
	}
	return "", false
}
