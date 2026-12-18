package main

// Updates UI and lifecycle: Check for Updates command and tray item, opt-in
// twice-daily automatic checks ([General] checkUpdates), staging and
// installing on quit. Low-level format/version/checksum logic is in updates.go.

import (
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"sync/atomic"
	"time"

	"github.com/egoist/mygo"
)

type updAppState struct {
	mu            sync.Mutex
	stagedVersion string
	pendingPath   string
	notified      string
	installing    bool
}

var (
	updBot      updAppState
	updBusy     atomic.Bool
	updQuitOnce sync.Once
)

func init() {
	registerFeature(feature{
		name:      "updates",
		commands:  updCommands,
		start:     updStartFeature,
		trayItems: updTrayItems,
	})
}

func updCommands(l *launcher) []command {
	return []command{
		{
			id:       "nanocast:check-updates",
			title:    "Check for Updates",
			keywords: "update upgrade version github release",
			run: func() error {
				go updCheckForUpdates(l)
				return nil
			},
		},
	}
}

func updTrayItems(l *launcher) []*mygo.MenuItem {
	return []*mygo.MenuItem{{
		Label: "Check for Updates",
		Click: func(*mygo.MenuItem, *mygo.Window) { go updCheckForUpdates(l) },
	}}
}

func updRunningVersion() string {
	if v := mygo.App.Version(); v != "" && v != "0.0.0" {
		return v
	}
	return bkVersion
}

func updBotSetStaged(version string) {
	updBot.mu.Lock()
	updBot.stagedVersion = version
	updBot.mu.Unlock()
}

func updBotStaged() string {
	updBot.mu.Lock()
	defer updBot.mu.Unlock()
	return updBot.stagedVersion
}

func updBotSetPending(path string) {
	updBot.mu.Lock()
	updBot.pendingPath = path
	updBot.mu.Unlock()
}

func updBotPending() string {
	updBot.mu.Lock()
	defer updBot.mu.Unlock()
	return updBot.pendingPath
}

func updBotSetInstalling(v bool) {
	updBot.mu.Lock()
	updBot.installing = v
	updBot.mu.Unlock()
}

func updBotInstalling() bool {
	updBot.mu.Lock()
	defer updBot.mu.Unlock()
	return updBot.installing
}

func updBotNotifyOnce(version string) bool {
	updBot.mu.Lock()
	defer updBot.mu.Unlock()
	if updBot.notified == version {
		return false
	}
	updBot.notified = version
	return true
}

func updNotify(title, body string) {
	_ = mygo.NewNotification(mygo.NotificationOptions{Title: title, Body: body}).Show()
}

func updAutoEnabled(l *launcher) bool {
	data, ok := bkReadFile(filepath.Join(l.configDir, "settings.ini"), 16<<20)
	if !ok {
		return false
	}
	text := bkDecodeText(data)
	return updSettingEnabled(bkIniValue(text, "General", "checkUpdates"))
}

func updCheckPath(l *launcher) string {
	return filepath.Join(l.configDir, updCheckFileName)
}

func updLoadPendingInstaller() {
	updateDir := updUpdateDir(updLocalAppData())
	if updateDir == "" {
		return
	}
	// NSIS installer marker.
	markerPath := updPendingInstallerMarkerPath(updateDir)
	installerPath := updStagedInstallerPath(updateDir)
	if version, ok := updPendingInstallerVersion(updReadMarker(markerPath), bkVersion, updFileExists(installerPath)); ok {
		updBotSetPending(installerPath)
		updBotSetStaged(updVersionString(version))
	} else if updFileExists(markerPath) {
		_ = os.Remove(markerPath)
		_ = os.Remove(installerPath)
	}
	// Legacy MSI marker.
	msiMarker := updPendingMsiMarkerPath(updateDir)
	msiPath := updStagedMsiPath(updateDir)
	if version, ok := updPendingInstallerVersion(updReadMarker(msiMarker), bkVersion, updFileExists(msiPath)); ok {
		updBotSetPending(msiPath)
		updBotSetStaged(updVersionString(version))
	} else if updFileExists(msiMarker) {
		_ = os.Remove(msiMarker)
		_ = os.Remove(msiPath)
	}
}

func updStartFeature(l *launcher) {
	if exe, err := os.Executable(); err == nil {
		updRemoveOldExe(exe)
	}
	updLoadPendingInstaller()
	updQuitOnce.Do(func() {
		mygo.App.OnWillQuit(func(*mygo.QuitEvent) {
			if path := updBotPending(); path != "" {
				updLaunchOnQuit(path)
			}
		})
	})
	go updAutoLoop(l)
}

func updAutoLoop(l *launcher) {
	check := func() {
		if !updAutoEnabled(l) || updBotStaged() != "" {
			return
		}
		checkPath := updCheckPath(l)
		if !updCheckDue(updReadLastCheck(checkPath), time.Now().Unix()) {
			return
		}
		updStartUpdateCheck(l, true)
	}
	check()
	ticker := time.NewTicker(time.Minute)
	defer ticker.Stop()
	for range ticker.C {
		check()
	}
}

func updStartUpdateCheck(l *launcher, automatic bool) {
	if automatic {
		if !updAutoEnabled(l) || updBotStaged() != "" {
			return
		}
		checkPath := updCheckPath(l)
		if !updCheckDue(updReadLastCheck(checkPath), time.Now().Unix()) {
			return
		}
	}
	if !updBusy.CompareAndSwap(false, true) {
		return
	}
	go func() {
		checkPath := updCheckPath(l)
		body, answered := updHTTPGetBody(updAPIURL, map[string]string{
			"Accept":               "application/vnd.github+json",
			"X-GitHub-Api-Version": "2022-11-28",
		}, 4<<20)
		if answered || automatic {
			updWriteLastCheck(checkPath, time.Now().Unix())
		}
		var release updRelease
		newer := false
		if answered {
			exe, _ := os.Executable()
			installer := updIsInstall(exe, updLocalAppData())
			if rel, ok := updParseReleaseJSON(body, installer); ok {
				if running, ok := updParseVersion(updRunningVersion()); ok && updIsNewer(&rel, running) {
					release = rel
					newer = true
				}
			}
		}
		updBusy.Store(false)
		if automatic {
			if answered && newer && updAutoEnabled(l) && updBotStaged() == "" {
				updBeginInstall(l, &release, true)
			}
			return
		}
		if !answered {
			_, _ = mygo.Dialog.Message(mygo.MessageOptions{
				Type: mygo.MessageWarning, Title: "NanoCast",
				Message: "NanoCast could not reach GitHub to check for updates.",
			})
			return
		}
		if !newer {
			_, _ = mygo.Dialog.Message(mygo.MessageOptions{
				Type: mygo.MessageInfo, Title: "NanoCast",
				Message: "NanoCast " + updRunningVersion() + " is up to date.",
			})
			return
		}
		exe, _ := os.Executable()
		installer := updIsInstall(exe, updLocalAppData())
		if staged := updBotStaged(); staged != "" && updReleaseAlreadyStaged(staged, installer, &release) {
			updPromptStagedUpdate(l)
			return
		}
		res, err := mygo.Dialog.Message(mygo.MessageOptions{
			Type:         mygo.MessageInfo,
			Title:        "NanoCast",
			Message:      fmt.Sprintf("NanoCast %s is available (you have %s).\n\nInstall it now?", release.versionText, updRunningVersion()),
			Buttons:      []string{"Yes", "No"},
			CancelButton: 1,
		})
		if err == nil && res.Button == 0 {
			updBeginInstall(l, &release, false)
		}
	}()
}

func updCheckForUpdates(l *launcher) {
	if updBotStaged() != "" {
		updPromptStagedUpdate(l)
		return
	}
	if updBusy.Load() || updBotInstalling() {
		msg := "NanoCast is already checking for updates."
		if updBotInstalling() {
			msg = "NanoCast is already downloading an update."
		}
		_, _ = mygo.Dialog.Message(mygo.MessageOptions{Type: mygo.MessageInfo, Title: "NanoCast", Message: msg})
		return
	}
	updStartUpdateCheck(l, false)
}

func updPromptStagedUpdate(l *launcher) {
	staged := updBotStaged()
	if pending := updBotPending(); pending != "" {
		res, err := mygo.Dialog.Message(mygo.MessageOptions{
			Type:         mygo.MessageInfo,
			Title:        "NanoCast",
			Message:      "NanoCast " + staged + " has been downloaded and will install when NanoCast quits.\n\nQuit and install now?",
			Buttons:      []string{"Yes", "No"},
			CancelButton: 1,
		})
		if err == nil && res.Button == 0 {
			if l.quit != nil {
				l.quit()
			} else {
				mygo.App.Quit()
			}
		}
		return
	}
	res, err := mygo.Dialog.Message(mygo.MessageOptions{
		Type:         mygo.MessageInfo,
		Title:        "NanoCast",
		Message:      "NanoCast " + staged + " is installed. The new version starts the next time you open NanoCast.\n\nRestart now?",
		Buttons:      []string{"Yes", "No"},
		CancelButton: 1,
	})
	if err == nil && res.Button == 0 {
		mygo.App.Relaunch()
	}
}

func updBeginInstall(l *launcher, release *updRelease, automatic bool) {
	if !updBusy.CompareAndSwap(false, true) {
		return
	}
	exe, _ := os.Executable()
	updateDir := updUpdateDir(updLocalAppData())
	installer := updIsInstall(exe, updLocalAppData())
	if exe == "" || updateDir == "" || (!installer && !updFolderWritable(updFolderOf(exe))) {
		updBusy.Store(false)
		if automatic {
			return
		}
		_, _ = mygo.Dialog.Message(mygo.MessageOptions{
			Type:    mygo.MessageInfo,
			Title:   "NanoCast",
			Message: "NanoCast cannot replace its executable because its folder is not writable.\n\nOpening the release page instead.",
		})
		_ = mygo.Shell.OpenExternal(updReleasePage(release))
		return
	}
	updBotSetInstalling(true)
	go func() {
		defer updBusy.Store(false)
		defer updBotSetInstalling(false)
		var outPath, errText string
		needsPage := false
		ok := false
		if installer {
			ok = updPrepareInstallerUpdate(release, updateDir, &outPath, &errText)
		} else {
			ok = updPrepareAndSwap(release, updateDir, exe, &errText, &needsPage)
		}
		if automatic {
			if !ok {
				return
			}
			updBotSetStaged(release.versionText)
			if installer {
				updBotSetPending(outPath)
				marker := updPendingInstallerMarkerPath(updateDir)
				if strings.HasSuffix(strings.ToLower(outPath), ".msi") {
					marker = updPendingMsiMarkerPath(updateDir)
				}
				updWriteMarker(marker, release.versionText)
				if updBotNotifyOnce(release.versionText) {
					updNotify(updUpdateReadyTitle, updAutoInstallerBalloonText(release.versionText))
				}
			} else if updBotNotifyOnce(release.versionText) {
				updNotify(updUpdateReadyTitle, updAutoPortableBalloonText(release.versionText))
			}
			return
		}
		if ok {
			updBotSetStaged(release.versionText)
			if installer {
				updBotSetPending(outPath)
				marker := updPendingInstallerMarkerPath(updateDir)
				if strings.HasSuffix(strings.ToLower(outPath), ".msi") {
					marker = updPendingMsiMarkerPath(updateDir)
				}
				updWriteMarker(marker, release.versionText)
				if l.quit != nil {
					l.quit()
				} else {
					mygo.App.Quit()
				}
				return
			}
			res, err := mygo.Dialog.Message(mygo.MessageOptions{
				Type:         mygo.MessageInfo,
				Title:        "NanoCast",
				Message:      "NanoCast " + release.versionText + " is installed. The new version starts the next time you open NanoCast.\n\nRestart now?",
				Buttons:      []string{"Yes", "No"},
				CancelButton: 1,
			})
			if err == nil && res.Button == 0 {
				mygo.App.Relaunch()
			}
			return
		}
		if needsPage {
			_, _ = mygo.Dialog.Message(mygo.MessageOptions{
				Type:    mygo.MessageWarning,
				Title:   "NanoCast",
				Message: "NanoCast could not install the update.\n\n" + errText + "\n\nOpening the release page instead.",
			})
			_ = mygo.Shell.OpenExternal(updReleasePage(release))
		} else {
			_, _ = mygo.Dialog.Message(mygo.MessageOptions{
				Type:    mygo.MessageError,
				Title:   "NanoCast",
				Message: "The update failed.\n\n" + errText,
			})
		}
	}()
}
