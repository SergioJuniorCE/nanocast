// Which open windows the switcher offers, and how they are searched
// (src/windowlist.h). Windows are snapshotted by windowswitcher_windows.go;
// the rules stay pure here.
package main

import (
	"math"
	"slices"
)

// switchFacts are the facts Alt+Tab and the taskbar use to decide whether a
// top-level window belongs in the list.
type switchFacts struct {
	visible    bool
	cloaked    bool // on another virtual desktop, or a suspended UWP frame
	toolWindow bool // WS_EX_TOOLWINDOW
	appWindow  bool // WS_EX_APPWINDOW overrides toolWindow
	owned      bool // an owned dialog or popup, or not the root owner's last active popup
	hasTitle   bool
	self       bool // NanoCast's own window
}

func switchEligible(f switchFacts) bool {
	return f.visible && !f.cloaked && (!f.toolWindow || f.appWindow) && !f.owned && f.hasTitle && !f.self
}

type switchItem struct {
	Title, App         string
	TitleText, AppText SearchText
}

func switchMakeItem(title, app string) switchItem {
	return switchItem{
		Title:     title,
		App:       app,
		TitleText: Text(title),
		AppText:   Text(app),
	}
}

// switchMaxResults is upstream's resultLimit; ties keep the incoming
// (Z-order) position.
const switchMaxResults = 200

// switchSearch filters items with a folded query; an empty query keeps the
// snapshot's recency order.
func switchSearch(items []switchItem, query SearchText) []int {
	found := make([]int, 0, min(len(items), switchMaxResults))
	if query.Len() == 0 {
		for i := 0; i < len(items) && len(found) < switchMaxResults; i++ {
			found = append(found, i)
		}
		return found
	}
	length := query.Len()
	type scoredHit struct {
		score int64
		index int
	}
	var scored []scoredHit
	for i := range items {
		title, titleOK := Match(query, items[i].TitleText)
		app, appOK := Match(query, items[i].AppText)
		score := int64(math.MinInt64)
		hit := false
		if titleOK && Accepts(title, length) {
			hit = true
			score = max(score, title.Value())
		}
		if appOK && Accepts(app, length) {
			hit = true
			score = max(score, app.Value())
		}
		if hit {
			scored = append(scored, scoredHit{score, i})
		}
	}
	slices.SortStableFunc(scored, func(a, b scoredHit) int {
		if a.score > b.score {
			return -1
		}
		if a.score < b.score {
			return 1
		}
		return 0
	})
	for i := 0; i < len(scored) && len(found) < switchMaxResults; i++ {
		found = append(found, scored[i].index)
	}
	return found
}
