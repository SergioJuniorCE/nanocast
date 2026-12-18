package main

import (
	"fmt"
	"os"
	"path/filepath"
	"slices"
	"strconv"
	"strings"
	"unicode/utf8"
)

// User-defined commands: [Commands] in settings.ini and scripts under
// %APPDATA%\NanoCast\scripts, ported from NanoCast's src/customcommands.h.
type customCommandEntry struct {
	name string
	line string // keeps a leading '!' marker
	id   string // "command:<name>"
}

func customcommandsTrim(s string) string {
	return strings.Trim(s, " \t\r\n")
}

func customcommandsIDOf(name string) string { return "command:" + name }

// customcommandsParseSection parses NUL-separated or newline-separated
// "Name=command line" entries. Duplicate names are dropped case-insensitively,
// keeping the first.
func customcommandsParseSection(section string) []customCommandEntry {
	var entries []customCommandEntry
	start := 0
	for start <= len(section) {
		end := start
		for end < len(section) && section[end] != 0 && section[end] != '\n' {
			end++
		}
		line := customcommandsTrim(section[start:end])
		start = end + 1
		if line == "" || line[0] == ';' || line[0] == '#' {
			continue
		}
		eq := strings.IndexByte(line, '=')
		if eq < 0 {
			continue
		}
		name := customcommandsTrim(line[:eq])
		value := customcommandsTrim(line[eq+1:])
		if name == "" || value == "" {
			continue
		}
		duplicate := false
		for _, e := range entries {
			if strings.EqualFold(e.name, name) {
				duplicate = true
				break
			}
		}
		if !duplicate {
			entries = append(entries, customCommandEntry{name: name, line: value, id: customcommandsIDOf(name)})
		}
	}
	return entries
}

func customcommandsShowsOutput(line string) bool {
	text := customcommandsTrim(line)
	return text != "" && text[0] == '!'
}

// Script output screen limits: keep the last 64 KB of stdout/stderr and wait
// at most 15 seconds.
const (
	customcommandsOutputBytes     = 64 * 1024
	customcommandsOutputLines     = 500
	customcommandsOutputTimeoutMs = 15000
)

// customcommandsTailBytes keeps the last maxBytes, dropping any partial UTF-8
// sequence at the cut.
func customcommandsTailBytes(raw string, maxBytes int) string {
	if len(raw) <= maxBytes {
		return raw
	}
	start := len(raw) - maxBytes
	for start < len(raw) && raw[start]&0xC0 == 0x80 {
		start++
	}
	return raw[start:]
}

func customcommandsDecodeOutput(raw string) string {
	if raw == "" {
		return ""
	}
	text := raw
	if !utf8.ValidString(raw) {
		text = customcommandsDecodeLegacy([]byte(raw))
	}
	text = strings.TrimPrefix(text, "\ufeff")
	runes := []rune(text)
	var b strings.Builder
	b.Grow(len(text))
	for i := 0; i < len(runes); i++ {
		switch runes[i] {
		case 0:
		case '\r':
			if i+1 < len(runes) && runes[i+1] == '\n' {
				i++
			}
			b.WriteByte('\n')
		default:
			b.WriteRune(runes[i])
		}
	}
	return b.String()
}

// customcommandsPrepareOutput decodes the tail and splits it into lines; a
// final line break is not an extra blank line and at most maxLines newest
// lines are kept.
func customcommandsPrepareOutput(raw string, maxBytes, maxLines int) []string {
	text := customcommandsDecodeOutput(customcommandsTailBytes(raw, maxBytes))
	var lines []string
	start := 0
	for start <= len(text) {
		rel := strings.IndexByte(text[start:], '\n')
		nl := len(text)
		if rel >= 0 {
			nl = start + rel
		}
		lines = append(lines, text[start:nl])
		if nl == len(text) {
			break
		}
		start = nl + 1
	}
	if len(lines) > 0 && lines[len(lines)-1] == "" {
		lines = lines[:len(lines)-1]
	}
	if maxLines > 0 && len(lines) > maxLines {
		lines = lines[len(lines)-maxLines:]
	}
	return lines
}

type customcommandsOutputResult struct {
	started  bool
	timedOut bool
	exitCode uint32
	errText  string
	lines    []string
}

func customcommandsCommandText(line string) string {
	text := customcommandsTrim(line)
	if text != "" && text[0] == '!' {
		text = customcommandsTrim(text[1:])
	}
	return text
}

func customcommandsHasPlaceholder(line string) bool {
	return strings.Contains(line, "{query}")
}

// customcommandsTakeArgument splits "type name, space, argument" at a
// case-insensitive prefix trigger; the rest is trimmed.
func customcommandsTakeArgument(raw, trigger string) (head, arg string, ok bool) {
	if trigger == "" || len(raw) < len(trigger) {
		return "", "", false
	}
	if !strings.EqualFold(raw[:len(trigger)], trigger) {
		return "", "", false
	}
	if len(raw) == len(trigger) {
		return raw, "", true
	}
	if raw[len(trigger)] != ' ' && raw[len(trigger)] != '\t' {
		return "", "", false
	}
	return raw[:len(trigger)], customcommandsTrim(raw[len(trigger)+1:]), true
}

// customcommandsQuoteArg quotes one argument for CommandLineToArgvW / the C
// runtime parser.
func customcommandsQuoteArg(arg string) string {
	var b strings.Builder
	b.WriteByte('"')
	for i := 0; i < len(arg); {
		backslashes := 0
		for i < len(arg) && arg[i] == '\\' {
			backslashes++
			i++
		}
		if i == len(arg) {
			b.WriteString(strings.Repeat(`\`, backslashes*2))
			break
		}
		if arg[i] == '"' {
			b.WriteString(strings.Repeat(`\`, backslashes*2+1))
			b.WriteByte('"')
		} else {
			b.WriteString(strings.Repeat(`\`, backslashes))
			b.WriteByte(arg[i])
		}
		i++
	}
	b.WriteByte('"')
	return b.String()
}

// customcommandsExpand replaces every {query} with the quoted argument; an
// empty argument removes the placeholder.
func customcommandsExpand(line, argument string) string {
	out := customcommandsCommandText(line)
	replacement := ""
	if argument != "" {
		replacement = customcommandsQuoteArg(argument)
	}
	return strings.ReplaceAll(out, "{query}", replacement)
}

func customcommandsLowerExtension(filename string) string {
	dot := strings.LastIndexByte(filename, '.')
	if dot < 0 {
		return ""
	}
	return strings.ToLower(filename[dot:])
}

// customcommandsScriptLine builds the command line for a script file in the
// scripts folder, forwarding {query} as its argument.
func customcommandsScriptLine(path, extension string) string {
	ext := strings.ToLower(extension)
	switch ext {
	case ".ps1":
		return `powershell.exe -NoProfile -ExecutionPolicy Bypass -File "` + path + `" {query}`
	case ".cmd", ".bat":
		return `cmd.exe /d /c call "` + path + `" {query}`
	case ".lnk":
		return `cmd.exe /d /c start "" "` + path + `" {query}`
	default:
		return `"` + path + `" {query}`
	}
}

// customcommandsScanFolder scans dir non-recursively; each supported file
// becomes a command named after its file stem.
func customcommandsScanFolder(dir string) []customCommandEntry {
	if dir == "" {
		return nil
	}
	des, err := os.ReadDir(dir)
	if err != nil {
		return nil
	}
	var entries []customCommandEntry
	for _, de := range des {
		if de.IsDir() {
			continue
		}
		filename := de.Name()
		ext := customcommandsLowerExtension(filename)
		if ext != ".cmd" && ext != ".bat" && ext != ".ps1" && ext != ".exe" && ext != ".lnk" {
			continue
		}
		stem := filename[:len(filename)-len(ext)]
		if stem == "" {
			continue
		}
		path := filepath.Join(dir, filename)
		entries = append(entries, customCommandEntry{name: stem, line: customcommandsScriptLine(path, ext), id: customcommandsIDOf(stem)})
	}
	slices.SortStableFunc(entries, func(a, b customCommandEntry) int {
		la, lb := strings.ToLower(a.name), strings.ToLower(b.name)
		if la != lb {
			return strings.Compare(la, lb)
		}
		return strings.Compare(a.name, b.name)
	})
	var unique []customCommandEntry
	for _, e := range entries {
		if len(unique) > 0 && strings.EqualFold(unique[len(unique)-1].name, e.name) {
			continue
		}
		unique = append(unique, e)
	}
	return unique
}

// customcommandsAppendScripts joins the [Commands] entries with scripts; an
// ini command with the same name wins.
func customcommandsAppendScripts(entries []customCommandEntry, dir string) []customCommandEntry {
	for _, script := range customcommandsScanFolder(dir) {
		exists := false
		for _, e := range entries {
			if strings.EqualFold(e.name, script.name) {
				exists = true
				break
			}
		}
		if !exists {
			entries = append(entries, script)
		}
	}
	return entries
}

// --- Launcher integration ---

func customcommandsPromptArgument(l *launcher, name string) {
	quicklinksPromptArgument(l, name)
}

func customcommandsLaunch(l *launcher, e customCommandEntry, arg string) error {
	line := customcommandsExpand(e.line, arg)
	if line == "" {
		return nil
	}
	cwd := os.Getenv("USERPROFILE")
	if customcommandsShowsOutput(e.line) {
		go customcommandsRunOutput(l, e, line, cwd)
		return nil
	}
	if err := customcommandsRunBackground(line, cwd); err != nil {
		return fmt.Errorf("could not run %q: %w", e.name, err)
	}
	return nil
}

func customcommandsRunOutput(l *launcher, e customCommandEntry, line, cwd string) {
	res := customcommandsCaptureOutput(line, cwd, customcommandsOutputBytes, customcommandsOutputTimeoutMs)
	lines := res.lines
	if !res.started {
		msg := res.errText
		if msg == "" {
			msg = "The command could not start."
		}
		lines = []string{msg}
	} else if res.timedOut {
		lines = append(lines, fmt.Sprintf("[timed out after %d s]", customcommandsOutputTimeoutMs/1000))
	} else if res.exitCode != 0 {
		lines = append(lines, fmt.Sprintf("[exit code %d]", res.exitCode))
	}
	if l.panel == nil {
		return
	}
	l.panel.Update(func() {
		linesCopy := append([]string(nil), lines...)
		sc := &screen{
			title:       e.name,
			placeholder: "Search script output…",
			items: func(q string) []result {
				return customcommandsOutputRows(l, linesCopy, q)
			},
		}
		l.show()
		l.push(sc)
	})
}

func customcommandsOutputRows(l *launcher, lines []string, query string) []result {
	if len(lines) == 0 {
		return []result{{key: "script:none", kind: kindItem, title: "No output", right: "Script Output",
			action: "Script Output", keepOpen: true}}
	}
	needle := strings.ToLower(strings.TrimSpace(query))
	var out []result
	for i, line := range lines {
		if needle != "" && !strings.Contains(strings.ToLower(line), needle) {
			continue
		}
		line := line
		out = append(out, result{
			key:    "script:" + strconv.Itoa(i),
			kind:   kindItem,
			title:  line,
			right:  "Script Output",
			action: "Copy",
			run:    func() error { l.copyText(line); return nil },
		})
	}
	if len(out) == 0 {
		return []result{{key: "script:none", kind: kindItem, title: "No matching output", right: "Script Output",
			action: "Script Output", keepOpen: true}}
	}
	return out
}

func customcommandsCommands(l *launcher) []command {
	var out []command
	for _, e := range featureConfigFor(l).custom {
		e := e
		c := command{id: e.id, title: e.name}
		if customcommandsHasPlaceholder(e.line) {
			c.keepOpen = true
			c.run = func() error {
				customcommandsPromptArgument(l, e.name)
				return nil
			}
		} else {
			c.run = func() error { return customcommandsLaunch(l, e, "") }
		}
		out = append(out, c)
	}
	return out
}

func customcommandsResults(l *launcher, query string) []result {
	var out []result
	for _, e := range featureConfigFor(l).custom {
		if !customcommandsHasPlaceholder(e.line) {
			continue
		}
		arg, ok := quicklinksArgumentFor(query, e.name)
		if !ok || arg == "" {
			continue
		}
		e := e
		r := result{
			key: e.id, kind: kindItem, title: e.name, right: "Command", action: "Open Command",
			record: true,
			run:    func() error { return customcommandsLaunch(l, e, arg) },
		}
		if len(out) == 0 {
			r.section = "Commands"
		}
		out = append(out, r)
		break
	}
	return out
}

func init() {
	registerFeature(feature{
		name:     "customcommands",
		commands: customcommandsCommands,
		results:  customcommandsResults,
	})
}
