package main

func windowPerformCommand(l *launcher, c wlCommand) {
	wlPerformImpl(l, c, nil)
}

type windowCommandSpec struct {
	id    string
	title string
	cmd   wlCommand
}

var windowCommandSpecs = []windowCommandSpec{
	{"nanocast:window-left-half", "Left Half", wlLeftHalf},
	{"nanocast:window-right-half", "Right Half", wlRightHalf},
	{"nanocast:window-top-half", "Top Half", wlTopHalf},
	{"nanocast:window-bottom-half", "Bottom Half", wlBottomHalf},
	{"nanocast:window-top-left-quarter", "Top Left Quarter", wlTopLeftQuarter},
	{"nanocast:window-top-right-quarter", "Top Right Quarter", wlTopRightQuarter},
	{"nanocast:window-bottom-left-quarter", "Bottom Left Quarter", wlBottomLeftQuarter},
	{"nanocast:window-bottom-right-quarter", "Bottom Right Quarter", wlBottomRightQuarter},
	{"nanocast:window-first-third", "First Third", wlFirstThird},
	{"nanocast:window-center-third", "Center Third", wlCenterThird},
	{"nanocast:window-last-third", "Last Third", wlLastThird},
	{"nanocast:window-maximize", "Maximize", wlMaximize},
	{"nanocast:window-almost-maximize", "Almost Maximize", wlAlmostMaximize},
	{"nanocast:window-center", "Center", wlCenter},
	{"nanocast:window-reasonable-size", "Reasonable Size", wlReasonableSize},
	{"nanocast:window-next-display", "Move to Next Display", wlNextDisplay},
	{"nanocast:window-previous-display", "Move to Previous Display", wlPreviousDisplay},
	{"nanocast:window-restore", "Restore Window", wlRestore},
}

func init() {
	registerFeature(feature{
		name:     "windowcommands",
		commands: windowCommandCommands,
	})
}

func windowCommandCommands(l *launcher) []command {
	st := windowStateFor(l)
	st.reloadSettings()
	out := make([]command, 0, len(windowCommandSpecs)+len(st.windowSizes))
	for _, spec := range windowCommandSpecs {
		cmd := spec.cmd
		out = append(out, command{
			id:       spec.id,
			title:    spec.title,
			keepOpen: true,
			run: func() error {
				windowFocusPrevious(l)
				l.hide()
				windowPerformCommand(l, cmd)
				return nil
			},
		})
	}
	for _, preset := range st.windowSizes {
		preset := preset
		out = append(out, command{
			id:       preset.ID,
			title:    preset.Name,
			keepOpen: true,
			run: func() error {
				windowFocusPrevious(l)
				l.hide()
				windowPerformPreset(l, preset)
				return nil
			},
		})
	}
	return out
}
