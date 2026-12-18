// Hotkey parsing, canonical formatting and the Win-key tap detector, ported
// from src/hotkey.h. Pure logic; the Windows layout lookup and low-level
// keyboard hook live in hotkey_windows.go.
package main

import (
	"strconv"
	"strings"
)

// Win32 modifier and virtual-key values as RegisterHotKey and the INI files use them.
const (
	modAlt     = 0x1
	modControl = 0x2
	modShift   = 0x4
	modWin     = 0x8

	vkBack     = 0x08
	vkTab      = 0x09
	vkReturn   = 0x0D
	vkShift    = 0x10
	vkControl  = 0x11
	vkMenu     = 0x12
	vkEscape   = 0x1B
	vkSpace    = 0x20
	vkPrior    = 0x21
	vkNext     = 0x22
	vkEnd      = 0x23
	vkHome     = 0x24
	vkLeft     = 0x25
	vkUp       = 0x26
	vkRight    = 0x27
	vkDown     = 0x28
	vkInsert   = 0x2D
	vkDelete   = 0x2E
	vkLWin     = 0x5B
	vkRWin     = 0x5C
	vkApps     = 0x5D
	vkF1       = 0x70
	vkF24      = 0x87
	vkLShift   = 0xA0
	vkRShift   = 0xA1
	vkLControl = 0xA2
	vkRControl = 0xA3
	vkLMenu    = 0xA4
	vkRMenu    = 0xA5
	vkOEMPlus  = 0xBB
)

type hotkey struct {
	Mods uint32
	VK   uint32
}

var hotkeyNames = map[string]struct {
	mods uint32
	vk   uint32
}{
	"ctrl":      {mods: modControl},
	"control":   {mods: modControl},
	"alt":       {mods: modAlt},
	"shift":     {mods: modShift},
	"win":       {mods: modWin},
	"space":     {vk: vkSpace},
	"tab":       {vk: vkTab},
	"enter":     {vk: vkReturn},
	"esc":       {vk: vkEscape},
	"backspace": {vk: vkBack},
	"insert":    {vk: vkInsert},
	"delete":    {vk: vkDelete},
	"home":      {vk: vkHome},
	"end":       {vk: vkEnd},
	"pageup":    {vk: vkPrior},
	"pagedown":  {vk: vkNext},
	"up":        {vk: vkUp},
	"down":      {vk: vkDown},
	"left":      {vk: vkLeft},
	"right":     {vk: vkRight},
}

// charToVK is swapped for the real keyboard layout lookup on Windows.
var charToVK = defaultCharToVK

// vkToChar is swapped for MapVirtualKeyW on Windows.
var vkToChar = func(uint32) rune { return 0 }

// defaultCharToVK covers the US punctuation rows for non-Windows builds.
func defaultCharToVK(r rune) (uint32, bool) {
	switch r {
	case '+':
		return vkOEMPlus, true
	case '-':
		return 0xBD, true
	case '[':
		return 0xDB, true
	case ']':
		return 0xDD, true
	case '\\':
		return 0xDC, true
	case ';':
		return 0xBA, true
	case '\'':
		return 0xDE, true
	case ',':
		return 0xBC, true
	case '.':
		return 0xBE, true
	case '/':
		return 0xBF, true
	case '`':
		return 0xC0, true
	}
	return 0, false
}

// parseHotkey reads text like "Ctrl+Alt+Space" into RegisterHotKey's
// modifiers and virtual key. Case-blind; the last '+' may be the key itself.
func parseHotkey(text string) (hotkey, bool) {
	var key hotkey
	for start := 0; start <= len(text); {
		if start >= len(text) {
			return hotkey{}, false
		}
		plus := len(text)
		if rel := strings.IndexByte(text[start+1:], '+'); rel >= 0 {
			plus = start + 1 + rel
		}
		part := strings.Trim(text[start:plus], " \t")
		start = plus + 1
		if part == "" {
			return hotkey{}, false
		}
		lower := strings.ToLower(part)

		var vk uint32
		found := false
		if n, ok := hotkeyNames[lower]; ok {
			found = true
			if n.mods != 0 {
				key.Mods |= n.mods
			} else {
				vk = n.vk
			}
		}
		switch {
		case found:
		case len(lower) == 1 && ((lower[0] >= 'a' && lower[0] <= 'z') || (lower[0] >= '0' && lower[0] <= '9')):
			vk = uint32(lower[0] - 'a' + 'A')
			if lower[0] >= '0' && lower[0] <= '9' {
				vk = uint32(lower[0])
			}
		case len(lower) >= 2 && len(lower) <= 3 && lower[0] == 'f':
			suffix := lower[1:]
			if n, err := strconv.Atoi(suffix); err == nil && n >= 1 && n <= 24 && strconv.Itoa(n) == suffix {
				vk = uint32(vkF1 + n - 1)
			}
		default:
			if r := []rune(lower); len(r) == 1 {
				if v, ok := charToVK(r[0]); ok && v != 0 {
					vk = v
				}
			}
		}
		if !found && vk == 0 {
			return hotkey{}, false
		}
		if vk != 0 {
			if key.VK != 0 {
				return hotkey{}, false // two keys
			}
			key.VK = vk
		}
	}
	if key.VK == 0 {
		return hotkey{}, false
	}
	return key, true
}

// winOnly reports whether text asks NanoCast to listen for a lone Win key.
func winOnly(text string) bool { return strings.EqualFold(strings.TrimSpace(text), "Win") }

// formatHotkey produces the canonical text parseHotkey reads back, or "" when
// the key cannot be named.
func formatHotkey(mods, vk uint32) string {
	if vk == 0 {
		return ""
	}
	switch vk {
	case vkControl, vkLControl, vkRControl,
		vkMenu, vkLMenu, vkRMenu,
		vkShift, vkLShift, vkRShift,
		vkLWin, vkRWin, vkApps:
		return ""
	}
	var key string
	switch vk {
	case vkSpace:
		key = "Space"
	case vkTab:
		key = "Tab"
	case vkReturn:
		key = "Enter"
	case vkEscape:
		key = "Esc"
	case vkBack:
		key = "Backspace"
	case vkInsert:
		key = "Insert"
	case vkDelete:
		key = "Delete"
	case vkHome:
		key = "Home"
	case vkEnd:
		key = "End"
	case vkPrior:
		key = "PageUp"
	case vkNext:
		key = "PageDown"
	case vkUp:
		key = "Up"
	case vkDown:
		key = "Down"
	case vkLeft:
		key = "Left"
	case vkRight:
		key = "Right"
	default:
		switch {
		case (vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9'):
			key = string(rune(vk))
		case vk >= vkF1 && vk <= vkF24:
			key = "F" + strconv.Itoa(int(vk-vkF1+1))
		default:
			if ch := vkToChar(vk); ch >= 0x20 && ch < 0x7F {
				key = string(ch)
			}
		}
	}
	if key == "" {
		return ""
	}
	var out strings.Builder
	if mods&modControl != 0 {
		out.WriteString("Ctrl+")
	}
	if mods&modAlt != 0 {
		out.WriteString("Alt+")
	}
	if mods&modShift != 0 {
		out.WriteString("Shift+")
	}
	if mods&modWin != 0 {
		out.WriteString("Win+")
	}
	out.WriteString(key)
	formatted := out.String()
	if _, ok := parseHotkey(formatted); !ok {
		return ""
	}
	return formatted
}

// winTap detects a Win key pressed and released alone, without another key
// or modifier in between. Wrapped through event's default otherHeld so the
// hook and the ported tests share one state machine.
type winTap struct {
	held  uint32
	alone bool
}

func (t *winTap) event(vk uint32, down, otherHeld bool) bool {
	if vk != vkLWin && vk != vkRWin {
		t.alone = false
		return false
	}
	bit := uint32(1)
	if vk == vkRWin {
		bit = 2
	}
	if down {
		if t.held&bit == 0 {
			t.alone = t.held == 0 && !otherHeld
		}
		t.held |= bit
		return false
	}
	fire := t.alone && t.held == bit
	t.held &^= bit
	t.alone = false
	return fire
}
