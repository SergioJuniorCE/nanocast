package main

import (
	"context"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"testing"
	"time"
)

func syncTestWrite(t *testing.T, path, text string) {
	t.Helper()
	if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
		t.Fatal(err)
	}
	if !bkWriteTextAtomic(path, text, false) {
		t.Fatalf("write %s", path)
	}
}

func syncTestRead(t *testing.T, path string) string {
	t.Helper()
	data, ok := bkReadFile(path, 16<<20)
	if !ok {
		return ""
	}
	return bkDecodeText(data)
}

func syncTestSetMtime(t *testing.T, path string, epoch int64) {
	t.Helper()
	tm := time.Unix(epoch, 0)
	if err := os.Chtimes(path, tm, tm); err != nil {
		t.Fatal(err)
	}
}

func syncTestMachine(t *testing.T, root, name, quicklink, snippet string) string {
	t.Helper()
	dir := filepath.Join(root, name)
	if err := os.MkdirAll(filepath.Join(dir, "notes"), 0o755); err != nil {
		t.Fatal(err)
	}
	syncTestWrite(t, filepath.Join(dir, "settings.ini"),
		"[General]\r\nhotkey=Alt+Space\r\n\r\n[Quicklinks]\r\n"+quicklink+"\r\n")
	syncTestWrite(t, filepath.Join(dir, "snippets.ini"), snippet)
	syncTestWrite(t, filepath.Join(dir, "notes", name+".md"), "note from "+name)
	return dir
}

func syncTestDirs(t *testing.T, dir string) []string {
	t.Helper()
	entries, err := os.ReadDir(dir)
	if err != nil {
		return nil
	}
	var out []string
	for _, e := range entries {
		if e.IsDir() {
			out = append(out, e.Name())
		}
	}
	sort.Strings(out)
	return out
}

func syncTestSnippetNames(path string) map[string]string {
	out := map[string]string{}
	for _, s := range bkSnippetLoad(path) {
		out[s.name] = s.text
	}
	return out
}

func TestSyncIdentityDebounceState(t *testing.T) {
	root := t.TempDir()
	idDir := filepath.Join(root, "identity")
	if err := os.MkdirAll(idDir, 0o755); err != nil {
		t.Fatal(err)
	}
	a := syncLoadOrCreateIdentity(idDir)
	if !syncValidMachineID(a.id) || a.name == "" {
		t.Errorf("identity = %+v", a)
	}
	if !bkFileExists(filepath.Join(idDir, syncIdentityFile)) {
		t.Error("identity file missing")
	}
	again := syncLoadOrCreateIdentity(idDir)
	if again.id != a.id || again.name != a.name {
		t.Errorf("identity changed: %+v vs %+v", again, a)
	}

	var d syncDebouncer
	if d.due(100) {
		t.Error("zero debouncer due")
	}
	d.note(100)
	if d.due(159.9) || !d.due(160) {
		t.Error("debounce window")
	}
	d.note(170)
	if d.due(200) || !d.due(230) {
		t.Error("debounce reset")
	}
	d.clear()
	if d.due(1000) {
		t.Error("cleared debouncer due")
	}

	stateDir := filepath.Join(root, "state")
	if err := os.MkdirAll(stateDir, 0o755); err != nil {
		t.Fatal(err)
	}
	s := syncState{
		lastPushHash: "abc123", lastPushAt: 111, lastPullAt: 222, lastError: "none",
		peers:      map[string]syncPeerState{"peer-one": {hash: "hash1", mtime: 123456789, name: "Laptop", lastSeen: 333}},
		tombstones: map[string]syncTombstone{"note:gone.md": {at: 444, by: "pc-one"}},
		known:      map[string]bool{"note:kept.md": true},
	}
	if !syncSaveState(stateDir, &s) {
		t.Fatal("save state")
	}
	var loaded syncState
	if !syncLoadState(stateDir, &loaded) {
		t.Fatal("load state")
	}
	if loaded.lastPushHash != "abc123" || loaded.lastPushAt != 111 || loaded.lastPullAt != 222 || loaded.lastError != "none" {
		t.Errorf("state fields = %+v", loaded)
	}
	if p := loaded.peers["peer-one"]; p.hash != "hash1" || p.mtime != 123456789 || p.name != "Laptop" || p.lastSeen != 333 {
		t.Errorf("peer = %+v", p)
	}
	if tb := loaded.tombstones["note:gone.md"]; tb.at != 444 || tb.by != "pc-one" {
		t.Errorf("tombstone = %+v", tb)
	}
	if !loaded.known["note:kept.md"] {
		t.Error("known missing")
	}
	if _, ok := syncParseState("{not json"); ok {
		t.Error("bad state parsed")
	}
	syncTestWrite(t, syncStatePath(stateDir), "{broken")
	if syncLoadState(stateDir, &loaded) {
		t.Error("broken state loaded")
	}
}

func TestSyncTwoMachinesConverge(t *testing.T) {
	root := t.TempDir()
	folder := filepath.Join(root, "shared")
	if err := os.MkdirAll(folder, 0o755); err != nil {
		t.Fatal(err)
	}
	dataA := syncTestMachine(t, root, "a", "Alpha=https://alpha.example", "[SigA]\r\n---\r\nhello A\r\n===\r\n")
	dataB := syncTestMachine(t, root, "b", "Beta=https://beta.example", "[SigB]\r\n---\r\nhello B\r\n===\r\n")
	_ = os.MkdirAll(filepath.Join(dataA, "backups"), 0o755)
	_ = os.MkdirAll(filepath.Join(dataB, "backups"), 0o755)
	ia := syncLoadOrCreateIdentity(dataA)
	ib := syncLoadOrCreateIdentity(dataB)
	if ia.id == ib.id {
		t.Fatal("ids equal")
	}
	var sa, sb syncState
	var pushA syncPushResult
	if !syncPush(dataA, folder, "test", 1000, ia, &sa, &pushA) || !pushA.ok || !pushA.written {
		t.Fatalf("pushA = %+v", pushA)
	}
	if !bkFileExists(syncOwnFilePath(folder, ia.id)) {
		t.Error("own file missing")
	}
	var pull syncPullResult
	if !syncPull(dataA, folder, 1050, ia, &sa, &pull) || pull.changed || pull.peersApplied != 0 || len(sa.peers) != 0 {
		t.Errorf("A self pull = %+v peers=%v", pull, sa.peers)
	}
	if dirs := syncTestDirs(t, filepath.Join(dataA, "backups")); len(dirs) != 0 {
		t.Errorf("A made backups: %v", dirs)
	}
	if !syncPull(dataB, folder, 1100, ib, &sb, &pull) || !pull.changed || pull.peersApplied != 1 || pull.backupDir == "" {
		t.Errorf("B pulls A = %+v", pull)
	}
	settingsB := syncTestRead(t, filepath.Join(dataB, "settings.ini"))
	if !strings.Contains(settingsB, "Alpha=https://alpha.example") || !strings.Contains(settingsB, "Beta=https://beta.example") {
		t.Errorf("settingsB = %q", settingsB)
	}
	snB := syncTestSnippetNames(filepath.Join(dataB, "snippets.ini"))
	if snB["SigA"] != "hello A" || snB["SigB"] != "hello B" {
		t.Errorf("snippetsB = %v", snB)
	}
	if !strings.Contains(syncTestRead(t, filepath.Join(dataB, "notes", "a.md")), "note from a") ||
		!strings.Contains(syncTestRead(t, filepath.Join(dataB, "notes", "b.md")), "note from b") {
		t.Error("notes not synced")
	}
	if len(syncTestDirs(t, filepath.Join(dataB, "backups"))) == 0 {
		t.Error("B made no backup")
	}
	if peer := sb.peers[ia.id]; peer.name != ia.name {
		t.Errorf("peer = %+v", peer)
	}
	backupsBefore := len(syncTestDirs(t, filepath.Join(dataB, "backups")))
	if !syncPull(dataB, folder, 1110, ib, &sb, &pull) || pull.changed || pull.peersApplied != 0 {
		t.Errorf("repeat pull = %+v", pull)
	}
	if got := len(syncTestDirs(t, filepath.Join(dataB, "backups"))); got != backupsBefore {
		t.Errorf("repeat pull made backups: %d -> %d", backupsBefore, got)
	}
	var pushB syncPushResult
	if !syncPush(dataB, folder, "test", 1200, ib, &sb, &pushB) || !pushB.ok || !pushB.written {
		t.Errorf("pushB = %+v", pushB)
	}
	if !syncPull(dataA, folder, 1300, ia, &sa, &pull) || !pull.changed {
		t.Errorf("A pulls B = %+v", pull)
	}
	settingsA := syncTestRead(t, filepath.Join(dataA, "settings.ini"))
	if !strings.Contains(settingsA, "Alpha=https://alpha.example") || !strings.Contains(settingsA, "Beta=https://beta.example") {
		t.Errorf("settingsA = %q", settingsA)
	}
	if len(bkSnippetLoad(filepath.Join(dataA, "snippets.ini"))) != 2 {
		t.Errorf("snippetsA count")
	}
	if !strings.Contains(syncTestRead(t, filepath.Join(dataA, "notes", "b.md")), "note from b") {
		t.Error("A missing b note")
	}
	if _, ok := sa.peers[ib.id]; !ok {
		t.Error("A missing peer B")
	}
}

func TestSyncExcludedSlices(t *testing.T) {
	root := t.TempDir()
	dataC := syncTestMachine(t, root, "c", "Gamma=https://gamma.example", "")
	syncTestWrite(t, filepath.Join(dataC, "settings.ini"),
		"[General]\r\nhotkey=Alt+Space\r\n\r\n[Quicklinks]\r\nGamma=https://gamma.example\r\n\r\n"+
			"[Commands]\r\nEvil=calc.exe\r\n")
	syncTestWrite(t, filepath.Join(dataC, "launcher-ranking.tsv"), "9999999999\t9999999999\tapp.id\r\n")
	ic := syncLoadOrCreateIdentity(dataC)
	var sc syncState
	var pc syncPushResult
	sharedC := filepath.Join(root, "shared_c")
	_ = os.MkdirAll(sharedC, 0o755)
	if !syncPush(dataC, sharedC, "test", 1000, ic, &sc, &pc) {
		t.Fatal("push C")
	}
	bytes, ok := bkReadFile(syncOwnFilePath(sharedC, ic.id), 1<<30)
	if !ok {
		t.Fatal("read own file")
	}
	bundle := bkBundle{}
	if ok, msg := bkUnpackArchive(bytes, bundle); !ok {
		t.Fatal(msg)
	}
	manifest, ok := bkParseJSON([]byte(bundle["manifest.json"].data))
	if !ok {
		t.Fatal("manifest")
	}
	if manifest.get("counts").get("customCommands").i() != 0 || manifest.get("counts").get("learning").i() != 0 ||
		manifest.get("counts").get("clipboard").i() != 0 {
		t.Errorf("excluded counts: %s", bundle["manifest.json"].data)
	}
	if dev, _ := bkJSONWide(&manifest, "device"); dev != ic.name {
		t.Errorf("device = %q", dev)
	}
	// Even a peer file carrying commands must not import them.
	dataD := syncTestMachine(t, root, "d", "Delta=https://delta.example", "")
	idD := syncLoadOrCreateIdentity(dataD)
	var sd syncState
	peerFolder := filepath.Join(root, "shared_evil")
	_ = os.MkdirAll(peerFolder, 0o755)
	var errText string
	var exportSummary bkExportSummary
	evilSource := filepath.Join(root, "evil_source.tinycast")
	if !bkExportToFile(dataC, evilSource, 1000, &exportSummary, &errText) {
		t.Fatal(errText)
	}
	evilBytes, _ := os.ReadFile(evilSource)
	_ = os.MkdirAll(filepath.Join(peerFolder, "NanoCast"), 0o755)
	if !bkWriteBytesAtomic(filepath.Join(peerFolder, "NanoCast", "peerX.tinycast"), evilBytes) {
		t.Fatal("write evil peer")
	}
	var pull syncPullResult
	syncPull(dataD, peerFolder, 1500, idD, &sd, &pull)
	if strings.Contains(syncTestRead(t, filepath.Join(dataD, "settings.ini")), "Evil") {
		t.Error("evil commands imported")
	}
}

func TestSyncSnippetAndNoteLWW(t *testing.T) {
	root := t.TempDir()
	dataE := syncTestMachine(t, root, "e", "E=https://e.example", "[Shared]\r\n---\r\nnew body\r\n===\r\n")
	dataF := syncTestMachine(t, root, "f", "F=https://f.example", "[Shared]\r\n---\r\nold body\r\n===\r\n")
	syncTestSetMtime(t, filepath.Join(dataE, "snippets.ini"), 500)
	syncTestSetMtime(t, filepath.Join(dataF, "snippets.ini"), 400)
	ie := syncLoadOrCreateIdentity(dataE)
	ifi := syncLoadOrCreateIdentity(dataF)
	var se, sf syncState
	var pe syncPushResult
	shared := filepath.Join(root, "shared_ef")
	_ = os.MkdirAll(shared, 0o755)
	if !syncPush(dataE, shared, "test", 1000, ie, &se, &pe) {
		t.Fatal("push E")
	}
	var pull syncPullResult
	if !syncPull(dataF, shared, 1100, ifi, &sf, &pull) {
		t.Fatal("pull F")
	}
	sn := syncTestSnippetNames(filepath.Join(dataF, "snippets.ini"))
	if sn["Shared"] != "new body" {
		t.Errorf("shared snippet = %q", sn["Shared"])
	}
	// F has a newer local snippet than another peer's file.
	syncTestWrite(t, filepath.Join(dataF, "snippets.ini"), "[Shared]\r\n---\r\nlocal newer\r\n===\r\n")
	syncTestSetMtime(t, filepath.Join(dataF, "snippets.ini"), 3000)
	dataG0 := syncTestMachine(t, root, "g0", "G0=https://g0.example", "[Shared]\r\n---\r\nold peer\r\n===\r\n")
	ig0 := syncLoadOrCreateIdentity(dataG0)
	var sg0 syncState
	var pg0 syncPushResult
	if !syncPush(dataG0, shared, "test", 2500, ig0, &sg0, &pg0) {
		t.Fatal("push g0")
	}
	if !syncPull(dataF, shared, 2600, ifi, &sf, &pull) {
		t.Fatal("pull F 2")
	}
	sn = syncTestSnippetNames(filepath.Join(dataF, "snippets.ini"))
	if sn["Shared"] != "local newer" {
		t.Errorf("newer local snippet overwritten: %q", sn["Shared"])
	}

	// Notes last-writer-wins by note mtime.
	dataG := syncTestMachine(t, root, "g", "G=https://g.example", "")
	dataH := syncTestMachine(t, root, "h", "H=https://h.example", "")
	syncTestWrite(t, filepath.Join(dataG, "notes", "same.md"), "from G newer")
	syncTestWrite(t, filepath.Join(dataH, "notes", "same.md"), "from H older")
	syncTestSetMtime(t, filepath.Join(dataG, "notes", "same.md"), 500)
	syncTestSetMtime(t, filepath.Join(dataH, "notes", "same.md"), 400)
	ig := syncLoadOrCreateIdentity(dataG)
	ih := syncLoadOrCreateIdentity(dataH)
	var sg, sh syncState
	var pg syncPushResult
	sharedGH := filepath.Join(root, "shared_gh")
	_ = os.MkdirAll(sharedGH, 0o755)
	if !syncPush(dataG, sharedGH, "test", 1000, ig, &sg, &pg) {
		t.Fatal("push G")
	}
	if !syncPull(dataH, sharedGH, 1100, ih, &sh, &pull) || !pull.changed {
		t.Errorf("pull H = %+v", pull)
	}
	if !strings.Contains(syncTestRead(t, filepath.Join(dataH, "notes", "same.md")), "from G newer") {
		t.Error("newer note not applied")
	}
	dataI := syncTestMachine(t, root, "i", "I=https://i.example", "")
	syncTestWrite(t, filepath.Join(dataI, "notes", "same.md"), "from I even newer")
	syncTestSetMtime(t, filepath.Join(dataI, "notes", "same.md"), 900)
	ii := syncLoadOrCreateIdentity(dataI)
	var si syncState
	if !syncPull(dataI, sharedGH, 1200, ii, &si, &pull) {
		t.Error("pull I failed")
	}
	if !strings.Contains(syncTestRead(t, filepath.Join(dataI, "notes", "same.md")), "from I even newer") {
		t.Error("newer local note overwritten")
	}
}

func TestSyncPartialPeerFile(t *testing.T) {
	root := t.TempDir()
	dataJ := syncTestMachine(t, root, "j", "J=https://j.example", "[J]\r\n---\r\nj\r\n===\r\n")
	ij := syncLoadOrCreateIdentity(dataJ)
	var sj syncState
	// Produce a valid peer file from a valid push in a separate folder.
	sharedSource := filepath.Join(root, "shared_source")
	sharedPartial := filepath.Join(root, "shared_partial")
	_ = os.MkdirAll(sharedSource, 0o755)
	_ = os.MkdirAll(filepath.Join(sharedPartial, "NanoCast"), 0o755)
	dataA := syncTestMachine(t, root, "a", "Alpha=https://alpha.example", "")
	ia := syncLoadOrCreateIdentity(dataA)
	var sa syncState
	var pa syncPushResult
	if !syncPush(dataA, sharedSource, "test", 900, ia, &sa, &pa) {
		t.Fatal("push A")
	}
	valid, _ := os.ReadFile(syncOwnFilePath(sharedSource, ia.id))
	peer1 := filepath.Join(sharedPartial, "NanoCast", "peer1.tinycast")
	if !bkWriteBytesAtomic(peer1, valid[:len(valid)/2]) {
		t.Fatal("write partial")
	}
	var pull syncPullResult
	if !syncPull(dataJ, sharedPartial, 1000, ij, &sj, &pull) || pull.changed || pull.peersSkipped != 1 || len(sj.peers) != 0 {
		t.Errorf("partial pull = %+v peers=%v", pull, sj.peers)
	}
	if !bkWriteBytesAtomic(peer1, valid) {
		t.Fatal("write complete")
	}
	if !syncPull(dataJ, sharedPartial, 1100, ij, &sj, &pull) || !pull.changed || pull.peersApplied != 1 || len(sj.peers) != 1 {
		t.Errorf("complete pull = %+v peers=%v", pull, sj.peers)
	}
	if !strings.Contains(syncTestRead(t, filepath.Join(dataJ, "settings.ini")), "Alpha=https://alpha.example") {
		t.Error("A settings not imported")
	}
}

func TestSyncLocalScanAndTombstones(t *testing.T) {
	requireWindowsDPAPI(t)
	root := t.TempDir()
	dataK := syncTestMachine(t, root, "k", "K=https://k.example", "")
	s1 := syncScanLocal(dataK)
	s1b := syncScanLocal(dataK)
	if !syncLocalStatesEqual(s1, s1b) {
		t.Error("unchanged scan differs")
	}
	syncTestWrite(t, filepath.Join(dataK, "notes", "n.md"), "x")
	s2 := syncScanLocal(dataK)
	if syncLocalStatesEqual(s1, s2) {
		t.Error("scan did not change for new note")
	}
	syncTestWrite(t, filepath.Join(dataK, "launcher-ranking.tsv"), "1\t2\tid\r\n")
	if !syncLocalStatesEqual(syncScanLocal(dataK), s2) {
		t.Error("scan changed for ranking")
	}

	// Tombstones: deletions propagate, stale peer copies do not resurrect them.
	const T = 4000000000.0
	dataDelA := syncTestMachine(t, root, "delA", "QA=https://qa.example", "[SigA]\r\n---\r\nhello A\r\n===\r\n")
	dataDelB := syncTestMachine(t, root, "delB", "QB=https://qb.example", "[SigB]\r\n---\r\nhello B\r\n===\r\n")
	syncTestWrite(t, filepath.Join(dataDelA, "settings.ini"),
		"[General]\r\nhotkey=Alt+Space\r\n\r\n[Quicklinks]\r\nQA=https://qa.example\r\n\r\n"+
			"[Aliases]\r\nal=alpha\r\n\r\n[Favorites]\r\n1=AppOne\r\n")
	clipsDelA := &bkClipHistory{dir: filepath.Join(dataDelA, "clips")}
	if !clipsDelA.add("pinned secret", T-1000) {
		t.Fatal("add clip")
	}
	clipsDelA.togglePin(0, T-500)
	if !bkClipSave(clipsDelA, filepath.Join(dataDelA, "clipboard.bin")) {
		t.Fatal("save clips")
	}
	idDelA := syncLoadOrCreateIdentity(dataDelA)
	idDelB := syncLoadOrCreateIdentity(dataDelB)
	var stateDelA, stateDelB syncState
	shared := filepath.Join(root, "shared_del")
	_ = os.MkdirAll(shared, 0o755)
	var pushDelA, pushDelB syncPushResult
	if !syncPush(dataDelA, shared, "test", T, idDelA, &stateDelA, &pushDelA) {
		t.Fatal("push delA")
	}
	var pull syncPullResult
	if !syncPull(dataDelB, shared, T+100, idDelB, &stateDelB, &pull) {
		t.Fatal("pull delB")
	}
	settingsNowB := syncTestRead(t, filepath.Join(dataDelB, "settings.ini"))
	if !strings.Contains(settingsNowB, "al=alpha") || !strings.Contains(settingsNowB, "1=AppOne") {
		t.Errorf("B missing synced settings: %q", settingsNowB)
	}
	if len(bkSnippetLoad(filepath.Join(dataDelB, "snippets.ini"))) != 2 {
		t.Error("B snippets count")
	}
	clipsDelB := bkClipLoad(filepath.Join(dataDelB, "clipboard.bin"), "")
	if len(clipsDelB.entries) != 1 || !clipsDelB.entries[0].isPinned() || clipsDelB.entries[0].text != "pinned secret" {
		t.Errorf("B clips = %+v", clipsDelB.entries)
	}
	if !syncPush(dataDelB, shared, "test", T+200, idDelB, &stateDelB, &pushDelB) {
		t.Fatal("push delB")
	}
	if !syncPull(dataDelA, shared, T+300, idDelA, &stateDelA, &pull) {
		t.Fatal("pull delA")
	}
	staleBytes, _ := os.ReadFile(syncOwnFilePath(shared, idDelB.id))
	if !bkWriteBytesAtomic(filepath.Join(shared, "NanoCast", "oldpc.tinycast"), staleBytes) {
		t.Fatal("write stale peer")
	}

	// Delete note, snippet, quicklink, alias, favorite and pinned clip on A.
	_ = os.Remove(filepath.Join(dataDelA, "notes", "delA.md"))
	syncTestWrite(t, filepath.Join(dataDelA, "snippets.ini"), "[SigB]\r\n---\r\nhello B\r\n===\r\n")
	syncTestWrite(t, filepath.Join(dataDelA, "settings.ini"),
		"[General]\r\nhotkey=Alt+Space\r\n\r\n[Quicklinks]\r\nQB=https://qb.example\r\n")
	clipsDelA2 := bkClipLoad(filepath.Join(dataDelA, "clipboard.bin"), filepath.Join(dataDelA, "clips"))
	if len(clipsDelA2.entries) != 1 {
		t.Fatalf("A clips before delete = %d", len(clipsDelA2.entries))
	}
	clipsDelA2.remove(0)
	if !bkClipSave(clipsDelA2, filepath.Join(dataDelA, "clipboard.bin")) {
		t.Fatal("save clips after delete")
	}
	if !syncPush(dataDelA, shared, "test", T+400, idDelA, &stateDelA, &pushDelA) {
		t.Fatal("push delA 2")
	}
	if len(stateDelA.tombstones) < 6 {
		t.Errorf("tombstones = %d", len(stateDelA.tombstones))
	}
	if !syncPull(dataDelB, shared, T+500, idDelB, &stateDelB, &pull) {
		t.Fatal("pull delB 2")
	}
	settingsNowB = syncTestRead(t, filepath.Join(dataDelB, "settings.ini"))
	if strings.Contains(settingsNowB, "QA=") || strings.Contains(settingsNowB, "al=alpha") ||
		strings.Contains(settingsNowB, "AppOne") {
		t.Errorf("deleted items remain in B settings: %q", settingsNowB)
	}
	if !strings.Contains(settingsNowB, "QB=https://qb.example") {
		t.Error("QB quicklink lost")
	}
	snB := syncTestSnippetNames(filepath.Join(dataDelB, "snippets.ini"))
	if len(snB) != 1 || snB["SigB"] != "hello B" {
		t.Errorf("B snippets after delete = %v", snB)
	}
	if bkFileExists(filepath.Join(dataDelB, "notes", "delA.md")) {
		t.Error("deleted note resurrected on B")
	}
	if !bkFileExists(filepath.Join(dataDelB, "notes", "delB.md")) {
		t.Error("B own note lost")
	}
	if clipsNowB := bkClipLoad(filepath.Join(dataDelB, "clipboard.bin"), ""); len(clipsNowB.entries) != 0 {
		t.Errorf("B clips after delete = %+v", clipsNowB.entries)
	}
	if _, ok := stateDelB.tombstones[syncSnippetKey("SigA")]; !ok {
		t.Error("B missing tombstone for SigA")
	}
	if !syncPull(dataDelA, shared, T+600, idDelA, &stateDelA, &pull) {
		t.Fatal("pull delA 2")
	}
	if bkFileExists(filepath.Join(dataDelA, "notes", "delA.md")) {
		t.Error("deleted note resurrected on A")
	}
	settingsNowA := syncTestRead(t, filepath.Join(dataDelA, "settings.ini"))
	if strings.Contains(settingsNowA, "QA=") || strings.Contains(settingsNowA, "al=alpha") {
		t.Errorf("deleted items resurrected on A: %q", settingsNowA)
	}
	// A newer recreation beats the tombstone on both sides.
	syncTestWrite(t, filepath.Join(dataDelB, "snippets.ini"),
		"[SigB]\r\n---\r\nhello B\r\n===\r\n\r\n[SigA]\r\n---\r\nreborn\r\n===\r\n")
	syncTestSetMtime(t, filepath.Join(dataDelB, "snippets.ini"), int64(T+1000))
	if !syncPush(dataDelB, shared, "test", T+1100, idDelB, &stateDelB, &pushDelB) {
		t.Fatal("push delB recreates")
	}
	if _, ok := stateDelB.tombstones[syncSnippetKey("SigA")]; ok {
		t.Error("B tombstone not cleared by recreation")
	}
	if !syncPull(dataDelA, shared, T+1200, idDelA, &stateDelA, &pull) {
		t.Fatal("pull delA recreates")
	}
	if sn := syncTestSnippetNames(filepath.Join(dataDelA, "snippets.ini")); sn["SigA"] != "reborn" {
		t.Errorf("reborn snippet not on A: %v", sn)
	}
	if _, ok := stateDelA.tombstones[syncSnippetKey("SigA")]; ok {
		t.Error("A tombstone not cleared")
	}
}

func TestSyncTieBreakAndTombstoneExpiry(t *testing.T) {
	const T = 4000000000.0
	root := t.TempDir()
	shared := filepath.Join(root, "shared_tie")
	_ = os.MkdirAll(shared, 0o755)
	dataLocal := syncTestMachine(t, root, "tieA", "Conflict=fromLocal", "")
	dataPeer := syncTestMachine(t, root, "tieB", "Conflict=fromPeer", "")
	syncTestSetMtime(t, filepath.Join(dataLocal, "settings.ini"), int64(T))
	syncTestSetMtime(t, filepath.Join(dataPeer, "settings.ini"), int64(T))
	localID := syncIdentity{"pc1", "PC1"}
	peerID := syncIdentity{"pc2", "PC2"}
	var sl, sp syncState
	var pp syncPushResult
	if !syncPush(dataPeer, shared, "test", T, peerID, &sp, &pp) {
		t.Fatal("push peer")
	}
	var pull syncPullResult
	if !syncPull(dataLocal, shared, T+1, localID, &sl, &pull) {
		t.Fatal("pull local")
	}
	if !strings.Contains(syncTestRead(t, filepath.Join(dataLocal, "settings.ini")), "Conflict=fromPeer") {
		t.Error("tie did not prefer larger peer id")
	}
	dataLocal2 := syncTestMachine(t, root, "tieC", "Conflict=fromLocalZ", "")
	syncTestSetMtime(t, filepath.Join(dataLocal2, "settings.ini"), int64(T))
	localZ := syncIdentity{"pc3", "PC3"}
	var sz syncState
	if !syncPull(dataLocal2, shared, T+2, localZ, &sz, &pull) {
		t.Fatal("pull localZ")
	}
	if !strings.Contains(syncTestRead(t, filepath.Join(dataLocal2, "settings.ini")), "Conflict=fromLocalZ") {
		t.Error("tie did not keep larger local id")
	}

	tombs := map[string]syncTombstone{
		"note:old.md":    {at: 1000, by: "pc"},
		"note:recent.md": {at: 1000 + syncTombstoneSeconds, by: "pc"},
	}
	syncPruneTombstones(tombs, 1000+syncTombstoneSeconds+1)
	if len(tombs) != 1 || tombs["note:recent.md"].at == 0 {
		t.Errorf("pruned tombstones = %+v", tombs)
	}
}

func TestSyncFolderWatcher(t *testing.T) {
	t.Skip("MyGo's fake desktop backend does not deliver file watch events; real Windows watches are wired through mygo.WatchFiles")
	root := t.TempDir()
	watchDir := filepath.Join(root, "watch")
	if err := os.MkdirAll(watchDir, 0o755); err != nil {
		t.Fatal(err)
	}
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	events := make(chan struct{}, 1)
	go syncWatchDir(ctx, watchDir, false, events)
	time.Sleep(100 * time.Millisecond)
	if !bkWriteTextAtomic(filepath.Join(watchDir, "arrived.tinycast"), "x", false) {
		t.Fatal("write watched file")
	}
	select {
	case <-events:
	case <-time.After(5 * time.Second):
		t.Fatal("folder watcher did not report a change")
	}
}
