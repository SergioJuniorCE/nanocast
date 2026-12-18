package main

import (
	"path/filepath"
	"reflect"
	"slices"
	"testing"
)

func roomAt(l, t, r, b int) wlRect { return wlRect{l, t, r, b} }
func roomSz(w, h int) roomSize     { return roomSize{w, h} }

func roomOverlapping(frames []wlRect) bool {
	for i := 0; i < len(frames); i++ {
		for j := i + 1; j < len(frames); j++ {
			shared := wlIntersect(frames[i], frames[j])
			if shared.Right-shared.Left > 0 && shared.Bottom-shared.Top > 0 {
				return true
			}
		}
	}
	return false
}

func roomInside(frames []wlRect, box wlRect) bool {
	for _, r := range frames {
		if r.Left < box.Left-1 || r.Top < box.Top-1 || r.Right > box.Right+1 || r.Bottom > box.Bottom+1 {
			return false
		}
	}
	return true
}

func roomWin(app, title string, hwnd uint64) roomWindow {
	return roomWindow{App: app, AppName: app, Title: title, Hwnd: hwnd, UnitFrame: roomDefaultUnitFrame()}
}

var roomTestFrame = roomAt(100, 100, 900, 700)

func roomLiveWin(hwnd uint64, app, title string, frame wlRect, minimized bool) roomLiveWindow {
	return roomLiveWindow{Hwnd: hwnd, App: app, AppName: app, Title: title, Frame: frame, Minimized: minimized}
}

func TestRooms(t *testing.T) {
	const gap = 16.0
	area := roomAt(0, 37, 1728, 1117)
	laptop := roomAt(0, 33, 1728, 1033)
	monitor := roomAt(0, 25, 2560, 1415)
	monitorDisplay := roomDisplay{"MONITOR", monitor, monitor}
	areaDisplay := roomDisplay{"DISPLAY-A", area, area}

	// ---- Tiling ----
	if got := roomFrames(1, roomAuto, area, gap, nil); len(got) != 1 || got[0] != roomAreaFor(area, gap).Canvas {
		t.Errorf("frames(1,auto) = %+v", got)
	}
	focus := roomFrames(3, roomFocus, area, gap, nil)
	box := roomAreaFor(area, gap).Canvas
	if len(focus) != 3 || focus[0].Left != box.Left || focus[0].Bottom != box.Bottom ||
		focus[0].Right-focus[0].Left <= focus[1].Right-focus[1].Left ||
		focus[1].Left != focus[2].Left || focus[2].Top-focus[1].Bottom != 16 ||
		focus[1].Left-focus[0].Right != 16 ||
		roomOverlapping(focus) || !roomInside(focus, box) {
		t.Errorf("focus = %+v", focus)
	}

	for _, kind := range []roomKind{roomFocus, roomColumns, roomGrid} {
		for count := 1; count <= 8; count++ {
			placed := roomFrames(count, kind, area, gap, nil)
			if len(placed) != count || roomOverlapping(placed) || !roomInside(placed, box) {
				t.Errorf("kind %v count %d frames = %+v", kind, count, placed)
			}
		}
	}

	grid := roomFrames(3, roomGrid, area, gap, nil)
	if !(grid[2].Right-grid[2].Left > grid[0].Right-grid[0].Left && grid[2].Left == grid[0].Left) {
		t.Errorf("grid = %+v", grid)
	}

	for _, kind := range roomAllKinds() {
		if got := roomFrames(0, kind, area, gap, nil); len(got) != 0 {
			t.Errorf("frames(0,%v) = %+v", kind, got)
		}
		if roomFits(0, kind, area, gap, nil) {
			t.Errorf("fits(0,%v) = true", kind)
		}
	}

	splitThirds := roomDistribute(1000, 16, []float64{0, 0, 0}, []float64{1, 1, 1})
	if len(splitThirds) != 3 || splitThirds[0]+splitThirds[1]+splitThirds[2] != 968 {
		t.Errorf("distribute thirds = %v", splitThirds)
	}
	if got := roomDistribute(1016, 16, []float64{0, 0}, []float64{0.6, 0.4}); len(got) != 2 || got[0] != 600 || got[1] != 400 {
		t.Errorf("distribute 0.6/0.4 = %v", got)
	}
	if got := roomDistribute(1000, 16, []float64{0, 600}, []float64{0.6, 0.4}); len(got) != 2 || got[0] != 384 || got[1] != 600 {
		t.Errorf("distribute minimum = %v", got)
	}

	// Minimum sizes widen slots instead of squeezing windows.
	wide := roomFrames(3, roomFocus, area, gap, []roomSize{{0, 0}, {0, 0}, {900, 600}})
	if wide[2].Right-wide[2].Left < 900 || wide[1].Right-wide[1].Left < 900 ||
		wide[0].Right+16 != wide[1].Left || roomOverlapping(wide) || !roomInside(wide, box) {
		t.Errorf("wide = %+v", wide)
	}
	tall := roomFrames(3, roomFocus, area, gap, []roomSize{{0, 0}, {0, 684}, {0, 0}})
	if tall[1].Bottom-tall[1].Top < 684 || tall[2].Top-tall[1].Bottom != 16 {
		t.Errorf("tall = %+v", tall)
	}
	columns := roomFrames(3, roomColumns, area, gap, []roomSize{{900, 0}, {0, 0}, {0, 0}})
	if columns[0].Right-columns[0].Left < 900 ||
		absInt((columns[1].Right-columns[1].Left)-(columns[2].Right-columns[2].Left)) > 1 {
		t.Errorf("columns min = %+v", columns)
	}

	// Overflowing minimums clamp inside the canvas instead of leaving the screen.
	tinyBox := roomAt(0, 0, 1000, 600)
	for _, kind := range []roomKind{roomFocus, roomColumns, roomGrid} {
		minimums := make([]roomSize, 4)
		for i := range minimums {
			minimums[i] = roomSz(800, 500)
		}
		squeezed := roomFrames(4, kind, tinyBox, gap, minimums)
		if !roomInside(squeezed, roomAreaFor(tinyBox, gap).Canvas) {
			t.Errorf("squeezed %v = %+v", kind, squeezed)
		}
	}

	// Auto picks the layout for the display and window count; Stack only when nothing tidy fits.
	if got := roomAutoKind(3, area, gap, nil); got != roomFocus {
		t.Errorf("auto 3 area = %v", got)
	}
	if got := roomAutoKind(4, area, gap, nil); got != roomGrid {
		t.Errorf("auto 4 area = %v", got)
	}
	if got := roomAutoKind(4, monitor, gap, nil); got != roomFocus {
		t.Errorf("auto 4 monitor = %v", got)
	}
	if got := roomAutoKind(6, monitor, gap, nil); got != roomGrid {
		t.Errorf("auto 6 monitor = %v", got)
	}
	if got := roomAutoKind(2, laptop, gap, nil); got != roomFocus {
		t.Errorf("auto 2 laptop = %v", got)
	}
	if got, want := roomFrames(6, roomAuto, monitor, gap, nil), roomFrames(6, roomGrid, monitor, gap, nil); !slices.Equal(got, want) {
		t.Errorf("auto != grid frames")
	}
	if got := roomAutoKind(3, laptop, gap, []roomSize{{600, 400}, {480, 721}, {360, 360}}); got != roomColumns {
		t.Errorf("auto 3 laptop min = %v", got)
	}
	bigMins := make([]roomSize, 3)
	for i := range bigMins {
		bigMins[i] = roomSz(900, 600)
	}
	if got := roomAutoKind(3, laptop, gap, bigMins); got != roomStack {
		t.Errorf("auto 3 laptop big = %v", got)
	}
	if roomFits(2, roomColumns, laptop, gap, []roomSize{{900, 600}, {900, 600}}) {
		t.Error("columns with two large minimums should not fit")
	}

	// Stack fans side windows with title-bar peeks.
	stack := roomFrames(4, roomStack, laptop, gap, []roomSize{{0, 0}, {360, 360}, {606, 454}, {600, 400}})
	stackBox := roomAreaFor(laptop, gap).Canvas
	if !roomInside(stack, stackBox) {
		t.Errorf("stack outside = %+v", stack)
	}
	if stack[0].Right-stack[0].Left < int((float64(stackBox.Right-stackBox.Left)-gap)*0.6)-1 {
		t.Errorf("stack hero narrow = %+v", stack[0])
	}
	if stack[1].Bottom-stack[1].Top != stack[2].Bottom-stack[2].Top ||
		stack[1].Top-stack[2].Top != 32 || stack[2].Top <= stack[3].Top {
		t.Errorf("stack peeks = %+v", stack)
	}

	// Gaps: zero touches edges and neighbours; 24 insets and separates by one gap; absurd gaps cap.
	noGap := roomFrames(2, roomColumns, area, 0, nil)
	if noGap[0].Left != area.Left || noGap[1].Right != area.Right || noGap[1].Left != noGap[0].Right {
		t.Errorf("noGap = %+v", noGap)
	}
	gapped := roomFrames(2, roomColumns, area, 24, nil)
	if gapped[0].Left-area.Left != 24 || area.Right-gapped[1].Right != 24 || gapped[1].Left-gapped[0].Right != 24 {
		t.Errorf("gapped = %+v", gapped)
	}
	absurd := roomFrames(2, roomColumns, area, 10000, nil)
	if !roomInside(absurd, roomAreaFor(area, 10000).Canvas) {
		t.Errorf("absurd = %+v", absurd)
	}

	// ---- Grid ----
	handMade := []roomCell{{0, 4, 0, 6}, {4, 4, 0, 6}, {8, 4, 0, 6}, {0, 8, 6, 6}, {8, 4, 6, 6}}
	x, y := monitor.Left, monitor.Top
	w, h := monitor.Right-monitor.Left, monitor.Bottom-monitor.Top
	byHand := []wlRect{
		roomAt(x+10, y+12, x+10+w/3-22, y+12+h/2-20),
		roomAt(x+w/3+4, y+8, x+w/3+4+w/3-14, y+8+h/2-14),
		roomAt(x+2*w/3+6, y+14, x+2*w/3+6+w/3-20, y+14+h/2-22),
		roomAt(x+12, y+h/2+6, x+12+2*w/3-24, y+h/2+6+h/2-18),
		roomAt(x+2*w/3+8, y+h/2+10, x+2*w/3+8+w/3-20, y+h/2+10+h/2-22),
	}
	reading := roomReadArrangement(byHand, monitor, gap, nil)
	if reading.Kind != roomCustom || reading.Cells == nil || !slices.Equal(reading.Cells, handMade) {
		t.Errorf("byHand reading = %+v", reading)
	}
	customFrames, ok := roomGridFrames(handMade, monitor, gap, nil)
	if !ok {
		t.Fatal("gridFrames handMade failed")
	}
	if customFrames[1].Left-customFrames[0].Right != 16 || customFrames[2].Left-customFrames[1].Right != 16 ||
		customFrames[4].Left-customFrames[3].Right != 16 || customFrames[3].Top-customFrames[0].Bottom != 16 ||
		customFrames[3].Left != customFrames[0].Left || customFrames[3].Right != customFrames[1].Right ||
		customFrames[4].Right != customFrames[2].Right {
		t.Errorf("customFrames = %+v", customFrames)
	}
	moved, ok := roomGridFrames(handMade, laptop, gap, nil)
	if !ok || len(moved) != 5 || !roomInside(moved, laptop) {
		t.Errorf("moved custom = %+v ok=%v", moved, ok)
	}

	thirds := []roomCell{{0, 4, 0, 12}, {4, 4, 0, 12}, {8, 4, 0, 12}}
	widened, ok := roomGridFrames(thirds, roomAt(0, 0, 2366, 1331), gap,
		[]roomSize{{400, 300}, {900, 600}, {600, 400}})
	if !ok || widened[1].Right-widened[1].Left < 900 || widened[2].Right-widened[2].Left < 600 ||
		widened[0].Right-widened[0].Left < 400 ||
		widened[1].Left-widened[0].Right != 16 || widened[2].Left-widened[1].Right != 16 {
		t.Errorf("widened = %+v ok=%v", widened, ok)
	}

	holey := []roomCell{{7, 5, 0, 12}, {0, 7, 6, 6}, {0, 7, 0, 5}}
	filled := roomFillingHoles(slices.Clone(holey))
	cellsArea := 0
	for _, c := range filled {
		cellsArea += c.Columns * c.Rows
	}
	if cellsArea != 144 || filled[0] != holey[0] {
		t.Errorf("filled holes = %+v area %d", filled, cellsArea)
	}
	diagonal := []roomCell{{1, 1, 1, 1}, {0, 1, 0, 1}}
	diagonalFilled := roomFillingHoles(slices.Clone(diagonal))
	if roomCellOverlaps(diagonalFilled[0], diagonalFilled[1]) {
		t.Errorf("diagonal filled = %+v", diagonalFilled)
	}

	malformed := roomCell{-1, 4, 0, 12}
	if got := roomFillingHoles([]roomCell{malformed}); len(got) != 1 || got[0] != malformed {
		t.Errorf("malformed filling = %+v", got)
	}
	if _, ok := roomGridFrames([]roomCell{malformed}, area, gap, nil); ok {
		t.Error("malformed gridFrames should fail")
	}
	if !roomGridValid([]roomCell{{0, 12, 0, 12}}) || roomGridValid([]roomCell{{0, 13, 0, 1}}) {
		t.Error("gridValid cases")
	}
	if _, ok := roomCellsFor([]wlRect{roomAt(100, 100, 900, 700), roomAt(200, 200, 800, 600)}, monitor, gap); ok {
		t.Error("overlapping windows should not be a grid")
	}

	// ---- Reading an arrangement ----
	exact := roomFrames(3, roomColumns, monitor, gap, nil)
	var rough []wlRect
	for _, r := range exact {
		rough = append(rough, wlRect{r.Left + 12, r.Top - 9, r.Right - 6, r.Bottom - 4})
	}
	roughReading := roomReadArrangement(rough, monitor, gap, nil)
	if roughReading.Kind != roomColumns || !slices.Equal(roughReading.Order, []int{0, 1, 2}) {
		t.Errorf("roughReading = %+v", roughReading)
	}
	focusFrames := roomFrames(3, roomFocus, monitor, gap, nil)
	focusReading := roomReadArrangement([]wlRect{focusFrames[1], focusFrames[2], focusFrames[0]}, monitor, gap, nil)
	if focusReading.Kind != roomFocus || len(focusReading.Order) == 0 || focusReading.Order[0] != 2 {
		t.Errorf("focusReading = %+v", focusReading)
	}
	gotOrder := slices.Clone(focusReading.Order)
	slices.Sort(gotOrder)
	if !slices.Equal(gotOrder, []int{0, 1, 2}) {
		t.Errorf("focusReading order = %v", focusReading.Order)
	}
	loose := []wlRect{roomAt(100, 200, 800, 700), roomAt(900, 120, 2000, 1320), roomAt(300, 800, 800, 1200)}
	looseReading := roomReadArrangement(loose, monitor, gap, nil)
	if looseReading.Kind != roomCustom || looseReading.Cells == nil || len(looseReading.Cells) != 3 {
		t.Errorf("looseReading = %+v", looseReading)
	}
	stackFrames := roomFrames(4, roomStack, monitor, gap, nil)
	if got := roomReadArrangement(stackFrames, monitor, gap, nil).Kind; got != roomStack {
		t.Errorf("stack reading = %v", got)
	}
	cascade := []wlRect{roomAt(100, 100, 1000, 800), roomAt(140, 140, 1040, 840), roomAt(180, 180, 1080, 880)}
	if got := roomReadArrangement(cascade, monitor, gap, nil).Kind; got != roomSaved {
		t.Errorf("cascade reading = %v", got)
	}
	if got := roomReadArrangement([]wlRect{area}, area, gap, nil).Kind; got != roomFocus {
		t.Errorf("single reading = %v", got)
	}
	if got := roomReadArrangement(nil, area, gap, nil).Kind; got != roomSaved {
		t.Errorf("empty reading = %v", got)
	}

	// ---- Learning rooms ----
	twoColumns := roomFrames(2, roomColumns, monitor, gap, nil)
	sideBySide := []roomLiveWindow{
		roomLiveWin(101, "app.a", "A", twoColumns[1], false),
		roomLiveWin(102, "app.b", "B", twoColumns[0], false),
	}
	build := room{Name: "Build", Windows: []roomWindow{roomWin("app.gone", "Closed", 99)}}
	remembered, rememberReading := roomLearnRoom(build, sideBySide, build.Windows, monitorDisplay, false, gap, make([]roomSize, 2), false)
	if rememberReading.Kind != roomColumns || len(remembered.Windows) != 3 ||
		remembered.Windows[0].App != "app.b" || remembered.Windows[1].App != "app.a" ||
		remembered.Windows[2].App != "app.gone" ||
		remembered.layoutOn("monitor") != roomColumns || remembered.layoutOn("laptop") != roomAuto {
		t.Errorf("remembered = %+v reading %+v", remembered, rememberReading)
	}
	reordered, reorderedReading := roomLearnRoom(build, sideBySide, nil, monitorDisplay, false, gap, make([]roomSize, 2), true)
	if reorderedReading.Kind != roomColumns || reordered.Windows[0].App != "app.a" {
		t.Errorf("reordered = %+v reading %+v", reordered, reorderedReading)
	}
	pickedCascade := []roomLiveWindow{
		roomLiveWin(1, "app.0", "", roomAt(100, 100, 1000, 800), false),
		roomLiveWin(2, "app.1", "", roomAt(140, 100, 1040, 800), false),
	}
	if got, _ := roomLearnRoom(build, pickedCascade, nil, monitorDisplay, false, gap, nil, true); got.LayoutsByDisplay["monitor"] != roomAuto {
		t.Errorf("pickedCascade kind = %v", got.LayoutsByDisplay["monitor"])
	}
	if remembered.Windows[0].UnitFrame.X < 0 {
		t.Error("unit frame X negative")
	}

	var looseLive []roomLiveWindow
	for i, frame := range loose {
		looseLive = append(looseLive, roomLiveWin(uint64(i+1), "app."+string(rune('0'+i)), "", frame, false))
	}
	customLearned, _ := roomLearnRoom(build, looseLive, nil, monitorDisplay, false, gap, nil, false)
	if len(customLearned.Windows) != 3 || customLearned.Windows[0].Cell == nil {
		t.Errorf("customLearned = %+v", customLearned)
	}
	if got := roomFrameIn(customLearned.Windows[0].UnitFrame, monitor); got != loose[0] {
		t.Errorf("frameIn = %+v want %+v", got, loose[0])
	}
	if span, spanReading := roomLearnRoom(build, sideBySide, nil, monitorDisplay, true, gap, nil, false); spanReading.Kind != roomAuto {
		t.Errorf("span = %+v reading %+v", span, spanReading)
	}

	// ---- Matching ----
	chrome42 := roomWin("chrome", "Old title", 42)
	chromeLive := []roomLiveWindow{
		roomLiveWin(7, "chrome", "Old title", roomTestFrame, false),
		roomLiveWin(42, "chrome", "Other", roomTestFrame, false),
	}
	if got := roomMatchWindows([]roomWindow{chrome42}, chromeLive, nil); got[0] != 1 {
		t.Errorf("match hwnd = %v", got)
	}
	figma1 := roomWin("figma", "Design \u2014 Flows v3", 1)
	figma2 := roomWin("figma", "Portfolio \u2014 Case studies", 2)
	figmaLive := []roomLiveWindow{
		roomLiveWin(90, "figma", "Portfolio \u2014 Case studies", roomTestFrame, false),
		roomLiveWin(91, "figma", "Design \u2014 Flows v4", roomTestFrame, false),
	}
	if got := roomMatchWindows([]roomWindow{figma1, figma2}, figmaLive, nil); got[0] != 1 || got[1] != 0 {
		t.Errorf("match figma = %v", got)
	}
	chromeA := roomWin("chrome", "A", 0)
	chromeB := roomWin("chrome", "B", 0)
	chromeC := roomWin("chrome", "C", 0)
	partial := roomMatchWindows([]roomWindow{chromeA, chromeB, chromeC}, []roomLiveWindow{
		roomLiveWin(1, "chrome", "Z", roomTestFrame, false),
		roomLiveWin(2, "chrome", "B", roomTestFrame, false),
	}, nil)
	if partial[1] != 1 || partial[2] != -1 || partial[0] != 0 {
		t.Errorf("partial = %v", partial)
	}
	if got := roomMatchWindows([]roomWindow{roomWin("teams", "Chat", 0)}, []roomLiveWindow{
		roomLiveWin(1, "chrome", "Chat", roomTestFrame, false),
	}, nil); got[0] != -1 {
		t.Errorf("cross app = %v", got)
	}
	claimedSaved := roomWin("chrome", "Project A", 1)
	claimedLive := []roomLiveWindow{
		roomLiveWin(20, "chrome", "Project B", roomTestFrame, false),
		roomLiveWin(30, "chrome", "New Tab", roomTestFrame, false),
	}
	if got := roomMatchWindows([]roomWindow{claimedSaved}, claimedLive, map[uint64]bool{20: true}); got[0] != 1 {
		t.Errorf("claimed similar = %v", got)
	}
	if got := roomMatchWindows([]roomWindow{claimedSaved}, []roomLiveWindow{claimedLive[0]}, map[uint64]bool{20: true}); got[0] != 0 {
		t.Errorf("claimed fallback = %v", got)
	}
	appOnly := roomWindow{AppID: "Installed!App", AppName: "Thing"}
	launched := roomLiveWin(70, `C:\Apps\Thing.exe`, "Thing", roomTestFrame, false)
	launched.AppName = "Thing"
	if got := roomMatchWindows([]roomWindow{appOnly}, []roomLiveWindow{launched}, nil); got[0] != 0 {
		t.Errorf("appOnly match = %v", got)
	}
	if roomAppKey(appOnly.App, appOnly.AppID, appOnly.AppName) !=
		roomAppKey(launched.App, launched.AppID, launched.AppName) {
		t.Error("appKey mismatch")
	}
	if !laySimilarTitle("Report \u2014 draft 3", "Report \u2014 draft 4") ||
		!laySimilarTitle("Caf\u00e9 Notes", "cafe notes") ||
		laySimilarTitle("abc", "abc") || laySimilarTitle("Inbox", "Calendar") {
		t.Error("similarTitle cases")
	}

	// ---- Parking ----
	screen := roomAt(0, 25, 1728, 1117)
	if got := roomParkingOrigin(roomSz(800, 600), screen, nil); got != (roomPoint{1727, 1116}) {
		t.Errorf("parking default = %+v", got)
	}
	if got := roomParkingOrigin(roomSz(800, 600), screen, []wlRect{roomAt(1728, 0, 4288, 1440)}); got != (roomPoint{-799, 1116}) {
		t.Errorf("parking avoiding = %+v", got)
	}
	laptopScreen := roomAt(0, 0, 1728, 1117)
	for _, other := range []wlRect{roomAt(-823, -1418, 2537, 0), roomAt(1728, 0, 4288, 1440),
		roomAt(0, 1117, 2560, 2557), roomAt(-2560, 0, 0, 1440)} {
		p := roomParkingOrigin(roomSz(1000, 700), laptopScreen, []wlRect{other})
		parked := wlRect{p.X, p.Y, p.X + 1000, p.Y + 700}
		if roomOverlapArea(parked, other) != 0 || roomOverlapArea(laptopScreen, parked) <= 0 {
			t.Errorf("parking corner %+v overlaps", p)
		}
	}
	boxedIn1 := roomAt(1728, -2000, 4728, 3000)
	boxedIn2 := roomAt(-3000, -2000, 0, 3000)
	corneredPoint := roomParkingOrigin(roomSz(1000, 700), laptopScreen, []wlRect{boxedIn1, boxedIn2})
	cornered := wlRect{corneredPoint.X, corneredPoint.Y, corneredPoint.X + 1000, corneredPoint.Y + 700}
	if roomOverlapArea(laptopScreen, cornered) <= 0 {
		t.Errorf("cornered = %+v", cornered)
	}
	gone := roomAt(500, -1200, 2500, -300)
	home := roomReturnFrame(gone, []wlRect{laptopScreen})
	if home.Left < laptopScreen.Left || home.Top < laptopScreen.Top || home.Right > laptopScreen.Right || home.Bottom > laptopScreen.Bottom {
		t.Errorf("returnFrame gone = %+v", home)
	}
	onLaptop := roomAt(100, 100, 900, 700)
	if got := roomReturnFrame(onLaptop, []wlRect{laptopScreen}); got != onLaptop {
		t.Errorf("returnFrame on laptop = %+v", got)
	}

	// ---- Plan ----
	buildRoom := room{Name: "Build", Windows: []roomWindow{
		roomWin("editor", "main.swift", 11), roomWin("browser", "Docs", 12), roomWin("gone", "", 0),
	}}
	desktop := []roomLiveWindow{
		roomLiveWin(12, "browser", "Docs", roomTestFrame, false),
		roomLiveWin(13, "browser", "Mail", roomTestFrame, false),
		roomLiveWin(11, "editor", "main.swift", roomTestFrame, false),
		roomLiveWin(14, "chat", "Team", roomTestFrame, false),
		roomLiveWin(15, "browser", "Old", roomTestFrame, true),
	}
	buildPlan := roomMakePlan(buildRoom, desktop, areaDisplay, gap, nil, nil)
	if len(buildPlan.Placements) != 2 ||
		buildPlan.Placements[0].Index != 0 || buildPlan.Placements[0].Hwnd != 11 ||
		buildPlan.Placements[1].Index != 1 || buildPlan.Placements[1].Hwnd != 12 ||
		!slices.Equal(buildPlan.Missing, []int{2}) ||
		!slices.Equal(buildPlan.Parks, []uint64{13}) ||
		!reflect.DeepEqual(buildPlan.Keeps, map[string]bool{"editor": true, "browser": true, "gone": true}) {
		t.Errorf("buildPlan = %+v", buildPlan)
	}
	planAuto := roomFrames(2, roomAuto, area, gap, nil)
	if buildPlan.Placements[0].Frame != planAuto[0] || buildPlan.Placements[1].Frame != planAuto[1] {
		t.Errorf("plan frames = %+v want %+v", buildPlan.Placements, planAuto)
	}
	columnsRoom := buildRoom
	columnsRoom.LayoutsByDisplay = map[string]roomKind{"display-a": roomColumns}
	if got := roomMakePlan(columnsRoom, desktop, areaDisplay, gap, nil, nil).Placements[0].Frame; got != roomFrames(2, roomColumns, area, gap, nil)[0] {
		t.Errorf("columns plan frame = %+v", got)
	}
	if got := roomMakePlan(columnsRoom, desktop, roomDisplay{"other", area, area}, gap, nil, nil).Placements[0].Frame; got != planAuto[0] {
		t.Errorf("other display plan frame = %+v", got)
	}
	savedWindow := roomWin("editor", "", 11)
	savedWindow.UnitFrame = roomUnitFrame{0.25, 0.25, 0.5, 0.5}
	savedRoom := room{Name: "Saved", Layout: roomSaved, Windows: []roomWindow{savedWindow}}
	editorLive := []roomLiveWindow{roomLiveWin(11, "editor", "", roomTestFrame, false)}
	if got := roomMakePlan(savedRoom, editorLive, areaDisplay, gap, nil, nil).Placements[0].Frame; got != roomFrameIn(savedWindow.UnitFrame, area) {
		t.Errorf("saved plan frame = %+v", got)
	}
	savedRoom.Windows[0].UnitFrame = roomUnitFrame{0, 0, 2, 2}
	if got := roomMakePlan(savedRoom, editorLive, areaDisplay, gap, nil, nil).Placements[0].Frame; got != roomAreaFor(area, gap).Canvas {
		t.Errorf("saved oversized frame = %+v", got)
	}
	customRoom := room{Name: "Custom", Layout: roomCustom, Windows: []roomWindow{roomWin("editor", "", 11), roomWin("gone", "", 0)}}
	customRoom.Windows[0].Cell = &roomCell{0, 6, 0, 12}
	customRoom.Windows[1].Cell = &roomCell{6, 6, 0, 12}
	if got := roomMakePlan(customRoom, editorLive, areaDisplay, gap, nil, nil).Placements[0].Frame; got != roomAreaFor(area, gap).Canvas {
		t.Errorf("custom incomplete frame = %+v", got)
	}
	bigRoom := buildRoom
	bigRoom.Layout = roomColumns
	big := roomSz(1500, 900)
	bigPlan := roomMakePlan(bigRoom, desktop, areaDisplay, gap, map[string]roomSize{"editor": big, "browser": big}, nil)
	bigAuto := roomFrames(2, roomAuto, area, gap, []roomSize{big, big})
	if bigPlan.Placements[0].Frame != bigAuto[0] {
		t.Errorf("big plan frame = %+v want %+v", bigPlan.Placements[0].Frame, bigAuto[0])
	}

	// ---- Tab's choices ----
	three := room{Name: "Three", Windows: []roomWindow{roomWin("app.0", "", 1), roomWin("app.1", "", 2), roomWin("app.2", "", 3)}}
	threeLive := []roomLiveWindow{
		roomLiveWin(1, "app.0", "", roomTestFrame, false),
		roomLiveWin(2, "app.1", "", roomTestFrame, false),
		roomLiveWin(3, "app.2", "", roomTestFrame, false),
	}
	choices := roomLayoutChoices(three, threeLive, monitorDisplay, gap, nil, nil)
	if len(choices) == 0 || choices[0] != roomAuto || len(choices) <= 1 {
		t.Errorf("choices = %v", choices)
	}
	for _, excluded := range []roomKind{roomFocus, roomStack, roomSaved, roomCustom} {
		if slices.Contains(choices, excluded) {
			t.Errorf("choices unexpectedly has %v: %v", excluded, choices)
		}
	}
	var seen [][]wlRect
	for _, kind := range choices {
		if kind == roomAuto {
			continue
		}
		rects := roomPlanFrames(three, []int{0, 1, 2}, kind, monitor, gap, nil)
		if rectsIn(seen, rects) {
			t.Errorf("duplicate choice frames for %v", kind)
		}
		seen = append(seen, rects)
	}
	one := three
	one.Windows = one.Windows[:1]
	if got := roomLayoutChoices(one, []roomLiveWindow{threeLive[0]}, monitorDisplay, gap, nil, nil); len(got) != 1 || got[0] != roomAuto {
		t.Errorf("one choices = %v", got)
	}
	stacked := three
	stacked.Layout = roomStack
	stackedChoices := roomLayoutChoices(stacked, threeLive, monitorDisplay, gap, nil, nil)
	if !slices.Contains(stackedChoices, roomStack) {
		t.Errorf("stacked choices = %v", stackedChoices)
	}
	choiceSet := []roomKind{roomAuto, roomFocus, roomGrid}
	if got, ok := roomNextLayout(roomAuto, choiceSet, false); !ok || got != roomFocus {
		t.Errorf("nextLayout forward = %v %v", got, ok)
	}
	if got, ok := roomNextLayout(roomAuto, choiceSet, true); !ok || got != roomGrid {
		t.Errorf("nextLayout backward = %v %v", got, ok)
	}
	if got, ok := roomNextLayout(roomColumns, []roomKind{roomAuto, roomFocus}, false); !ok || got != roomFocus {
		t.Errorf("nextLayout missing current = %v %v", got, ok)
	}
	if _, ok := roomNextLayout(roomAuto, []roomKind{roomAuto}, false); ok {
		t.Error("nextLayout one choice should fail")
	}

	// ---- rooms.ini, validation, lookup and ordering ----
	design := room{Name: "Design", Layout: roomGrid, LayoutsByDisplay: map[string]roomKind{"abc": roomStack}, LastEntered: 30}
	designWindow := roomWin("figma", "Flows", 0)
	designWindow.Cell = &roomCell{0, 12, 0, 12}
	designWindow.UnitFrame = roomUnitFrame{0.1, 0.2, 0.5, 0.25}
	design.Windows = []roomWindow{designWindow}
	text := roomWriteRooms([]room{design})
	parsed := roomParseRooms(text)
	if len(parsed) != 1 || !reflect.DeepEqual(parsed[0], design) {
		t.Errorf("rooms roundtrip = %+v want %+v", parsed, design)
	}
	if design.layoutOn("ABC") != roomStack || design.layoutOn("none") != roomGrid {
		t.Error("layoutOn")
	}
	if roomID(design.Name) != "room:Design" {
		t.Errorf("id = %q", roomID(design.Name))
	}
	if roomFindByName(parsed, " design ") != 0 || roomFindByName(parsed, "missing") != -1 {
		t.Error("findByName")
	}
	if roomFindByID(parsed, "room:DESIGN") != 0 || roomFindByID(parsed, "layout:Design") != -1 {
		t.Error("findById")
	}
	if roomSummary(design) != "1 windows" {
		t.Errorf("summary = %q", roomSummary(design))
	}

	raw := "\uFEFF; comment\r\n" +
		"  [ Zeta ]  \r\n" +
		"layout=columns\r\n" +
		"entered=20\r\n" +
		"display.DISPLAY1=grid\r\n" +
		"display.BAD=nonsense\r\n" +
		"1.app=C:\\B.exe\r\n" +
		"1.appName=Beta\r\n" +
		"1.frame=0.1,0.2,0.5,0.5\r\n" +
		"1.cell=0,6,0,12\r\n" +
		"2.app=\r\n" +
		"3.app=C:\\Bad.exe\r\n" +
		"3.frame=2,0,0,0\r\n" +
		"3.cell=-1,4,0,12\r\n" +
		"\r\n" +
		"[alpha]\r\n" +
		"layout=bogus\r\n" +
		"1.appId=Some!App\r\n" +
		"1.frame=bad\r\n" +
		"\r\n" +
		"[ALPHA]\r\n" +
		"1.app=C:\\Dup.exe\r\n" +
		"[Empty]\r\n"
	hand := roomParseRooms(raw)
	if len(hand) != 2 {
		t.Fatalf("raw rooms = %d: %+v", len(hand), hand)
	}
	if hand[0].Name != "alpha" || hand[0].Layout != roomAuto || len(hand[0].Windows) != 1 ||
		hand[0].Windows[0].AppID != "Some!App" || hand[0].Windows[0].AppName != "Some!App" ||
		hand[0].Windows[0].UnitFrame != roomDefaultUnitFrame() {
		t.Errorf("raw alpha = %+v", hand[0])
	}
	if hand[1].Name != "Zeta" || hand[1].Layout != roomColumns || hand[1].LastEntered != 20 ||
		hand[1].layoutOn("display1") != roomGrid || len(hand[1].Windows) != 2 {
		t.Errorf("raw Zeta = %+v", hand[1])
	}
	if hand[1].Windows[0].App != `C:\B.exe` || hand[1].Windows[0].Cell == nil || *hand[1].Windows[0].Cell != (roomCell{0, 6, 0, 12}) {
		t.Errorf("raw zeta window 0 = %+v", hand[1].Windows[0])
	}
	if hand[1].Windows[1].UnitFrame != roomDefaultUnitFrame() || hand[1].Windows[1].Cell != nil {
		t.Errorf("raw zeta window 1 = %+v", hand[1].Windows[1])
	}
	if len(roomParseRooms("")) != 0 || len(roomParseRooms("; only comments\n[NoWindows]\n")) != 0 {
		t.Error("empty rooms parse")
	}

	// Validation trims names, drops empty windows, rejects empty, duplicate and NUL names.
	draft := room{Name: " Design ", Windows: []roomWindow{roomWin("figma", "", 1), roomWin(" ", "", 0)}}
	others := []room{design}
	if got := roomValidateRoom(others, &draft, "Design"); got != roomValidationOk ||
		draft.Name != "Design" || len(draft.Windows) != 1 {
		t.Errorf("validate draft = %v %+v", got, draft)
	}
	duplicate := room{Name: "design", Windows: []roomWindow{roomWin("a", "", 0)}}
	if got := roomValidateRoom(others, &duplicate, ""); got != roomValidationDuplicateName {
		t.Errorf("validate duplicate = %v", got)
	}
	blank := room{Name: "  ", Windows: []roomWindow{roomWin("a", "", 0)}}
	if got := roomValidateRoom(nil, &blank, ""); got != roomValidationEmptyName {
		t.Errorf("validate blank = %v", got)
	}
	empty := room{Name: "X"}
	if got := roomValidateRoom(nil, &empty, ""); got != roomValidationNoWindows {
		t.Errorf("validate empty = %v", got)
	}
	nul := room{Name: "A\x00B", Windows: []roomWindow{roomWin("a", "", 0)}}
	if got := roomValidateRoom(nil, &nul, ""); got != roomValidationInvalidCharacter {
		t.Errorf("validate nul = %v", got)
	}

	// Recency, previous room, search by name or app, claimed handles.
	older := room{Name: "B", LastEntered: 10, Windows: []roomWindow{roomWin("mail", "", 5)}}
	newer := room{Name: "A", LastEntered: 20, Windows: []roomWindow{roomWin("editor", "", 6)}}
	never := room{Name: "0", Windows: []roomWindow{roomWin("notes", "", 7)}}
	library := []room{older, never, newer}
	byRecent := roomSearch(library, "")
	if len(byRecent) != 3 || byRecent[0] != 2 || byRecent[1] != 0 || byRecent[2] != 1 {
		t.Errorf("byRecent = %v", byRecent)
	}
	if got := roomPrevious(library, "A"); got != 0 {
		t.Errorf("previous A = %d", got)
	}
	if got := roomPrevious(library, ""); got != 2 {
		t.Errorf("previous empty = %d", got)
	}
	if got := roomPrevious([]room{never, newer}, "A"); got != -1 {
		t.Errorf("previous none = %d", got)
	}
	if byApp := roomSearch(library, "mail"); len(byApp) != 1 || byApp[0] != 0 {
		t.Errorf("byApp = %v", byApp)
	}
	if byName := roomSearch(library, "0"); len(byName) == 0 || byName[0] != 1 {
		t.Errorf("byName = %v", byName)
	}
	if got := roomClaimedHwnds(library, "A"); !reflect.DeepEqual(got, map[uint64]bool{5: true, 7: true}) {
		t.Errorf("claimed excluding = %v", got)
	}
	if got := roomClaimedHwnds(library, ""); len(got) != 3 {
		t.Errorf("claimed all = %v", got)
	}

	// ---- Parking ledger and minimum sizes ----
	parked := roomLedgerEntry{Hwnd: 5, App: "chrome", AppName: "chrome", Title: "X", Frame: roomAt(1, 2, 4, 6)}
	ledgerText := roomWriteLedger([]roomLedgerEntry{parked})
	ledgerParsed := roomParseLedger(ledgerText)
	if len(ledgerParsed) != 1 || ledgerParsed[0] != parked {
		t.Errorf("ledger roundtrip = %+v", ledgerParsed)
	}

	ledgerPath := filepath.Join(t.TempDir(), "nanocast-rooms-ledger-test.ini")
	ledger := roomLedger{}
	if len(ledger.Entries) != 0 {
		t.Error("new ledger not empty")
	}
	if !ledger.record(parked, ledgerPath) {
		t.Fatal("ledger.record failed")
	}
	again := parked
	again.Frame = roomAt(5000, 5000, 5003, 5004)
	if !ledger.record(again, ledgerPath) {
		t.Fatal("ledger.record again failed")
	}
	if f := ledger.find(5, false); f == nil || f.Frame != parked.Frame {
		t.Errorf("ledger find = %+v", f)
	}
	reloaded := roomLoadLedger(ledgerPath)
	if len(reloaded.Entries) != 1 || reloaded.Entries[0] != parked {
		t.Errorf("ledger reloaded = %+v", reloaded.Entries)
	}
	ledger.forget([]uint64{5}, ledgerPath)
	if got := roomLoadLedger(ledgerPath); len(got.Entries) != 0 {
		t.Errorf("ledger after forget = %+v", got.Entries)
	}
	badPath := filepath.Join(filepath.Dir(ledgerPath), "nanocast-no-such-dir", "ledger.ini")
	unwritable := roomLedger{}
	if unwritable.record(parked, badPath) {
		t.Error("ledger.record to unwritable path should fail")
	}

	minimums := roomMinStore{}
	if minimums.sizeFor("app").Width != 0 {
		t.Error("new minimums not zero")
	}
	if !minimums.learn(roomSz(900, 0), "app") ||
		minimums.learn(roomSz(800, 0), "app") ||
		!minimums.learn(roomSz(0, 600), "app") ||
		minimums.learn(roomSz(0, 0), "app") {
		t.Error("minimums learn sequence")
	}
	minimumsReloaded := roomParseMinStore(minimums.serialize())
	if minimumsReloaded.sizeFor("app") != roomSz(900, 600) {
		t.Errorf("minimums reloaded = %+v", minimumsReloaded.sizeFor("app"))
	}
}
