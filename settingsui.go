package main

import (
	"os"
	"path/filepath"
	"strings"

	"github.com/egoist/mygo"
	s "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
)

const (
	suiWindowWidth  = 820
	suiWindowHeight = 668
)

var (
	suiSettingsIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M12.22 2h-.44a2 2 0 0 0-2 2v.18a2 2 0 0 1-1 1.73l-.43.25a2 2 0 0 1-2 0l-.15-.08a2 2 0 0 0-2.73.73l-.22.38a2 2 0 0 0 .73 2.73l.15.1a2 2 0 0 1 1 1.72v.51a2 2 0 0 1-1 1.74l-.15.09a2 2 0 0 0-.73 2.73l.22.38a2 2 0 0 0 2.73.73l.15-.08a2 2 0 0 1 2 0l.43.25a2 2 0 0 1 1 1.73V20a2 2 0 0 0 2 2h.44a2 2 0 0 0 2-2v-.18a2 2 0 0 1 1-1.73l.43-.25a2 2 0 0 1 2 0l.15.08a2 2 0 0 0 2.73-.73l.22-.39a2 2 0 0 0-.73-2.73l-.15-.08a2 2 0 0 1-1-1.74v-.5a2 2 0 0 1 1-1.74l.15-.09a2 2 0 0 0 .73-2.73l-.22-.38a2 2 0 0 0-2.73-.73l-.15.08a2 2 0 0 1-2 0l-.43-.25a2 2 0 0 1-1-1.73V4a2 2 0 0 0-2-2z"/><circle cx="12" cy="12" r="3"/></svg>`))
	suiAliasesIcon  = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><line x1="4" x2="20" y1="9" y2="9"/><line x1="4" x2="20" y1="15" y2="15"/><line x1="10" x2="8" y1="3" y2="21"/><line x1="16" x2="14" y1="3" y2="21"/></svg>`))
	suiLinksIcon    = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M10 13a5 5 0 0 0 7.54.54l3-3a5 5 0 0 0-7.07-7.07l-1.72 1.71"/><path d="M14 11a5 5 0 0 0-7.54-.54l-3 3a5 5 0 0 0 7.07 7.07l1.71-1.71"/></svg>`))
	suiGeneralIcon  = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="12" r="3"/><path d="M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 1 1-2.83 2.83l-.06-.06a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 1 1-4 0v-.09A1.65 1.65 0 0 0 9 19.4a1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 1 1-2.83-2.83l.06-.06a1.65 1.65 0 0 0 .33-1.82 1.65 1.65 0 0 0-1.51-1H3a2 2 0 1 1 0-4h.09A1.65 1.65 0 0 0 4.6 9a1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 1 1 2.83-2.83l.06.06a1.65 1.65 0 0 0 1.82.33H9a1.65 1.65 0 0 0 1-1.51V3a2 2 0 1 1 4 0v.09a1.65 1.65 0 0 0 1 1.51 1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 1 1 2.83 2.83l-.06.06a1.65 1.65 0 0 0-.33 1.82V9a1.65 1.65 0 0 0 1.51 1H21a2 2 0 1 1 0 4h-.09a1.65 1.65 0 0 0-1.51 1z"/></svg>`))
	suiHotkeysIcon  = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><rect width="20" height="16" x="2" y="4" rx="2"/><path d="M6 8h.01M10 8h.01M14 8h.01M18 8h.01M8 12h.01M12 12h.01M16 12h.01M7 16h10"/></svg>`))
	suiFeaturesIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="m12 3-1.9 5.8a2 2 0 0 1-1.3 1.3L3 12l5.8 1.9a2 2 0 0 1 1.3 1.3L12 21l1.9-5.8a2 2 0 0 1 1.3-1.3L21 12l-5.8-1.9a2 2 0 0 1-1.3-1.3Z"/></svg>`))
	suiAIIcon       = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M12 8V4H8"/><rect width="16" height="12" x="4" y="8" rx="2"/><path d="M2 14h2M20 14h2M15 13v2M9 13v2"/></svg>`))
	suiAdvancedIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M12.22 2h-.44a2 2 0 0 0-2 2v.18a2 2 0 0 1-1 1.73l-.43.25a2 2 0 0 1-2 0l-.15-.08a2 2 0 0 0-2.73.73l-.22.38a2 2 0 0 0 .73 2.73l.15.1a2 2 0 0 1 1 1.72v.51a2 2 0 0 1-1 1.74l-.15.09a2 2 0 0 0-.73 2.73l.22.38a2 2 0 0 0 2.73.73l.15-.08a2 2 0 0 1 2 0l.43.25a2 2 0 0 1 1 1.73V20a2 2 0 0 0 2 2h.44a2 2 0 0 0 2-2v-.18a2 2 0 0 1 1-1.73l.43-.25a2 2 0 0 1 2 0l.15.08a2 2 0 0 0 2.73-.73l.22-.39a2 2 0 0 0-.73-2.73l-.15-.08a2 2 0 0 1-1-1.74v-.5a2 2 0 0 1 1-1.74l.15-.09a2 2 0 0 0 .73-2.73l-.22-.38a2 2 0 0 0-2.73-.73l-.15.08a2 2 0 0 1-2 0l-.43-.25a2 2 0 0 1-1-1.73V4a2 2 0 0 0-2-2z"/><circle cx="12" cy="12" r="3"/></svg>`))
)

var (
	suiRootStyle = s.Of(s.Direction(s.Horizontal), s.Width(s.Fill), s.Height(s.Fill), s.Background(s.Hex("#1f1f1f")))

	suiSidebarStyle = s.Of(
		s.Width(212), s.Height(s.Fill), s.NoShrink(true),
		s.Background(s.Hex("#18181a")), s.Padding(10, 8),
	)

	suiMainStyle = s.Of(s.Grow(1), s.Height(s.Fill), s.MinWidth(0))

	suiPageStyle = s.Of(s.Width(s.Fill), s.Padding(24, 28, 16, 28), s.Gap(18))

	suiTitleStyle = s.Of(s.FontSize(22), s.FontWeight(s.Semibold))

	suiSectionHeaderStyle = s.Of(s.FontSize(12), s.FontWeight(s.Semibold), s.TextColor(s.Palette.TextMuted), s.Padding(2, 0))

	suiCardStyle = s.Of(
		s.Background(s.Hex("#262628")), s.Radius(10),
		s.BorderWidth(1), s.BorderColor(s.Palette.Border), s.Padding(0, 4),
	)

	suiRowStyle = s.Of(
		s.Direction(s.Horizontal), s.Align(s.Center), s.Gap(16),
		s.Padding(12, 12), s.Width(s.Fill),
	)

	suiRowTitleStyle = s.Of(s.FontSize(14))
	suiRowDescStyle  = s.Of(s.FontSize(12), s.TextColor(s.Palette.TextMuted))
	suiErrorStyle    = s.Of(s.FontSize(12), s.TextColor(s.Palette.Danger))

	suiFooterStyle = s.Of(
		s.Direction(s.Horizontal), s.Align(s.Center), s.Justify(s.End),
		s.Gap(8), s.Padding(12, 28, 14, 28),
	)

	suiFieldStyle = s.Of(
		s.Direction(s.Horizontal), s.Align(s.Center),
		s.Width(210), s.Height(32), s.Padding(0, 10), s.Radius(6),
		s.Background(s.Palette.Surface), s.BorderWidth(1), s.BorderColor(s.Palette.Border),
		s.Hover(s.BorderColor(s.Palette.BorderStrong)),
		s.Focused(s.BorderColor(s.Palette.Accent)),
	)

	suiInputStyle = s.Of(s.Width(240), s.Height(32))
)

// ---- Feature registration ---------------------------------------------------

func init() {
	registerFeature(feature{
		name: "settings",
		commands: func(l *launcher) []command {
			return []command{
				{
					id: "nanocast:settings", title: "NanoCast Settings",
					keywords: "settings preferences options config",
					icon:     suiSettingsIcon,
					run: func() error {
						openSettingsUI(l)
						return nil
					},
				},
				{
					id: "nanocast:edit-aliases", title: "Edit Aliases",
					keywords: "aliases shortcuts",
					icon:     suiAliasesIcon,
					run: func() error {
						openListEditorUI(l, suiTabAliases)
						return nil
					},
				},
				{
					id: "nanocast:edit-quicklinks", title: "Edit Quicklinks",
					keywords: "quicklinks links",
					icon:     suiLinksIcon,
					run: func() error {
						openListEditorUI(l, suiTabQuicklinks)
						return nil
					},
				},
			}
		},
		trayItems: func(l *launcher) []*mygo.MenuItem {
			return []*mygo.MenuItem{
				{Label: "Settings...", Click: func(*mygo.MenuItem, *mygo.Window) { openSettingsUI(l) }},
			}
		},
	})
}

// ---- Settings window state --------------------------------------------------

var settingsWindowOpen *settingsWindow

type settingsWindow struct {
	l     *launcher
	store settingsUIStore
	win   *mygo.Window
	close func()

	page          *ui.Signal[string]
	startAtLogin  *ui.Signal[bool]
	hotkey        *ui.Signal[string]
	clipHotkey    *ui.Signal[string]
	uninstallKey  *ui.Signal[string]
	checkUpdates  *ui.Signal[bool]
	confirmSystem *ui.Signal[bool]
	snippetKw     *ui.Signal[bool]
	clipHistory   *ui.Signal[bool]
	extensions    *ui.Signal[bool]
	quickActions  *ui.Signal[bool]
	camera        *ui.Signal[bool]
	dictation     *ui.Signal[bool]
	langText      *ui.Signal[string]
	speech        *ui.Signal[suiSpeechStatus]
	aiEnabled     *ui.Signal[bool]
	aiProvider    *ui.Signal[string]
	aiModel       *ui.Signal[string]
	aiBaseURL     *ui.Signal[string]
	mcpEnabled    *ui.Signal[bool]
	syncEnabled   *ui.Signal[bool]
	syncFolder    *ui.Signal[string]

	errHotkey    *ui.Signal[string]
	errClip      *ui.Signal[string]
	errUninstall *ui.Signal[string]
	errLanguage  *ui.Signal[string]
	errAIBaseURL *ui.Signal[string]
	footerErr    *ui.Signal[string]

	apiKeyOpen     *ui.Signal[bool]
	apiKey         *ui.Signal[string]
	apiKeyErr      *ui.Signal[string]
	apiKeyProvider *ui.Signal[string]

	languages   []suiLanguage
	loaded      suiValues
	loadedLogin bool
}

func newSettingsWindow(l *launcher, store settingsUIStore) *settingsWindow {
	_ = store.Reload()
	v := loadSUIValues(store)
	login := settingsUIStartAtLoginHook()
	w := &settingsWindow{
		l:              l,
		store:          store,
		loaded:         v,
		loadedLogin:    login,
		page:           ui.NewSignal("general"),
		startAtLogin:   ui.NewSignal(login),
		hotkey:         ui.NewSignal(v.hotkey),
		clipHotkey:     ui.NewSignal(v.clipboardHotkey),
		uninstallKey:   ui.NewSignal(v.uninstallKey),
		checkUpdates:   ui.NewSignal(v.checkUpdates),
		confirmSystem:  ui.NewSignal(v.confirmSystemCommands),
		snippetKw:      ui.NewSignal(v.snippetKeywords),
		clipHistory:    ui.NewSignal(v.clipboardHistory),
		extensions:     ui.NewSignal(v.extensionsEnabled),
		quickActions:   ui.NewSignal(v.quickActionsEnabled),
		camera:         ui.NewSignal(v.cameraEnabled),
		dictation:      ui.NewSignal(v.dictationEnabled),
		aiEnabled:      ui.NewSignal(v.aiEnabled),
		aiProvider:     ui.NewSignal(v.aiProvider),
		aiModel:        ui.NewSignal(v.aiModel),
		aiBaseURL:      ui.NewSignal(v.aiBaseURL),
		mcpEnabled:     ui.NewSignal(v.mcpEnabled),
		syncEnabled:    ui.NewSignal(v.syncEnabled),
		syncFolder:     ui.NewSignal(v.syncFolder),
		errHotkey:      ui.NewSignal(""),
		errClip:        ui.NewSignal(""),
		errUninstall:   ui.NewSignal(""),
		errLanguage:    ui.NewSignal(""),
		errAIBaseURL:   ui.NewSignal(""),
		footerErr:      ui.NewSignal(""),
		apiKeyOpen:     ui.NewSignal(false),
		apiKey:         ui.NewSignal(""),
		apiKeyErr:      ui.NewSignal(""),
		apiKeyProvider: ui.NewSignal(v.aiProvider),
		close:          func() {},
	}
	w.languages = settingsUIDictationLanguagesHook(v.dictationLanguage)
	w.langText = ui.NewSignal(suiLanguageOptionForTag(v.dictationLanguage, w.languages))
	w.speech = ui.NewSignal(settingsUISpeechPackStatusHook(w.currentLanguageTag()))
	return w
}

func openSettingsUI(l *launcher) {
	if settingsWindowOpen != nil {
		if win := settingsWindowOpen.win; win != nil {
			win.Show()
			win.Focus()
		}
		return
	}
	w := newSettingsWindow(l, settingsUINewStore(l))
	win := mygo.NewWindow(mygo.WindowOptions{
		Title:           "NanoCast Settings",
		Width:           suiWindowWidth,
		Height:          suiWindowHeight,
		MinWidth:        720,
		MinHeight:       560,
		BackgroundColor: "#1f1f1f",
		Content:         ui.View(w.view),
	})
	w.win = win
	w.close = func() { win.Close() }
	settingsWindowOpen = w
	win.OnClosed(func() {
		if settingsWindowOpen == w {
			settingsWindowOpen = nil
		}
		w.win = nil
		w.close = func() {}
	})
}

func (w *settingsWindow) cancel() {
	if w.close != nil {
		w.close()
	}
}

func (w *settingsWindow) currentLanguageTag() string {
	return suiLanguageTagFor(w.langText.Peek(), w.languages)
}

func (w *settingsWindow) refreshSpeechStatus() {
	w.speech.Set(settingsUISpeechPackStatusHook(w.currentLanguageTag()))
}

func (w *settingsWindow) collect() suiValues {
	return suiValues{
		hotkey:                w.hotkey.Peek(),
		clipboardHotkey:       w.clipHotkey.Peek(),
		uninstallKey:          w.uninstallKey.Peek(),
		checkUpdates:          w.checkUpdates.Peek(),
		confirmSystemCommands: w.confirmSystem.Peek(),
		snippetKeywords:       w.snippetKw.Peek(),
		clipboardHistory:      w.clipHistory.Peek(),
		syncEnabled:           w.syncEnabled.Peek(),
		syncFolder:            w.syncFolder.Peek(),
		extensionsEnabled:     w.extensions.Peek(),
		quickActionsEnabled:   w.quickActions.Peek(),
		cameraEnabled:         w.camera.Peek(),
		mcpEnabled:            w.mcpEnabled.Peek(),
		dictationEnabled:      w.dictation.Peek(),
		dictationLanguage:     w.currentLanguageTag(),
		aiEnabled:             w.aiEnabled.Peek(),
		aiProvider:            w.aiProvider.Peek(),
		aiModel:               w.aiModel.Peek(),
		aiBaseURL:             w.aiBaseURL.Peek(),
	}.normalized()
}

func (w *settingsWindow) commit(closeAfter bool) bool {
	draft := w.collect()
	w.footerErr.Set("")
	if draft.dictationLanguage != "" && draft.dictationLanguage != w.loaded.dictationLanguage &&
		!suiValidLocaleTag(draft.dictationLanguage) {
		w.errLanguage.Set("Select a dictation language from the list.")
		w.page.Set("features")
		return false
	}
	w.errLanguage.Set("")
	issues := validateSUIValues(draft)
	if issues.ok() {
		if draft.hotkey != "" && !settingsUIHotkeyFreeHook(draft.hotkey) {
			issues.hotkey = "That hotkey is taken by another app."
		}
		if draft.clipboardHistory && draft.clipboardHotkey != "" && !settingsUIHotkeyFreeHook(draft.clipboardHotkey) {
			issues.clipboardHotkey = "That hotkey is taken by another app."
		}
	}
	w.errHotkey.Set(issues.hotkey)
	w.errClip.Set(issues.clipboardHotkey)
	w.errUninstall.Set(issues.uninstallKey)
	w.errAIBaseURL.Set(issues.aiBaseURL)
	if !issues.ok() {
		if issues.hotkey != "" || issues.clipboardHotkey != "" || issues.uninstallKey != "" {
			w.page.Set("hotkeys")
		} else {
			w.page.Set("ai")
		}
		return false
	}
	changed := applySUIValues(w.store, w.loaded, draft)
	if changed {
		if err := w.store.Save(); err != nil {
			w.footerErr.Set("Couldn't write settings.ini.")
			_ = w.store.Reload()
			return false
		}
	}
	w.loaded = draft
	if changed {
		settingsUISettingsChangedHook()
	}
	loginNow := w.startAtLogin.Peek()
	if loginNow != w.loadedLogin {
		if err := settingsUISetStartAtLoginHook(loginNow); err != nil {
			w.footerErr.Set("Couldn't change the start at login setting.")
			return false
		}
		w.loadedLogin = loginNow
	}
	if closeAfter {
		w.cancel()
	}
	return true
}

func (w *settingsWindow) openAPIKeyDialog() {
	if !w.commit(false) {
		return
	}
	w.apiKeyProvider.Set(w.aiProvider.Peek())
	w.apiKey.Set("")
	w.apiKeyErr.Set("")
	w.apiKeyOpen.Set(true)
}

func (w *settingsWindow) saveAPIKey() {
	provider := w.apiKeyProvider.Peek()
	key := strings.TrimSpace(w.apiKey.Peek())
	if err := saveAIKey(provider, key); err != nil {
		w.apiKeyErr.Set(err.Error())
		return
	}
	w.apiKeyErr.Set("")
	w.apiKey.Set("")
	w.apiKeyOpen.Set(false)
}

// ---- View -------------------------------------------------------------------

func (w *settingsWindow) view() {
	c := ui.Current()
	applySUITheme(c)
	ui.Shortcut(0, ui.KeyEscape, w.cancel)
	ui.Watch(w.langText.Get, func(_, _ string) { w.refreshSpeechStatus() })
	ui.Watch(w.page.Get, func(page, _ string) {
		if page == "features" {
			w.refreshSpeechStatus()
		}
	})

	ui.Row().Style(suiRootStyle).Children(func() {
		ui.Sidebar(w.page, func() {
			ui.SidebarItem("general", suiGeneralIcon, "General")
			ui.SidebarItem("hotkeys", suiHotkeysIcon, "Hotkeys")
			ui.SidebarItem("features", suiFeaturesIcon, "Features")
			ui.SidebarItem("ai", suiAIIcon, "AI")
			ui.SidebarItem("advanced", suiAdvancedIcon, "Advanced")
		}).Style(suiSidebarStyle)
		ui.Column().Style(suiMainStyle).Children(func() {
			ui.ScrollView().Style(s.Grow(1), s.Height(0)).Children(func() {
				ui.Show(func() bool { return w.page.Get() == "general" }, w.generalPage)
				ui.Show(func() bool { return w.page.Get() == "hotkeys" }, w.hotkeysPage)
				ui.Show(func() bool { return w.page.Get() == "features" }, w.featuresPage)
				ui.Show(func() bool { return w.page.Get() == "ai" }, w.aiPage)
				ui.Show(func() bool { return w.page.Get() == "advanced" }, w.advancedPage)
			})
			ui.Divider()
			ui.Row().Style(suiFooterStyle).Children(func() {
				ui.Text(func() string { return w.footerErr.Get() }).Style(suiErrorStyle, s.Grow(1))
				ui.Button("Cancel").OnClick(w.cancel)
				ui.PrimaryButton("OK").OnClick(func() { w.commit(true) })
			})
		})
	})
	w.apiKeyDialog()
}

func suiPage(title string, content func()) {
	ui.Column().Style(suiPageStyle).Children(func() {
		ui.Text(title).Style(suiTitleStyle)
		content()
	})
}

func suiSection(title string, child func()) {
	ui.Column().Style(s.Gap(8)).Children(func() {
		ui.Text(title).Style(suiSectionHeaderStyle)
		ui.Column().Style(suiCardStyle).Children(child)
	})
}

func suiDivider() {
	ui.Divider().Style(s.Margin(0, 12))
}

func suiToggleRow(title, desc string, on *ui.Signal[bool]) {
	ui.Row().Style(suiRowStyle, s.Reverse(true)).Children(func() {
		ui.Switch(on, "").Label(title)
		ui.Column().Style(s.Grow(1), s.Gap(2)).Children(func() {
			ui.Text(title).Style(suiRowTitleStyle)
			ui.Text(desc).Style(suiRowDescStyle)
		})
	})
}

func suiControlRow(title, desc string, err *ui.Signal[string], control func()) {
	ui.Row().Style(suiRowStyle, s.Reverse(true)).Children(func() {
		control()
		ui.Column().Style(s.Grow(1), s.Gap(2)).Children(func() {
			ui.Text(title).Style(suiRowTitleStyle)
			if err != nil {
				ui.Show(func() bool { return err.Get() != "" },
					func() { ui.Text(func() string { return err.Get() }).Style(suiErrorStyle) },
					func() { ui.Text(desc).Style(suiRowDescStyle) })
			} else {
				ui.Text(desc).Style(suiRowDescStyle)
			}
		})
	})
}

func suiButtonRow(title, desc, buttonLabel string, onClick func()) {
	ui.Row().Style(suiRowStyle).Children(func() {
		ui.Column().Style(s.Grow(1), s.Gap(2)).Children(func() {
			ui.Text(title).Style(suiRowTitleStyle)
			ui.Text(desc).Style(suiRowDescStyle)
		})
		ui.Button(buttonLabel).OnClick(onClick)
	})
}

func suiTextInput(sig *ui.Signal[string], label, placeholder string, width float32) *ui.TextInputElement {
	t := ui.TextInput(sig)
	t.Placeholder(placeholder)
	t.Label(label)
	t.Style(s.Width(width), s.Height(32))
	return t
}

func (w *settingsWindow) keycapField(title, placeholder string, sig, errSig *ui.Signal[string], allowWin bool) ui.Element {
	return ui.Box().Style(suiFieldStyle).Focusable().Role(ui.RoleButton).Label(title).
		OnKey(func(k ui.KeyEvent) bool {
			if k.Key == ui.KeyUnknown {
				// C++ settingsui listens for a lone Win key on the launcher
				// hotkey field through the low-level hook; the recorder's raw
				// key event carries the same Super key code.
				if allowWin && (k.Code == ui.CodeSuperLeft || k.Code == ui.CodeSuperRight) {
					sig.Set("Win")
					if errSig != nil {
						errSig.Set("")
					}
					return true
				}
				return false
			}
			if (k.Key == ui.KeyTab || k.Key == ui.KeyEscape) && k.Mods == 0 {
				return false
			}
			if text := formatSUIHotkey(k.Mods, k.Key); text != "" {
				sig.Set(text)
				if errSig != nil {
					errSig.Set("")
				}
			}
			return true
		}).
		Children(func() {
			ui.Text(func() string {
				if v := sig.Get(); v != "" {
					return v
				}
				return placeholder
			}).Style(s.Dynamic(func() s.Attr {
				if sig.Get() == "" {
					return s.TextColor(s.Palette.TextMuted)
				}
				return s.Attr{}
			}))
		})
}

func (w *settingsWindow) keycapRow(title, desc, placeholder, clearLabel string, sig, err *ui.Signal[string], allowWin bool) {
	suiControlRow(title, desc, err, func() {
		ui.Row().Style(s.Gap(8), s.NoShrink(true)).Children(func() {
			w.keycapField(title, placeholder, sig, err, allowWin)
			ui.Button("Clear").Label(clearLabel).OnClick(func() {
				sig.Set("")
				if err != nil {
					err.Set("")
				}
			})
		})
	})
}

func (w *settingsWindow) generalPage() {
	suiPage("General", func() {
		suiSection("Startup", func() {
			suiToggleRow("Start at login", "Open NanoCast in the background when you sign in.", w.startAtLogin)
			suiDivider()
			suiToggleRow("Check for updates automatically", "Download a newer release from GitHub (twice a day) and install it on quit or next launch.", w.checkUpdates)
		})
		suiSection("Behavior", func() {
			suiToggleRow("Confirm before system commands", "Ask before Shut Down, Restart, Sign Out and Empty Recycle Bin.", w.confirmSystem)
			suiDivider()
			suiToggleRow("Expand snippet keywords while typing", "Type a snippet's keyword in any app to paste its text.", w.snippetKw)
			suiDivider()
			suiToggleRow("Record clipboard history", "Keep what you copy so you can search and paste it later.", w.clipHistory)
		})
		suiSection("Setup", func() {
			suiButtonRow("Welcome screen", "Revisit setup for the hotkey, launch at login and importing from Raycast.", "Show welcome screen", func() {
				settingsUIOpenOnboardingHook()
			})
		})
	})
}

func (w *settingsWindow) hotkeysPage() {
	suiPage("Hotkeys", func() {
		suiSection("Shortcuts", func() {
			w.keycapRow("Launcher hotkey", "Win alone replaces Start. Ctrl+Esc opens Start.",
				"Alt+Space (or Ctrl+Alt+Space if taken)", "Clear launcher hotkey", w.hotkey, w.errHotkey, true)
			suiDivider()
			w.keycapRow("Clipboard hotkey", "Opens Clipboard History directly.",
				"None", "Clear clipboard hotkey", w.clipHotkey, w.errClip, false)
			suiDivider()
			w.keycapRow("Uninstall key", "Uninstalls the selected app (asks first).",
				"Off", "Clear uninstall key", w.uninstallKey, w.errUninstall, false)
		})
	})
}

func (w *settingsWindow) featuresPage() {
	suiPage("Features", func() {
		suiSection("Commands", func() {
			suiToggleRow("Enable Extensions", "Run installed Raycast extensions.", w.extensions)
			suiDivider()
			suiToggleRow("Enable Quick actions", "Act on the text selected in the previous app.", w.quickActions)
			suiDivider()
			suiToggleRow("Enable Camera", "Live webcam preview; take a photo to the clipboard.", w.camera)
		})
		suiSection("Dictation", func() {
			suiToggleRow("Enable Dictation", "Speak to type, with Windows speech recognition.", w.dictation)
			suiDivider()
			suiControlRow("Language", "Search by name or language code.", w.errLanguage, func() {
				ui.Combobox(w.langText, func() []string {
					out := make([]string, len(w.languages))
					for i, l := range w.languages {
						out[i] = suiLanguageOption(l)
					}
					return out
				}).Placeholder("Search by name or language code").Label("Language").Style(s.Width(240))
			})
			suiDivider()
			ui.Row().Style(suiRowStyle).Children(func() {
				ui.Column().Style(s.Grow(1), s.Gap(2)).Children(func() {
					ui.Text("Speech pack").Style(suiRowTitleStyle)
					ui.Text(func() string { return w.speech.Get().Desc }).Style(suiRowDescStyle)
				})
				ui.Button(func() string { return w.speech.Get().Label }).
					Disabled(func() bool { return !w.speech.Get().Enabled }).
					OnClick(func() {
						st := w.speech.Peek()
						if !st.Enabled {
							return
						}
						tag := w.currentLanguageTag()
						if err := settingsUIInstallSpeechPackHook(tag); err != nil {
							w.speech.Set(suiSpeechStatus{
								Label:   "Retry",
								Desc:    "Could not start the Windows speech pack installer.",
								Enabled: true,
							})
							return
						}
						w.speech.Set(settingsUISpeechPackStatusHook(tag))
					})
			})
		})
	})
}

func (w *settingsWindow) aiPage() {
	suiPage("AI", func() {
		suiSection("Model", func() {
			suiToggleRow("Enable AI", "Chat with a model and run AI quick actions.", w.aiEnabled)
			suiDivider()
			suiControlRow("Provider", "Anthropic, or any OpenAI-compatible API.", nil, func() {
				ui.SelectNamed(w.aiProvider, []string{"openai-compatible", "anthropic"}, func(v string) string {
					if v == "anthropic" {
						return "Anthropic"
					}
					return "OpenAI-compatible"
				}).Label("Provider").Style(s.Width(240))
			})
			suiDivider()
			suiControlRow("Model", "The model name your provider expects.", nil, func() {
				suiTextInput(w.aiModel, "Model", "gpt-4o-mini", 240)
			})
			suiDivider()
			suiControlRow("Base URL", "Empty uses the provider's default.", w.errAIBaseURL, func() {
				ui.TextInput(w.aiBaseURL).Placeholder(func() string {
					if w.aiProvider.Get() == "anthropic" {
						return "https://api.anthropic.com"
					}
					return "https://api.openai.com/v1"
				}).Label("Base URL").Style(s.Width(300), s.Height(32))
			})
			suiDivider()
			suiButtonRow("API key", "Stored encrypted with Windows DPAPI, never in settings.ini.", "Set API key...", w.openAPIKeyDialog)
		})
		suiSection("Tools", func() {
			suiToggleRow("Enable MCP servers", "Servers run only when you connect one.", w.mcpEnabled)
			suiDivider()
			suiButtonRow("Server list", "mcp.json, in Claude Desktop's mcpServers format.", "Open mcp.json", func() {
				path := filepath.Join(w.l.configDir, "mcp.json")
				if _, err := os.Stat(path); os.IsNotExist(err) {
					_ = ensureDir(w.l.configDir)
					_ = os.WriteFile(path, []byte("{\n  \"mcpServers\": {}\n}\n"), 0o644)
				}
				_ = settingsUIOpenPathHook(path)
			})
		})
	})
}

func (w *settingsWindow) advancedPage() {
	suiPage("Advanced", func() {
		suiSection("Sync", func() {
			suiToggleRow("Enable Sync", "Keep PCs in step through a synced folder.", w.syncEnabled)
			suiDivider()
			suiControlRow("Sync folder", "OneDrive, Dropbox or similar.", nil, func() {
				ui.Row().Style(s.Gap(8), s.NoShrink(true)).Children(func() {
					suiTextInput(w.syncFolder, "Sync folder", "Choose a folder", 200)
					ui.Button("Browse...").Label("Browse for sync folder").OnClick(func() {
						chosen, ok := settingsUIChooseFolderHook()
						if !ok || chosen == "" {
							return
						}
						w.syncFolder.Set(chosen)
						w.syncEnabled.Set(true)
					})
				})
			})
		})
		suiSection("Files", func() {
			suiButtonRow("Settings file", "Every option, with comments that explain it.", "Open settings.ini", func() {
				_ = settingsUIOpenPathHook(filepath.Join(w.l.configDir, "settings.ini"))
			})
			suiDivider()
			suiButtonRow("Data folder", "Snippets, notes, chats and extensions.", "Open data folder", func() {
				_ = ensureDir(w.l.configDir)
				_ = settingsUIOpenPathHook(w.l.configDir)
			})
			suiDivider()
			suiButtonRow("Aliases", "Short names for apps and commands.", "Edit aliases...", func() {
				openListEditorUI(w.l, suiTabAliases)
			})
			suiDivider()
			suiButtonRow("Quicklinks", "Links and paths that open from the launcher.", "Edit quicklinks...", func() {
				openListEditorUI(w.l, suiTabQuicklinks)
			})
		})
		ui.Text("Favorites, custom commands and per-command hotkeys are edited in settings.ini for now.").
			Style(suiRowDescStyle)
	})
}

func (w *settingsWindow) apiKeyDialog() {
	ui.Dialog(w.apiKeyOpen, func(panel ui.Element) {
		panel.Style(s.Width(420), s.Gap(12))
		ui.Text("Set AI API key").Style(s.FontSize(16), s.FontWeight(s.Semibold))
		ui.Text(func() string {
			if w.apiKeyProvider.Get() == "anthropic" {
				return "Anthropic API key"
			}
			return "OpenAI-compatible API key"
		}).Style(suiRowDescStyle)
		ui.TextInput(w.apiKey).Password(true).OnSubmit(w.saveAPIKey).Label("API key").Style(s.Width(s.Fill), s.Height(32))
		ui.Show(func() bool { return w.apiKeyErr.Get() != "" }, func() {
			ui.Text(func() string { return w.apiKeyErr.Get() }).Style(suiErrorStyle)
		})
		ui.Row().Style(s.Justify(s.End), s.Gap(8)).Children(func() {
			ui.Button("Cancel").Label("Cancel API key").OnClick(func() { w.apiKeyOpen.Set(false) })
			ui.PrimaryButton("Save").Label("Save API key").OnClick(w.saveAPIKey)
		})
	})
}
