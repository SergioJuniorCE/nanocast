package main

// Clipboard History feature: watcher, encrypted store, pinned Ctrl+1–0,
// screen and hotkey. Registered through features.go's extension point.
import (
	"encoding/binary"
	"errors"
	"log"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"sync"
	"time"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/transfer"
	"github.com/egoist/mygo/ui"
)

const (
	clipExcludeFormat    = "ExcludeClipboardContentFromMonitorProcessing"
	clipIgnoreFormat     = "Clipboard Viewer Ignore"
	clipCanIncludeFormat = "CanIncludeInClipboardHistory"
	clipThumbMax         = 8
	clipThumbPx          = iconSize * 2
)

var (
	clipboardIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect width="8" height="4" x="8" y="2" rx="1"/><path d="M16 4h2a2 2 0 0 1 2 2v14a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2h2"/></svg>`))
	clipTextIcon  = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M4 7V4h16v3"/><path d="M9 20h6"/><path d="M12 4v16"/></svg>`))
	clipFileIcon  = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M14.5 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V7.5L14.5 2z"/><polyline points="14 2 14 8 20 8"/></svg>`))
	clipImageIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect width="18" height="18" x="3" y="3" rx="2" ry="2"/><circle cx="9" cy="9" r="2"/><path d="m21 15-3.086-3.086a2 2 0 0 0-2.828 0L6 21"/></svg>`))
	clipDigitKeys = [10]ui.Key{ui.Key0, ui.Key1, ui.Key2, ui.Key3, ui.Key4, ui.Key5, ui.Key6, ui.Key7, ui.Key8, ui.Key9}
)

func init() {
	registerFeature(feature{
		name:      "clipboard",
		commands:  clipboardFeatureCommands,
		start:     startClipboardFeature,
		trayItems: clipboardTrayItems,
	})
}

type clipFeature struct {
	path, dir string
	store     clipHistory
	loadOnce  sync.Once
	started   bool

	tick   *ui.Signal[int]
	screen *screen

	thumbs     map[string]*ui.Bitmap
	thumbOrder []string

	retries  int
	watchOff func()
	hotkey   string
}

var clipStates sync.Map // map[*launcher]*clipFeature

func clipStateFor(l *launcher) *clipFeature {
	if v, ok := clipStates.Load(l); ok {
		return v.(*clipFeature)
	}
	c := &clipFeature{
		path:   filepath.Join(l.configDir, "clipboard.bin"),
		dir:    filepath.Join(l.configDir, "clips"),
		tick:   ui.NewSignal(0),
		thumbs: map[string]*ui.Bitmap{},
	}
	v, _ := clipStates.LoadOrStore(l, c)
	return v.(*clipFeature)
}

func (c *clipFeature) ensureLoaded() {
	c.loadOnce.Do(func() {
		_ = os.MkdirAll(c.dir, 0o755)
		c.store = clipLoad(c.path, c.dir)
		c.store.dir = c.dir
	})
}

func (c *clipFeature) persist() {
	if c.path == "" {
		return
	}
	_ = clipSave(&c.store, c.path)
}

func (c *clipFeature) changed() {
	c.tick.Update(func(v int) int { return v + 1 })
}

// ---- settings.ini [General] helpers ----

func clipSetting(_ *launcher, key string) string {
	val := settingString("General", key, "")
	if len(val) >= 2 && ((val[0] == '"' && val[len(val)-1] == '"') || (val[0] == '\'' && val[len(val)-1] == '\'')) {
		val = val[1 : len(val)-1]
	}
	return val
}

func clipboardHistoryEnabled(l *launcher) bool {
	return !strings.EqualFold(clipSetting(l, "clipboardHistory"), "off")
}

// ---- feature entry points ----

func clipboardTrayItems(l *launcher) []*mygo.MenuItem {
	return []*mygo.MenuItem{{
		Label: "Clear clipboard history",
		Click: func(*mygo.MenuItem, *mygo.Window) {
			c := clipStateFor(l)
			c.ensureLoaded()
			c.store.clear()
			c.persist()
			c.changed()
		},
	}}
}

func clipboardFeatureCommands(l *launcher) []command {
	if !clipboardHistoryEnabled(l) {
		return nil
	}
	c := clipStateFor(l)
	return []command{{
		id:       "nanocast:clipboard",
		title:    "Clipboard History",
		keywords: "clipboard history clips copied paste",
		icon:     clipboardIcon,
		keepOpen: true,
		run: func() error {
			c.openScreen(l)
			return nil
		},
	}}
}

func startClipboardFeature(l *launcher) {
	c := clipStateFor(l)
	c.ensureLoaded()
	if c.started {
		return
	}
	c.started = true
	c.applyLiveSettings(l)
}

// applyLiveSettings mirrors C++ applySettings for clipboard history: the
// watcher and clipboardHotkey follow settings.ini changes without a restart.
func (c *clipFeature) applyLiveSettings(l *launcher) {
	enabled := clipboardHistoryEnabled(l)
	if enabled {
		if c.watchOff == nil {
			c.watchOff = mygo.Clipboard.OnChanged(func() { c.captureClipboard(l) })
		}
	} else if c.watchOff != nil {
		c.watchOff()
		c.watchOff = nil
	}
	if c.hotkey != "" {
		mygo.GlobalShortcut.Unregister(c.hotkey)
		c.hotkey = ""
	}
	if !enabled {
		return
	}
	hotkey := strings.TrimSpace(clipSetting(l, "clipboardHotkey"))
	if hotkey == "" {
		return
	}
	acc := hotkey
	if key, ok := parseHotkey(hotkey); ok {
		if formatted := formatHotkey(key.Mods, key.VK); formatted != "" {
			acc = formatted
		}
	}
	if err := mygo.GlobalShortcut.Register(acc, func() { c.toggleHotkey(l) }); err != nil {
		log.Printf("clipboard hotkey %q: %v", hotkey, err)
	} else {
		c.hotkey = acc
	}
}

func (c *clipFeature) openScreen(l *launcher) {
	c.ensureLoaded()
	var sc *screen
	sc = &screen{
		title:       "Clipboard",
		placeholder: "Search clipboard…",
		tick:        c.tick,
		items:       func(q string) []result { return c.items(l, q) },
		keys:        func(mods ui.Modifiers, key ui.Key) bool { return c.handleKey(l, mods, key) },
		onClose: func() {
			if c.screen == sc {
				c.screen = nil
			}
			c.clearThumbs()
		},
	}
	c.screen = sc
	l.push(sc)
}

func (c *clipFeature) toggleHotkey(l *launcher) {
	if l.panel != nil && l.panel.IsVisible() && c.screen != nil && l.topScreen() == c.screen {
		l.hide()
		return
	}
	if l.panel == nil || !l.panel.IsVisible() {
		l.show()
	} else {
		l.popAll()
	}
	c.openScreen(l)
}

func (c *clipFeature) clearThumbs() {
	clear(c.thumbs)
	c.thumbOrder = c.thumbOrder[:0]
}

func clipEntryKey(e *clipEntry) string {
	switch e.kind {
	case clipKindText:
		h := e.hash
		if h == "" && !e.onDisk {
			h = clipTextHash(e.text)
		}
		return "text:" + h + ":" + strconv.Itoa(clipEntryLength(e))
	case clipKindImage:
		return "image:" + e.hash
	default:
		var b strings.Builder
		b.WriteString("files:")
		for i, p := range e.paths {
			if i > 0 {
				b.WriteByte(0)
			}
			b.WriteString(strings.ToLower(p))
		}
		return b.String()
	}
}

func (c *clipFeature) findIndex(key string) int {
	for i := range c.store.entries {
		if clipEntryKey(&c.store.entries[i]) == key {
			return i
		}
	}
	return -1
}

func (c *clipFeature) thumbnail(hash string) *ui.Bitmap {
	if b, ok := c.thumbs[hash]; ok {
		return b
	}
	var bmp *ui.Bitmap
	if data, ok := clipReadImage(c.dir, hash); ok {
		clearData := data
		if b, err := ui.DecodeBitmapScaled(clearData, clipThumbPx); err == nil {
			bmp = b
		}
		clear(clearData)
	}
	if _, exists := c.thumbs[hash]; !exists {
		if len(c.thumbOrder) >= clipThumbMax {
			delete(c.thumbs, c.thumbOrder[0])
			c.thumbOrder = c.thumbOrder[1:]
		}
		c.thumbOrder = append(c.thumbOrder, hash)
		c.thumbs[hash] = bmp
	}
	return c.thumbs[hash]
}

func (c *clipFeature) items(l *launcher, q string) []result {
	c.ensureLoaded()
	now := l.now()
	found := clipSearch(&c.store, q, clipMaxEntries)
	out := make([]result, 0, len(found))
	for _, i := range found {
		if i < 0 || i >= len(c.store.entries) {
			continue
		}
		e := &c.store.entries[i]
		key := clipEntryKey(e)
		pinLabel := "Pin"
		if e.isPinned() {
			pinLabel = "Unpin"
		}
		clipKey := key
		res := result{
			key:      "clip:" + key,
			kind:     kindItem,
			title:    clipTitle(e),
			right:    clipSubtitle(e, now),
			action:   "Paste",
			keepOpen: true,
		}
		res.actions = []action{
			{id: "paste", label: "Paste", icon: actionOpenIcon, keys: "↵", group: 0, run: func() error {
				c.useClip(l, clipKey, false)
				return nil
			}},
			{id: "copy", label: "Copy", icon: actionCopyIcon, keys: "Ctrl ↵", group: 1, run: func() error {
				c.useClip(l, clipKey, true)
				return nil
			}},
			{id: "toggle-pin", label: pinLabel, icon: actionStarIcon, group: 2, run: func() error {
				c.togglePinKey(l, clipKey)
				return nil
			}},
			{id: "delete-entry", label: "Delete entry", icon: actionTrashIcon, group: 3, run: func() error {
				c.removeKey(l, clipKey)
				return nil
			}},
		}
		switch e.kind {
		case clipKindImage:
			if bmp := c.thumbnail(e.hash); bmp != nil {
				res.image = bmp
			} else {
				res.icon = clipImageIcon
			}
		case clipKindFiles:
			res.icon = clipFileIcon
		default:
			res.icon = clipTextIcon
		}
		res.run = func() error {
			c.useClip(l, key, false)
			return nil
		}
		out = append(out, res)
	}
	return out
}

func clipSelectedKey(l *launcher) (string, bool) {
	if l.results == nil {
		return "", false
	}
	res, _ := l.selected()
	key, ok := strings.CutPrefix(res.key, "clip:")
	return key, ok
}

func (c *clipFeature) handleKey(l *launcher, mods ui.Modifiers, key ui.Key) bool {
	if mods == ui.Ctrl {
		switch key {
		case ui.KeyEnter:
			if k, ok := clipSelectedKey(l); ok {
				c.useClip(l, k, true)
				return true
			}
			return false
		case ui.KeyP:
			if k, ok := clipSelectedKey(l); ok {
				return c.togglePinKey(l, k)
			}
			return false
		}
		for i, dk := range clipDigitKeys {
			if key != dk {
				continue
			}
			slot := (i + 9) % 10
			idx := clipNthPinned(&c.store, slot)
			if idx < 0 {
				return false
			}
			e := c.store.entries[idx]
			c.useClip(l, clipEntryKey(&e), false)
			return true
		}
	}
	if mods == ui.Ctrl|ui.Shift && key == ui.KeyDelete {
		if k, ok := clipSelectedKey(l); ok {
			return c.removeKey(l, k)
		}
		return false
	}
	return false
}

func (c *clipFeature) togglePinKey(l *launcher, key string) bool {
	i := c.findIndex(key)
	if i < 0 {
		return false
	}
	c.store.togglePin(i, l.now())
	c.persist()
	c.changed()
	return true
}

func (c *clipFeature) removeKey(l *launcher, key string) bool {
	i := c.findIndex(key)
	if i < 0 {
		return false
	}
	c.store.remove(i)
	c.persist()
	c.changed()
	return true
}

var clipPasteIntoPreviousApp = pasteIntoPreviousApp

func (c *clipFeature) useClip(l *launcher, key string, copyOnly bool) {
	i := c.findIndex(key)
	if i < 0 {
		return
	}
	entry := c.store.entries[i]
	c.store.promote(i, l.now())
	c.persist()
	c.changed()
	copied := false
	switch entry.kind {
	case clipKindText:
		if text, ok := c.store.loadText(&entry); ok {
			copied = clipSetText(text)
		}
	case clipKindFiles:
		copied = clipSetFiles(entry.paths)
	case clipKindImage:
		copied = c.clipSetImage(entry.hash)
	}
	if !copied {
		return
	}
	if copyOnly {
		if l.hide != nil {
			l.hide()
		} else {
			l.hidePanel()
		}
		return
	}
	clipPasteIntoPreviousApp(l)
}

// ---- clipboard reads/writes through MyGo ----

func clipSetText(text string) bool {
	data := transfer.New(transfer.NewItem(
		transfer.Bytes(transfer.Text, []byte(text)),
		transfer.Bytes(transfer.Format(clipInternalFormat), []byte{0}),
	))
	return mygo.Clipboard.Write(data) == nil
}

func clipSetFiles(paths []string) bool {
	fileData, err := transfer.FileData(paths...)
	if err != nil {
		return false
	}
	items := append([]transfer.Item{
		transfer.NewItem(transfer.Bytes(transfer.Format(clipInternalFormat), []byte{0})),
	}, fileData.Items()...)
	return mygo.Clipboard.Write(transfer.New(items...)) == nil
}

func (c *clipFeature) clipSetImage(hash string) bool {
	pngData, ok := clipReadImage(c.dir, hash)
	if !ok {
		return false
	}
	data := transfer.New(transfer.NewItem(
		transfer.Bytes(transfer.PNG, pngData),
		transfer.Bytes(transfer.Format(clipInternalFormat), []byte{0}),
	))
	clear(pngData)
	return mygo.Clipboard.Write(data) == nil
}

func clipHasFormat(formats []transfer.Format, name string) bool {
	for _, f := range formats {
		if strings.EqualFold(string(f), name) {
			return true
		}
	}
	return false
}

func (c *clipFeature) retryCapture(l *launcher) {
	if c.retries >= 5 {
		return
	}
	c.retries++
	time.AfterFunc(100*time.Millisecond, func() {
		mygo.RunOnMain(func() { c.captureClipboard(l) })
	})
}

// Records the clipboard's files, text or image, unless an app marked it as
// private or it is NanoCast's own write.
func (c *clipFeature) captureClipboard(l *launcher) {
	c.ensureLoaded()
	if !clipboardHistoryEnabled(l) {
		return
	}
	formats := mygo.Clipboard.Formats()
	hasFiles := clipHasFormat(formats, string(transfer.FileList))
	hasText := clipHasFormat(formats, string(transfer.Text))
	hasImage := clipHasFormat(formats, string(transfer.PNG))
	if !hasFiles && !hasText && !hasImage {
		return
	}
	// Password managers and Windows' own clipboard history agree on these.
	if clipHasFormat(formats, clipInternalFormat) ||
		clipHasFormat(formats, clipExcludeFormat) ||
		clipHasFormat(formats, clipIgnoreFormat) {
		return
	}
	hasCanInclude := clipHasFormat(formats, clipCanIncludeFormat)
	req := make([]transfer.Format, 0, 4)
	if hasFiles {
		req = append(req, transfer.FileList)
	}
	if hasText {
		req = append(req, transfer.Text)
	}
	if hasImage {
		req = append(req, transfer.PNG)
	}
	if hasCanInclude {
		req = append(req, transfer.Format(clipCanIncludeFormat))
	}
	data, err := mygo.Clipboard.Read(req...)
	if err != nil {
		if errors.Is(err, transfer.ErrFormat) {
			return
		}
		c.retryCapture(l)
		return
	}
	c.retries = 0
	if hasCanInclude {
		if b, err := data.Read(transfer.Format(clipCanIncludeFormat)); err == nil && len(b) >= 4 && binary.LittleEndian.Uint32(b) == 0 {
			return
		}
	}
	if hasFiles {
		if files, err := data.Files(); err == nil {
			if len(files) > clipMaxFiles {
				files = files[:clipMaxFiles]
			}
			paths := make([]string, 0, len(files))
			for _, p := range files {
				if p != "" {
					paths = append(paths, p)
				}
			}
			if len(paths) > 0 {
				if c.store.addFiles(paths, l.now()) {
					c.persist()
					c.changed()
				}
				return
			}
		}
	}
	var text string
	if hasText {
		if b, err := data.Read(transfer.Text); err == nil {
			text = string(b)
		}
	}
	if text != "" && !clipIsBlank(text) {
		if c.store.add(text, l.now()) {
			c.persist()
			c.changed()
		}
		return
	}
	if !hasImage {
		return
	}
	b, err := data.Read(transfer.PNG)
	if err != nil || len(b) == 0 || len(b) > clipMaxImageBytes {
		return
	}
	w, h, ok := clipPNGSize(b)
	if !ok {
		return
	}
	hash := clipHashBytes(b)
	if hash == "" || !clipWriteImage(c.dir, hash, b) {
		return
	}
	if c.store.addImage(hash, w, h, uint32(len(b)), l.now()) {
		c.persist()
		c.changed()
	} else {
		clipDeleteImage(c.dir, hash)
	}
}
