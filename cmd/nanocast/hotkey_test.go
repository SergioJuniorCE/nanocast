package main

import "testing"

func isHotkey(text string, mods, vk uint32) bool {
	k, ok := parseHotkey(text)
	return ok && k.Mods == mods && k.VK == vk
}

func TestHotkeyParse(t *testing.T) {
	cases := []struct {
		text string
		mods uint32
		vk   uint32
	}{
		{"Alt+Space", modAlt, vkSpace},
		{"ctrl + alt + SPACE", modControl | modAlt, vkSpace},
		{"Control+Shift+K", modControl | modShift, 'K'},
		{"Win+7", modWin, '7'},
		{"F12", 0, vkF1 + 11},
		{"Ctrl+F24", modControl, vkF24},
		{"Ctrl++", modControl, vkOEMPlus},
	}
	for _, c := range cases {
		if !isHotkey(c.text, c.mods, c.vk) {
			t.Errorf("parseHotkey(%q) = %+v", c.text, mustParse(c.text))
		}
	}

	tapTest := func(win uint32) {
		var tap winTap
		if tap.event(win, false, false) {
			t.Error("power-up fired")
		}
		if tap.event(win, true, false) || tap.event(win, true, false) {
			t.Error("key down fired")
		}
		if !tap.event(win, false, false) {
			t.Error("solo Win release did not fire")
		}
		tap.event(win, true, false)
		tap.event('E', true, false)
		tap.event('E', false, false)
		tap.event(win, true, false)
		tap.event(win, true, false)
		tap.event(win, false, false)
		if tap.event(win, false, false) {
			t.Error("Win+E fired")
		}
		tap.event(win, true, true)
		if tap.event(win, false, false) {
			t.Error("modified Win fired")
		}
	}
	tapTest(vkLWin)
	tapTest(vkRWin)

	var tap winTap
	tap.event(vkLWin, true, false)
	tap.event(vkRWin, true, false)
	if tap.event(vkLWin, false, false) || tap.event(vkRWin, false, false) {
		t.Error("both Win keys fired")
	}
	for _, bad := range []string{"Win", "", "Ctrl+Alt", "Ctrl+A+B", "Ctrl+", "Ctrl+F25", "Ctrl+F01", "Hyper+Space"} {
		if _, ok := parseHotkey(bad); ok {
			t.Errorf("parseHotkey(%q) succeeded", bad)
		}
	}
}

func mustParse(text string) (out hotkey) {
	out, _ = parseHotkey(text)
	return out
}

func TestFormatHotkey(t *testing.T) {
	cases := []struct {
		mods, vk uint32
		want     string
	}{
		{modControl | modAlt, vkSpace, "Ctrl+Alt+Space"},
		{modAlt, vkSpace, "Alt+Space"},
		{0, vkDelete, "Delete"},
		{modControl | modShift, 'K', "Ctrl+Shift+K"},
		{modWin, vkF1 + 11, "Win+F12"},
		{modControl, vkControl, ""},
		{0, vkF24, "F24"},
	}
	for _, c := range cases {
		if got := formatHotkey(c.mods, c.vk); got != c.want {
			t.Errorf("formatHotkey(%#x, %#x) = %q, want %q", c.mods, c.vk, got, c.want)
		}
	}
	if k, ok := parseHotkey(formatHotkey(modControl|modAlt, vkSpace)); !ok || k.Mods != modControl|modAlt || k.VK != vkSpace {
		t.Errorf("round trip failed: %+v %v", k, ok)
	}
}
