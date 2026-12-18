package main

import "testing"

func wlAt(l, t, r, b int) wlRect { return wlRect{l, t, r, b} }

func wlPtrRect(r wlRect) *wlRect      { return &r }
func wlPtrCmd(c wlCommand) *wlCommand { return &c }

func wlLayout(t *testing.T, c wlCommand, frame wlRect, screens []wlScreen, restore *wlRect, lastTile *wlCommand) wlRect {
	t.Helper()
	p, ok := wlPlacementFor(wlInput{Command: c, Frame: frame, Screens: screens, Restore: restore, LastTile: lastTile})
	if !ok {
		t.Fatalf("placement(%v) = none", c)
	}
	return p.Rect
}

func TestWindowLayout(t *testing.T) {
	// One 1920x1080 display with a 40 px taskbar at the bottom and a 16 px strip on top.
	one := []wlScreen{{1, wlAt(0, 0, 1920, 1080), wlAt(0, 16, 1920, 1040)}}
	screen1 := wlAt(100, 100, 900, 700)

	// Halves use the work area, not the full display.
	check := func(name string, got, want wlRect) {
		t.Helper()
		if got != want {
			t.Errorf("%s = %+v, want %+v", name, got, want)
		}
	}
	check("left", wlLayout(t, wlLeftHalf, screen1, one, nil, nil), wlAt(0, 16, 960, 1040))
	check("right", wlLayout(t, wlRightHalf, screen1, one, nil, nil), wlAt(960, 16, 1920, 1040))
	check("top", wlLayout(t, wlTopHalf, screen1, one, nil, nil), wlAt(0, 16, 1920, 528))
	check("bottom", wlLayout(t, wlBottomHalf, screen1, one, nil, nil), wlAt(0, 528, 1920, 1040))

	// Four quarters.
	check("tl", wlLayout(t, wlTopLeftQuarter, screen1, one, nil, nil), wlAt(0, 16, 960, 528))
	check("tr", wlLayout(t, wlTopRightQuarter, screen1, one, nil, nil), wlAt(960, 16, 1920, 528))
	check("bl", wlLayout(t, wlBottomLeftQuarter, screen1, one, nil, nil), wlAt(0, 528, 960, 1040))
	check("br", wlLayout(t, wlBottomRightQuarter, screen1, one, nil, nil), wlAt(960, 528, 1920, 1040))

	// Thirds on an odd width share rounded edges with no seam or overlap.
	odd := []wlScreen{{1, wlAt(0, 0, 1441, 900), wlAt(0, 0, 1441, 900)}}
	left := wlLayout(t, wlFirstThird, screen1, odd, nil, nil)
	middle := wlLayout(t, wlCenterThird, screen1, odd, nil, nil)
	right := wlLayout(t, wlLastThird, screen1, odd, nil, nil)
	check("first third", left, wlAt(0, 0, 480, 900))
	check("center third", middle, wlAt(480, 0, 961, 900))
	check("last third", right, wlAt(961, 0, 1441, 900))
	if left.Right != middle.Left || middle.Right != right.Left || left.Left != 0 || right.Right != 1441 {
		t.Errorf("thirds seam: %+v %+v %+v", left, middle, right)
	}

	// Portrait display: order-named thirds stack top to bottom, halves keep their side.
	portrait := []wlScreen{{2, wlAt(0, 0, 1080, 1920), wlAt(0, 0, 1080, 1880)}}
	check("portrait first third", wlLayout(t, wlFirstThird, screen1, portrait, nil, nil), wlAt(0, 0, 1080, 627))
	check("portrait center third", wlLayout(t, wlCenterThird, screen1, portrait, nil, nil), wlAt(0, 627, 1080, 1253))
	check("portrait last third", wlLayout(t, wlLastThird, screen1, portrait, nil, nil), wlAt(0, 1253, 1080, 1880))
	check("portrait top half", wlLayout(t, wlTopHalf, screen1, portrait, nil, nil), wlAt(0, 0, 1080, 940))
	check("portrait bottom half", wlLayout(t, wlBottomHalf, screen1, portrait, nil, nil), wlAt(0, 940, 1080, 1880))

	// Maximize fills the work area.
	check("maximize", wlLayout(t, wlMaximize, screen1, one, nil, nil), wlAt(0, 16, 1920, 1040))

	// Almost Maximize is 90% centred; Reasonable Size is 60% capped at 1025x900 and centred.
	check("almost maximize", wlLayout(t, wlAlmostMaximize, screen1, one, nil, nil), wlAt(96, 67, 1824, 989))
	check("reasonable size", wlLayout(t, wlReasonableSize, screen1, one, nil, nil), wlAt(448, 221, 1473, 835))
	big := []wlScreen{{1, wlAt(0, 0, 3840, 2160), wlAt(0, 0, 3840, 2160)}}
	check("reasonable big", wlLayout(t, wlReasonableSize, screen1, big, nil, nil), wlAt(1408, 630, 2433, 1530))

	// Center keeps its size, capped to the work area, centred.
	check("center", wlLayout(t, wlCenter, wlAt(100, 120, 700, 620), one, nil, nil), wlAt(660, 278, 1260, 778))
	check("center oversized", wlLayout(t, wlCenter, wlAt(0, 0, 3000, 2000), one, nil, nil), wlAt(0, 16, 1920, 1040))
	check("center small", wlLayout(t, wlCenter, wlAt(0, 0, 400, 300), one, nil, nil), wlAt(760, 378, 1160, 678))

	// Two displays side by side: proportional move, wrap around, and single-display no-op.
	two := []wlScreen{
		{1, wlAt(0, 0, 1920, 1080), wlAt(0, 0, 1920, 1040)},
		{2, wlAt(1920, 0, 3840, 1080), wlAt(1920, 0, 3840, 1040)},
	}
	window2 := wlAt(480, 260, 1440, 780)
	check("next display", wlLayout(t, wlNextDisplay, window2, two, nil, nil), wlAt(2400, 260, 3360, 780))
	check("previous display", wlLayout(t, wlPreviousDisplay, window2, two, nil, nil), wlAt(2400, 260, 3360, 780))
	prevFromSecond, ok := wlPlacementFor(wlInput{Command: wlPreviousDisplay, Frame: wlAt(2400, 260, 3360, 780), Screens: two})
	if !ok || prevFromSecond.Rect != wlAt(480, 260, 1440, 780) || prevFromSecond.ScreenID != 1 {
		t.Errorf("previous from second = %+v ok=%v", prevFromSecond, ok)
	}
	if _, ok := wlPlacementFor(wlInput{Command: wlNextDisplay, Frame: window2, Screens: one}); ok {
		t.Error("next display on one screen should be a no-op")
	}
	if _, ok := wlPlacementFor(wlInput{Command: wlPreviousDisplay, Frame: window2, Screens: one}); ok {
		t.Error("previous display on one screen should be a no-op")
	}

	// A window tiled on one display re-derives the same tile on the next, including portrait orientation.
	leftHalfOn1 := wlLayout(t, wlLeftHalf, window2, two, nil, nil)
	movedTile, ok := wlPlacementFor(wlInput{Command: wlNextDisplay, Frame: leftHalfOn1, Screens: two, LastTile: wlPtrCmd(wlLeftHalf)})
	if !ok || movedTile.Rect != wlAt(1920, 0, 2880, 1040) || movedTile.ScreenID != 2 ||
		movedTile.Tile == nil || *movedTile.Tile != wlLeftHalf {
		t.Errorf("moved tile = %+v ok=%v", movedTile, ok)
	}
	landscapeThenPortrait := []wlScreen{
		{1, wlAt(0, 0, 1920, 1080), wlAt(0, 0, 1920, 1040)},
		{2, wlAt(1920, 0, 3000, 1920), wlAt(1920, 0, 3000, 1880)},
	}
	portraitTile, ok := wlPlacementFor(wlInput{Command: wlNextDisplay, Frame: wlAt(0, 0, 640, 1040),
		Screens: landscapeThenPortrait, LastTile: wlPtrCmd(wlFirstThird)})
	if !ok || portraitTile.Rect != wlAt(1920, 0, 3000, 627) ||
		portraitTile.Tile == nil || *portraitTile.Tile != wlFirstThird {
		t.Errorf("portrait tile = %+v ok=%v", portraitTile, ok)
	}

	// Host display: overlap wins over centre, then centre, then first display.
	stacked := []wlScreen{
		{1, wlAt(0, 0, 1000, 1000), wlAt(0, 0, 1000, 1000)},
		{2, wlAt(2000, 0, 3000, 1000), wlAt(2000, 0, 3000, 1000)},
	}
	p, ok := wlPlacementFor(wlInput{Command: wlLeftHalf, Frame: wlAt(950, 100, 2300, 900), Screens: stacked})
	if !ok || p.ScreenID != 2 || p.Rect != wlAt(2000, 0, 2500, 1000) {
		t.Errorf("overlap host = %+v ok=%v", p, ok)
	}
	p, ok = wlPlacementFor(wlInput{Command: wlLeftHalf, Frame: wlAt(5000, 5000, 5200, 5200), Screens: stacked})
	if !ok || p.ScreenID != 1 {
		t.Errorf("fallback host = %+v ok=%v", p, ok)
	}

	// Restore returns the saved rect on its display, or centres a stranded one.
	restored, ok := wlPlacementFor(wlInput{Command: wlRestore, Frame: screen1, Screens: one, Restore: wlPtrRect(wlAt(200, 200, 1000, 800))})
	if !ok || restored.Rect != wlAt(200, 200, 1000, 800) || restored.ScreenID != 1 {
		t.Errorf("restore = %+v ok=%v", restored, ok)
	}
	restored, ok = wlPlacementFor(wlInput{Command: wlRestore, Frame: screen1, Screens: one, Restore: wlPtrRect(wlAt(-500, -500, -300, -250))})
	if !ok || restored.Rect != wlAt(860, 403, 1060, 653) {
		t.Errorf("restore stranded = %+v ok=%v", restored, ok)
	}
	restored, ok = wlPlacementFor(wlInput{Command: wlRestore, Frame: screen1, Screens: one, Restore: wlPtrRect(wlAt(-95, 100, 10, 300))})
	if !ok || restored.Rect != wlAt(908, 428, 1013, 628) {
		t.Errorf("restore sliver = %+v ok=%v", restored, ok)
	}
	if _, ok := wlPlacementFor(wlInput{Command: wlRestore, Frame: screen1, Screens: one}); ok {
		t.Error("restore without restore rect should fail")
	}

	// Invisible resize borders: shift the target by the DWM margins so visible bounds land flush.
	target := wlAt(0, 16, 960, 520)
	check("windowRectFor", wlWindowRectFor(target, wlAt(100, 100, 900, 700), wlAt(107, 100, 893, 693)), wlAt(-7, 16, 967, 527))
	check("windowRectFor zero margins", wlWindowRectFor(target, wlAt(100, 100, 900, 700), wlAt(100, 100, 900, 700)), target)
	check("windowRectFor negative screen",
		wlWindowRectFor(wlAt(-1920, 0, 0, 1080), wlAt(-1800, 100, -200, 900), wlAt(-1793, 100, -207, 893)),
		wlAt(-1927, 0, 7, 1087))

	// Bounded memory: newest commits survive, oldest are evicted.
	memory := newWlMemory[int](2)
	memory.commit(1, wlAt(0, 0, 10, 10), wlAt(1, 1, 11, 11), wlPtrCmd(wlLeftHalf))
	memory.commit(2, wlAt(0, 0, 20, 20), wlAt(2, 2, 22, 22), nil)
	if memory.size() != 2 || memory.find(1) == nil || memory.find(2) == nil {
		t.Errorf("memory after 2 commits: size=%d", memory.size())
	}
	memory.commit(3, wlAt(0, 0, 30, 30), wlAt(3, 3, 33, 33), nil)
	if memory.size() != 2 || memory.find(1) != nil || memory.find(2) == nil || memory.find(3) == nil {
		t.Errorf("memory eviction: size=%d", memory.size())
	}
	memory.commit(2, wlAt(0, 0, 40, 40), wlAt(4, 4, 44, 44), wlPtrCmd(wlRightHalf)) // refresh keeps it newest
	if memory.size() != 2 || memory.find(2) == nil || memory.find(3) == nil || memory.find(1) != nil {
		t.Errorf("memory refresh: size=%d", memory.size())
	}
	memory.forget(3)
	if memory.size() != 1 || memory.find(3) != nil {
		t.Errorf("memory forget: size=%d", memory.size())
	}
	if !wlApproximatelyEqual(wlAt(100, 100, 500, 500), wlAt(102, 98, 502, 498), wlDriftTolerance) {
		t.Error("approximatelyEqual within tolerance")
	}
	if wlApproximatelyEqual(wlAt(100, 100, 500, 500), wlAt(103, 100, 500, 500), wlDriftTolerance) {
		t.Error("approximatelyEqual outside tolerance")
	}
}
