package main

// Clipboard history store ported from NanoCast's src/clipboard.h: text,
// files and images with pins, DPAPI-encrypted metadata and blobs in
// clips/<hash>.bin. Memory keeps only each text entry's first 256 UTF-16
// units; full long text lives on disk.
import (
	"bytes"
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"fmt"
	"image"
	"image/color"
	"image/png"
	"io"
	"math"
	"os"
	"path/filepath"
	"slices"
	"strings"
	"unicode"
	"unicode/utf16"

	"golang.org/x/image/bmp"
	"golang.org/x/text/unicode/norm"
)

const (
	clipMaxEntries       = 200
	clipMaxChars         = 32768
	clipMaxFiles         = 100
	clipPreviewChars     = 256
	clipMaxImageBytes    = 20 << 20
	clipMaxImages        = 50
	clipMaxStoredEntries = clipMaxEntries * 4
	clipInternalFormat   = "NanoCastInternal"
)

type clipKind uint8

const (
	clipKindText clipKind = iota
	clipKindImage
	clipKindFiles
)

type clipEntry struct {
	kind     clipKind
	text     string   // Text: full when short; first clipPreviewChars units when onDisk
	paths    []string // Files: CF_HDROP paths
	hash     string   // Image / onDisk text: key of the encrypted blob in clips/
	width    int
	height   int
	bytes    uint32
	length   uint32 // Text: full length in UTF-16 units (0 for hand-built entries)
	onDisk   bool
	copiedAt float64
	pinnedAt float64
}

func (e *clipEntry) isPinned() bool { return e.pinnedAt != 0 }

type clipHistory struct {
	entries []clipEntry
	dir     string // clips/ directory; empty keeps blobs in memory only
}

func clipUTF16Len(s string) int {
	n := 0
	for _, r := range s {
		if r > 0xFFFF {
			n += 2
		} else {
			n++
		}
	}
	return n
}

func clipToUTF16(s string) []uint16 { return utf16.Encode([]rune(s)) }

func clipFromUTF16(u []uint16) string { return string(utf16.Decode(u)) }

func clipEntryLength(e *clipEntry) int {
	if e.length != 0 {
		return int(e.length)
	}
	return clipUTF16Len(e.text)
}

func clipSafeName(name string) bool {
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

// Blob file name shared by image PNGs and long text.
func clipImagePath(dir, hash string) string { return filepath.Join(dir, hash+".bin") }

func clipSamePaths(a, b []string) bool {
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

func (h *clipHistory) unpinnedCount() int {
	n := 0
	for i := range h.entries {
		if !h.entries[i].isPinned() {
			n++
		}
	}
	return n
}

func (h *clipHistory) hasUnpinned() bool { return h.unpinnedCount() != 0 }

func (h *clipHistory) removeBlob(hash string) {
	if h.dir != "" {
		_ = os.Remove(clipImagePath(h.dir, hash))
	}
}

func (h *clipHistory) eraseAt(i int) {
	if h.entries[i].kind == clipKindImage || (h.entries[i].kind == clipKindText && h.entries[i].onDisk) {
		h.removeBlob(h.entries[i].hash)
	}
	copy(h.entries[i:], h.entries[i+1:])
	h.entries[len(h.entries)-1] = clipEntry{}
	h.entries = h.entries[:len(h.entries)-1]
}

func (h *clipHistory) findText(text string) int {
	hash := clipTextHash(text)
	length := clipUTF16Len(text)
	for i := range h.entries {
		e := &h.entries[i]
		if e.kind != clipKindText {
			continue
		}
		eh := e.hash
		if eh == "" && !e.onDisk {
			eh = clipTextHash(e.text)
		}
		if eh == hash && clipEntryLength(e) == length {
			return i
		}
	}
	return -1
}

func (h *clipHistory) loadText(e *clipEntry) (string, bool) {
	if e.kind != clipKindText {
		return "", false
	}
	if !e.onDisk {
		return e.text, true
	}
	return clipReadTextBlob(h.dir, e.hash, e.length)
}

// Moves a long inline text to its encrypted blob (when dir is set) and
// shrinks text to the preview.
func (h *clipHistory) externalizeText(e *clipEntry) bool {
	if e.kind != clipKindText || e.onDisk {
		return true
	}
	u := clipToUTF16(e.text)
	if e.length == 0 {
		e.length = uint32(len(u))
	}
	if e.hash == "" {
		e.hash = clipTextHash(e.text)
	}
	if len(u) <= clipPreviewChars || h.dir == "" {
		return true
	}
	if !clipWriteTextBlob(h.dir, e.hash, e.text) {
		return false
	}
	e.text = clipFromUTF16(u[:clipPreviewChars])
	e.onDisk = true
	return true
}

// Pinned entries are never evicted by the 200-entry cap.
func (h *clipHistory) trim() {
	for h.unpinnedCount() > clipMaxEntries {
		for i := len(h.entries) - 1; i >= 0; i-- {
			if !h.entries[i].isPinned() {
				h.eraseAt(i)
				break
			}
		}
	}
}

func clipIsBlank(text string) bool {
	for i := 0; i < len(text); i++ {
		switch text[i] {
		case ' ', '\t', '\r', '\n':
		default:
			return false
		}
	}
	return true
}

// False when the text is not worth keeping: blank, or too long to hold.
func (h *clipHistory) add(text string, now float64) bool {
	if clipUTF16Len(text) > clipMaxChars || clipIsBlank(text) {
		return false
	}
	if existing := h.findText(text); existing >= 0 {
		h.promote(existing, now)
		return true
	}
	e := clipEntry{
		kind:     clipKindText,
		text:     text,
		hash:     clipTextHash(text),
		length:   uint32(clipUTF16Len(text)),
		copiedAt: now,
	}
	if !h.externalizeText(&e) {
		return false
	}
	h.entries = append([]clipEntry{e}, h.entries...)
	h.trim()
	return true
}

func (h *clipHistory) addFiles(paths []string, now float64) bool {
	if len(paths) == 0 || len(paths) > clipMaxFiles {
		return false
	}
	total := 0
	for _, p := range paths {
		if p == "" {
			return false
		}
		total += clipUTF16Len(p)
		if total > clipMaxChars {
			return false
		}
	}
	for i := range h.entries {
		if h.entries[i].kind == clipKindFiles && clipSamePaths(h.entries[i].paths, paths) {
			h.promote(i, now)
			return true
		}
	}
	e := clipEntry{kind: clipKindFiles, paths: slices.Clone(paths), copiedAt: now}
	h.entries = append([]clipEntry{e}, h.entries...)
	h.trim()
	return true
}

func (h *clipHistory) addImage(hash string, width, height int, size uint32, now float64) bool {
	if !clipSafeName(hash) || width <= 0 || height <= 0 || size == 0 || size > clipMaxImageBytes {
		return false
	}
	for i := range h.entries {
		if h.entries[i].kind == clipKindImage && h.entries[i].hash == hash {
			h.promote(i, now)
			return true
		}
	}
	images := 0
	for i := range h.entries {
		if h.entries[i].kind == clipKindImage {
			images++
		}
	}
	if images >= clipMaxImages {
		victim := -1
		for i := len(h.entries) - 1; i >= 0; i-- {
			if h.entries[i].kind == clipKindImage && !h.entries[i].isPinned() {
				victim = i
				break
			}
		}
		if victim < 0 {
			return false
		}
		h.eraseAt(victim)
	}
	e := clipEntry{
		kind:     clipKindImage,
		hash:     hash,
		width:    width,
		height:   height,
		bytes:    size,
		copiedAt: now,
	}
	h.entries = append([]clipEntry{e}, h.entries...)
	h.trim()
	return true
}

func (h *clipHistory) promote(i int, now float64) {
	if i < 0 || i >= len(h.entries) || h.entries[i].isPinned() {
		return
	}
	e := h.entries[i]
	e.copiedAt = now
	copy(h.entries[1:i+1], h.entries[0:i])
	h.entries[0] = e
}

func (h *clipHistory) togglePin(i int, now float64) {
	if i < 0 || i >= len(h.entries) {
		return
	}
	if h.entries[i].isPinned() {
		h.entries[i].pinnedAt = 0
	} else {
		h.entries[i].pinnedAt = now
	}
}

func (h *clipHistory) remove(i int) {
	if i < 0 || i >= len(h.entries) {
		return
	}
	h.eraseAt(i)
}

// Clear history: pinned entries survive, as upstream's clearAll keeps them.
func (h *clipHistory) clear() {
	kept := make([]clipEntry, 0, len(h.entries))
	for i := range h.entries {
		e := &h.entries[i]
		if e.isPinned() {
			kept = append(kept, *e)
		} else if e.kind == clipKindImage || (e.kind == clipKindText && e.onDisk) {
			h.removeBlob(e.hash)
		}
	}
	h.entries = kept
}

// SHA-256 as lowercase hex, used as the content key for identical-image
// dedupe and blob file names.
func clipHashBytes(data []byte) string {
	sum := sha256.Sum256(data)
	return hex.EncodeToString(sum[:])
}

// textHash hashes UTF-16LE code units, matching the C++ store's keys.
func clipTextHash(text string) string {
	u := clipToUTF16(text)
	b := make([]byte, len(u)*2)
	for i, c := range u {
		binary.LittleEndian.PutUint16(b[i*2:], c)
	}
	return clipHashBytes(b)
}

func clipWriteBytesAtomic(path string, data []byte) bool {
	if uint64(len(data)) > math.MaxUint32 {
		return false
	}
	tmp := path + ".tmp"
	f, err := os.OpenFile(tmp, os.O_CREATE|os.O_TRUNC|os.O_WRONLY, 0o600)
	if err != nil {
		return false
	}
	if len(data) > 0 {
		if _, err := f.Write(data); err != nil {
			_ = f.Close()
			_ = os.Remove(tmp)
			return false
		}
	}
	if err := f.Close(); err != nil {
		_ = os.Remove(tmp)
		return false
	}
	if err := os.Rename(tmp, path); err != nil {
		_ = os.Remove(tmp)
		return false
	}
	return true
}

func clipReadFileBytes(path string, maxSize int64) ([]byte, bool) {
	f, err := os.Open(path)
	if err != nil {
		return nil, false
	}
	defer f.Close()
	info, err := f.Stat()
	if err != nil || !info.Mode().IsRegular() || info.Size() < 0 || info.Size() > maxSize {
		return nil, false
	}
	out := make([]byte, info.Size())
	if len(out) > 0 {
		if _, err := io.ReadFull(f, out); err != nil {
			return nil, false
		}
	}
	return out, true
}

func clipPutU32(b []byte, v uint32) []byte {
	return binary.LittleEndian.AppendUint32(b, v)
}

func clipPutI32(b []byte, v int32) []byte {
	return binary.LittleEndian.AppendUint32(b, uint32(v))
}

func clipPutF64(b []byte, v float64) []byte {
	return binary.LittleEndian.AppendUint64(b, math.Float64bits(v))
}

func clipPutUTF16(b []byte, u []uint16) []byte {
	for _, c := range u {
		b = binary.LittleEndian.AppendUint16(b, c)
	}
	return b
}

// Each entry as its time, pin, kind and payload. "TCB3" adds long-text blob
// metadata; "TCB2" and the legacy text-only layout still load.
func clipSerialize(h *clipHistory) []byte {
	out := []byte{'T', 'C', 'B', '3'}
	for i := range h.entries {
		e := &h.entries[i]
		out = clipPutF64(out, e.copiedAt)
		out = clipPutF64(out, e.pinnedAt)
		out = append(out, byte(e.kind))
		switch e.kind {
		case clipKindText:
			u := clipToUTF16(e.text)
			n := uint32(len(u))
			length := e.length
			if length == 0 {
				length = n
			}
			onDisk := byte(0)
			if e.onDisk {
				onDisk = 1
			}
			hash := e.hash
			if hash == "" && !e.onDisk {
				hash = clipTextHash(e.text)
			}
			hu := clipToUTF16(hash)
			out = clipPutU32(out, n)
			out = clipPutUTF16(out, u)
			out = clipPutU32(out, length)
			out = append(out, onDisk)
			out = clipPutU32(out, uint32(len(hu)))
			out = clipPutUTF16(out, hu)
		case clipKindFiles:
			out = clipPutU32(out, uint32(len(e.paths)))
			for _, p := range e.paths {
				u := clipToUTF16(p)
				out = clipPutU32(out, uint32(len(u)))
				out = clipPutUTF16(out, u)
			}
		default:
			hu := clipToUTF16(e.hash)
			out = clipPutU32(out, uint32(len(hu)))
			out = clipPutUTF16(out, hu)
			out = clipPutI32(out, int32(e.width))
			out = clipPutI32(out, int32(e.height))
			out = clipPutU32(out, e.bytes)
		}
	}
	return out
}

func clipReadU32(p []byte, at *int) (uint32, bool) {
	if *at < 0 || *at > len(p)-4 {
		return 0, false
	}
	v := binary.LittleEndian.Uint32(p[*at:])
	*at += 4
	return v, true
}

func clipReadI32(p []byte, at *int) (int32, bool) {
	v, ok := clipReadU32(p, at)
	return int32(v), ok
}

func clipReadF64(p []byte, at *int) (float64, bool) {
	if *at < 0 || *at > len(p)-8 {
		return 0, false
	}
	v := math.Float64frombits(binary.LittleEndian.Uint64(p[*at:]))
	*at += 8
	return v, true
}

func clipReadU8(p []byte, at *int) (uint8, bool) {
	if *at < 0 || *at >= len(p) {
		return 0, false
	}
	v := p[*at]
	(*at)++
	return v, true
}

func clipReadWide(p []byte, at *int, n uint32) ([]uint16, bool) {
	if *at < 0 || *at > len(p) || uint64(n)*2 > uint64(len(p)-*at) {
		return nil, false
	}
	u := make([]uint16, n)
	for i := range u {
		u[i] = binary.LittleEndian.Uint16(p[*at+2*i:])
	}
	*at += int(n) * 2
	return u, true
}

// Parses "TCB3" and "TCB2"; falls back to the legacy text-only layout so old
// clipboard.bin files still load.
func clipDeserialize(p []byte) clipHistory {
	var h clipHistory
	size := len(p)
	current := size >= 4 && string(p[:4]) == "TCB3"
	tcb2 := size >= 4 && string(p[:4]) == "TCB2"
	if current || tcb2 {
		at := 4
		for at < size && len(h.entries) < clipMaxStoredEntries {
			var e clipEntry
			copiedAt, ok := clipReadF64(p, &at)
			if !ok {
				break
			}
			pinnedAt, ok := clipReadF64(p, &at)
			if !ok {
				break
			}
			kind, ok := clipReadU8(p, &at)
			if !ok || kind > uint8(clipKindFiles) {
				break
			}
			e.copiedAt, e.pinnedAt, e.kind = copiedAt, pinnedAt, clipKind(kind)
			if e.kind == clipKindText {
				n, ok := clipReadU32(p, &at)
				if !ok || n > clipMaxChars {
					break
				}
				u, ok := clipReadWide(p, &at, n)
				if !ok {
					break
				}
				e.text = clipFromUTF16(u)
				if current {
					length, ok := clipReadU32(p, &at)
					if !ok {
						break
					}
					onDisk, ok := clipReadU8(p, &at)
					if !ok || onDisk > 1 {
						break
					}
					hl, ok := clipReadU32(p, &at)
					if !ok || hl > 128 {
						break
					}
					if hl > 0 {
						hu, ok := clipReadWide(p, &at, hl)
						if !ok {
							break
						}
						e.hash = clipFromUTF16(hu)
					}
					e.length, e.onDisk = length, onDisk != 0
					if e.onDisk {
						if n > clipPreviewChars || length <= clipPreviewChars || length > clipMaxChars || !clipSafeName(e.hash) {
							break
						}
					} else {
						if length != n {
							break
						}
						if e.hash == "" {
							e.hash = clipTextHash(e.text)
						}
					}
				} else {
					e.length = n
					e.hash = clipTextHash(e.text)
				}
			} else if e.kind == clipKindFiles {
				count, ok := clipReadU32(p, &at)
				if !ok || count > clipMaxFiles {
					break
				}
				chars := uint32(0)
				good := true
				for range count {
					n, ok := clipReadU32(p, &at)
					if !ok || n > clipMaxChars || chars+n > clipMaxChars {
						good = false
						break
					}
					u, ok := clipReadWide(p, &at, n)
					if !ok {
						good = false
						break
					}
					chars += n
					e.paths = append(e.paths, clipFromUTF16(u))
				}
				if !good {
					break
				}
			} else {
				n, ok := clipReadU32(p, &at)
				if !ok || n == 0 || n > 128 {
					break
				}
				hu, ok := clipReadWide(p, &at, n)
				if !ok {
					break
				}
				e.hash = clipFromUTF16(hu)
				w, ok := clipReadI32(p, &at)
				if !ok {
					break
				}
				hh, ok := clipReadI32(p, &at)
				if !ok {
					break
				}
				size, ok := clipReadU32(p, &at)
				if !ok {
					break
				}
				e.width, e.height, e.bytes = int(w), int(hh), size
			}
			h.entries = append(h.entries, e)
		}
		return h
	}
	at := 0
	for at+12 <= size && len(h.entries) < clipMaxEntries {
		copiedAt := math.Float64frombits(binary.LittleEndian.Uint64(p[at:]))
		n := binary.LittleEndian.Uint32(p[at+8:])
		at += 12
		if n > clipMaxChars || uint64(size-at) < uint64(n)*2 {
			break
		}
		u, ok := clipReadWide(p, &at, n)
		if !ok {
			break
		}
		e := clipEntry{
			kind:     clipKindText,
			text:     clipFromUTF16(u),
			length:   n,
			copiedAt: copiedAt,
		}
		e.hash = clipTextHash(e.text)
		h.entries = append(h.entries, e)
	}
	return h
}

// Encrypted with DPAPI for this Windows user, since copied text often holds secrets.
func clipSave(h *clipHistory, path string) bool {
	plain := clipSerialize(h)
	enc, ok := clipProtectData(plain)
	clear(plain)
	if !ok {
		return false
	}
	return clipWriteBytesAtomic(path, enc)
}

func clipLoad(path, dir string) clipHistory {
	data, ok := clipReadFileBytes(path, (64<<20)-1)
	if !ok {
		return clipHistory{}
	}
	plain, ok := clipUnprotectData(data)
	if !ok {
		return clipHistory{}
	}
	h := clipDeserialize(plain)
	clear(plain)
	h.dir = dir
	for i := range h.entries {
		if h.entries[i].kind == clipKindText {
			h.externalizeText(&h.entries[i]) // old inline long text moves to a blob on load
		}
	}
	return h
}

// Image blobs live encrypted in clips/<hash>.bin; only this metadata stays in the history.
func clipWriteImage(dir, hash string, data []byte) bool {
	if dir == "" || !clipSafeName(hash) || len(data) == 0 || len(data) > clipMaxImageBytes {
		return false
	}
	if err := os.MkdirAll(dir, 0o755); err != nil {
		return false
	}
	enc, ok := clipProtectData(data)
	if !ok {
		return false
	}
	return clipWriteBytesAtomic(clipImagePath(dir, hash), enc)
}

func clipReadImage(dir, hash string) ([]byte, bool) {
	if dir == "" || !clipSafeName(hash) {
		return nil, false
	}
	enc, ok := clipReadFileBytes(clipImagePath(dir, hash), 64<<20)
	if !ok {
		return nil, false
	}
	out, ok := clipUnprotectData(enc)
	if !ok || len(out) > clipMaxImageBytes {
		clear(out)
		return nil, false
	}
	return out, true
}

func clipDeleteImage(dir, hash string) bool {
	if dir == "" || !clipSafeName(hash) {
		return false
	}
	return os.Remove(clipImagePath(dir, hash)) == nil
}

func clipPutUTF16LE(text string) []byte {
	u := clipToUTF16(text)
	b := make([]byte, len(u)*2)
	for i, c := range u {
		binary.LittleEndian.PutUint16(b[i*2:], c)
	}
	return b
}

// Long clipboard text uses the same encrypted clips/<hash>.bin blobs as images, keyed by textHash.
func clipWriteTextBlob(dir, hash, text string) bool {
	if clipUTF16Len(text) > clipMaxChars {
		return false
	}
	b := clipPutUTF16LE(text)
	defer clear(b)
	return clipWriteImage(dir, hash, b)
}

func clipReadTextBlob(dir, hash string, length uint32) (string, bool) {
	if length == 0 || length > clipMaxChars {
		return "", false
	}
	b, ok := clipReadImage(dir, hash)
	if !ok || uint64(len(b)) != uint64(length)*2 {
		clear(b)
		return "", false
	}
	defer clear(b)
	u := make([]uint16, length)
	for i := range u {
		u[i] = binary.LittleEndian.Uint16(b[i*2:])
	}
	return clipFromUTF16(u), true
}

func clipFold(s string) string {
	ascii := true
	for i := 0; i < len(s); i++ {
		if s[i] >= 0x80 {
			ascii = false
			break
		}
	}
	s = strings.ToLower(s)
	if ascii {
		return s
	}
	nfd := norm.NFD.String(s)
	var b strings.Builder
	b.Grow(len(nfd))
	for _, r := range nfd {
		if !unicode.Is(unicode.Mn, r) {
			b.WriteRune(r)
		}
	}
	return b.String()
}

// Case- and accent-insensitive substring search, as C++ FindNLSStringEx did.
func clipContains(hay, query string) bool {
	if query == "" {
		return true
	}
	return strings.Contains(clipFold(hay), clipFold(query))
}

func clipMatches(e *clipEntry, query string) bool {
	if query == "" {
		return true
	}
	// shortcut: search sees the first 256 chars of long clips, index full blobs if users need to search deeper.
	switch e.kind {
	case clipKindText:
		return clipContains(e.text, query)
	case clipKindFiles:
		for _, p := range e.paths {
			if clipContains(p, query) {
				return true
			}
		}
		return false
	default:
		label := fmt.Sprintf("Image %dx%d", e.width, e.height)
		return clipContains(label, query)
	}
}

// Pinned matches first in pin order, then unpinned newest first, as upstream's search does.
func clipSearch(h *clipHistory, query string, limit int) []int {
	if limit <= 0 {
		return nil
	}
	var pinned, rest []int
	for i := range h.entries {
		if clipMatches(&h.entries[i], query) {
			if h.entries[i].isPinned() {
				pinned = append(pinned, i)
			} else {
				rest = append(rest, i)
			}
		}
	}
	slices.SortStableFunc(pinned, func(a, b int) int {
		ha, hb := h.entries[a].pinnedAt, h.entries[b].pinnedAt
		switch {
		case ha < hb:
			return -1
		case ha > hb:
			return 1
		default:
			return 0
		}
	})
	found := make([]int, 0, min(limit, len(pinned)+len(rest)))
	for _, i := range pinned {
		if len(found) >= limit {
			return found
		}
		found = append(found, i)
	}
	for _, i := range rest {
		if len(found) >= limit {
			break
		}
		found = append(found, i)
	}
	return found
}

// Zero-based nth pinned entry in pin order (oldest pin first), matching search's pin order; -1 when there is none.
func clipNthPinned(h *clipHistory, n int) int {
	var pins []int
	for i := range h.entries {
		if h.entries[i].isPinned() {
			pins = append(pins, i)
		}
	}
	if n < 0 || n >= len(pins) {
		return -1
	}
	slices.SortStableFunc(pins, func(a, b int) int {
		ha, hb := h.entries[a].pinnedAt, h.entries[b].pinnedAt
		switch {
		case ha < hb:
			return -1
		case ha > hb:
			return 1
		default:
			return 0
		}
	})
	return pins[n]
}

// One line for a row: the text from its first non-blank character, whitespace runs folded to one space.
func clipPreview(text string) string {
	const max = 200
	var b strings.Builder
	units := 0
	space := false
	for _, c := range text {
		if units >= max {
			break
		}
		if c == ' ' || (c >= 9 && c <= 13) {
			space = b.Len() > 0
			continue
		}
		if space {
			b.WriteByte(' ')
			units++
			space = false
		}
		b.WriteRune(c)
		units += utf16.RuneLen(c)
	}
	return b.String()
}

func clipFileName(path string) string {
	at := strings.LastIndexAny(path, `\/`)
	if at < 0 {
		return path
	}
	return path[at+1:]
}

func clipTitle(e *clipEntry) string {
	switch e.kind {
	case clipKindText:
		return clipPreview(e.text)
	case clipKindImage:
		return fmt.Sprintf("Image %d×%d", e.width, e.height)
	default:
		if len(e.paths) == 0 {
			return "File"
		}
		first := clipFileName(e.paths[0])
		if first == "" {
			first = e.paths[0]
		}
		if len(e.paths) == 1 {
			return first
		}
		return fmt.Sprintf("%s +%d", first, len(e.paths)-1)
	}
}

func clipAge(copiedAt, now float64) string {
	s := now - copiedAt
	if s < 60 {
		return "Just now"
	}
	if s < 3600 {
		return fmt.Sprintf("%d min ago", int(s/60))
	}
	if s < 86400 {
		return fmt.Sprintf("%d hr ago", int(s/3600))
	}
	return fmt.Sprintf("%d d ago", int(s/86400))
}

func clipSubtitle(e *clipEntry, now float64) string {
	base := clipAge(e.copiedAt, now)
	if e.kind == clipKindFiles && len(e.paths) > 1 {
		base = fmt.Sprintf("%d files", len(e.paths))
	}
	if e.isPinned() {
		return "Pinned · " + base
	}
	return base
}

// ---- Clipboard image helpers: PNG/DIB metadata and conversion ----

var clipPNGSignature = []byte{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A}

func clipPNGSize(p []byte) (int, int, bool) {
	if len(p) < 24 || !bytes.Equal(p[:8], clipPNGSignature) || string(p[12:16]) != "IHDR" {
		return 0, 0, false
	}
	be32 := func(at int) uint32 {
		return binary.BigEndian.Uint32(p[at:])
	}
	if be32(8) != 13 {
		return 0, 0, false
	}
	w, h := be32(16), be32(20)
	if w == 0 || h == 0 || w > 100000 || h > 100000 {
		return 0, 0, false
	}
	return int(w), int(h), true
}

func clipDIBSize(p []byte) (int, int, bool) {
	if len(p) < 40 {
		return 0, 0, false
	}
	headerSize := binary.LittleEndian.Uint32(p)
	if headerSize < 40 || uint64(headerSize) > uint64(len(p)) {
		return 0, 0, false
	}
	w := int32(binary.LittleEndian.Uint32(p[4:]))
	h := int32(binary.LittleEndian.Uint32(p[8:]))
	ah := int64(h)
	if ah < 0 {
		ah = -ah
	}
	if w <= 0 || w > 100000 || ah <= 0 || ah > 100000 {
		return 0, 0, false
	}
	return int(w), int(ah), true
}

// Wraps CF_DIB bytes in a BMP file header, decodes it and re-encodes it as PNG.
func clipDIBToPNG(dib []byte) ([]byte, int, int, bool) {
	if len(dib) > 256<<20 {
		return nil, 0, 0, false
	}
	width, height, ok := clipDIBSize(dib)
	if !ok {
		return nil, 0, 0, false
	}
	headerSize := binary.LittleEndian.Uint32(dib)
	bpp := binary.LittleEndian.Uint16(dib[14:])
	compression := binary.LittleEndian.Uint32(dib[16:])
	clrUsed := binary.LittleEndian.Uint32(dib[32:])
	offset := uint64(headerSize)
	hasAlpha := false
	if headerSize >= 56 {
		hasAlpha = binary.LittleEndian.Uint32(dib[52:]) != 0
	} else if headerSize == 40 && (compression == 3 || compression == 6) {
		masks := uint64(12)
		if compression == 6 {
			masks = 16
		}
		if uint64(len(dib)) < offset+masks {
			return nil, 0, 0, false
		}
		offset += masks
		if compression == 6 {
			hasAlpha = binary.LittleEndian.Uint32(dib[52:]) != 0
		}
	}
	if bpp <= 8 {
		colors := uint64(clrUsed)
		if colors == 0 {
			colors = uint64(1) << bpp
		}
		if colors > 256 {
			colors = 256
		}
		offset += colors * 4
	}
	if offset > uint64(len(dib)) {
		return nil, 0, 0, false
	}
	file := make([]byte, 14+len(dib))
	binary.LittleEndian.PutUint16(file[0:], 0x4D42)
	binary.LittleEndian.PutUint32(file[2:], uint32(len(file)))
	binary.LittleEndian.PutUint32(file[10:], uint32(14+offset))
	copy(file[14:], dib)
	img, err := bmp.Decode(bytes.NewReader(file))
	if err != nil {
		return nil, 0, 0, false
	}
	if !hasAlpha {
		// WIC hasAlpha false forces opaque alpha; match it for 32bpp BMPs.
		if n, ok := img.(*image.NRGBA); ok {
			for i := 3; i < len(n.Pix); i += 4 {
				n.Pix[i] = 255
			}
		}
	}
	var buf bytes.Buffer
	if err := png.Encode(&buf, img); err != nil {
		return nil, 0, 0, false
	}
	if width == 0 || height == 0 {
		return nil, 0, 0, false
	}
	return buf.Bytes(), width, height, true
}

// Decodes any PNG-readable image into a bottom-up 32bpp CF_DIB.
func clipPNGToDIB(pngData []byte) ([]byte, int, int, bool) {
	if len(pngData) == 0 || uint64(len(pngData)) > math.MaxUint32 {
		return nil, 0, 0, false
	}
	img, _, err := image.Decode(bytes.NewReader(pngData))
	if err != nil {
		return nil, 0, 0, false
	}
	bounds := img.Bounds()
	w, h := bounds.Dx(), bounds.Dy()
	if w <= 0 || h <= 0 || w > 100000 || h > 100000 || uint64(w)*uint64(h)*4 > 128<<20 {
		return nil, 0, 0, false
	}
	const headerLen = 40
	dib := make([]byte, headerLen+w*h*4)
	binary.LittleEndian.PutUint32(dib[0:], headerLen)
	binary.LittleEndian.PutUint32(dib[4:], uint32(w))
	binary.LittleEndian.PutUint32(dib[8:], uint32(h)) // positive: bottom-up, as CF_DIB expects
	binary.LittleEndian.PutUint16(dib[12:], 1)
	binary.LittleEndian.PutUint16(dib[14:], 32)
	binary.LittleEndian.PutUint32(dib[16:], 0)
	binary.LittleEndian.PutUint32(dib[20:], uint32(w*h*4))
	for y := 0; y < h; y++ {
		dst := dib[headerLen+(h-1-y)*w*4:]
		for x := 0; x < w; x++ {
			c := color.NRGBAModel.Convert(img.At(bounds.Min.X+x, bounds.Min.Y+y)).(color.NRGBA)
			o := x * 4
			dst[o+0] = c.B
			dst[o+1] = c.G
			dst[o+2] = c.R
			dst[o+3] = c.A
		}
	}
	return dib, w, h, true
}
