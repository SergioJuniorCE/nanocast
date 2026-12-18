// [Hotkeys] parsing and target resolution for per-command hotkeys, ported
// from src/bindings.h. Pure: no registration or UI.
package main

import (
	"strings"

	"github.com/egoist/mygo"
)

type binding struct {
	HotkeyText string // trimmed, as written in settings.ini
	Target     string // trimmed app name, app ID or command ID
	Key        hotkey
}

type parsedBindings struct {
	Bindings []binding
	Invalid  []string // trimmed offending lines
}

// parseBindingsSection reads [Hotkeys] lines: NUL-separated (as
// GetPrivateProfileSection returns) or newline-separated.
func parseBindingsSection(section string) parsedBindings {
	var out parsedBindings
	for start := 0; start <= len(section); {
		end := start
		for end < len(section) && section[end] != 0 && section[end] != '\n' {
			end++
		}
		line := strings.TrimSpace(section[start:end])
		start = end + 1
		if end == len(section) && start > len(section) {
			break
		}
		if line == "" || line[0] == ';' {
			if end == len(section) {
				break
			}
			continue
		}
		eq := strings.IndexByte(line, '=')
		if eq < 0 {
			out.Invalid = append(out.Invalid, line)
			if end == len(section) {
				break
			}
			continue
		}
		hotkeyText := strings.TrimSpace(line[:eq])
		target := strings.TrimSpace(line[eq+1:])
		key, ok := parseHotkey(hotkeyText)
		if !ok || hotkeyText == "" || target == "" {
			out.Invalid = append(out.Invalid, line)
		} else {
			out.Bindings = append(out.Bindings, binding{HotkeyText: hotkeyText, Target: target, Key: key})
		}
		if end == len(section) {
			break
		}
	}
	return out
}

type bindingKind int

const (
	bindingNone bindingKind = iota
	bindingApp
	bindingCommand
)

type resolvedBinding struct {
	Kind    bindingKind
	App     int
	Command string
}

// resolveBindingTarget resolves an app ID, then a command ID, then an app
// name case-blind, like bindings::resolve.
func resolveBindingTarget(target string, apps []mygo.InstalledApp, commands []string) resolvedBinding {
	for i := range apps {
		if apps[i].ID == target {
			return resolvedBinding{Kind: bindingApp, App: i}
		}
	}
	for _, id := range commands {
		if id == target {
			return resolvedBinding{Kind: bindingCommand, Command: id}
		}
	}
	for i := range apps {
		if strings.EqualFold(apps[i].Name, target) {
			return resolvedBinding{Kind: bindingApp, App: i}
		}
	}
	return resolvedBinding{}
}
