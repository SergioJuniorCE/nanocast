package main

// File-level helpers for the data backup/restore, sync and Raycast import
// features: file encoding, INI editing, snippets, ranking, custom commands
// and the clipboard.bin format (DPAPI-protected, UTF-16LE on Windows).

import (
	"bytes"
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"fmt"
	"math"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"unicode"
	"unicode/utf16"
	"unicode/utf8"
)

// ---- File helpers ----

func bkReadFile(path string, maxSize int64) ([]byte, bool) {
	if path == "" {
		return nil, false
	}
	info, err := os.Stat(path)
	if err != nil || info.IsDir() || info.Size() < 0 || info.Size() > maxSize {
		return nil, false
	}
	data, err := os.ReadFile(path)
	if err != nil {
		return nil, false
	}
	return data, true
}

func bkFileExists(path string) bool {
	if path == "" {
		return false
	}
	info, err := os.Stat(path)
	return err == nil && !info.IsDir()
}

func bkEnsureDir(dir string) bool {
	if dir == "" {
		return false
	}
	if info, err := os.Stat(dir); err == nil {
		return info.IsDir()
	}
	return os.MkdirAll(dir, 0o755) == nil
}

func bkWriteBytesAtomic(path string, data []byte) bool {
	tmp := path + ".tmp"
	if err := os.WriteFile(tmp, data, 0o644); err != nil {
		_ = os.Remove(tmp)
		return false
	}
	if err := os.Rename(tmp, path); err != nil {
		_ = os.Remove(tmp)
		return false
	}
	return true
}

func bkEncodeUTF16LE(text string) []byte {
	units := utf16.Encode([]rune(text))
	out := make([]byte, 2+len(units)*2)
	out[0], out[1] = 0xff, 0xfe
	for i, u := range units {
		binary.LittleEndian.PutUint16(out[2+i*2:], u)
	}
	return out
}

func bkWriteTextAtomic(path, text string, useUTF16 bool) bool {
	if useUTF16 {
		return bkWriteBytesAtomic(path, bkEncodeUTF16LE(text))
	}
	return bkWriteBytesAtomic(path, []byte(text))
}

func bkDecodeText(data []byte) string {
	if len(data) >= 2 && data[0] == 0xff && data[1] == 0xfe {
		n := (len(data) - 2) / 2
		units := make([]uint16, n)
		for i := range units {
			units[i] = binary.LittleEndian.Uint16(data[2+i*2:])
		}
		return bkFromUTF16(units)
	}
	if len(data) >= 3 && data[0] == 0xef && data[1] == 0xbb && data[2] == 0xbf {
		data = data[3:]
	}
	if len(data) == 0 {
		return ""
	}
	if utf8.Valid(data) {
		return string(data)
	}
	// ANSI fallback: Windows code page bytes are approximated as Latin-1.
	var b strings.Builder
	for _, c := range data {
		b.WriteRune(rune(c))
	}
	return b.String()
}

func bkCopyFileIfExists(src, dst string) bool {
	info, err := os.Stat(src)
	if err != nil || info.IsDir() {
		return true
	}
	data, err := os.ReadFile(src)
	if err != nil {
		return false
	}
	return os.WriteFile(dst, data, 0o644) == nil
}

func bkWildcardMatch(pattern, name string) bool {
	// Case-insensitive * and ? match, like FindFirstFile on Windows.
	p := []rune(strings.ToLower(pattern))
	n := []rune(strings.ToLower(name))
	pi, ni := 0, 0
	star, match := -1, 0
	for ni < len(n) {
		if pi < len(p) && (p[pi] == '?' || p[pi] == n[ni]) {
			pi++
			ni++
		} else if pi < len(p) && p[pi] == '*' {
			star = pi
			match = ni
			pi++
		} else if star >= 0 {
			pi = star + 1
			match++
			ni = match
		} else {
			return false
		}
	}
	for pi < len(p) && p[pi] == '*' {
		pi++
	}
	return pi == len(p)
}

func bkListDirectoryFiles(dir, pattern string) []string {
	entries, err := os.ReadDir(dir)
	if err != nil {
		return nil
	}
	var names []string
	for _, e := range entries {
		if e.IsDir() {
			continue
		}
		if bkWildcardMatch(pattern, e.Name()) {
			names = append(names, e.Name())
		}
	}
	sort.SliceStable(names, func(i, j int) bool {
		a, b := strings.ToLower(names[i]), strings.ToLower(names[j])
		if a != b {
			return a < b
		}
		return names[i] < names[j]
	})
	return names
}

func bkFileMtimeSeconds(path string) int64 {
	info, err := os.Stat(path)
	if err != nil {
		return 0
	}
	sec := info.ModTime().Unix()
	if sec < 0 {
		return 0
	}
	return sec
}

func bkSetFileMtime(path string, unix int64) {
	if unix <= 0 {
		return
	}
	t := timeFromUnix(unix)
	_ = os.Chtimes(path, t, t)
}

// ---- Settings INI text helpers ----

func bkTrim(s string) string { return strings.Trim(s, " \t\r\n") }

func bkSplitIniLines(text string) []string {
	var lines []string
	start, i := 0, 0
	for i < len(text) {
		if text[i] == '\r' || text[i] == '\n' {
			lines = append(lines, text[start:i])
			if text[i] == '\r' && i+1 < len(text) && text[i+1] == '\n' {
				i++
			}
			i++
			start = i
		} else {
			i++
		}
	}
	if start < len(text) {
		lines = append(lines, text[start:])
	}
	return lines
}

func bkJoinIniLines(lines []string) string {
	var b strings.Builder
	for _, line := range lines {
		b.WriteString(line)
		b.WriteString("\r\n")
	}
	return b.String()
}

func bkIniCommentOrBlank(line string) bool {
	t := bkTrim(line)
	return t == "" || t[0] == ';' || t[0] == '#'
}

func bkIniKeyValue(line string) (string, string, bool) {
	if bkIniCommentOrBlank(line) {
		return "", "", false
	}
	eq := strings.IndexByte(line, '=')
	if eq < 0 {
		return "", "", false
	}
	key := bkTrim(line[:eq])
	val := bkTrim(line[eq+1:])
	if key == "" {
		return "", "", false
	}
	return key, val, true
}

func bkIniSectionHeader(line string) (string, bool) {
	t := bkTrim(line)
	if len(t) >= 2 && t[0] == '[' && t[len(t)-1] == ']' {
		return bkTrim(t[1 : len(t)-1]), true
	}
	return "", false
}

func bkIniEntries(text, section string) [][2]string {
	var entries [][2]string
	in := false
	for _, line := range bkSplitIniLines(text) {
		if name, ok := bkIniSectionHeader(line); ok {
			in = strings.EqualFold(name, section)
			continue
		}
		if !in {
			continue
		}
		if k, v, ok := bkIniKeyValue(line); ok && v != "" {
			entries = append(entries, [2]string{k, v})
		}
	}
	return entries
}

func bkIniEntriesText(entries [][2]string) string {
	var b strings.Builder
	for _, kv := range entries {
		b.WriteString(kv[0])
		b.WriteByte('=')
		b.WriteString(kv[1])
		b.WriteByte('\n')
	}
	return b.String()
}

func bkIniValue(text, section, key string) string {
	for _, kv := range bkIniEntries(text, section) {
		if strings.EqualFold(kv[0], key) {
			return kv[1]
		}
	}
	return ""
}

func bkIniSectionRange(lines []string, sectionName string) (int, int, string) {
	header, end := -1, len(lines)
	for i, line := range lines {
		section, ok := bkIniSectionHeader(line)
		if !ok {
			continue
		}
		if header >= 0 {
			end = i
			break
		}
		if strings.EqualFold(section, sectionName) {
			header = i
		}
	}
	return header, end, ""
}

func bkIniSetSectionKey(lines *[]string, sectionName, key, value string) {
	header, end, _ := bkIniSectionRange(*lines, sectionName)
	if header < 0 {
		if n := len(*lines); n > 0 && bkTrim((*lines)[n-1]) != "" {
			*lines = append(*lines, "")
		}
		*lines = append(*lines, "["+sectionName+"]", key+"="+value)
		return
	}
	for i := header + 1; i < end; i++ {
		if k, _, ok := bkIniKeyValue((*lines)[i]); ok && strings.EqualFold(k, key) {
			(*lines)[i] = key + "=" + value
			return
		}
	}
	*lines = append(*lines, "")
	copy((*lines)[end+1:], (*lines)[end:])
	(*lines)[end] = key + "=" + value
}

func bkIniReplaceSection(lines *[]string, section string, entries [][2]string, mergeTargets bool) {
	header, end, _ := bkIniSectionRange(*lines, section)
	var kept []string
	insertAt := 0
	if header < 0 {
		if n := len(*lines); n > 0 && bkTrim((*lines)[n-1]) != "" {
			*lines = append(*lines, "")
		}
		*lines = append(*lines, "["+section+"]")
		header = len(*lines) - 1
		end = len(*lines)
		insertAt = len(*lines)
	} else {
		insertAt = end
		sawKey := false
		for i := header + 1; i < end; i++ {
			line := (*lines)[i]
			if !bkIniCommentOrBlank(line) {
				if _, v, ok := bkIniKeyValue(line); ok {
					drop := !mergeTargets
					if mergeTargets {
						drop = false
						for _, nv := range entries {
							if strings.EqualFold(v, nv[1]) {
								drop = true
								break
							}
						}
					}
					if drop {
						if !sawKey {
							insertAt = i
						}
						sawKey = true
						continue
					}
				}
			}
			kept = append(kept, line)
		}
		if !sawKey {
			for len(kept) > 0 && bkTrim(kept[len(kept)-1]) == "" {
				kept = kept[:len(kept)-1]
			}
			insertAt = header + 1 + len(kept)
		}
		// Replace lines header+1..end with kept.
		newLines := make([]string, 0, len(*lines))
		newLines = append(newLines, (*lines)[:header+1]...)
		newLines = append(newLines, kept...)
		newLines = append(newLines, (*lines)[end:]...)
		*lines = newLines
		end = header + 1 + len(kept)
		if insertAt > end {
			insertAt = end
		}
	}
	add := make([]string, 0, len(entries))
	for _, kv := range entries {
		add = append(add, kv[0]+"="+kv[1])
	}
	if insertAt > len(*lines) {
		insertAt = len(*lines)
	}
	out := make([]string, 0, len(*lines)+len(add))
	out = append(out, (*lines)[:insertAt]...)
	out = append(out, add...)
	out = append(out, (*lines)[insertAt:]...)
	*lines = out
}

func bkIniSetGeneralKey(lines *[]string, key, value string) {
	bkIniSetSectionKey(lines, "General", key, value)
}

func bkSetGeneralIniFile(path, key, value string) bool {
	var existing string
	if data, err := os.ReadFile(path); err == nil {
		existing = bkDecodeText(data)
	}
	lines := bkSplitIniLines(existing)
	bkIniSetGeneralKey(&lines, key, value)
	return bkWriteTextAtomic(path, bkJoinIniLines(lines), true)
}

// ---- Snippets ----

type bkSnippet struct {
	name    string
	keyword string
	text    string
}

func bkIsSpaceRune(c rune) bool {
	switch c {
	case ' ', '\t', '\n', '\r', '\f', '\v':
		return true
	}
	return c >= 0x80 && unicode.IsSpace(c)
}

func bkSnippetTrim(s string) string {
	return strings.TrimFunc(s, bkIsSpaceRune)
}

func bkSnippetParse(input string) []bkSnippet {
	var out []bkSnippet
	pos := 0
	if strings.HasPrefix(input, "\ufeff") {
		pos = len("\ufeff")
	}
	const (
		stOutside = iota
		stHeader
		stBody
	)
	state := stOutside
	var cur bkSnippet
	bodyStart := 0
	lineAt := func(start int) (end, next int) {
		end = start
		for end < len(input) && input[end] != '\n' && input[end] != '\r' {
			end++
		}
		next = end
		if next < len(input) {
			if input[next] == '\r' && next+1 < len(input) && input[next+1] == '\n' {
				next += 2
			} else {
				next++
			}
		}
		return
	}
	finishBody := func(bodyEnd int) {
		text := ""
		if bodyEnd >= bodyStart {
			text = input[bodyStart:bodyEnd]
		}
		if len(text) >= 2 && text[len(text)-2] == '\r' && text[len(text)-1] == '\n' {
			text = text[:len(text)-2]
		} else if len(text) > 0 && (text[len(text)-1] == '\n' || text[len(text)-1] == '\r') {
			text = text[:len(text)-1]
		}
		cur.text = text
		out = append(out, cur)
		cur = bkSnippet{}
		state = stOutside
	}
	for pos < len(input) {
		end, next := lineAt(pos)
		raw := input[pos:end]
		line := bkSnippetTrim(raw)
		lineStart := pos
		pos = next
		if state == stOutside {
			if len(line) >= 2 && line[0] == '[' && line[len(line)-1] == ']' {
				name := bkSnippetTrim(line[1 : len(line)-1])
				if name != "" {
					cur = bkSnippet{name: name}
					state = stHeader
				}
			}
			continue
		}
		if state == stHeader {
			if line == "" || line[0] == ';' || line[0] == '#' {
				continue
			}
			if line == "---" {
				state = stBody
				bodyStart = pos
				continue
			}
			if len(line) >= 2 && line[0] == '[' && line[len(line)-1] == ']' {
				cur = bkSnippet{}
				name := bkSnippetTrim(line[1 : len(line)-1])
				if name != "" {
					cur.name = name
				} else {
					state = stOutside
				}
				continue
			}
			if eq := strings.IndexByte(line, '='); eq >= 0 && strings.EqualFold(bkTrim(line[:eq]), "keyword") {
				cur.keyword = bkTrim(line[eq+1:])
			}
			continue
		}
		if line == "===" {
			finishBody(lineStart)
		}
	}
	if state == stBody {
		finishBody(len(input))
	}
	return out
}

func bkSnippetLoad(path string) []bkSnippet {
	data, ok := bkReadFile(path, 4<<20)
	if !ok || len(data) == 0 {
		return nil
	}
	text := strings.ToValidUTF8(string(data), "\uFFFD")
	text = strings.TrimPrefix(text, "\ufeff")
	return bkSnippetParse(text)
}

func bkSnippetHasLineBreak(s string) bool {
	return strings.ContainsAny(s, "\r\n\x00")
}

// ---- Snippet Markdown (upstream backup format) ----

func bkDefaultSnippetName(filename string) string {
	stem := filename
	if slash := strings.LastIndexByte(stem, '/'); slash >= 0 {
		stem = stem[slash+1:]
	}
	if len(stem) >= 3 && strings.EqualFold(stem[len(stem)-3:], ".md") {
		stem = stem[:len(stem)-3]
	}
	stem = strings.ReplaceAll(stem, "-", " ")
	runes := []rune(stem)
	start := true
	for i, c := range runes {
		if c == ' ' {
			start = true
		} else if start && c >= 'a' && c <= 'z' {
			runes[i] = c - 32
			start = false
		} else {
			start = false
		}
	}
	return string(runes)
}

func bkDecodeSnippetScalar(raw string) (string, bool) {
	value := strings.Trim(raw, " \t")
	if value == "" || value[0] != '"' {
		return "", false
	}
	var out strings.Builder
	for i := 1; i < len(value); {
		c := value[i]
		i++
		if c == '"' {
			for k := i; k < len(value); k++ {
				if value[k] != ' ' && value[k] != '\t' {
					return "", false
				}
			}
			return out.String(), true
		}
		if c == '\\' {
			if i >= len(value) {
				return "", false
			}
			e := value[i]
			i++
			switch e {
			case '\\':
				out.WriteByte('\\')
			case '"':
				out.WriteByte('"')
			case 'n':
				out.WriteByte('\n')
			case 'r':
				out.WriteByte('\r')
			case 't':
				out.WriteByte('\t')
			default:
				return "", false
			}
		} else {
			if c == '\n' || c == '\r' || c == '\t' {
				return "", false
			}
			out.WriteByte(c)
		}
	}
	return "", false
}

func bkEncodeSnippetScalar(text string) string {
	var b strings.Builder
	b.WriteByte('"')
	for i := 0; i < len(text); i++ {
		c := text[i]
		switch c {
		case '\\':
			b.WriteString(`\\`)
		case '"':
			b.WriteString(`\"`)
		case '\n':
			b.WriteString(`\n`)
		case '\r':
			b.WriteString(`\r`)
		case '\t':
			b.WriteString(`\t`)
		default:
			b.WriteByte(c)
		}
	}
	b.WriteByte('"')
	return b.String()
}

type bkParsedSnippet struct {
	snippet           bkSnippet
	enabled           bool
	showsConfirmation bool
	pinned            bool
	hasKeyword        bool
}

func bkParseSnippetMarkdown(content, filename string) (bkParsedSnippet, bool) {
	out := bkParsedSnippet{enabled: true}
	type lineT struct {
		text string
		end  int
	}
	var lines []lineT
	start, i := 0, 0
	for i < len(content) {
		c := content[i]
		if c != '\n' && c != '\r' {
			i++
			continue
		}
		end := i + 1
		if c == '\r' && end < len(content) && content[end] == '\n' {
			end++
		}
		lines = append(lines, lineT{content[start:i], end})
		start = end
		i = end
	}
	if start < len(content) || len(lines) == 0 {
		lines = append(lines, lineT{content[start:], len(content)})
	}
	if len(lines) == 0 || lines[0].text != "---" {
		out.snippet.name = bkDefaultSnippetName(filename)
		out.snippet.text = content
		return out, true
	}
	closing := -1
	for k := 1; k < len(lines); k++ {
		if lines[k].text == "---" {
			closing = k
			break
		}
	}
	if closing < 0 {
		return out, false
	}
	var name, keyword string
	hasName, hasKeyword := false, false
	var seen [5]bool
	for k := 1; k < closing; k++ {
		t := strings.Trim(lines[k].text, " \t")
		if t == "" {
			continue
		}
		colon := strings.IndexByte(t, ':')
		if colon < 0 {
			return out, false
		}
		rawKey := strings.Trim(t[:colon], " \t")
		if rawKey == "" {
			return out, false
		}
		key := strings.ToLower(rawKey)
		idx := -1
		switch key {
		case "name":
			idx = 0
		case "keyword":
			idx = 1
		case "enabled":
			idx = 2
		case "show_confirmation":
			idx = 3
		case "pinned":
			idx = 4
		}
		if idx < 0 || seen[idx] {
			return out, false
		}
		seen[idx] = true
		value := strings.Trim(t[colon+1:], " \t")
		if idx == 0 || idx == 1 {
			decoded, ok := bkDecodeSnippetScalar(value)
			if !ok {
				return out, false
			}
			if idx == 0 {
				trimmed := bkSnippetTrim(decoded)
				if trimmed != "" {
					name, hasName = decoded, true
				}
			} else {
				keyword, hasKeyword = decoded, true
				out.hasKeyword = true
			}
		} else {
			if value != "true" && value != "false" {
				return out, false
			}
			flag := value == "true"
			switch idx {
			case 2:
				out.enabled = flag
			case 3:
				out.showsConfirmation = flag
			case 4:
				out.pinned = flag
			}
		}
	}
	if hasName {
		out.snippet.name = name
	} else {
		out.snippet.name = bkDefaultSnippetName(filename)
	}
	if hasKeyword {
		out.snippet.keyword = keyword
	}
	out.snippet.text = content[lines[closing].end:]
	return out, true
}

func bkSerializeSnippetMarkdown(snippet bkSnippet) string {
	var b strings.Builder
	b.WriteString("---\nname: ")
	b.WriteString(bkEncodeSnippetScalar(snippet.name))
	b.WriteString("\n")
	if snippet.keyword != "" {
		b.WriteString("keyword: ")
		b.WriteString(bkEncodeSnippetScalar(snippet.keyword))
		b.WriteString("\n")
	}
	b.WriteString("enabled: true\nshow_confirmation: false\n---\n")
	b.WriteString(snippet.text)
	return b.String()
}

func bkSnippetSlug(name string) string {
	var slug strings.Builder
	sep := false
	for _, c := range name {
		low := unicode.ToLower(c)
		if unicode.IsLetter(low) || unicode.IsDigit(low) {
			if sep && slug.Len() > 0 {
				slug.WriteByte('-')
			}
			sep = false
			slug.WriteRune(low)
		} else {
			sep = true
		}
	}
	if slug.Len() == 0 {
		return "snippet"
	}
	return slug.String()
}

// ---- Ranking file (launcher-ranking.tsv) ----

type bkRankVisit struct {
	anchor   float64
	openedAt float64
	terms    []string
}

func bkRankingLoad(path string, now float64) map[string]bkRankVisit {
	table := map[string]bkRankVisit{}
	data, ok := bkReadFile(path, 64<<20)
	if !ok || len(data) == 0 {
		return table
	}
	text := strings.TrimPrefix(string(data), "\ufeff")
	for _, line := range strings.Split(text, "\n") {
		line = strings.TrimSuffix(line, "\r")
		if line == "" {
			continue
		}
		fields := strings.Split(line, "\t")
		if len(fields) < 3 || fields[2] == "" {
			continue
		}
		anchor, err1 := strconv.ParseFloat(strings.TrimSpace(fields[0]), 64)
		opened, err2 := strconv.ParseFloat(strings.TrimSpace(fields[1]), 64)
		if err1 != nil || err2 != nil || !(anchor > now) {
			continue
		}
		v := bkRankVisit{anchor: anchor, openedAt: opened}
		for i := 3; i < len(fields) && len(v.terms) < 3; i++ {
			if fields[i] != "" {
				v.terms = append(v.terms, fields[i])
			}
		}
		table[fields[2]] = v
	}
	return table
}

func bkRankingSave(table map[string]bkRankVisit, path string) bool {
	tmp := path + ".tmp"
	var b strings.Builder
	keys := make([]string, 0, len(table))
	for k := range table {
		keys = append(keys, k)
	}
	sort.Strings(keys)
	for _, k := range keys {
		v := table[k]
		fmt.Fprintf(&b, "%.3f\t%.3f\t%s", v.anchor, v.openedAt, k)
		for _, t := range v.terms {
			b.WriteByte('\t')
			b.WriteString(t)
		}
		b.WriteByte('\n')
	}
	if err := os.WriteFile(tmp, []byte(b.String()), 0o644); err != nil {
		_ = os.Remove(tmp)
		return false
	}
	if err := os.Rename(tmp, path); err != nil {
		_ = os.Remove(tmp)
		return false
	}
	return true
}

// ---- Custom commands ----

type bkCommand struct {
	name string
	line string
	id   string
}

func bkCommandID(name string) string { return "command:" + name }

func bkParseCommandsSection(section string) []bkCommand {
	var entries []bkCommand
	start := 0
	for start <= len(section) {
		end := start
		for end < len(section) && section[end] != 0 && section[end] != '\n' {
			end++
		}
		line := bkTrim(section[start:end])
		start = end + 1
		if line == "" || line[0] == ';' || line[0] == '#' {
			continue
		}
		eq := strings.IndexByte(line, '=')
		if eq < 0 {
			continue
		}
		name := bkTrim(line[:eq])
		value := bkTrim(line[eq+1:])
		if name == "" || value == "" {
			continue
		}
		dup := false
		for _, e := range entries {
			if strings.EqualFold(e.name, name) {
				dup = true
				break
			}
		}
		if !dup {
			entries = append(entries, bkCommand{name: name, line: value, id: bkCommandID(name)})
		}
	}
	return entries
}

func bkCommandText(line string) string {
	text := bkTrim(line)
	if strings.HasPrefix(text, "!") {
		text = bkTrim(text[1:])
	}
	return text
}

func bkShowsOutput(line string) bool {
	text := bkTrim(line)
	return strings.HasPrefix(text, "!")
}

// ---- Clipboard history (clipboard.bin + clips/<hash>.bin) ----

const (
	bkClipMaxEntries       = 200
	bkClipMaxChars         = 32768
	bkClipMaxFiles         = 100
	bkClipPreviewChars     = 256
	bkClipMaxImageBytes    = 20 << 20
	bkClipMaxImages        = 50
	bkClipMaxStoredEntries = bkClipMaxEntries * 4
)

type bkClipKind uint8

const (
	bkClipText bkClipKind = iota
	bkClipImage
	bkClipFiles
)

type bkClipEntry struct {
	kind     bkClipKind
	text     string
	paths    []string
	hash     string
	width    int
	height   int
	bytes    uint32
	length   uint32
	onDisk   bool
	copiedAt float64
	pinnedAt float64
}

func (e *bkClipEntry) isPinned() bool { return e.pinnedAt != 0 }

type bkClipHistory struct {
	entries []bkClipEntry
	dir     string
}

func bkUTF16(s string) []uint16 { return utf16.Encode([]rune(s)) }

func bkFromUTF16(units []uint16) string { return string(utf16.Decode(units)) }

func bkHashBytes(data []byte) string {
	sum := sha256.Sum256(data)
	return hex.EncodeToString(sum[:])
}

func bkUTF16LEBytes(units []uint16) []byte {
	out := make([]byte, len(units)*2)
	for i, u := range units {
		binary.LittleEndian.PutUint16(out[i*2:], u)
	}
	return out
}

func bkTextHash(text string) string {
	return bkHashBytes(bkUTF16LEBytes(bkUTF16(text)))
}

func bkClipSafeName(name string) bool {
	if len(name) == 0 || len(name) > 128 {
		return false
	}
	for i := 0; i < len(name); i++ {
		c := name[i]
		if !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-') {
			return false
		}
	}
	return true
}

func bkClipEntryLength(e *bkClipEntry) int {
	if e.length != 0 {
		return int(e.length)
	}
	return len(bkUTF16(e.text))
}

func bkSamePaths(a, b []string) bool {
	if len(a) != len(b) {
		return false
	}
	for i := range a {
		if !strings.EqualFold(a[i], b[i]) {
			return false
		}
	}
	return true
}

func (h *bkClipHistory) unpinnedCount() int {
	n := 0
	for i := range h.entries {
		if !h.entries[i].isPinned() {
			n++
		}
	}
	return n
}

func (h *bkClipHistory) hasUnpinned() bool { return h.unpinnedCount() != 0 }

func (h *bkClipHistory) removeBlob(hash string) {
	if h.dir != "" {
		_ = os.Remove(filepath.Join(h.dir, hash+".bin"))
	}
}

func (h *bkClipHistory) eraseAt(i int) {
	if i < 0 || i >= len(h.entries) {
		return
	}
	e := &h.entries[i]
	if e.kind == bkClipImage || (e.kind == bkClipText && e.onDisk) {
		h.removeBlob(e.hash)
	}
	h.entries = append(h.entries[:i], h.entries[i+1:]...)
}

func (h *bkClipHistory) remove(i int) { h.eraseAt(i) }

func (h *bkClipHistory) findText(text string) int {
	hash := bkTextHash(text)
	units := len(bkUTF16(text))
	for i := range h.entries {
		e := &h.entries[i]
		if e.kind != bkClipText {
			continue
		}
		eh := e.hash
		if eh == "" && !e.onDisk {
			eh = bkTextHash(e.text)
		}
		if eh == hash && bkClipEntryLength(e) == units {
			return i
		}
	}
	return -1
}

func (h *bkClipHistory) loadText(e *bkClipEntry) (string, bool) {
	if e.kind != bkClipText {
		return "", false
	}
	if !e.onDisk {
		return e.text, true
	}
	return bkReadTextBlob(h.dir, e.hash, e.length)
}

func (h *bkClipHistory) externalizeText(e *bkClipEntry) bool {
	if e.kind != bkClipText || e.onDisk {
		return true
	}
	units := bkUTF16(e.text)
	if e.length == 0 {
		e.length = uint32(len(units))
	}
	if e.hash == "" {
		e.hash = bkTextHash(e.text)
	}
	if len(units) <= bkClipPreviewChars || h.dir == "" {
		return true
	}
	if !bkWriteTextBlob(h.dir, e.hash, e.text) {
		return false
	}
	e.text = bkFromUTF16(units[:bkClipPreviewChars])
	e.onDisk = true
	return true
}

func (h *bkClipHistory) trim() {
	for h.unpinnedCount() > bkClipMaxEntries {
		for i := len(h.entries) - 1; i >= 0; i-- {
			if !h.entries[i].isPinned() {
				h.eraseAt(i)
				break
			}
		}
	}
}

func (h *bkClipHistory) add(text string, now float64) bool {
	units := bkUTF16(text)
	if len(units) > bkClipMaxChars || strings.Trim(text, " \t\r\n") == "" {
		return false
	}
	if existing := h.findText(text); existing >= 0 {
		h.promote(existing, now)
		return true
	}
	e := bkClipEntry{kind: bkClipText, text: text, hash: bkTextHash(text), length: uint32(len(units)), copiedAt: now}
	if !h.externalizeText(&e) {
		return false
	}
	h.entries = append([]bkClipEntry{e}, h.entries...)
	h.trim()
	return true
}

func (h *bkClipHistory) addFiles(paths []string, now float64) bool {
	if len(paths) == 0 || len(paths) > bkClipMaxFiles {
		return false
	}
	total := 0
	for _, p := range paths {
		if p == "" {
			return false
		}
		total += len(bkUTF16(p))
		if total > bkClipMaxChars {
			return false
		}
	}
	for i := range h.entries {
		if h.entries[i].kind == bkClipFiles && bkSamePaths(h.entries[i].paths, paths) {
			h.promote(i, now)
			return true
		}
	}
	e := bkClipEntry{kind: bkClipFiles, paths: append([]string(nil), paths...), copiedAt: now}
	h.entries = append([]bkClipEntry{e}, h.entries...)
	h.trim()
	return true
}

func (h *bkClipHistory) addImage(hash string, width, height int, nbytes uint32, now float64) bool {
	if !bkClipSafeName(hash) || width <= 0 || height <= 0 || nbytes == 0 || nbytes > bkClipMaxImageBytes {
		return false
	}
	for i := range h.entries {
		if h.entries[i].kind == bkClipImage && h.entries[i].hash == hash {
			h.promote(i, now)
			return true
		}
	}
	images := 0
	for i := range h.entries {
		if h.entries[i].kind == bkClipImage {
			images++
		}
	}
	if images >= bkClipMaxImages {
		victim := -1
		for i := len(h.entries) - 1; i >= 0; i-- {
			if h.entries[i].kind == bkClipImage && !h.entries[i].isPinned() {
				victim = i
				break
			}
		}
		if victim < 0 {
			return false
		}
		h.eraseAt(victim)
	}
	e := bkClipEntry{kind: bkClipImage, hash: hash, width: width, height: height, bytes: nbytes, copiedAt: now}
	h.entries = append([]bkClipEntry{e}, h.entries...)
	h.trim()
	return true
}

func (h *bkClipHistory) promote(i int, now float64) {
	if i < 0 || i >= len(h.entries) || h.entries[i].isPinned() {
		return
	}
	e := h.entries[i]
	e.copiedAt = now
	h.entries = append(h.entries[:i], h.entries[i+1:]...)
	h.entries = append([]bkClipEntry{e}, h.entries...)
}

func (h *bkClipHistory) togglePin(i int, now float64) {
	if i < 0 || i >= len(h.entries) {
		return
	}
	if h.entries[i].isPinned() {
		h.entries[i].pinnedAt = 0
	} else {
		h.entries[i].pinnedAt = now
	}
}

func (h *bkClipHistory) clear() {
	var kept []bkClipEntry
	for i := range h.entries {
		e := &h.entries[i]
		if e.isPinned() {
			kept = append(kept, *e)
		} else if e.kind == bkClipImage || (e.kind == bkClipText && e.onDisk) {
			h.removeBlob(e.hash)
		}
	}
	h.entries = kept
}

func bkClipSerialize(h *bkClipHistory) []byte {
	var out bytes.Buffer
	out.WriteString("TCB3")
	u32 := func(v uint32) {
		var b [4]byte
		binary.LittleEndian.PutUint32(b[:], v)
		out.Write(b[:])
	}
	f64 := func(v float64) {
		var b [8]byte
		binary.LittleEndian.PutUint64(b[:], math.Float64bits(v))
		out.Write(b[:])
	}
	writeUnits := func(s string) {
		for _, u := range bkUTF16(s) {
			var b [2]byte
			binary.LittleEndian.PutUint16(b[:], u)
			out.Write(b[:])
		}
	}
	for i := range h.entries {
		e := &h.entries[i]
		f64(e.copiedAt)
		f64(e.pinnedAt)
		out.WriteByte(byte(e.kind))
		switch e.kind {
		case bkClipText:
			units := bkUTF16(e.text)
			n := uint32(len(units))
			length := e.length
			if length == 0 {
				length = n
			}
			hash := e.hash
			if hash == "" && !e.onDisk {
				hash = bkTextHash(e.text)
			}
			u32(n)
			writeUnits(e.text)
			u32(length)
			if e.onDisk {
				out.WriteByte(1)
			} else {
				out.WriteByte(0)
			}
			u32(uint32(len(bkUTF16(hash))))
			writeUnits(hash)
		case bkClipFiles:
			u32(uint32(len(e.paths)))
			for _, p := range e.paths {
				u32(uint32(len(bkUTF16(p))))
				writeUnits(p)
			}
		default:
			u32(uint32(len(bkUTF16(e.hash))))
			writeUnits(e.hash)
			var b [4]byte
			binary.LittleEndian.PutUint32(b[:], uint32(int32(e.width)))
			out.Write(b[:])
			binary.LittleEndian.PutUint32(b[:], uint32(int32(e.height)))
			out.Write(b[:])
			binary.LittleEndian.PutUint32(b[:], e.bytes)
			out.Write(b[:])
		}
	}
	return out.Bytes()
}

func bkClipDeserialize(p []byte) *bkClipHistory {
	h := &bkClipHistory{}
	at := 0
	readU32 := func() (uint32, bool) {
		if at+4 > len(p) {
			return 0, false
		}
		v := binary.LittleEndian.Uint32(p[at : at+4])
		at += 4
		return v, true
	}
	readU8 := func() (byte, bool) {
		if at+1 > len(p) {
			return 0, false
		}
		v := p[at]
		at++
		return v, true
	}
	readF64 := func() (float64, bool) {
		if at+8 > len(p) {
			return 0, false
		}
		v := math.Float64frombits(binary.LittleEndian.Uint64(p[at : at+8]))
		at += 8
		return v, true
	}
	readUnits := func(n uint32) (string, bool) {
		if n > bkClipMaxChars || at > len(p) || uint64(len(p)-at)/2 < uint64(n) {
			return "", false
		}
		units := make([]uint16, n)
		for i := range units {
			units[i] = binary.LittleEndian.Uint16(p[at+i*2:])
		}
		at += int(n) * 2
		return bkFromUTF16(units), true
	}
	current := len(p) >= 4 && string(p[:4]) == "TCB3"
	isV2 := len(p) >= 4 && string(p[:4]) == "TCB2"
	if current || isV2 {
		at = 4
		for at < len(p) && len(h.entries) < bkClipMaxStoredEntries {
			var e bkClipEntry
			copiedAt, ok1 := readF64()
			pinnedAt, ok2 := readF64()
			kind, ok3 := readU8()
			if !ok1 || !ok2 || !ok3 || kind > byte(bkClipFiles) {
				break
			}
			e.copiedAt, e.pinnedAt, e.kind = copiedAt, pinnedAt, bkClipKind(kind)
			ok := true
			switch e.kind {
			case bkClipText:
				n, okN := readU32()
				if !okN {
					ok = false
					break
				}
				text, okT := readUnits(n)
				if !okT {
					ok = false
					break
				}
				e.text = text
				if current {
					length, okL := readU32()
					onDisk, okD := readU8()
					hl, okH := readU32()
					if !okL || !okD || onDisk > 1 || !okH || hl > 128 {
						ok = false
						break
					}
					var hash string
					if hl > 0 {
						hash, ok = readUnits(hl)
						if !ok {
							break
						}
					}
					e.length = length
					e.onDisk = onDisk != 0
					e.hash = hash
					if e.onDisk {
						if n > bkClipPreviewChars || length <= bkClipPreviewChars || length > bkClipMaxChars || !bkClipSafeName(e.hash) {
							ok = false
						}
					} else {
						if length != n {
							ok = false
						} else if e.hash == "" {
							e.hash = bkTextHash(e.text)
						}
					}
				} else {
					e.length = n
					e.hash = bkTextHash(e.text)
				}
			case bkClipFiles:
				count, okC := readU32()
				if !okC || count > bkClipMaxFiles {
					ok = false
					break
				}
				var chars uint32
				for i := uint32(0); i < count; i++ {
					n, okN := readU32()
					if !okN || n > bkClipMaxChars || at > len(p) || uint64(len(p)-at)/2 < uint64(n) || chars+n > bkClipMaxChars {
						ok = false
						break
					}
					chars += n
					path, okP := readUnits(n)
					if !okP {
						ok = false
						break
					}
					e.paths = append(e.paths, path)
				}
			default:
				n, okN := readU32()
				if !okN || n == 0 || n > 128 {
					ok = false
					break
				}
				hash, okH := readUnits(n)
				if !okH {
					ok = false
					break
				}
				e.hash = hash
				if at+12 > len(p) {
					ok = false
					break
				}
				e.width = int(int32(binary.LittleEndian.Uint32(p[at:])))
				at += 4
				e.height = int(int32(binary.LittleEndian.Uint32(p[at:])))
				at += 4
				e.bytes = binary.LittleEndian.Uint32(p[at:])
				at += 4
			}
			if !ok {
				break
			}
			h.entries = append(h.entries, e)
		}
		return h
	}
	for at+12 <= len(p) && len(h.entries) < bkClipMaxEntries {
		var e bkClipEntry
		e.copiedAt = math.Float64frombits(binary.LittleEndian.Uint64(p[at : at+8]))
		n := binary.LittleEndian.Uint32(p[at+8 : at+12])
		at += 12
		if n > bkClipMaxChars || uint64(len(p)-at) < uint64(n)*2 {
			break
		}
		units := make([]uint16, n)
		for i := range units {
			units[i] = binary.LittleEndian.Uint16(p[at+i*2:])
		}
		at += int(n) * 2
		e.kind = bkClipText
		e.text = bkFromUTF16(units)
		e.length = n
		e.hash = bkTextHash(e.text)
		h.entries = append(h.entries, e)
	}
	return h
}

func bkClipSave(h *bkClipHistory, path string) bool {
	plain := bkClipSerialize(h)
	enc, ok := bkProtectData(plain)
	if !ok {
		return false
	}
	return bkWriteBytesAtomic(path, enc)
}

func bkClipLoad(path, dir string) *bkClipHistory {
	data, ok := bkReadFile(path, (64<<20)-1)
	if !ok {
		return &bkClipHistory{dir: dir}
	}
	plain, ok := bkUnprotectData(data)
	if !ok {
		return &bkClipHistory{dir: dir}
	}
	h := bkClipDeserialize(plain)
	h.dir = dir
	for i := range h.entries {
		if h.entries[i].kind == bkClipText {
			_ = h.externalizeText(&h.entries[i])
		}
	}
	return h
}

func bkClipImagePath(dir, hash string) string { return filepath.Join(dir, hash+".bin") }

func bkClipWriteImage(dir, hash string, data []byte) bool {
	if dir == "" || !bkClipSafeName(hash) || len(data) == 0 || len(data) > bkClipMaxImageBytes {
		return false
	}
	_ = os.MkdirAll(dir, 0o755)
	enc, ok := bkProtectData(data)
	if !ok {
		return false
	}
	return bkWriteBytesAtomic(bkClipImagePath(dir, hash), enc)
}

func bkClipReadImage(dir, hash string) ([]byte, bool) {
	if dir == "" || !bkClipSafeName(hash) {
		return nil, false
	}
	enc, ok := bkReadFile(bkClipImagePath(dir, hash), 64<<20)
	if !ok {
		return nil, false
	}
	data, ok := bkUnprotectData(enc)
	if !ok || len(data) > bkClipMaxImageBytes {
		return nil, false
	}
	return data, true
}

func bkWriteTextBlob(dir, hash, text string) bool {
	units := bkUTF16(text)
	if len(units) == 0 || len(units) > bkClipMaxChars {
		return false
	}
	return bkClipWriteImage(dir, hash, bkUTF16LEBytes(units))
}

func bkReadTextBlob(dir, hash string, length uint32) (string, bool) {
	if length == 0 || length > bkClipMaxChars {
		return "", false
	}
	data, ok := bkClipReadImage(dir, hash)
	if !ok || uint64(len(data)) != uint64(length)*2 {
		return "", false
	}
	units := make([]uint16, length)
	for i := range units {
		units[i] = binary.LittleEndian.Uint16(data[i*2:])
	}
	return bkFromUTF16(units), true
}

func bkPNGSize(p []byte) (int, int, bool) {
	sig := []byte{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A}
	if len(p) < 24 || !bytes.Equal(p[:8], sig) || string(p[12:16]) != "IHDR" {
		return 0, 0, false
	}
	if bkBe32(p[8:12]) != 13 {
		return 0, 0, false
	}
	w := bkBe32(p[16:20])
	h := bkBe32(p[20:24])
	if w == 0 || h == 0 || w > 100000 || h > 100000 {
		return 0, 0, false
	}
	return int(w), int(h), true
}
