package main

// Raycast import: RAYCFG3 container decryption, payload mapping and merging
// into NanoCast's file formats. Port of the C++ raycastimport.h and the
// file-level parts of raycastui.h.

import (
	"bytes"
	"compress/gzip"
	"crypto/aes"
	"crypto/cipher"
	"encoding/binary"
	"encoding/hex"
	"errors"
	"io"
	"io/fs"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
	"time"
	"unicode/utf8"

	"golang.org/x/crypto/scrypt"
)

type rayError int

const (
	rayErrNone rayError = iota
	rayErrNotRaycastFile
	rayErrIncorrectPassphrase
	rayErrCorrupt
	rayErrTooLarge
)

func rayErrorText(e rayError) string {
	switch e {
	case rayErrNotRaycastFile:
		return "This doesn't look like a Raycast export (.rayconfig)."
	case rayErrIncorrectPassphrase:
		return "Incorrect passphrase, or the file is corrupted."
	case rayErrCorrupt:
		return "The Raycast export could not be read."
	case rayErrTooLarge:
		return "This export is too large to import. Clear some Raycast clipboard history and export again."
	}
	return ""
}

// ---- scrypt and AES-GCM helpers ----

func rayScrypt(pass, salt []byte, n, r, p, dkLen int) []byte {
	if n < 2 || n&(n-1) != 0 || r == 0 || p == 0 || dkLen == 0 {
		return nil
	}
	key, err := scrypt.Key(pass, salt, n, r, p, dkLen)
	if err != nil {
		return nil
	}
	return key
}

func rayAESGCMSeal(key, iv, plain []byte) ([]byte, []byte, bool) {
	if len(key) != 32 {
		return nil, nil, false
	}
	block, err := aes.NewCipher(key)
	if err != nil {
		return nil, nil, false
	}
	gcm, err := cipher.NewGCMWithNonceSize(block, len(iv))
	if err != nil {
		return nil, nil, false
	}
	out := gcm.Seal(nil, iv, plain, nil)
	if len(out) < 16 {
		return nil, nil, false
	}
	ctLen := len(out) - 16
	ct := append([]byte(nil), out[:ctLen]...)
	tag := append([]byte(nil), out[ctLen:]...)
	return ct, tag, true
}

func rayAESGCMOpen(key, iv, ct, tag []byte) ([]byte, bool) {
	if len(key) != 32 || len(tag) != 16 {
		return nil, false
	}
	block, err := aes.NewCipher(key)
	if err != nil {
		return nil, false
	}
	gcm, err := cipher.NewGCMWithNonceSize(block, len(iv))
	if err != nil {
		return nil, false
	}
	combined := make([]byte, 0, len(ct)+len(tag))
	combined = append(combined, ct...)
	combined = append(combined, tag...)
	plain, err := gcm.Open(nil, iv, combined, nil)
	if err != nil {
		return nil, false
	}
	return plain, true
}

// ---- gzip ----

type rayGunzipStatus int

const (
	rayGunzipOk rayGunzipStatus = iota
	rayGunzipNotGzip
	rayGunzipCorrupt
	rayGunzipTooLarge
)

type rayLimitWriter struct {
	buf      bytes.Buffer
	max      int
	tooLarge bool
}

func (w *rayLimitWriter) Write(p []byte) (int, error) {
	if len(p) == 0 {
		return 0, nil
	}
	if w.buf.Len()+len(p) > w.max {
		w.tooLarge = true
		return 0, io.ErrShortWrite
	}
	return w.buf.Write(p)
}

func rayGunzip(data []byte, maxOutput int) ([]byte, rayGunzipStatus) {
	if len(data) < 18 || data[0] != 0x1f || data[1] != 0x8b || data[2] != 8 {
		return nil, rayGunzipNotGzip
	}
	zr, err := gzip.NewReader(bytes.NewReader(data))
	if err != nil {
		return nil, rayGunzipCorrupt
	}
	defer zr.Close()
	w := &rayLimitWriter{max: maxOutput}
	_, err = io.Copy(w, zr)
	if w.tooLarge {
		return nil, rayGunzipTooLarge
	}
	if err != nil {
		return nil, rayGunzipCorrupt
	}
	if err := zr.Close(); err != nil {
		return nil, rayGunzipCorrupt
	}
	return w.buf.Bytes(), rayGunzipOk
}

// ---- RAYCFG3 container ----

func rayIsExport(data []byte) bool {
	return len(data) >= 8 && string(data[:8]) == "RAYCFG3\n"
}

func rayBecauseHex16(text string, out *[16]byte) bool {
	if len(text) != 32 {
		return false
	}
	decoded, err := hex.DecodeString(text)
	if err != nil || len(decoded) != 16 {
		return false
	}
	copy(out[:], decoded)
	return true
}

func rayDecrypt(raw []byte, passphrase string) ([]byte, rayError) {
	if !rayIsExport(raw) {
		return nil, rayErrNotRaycastFile
	}
	const fixedHeader = 12
	const maxHeader = 1024 * 1024
	const maxPayload = 512 << 20
	if len(raw) < fixedHeader {
		return nil, rayErrCorrupt
	}
	headerLength := int(binary.LittleEndian.Uint32(raw[8:12]))
	if headerLength == 0 || headerLength > maxHeader || fixedHeader+headerLength >= len(raw) {
		return nil, rayErrCorrupt
	}
	payloadStart := fixedHeader + headerLength
	payloadEnd := len(raw) - 16
	if payloadEnd <= payloadStart {
		return nil, rayErrCorrupt
	}
	headerJSON, status := rayGunzip(raw[fixedHeader:payloadStart], maxHeader)
	if status != rayGunzipOk {
		return nil, rayErrCorrupt
	}
	header, ok := bkParseJSON(headerJSON)
	if !ok || header.kind != bkJSONObject {
		return nil, rayErrCorrupt
	}
	schema, ok := header.get("schemaVersion").getInt()
	if !ok || schema != 3 {
		return nil, rayErrCorrupt
	}
	enc := header.get("encryption")
	if enc == nil || enc.kind != bkJSONObject {
		return nil, rayErrCorrupt
	}
	ivJSON := enc.get("iv")
	saltJSON := enc.get("salt")
	if ivJSON == nil || ivJSON.kind != bkJSONString || saltJSON == nil || saltJSON.kind != bkJSONString {
		return nil, rayErrCorrupt
	}
	var iv, salt [16]byte
	if !rayBecauseHex16(ivJSON.str, &iv) || !rayBecauseHex16(saltJSON.str, &salt) {
		return nil, rayErrCorrupt
	}
	cipherLen := payloadEnd - payloadStart
	if cipherLen > maxPayload+64 {
		return nil, rayErrTooLarge
	}
	key := rayScrypt([]byte(passphrase), salt[:], 16384, 8, 1, 32)
	if len(key) != 32 {
		return nil, rayErrCorrupt
	}
	gzipped, opened := rayAESGCMOpen(key, iv[:], raw[payloadStart:payloadEnd], raw[payloadEnd:])
	if !opened {
		return nil, rayErrIncorrectPassphrase
	}
	payload, status := rayGunzip(gzipped, maxPayload)
	if status == rayGunzipTooLarge {
		return nil, rayErrTooLarge
	}
	if status != rayGunzipOk {
		return nil, rayErrCorrupt
	}
	return payload, rayErrNone
}

// ---- Mapping the payload ----

type rayQuicklink struct{ name, link string }
type raySnippet struct{ name, keyword, text string }
type rayAlias struct{ name, target string }
type rayFavorite struct{ target string }
type rayHotkey struct{ chord, target string }
type rayClip struct {
	text      string
	createdAt float64
	pinned    bool
}

type rayParsed struct {
	quicklinks                                                           []rayQuicklink
	snippets                                                             []raySnippet
	aliases                                                              []rayAlias
	favorites                                                            []rayFavorite
	hotkeys                                                              []rayHotkey
	clips                                                                []rayClip
	skippedQuicklinks, skippedSnippets, skippedAliases, skippedFavorites int
	skippedHotkeys, skippedClips                                         int
}

func rayParseIso8601(s string) (float64, bool) {
	digits := func(at, count int) (int, bool) {
		if at+count > len(s) {
			return 0, false
		}
		v := 0
		for i := 0; i < count; i++ {
			c := s[at+i]
			if c < '0' || c > '9' {
				return 0, false
			}
			v = v*10 + int(c-'0')
		}
		return v, true
	}
	if len(s) < 20 {
		return 0, false
	}
	year, ok1 := digits(0, 4)
	month, ok2 := digits(5, 2)
	day, ok3 := digits(8, 2)
	hour, ok4 := digits(11, 2)
	minute, ok5 := digits(14, 2)
	second, ok6 := digits(17, 2)
	if !ok1 || s[4] != '-' || !ok2 || s[7] != '-' || !ok3 || (s[10] != 'T' && s[10] != 't') ||
		!ok4 || s[13] != ':' || !ok5 || s[16] != ':' || !ok6 {
		return 0, false
	}
	if month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59 || second > 60 {
		return 0, false
	}
	mdays := [12]int{31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31}
	maxDay := mdays[month-1]
	leap := (year%4 == 0 && year%100 != 0) || year%400 == 0
	if month == 2 && leap {
		maxDay = 29
	}
	if day > maxDay {
		return 0, false
	}
	pos := 19
	fraction := 0.0
	if pos < len(s) && s[pos] == '.' {
		pos++
		start := pos
		scale := 0.1
		for pos < len(s) && s[pos] >= '0' && s[pos] <= '9' {
			fraction += float64(s[pos]-'0') * scale
			scale *= 0.1
			pos++
		}
		if pos == start {
			return 0, false
		}
	}
	offsetSeconds := 0
	if pos < len(s) && (s[pos] == 'Z' || s[pos] == 'z') {
		pos++
	} else if pos < len(s) && (s[pos] == '+' || s[pos] == '-') {
		sign := 1
		if s[pos] == '-' {
			sign = -1
		}
		pos++
		oh, ok1 := digits(pos, 2)
		if !ok1 || pos+2 >= len(s) || s[pos+2] != ':' {
			return 0, false
		}
		om, ok2 := digits(pos+3, 2)
		if !ok2 || oh > 23 || om > 59 {
			return 0, false
		}
		offsetSeconds = sign * (oh*3600 + om*60)
		pos += 5
	} else {
		return 0, false
	}
	if pos != len(s) {
		return 0, false
	}
	y := year
	if month <= 2 {
		y--
	}
	var era int64
	if y >= 0 {
		era = int64(y) / 400
	} else {
		era = int64(y-399) / 400
	}
	yoe := y - int(era*400)
	mp := month - 3
	if month <= 2 {
		mp = month + 9
	}
	doy := (153*mp+2)/5 + day - 1
	doe := yoe*365 + yoe/4 - yoe/100 + doy
	days := era*146097 + int64(doe) - 719468
	seconds := float64(days)*86400 + float64(hour*3600+minute*60+second) + fraction - float64(offsetSeconds)
	return seconds, true
}

func rayRewrittenLink(link string) string {
	var result strings.Builder
	position := 0
	for position < len(link) {
		rel := strings.IndexByte(link[position:], '{')
		if rel < 0 {
			break
		}
		opening := position + rel
		relClose := strings.IndexByte(link[opening+1:], '}')
		if relClose < 0 {
			break
		}
		closing := opening + 1 + relClose
		result.WriteString(link[position:opening])
		body := link[opening+1 : closing]
		trimmed := bkSnippetTrim(body)
		commandEnd := 0
		for commandEnd < len(trimmed) && !bkIsSpaceRune(rune(trimmed[commandEnd])) && trimmed[commandEnd] != '=' && trimmed[commandEnd] != '|' {
			commandEnd++
		}
		if strings.ToLower(trimmed[:commandEnd]) == "query" {
			result.WriteString("{argument")
			result.WriteString(trimmed[commandEnd:])
			result.WriteByte('}')
		} else {
			result.WriteByte('{')
			result.WriteString(body)
			result.WriteByte('}')
		}
		position = closing + 1
	}
	result.WriteString(link[position:])
	return result.String()
}

func rayAppPathFromCommandID(id string) (string, bool) {
	at := strings.Index(id, "::=::")
	if at < 0 {
		return "", false
	}
	tail := id[at+5:]
	if tail == "" {
		return "", false
	}
	return tail, true
}

func rayAppNameFromPath(rawPath string) (string, bool) {
	path := bkTrim(rawPath)
	for len(path) > 0 && (path[len(path)-1] == '/' || path[len(path)-1] == '\\') {
		path = path[:len(path)-1]
	}
	at := strings.LastIndexAny(path, "/\\")
	name := path
	if at >= 0 {
		name = path[at+1:]
	}
	if len(name) >= 4 && strings.EqualFold(name[len(name)-4:], ".app") {
		name = name[:len(name)-4]
	}
	name = bkTrim(name)
	if name == "" {
		return "", false
	}
	return name, true
}

func rayAppNameFromCommand(command *bkJSON) (string, bool) {
	id := command.get("id")
	if id == nil || id.kind != bkJSONString {
		return "", false
	}
	path, ok := rayAppPathFromCommandID(id.str)
	if !ok {
		return "", false
	}
	return rayAppNameFromPath(path)
}

var rayCarbonKeys = map[int64]string{
	0: "A", 1: "S", 2: "D", 3: "F", 4: "H", 5: "G", 6: "Z", 7: "X", 8: "C",
	9: "V", 11: "B", 12: "Q", 13: "W", 14: "E", 15: "R", 16: "Y", 17: "T",
	18: "1", 19: "2", 20: "3", 21: "4", 22: "6", 23: "5", 24: "=", 25: "9",
	26: "7", 27: "-", 28: "8", 29: "0", 30: "]", 31: "O", 32: "U", 33: "[",
	34: "I", 35: "P", 36: "Enter", 37: "L", 38: "J", 39: "'", 40: "K", 41: ";",
	42: "\\", 43: ",", 44: "/", 45: "N", 46: "M", 47: ".", 48: "Tab", 49: "Space",
	50: "`", 51: "Backspace", 53: "Esc", 96: "F5", 97: "F6", 98: "F7", 99: "F3",
	100: "F8", 101: "F9", 103: "F11", 105: "F13", 106: "F16", 107: "F14", 109: "F10",
	111: "F12", 113: "F15", 115: "Home", 116: "PageUp", 117: "Delete", 118: "F4",
	119: "End", 120: "F2", 121: "PageDown", 122: "F1", 123: "Left", 124: "Right",
	125: "Down", 126: "Up", 64: "F17", 79: "F18", 80: "F19", 90: "F20",
}

func rayHotkeyFromJSON(hk *bkJSON) (string, bool) {
	if hk == nil || hk.kind != bkJSONObject {
		return "", false
	}
	kind := hk.get("kind")
	shortcut := kind.get("shortcut")
	if shortcut == nil || shortcut.kind != bkJSONObject {
		return "", false
	}
	key := shortcut.get("key")
	if key == nil || key.kind != bkJSONObject {
		return "", false
	}
	typ := key.get("type")
	codeJSON := key.get("code")
	if typ == nil || typ.kind != bkJSONString || typ.str != "LayoutIndependent" || codeJSON == nil {
		return "", false
	}
	code, ok := codeJSON.getInt()
	if !ok {
		return "", false
	}
	keyName, ok := rayCarbonKeys[code]
	if !ok {
		return "", false
	}
	meta, ctrl, alt, shift := false, false, false, false
	if mods := shortcut.get("modifiers"); mods != nil && mods.kind == bkJSONArray {
		for i := range mods.arr {
			entry := &mods.arr[i]
			if entry.kind != bkJSONObject {
				continue
			}
			mod := entry.get("modifier")
			if mod == nil || mod.kind != bkJSONString {
				continue
			}
			switch mod.str {
			case "Meta":
				meta = true
			case "Ctrl":
				ctrl = true
			case "Alt":
				alt = true
			case "Shift":
				shift = true
			}
		}
	}
	var parts []string
	if ctrl {
		parts = append(parts, "Ctrl")
	}
	if alt {
		parts = append(parts, "Alt")
	}
	if shift {
		parts = append(parts, "Shift")
	}
	if meta {
		parts = append(parts, "Win")
	}
	chord := strings.Join(parts, "+")
	if chord != "" {
		chord += "+"
	}
	chord += keyName
	if _, ok := bkParseHotkey(chord); !ok {
		return "", false
	}
	return chord, true
}

func rayStringField(obj *bkJSON, key string) (string, bool) {
	field := obj.get(key)
	if field == nil || field.kind != bkJSONString {
		return "", false
	}
	return field.str, true
}

func rayMapPayload(root *bkJSON, now float64, out *rayParsed) {
	*out = rayParsed{}
	if root == nil || root.kind != bkJSONObject {
		return
	}
	// Quicklinks
	if qroot := root.get("quicklinks"); qroot != nil {
		var entries *bkJSON
		if qroot.kind == bkJSONObject {
			entries = qroot.get("quicklinks")
		} else if qroot.kind == bkJSONArray {
			entries = qroot
		}
		if entries != nil && entries.kind == bkJSONArray {
			for i := range entries.arr {
				entry := &entries.arr[i]
				name, okN := "", false
				link, okL := "", false
				if entry.kind == bkJSONObject {
					name, okN = rayStringField(entry, "name")
					link, okL = rayStringField(entry, "link")
				}
				if entry.kind != bkJSONObject || !okN || !okL {
					out.skippedQuicklinks++
					continue
				}
				name = bkTrim(name)
				link = bkTrim(link)
				rewritten := rayRewrittenLink(link)
				if name == "" || bkTrim(rewritten) == "" {
					out.skippedQuicklinks++
					continue
				}
				out.quicklinks = append(out.quicklinks, rayQuicklink{name, bkTrim(rewritten)})
			}
		}
	}
	// Snippets
	if sroot := root.get("snippets"); sroot != nil && sroot.kind == bkJSONObject {
		if entries := sroot.get("snippets"); entries != nil && entries.kind == bkJSONArray {
			for i := range entries.arr {
				entry := &entries.arr[i]
				title, okT := "", false
				text, okX := "", false
				if entry.kind == bkJSONObject {
					title, okT = rayStringField(entry, "title")
					text, okX = rayStringField(entry, "text")
				}
				if entry.kind != bkJSONObject || !okT || !okX {
					out.skippedSnippets++
					continue
				}
				if bkTrim(title) == "" {
					out.skippedSnippets++
					continue
				}
				keyword := ""
				if kw, ok := rayStringField(entry, "keyword"); ok {
					keyword = bkTrim(kw)
				}
				out.snippets = append(out.snippets, raySnippet{bkTrim(title), keyword, text})
			}
		}
	}
	// Commands / hotkeys / aliases / favorites
	settings := root.get("settings")
	var commands *bkJSON
	if settings != nil && settings.kind == bkJSONObject {
		commands = settings.get("commands")
	}
	if commands != nil && commands.kind == bkJSONArray {
		type orderedFavorite struct {
			order  int64
			target string
		}
		var orderedFavorites []orderedFavorite
		for i := range commands.arr {
			command := &commands.arr[i]
			if command.kind != bkJSONObject {
				continue
			}
			extJSON := command.get("extensionId")
			if extJSON == nil || extJSON.kind != bkJSONString {
				continue
			}
			ext := extJSON.str
			if hk := command.get("macosHotkey"); hk != nil && hk.kind != bkJSONNull {
				if ext == "e:r:clipboard-history" || ext == "e:r:emoji-picker" || ext == "e:r:applications" {
					var target string
					okTarget := false
					if ext == "e:r:clipboard-history" {
						target, okTarget = "nanocast:clipboard", true
					} else if ext == "e:r:emoji-picker" {
						target, okTarget = "nanocast:emoji", true
					} else {
						target, okTarget = rayAppNameFromCommand(command)
					}
					chord, okChord := rayHotkeyFromJSON(hk)
					if !okTarget || !okChord {
						out.skippedHotkeys++
					} else {
						out.hotkeys = append(out.hotkeys, rayHotkey{chord, target})
					}
				}
			}
			if ext != "e:r:applications" {
				continue
			}
			app, okApp := rayAppNameFromCommand(command)
			if alias, ok := rayStringField(command, "alias"); ok {
				alias = bkTrim(alias)
				if alias != "" {
					if !okApp {
						out.skippedAliases++
					} else {
						out.aliases = append(out.aliases, rayAlias{alias, app})
					}
				}
			}
			if orderJSON := command.get("favoriteOrder"); orderJSON != nil && orderJSON.kind != bkJSONNull {
				order, isInt := orderJSON.getInt()
				if !isInt || !okApp {
					out.skippedFavorites++
				} else {
					orderedFavorites = append(orderedFavorites, orderedFavorite{order, app})
				}
			}
		}
		sort.SliceStable(orderedFavorites, func(i, j int) bool {
			return orderedFavorites[i].order < orderedFavorites[j].order
		})
		for _, fav := range orderedFavorites {
			out.favorites = append(out.favorites, rayFavorite{fav.target})
		}
	}
	// Clipboard history: text entries only
	cbRoot := root.get("clipboardHistory")
	var entries *bkJSON
	if cbRoot != nil && cbRoot.kind == bkJSONObject {
		entries = cbRoot.get("clipboardEntries")
	}
	if entries != nil && entries.kind == bkJSONArray {
		for i := range entries.arr {
			entry := &entries.arr[i]
			if entry.kind != bkJSONObject {
				out.skippedClips++
				continue
			}
			createdAt := now
			if created := entry.get("createdAt"); created != nil && created.kind == bkJSONString {
				if parsed, ok := rayParseIso8601(created.str); ok {
					createdAt = parsed
				}
			}
			pinned := false
			if pinnedJSON := entry.get("pinned"); pinnedJSON != nil && pinnedJSON.kind == bkJSONBool {
				pinned = pinnedJSON.b
			}
			var textRep *bkJSON
			if items := entry.get("items"); items != nil && items.kind == bkJSONArray {
				for i := range items.arr {
					item := &items.arr[i]
					if item.kind != bkJSONObject {
						continue
					}
					reps := item.get("representations")
					if reps == nil || reps.kind != bkJSONArray {
						continue
					}
					for j := range reps.arr {
						rep := &reps.arr[j]
						if rep.kind != bkJSONObject || textRep != nil {
							continue
						}
						mime := rep.get("mimeType")
						if mime != nil && mime.kind == bkJSONString && strings.HasPrefix(mime.str, "text/plain") {
							textRep = rep
						}
					}
					if textRep != nil {
						break
					}
				}
			}
			var content *bkJSON
			if textRep != nil {
				content = textRep.get("content")
			}
			if content != nil && content.kind == bkJSONString && content.str != "" {
				out.clips = append(out.clips, rayClip{content.str, createdAt, pinned})
				continue
			}
			out.skippedClips++
		}
	}
}

// ---- Merging into NanoCast's formats ----

type rayCounts struct{ imported, skipped int }
type raySummary struct {
	quicklinks, snippets, aliases, favorites, hotkeys, clipboard rayCounts
	settingsChanged, snippetsChanged, clipboardChanged           bool
}

func rayEOLFor(text string) string {
	if strings.Contains(text, "\r\n") {
		return "\r\n"
	}
	if strings.Contains(text, "\n") {
		return "\n"
	}
	return "\r\n"
}

func rayHeaderLine(line string) (string, bool) {
	t := bkTrim(line)
	if len(t) < 2 || t[0] != '[' || t[len(t)-1] != ']' {
		return "", false
	}
	return bkTrim(t[1 : len(t)-1]), true
}

func rayFindSection(text, name string) (int, int, bool) {
	pos := 0
	inTarget := false
	start := 0
	for pos < len(text) {
		lineStart := pos
		lineEnd := pos
		for lineEnd < len(text) && text[lineEnd] != '\r' && text[lineEnd] != '\n' {
			lineEnd++
		}
		next := lineEnd
		if next < len(text) && text[next] == '\r' {
			next++
		}
		if next < len(text) && text[next] == '\n' {
			next++
		}
		line := text[lineStart:lineEnd]
		if header, ok := rayHeaderLine(line); ok {
			if inTarget {
				return start, lineStart, true
			}
			if strings.EqualFold(header, name) {
				start = next
				inTarget = true
			}
		}
		pos = next
		if pos == lineStart {
			break
		}
	}
	if !inTarget {
		return 0, 0, false
	}
	return start, len(text), true
}

func raySectionEntries(text, name string) [][2]string {
	start, end, ok := rayFindSection(text, name)
	if !ok {
		return nil
	}
	return bkParsePairs(text[start:end])
}

func rayAppendSection(text *string, name string, lines []string) {
	if len(lines) == 0 {
		return
	}
	eol := rayEOLFor(*text)
	start, end, ok := rayFindSection(*text, name)
	_ = start
	if !ok {
		if *text != "" && (*text)[len(*text)-1] != '\n' && (*text)[len(*text)-1] != '\r' {
			*text += eol
		}
		*text += "[" + name + "]" + eol
		for _, line := range lines {
			*text += line + eol
		}
		return
	}
	insert := ""
	if end > 0 && (*text)[end-1] != '\n' && (*text)[end-1] != '\r' {
		insert += eol
	}
	for _, line := range lines {
		insert += line + eol
	}
	*text = (*text)[:end] + insert + (*text)[end:]
}

func rayHasLineBreak(s string) bool {
	return strings.ContainsAny(s, "\r\n\x00")
}

func rayMergeSettings(existing string, parsed *rayParsed, summary *raySummary) string {
	text := existing
	summary.quicklinks.skipped += parsed.skippedQuicklinks
	summary.aliases.skipped += parsed.skippedAliases
	summary.favorites.skipped += parsed.skippedFavorites
	summary.hotkeys.skipped += parsed.skippedHotkeys

	// [Quicklinks]
	{
		names := map[string]bool{}
		links := map[string]bool{}
		for _, kv := range raySectionEntries(text, "Quicklinks") {
			names[strings.ToLower(bkTrim(kv[0]))] = true
			links[bkTrim(kv[1])] = true
		}
		var added []string
		for _, q := range parsed.quicklinks {
			name := bkTrim(q.name)
			link := bkTrim(q.link)
			if name == "" || link == "" || rayHasLineBreak(name) || rayHasLineBreak(link) || strings.ContainsRune(name, '=') {
				summary.quicklinks.skipped++
				continue
			}
			normName := strings.ToLower(name)
			normLink := link
			if names[normName] || links[normLink] {
				summary.quicklinks.skipped++
				continue
			}
			names[normName] = true
			links[normLink] = true
			added = append(added, name+"="+link)
		}
		if len(added) > 0 {
			rayAppendSection(&text, "Quicklinks", added)
			summary.quicklinks.imported += len(added)
		}
	}
	// [Aliases]
	{
		existingNames := map[string]bool{}
		for _, kv := range raySectionEntries(text, "Aliases") {
			existingNames[strings.ToLower(bkTrim(kv[0]))] = true
		}
		var added []string
		for _, a := range parsed.aliases {
			name := bkTrim(a.name)
			target := bkTrim(a.target)
			if name == "" || target == "" || rayHasLineBreak(name) || rayHasLineBreak(target) || strings.ContainsRune(name, '=') {
				summary.aliases.skipped++
				continue
			}
			norm := strings.ToLower(name)
			if existingNames[norm] {
				summary.aliases.skipped++
				continue
			}
			existingNames[norm] = true
			added = append(added, name+"="+target)
		}
		if len(added) > 0 {
			rayAppendSection(&text, "Aliases", added)
			summary.aliases.imported += len(added)
		}
	}
	// [Favorites]
	{
		existingTargets := map[string]bool{}
		start, end, ok := rayFindSection(text, "Favorites")
		favText := ""
		if ok {
			favText = text[start:end]
		}
		for _, target := range bkParseFavorites(favText) {
			existingTargets[strings.ToLower(bkTrim(target))] = true
		}
		maxNumber := 0
		for _, kv := range raySectionEntries(text, "Favorites") {
			key := kv[0]
			if key == "" || len(key) > 9 {
				continue
			}
			allDigits := true
			for i := 0; i < len(key); i++ {
				if key[i] < '0' || key[i] > '9' {
					allDigits = false
					break
				}
			}
			if !allDigits {
				continue
			}
			if n := bkAtoiStrict(key); n > maxNumber {
				maxNumber = n
			}
		}
		var added []string
		for _, f := range parsed.favorites {
			target := bkTrim(f.target)
			if target == "" || rayHasLineBreak(target) {
				summary.favorites.skipped++
				continue
			}
			norm := strings.ToLower(target)
			if existingTargets[norm] {
				summary.favorites.skipped++
				continue
			}
			existingTargets[norm] = true
			maxNumber++
			added = append(added, strconv.Itoa(maxNumber)+"="+target)
		}
		if len(added) > 0 {
			rayAppendSection(&text, "Favorites", added)
			summary.favorites.imported += len(added)
		}
	}
	// [Hotkeys]
	{
		existingChords := map[string]bool{}
		existingTargets := map[string]bool{}
		for _, kv := range raySectionEntries(text, "Hotkeys") {
			existingChords[strings.ToLower(bkTrim(kv[0]))] = true
			existingTargets[strings.ToLower(bkTrim(kv[1]))] = true
		}
		var added []string
		for _, h := range parsed.hotkeys {
			chord := bkTrim(h.chord)
			target := bkTrim(h.target)
			if chord == "" || target == "" || strings.ContainsRune(chord, '=') || rayHasLineBreak(chord) ||
				rayHasLineBreak(target) {
				summary.hotkeys.skipped++
				continue
			}
			if _, ok := bkParseHotkey(chord); !ok {
				summary.hotkeys.skipped++
				continue
			}
			normChord := strings.ToLower(chord)
			normTarget := strings.ToLower(target)
			if existingChords[normChord] || existingTargets[normTarget] {
				summary.hotkeys.skipped++
				continue
			}
			existingChords[normChord] = true
			existingTargets[normTarget] = true
			added = append(added, chord+"="+target)
		}
		if len(added) > 0 {
			rayAppendSection(&text, "Hotkeys", added)
			summary.hotkeys.imported += len(added)
		}
	}
	summary.settingsChanged = summary.quicklinks.imported+summary.aliases.imported+
		summary.favorites.imported+summary.hotkeys.imported > 0
	return text
}

func rayHasTerminatorLine(body string) bool {
	pos := 0
	for pos <= len(body) {
		end := pos
		for end < len(body) && body[end] != '\n' {
			end++
		}
		line := body[pos:end]
		line = strings.TrimSuffix(line, "\r")
		if line == "===" {
			return true
		}
		if end >= len(body) {
			break
		}
		pos = end + 1
	}
	return false
}

func rayMergeSnippets(existing string, parsed *rayParsed, summary *raySummary) string {
	summary.snippets.skipped += parsed.skippedSnippets
	type pair struct{ name, text string }
	existingPairs := map[pair]bool{}
	for _, s := range bkSnippetParse(existing) {
		existingPairs[pair{s.name, s.text}] = true
	}
	eol := rayEOLFor(existing)
	out := existing
	added := 0
	for _, s := range parsed.snippets {
		name := bkTrim(s.name)
		keyword := bkTrim(s.keyword)
		if name == "" || rayHasLineBreak(name) || rayHasLineBreak(keyword) ||
			strings.ContainsRune(s.text, 0) || rayHasTerminatorLine(s.text) {
			summary.snippets.skipped++
			continue
		}
		p := pair{name, s.text}
		if existingPairs[p] {
			summary.snippets.skipped++
			continue
		}
		existingPairs[p] = true
		if out != "" && out[len(out)-1] != '\n' && out[len(out)-1] != '\r' {
			out += eol
		}
		out += "[" + name + "]" + eol
		if keyword != "" {
			out += "keyword=" + keyword + eol
		}
		out += "---" + eol
		out += s.text
		out += eol + "===" + eol
		added++
	}
	if added > 0 {
		summary.snippets.imported += added
	}
	summary.snippetsChanged = added > 0
	if added == 0 {
		return existing
	}
	return out
}

func rayMergeClipboard(history *bkClipHistory, parsed *rayParsed, now float64, summary *raySummary) {
	summary.clipboard.skipped += parsed.skippedClips
	for _, c := range parsed.clips {
		if c.text == "" || history.findText(c.text) >= 0 {
			summary.clipboard.skipped++
			continue
		}
		at := c.createdAt
		if at == 0 {
			at = now
		}
		if !history.add(c.text, at) {
			summary.clipboard.skipped++
			continue
		}
		if index := history.findText(c.text); index >= 0 {
			history.entries[index].copiedAt = at
			if c.pinned {
				history.entries[index].pinnedAt = at
			} else {
				history.entries[index].pinnedAt = 0
			}
		}
		summary.clipboard.imported++
	}
	summary.clipboardChanged = summary.clipboard.imported > 0
}

func raySummaryText(s *raySummary) string {
	line := func(label string, c rayCounts) string {
		return label + ": " + strconv.Itoa(c.imported) + " imported, " + strconv.Itoa(c.skipped) + " skipped\n"
	}
	text := "Raycast import finished.\n\n"
	text += line("Quicklinks", s.quicklinks)
	text += line("Snippets", s.snippets)
	text += line("Aliases", s.aliases)
	text += line("Favorites", s.favorites)
	text += line("Hotkeys", s.hotkeys)
	text += line("Clipboard", s.clipboard)
	if s.settingsChanged || s.snippetsChanged || s.clipboardChanged {
		text += "\nBackups of changed files were saved beside them."
	}
	return text
}

// ---- File-level import (raycastui.h) ----

type rayTextEncoding int

const (
	rayUTF8 rayTextEncoding = iota
	rayUTF16LE
	rayANSI
)

func rayReadTextFile(path string) (string, bool, rayTextEncoding, bool) {
	info, err := os.Stat(path)
	if err != nil {
		if errors.Is(err, fs.ErrNotExist) {
			return "", false, rayUTF8, true
		}
		return "", false, rayUTF8, false
	}
	_ = info
	bytes, ok := bkReadFile(path, 16<<20)
	if !ok {
		return "", true, rayUTF8, false
	}
	if len(bytes) >= 2 && bytes[0] == 0xff && bytes[1] == 0xfe {
		if (len(bytes)-2)%2 != 0 {
			return "", true, rayUTF8, false
		}
		n := (len(bytes) - 2) / 2
		units := make([]uint16, n)
		for i := range units {
			units[i] = binary.LittleEndian.Uint16(bytes[2+i*2:])
		}
		return bkFromUTF16(units), true, rayUTF16LE, true
	}
	if len(bytes) == 0 {
		return "", true, rayUTF8, true
	}
	start := 0
	if len(bytes) >= 3 && bytes[0] == 0xef && bytes[1] == 0xbb && bytes[2] == 0xbf {
		start = 3
	}
	if start == len(bytes) {
		return "", true, rayUTF8, true
	}
	data := bytes[start:]
	if utf8.Valid(data) {
		return string(data), true, rayUTF8, true
	}
	var b strings.Builder
	for _, c := range data {
		b.WriteRune(rune(c))
	}
	return b.String(), true, rayANSI, true
}

func rayWriteTextFile(path, text string, encoding rayTextEncoding) bool {
	if encoding == rayANSI {
		ascii := true
		for i := 0; i < len(text); i++ {
			if text[i] >= 0x80 {
				ascii = false
				break
			}
		}
		if ascii {
			return bkWriteBytesAtomic(path, []byte(text))
		}
		encoding = rayUTF16LE
	}
	if encoding == rayUTF16LE {
		return bkWriteBytesAtomic(path, bkEncodeUTF16LE(text))
	}
	return bkWriteBytesAtomic(path, []byte(text))
}

func rayBackupFile(path string) bool {
	info, err := os.Stat(path)
	if err != nil {
		if errors.Is(err, fs.ErrNotExist) {
			return true
		}
		return false
	}
	if info.IsDir() {
		return false
	}
	data, err := os.ReadFile(path)
	if err != nil {
		return false
	}
	stamp := time.Now().Format("20060102-150405")
	base := path + ".bak-" + stamp
	for attempt := 1; attempt < 1000; attempt++ {
		candidate := base
		if attempt > 1 {
			candidate = base + "-" + strconv.Itoa(attempt)
		}
		f, err := os.OpenFile(candidate, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0o644)
		if err != nil {
			if errors.Is(err, fs.ErrExist) {
				continue
			}
			return false
		}
		_, werr := f.Write(data)
		cerr := f.Close()
		if werr == nil && cerr == nil {
			return true
		}
		_ = os.Remove(candidate)
		return false
	}
	return false
}

func rayImportBytes(dataDir string, raw []byte, passphrase string, now float64, summary *raySummary) string {
	*summary = raySummary{}
	if !rayIsExport(raw) {
		return rayErrorText(rayErrNotRaycastFile)
	}
	payload, err := rayDecrypt(raw, passphrase)
	if err != rayErrNone {
		return rayErrorText(err)
	}
	root, ok := bkParseJSON(payload)
	if !ok || root.kind != bkJSONObject {
		return rayErrorText(rayErrCorrupt)
	}
	var parsed rayParsed
	rayMapPayload(&root, now, &parsed)

	settingsPath := filepath.Join(dataDir, "settings.ini")
	snippetsPath := filepath.Join(dataDir, "snippets.ini")
	clipsPath := filepath.Join(dataDir, "clipboard.bin")
	clipsDir := filepath.Join(dataDir, "clips")
	settingsText, _, settingsEnc, okS := rayReadTextFile(settingsPath)
	snippetsText, _, snippetsEnc, okSn := rayReadTextFile(snippetsPath)
	if !okS || !okSn {
		return "NanoCast's settings or snippets files could not be read."
	}
	_ = snippetsEnc
	mergedSettings := rayMergeSettings(settingsText, &parsed, summary)
	mergedSnippets := rayMergeSnippets(snippetsText, &parsed, summary)

	history := &bkClipHistory{dir: clipsDir}
	if bkFileExists(clipsPath) {
		loaded := bkClipLoad(clipsPath, clipsDir)
		history = loaded
	}
	clipWillChange := false
	for _, c := range parsed.clips {
		if c.text == "" || len(bkUTF16(c.text)) > bkClipMaxChars || strings.Trim(c.text, " \t\r\n") == "" {
			continue
		}
		if history.findText(c.text) < 0 {
			clipWillChange = true
			break
		}
	}
	if summary.settingsChanged && !rayBackupFile(settingsPath) {
		return "Could not back up settings.ini; nothing was changed."
	}
	if summary.snippetsChanged && !rayBackupFile(snippetsPath) {
		return "Could not back up snippets.ini; nothing was changed."
	}
	if clipWillChange && !rayBackupFile(clipsPath) {
		return "Could not back up clipboard history; nothing was changed."
	}
	if summary.settingsChanged {
		if !rayWriteTextFile(settingsPath, mergedSettings, settingsEnc) {
			summary.settingsChanged = false
			return "Could not save settings.ini."
		}
	}
	if summary.snippetsChanged {
		if !rayWriteTextFile(snippetsPath, mergedSnippets, rayUTF8) {
			summary.snippetsChanged = false
			return "Could not save snippets.ini."
		}
	}
	rayMergeClipboard(history, &parsed, now, summary)
	if summary.clipboardChanged {
		if !bkClipSave(history, clipsPath) {
			return "Could not save clipboard history."
		}
	}
	return ""
}
