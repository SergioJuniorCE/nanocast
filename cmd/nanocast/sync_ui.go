package main

import (
	"context"
	"fmt"
	"path/filepath"
	"strings"
	"sync"
	"sync/atomic"
	"time"

	"github.com/egoist/mygo"
)

var (
	syncPassMutex  sync.Mutex
	syncBusyFlag   atomic.Bool
	syncConfigWake = make(chan struct{}, 1)
)

func init() {
	registerFeature(feature{
		name:     "sync",
		commands: syncCommands,
		start:    syncStartFeature,
	})
}

func syncSignalConfig() {
	select {
	case syncConfigWake <- struct{}{}:
	default:
	}
}

func syncReadConfig(dataDir string) (bool, string) {
	bytes, ok := bkReadFile(filepath.Join(dataDir, "settings.ini"), 16<<20)
	if !ok {
		return false, ""
	}
	text := bkDecodeText(bytes)
	value := strings.ToLower(strings.TrimSpace(bkIniValue(text, "General", "syncEnabled")))
	enabled := value == "1" || value == "on" || value == "true"
	folder := strings.TrimSpace(bkIniValue(text, "General", "syncFolder"))
	for len(folder) > 3 && (folder[len(folder)-1] == '\\' || folder[len(folder)-1] == '/') {
		folder = folder[:len(folder)-1]
	}
	return enabled, folder
}

func syncCommands(l *launcher) []command {
	return []command{
		{
			id:       "nanocast:set-sync-folder",
			title:    "Set Sync Folder",
			keywords: "sync folder onedrive dropbox cloud",
			run: func() error {
				go syncChooseFolder(l)
				return nil
			},
		},
		{
			id:       "nanocast:sync-now",
			title:    "Sync Now",
			keywords: "sync now push pull",
			run: func() error {
				go syncManualNow(l)
				return nil
			},
		},
		{
			id:       "nanocast:sync-status",
			title:    "Sync Status",
			keywords: "sync status peers",
			keepOpen: true,
			run: func() error {
				l.push(&screen{
					title:       "Sync status",
					placeholder: "Sync status",
					items: func(string) []result {
						enabled, folder := syncReadConfig(l.configDir)
						identity := syncLoadOrCreateIdentity(l.configDir)
						var state syncState
						if !syncLoadState(l.configDir, &state) {
							state = syncState{peers: map[string]syncPeerState{}, tombstones: map[string]syncTombstone{}, known: map[string]bool{}}
						}
						rows := syncStatusRows(&state, identity, folder, enabled)
						out := make([]result, 0, len(rows))
						for i, row := range rows {
							idx := i
							out = append(out, result{
								key:    "sync:status:" + fmt.Sprint(idx),
								kind:   kindItem,
								title:  row.title,
								right:  row.detail,
								action: "Sync Now",
								run: func() error {
									go syncManualNow(l)
									return nil
								},
							})
						}
						return out
					},
				})
				return nil
			},
		},
	}
}

func syncChooseFolder(l *launcher) {
	paths, err := mygo.Dialog.Open(mygo.OpenDialogOptions{
		Parent:    l.panel,
		Title:     "Set Sync Folder",
		Directory: true,
	})
	if err != nil || len(paths) == 0 {
		if err != nil {
			_, _ = mygo.Dialog.Message(mygo.MessageOptions{Type: mygo.MessageError, Title: "NanoCast", Message: err.Error()})
		}
		return
	}
	settingsPath := filepath.Join(l.configDir, "settings.ini")
	var existing string
	if data, ok := bkReadFile(settingsPath, 16<<20); ok {
		existing = bkDecodeText(data)
	}
	lines := bkSplitIniLines(existing)
	bkIniSetGeneralKey(&lines, "syncFolder", paths[0])
	bkIniSetGeneralKey(&lines, "syncEnabled", "1")
	if !bkWriteTextAtomic(settingsPath, bkJoinIniLines(lines), true) {
		_, _ = mygo.Dialog.Message(mygo.MessageOptions{Type: mygo.MessageError, Title: "NanoCast", Message: "Couldn't write settings.ini."})
		return
	}
	syncSignalConfig()
}

func syncManualNow(l *launcher) {
	enabled, folder := syncReadConfig(l.configDir)
	if !enabled || folder == "" {
		_, _ = mygo.Dialog.Message(mygo.MessageOptions{Type: mygo.MessageInfo, Title: "Sync", Message: "Sync is off. Choose Set Sync Folder from the launcher first."})
		return
	}
	if !syncBusyFlag.CompareAndSwap(false, true) {
		_, _ = mygo.Dialog.Message(mygo.MessageOptions{Type: mygo.MessageInfo, Title: "Sync", Message: "Sync is already running."})
		return
	}
	defer syncBusyFlag.Store(false)
	syncPassMutex.Lock()
	defer syncPassMutex.Unlock()
	identity := syncLoadOrCreateIdentity(l.configDir)
	var state syncState
	if !syncLoadState(l.configDir, &state) {
		state = syncState{peers: map[string]syncPeerState{}, tombstones: map[string]syncTombstone{}, known: map[string]bool{}}
	}
	now := l.now()
	var pull syncPullResult
	syncPull(l.configDir, folder, now, identity, &state, &pull)
	syncReloadIfChanged(l, &pull)
	var push syncPushResult
	if !syncPush(l.configDir, folder, bkVersion, now, identity, &state, &push) {
		state.lastError = push.err
		syncSaveState(l.configDir, &state)
	}
	report := syncStatusText(&state, identity, folder, enabled)
	if pull.err != "" {
		report += "\n\nPull: " + pull.err
	} else {
		report += fmt.Sprintf("\n\nApplied %d change(s) from %d peer file(s).", pull.mergedItems, pull.peersApplied)
	}
	if !push.ok && push.err != "" {
		report += "\nPush: " + push.err
	} else if push.written {
		report += "\nPushed a new sync file."
	} else {
		report += "\nSync file unchanged."
	}
	_, _ = mygo.Dialog.Message(mygo.MessageOptions{Type: mygo.MessageInfo, Title: "Sync", Message: report})
}

func syncStartFeature(l *launcher) {
	go syncWatchLoop(l)
}

func syncWatchDir(ctx context.Context, dir string, recursive bool, events chan<- struct{}) {
	if dir == "" {
		return
	}
	w, err := mygo.WatchFiles(ctx, dir, mygo.FileWatchOptions{Recursive: recursive, Debounce: 200 * time.Millisecond, PollInterval: 500 * time.Millisecond})
	if err != nil {
		return
	}
	defer w.Close()
	for {
		if _, err := w.Next(ctx); err != nil {
			return
		}
		select {
		case events <- struct{}{}:
		default:
		}
	}
}

func syncStartPass(l *launcher, folder string, push bool) bool {
	if !syncBusyFlag.CompareAndSwap(false, true) {
		return false
	}
	go func() {
		defer syncBusyFlag.Store(false)
		syncPassMutex.Lock()
		defer syncPassMutex.Unlock()
		identity := syncLoadOrCreateIdentity(l.configDir)
		var state syncState
		if !syncLoadState(l.configDir, &state) {
			state = syncState{peers: map[string]syncPeerState{}, tombstones: map[string]syncTombstone{}, known: map[string]bool{}}
		}
		now := l.now()
		var pull syncPullResult
		syncPull(l.configDir, folder, now, identity, &state, &pull)
		syncReloadIfChanged(l, &pull)
		if push {
			var pushRes syncPushResult
			if !syncPush(l.configDir, folder, bkVersion, now, identity, &state, &pushRes) {
				state.lastError = pushRes.err
				syncSaveState(l.configDir, &state)
			}
		}
	}()
	return true
}

func syncWatchLoop(l *launcher) {
	if l.configDir == "" {
		return
	}
	ctx, cancel := context.WithCancel(context.Background())
	defer cancel()
	localEvents := make(chan struct{}, 1)
	syncEvents := make(chan struct{}, 1)
	go syncWatchDir(ctx, l.configDir, true, localEvents)

	var syncCancel context.CancelFunc
	var watchedFolder string
	var identityLoaded bool
	var local syncLocalState
	primed := false
	var debounce syncDebouncer
	var folderDirtyAt time.Time
	fallback := time.NewTimer(syncFallbackPoll * time.Second)
	defer fallback.Stop()
	tick := time.NewTicker(250 * time.Millisecond)
	defer tick.Stop()
	configTick := time.NewTicker(2 * time.Second)
	defer configTick.Stop()

	realNow := func() float64 { return float64(time.Now().UnixNano()) / 1e9 }
	scanAndNote := func() {
		cur := syncScanLocal(l.configDir)
		if !primed {
			local = cur
			primed = true
			debounce.note(realNow())
		} else if !syncLocalStatesEqual(cur, local) {
			local = cur
			debounce.note(realNow())
		}
	}
	stopSyncWatch := func() {
		if syncCancel != nil {
			syncCancel()
			syncCancel = nil
		}
		watchedFolder = ""
	}
	cfgEnabled, cfgFolder := false, ""
	checkConfig := func() {
		enabled, folder := syncReadConfig(l.configDir)
		cfgEnabled, cfgFolder = enabled, folder
		if !enabled || folder == "" {
			stopSyncWatch()
			identityLoaded = false
			primed = false
			debounce.clear()
			return
		}
		if !identityLoaded {
			syncLoadOrCreateIdentity(l.configDir)
			identityLoaded = true
		}
		if folder != watchedFolder {
			dir := filepath.Join(folder, syncSubfolder)
			_ = bkEnsureDir(dir)
			if syncCancel != nil {
				syncCancel()
				syncCancel = nil
			}
			var syncCtx context.Context
			syncCtx, syncCancel = context.WithCancel(ctx)
			watchedFolder = folder
			go syncWatchDir(syncCtx, dir, false, syncEvents)
			debounce.clear()
			local = syncScanLocal(l.configDir)
			primed = true
			debounce.note(realNow())
			syncStartPass(l, folder, false)
		}
	}
	checkConfig()
	for {
		select {
		case <-ctx.Done():
			return
		case <-syncConfigWake:
			checkConfig()
		case <-localEvents:
			if cfgEnabled {
				scanAndNote()
			}
		case <-syncEvents:
			folderDirtyAt = time.Now()
		case <-configTick.C:
			checkConfig()
		case <-fallback.C:
			fallback.Reset(syncFallbackPoll * time.Second)
			if cfgEnabled && cfgFolder != "" {
				scanAndNote()
				syncStartPass(l, cfgFolder, debounce.due(realNow()))
			}
		case <-tick.C:
			if !cfgEnabled || cfgFolder == "" {
				continue
			}
			if !folderDirtyAt.IsZero() && time.Since(folderDirtyAt) >= 1500*time.Millisecond {
				folderDirtyAt = time.Time{}
				scanAndNote()
				push := debounce.due(realNow())
				if push {
					debounce.clear()
				}
				syncStartPass(l, cfgFolder, push)
				continue
			}
			if debounce.due(realNow()) && !syncBusyFlag.Load() {
				debounce.clear()
				syncStartPass(l, cfgFolder, true)
			}
		}
	}
}

// syncReloadIfChanged reloads what a sync merge rewrote, on the main thread.
func syncReloadIfChanged(l *launcher, pull *syncPullResult) {
	if !pull.changed {
		return
	}
	if l.panel != nil {
		l.panel.Update(l.reloadImportedData)
		return
	}
	mygo.RunOnMain(l.reloadImportedData)
}
