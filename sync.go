package main

// Sync through a synced folder (OneDrive, Dropbox, ...): each machine writes
// its own <folder>\NanoCast\<machine-id>.tinycast and pulls peers' files,
// merging synced slices last-writer-wins with 90-day deletion tombstones.
// Port of the C++ reference sync.h.

import (
	"crypto/rand"
	"encoding/hex"
	"os"
	"path/filepath"
	"sort"
	"strings"
)

const (
	syncDebounceSeconds  = 60
	syncTombstoneDays    = 90
	syncTombstoneSeconds = syncTombstoneDays * 86400
	syncSubfolder        = "NanoCast"
	syncIdentityFile     = "sync-device.json"
	syncStateFile        = "sync-state.json"
	syncTombstonesEntry  = "sync-tombstones.json"
	syncFallbackPoll     = 10 * 60 // seconds
)

func syncFold(s string) string { return strings.ToLower(s) }

func syncValidMachineID(id string) bool {
	if id == "" || len(id) > 64 {
		return false
	}
	for i := 0; i < len(id); i++ {
		c := id[i]
		if !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-' || c == '_') {
			return false
		}
	}
	return true
}

func syncRandomID() string {
	b := make([]byte, 16)
	if _, err := rand.Read(b); err != nil {
		// Fallback not expected to run on Windows; keep a deterministic nonzero id.
		for i := range b {
			b[i] = byte(i*37 + 11)
		}
	}
	return hex.EncodeToString(b)
}

func syncComputerName() string {
	name, err := os.Hostname()
	if err == nil && name != "" {
		return name
	}
	return "This PC"
}

type syncIdentity struct {
	id   string
	name string
}

func syncIdentityPath(dataDir string) string { return filepath.Join(dataDir, syncIdentityFile) }

func syncLoadIdentity(dataDir string) (syncIdentity, bool) {
	bytes, ok := bkReadFile(syncIdentityPath(dataDir), 64<<10)
	if !ok {
		return syncIdentity{}, false
	}
	json, ok := bkParseJSON(bytes)
	if !ok || json.kind != bkJSONObject {
		return syncIdentity{}, false
	}
	id, ok := bkJSONWide(&json, "id")
	if !ok || !syncValidMachineID(id) {
		return syncIdentity{}, false
	}
	out := syncIdentity{id: id}
	if name, ok := bkJSONWide(&json, "name"); ok && name != "" {
		out.name = name
	} else {
		out.name = syncComputerName()
	}
	return out, true
}

func syncSaveIdentity(dataDir string, id syncIdentity) bool {
	j := bkJSONObjV()
	j.set("id", bkJSONStr(id.id))
	j.set("name", bkJSONStr(id.name))
	return bkWriteTextAtomic(syncIdentityPath(dataDir), bkDumpJSON(j, true), false)
}

func syncLoadOrCreateIdentity(dataDir string) syncIdentity {
	if id, ok := syncLoadIdentity(dataDir); ok {
		return id
	}
	id := syncIdentity{id: syncRandomID(), name: syncComputerName()}
	syncSaveIdentity(dataDir, id)
	return id
}

type syncPeerState struct {
	hash     string
	mtime    int64
	name     string
	lastSeen float64
}

type syncTombstone struct {
	at float64
	by string
}

func syncTombstoneNewer(a, b syncTombstone) bool {
	if a.at != b.at {
		return a.at > b.at
	}
	return a.by > b.by
}

func syncTombstoneBeats(t syncTombstone, itemTime float64, itemBy string) bool {
	if t.at != itemTime {
		return t.at > itemTime
	}
	return t.by > itemBy
}

type syncState struct {
	lastPushHash string
	lastPushAt   float64
	lastPullAt   float64
	lastError    string
	peers        map[string]syncPeerState
	tombstones   map[string]syncTombstone
	known        map[string]bool
}

func syncStatePath(dataDir string) string { return filepath.Join(dataDir, syncStateFile) }

func syncParseState(text string) (syncState, bool) {
	json, ok := bkParseJSON([]byte(text))
	if !ok || json.kind != bkJSONObject {
		return syncState{}, false
	}
	s := syncState{
		peers:      map[string]syncPeerState{},
		tombstones: map[string]syncTombstone{},
		known:      map[string]bool{},
	}
	if v := json.get("lastPushHash"); v != nil && v.kind == bkJSONString {
		s.lastPushHash = v.str
	}
	if v := json.get("lastPushAt"); v != nil && v.kind == bkJSONNumber {
		s.lastPushAt = v.num
	}
	if v := json.get("lastPullAt"); v != nil && v.kind == bkJSONNumber {
		s.lastPullAt = v.num
	}
	if e, ok := bkJSONWide(&json, "lastError"); ok {
		s.lastError = e
	}
	if peers := json.get("peers"); peers != nil && peers.kind == bkJSONObject {
		for _, key := range bkSortedKeys(peers.obj) {
			value := peers.obj[key]
			if value.kind != bkJSONObject {
				continue
			}
			var p syncPeerState
			if h := value.get("hash"); h != nil && h.kind == bkJSONString {
				p.hash = h.str
			}
			if m := value.get("mtime"); m != nil && m.kind == bkJSONNumber {
				p.mtime = m.i()
			}
			if n, ok := bkJSONWide(&value, "name"); ok {
				p.name = n
			}
			if st := value.get("lastSeen"); st != nil && st.kind == bkJSONNumber {
				p.lastSeen = st.num
			}
			s.peers[key] = p
		}
	}
	if tombs := json.get("tombstones"); tombs != nil && tombs.kind == bkJSONObject {
		for _, key := range bkSortedKeys(tombs.obj) {
			value := tombs.obj[key]
			if value.kind != bkJSONObject {
				continue
			}
			var t syncTombstone
			if a := value.get("at"); a != nil && a.kind == bkJSONNumber {
				t.at = a.num
			}
			if by, ok := bkJSONWide(&value, "by"); ok {
				t.by = by
			}
			if t.at > 0 && key != "" {
				s.tombstones[key] = t
			}
		}
	}
	if known := json.get("known"); known != nil && known.kind == bkJSONArray {
		for _, item := range known.arr {
			if item.kind == bkJSONString && item.str != "" {
				s.known[item.str] = true
			}
		}
	}
	return s, true
}

func syncSaveState(dataDir string, state *syncState) bool {
	j := bkJSONObjV()
	j.set("lastPushHash", bkJSONStr(state.lastPushHash))
	j.set("lastPushAt", bkJSONIntV(int64(state.lastPushAt)))
	j.set("lastPullAt", bkJSONIntV(int64(state.lastPullAt)))
	j.set("lastError", bkJSONStr(state.lastError))
	peers := bkJSONObjV()
	peerKeys := make([]string, 0, len(state.peers))
	for id := range state.peers {
		peerKeys = append(peerKeys, id)
	}
	sort.Strings(peerKeys)
	for _, id := range peerKeys {
		p := state.peers[id]
		o := bkJSONObjV()
		o.set("hash", bkJSONStr(p.hash))
		o.set("mtime", bkJSONIntV(p.mtime))
		o.set("name", bkJSONStr(p.name))
		o.set("lastSeen", bkJSONIntV(int64(p.lastSeen)))
		peers.set(id, o)
	}
	j.set("peers", peers)
	tombs := bkJSONObjV()
	tombKeys := make([]string, 0, len(state.tombstones))
	for k := range state.tombstones {
		tombKeys = append(tombKeys, k)
	}
	sort.Strings(tombKeys)
	for _, key := range tombKeys {
		t := state.tombstones[key]
		o := bkJSONObjV()
		o.set("at", bkJSONIntV(int64(t.at)))
		o.set("by", bkJSONStr(t.by))
		tombs.set(key, o)
	}
	j.set("tombstones", tombs)
	known := bkJSON{kind: bkJSONArray}
	knownKeys := make([]string, 0, len(state.known))
	for k := range state.known {
		knownKeys = append(knownKeys, k)
	}
	sort.Strings(knownKeys)
	for _, key := range knownKeys {
		known.arr = append(known.arr, bkJSONStr(key))
	}
	j.set("known", known)
	return bkWriteTextAtomic(syncStatePath(dataDir), bkDumpJSON(j, true), false)
}

func syncLoadState(dataDir string, out *syncState) bool {
	bytes, ok := bkReadFile(syncStatePath(dataDir), 4<<20)
	if !ok {
		return false
	}
	parsed, ok := syncParseState(bkDecodeText(bytes))
	if !ok {
		return false
	}
	*out = parsed
	return true
}

type syncDebouncer struct {
	pending bool
	dueAt   float64
}

func (d *syncDebouncer) note(now float64) {
	d.pending = true
	d.dueAt = now + syncDebounceSeconds
}

func (d *syncDebouncer) due(now float64) bool { return d.pending && now >= d.dueAt }
func (d *syncDebouncer) clear()               { d.pending = false }

type syncFileSig struct {
	mtime int64
	size  int64
}

type syncLocalState struct {
	files map[string]syncFileSig
}

func syncFileSigOf(path string) syncFileSig {
	info, err := os.Stat(path)
	if err != nil || info.IsDir() {
		return syncFileSig{}
	}
	return syncFileSig{mtime: info.ModTime().UnixNano(), size: info.Size()}
}

func syncFileMtimeSeconds(path string) int64 {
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

func syncScanLocal(dataDir string) syncLocalState {
	state := syncLocalState{files: map[string]syncFileSig{}}
	for _, name := range []string{"settings.ini", "snippets.ini", "clipboard.bin"} {
		state.files[name] = syncFileSigOf(filepath.Join(dataDir, name))
	}
	notesDir := filepath.Join(dataDir, "notes")
	for _, name := range bkListDirectoryFiles(notesDir, "*.md") {
		state.files["notes\\"+name] = syncFileSigOf(filepath.Join(notesDir, name))
	}
	return state
}

func syncLocalStatesEqual(a, b syncLocalState) bool {
	if len(a.files) != len(b.files) {
		return false
	}
	for k, v := range a.files {
		if b.files[k] != v {
			return false
		}
	}
	return true
}

func syncOwnFilePath(folder, machineID string) string {
	return filepath.Join(folder, syncSubfolder, machineID+".tinycast")
}

func syncGeneralKey(name string) string    { return "general:" + name }
func syncHotkeyKey(target string) string   { return "hotkey:" + syncFold(target) }
func syncAliasKey(name string) string      { return "alias:" + syncFold(name) }
func syncFavoriteKey(target string) string { return "favorite:" + syncFold(target) }
func syncQuicklinkKey(name string) string  { return "quicklink:" + syncFold(name) }
func syncSnippetKey(name string) string    { return "snippet:" + syncFold(name) }
func syncNoteKey(name string) string       { return "note:" + syncFold(name) }

func syncClipKeyMaterial(material string) string {
	return "clip:" + bkHashBytes([]byte(material))
}

func syncClipKeyEntry(e *bkClipEntry) string {
	var material string
	if e.kind == bkClipText {
		material = "text\n" + e.text
	} else if e.kind == bkClipFiles {
		material = "files\n"
		for _, path := range e.paths {
			material += path + "\n"
		}
	} else {
		material = "image\n" + e.hash
	}
	return syncClipKeyMaterial(material)
}

func syncClipKeyHistory(h *bkClipHistory, e *bkClipEntry) string {
	if e.kind == bkClipText {
		text, ok := h.loadText(e)
		if !ok {
			return ""
		}
		return syncClipKeyMaterial("text\n" + text)
	}
	return syncClipKeyEntry(e)
}

func syncItemTimes(local *bkModel, dataDir string) map[string]float64 {
	times := map[string]float64{}
	settingsTime := float64(syncFileMtimeSeconds(filepath.Join(dataDir, "settings.ini")))
	snippetsTime := float64(syncFileMtimeSeconds(filepath.Join(dataDir, "snippets.ini")))
	if local.hotkey != "" {
		times[syncGeneralKey("hotkey")] = settingsTime
	}
	if local.clipboardHotkey != "" {
		times[syncGeneralKey("clipboardHotkey")] = settingsTime
	}
	for _, hk := range local.hotkeys {
		times[syncHotkeyKey(hk[1])] = settingsTime
	}
	for _, a := range local.aliases {
		times[syncAliasKey(a.name)] = settingsTime
	}
	for _, fav := range local.favorites {
		times[syncFavoriteKey(fav)] = settingsTime
	}
	for _, q := range local.quicklinks {
		times[syncQuicklinkKey(q[0])] = settingsTime
	}
	for _, snippet := range local.snippets {
		times[syncSnippetKey(snippet.name)] = snippetsTime
	}
	for _, note := range local.notes {
		t := settingsTime
		if note.mtime > 0 {
			t = float64(note.mtime)
		}
		times[syncNoteKey(note.name)] = t
	}
	for i := range local.clips.entries {
		e := &local.clips.entries[i]
		if e.isPinned() {
			times[syncClipKeyHistory(&local.clips, e)] = e.pinnedAt
		}
	}
	return times
}

func syncPruneTombstones(tombstones map[string]syncTombstone, now float64) {
	for key, t := range tombstones {
		if now-t.at > syncTombstoneSeconds {
			delete(tombstones, key)
		}
	}
}

func syncSetKnown(state *syncState, times map[string]float64) {
	state.known = map[string]bool{}
	for key := range times {
		state.known[key] = true
	}
}

func syncEnsureStateMaps(state *syncState) {
	if state.peers == nil {
		state.peers = map[string]syncPeerState{}
	}
	if state.tombstones == nil {
		state.tombstones = map[string]syncTombstone{}
	}
	if state.known == nil {
		state.known = map[string]bool{}
	}
}

func syncDetectLocalDeletions(local *bkModel, dataDir string, now float64, identity syncIdentity, state *syncState) {
	syncEnsureStateMaps(state)
	syncPruneTombstones(state.tombstones, now)
	times := syncItemTimes(local, dataDir)
	for key := range state.known {
		if _, ok := times[key]; ok {
			continue
		}
		t := syncTombstone{at: now, by: identity.id}
		if existing, ok := state.tombstones[key]; !ok || syncTombstoneNewer(t, existing) {
			state.tombstones[key] = t
		}
	}
	for key, time := range times {
		if existing, ok := state.tombstones[key]; ok && !syncTombstoneBeats(existing, time, identity.id) {
			delete(state.tombstones, key)
		}
	}
	syncSetKnown(state, times)
}

func syncManifestDevice(bundle bkBundle) string {
	f, ok := bundle["manifest.json"]
	if !ok {
		return ""
	}
	json, ok := bkParseJSON([]byte(f.data))
	if !ok || json.kind != bkJSONObject {
		return ""
	}
	device, _ := bkJSONWide(&json, "device")
	return device
}

type syncPushResult struct {
	ok      bool
	written bool
	hash    string
	err     string
}

func syncPush(dataDir, folder, version string, now float64, identity syncIdentity, state *syncState, out *syncPushResult) bool {
	*out = syncPushResult{}
	if folder == "" || !syncValidMachineID(identity.id) {
		out.err = "Sync folder isn't set."
		return false
	}
	var model bkModel
	var errText string
	if !bkGatherFromDisk(dataDir, now, false, &model, &errText) {
		out.err = errText
		return false
	}
	// Excluded: custom commands, ranking, clipboard history; only pinned clips travel.
	kept := model.clips.entries[:0]
	for i := range model.clips.entries {
		if model.clips.entries[i].isPinned() {
			kept = append(kept, model.clips.entries[i])
		}
	}
	model.clips.entries = kept
	model.images = nil
	for i := range model.clips.entries {
		e := &model.clips.entries[i]
		if e.kind == bkClipImage {
			if png, ok := bkClipReadImage(filepath.Join(dataDir, "clips"), e.hash); ok {
				if model.images == nil {
					model.images = map[string][]byte{}
				}
				model.images[e.hash] = png
			}
		}
	}
	model.commands = nil
	model.ranking = nil
	model.clipboardHistory = true
	syncDetectLocalDeletions(&model, dataDir, now, identity, state)
	bundle := bkBundle{}
	var summary bkExportSummary
	if !bkBuildBundle(&model, version, now, bundle, &summary) {
		out.err = "Couldn't build the sync file."
		return false
	}
	if it, ok := bundle["manifest.json"]; ok {
		if json, ok := bkParseJSON([]byte(it.data)); ok && json.kind == bkJSONObject {
			json.set("device", bkJSONStr(identity.name))
			it.data = bkDumpJSON(json, true) + "\n"
			bundle["manifest.json"] = it
		}
	}
	if len(state.tombstones) > 0 {
		j := bkJSONObjV()
		j.set("version", bkJSONIntV(1))
		tombs := bkJSONObjV()
		keys := make([]string, 0, len(state.tombstones))
		for k := range state.tombstones {
			keys = append(keys, k)
		}
		sort.Strings(keys)
		for _, key := range keys {
			t := state.tombstones[key]
			o := bkJSONObjV()
			o.set("at", bkJSONIntV(int64(t.at)))
			o.set("by", bkJSONStr(t.by))
			tombs.set(key, o)
		}
		j.set("tombstones", tombs)
		bundle[syncTombstonesEntry] = bkBundleFile{data: bkDumpJSON(j, true) + "\n"}
	}
	var bytes []byte
	if ok, _ := bkPackArchive(bundle, &bytes); !ok {
		out.err = "Couldn't write the sync file."
		return false
	}
	hash := bkHashBytes(bytes)
	out.hash = hash
	dir := filepath.Join(folder, syncSubfolder)
	if !bkEnsureDir(dir) {
		out.err = "Couldn't create the sync folder."
		return false
	}
	path := syncOwnFilePath(folder, identity.id)
	if state.lastPushHash == hash && bkFileExists(path) {
		state.lastPushAt = now
	} else if !bkWriteBytesAtomic(path, bytes) {
		out.err = "Couldn't write the sync file."
		return false
	} else {
		out.written = true
		state.lastPushHash = hash
		state.lastPushAt = now
	}
	out.ok = true
	state.lastError = ""
	syncSaveState(dataDir, state)
	return true
}

type syncMergePlan struct {
	patch               bkPatch
	replaceSnippets     []bkSnippet
	updateNotes         []bkNoteFile
	deleteNotes         []string
	deleteSnippets      []string
	removeHotkeyTargets []string
	deleteClipKeys      []string
	upsertClips         []bkClipImport
	changes             int
}

func syncPeerWins(peerTime float64, peerID string, localTime float64, localID string) bool {
	if peerTime != localTime {
		return peerTime > localTime
	}
	return peerID > localID
}

func syncPlanMerge(local *bkModel, peer *bkPreparedRestore, dataDir string, peerTime float64,
	localID, peerID string, tombstones map[string]syncTombstone, plan *syncMergePlan) {
	incoming := &peer.patch
	localSettingsTime := float64(syncFileMtimeSeconds(filepath.Join(dataDir, "settings.ini")))
	localSnippetsTime := float64(syncFileMtimeSeconds(filepath.Join(dataDir, "snippets.ini")))

	incomingAllowed := func(key string, time float64) bool {
		if t, ok := tombstones[key]; ok {
			if syncTombstoneBeats(t, time, peerID) {
				return false
			}
			delete(tombstones, key)
		}
		return true
	}
	localDeleted := func(key string, time float64) bool {
		if t, ok := tombstones[key]; ok {
			if syncTombstoneBeats(t, time, localID) {
				return true
			}
			delete(tombstones, key)
		}
		return false
	}

	effectiveHotkey, effectiveClipHotkey := local.hotkey, local.clipboardHotkey
	hotkeyChanged, clipHotkeyChanged := false, false
	applyGeneralDeletion := func(name string, effective *string, changed *bool) {
		if *effective == "" {
			return
		}
		if localDeleted(syncGeneralKey(name), localSettingsTime) {
			*effective = ""
			*changed = true
			plan.changes++
		}
	}
	applyGeneralDeletion("hotkey", &effectiveHotkey, &hotkeyChanged)
	applyGeneralDeletion("clipboardHotkey", &effectiveClipHotkey, &clipHotkeyChanged)
	mergeGeneral := func(value *string, name string, effective *string, changed *bool) {
		if value == nil || *value == *effective {
			return
		}
		if !incomingAllowed(syncGeneralKey(name), peerTime) {
			return
		}
		if *effective == "" || syncPeerWins(peerTime, peerID, localSettingsTime, localID) {
			*effective = *value
			*changed = true
			plan.changes++
		}
	}
	mergeGeneral(incoming.hotkey, "hotkey", &effectiveHotkey, &hotkeyChanged)
	mergeGeneral(incoming.clipboardHotkey, "clipboardHotkey", &effectiveClipHotkey, &clipHotkeyChanged)
	if hotkeyChanged {
		v := effectiveHotkey
		plan.patch.hotkey = &v
	}
	if clipHotkeyChanged {
		v := effectiveClipHotkey
		plan.patch.clipboardHotkey = &v
	}

	// Hotkeys
	{
		type binding struct{ key, target string }
		byTarget := map[string]binding{}
		removedTargets := map[string]bool{}
		for _, hk := range local.hotkeys {
			tf := syncFold(hk[1])
			if localDeleted(syncHotkeyKey(hk[1]), localSettingsTime) {
				removedTargets[tf] = true
				plan.changes++
			} else {
				byTarget[tf] = binding{hk[0], hk[1]}
			}
		}
		var apply [][2]string
		if incoming.hotkeyLines != nil {
			for _, line := range *incoming.hotkeyLines {
				bindingText, target := line[0], line[1]
				tf := syncFold(target)
				existing, exists := byTarget[tf]
				if !incomingAllowed(syncHotkeyKey(target), peerTime) {
					continue
				}
				if !exists {
					apply = append(apply, [2]string{bindingText, target})
					byTarget[tf] = binding{bindingText, target}
					delete(removedTargets, tf)
					plan.changes++
				} else if existing.key != bindingText && syncPeerWins(peerTime, peerID, localSettingsTime, localID) {
					apply = append(apply, [2]string{bindingText, target})
					byTarget[tf] = binding{bindingText, target}
					delete(removedTargets, tf)
					plan.changes++
				}
			}
		}
		if len(apply) > 0 {
			lines := apply
			plan.patch.hotkeyLines = &lines
		}
		keys := make([]string, 0, len(removedTargets))
		for tf := range removedTargets {
			keys = append(keys, tf)
		}
		sort.Strings(keys)
		plan.removeHotkeyTargets = append(plan.removeHotkeyTargets, keys...)
	}

	// Aliases
	{
		var merged []bkAlias
		changed := false
		for _, a := range local.aliases {
			if localDeleted(syncAliasKey(a.name), localSettingsTime) {
				changed = true
				plan.changes++
				continue
			}
			merged = append(merged, a)
		}
		byName := map[string]int{}
		for i := range merged {
			byName[syncFold(merged[i].name)] = i
		}
		if incoming.aliases != nil {
			for _, a := range *incoming.aliases {
				nameKey := syncFold(a.name)
				if idx, exists := byName[nameKey]; !exists {
					if !incomingAllowed(syncAliasKey(a.name), peerTime) {
						continue
					}
					byName[nameKey] = len(merged)
					merged = append(merged, a)
					changed = true
					plan.changes++
				} else if merged[idx].target != a.target {
					if incomingAllowed(syncAliasKey(a.name), peerTime) &&
						syncPeerWins(peerTime, peerID, localSettingsTime, localID) {
						merged[idx].target = a.target
						changed = true
						plan.changes++
					}
				}
			}
		}
		if changed {
			m := merged
			plan.patch.aliases = &m
		}
	}

	// Favorites
	{
		var merged []string
		changed := false
		for _, fav := range local.favorites {
			if localDeleted(syncFavoriteKey(fav), localSettingsTime) {
				changed = true
				plan.changes++
				continue
			}
			merged = append(merged, fav)
		}
		if incoming.favorites != nil {
			var candidate []string
			for _, fav := range *incoming.favorites {
				if !incomingAllowed(syncFavoriteKey(fav), peerTime) {
					continue
				}
				found := false
				for _, c := range candidate {
					if c == fav {
						found = true
						break
					}
				}
				if !found {
					candidate = append(candidate, fav)
				}
			}
			same := len(candidate) == len(merged)
			if same {
				for i := range candidate {
					if candidate[i] != merged[i] {
						same = false
						break
					}
				}
			}
			if !same && (len(merged) == 0 || syncPeerWins(peerTime, peerID, localSettingsTime, localID)) {
				merged = candidate
				changed = true
				plan.changes++
			}
		}
		if changed {
			m := merged
			plan.patch.favorites = &m
		}
	}

	// Quicklinks
	{
		var merged [][2]string
		changed := false
		for _, q := range local.quicklinks {
			if localDeleted(syncQuicklinkKey(q[0]), localSettingsTime) {
				changed = true
				plan.changes++
				continue
			}
			merged = append(merged, q)
		}
		byName := map[string]int{}
		for i := range merged {
			byName[syncFold(merged[i][0])] = i
		}
		if incoming.quicklinks != nil {
			for _, q := range *incoming.quicklinks {
				nameKey := syncFold(q[0])
				if idx, exists := byName[nameKey]; !exists {
					if !incomingAllowed(syncQuicklinkKey(q[0]), peerTime) {
						continue
					}
					byName[nameKey] = len(merged)
					merged = append(merged, q)
					changed = true
					plan.changes++
				} else if merged[idx][1] != q[1] {
					if incomingAllowed(syncQuicklinkKey(q[0]), peerTime) &&
						syncPeerWins(peerTime, peerID, localSettingsTime, localID) {
						merged[idx][1] = q[1]
						changed = true
						plan.changes++
					}
				}
			}
		}
		if changed {
			m := merged
			plan.patch.quicklinks = &m
		}
	}

	// Snippets
	{
		var effective []bkSnippet
		for _, snippet := range local.snippets {
			if localDeleted(syncSnippetKey(snippet.name), localSnippetsTime) {
				plan.deleteSnippets = append(plan.deleteSnippets, snippet.name)
				plan.changes++
				continue
			}
			effective = append(effective, snippet)
		}
		localByName := map[string]int{}
		for i := range effective {
			localByName[syncFold(effective[i].name)] = i
		}
		placed := map[string]bool{}
		for _, snippet := range incoming.snippets {
			key := syncFold(snippet.name)
			if placed[key] {
				continue
			}
			if idx, exists := localByName[key]; !exists {
				if !incomingAllowed(syncSnippetKey(snippet.name), peerTime) {
					continue
				}
				kept := plan.deleteSnippets[:0]
				for _, name := range plan.deleteSnippets {
					if syncFold(name) != key {
						kept = append(kept, name)
					}
				}
				plan.deleteSnippets = kept
				plan.patch.snippets = append(plan.patch.snippets, snippet)
				placed[key] = true
				plan.changes++
				continue
			} else {
				current := effective[idx]
				if current.keyword == snippet.keyword && current.text == snippet.text {
					continue
				}
				if !incomingAllowed(syncSnippetKey(snippet.name), peerTime) {
					continue
				}
				if syncPeerWins(peerTime, peerID, localSnippetsTime, localID) {
					plan.replaceSnippets = append(plan.replaceSnippets, snippet)
					placed[key] = true
					plan.changes++
				}
			}
		}
	}

	// Notes
	{
		var effective []bkNoteFile
		for _, note := range local.notes {
			noteTime := localSettingsTime
			if note.mtime > 0 {
				noteTime = float64(note.mtime)
			}
			if localDeleted(syncNoteKey(note.name), noteTime) {
				plan.deleteNotes = append(plan.deleteNotes, note.name)
				plan.changes++
				continue
			}
			effective = append(effective, note)
		}
		localByName := map[string]int{}
		for i := range effective {
			localByName[syncFold(effective[i].name)] = i
		}
		for _, note := range incoming.notes {
			key := syncFold(note.name)
			idx, exists := localByName[key]
			peerNoteTime := peerTime
			if note.mtime > 0 {
				peerNoteTime = float64(note.mtime)
			}
			if !exists {
				if !incomingAllowed(syncNoteKey(note.name), peerNoteTime) {
					continue
				}
				kept := plan.deleteNotes[:0]
				for _, name := range plan.deleteNotes {
					if syncFold(name) != key {
						kept = append(kept, name)
					}
				}
				plan.deleteNotes = kept
				plan.patch.notes = append(plan.patch.notes, note)
				plan.changes++
				continue
			}
			current := effective[idx]
			if current.data == note.data {
				continue
			}
			localNoteTime := localSettingsTime
			if current.mtime > 0 {
				localNoteTime = float64(current.mtime)
			}
			if !incomingAllowed(syncNoteKey(note.name), peerNoteTime) {
				continue
			}
			if syncPeerWins(peerNoteTime, peerID, localNoteTime, localID) {
				plan.updateNotes = append(plan.updateNotes, note)
				plan.changes++
			}
		}
	}

	// Pinned clipboard entries
	{
		for i := range local.clips.entries {
			e := &local.clips.entries[i]
			if !e.isPinned() {
				continue
			}
			key := syncClipKeyHistory(&local.clips, e)
			if localDeleted(key, e.pinnedAt) {
				plan.deleteClipKeys = append(plan.deleteClipKeys, key)
				plan.changes++
			}
		}
		placed := map[string]bool{}
		for i := range incoming.clips {
			imp := &incoming.clips[i]
			if imp.entry.pinnedAt <= 0 {
				continue
			}
			key := syncClipKeyEntry(&imp.entry)
			if placed[key] {
				continue
			}
			if !incomingAllowed(key, imp.entry.pinnedAt) {
				continue
			}
			localNewer := false
			for j := range local.clips.entries {
				e := &local.clips.entries[j]
				if !e.isPinned() || syncClipKeyHistory(&local.clips, e) != key {
					continue
				}
				if !syncPeerWins(imp.entry.pinnedAt, peerID, e.pinnedAt, localID) {
					localNewer = true
				}
				break
			}
			if localNewer {
				continue
			}
			kept := plan.deleteClipKeys[:0]
			for _, k := range plan.deleteClipKeys {
				if k != key {
					kept = append(kept, k)
				}
			}
			plan.deleteClipKeys = kept
			plan.upsertClips = append(plan.upsertClips, *imp)
			placed[key] = true
			plan.changes++
		}
	}
}

func syncSplitBodyLines(text string) []string {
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
	lines = append(lines, text[start:])
	if len(lines) > 0 && lines[len(lines)-1] == "" {
		lines = lines[:len(lines)-1]
	}
	return lines
}

func syncReplaceSnippetSection(snippetsPath string, snippet bkSnippet) bool {
	var text string
	if bkFileExists(snippetsPath) {
		bytes, ok := bkReadFile(snippetsPath, 4<<20)
		if !ok {
			return false
		}
		text = bkDecodeText(bytes)
	}
	lines := bkSplitIniLines(text)
	header := "[" + snippet.name + "]"
	replacement := []string{header}
	if snippet.keyword != "" {
		replacement = append(replacement, "keyword="+snippet.keyword)
	}
	replacement = append(replacement, "---")
	replacement = append(replacement, syncSplitBodyLines(snippet.text)...)
	replacement = append(replacement, "===")
	start := -1
	for i := range lines {
		if strings.EqualFold(bkTrim(lines[i]), header) {
			start = i
			break
		}
	}
	if start < 0 {
		if len(lines) > 0 && bkTrim(lines[len(lines)-1]) != "" {
			lines = append(lines, "")
		}
		lines = append(lines, replacement...)
	} else {
		end := start + 1
		closed := false
		for ; end < len(lines); end++ {
			t := bkTrim(lines[end])
			if t == "===" {
				end++
				closed = true
				break
			}
			if t != "" && t[0] == '[' && t[len(t)-1] == ']' {
				break
			}
		}
		if !closed && end > len(lines) {
			end = len(lines)
		}
		if end > len(lines) {
			end = len(lines)
		}
		newLines := make([]string, 0, len(lines)-(end-start)+len(replacement))
		newLines = append(newLines, lines[:start]...)
		newLines = append(newLines, replacement...)
		newLines = append(newLines, lines[end:]...)
		lines = newLines
	}
	return bkWriteTextAtomic(snippetsPath, bkJoinIniLines(lines), false)
}

func syncRemoveSnippetSection(snippetsPath, name string) bool {
	if !bkFileExists(snippetsPath) {
		return true
	}
	bytes, ok := bkReadFile(snippetsPath, 4<<20)
	if !ok {
		return false
	}
	text := bkDecodeText(bytes)
	lines := bkSplitIniLines(text)
	header := "[" + name + "]"
	start := -1
	for i := range lines {
		if strings.EqualFold(bkTrim(lines[i]), header) {
			start = i
			break
		}
	}
	if start < 0 {
		return true
	}
	end := start + 1
	for ; end < len(lines); end++ {
		t := bkTrim(lines[end])
		if t == "===" {
			end++
			break
		}
		if t != "" && t[0] == '[' && t[len(t)-1] == ']' {
			break
		}
	}
	if end > len(lines) {
		end = len(lines)
	}
	lines = append(lines[:start], lines[end:]...)
	return bkWriteTextAtomic(snippetsPath, bkJoinIniLines(lines), false)
}

func syncRemoveHotkeyTargets(settingsPath string, targets []string) bool {
	if len(targets) == 0 || !bkFileExists(settingsPath) {
		return true
	}
	bytes, ok := bkReadFile(settingsPath, 16<<20)
	if !ok {
		return false
	}
	lines := bkSplitIniLines(bkDecodeText(bytes))
	drop := map[string]bool{}
	for _, t := range targets {
		drop[t] = true
	}
	var kept []string
	inHotkeys := false
	for _, line := range lines {
		if section, ok := bkIniSectionHeader(line); ok {
			inHotkeys = strings.EqualFold(section, "Hotkeys")
			kept = append(kept, line)
			continue
		}
		if inHotkeys {
			if _, value, ok := bkIniKeyValue(line); ok && drop[syncFold(value)] {
				continue
			}
		}
		kept = append(kept, line)
	}
	return bkWriteTextAtomic(settingsPath, bkJoinIniLines(kept), true)
}

func syncApplyClipChanges(dataDir string, plan *syncMergePlan, errText *string) bool {
	if len(plan.deleteClipKeys) == 0 && len(plan.upsertClips) == 0 {
		return true
	}
	clipsPath := filepath.Join(dataDir, "clipboard.bin")
	clipsDir := filepath.Join(dataDir, "clips")
	history := &bkClipHistory{dir: clipsDir}
	if bkFileExists(clipsPath) {
		history = bkClipLoad(clipsPath, clipsDir)
	}
	if len(plan.deleteClipKeys) > 0 {
		drop := map[string]bool{}
		for _, k := range plan.deleteClipKeys {
			drop[k] = true
		}
		for i := len(history.entries) - 1; i >= 0; i-- {
			if drop[syncClipKeyHistory(history, &history.entries[i])] {
				history.eraseAt(i)
			}
		}
	}
	for i := range plan.upsertClips {
		imp := &plan.upsertClips[i]
		if imp.entry.kind == bkClipImage && len(imp.png) > 0 {
			if !bkClipWriteImage(clipsDir, imp.entry.hash, imp.png) {
				*errText = "Couldn't write synced clipboard images."
				return false
			}
		}
		key := syncClipKeyEntry(&imp.entry)
		found := false
		for j := range history.entries {
			e := &history.entries[j]
			if syncClipKeyHistory(history, e) != key {
				continue
			}
			e.pinnedAt = imp.entry.pinnedAt
			if e.kind == bkClipImage {
				e.width = imp.entry.width
				e.height = imp.entry.height
				e.bytes = imp.entry.bytes
			}
			found = true
			break
		}
		if !found {
			entry := imp.entry
			if !history.externalizeText(&entry) {
				*errText = "Couldn't write synced clipboard text."
				return false
			}
			history.entries = append([]bkClipEntry{entry}, history.entries...)
		}
	}
	if !bkClipSave(history, clipsPath) {
		*errText = "Couldn't save synced clipboard pins."
		return false
	}
	return true
}

func syncWriteNoteUpdate(dataDir string, note bkNoteFile, errText *string) bool {
	if !bkSafeWindowsFileName(note.name) {
		return true
	}
	notesDir := filepath.Join(dataDir, "notes")
	_ = bkEnsureDir(notesDir)
	path := filepath.Join(notesDir, note.name)
	if !bkWriteBytesAtomic(path, []byte(note.data)) {
		*errText = "Couldn't write synced notes."
		return false
	}
	bkSetFileMtime(path, note.mtime)
	return true
}

func syncApplyPlan(dataDir string, plan *syncMergePlan, now float64, summary *bkImportSummary, backupDir *string, errText *string) bool {
	apply := bkPreparedRestore{patch: plan.patch}
	if !bkApplyRestoreDisk(dataDir, &apply, summary, now, backupDir, errText) {
		return false
	}
	for _, note := range plan.updateNotes {
		if !syncWriteNoteUpdate(dataDir, note, errText) {
			return false
		}
	}
	notesDir := filepath.Join(dataDir, "notes")
	for _, name := range plan.deleteNotes {
		if !bkSafeWindowsFileName(name) {
			continue
		}
		if err := os.Remove(filepath.Join(notesDir, name)); err != nil && !os.IsNotExist(err) {
			*errText = "Couldn't delete synced notes."
			return false
		}
	}
	snippetsPath := filepath.Join(dataDir, "snippets.ini")
	for _, name := range plan.deleteSnippets {
		if !syncRemoveSnippetSection(snippetsPath, name) {
			*errText = "Couldn't write synced snippets."
			return false
		}
	}
	for _, snippet := range plan.replaceSnippets {
		if !syncReplaceSnippetSection(snippetsPath, snippet) {
			*errText = "Couldn't write synced snippets."
			return false
		}
	}
	if !syncRemoveHotkeyTargets(filepath.Join(dataDir, "settings.ini"), plan.removeHotkeyTargets) {
		*errText = "Couldn't write synced hotkeys."
		return false
	}
	return syncApplyClipChanges(dataDir, plan, errText)
}

func syncParseTombstones(text, peerID string, tombstones map[string]syncTombstone) {
	json, ok := bkParseJSON([]byte(text))
	if !ok || json.kind != bkJSONObject {
		return
	}
	tombs := json.get("tombstones")
	if tombs == nil || tombs.kind != bkJSONObject {
		return
	}
	for _, key := range bkSortedKeys(tombs.obj) {
		value := tombs.obj[key]
		if value.kind != bkJSONObject {
			continue
		}
		if key == "" || len(key) > 512 {
			continue
		}
		var t syncTombstone
		if at := value.get("at"); at != nil && at.kind == bkJSONNumber {
			t.at = at.num
		}
		if t.at <= 0 {
			continue
		}
		if by, ok := bkJSONWide(&value, "by"); ok && by != "" {
			t.by = by
		} else {
			t.by = peerID
		}
		if existing, ok := tombstones[key]; !ok || syncTombstoneNewer(t, existing) {
			tombstones[key] = t
		}
	}
}

type syncPullResult struct {
	changed      bool
	clipsChanged bool
	peersApplied int
	peersSkipped int
	mergedItems  int
	backupDir    string
	err          string
}

func syncPull(dataDir, folder string, now float64, identity syncIdentity, state *syncState, out *syncPullResult) bool {
	*out = syncPullResult{}
	if folder == "" || !syncValidMachineID(identity.id) {
		out.err = "Sync folder isn't set."
		return false
	}
	var startLocal bkModel
	var errText string
	if !bkGatherFromDisk(dataDir, now, false, &startLocal, &errText) {
		out.err = errText
		return false
	}
	syncDetectLocalDeletions(&startLocal, dataDir, now, identity, state)
	dir := filepath.Join(folder, syncSubfolder)
	if info, err := os.Stat(dir); err != nil || !info.IsDir() {
		state.lastPullAt = now
		state.lastError = ""
		syncSaveState(dataDir, state)
		return true
	}
	names := bkListDirectoryFiles(dir, "*.tinycast")
	for _, name := range names {
		if len(name) <= 9 || !strings.EqualFold(name[len(name)-9:], ".tinycast") {
			continue
		}
		peerID := name[:len(name)-9]
		if !syncValidMachineID(peerID) || strings.EqualFold(peerID, identity.id) {
			continue
		}
		path := filepath.Join(dir, name)
		info, err := os.Stat(path)
		if err != nil || info.IsDir() {
			out.peersSkipped++
			continue
		}
		mtime := syncFileMtimeSeconds(path)
		bytes, ok := bkReadFile(path, 256<<20)
		if !ok || len(bytes) == 0 {
			out.peersSkipped++
			continue
		}
		hash := bkHashBytes(bytes)
		if seen, ok := state.peers[peerID]; ok && seen.hash == hash {
			if seen.mtime != mtime || seen.lastSeen != now {
				seen.mtime = mtime
				seen.lastSeen = now
				state.peers[peerID] = seen
			}
			continue
		}
		prepared := bkPreparedRestore{bundle: bkBundle{}}
		if !bkPrepareRestoreFile(path, &prepared, &errText) {
			out.peersSkipped++
			continue
		}
		if tombFile, ok := prepared.bundle[syncTombstonesEntry]; ok {
			syncParseTombstones(tombFile.data, peerID, state.tombstones)
		}
		syncPruneTombstones(state.tombstones, now)
		peerTime := prepared.manifest.createdAt
		if peerTime <= 0 {
			peerTime = float64(mtime)
		}
		var local bkModel
		if !bkGatherFromDisk(dataDir, now, false, &local, &errText) {
			out.err = errText
			return false
		}
		var plan syncMergePlan
		syncPlanMerge(&local, &prepared, dataDir, peerTime, identity.id, peerID, state.tombstones, &plan)
		if plan.changes > 0 {
			var summary bkImportSummary
			var backupDir string
			clips := len(plan.upsertClips) > 0 || len(plan.deleteClipKeys) > 0
			if !syncApplyPlan(dataDir, &plan, now, &summary, &backupDir, &errText) {
				out.err = errText
				return false
			}
			out.changed = true
			out.clipsChanged = out.clipsChanged || clips
			out.mergedItems += plan.changes
			if backupDir != "" {
				out.backupDir = backupDir
			}
			var after bkModel
			if bkGatherFromDisk(dataDir, now, false, &after, &errText) {
				syncSetKnown(state, syncItemTimes(&after, dataDir))
			}
		}
		entry := syncPeerState{hash: hash, mtime: mtime, name: syncManifestDevice(prepared.bundle), lastSeen: now}
		if entry.name == "" {
			entry.name = peerID
		}
		state.peers[peerID] = entry
		out.peersApplied++
	}
	state.lastPullAt = now
	state.lastError = out.err
	syncSaveState(dataDir, state)
	return out.err == ""
}

type syncStatusRow struct {
	title  string
	detail string
}

func syncFormatTime(epoch float64) string {
	if !(epoch > 0) {
		return "Never"
	}
	return bkIsoTime(epoch)
}

func syncStatusRows(state *syncState, identity syncIdentity, folder string, enabled bool) []syncStatusRow {
	var rows []syncStatusRow
	onOff := "Off"
	if enabled && folder != "" {
		onOff = "On"
	}
	rows = append(rows, syncStatusRow{"Sync", onOff})
	rows = append(rows, syncStatusRow{"This PC", identity.name + " (" + identity.id + ")"})
	if folder == "" {
		rows = append(rows, syncStatusRow{"Folder", "Not set"})
	} else {
		rows = append(rows, syncStatusRow{"Folder", folder})
	}
	rows = append(rows, syncStatusRow{"Last push", syncFormatTime(state.lastPushAt)})
	rows = append(rows, syncStatusRow{"Last pull", syncFormatTime(state.lastPullAt)})
	ids := make([]string, 0, len(state.peers))
	for id := range state.peers {
		ids = append(ids, id)
	}
	sort.Strings(ids)
	for _, id := range ids {
		peer := state.peers[id]
		name := peer.name
		if name == "" {
			name = id
		}
		rows = append(rows, syncStatusRow{"Peer: " + name, id + ", last seen " + syncFormatTime(peer.lastSeen)})
	}
	if len(state.peers) == 0 {
		rows = append(rows, syncStatusRow{"Peers", "None yet"})
	}
	if state.lastError != "" {
		rows = append(rows, syncStatusRow{"Last error", state.lastError})
	}
	return rows
}

func syncStatusText(state *syncState, identity syncIdentity, folder string, enabled bool) string {
	var b strings.Builder
	for i, row := range syncStatusRows(state, identity, folder, enabled) {
		if i > 0 {
			b.WriteByte('\n')
		}
		b.WriteString(row.title + ": " + row.detail)
	}
	return b.String()
}
