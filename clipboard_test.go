package main

import (
	"bytes"
	"encoding/binary"
	"encoding/hex"
	"image"
	"image/color"
	"image/png"
	"math"
	"os"
	"path/filepath"
	"runtime"
	"strconv"
	"strings"
	"testing"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/transfer"
	"github.com/egoist/mygo/ui"
)

func requireWindowsDPAPI(t *testing.T) {
	t.Helper()
	if runtime.GOOS != "windows" {
		t.Skip("DPAPI clipboard persistence is Windows-only")
	}
}

func TestClipboardHistoryBasic(t *testing.T) {
	var h clipHistory
	if !h.add("first", 1) {
		t.Fatal("add first failed")
	}
	if !h.add("second", 2) {
		t.Fatal("add second failed")
	}
	if h.add("  \r\n ", 3) {
		t.Error("blank text was added")
	}
	if h.add(strings.Repeat("x", clipMaxChars+1), 3) {
		t.Error("too-long text was added")
	}
	if len(h.entries) != 2 || h.entries[0].text != "second" {
		t.Fatalf("entries = %+v", h.entries)
	}

	// Copying something again moves it back on top instead of adding a second row.
	if !h.add("first", 4) || len(h.entries) != 2 || h.entries[0].text != "first" || h.entries[0].copiedAt != 4 {
		t.Fatalf("re-add first: %+v", h.entries)
	}

	// The oldest falls off past the cap.
	var full clipHistory
	for i := 0; i < clipMaxEntries+5; i++ {
		full.add(strconv.Itoa(i), float64(i))
	}
	if len(full.entries) != clipMaxEntries || full.entries[len(full.entries)-1].text != "5" {
		t.Fatalf("cap: len=%d last=%q", len(full.entries), full.entries[len(full.entries)-1].text)
	}

	// Search is newest first, case- and accent-blind, and an empty query lists everything.
	var s clipHistory
	s.add("Café au lait", 1)
	s.add("git commit -m", 2)
	s.add("CAFE order", 3)
	hits := clipSearch(&s, "cafe", 10)
	if len(hits) != 2 || s.entries[hits[0]].text != "CAFE order" || s.entries[hits[1]].text != "Café au lait" {
		t.Fatalf("search cafe = %v", hits)
	}
	if got := clipSearch(&s, "", 2); len(got) != 2 {
		t.Errorf("empty query limit = %d", len(got))
	}
	if got := clipSearch(&s, "zzz", 10); len(got) != 0 {
		t.Errorf("zzz hits = %v", got)
	}

	if got := clipPreview("\n\n  hello \t\r\n  world  "); got != "hello world" {
		t.Errorf("preview = %q", got)
	}
	if clipAge(0, 30) != "Just now" || clipAge(0, 7200) != "2 hr ago" {
		t.Errorf("age = %q, %q", clipAge(0, 30), clipAge(0, 7200))
	}
}

func TestClipboardHistoryFiles(t *testing.T) {
	var files clipHistory
	if !files.addFiles([]string{`C:\a\one.txt`}, 1) {
		t.Fatal("addFiles one failed")
	}
	if files.entries[0].kind != clipKindFiles || clipTitle(&files.entries[0]) != "one.txt" {
		t.Fatalf("first file title = %q", clipTitle(&files.entries[0]))
	}
	if !files.addFiles([]string{`C:\a\one.txt`, `C:\b\two.txt`}, 2) {
		t.Fatal("addFiles two failed")
	}
	if len(files.entries) != 2 || clipTitle(&files.entries[0]) != "one.txt +1" {
		t.Fatalf("two files title = %q", clipTitle(&files.entries[0]))
	}
	if clipSubtitle(&files.entries[0], 10) != "2 files" {
		t.Errorf("subtitle = %q", clipSubtitle(&files.entries[0], 10))
	}
	if !files.addFiles([]string{`c:\A\ONE.TXT`}, 3) {
		t.Fatal("addFiles again failed")
	}
	if len(files.entries) != 2 || len(files.entries[0].paths) != 1 || files.entries[0].copiedAt != 3 {
		t.Fatalf("files after dedupe = %+v", files.entries)
	}
	fileHits := clipSearch(&files, "two.txt", 10)
	if len(fileHits) != 1 || files.entries[fileHits[0]].paths[1] != `C:\b\two.txt` {
		t.Fatalf("file search = %v", fileHits)
	}
	if got := clipSearch(&files, `c:\b`, 10); len(got) != 1 {
		t.Errorf("path search = %v", got)
	}
	if files.addFiles(nil, 4) {
		t.Error("empty files accepted")
	}
}

func TestClipboardHistoryPins(t *testing.T) {
	var pins clipHistory
	pins.add("a", 1)
	pins.add("b", 2)
	pins.add("c", 3) // [c, b, a]
	pins.togglePin(1, 10)
	pins.togglePin(2, 20) // pins: b then a
	order := clipSearch(&pins, "", 10)
	if len(order) != 3 || pins.entries[order[0]].text != "b" || pins.entries[order[1]].text != "a" || pins.entries[order[2]].text != "c" {
		t.Fatalf("pin order = %v", order)
	}
	if clipNthPinned(&pins, 0) != 1 || clipNthPinned(&pins, 1) != 2 || clipNthPinned(&pins, 2) != -1 {
		t.Errorf("nthPinned = %d,%d,%d", clipNthPinned(&pins, 0), clipNthPinned(&pins, 1), clipNthPinned(&pins, 2))
	}
	if !strings.HasPrefix(clipSubtitle(&pins.entries[order[0]], 30), "Pinned") {
		t.Errorf("pinned subtitle = %q", clipSubtitle(&pins.entries[order[0]], 30))
	}
	if !pins.add("b", 30) { // copying a pin again leaves its place and time alone
		t.Fatal("re-add pinned b failed")
	}
	if pins.entries[1].text != "b" || pins.entries[1].copiedAt != 2 || pins.entries[1].pinnedAt != 10 {
		t.Errorf("pinned entry changed: %+v", pins.entries[1])
	}
	pins.add("d", 40)
	order = clipSearch(&pins, "", 10)
	if pins.entries[order[0]].text != "b" || pins.entries[order[1]].text != "a" || pins.entries[order[2]].text != "d" || pins.entries[order[3]].text != "c" {
		t.Fatalf("pin order after d = %v", order)
	}
	pins.clear()
	if len(pins.entries) != 2 || pins.entries[0].text != "b" || pins.entries[1].text != "a" || pins.hasUnpinned() {
		t.Fatalf("after clear = %+v", pins.entries)
	}

	var pinnedCap clipHistory
	pinnedCap.add("keep", 0)
	pinnedCap.togglePin(0, 1)
	for i := 0; i < clipMaxEntries+5; i++ {
		pinnedCap.add("t"+strconv.Itoa(i), float64(i+2))
	}
	if len(pinnedCap.entries) != clipMaxEntries+1 {
		t.Fatalf("pinned cap len = %d", len(pinnedCap.entries))
	}
	last := &pinnedCap.entries[len(pinnedCap.entries)-1]
	if last.text != "keep" || !last.isPinned() || last.copiedAt != 0 {
		t.Errorf("pinned cap last = %+v", last)
	}
}

func TestClipboardSerialization(t *testing.T) {
	var s clipHistory
	s.add("Café au lait", 1)
	s.add("git commit -m", 2)
	s.add("CAFE order", 3)

	// Legacy clipboard.bin (no version header, text entries only) still loads.
	var legacy []byte
	putLegacy := func(text string, ts float64) {
		legacy = binary.LittleEndian.AppendUint64(legacy, math.Float64bits(ts))
		u := clipToUTF16(text)
		legacy = binary.LittleEndian.AppendUint32(legacy, uint32(len(u)))
		legacy = clipPutUTF16(legacy, u)
	}
	putLegacy("old one", 1)
	putLegacy("old two", 2)
	legacyDirect := clipDeserialize(legacy)
	if len(legacyDirect.entries) != 2 || legacyDirect.entries[0].kind != clipKindText ||
		legacyDirect.entries[0].text != "old one" || legacyDirect.entries[1].text != "old two" {
		t.Fatalf("legacy direct = %+v", legacyDirect.entries)
	}

	// Truncated TCB3 keeps the entries before the cut.
	b := clipSerialize(&s)
	if got := clipDeserialize(b[:len(b)-1]); len(got.entries) != 2 {
		t.Errorf("truncated entries = %d, want 2", len(got.entries))
	}

	requireWindowsDPAPI(t)
	dir := t.TempDir()
	path := filepath.Join(dir, "nanocast_clipboard_test.bin")
	if !clipSave(&s, path) {
		t.Fatal("save failed")
	}
	back := clipLoad(path, "")
	_ = os.Remove(path)
	if len(back.entries) != 3 || back.entries[2].text != "Café au lait" || back.entries[0].copiedAt != 3 {
		t.Fatalf("round trip = %+v", back.entries)
	}
	if got := clipLoad(filepath.Join(dir, "missing"), ""); len(got.entries) != 0 {
		t.Errorf("missing load = %+v", got)
	}
	legacyEnc, ok := clipProtectData(legacy)
	if !ok {
		t.Fatal("protect legacy failed")
	}
	legacyPath := filepath.Join(dir, "nanocast_clipboard_legacy.bin")
	if !clipWriteBytesAtomic(legacyPath, legacyEnc) {
		t.Fatal("write legacy failed")
	}
	legacyLoaded := clipLoad(legacyPath, "")
	if len(legacyLoaded.entries) != 2 || legacyLoaded.entries[1].text != "old two" || legacyLoaded.entries[1].copiedAt != 2 {
		t.Fatalf("legacy load = %+v", legacyLoaded.entries)
	}
}

func TestClipboardImages(t *testing.T) {
	requireWindowsDPAPI(t)
	clipsDir := filepath.Join(t.TempDir(), "clips")
	blob := []byte{1, 2, 3, 4}
	h1 := clipHashBytes(blob)
	if len(h1) != 64 {
		t.Fatalf("hash len = %d", len(h1))
	}
	if _, err := hex.DecodeString(h1); err != nil {
		t.Fatalf("hash not hex: %q", h1)
	}
	if clipHashBytes(blob) != h1 {
		t.Error("hash not stable")
	}
	if clipHashBytes([]byte{1, 2, 3, 5}) == h1 {
		t.Error("different bytes hashed equal")
	}
	if !clipWriteImage(clipsDir, h1, blob) {
		t.Fatal("writeImage failed")
	}
	readBack, ok := clipReadImage(clipsDir, h1)
	if !ok || !bytes.Equal(readBack, blob) {
		t.Fatalf("readImage = %v, %v", readBack, ok)
	}
	if clipWriteImage(clipsDir, "../bad", blob) {
		t.Error("unsafe hash accepted")
	}
	if _, ok := clipReadImage(clipsDir, "../bad"); ok {
		t.Error("unsafe hash read")
	}

	im := clipHistory{dir: clipsDir}
	if !im.addImage(h1, 1920, 1080, uint32(len(blob)), 1) {
		t.Fatal("addImage failed")
	}
	if clipTitle(&im.entries[0]) != "Image 1920×1080" {
		t.Errorf("image title = %q", clipTitle(&im.entries[0]))
	}
	if len(clipSearch(&im, "1920x1080", 10)) != 1 {
		t.Error("image search failed")
	}
	if !im.addImage(h1, 1920, 1080, uint32(len(blob)), 5) || len(im.entries) != 1 || im.entries[0].copiedAt != 5 {
		t.Fatalf("image dedupe failed: %+v", im.entries)
	}
	if im.addImage(strings.Repeat("a", 64), 10, 10, clipMaxImageBytes+1, 6) {
		t.Error("oversize image accepted")
	}
	if im.addImage("", 10, 10, 4, 6) {
		t.Error("empty hash image accepted")
	}
	im.remove(0)
	if len(im.entries) != 0 {
		t.Error("image remove left entry")
	}
	if _, err := os.Stat(clipImagePath(clipsDir, h1)); !os.IsNotExist(err) {
		t.Errorf("image blob still exists: %v", err)
	}

	// The image-count cap evicts the oldest unpinned image and deletes its blob; all-pinned keeps new out.
	var cap clipHistory
	cap.dir = clipsDir
	if !clipWriteImage(clipsDir, "img0", blob) {
		t.Fatal("write img0 failed")
	}
	for i := 0; i < clipMaxImages; i++ {
		if !cap.addImage("img"+strconv.Itoa(i), 10, 10, 3, float64(i)) {
			t.Fatalf("add img%d failed", i)
		}
	}
	if _, err := os.Stat(clipImagePath(clipsDir, "img0")); err != nil {
		t.Fatalf("img0 evicted too early: %v", err)
	}
	if !cap.addImage("img"+strconv.Itoa(clipMaxImages), 10, 10, 3, 1000) || len(cap.entries) != clipMaxImages {
		t.Fatalf("cap add failed: len=%d", len(cap.entries))
	}
	if _, err := os.Stat(clipImagePath(clipsDir, "img0")); !os.IsNotExist(err) {
		t.Errorf("img0 blob not deleted: %v", err)
	}
	for i := range cap.entries {
		cap.entries[i].pinnedAt = 1
	}
	if cap.addImage("imgnew", 10, 10, 3, 2000) {
		t.Error("new image added over all-pinned cap")
	}

	// Clear drops unpinned image blobs but keeps pinned ones.
	clearTest := clipHistory{dir: clipsDir}
	blob2 := []byte{9, 9}
	h2 := clipHashBytes(blob2)
	blob3 := []byte{8, 8}
	h3 := clipHashBytes(blob3)
	if !clipWriteImage(clipsDir, h2, blob2) || !clipWriteImage(clipsDir, h3, blob3) {
		t.Fatal("write clear blobs failed")
	}
	clearTest.addImage(h2, 20, 20, 2, 1)
	clearTest.togglePin(0, 2)
	clearTest.addImage(h3, 20, 20, 2, 3)
	clearTest.clear()
	if len(clearTest.entries) != 1 || clearTest.entries[0].hash != h2 {
		t.Fatalf("clear kept = %+v", clearTest.entries)
	}
	if _, err := os.Stat(clipImagePath(clipsDir, h2)); err != nil {
		t.Errorf("pinned blob deleted: %v", err)
	}
	if _, err := os.Stat(clipImagePath(clipsDir, h3)); !os.IsNotExist(err) {
		t.Errorf("unpinned blob kept: %v", err)
	}
	_ = os.Remove(clipImagePath(clipsDir, h2))

	// Full round trip with all three kinds and a pin.
	var all clipHistory
	all.dir = clipsDir
	all.add("hello", 1)
	all.addFiles([]string{`C:\a\one.txt`, `C:\a\two.txt`}, 2)
	all.addImage(h1, 640, 480, uint32(len(blob)), 3)
	clipWriteImage(clipsDir, h1, blob)
	all.togglePin(1, 4)
	allPath := filepath.Join(t.TempDir(), "nanocast_clipboard_all.bin")
	if !clipSave(&all, allPath) {
		t.Fatal("save all failed")
	}
	restored := clipLoad(allPath, "")
	if len(restored.entries) != 3 {
		t.Fatalf("restored len = %d", len(restored.entries))
	}
	e0, e1, e2 := &restored.entries[0], &restored.entries[1], &restored.entries[2]
	if e0.kind != clipKindImage || e0.hash != h1 || e0.width != 640 || e0.height != 480 || e0.bytes != 4 {
		t.Errorf("restored image = %+v", e0)
	}
	if e1.kind != clipKindFiles || len(e1.paths) != 2 || e1.paths[1] != `C:\a\two.txt` || !e1.isPinned() || e1.pinnedAt != 4 {
		t.Errorf("restored files = %+v", e1)
	}
	if e2.kind != clipKindText || e2.text != "hello" {
		t.Errorf("restored text = %+v", e2)
	}
	restoredOrder := clipSearch(&restored, "", 10)
	if len(restoredOrder) != 3 || restoredOrder[0] != 1 {
		t.Errorf("restored search order = %v", restoredOrder)
	}
	_ = os.Remove(clipImagePath(clipsDir, h1))
}

func TestClipboardLongText(t *testing.T) {
	requireWindowsDPAPI(t)
	clipsDir := filepath.Join(t.TempDir(), "clips")
	longText := "start " + strings.Repeat("x", 1000) + " tail-marker"
	var longH clipHistory
	longH.dir = clipsDir
	if !longH.add(longText, 10) {
		t.Fatal("add long failed")
	}
	le := &longH.entries[0]
	if !le.onDisk || int(le.length) != clipUTF16Len(longText) || clipUTF16Len(le.text) != clipPreviewChars || len(le.hash) != 64 {
		t.Fatalf("long entry = %+v", le)
	}
	if _, err := os.Stat(clipImagePath(clipsDir, le.hash)); err != nil {
		t.Errorf("long blob missing: %v", err)
	}
	loaded, ok := longH.loadText(le)
	if !ok || loaded != longText {
		t.Errorf("loadText ok=%v len=%d", ok, len(loaded))
	}
	if len(clipSearch(&longH, "start", 10)) != 1 || len(clipSearch(&longH, "tail-marker", 10)) != 0 {
		t.Error("long text search should see only the preview")
	}
	if !longH.add(longText, 11) || len(longH.entries) != 1 || longH.entries[0].copiedAt != 11 {
		t.Errorf("long dedupe failed: %+v", longH.entries)
	}
	longPath := filepath.Join(t.TempDir(), "nanocast_clipboard_long.bin")
	if !clipSave(&longH, longPath) {
		t.Fatal("save long failed")
	}
	longBack := clipLoad(longPath, clipsDir)
	if len(longBack.entries) != 1 || !longBack.entries[0].onDisk ||
		longBack.entries[0].text != clipFromUTF16(clipToUTF16(longText)[:clipPreviewChars]) ||
		longBack.entries[0].length != uint32(clipUTF16Len(longText)) {
		t.Fatalf("long round trip = %+v", longBack.entries)
	}
	loaded, ok = longBack.loadText(&longBack.entries[0])
	if !ok || loaded != longText {
		t.Error("long back loadText failed")
	}
	longHash := longBack.entries[0].hash
	longBack.remove(0)
	if _, err := os.Stat(clipImagePath(clipsDir, longHash)); !os.IsNotExist(err) {
		t.Errorf("long blob kept after remove: %v", err)
	}

	// Short text stays inline and creates no blob.
	var shortH clipHistory
	shortH.dir = clipsDir
	shortH.add("short text", 1)
	if shortH.entries[0].onDisk || shortH.entries[0].text != "short text" || shortH.entries[0].length != 10 {
		t.Errorf("short entry = %+v", shortH.entries[0])
	}
	if _, err := os.Stat(clipImagePath(clipsDir, shortH.entries[0].hash)); !os.IsNotExist(err) {
		t.Errorf("short text created a blob: %v", err)
	}

	// Old TCB2 files with full text migrate long entries to blobs on load; Clear removes the blob.
	tcb2 := []byte{'T', 'C', 'B', '2'}
	tcb2 = binary.LittleEndian.AppendUint64(tcb2, math.Float64bits(42))
	tcb2 = binary.LittleEndian.AppendUint64(tcb2, math.Float64bits(0))
	tcb2 = append(tcb2, byte(clipKindText))
	u := clipToUTF16(longText)
	tcb2 = binary.LittleEndian.AppendUint32(tcb2, uint32(len(u)))
	tcb2 = clipPutUTF16(tcb2, u)
	tcb2Enc, ok := clipProtectData(tcb2)
	if !ok {
		t.Fatal("protect tcb2 failed")
	}
	tcb2Path := filepath.Join(t.TempDir(), "nanocast_clipboard_tcb2.bin")
	if !clipWriteBytesAtomic(tcb2Path, tcb2Enc) {
		t.Fatal("write tcb2 failed")
	}
	migrated := clipLoad(tcb2Path, clipsDir)
	if len(migrated.entries) != 1 || !migrated.entries[0].onDisk ||
		clipUTF16Len(migrated.entries[0].text) != clipPreviewChars ||
		int(migrated.entries[0].length) != clipUTF16Len(longText) || migrated.entries[0].copiedAt != 42 {
		t.Fatalf("migrated = %+v", migrated.entries)
	}
	migratedHash := migrated.entries[0].hash
	if _, err := os.Stat(clipImagePath(clipsDir, migratedHash)); err != nil {
		t.Errorf("migrated blob missing: %v", err)
	}
	loaded, ok = migrated.loadText(&migrated.entries[0])
	if !ok || loaded != longText {
		t.Error("migrated loadText failed")
	}
	migrated.clear()
	if _, err := os.Stat(clipImagePath(clipsDir, migratedHash)); !os.IsNotExist(err) {
		t.Errorf("migrated blob kept after clear: %v", err)
	}
}

func TestClipboardImageConversion(t *testing.T) {
	dib := make([]byte, 40+16)
	binary.LittleEndian.PutUint32(dib[0:], 40)
	binary.LittleEndian.PutUint32(dib[4:], 2)
	binary.LittleEndian.PutUint32(dib[8:], 2)
	binary.LittleEndian.PutUint16(dib[12:], 1)
	binary.LittleEndian.PutUint16(dib[14:], 32)
	binary.LittleEndian.PutUint32(dib[16:], 0)
	binary.LittleEndian.PutUint32(dib[20:], 16)
	px := []byte{0, 0, 255, 255, 0, 255, 0, 255, 255, 0, 0, 255, 255, 255, 255, 255}
	copy(dib[40:], px)

	pngData, dw, dh, ok := clipDIBToPNG(dib)
	if !ok || dw != 2 || dh != 2 || len(pngData) <= 8 || pngData[0] != 0x89 || pngData[1] != 'P' {
		t.Fatalf("dibToPng ok=%v %dx%d png=%v", ok, dw, dh, pngData)
	}
	pw, ph, ok := clipPNGSize(pngData)
	if !ok || pw != 2 || ph != 2 {
		t.Fatalf("pngSize ok=%v %dx%d", ok, pw, ph)
	}
	backDib, dw, dh, ok := clipPNGToDIB(pngData)
	if !ok || dw != 2 || dh != 2 || len(backDib) != len(dib) {
		t.Fatalf("pngToDib ok=%v %dx%d len=%d", ok, dw, dh, len(backDib))
	}
	if !bytes.Equal(backDib[:40], dib[:40]) {
		t.Errorf("DIB header changed:\n%x\n%x", backDib[:40], dib[:40])
	}
	if !bytes.Equal(backDib[40:56], px) {
		t.Errorf("DIB pixels changed:\n%x\n%x", backDib[40:], px)
	}
	if _, _, _, ok := clipDIBToPNG(dib[:10]); ok {
		t.Error("short DIB converted")
	}
	if _, _, _, ok := clipPNGToDIB([]byte("nope")); ok {
		t.Error("bad PNG converted")
	}
}

func TestClipboardContains(t *testing.T) {
	if !clipContains("Hello\r\nWorld", "world") {
		t.Error("case fold failed")
	}
	if !clipContains("Café au lait", "cafe") {
		t.Error("accent fold haystack failed")
	}
	if !clipContains("CAFE au lait", "café") {
		t.Error("accent fold query failed")
	}
	if clipContains("co-op", "coop") {
		t.Error("punctuation skipped")
	}
	if clipContains("short", "much longer query") {
		t.Error("longer query matched")
	}
	if !clipContains("a", "A") || clipContains("a", "b") {
		t.Error("single char match wrong")
	}
}

func TestClipboardSettingsHelpers(t *testing.T) {
	l := testLauncher(t)
	if !clipboardHistoryEnabled(l) {
		t.Error("clipboard history default should be on")
	}
	if cmds := clipboardFeatureCommands(l); len(cmds) != 1 || cmds[0].title != "Clipboard History" || cmds[0].id != "nanocast:clipboard" {
		t.Errorf("commands = %+v", cmds)
	}
	ini := "; comment\n[General]\nclipboardHistory = OFF\nclipboardHotkey=Alt+Shift+V\n[Other]\nclipboardHistory=on\n"
	if err := os.WriteFile(filepath.Join(l.configDir, "settings.ini"), []byte(ini), 0o644); err != nil {
		t.Fatal(err)
	}
	reloadSettingsFile()
	if clipboardHistoryEnabled(l) {
		t.Error("clipboardHistory=OFF should disable")
	}
	if got := clipSetting(l, "clipboardHotkey"); got != "Alt+Shift+V" {
		t.Errorf("hotkey setting = %q", got)
	}
	if cmds := clipboardFeatureCommands(l); len(cmds) != 0 {
		t.Errorf("disabled commands = %+v", cmds)
	}
}

func TestClipboardStartRegistersWatcherAndHotkey(t *testing.T) {
	l := testLauncher(t)
	if err := os.WriteFile(filepath.Join(l.configDir, "settings.ini"), []byte("[General]\nclipboardHotkey=Ctrl+Alt+F19\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	reloadSettingsFile()
	c := clipStateFor(l)
	t.Cleanup(func() {
		if c.watchOff != nil {
			c.watchOff()
		}
		mygo.GlobalShortcut.Unregister("Ctrl+Alt+F19")
	})
	startClipboardFeature(l)
	if c.watchOff == nil {
		t.Error("enabled clipboard history did not register a watcher")
	}
	if c.hotkey == "" {
		t.Error("clipboardHotkey was not registered")
	}

	off := testLauncher(t)
	if err := os.WriteFile(filepath.Join(off.configDir, "settings.ini"), []byte("[General]\nclipboardHistory=off\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	reloadSettingsFile()
	c2 := clipStateFor(off)
	startClipboardFeature(off)
	if c2.watchOff != nil {
		t.Error("disabled clipboard history registered a watcher")
	}
}

func TestClipboardCapture(t *testing.T) {
	l := testLauncher(t)
	now := 100.0
	l.now = func() float64 { return now }
	c := clipStateFor(l)
	c.ensureLoaded()

	// Plain text copy is captured.
	mygo.Clipboard.WriteText("hello clipboard")
	c.captureClipboard(l)
	if len(c.store.entries) != 1 || c.store.entries[0].kind != clipKindText || c.store.entries[0].text != "hello clipboard" {
		t.Fatalf("text capture = %+v", c.store.entries)
	}

	// Blank text is ignored.
	mygo.Clipboard.WriteText("  \t\r\n ")
	c.captureClipboard(l)
	if len(c.store.entries) != 1 {
		t.Errorf("blank text added: %+v", c.store.entries)
	}

	// Our own writes carry the internal marker and are not captured again.
	if !clipSetText("written by nanocast") {
		t.Fatal("clipSetText failed")
	}
	c.captureClipboard(l)
	if len(c.store.entries) != 1 {
		t.Errorf("internal write captured: %+v", c.store.entries)
	}

	// Privacy flags skip capture.
	writeWithFormat := func(name string, value []byte) {
		t.Helper()
		data := transfer.New(transfer.NewItem(
			transfer.Bytes(transfer.Text, []byte("private")),
			transfer.Bytes(transfer.Format(name), value),
		))
		if err := mygo.Clipboard.Write(data); err != nil {
			t.Fatal(err)
		}
	}
	for _, name := range []string{clipExcludeFormat, clipIgnoreFormat} {
		writeWithFormat(name, []byte{1})
		c.captureClipboard(l)
		if len(c.store.entries) != 1 {
			t.Errorf("%s captured: %+v", name, c.store.entries)
		}
	}
	writeWithFormat(clipCanIncludeFormat, []byte{0, 0, 0, 0})
	c.captureClipboard(l)
	if len(c.store.entries) != 1 {
		t.Errorf("CanIncludeInClipboardHistory=0 captured: %+v", c.store.entries)
	}
	writeWithFormat(clipCanIncludeFormat, []byte{1, 0, 0, 0})
	c.captureClipboard(l)
	if len(c.store.entries) != 2 || c.store.entries[0].text != "private" {
		t.Fatalf("CanIncludeInClipboardHistory=1 not captured: %+v", c.store.entries)
	}

	// Files are captured ahead of text.
	now = 200
	f1 := filepath.Join(t.TempDir(), "one.txt")
	f2 := filepath.Join(t.TempDir(), "two.txt")
	fd, err := transfer.FileData(f1, f2)
	if err != nil {
		t.Fatal(err)
	}
	if err := mygo.Clipboard.Write(fd); err != nil {
		t.Fatal(err)
	}
	c.captureClipboard(l)
	if len(c.store.entries) != 3 || c.store.entries[0].kind != clipKindFiles || len(c.store.entries[0].paths) != 2 {
		t.Fatalf("files capture = %+v", c.store.entries)
	}
	filesKey := clipEntryKey(&c.store.entries[0])
	c.useClip(l, filesKey, true)
	gotFiles, err := mygo.Clipboard.ReadFiles()
	if err != nil || len(gotFiles) != 2 || gotFiles[0] != f1 || gotFiles[1] != f2 {
		t.Fatalf("files paste = %v, %v", gotFiles, err)
	}

	// Images are captured when no non-blank text is present.
	requireWindowsDPAPI(t)
	img := image.NewNRGBA(image.Rect(0, 0, 2, 2))
	img.Set(0, 0, color.NRGBA{R: 255, A: 255})
	var pngBuf bytes.Buffer
	if err := png.Encode(&pngBuf, img); err != nil {
		t.Fatal(err)
	}
	pngData := pngBuf.Bytes()
	imgData := transfer.New(transfer.NewItem(
		transfer.Bytes(transfer.Text, []byte("   ")),
		transfer.Bytes(transfer.PNG, pngData),
	))
	if err := mygo.Clipboard.Write(imgData); err != nil {
		t.Fatal(err)
	}
	c.captureClipboard(l)
	if len(c.store.entries) != 4 || c.store.entries[0].kind != clipKindImage ||
		c.store.entries[0].width != 2 || c.store.entries[0].height != 2 ||
		c.store.entries[0].bytes != uint32(len(pngData)) {
		t.Fatalf("image capture = %+v", c.store.entries)
	}
	hash := c.store.entries[0].hash
	if _, err := os.Stat(clipImagePath(c.dir, hash)); err != nil {
		t.Errorf("captured image blob missing: %v", err)
	}
	imageKey := clipEntryKey(&c.store.entries[0])
	c.useClip(l, imageKey, true)
	if gotImage := mygo.Clipboard.ReadImage(); !bytes.Equal(gotImage, pngData) {
		t.Errorf("image paste = %d bytes, want %d", len(gotImage), len(pngData))
	}
	c.store.remove(0)
	if _, err := os.Stat(clipImagePath(c.dir, hash)); !os.IsNotExist(err) {
		t.Errorf("image blob kept after remove: %v", err)
	}

	// Non-blank text wins over an image in the same copy.
	textAndImg := transfer.New(transfer.NewItem(
		transfer.Bytes(transfer.Text, []byte("caption")),
		transfer.Bytes(transfer.PNG, pngData),
	))
	if err := mygo.Clipboard.Write(textAndImg); err != nil {
		t.Fatal(err)
	}
	c.captureClipboard(l)
	if c.store.entries[0].kind != clipKindText || c.store.entries[0].text != "caption" {
		t.Fatalf("text+image captured = %+v", c.store.entries[0])
	}
}

func TestClipboardThumbnail(t *testing.T) {
	requireWindowsDPAPI(t)
	l := testLauncher(t)
	c := clipStateFor(l)
	c.ensureLoaded()
	img := image.NewNRGBA(image.Rect(0, 0, 8, 4))
	img.Set(0, 0, color.NRGBA{G: 255, A: 255})
	var buf bytes.Buffer
	if err := png.Encode(&buf, img); err != nil {
		t.Fatal(err)
	}
	pngData := buf.Bytes()
	hash := clipHashBytes(pngData)
	if !clipWriteImage(c.dir, hash, pngData) {
		t.Fatal("write image failed")
	}
	c.store.addImage(hash, 8, 4, uint32(len(pngData)), 1)
	rows := c.items(l, "")
	if len(rows) != 1 || rows[0].image == nil || rows[0].title != "Image 8×4" {
		t.Fatalf("image row = %+v", rows)
	}
	if w, h := rows[0].image.Size(); w > clipThumbPx || h > clipThumbPx || w <= 0 || h <= 0 {
		t.Errorf("thumbnail size = %dx%d", w, h)
	}
	c.clearThumbs()
	if len(c.thumbs) != 0 {
		t.Errorf("thumbs kept after clear: %d", len(c.thumbs))
	}
}

func TestClipboardScreenAndKeys(t *testing.T) {
	l := testLauncher(t)
	now := 1700000000.0
	l.now = func() float64 { return now }
	hidden, pasted := 0, 0
	l.hide = func() { hidden++ }
	savedPaste := clipPasteIntoPreviousApp
	clipPasteIntoPreviousApp = func(l *launcher) bool {
		pasted++
		if l.hide != nil {
			l.hide()
		}
		return true
	}
	defer func() { clipPasteIntoPreviousApp = savedPaste }()
	c := clipStateFor(l)
	c.ensureLoaded()
	c.store.add("first", now-10)
	c.store.add("second", now-5)
	c.store.togglePin(1, now-20) // pin "first"
	c.changed()

	if cmd := clipboardFeatureCommands(l); len(cmd) != 1 {
		t.Fatalf("commands = %+v", cmd)
	} else if err := cmd[0].run(); err != nil {
		t.Fatal(err)
	}
	sc := l.topScreen()
	if sc == nil || sc.title != "Clipboard" || sc.placeholder != "Search clipboard…" {
		t.Fatalf("screen = %+v", sc)
	}
	tt := ui.NewTester(l.view, width, height)
	tt.Frame()
	// Pinned first, then newest unpinned.
	rs := l.results.Peek()
	if got := titleList(rs); len(got) != 2 || got[0] != "first" || got[1] != "second" {
		t.Fatalf("clipboard rows = %v", got)
	}
	if !strings.HasPrefix(rs[0].right, "Pinned") || rs[0].action != "Paste" {
		t.Errorf("pinned row = %+v", rs[0])
	}
	if err := tt.Focus("Search apps"); err != nil {
		t.Fatal(err)
	}
	// Filtering the screen through the real search field.
	tt.Type("sec")
	if got := titleList(l.results.Peek()); len(got) != 1 || got[0] != "second" {
		t.Fatalf("filtered rows = %v", got)
	}
	tt.Key(0, ui.KeyEscape) // clears the query and returns the choice to the top
	if got := titleList(l.results.Peek()); len(got) != 2 || got[0] != "first" {
		t.Fatalf("rows after clearing query = %v", got)
	}
	if l.chosen.Peek() != rs[0].key {
		t.Errorf("chosen = %q, want %q", l.chosen.Peek(), rs[0].key)
	}

	// Ctrl+P toggles pinning the selected row without hiding; unpinning
	// "first" leaves the unpinned order newest first: second, first.
	tt.Key(ui.Ctrl, ui.KeyP)
	if hidden != 0 {
		t.Errorf("Ctrl+P hid the panel %d times", hidden)
	}
	if l.query.Peek() != "" {
		t.Errorf("Ctrl+P changed the query to %q", l.query.Peek())
	}
	if got := titleList(l.results.Peek()); len(got) != 2 || got[0] != "second" || got[1] != "first" {
		t.Fatalf("rows after unpin = %v", got)
	}

	// Pin "second" and paste it with Ctrl+1; it becomes the first pinned slot.
	secondKey := ""
	for i := range c.store.entries {
		if c.store.entries[i].text == "second" {
			secondKey = clipEntryKey(&c.store.entries[i])
		}
	}
	if !c.togglePinKey(l, secondKey) {
		t.Fatal("pin second failed")
	}
	if idx := clipNthPinned(&c.store, 0); idx < 0 || c.store.entries[idx].text != "second" {
		t.Fatalf("first pinned = %d", idx)
	}
	tt.Key(ui.Ctrl, ui.Key1)
	if got := mygo.Clipboard.ReadText(); got != "second" {
		t.Errorf("Ctrl+1 clipboard = %q, want second", got)
	}
	if hidden != 1 || pasted != 1 {
		t.Errorf("Ctrl+1 hid=%d pasted=%d, want 1/1", hidden, pasted)
	}

	// Ctrl+Enter copies the selected row without pasting.
	c.store.add("third", now)
	c.changed()
	tt.Type("third")
	if !c.handleKey(l, ui.Ctrl, ui.KeyEnter) {
		t.Fatal("Ctrl+Enter not handled")
	}
	if got := mygo.Clipboard.ReadText(); got != "third" {
		t.Errorf("Ctrl+Enter clipboard = %q, want third", got)
	}
	if hidden != 2 || pasted != 1 {
		t.Errorf("Ctrl+Enter hid=%d pasted=%d, want 2/1", hidden, pasted)
	}

	// Ctrl+Shift+Delete removes the selected entry.
	if !c.handleKey(l, ui.Ctrl|ui.Shift, ui.KeyDelete) {
		t.Fatal("Ctrl+Shift+Delete not handled")
	}
	for i := range c.store.entries {
		if c.store.entries[i].text == "third" {
			t.Error("deleted entry still in store")
		}
	}
	if hidden != 2 {
		t.Errorf("delete hid the panel %d times", hidden)
	}
}

func TestClipboardHotkeyReloadsWithSettings(t *testing.T) {
	l := testLauncher(t)
	if err := os.WriteFile(filepath.Join(l.configDir, "settings.ini"), []byte("[General]\nclipboardHotkey=Ctrl+Alt+F19\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	reloadSettingsFile()
	c := clipStateFor(l)
	t.Cleanup(func() {
		if c.watchOff != nil {
			c.watchOff()
		}
		mygo.GlobalShortcut.Unregister("Ctrl+Alt+F19")
		mygo.GlobalShortcut.Unregister("Ctrl+Alt+F18")
	})
	startClipboardFeature(l)
	if !mygo.GlobalShortcut.IsRegistered("Ctrl+Alt+F19") {
		t.Fatal("initial clipboard hotkey not registered")
	}
	if err := os.WriteFile(filepath.Join(l.configDir, "settings.ini"), []byte("[General]\nclipboardHotkey=Ctrl+Alt+F18\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	reloadSettingsFile()
	l.applyReloadedSettings()
	if mygo.GlobalShortcut.IsRegistered("Ctrl+Alt+F19") {
		t.Error("old clipboard hotkey still registered")
	}
	if !mygo.GlobalShortcut.IsRegistered("Ctrl+Alt+F18") || c.hotkey == "" {
		t.Error("new clipboard hotkey not registered")
	}
	// Turning history off removes the watcher and hotkey, as C++ applySettings does.
	if err := os.WriteFile(filepath.Join(l.configDir, "settings.ini"), []byte("[General]\nclipboardHistory=off\nclipboardHotkey=Ctrl+Alt+F18\n"), 0o644); err != nil {
		t.Fatal(err)
	}
	reloadSettingsFile()
	l.applyReloadedSettings()
	if c.watchOff != nil || c.hotkey != "" || mygo.GlobalShortcut.IsRegistered("Ctrl+Alt+F18") {
		t.Errorf("disabled history kept watcher/hotkey: watch=%v hotkey=%q", c.watchOff != nil, c.hotkey)
	}
}

func TestClipboardRowActionMenu(t *testing.T) {
	l := testLauncher(t)
	c := clipStateFor(l)
	c.ensureLoaded()
	c.store.add("alpha", 1)
	c.store.add("beta", 2)
	rs := c.items(l, "")
	if len(rs) != 2 {
		t.Fatalf("rows = %d", len(rs))
	}
	acts := rs[0].actions
	if len(acts) != 4 {
		t.Fatalf("clipboard actions = %v", actionLabels(acts))
	}
	wantIDs := []string{"paste", "copy", "toggle-pin", "delete-entry"}
	wantLabels := []string{"Paste", "Copy", "Pin", "Delete entry"}
	for i := range wantIDs {
		if acts[i].id != wantIDs[i] || acts[i].label != wantLabels[i] {
			t.Errorf("action %d = %+v, want %s %s", i, acts[i], wantIDs[i], wantLabels[i])
		}
	}
	if acts[0].keys != "↵" || acts[1].keys != "Ctrl ↵" {
		t.Errorf("clipboard keycaps = %q %q", acts[0].keys, acts[1].keys)
	}
	key := rs[0].key
	_ = acts[2].run()
	if idx := c.findIndex(strings.TrimPrefix(key, "clip:")); idx < 0 || !c.store.entries[idx].isPinned() {
		t.Fatalf("Pin action did not pin entry %q", key)
	}
	rs = c.items(l, "")
	if rs[0].actions[2].label != "Unpin" {
		t.Errorf("pinned row label = %q, want Unpin", rs[0].actions[2].label)
	}
	_ = rs[0].actions[3].run()
	if len(c.store.entries) != 1 || c.store.entries[0].text != "alpha" {
		t.Errorf("delete entry left %+v", c.store.entries)
	}
}
