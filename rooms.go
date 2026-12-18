// Rooms: saved sets of windows for a project, with a layout that brings them
// to one display while other apps step back. Pure model, layout engine,
// matching, storage and ledger (src/rooms.h).
// shortcut: at most 64 windows per room and 128 rooms; raise if anyone needs
// more.
package main

import (
	"math"
	"slices"
	"sort"
	"strconv"
	"strings"
)

const (
	roomMaxWindows = 64
	roomMaxRooms   = 128
)

type roomSize struct {
	Width, Height int
}

type roomPoint struct {
	X, Y int
}

type roomDisplay struct {
	Device string
	Frame  wlRect // full display bounds, for parking and overlap
	Work   wlRect // work area
}

type roomCell struct {
	Column, Columns, Row, Rows int
}

type roomKind int

const (
	roomAuto roomKind = iota
	roomFocus
	roomStack
	roomColumns
	roomGrid
	roomCustom
	roomSaved
)

func roomKindName(kind roomKind) string {
	switch kind {
	case roomAuto:
		return "auto"
	case roomFocus:
		return "focus"
	case roomStack:
		return "stack"
	case roomColumns:
		return "columns"
	case roomGrid:
		return "grid"
	case roomCustom:
		return "custom"
	default:
		return "saved"
	}
}

func roomKindTitle(kind roomKind) string {
	switch kind {
	case roomAuto:
		return "Auto"
	case roomFocus:
		return "Focus"
	case roomStack:
		return "Stack"
	case roomColumns:
		return "Columns"
	case roomGrid:
		return "Grid"
	case roomCustom:
		return "Custom"
	default:
		return "As Arranged"
	}
}

func roomParseKind(text string) (roomKind, bool) {
	s := layTrim(text)
	for _, kind := range roomAllKinds() {
		if strings.EqualFold(s, roomKindName(kind)) {
			return kind, true
		}
	}
	return roomAuto, false
}

func roomAllKinds() []roomKind {
	return []roomKind{roomAuto, roomFocus, roomStack, roomColumns, roomGrid, roomCustom, roomSaved}
}

// roomAppKey is the app identity for keeps, parks and minimums: the friendly
// app name, falling back to AppUserModelID or exe path when it is empty.
func roomAppKey(app, appId, appName string) string {
	if appName != "" {
		return layFolded(appName)
	}
	if appId != "" {
		return layFolded(appId)
	}
	return layFolded(app)
}

func roomWindowKey(app, appId, appName string) string {
	return roomAppKey(app, appId, appName)
}

// ---- Layout engine -----------------------------------------------------------

var (
	roomComfortable = roomSize{480, 360}
	roomUsable      = roomSize{320, 240}
)

const roomPeek = 32.0

type roomArea struct {
	Canvas wlRect
	Gap    float64
}

func roomAreaFor(visible wlRect, gap float64) roomArea {
	g := wlSanitizedGap(gap, visible)
	return roomArea{wlCanvas(visible, g), g}
}

func roomPadded(minimums []roomSize, count int) []roomSize {
	if len(minimums) == count {
		return minimums
	}
	return make([]roomSize, max(0, count))
}

// roomDistribute splits total by weights in whole pixels, never below
// minimums, which may overflow.
func roomDistribute(total, gap float64, minimums, weights []float64) []int {
	count := len(minimums)
	if count <= 0 {
		return nil
	}
	available := total - gap*float64(count-1)
	fixed := make([]bool, count)
	sizes := make([]float64, count)
	weightAt := func(i int) float64 {
		if i < len(weights) {
			return weights[i]
		}
		return 1.0
	}
	for {
		flexibleWeight, fixedSpace := 0.0, 0.0
		for i := 0; i < count; i++ {
			if fixed[i] {
				fixedSpace += sizes[i]
			} else {
				flexibleWeight += weightAt(i)
			}
		}
		if flexibleWeight <= 0 {
			break
		}
		for i := 0; i < count; i++ {
			if !fixed[i] {
				sizes[i] = max(0.0, available-fixedSpace) * weightAt(i) / flexibleWeight
			}
		}
		changed := false
		for i := 0; i < count; i++ {
			if !fixed[i] && sizes[i] < minimums[i] {
				sizes[i] = minimums[i]
				fixed[i] = true
				changed = true
			}
		}
		if !changed {
			break
		}
	}
	rounded := make([]int, count)
	sum := 0.0
	for i := 0; i < count; i++ {
		rounded[i] = int(math.Floor(sizes[i]))
		sum += float64(rounded[i])
	}
	spare := int(math.Floor(available - sum))
	order := make([]int, count)
	for i := range order {
		order[i] = i
	}
	slices.SortStableFunc(order, func(a, b int) int {
		ra := sizes[a] - float64(rounded[a])
		rb := sizes[b] - float64(rounded[b])
		if ra != rb {
			if ra > rb {
				return -1
			}
			return 1
		}
		if a < b {
			return -1
		}
		if a > b {
			return 1
		}
		return 0
	})
	for _, index := range order {
		if spare <= 0 {
			break
		}
		rounded[index]++
		spare--
	}
	return rounded
}

func roomGridRects(count, columns int, rect wlRect, gap float64, given []roomSize) []wlRect {
	if count <= 0 {
		return nil
	}
	columns = max(1, columns)
	rows := (count + columns - 1) / columns
	minimums := roomPadded(given, count)
	rowItems := make([][]int, 0, rows)
	rowMinimums := make([]float64, 0, rows)
	for row := 0; row < rows; row++ {
		start := row * columns
		end := min(count, start+columns)
		var items []int
		minHeight := 0.0
		for i := start; i < end; i++ {
			items = append(items, i)
			minHeight = max(minHeight, float64(minimums[i].Height))
		}
		rowItems = append(rowItems, items)
		rowMinimums = append(rowMinimums, minHeight)
	}
	evenRows := make([]float64, rows)
	for i := range evenRows {
		evenRows[i] = 1.0
	}
	heights := roomDistribute(float64(rect.Bottom-rect.Top), gap, rowMinimums, evenRows)
	var frames []wlRect
	y := float64(rect.Top)
	for row := 0; row < rows; row++ {
		items := rowItems[row]
		mins := make([]float64, len(items))
		for j, item := range items {
			mins[j] = float64(minimums[item].Width)
		}
		even := make([]float64, len(items))
		for j := range even {
			even[j] = 1.0
		}
		widths := roomDistribute(float64(rect.Right-rect.Left), gap, mins, even)
		x := float64(rect.Left)
		for _, width := range widths {
			frames = append(frames, wlRounded(x, y, x+float64(width), y+float64(heights[row])))
			x += float64(width) + gap
		}
		y += float64(heights[row]) + gap
	}
	return frames
}

func roomRowMinimumWidth(order []int, columns int, minimums []roomSize, gap float64) float64 {
	best := 0.0
	for start := 0; start < len(order); start += columns {
		end := min(len(order), start+columns)
		sum := 0.0
		for i := start; i < end; i++ {
			sum += float64(minimums[order[i]].Width)
		}
		sum += gap * float64(end-start-1)
		best = max(best, sum)
	}
	return best
}

func roomFocusArrangements(count int, area roomArea, minimums []roomSize) [][]wlRect {
	if count <= 1 {
		return [][]wlRect{{area.Canvas}}
	}
	side := make([]int, 0, count-1)
	for i := 1; i < count; i++ {
		side = append(side, i)
	}
	preferredColumns := 1
	if len(side) > 3 {
		preferredColumns = 2
	}
	orders := [][]int{side}
	widest := side[0]
	for _, index := range side {
		if minimums[index].Width > minimums[widest].Width {
			widest = index
		}
	}
	if widest != side[len(side)-1] && minimums[widest].Width > 0 {
		reordered := make([]int, 0, len(side))
		for _, index := range side {
			if index != widest {
				reordered = append(reordered, index)
			}
		}
		reordered = append(reordered, widest)
		orders = append(orders, reordered)
	}
	type option struct {
		rects       []wlRect
		heroWidth   int
		isPreferred bool
		isReordered bool
		rank        int
	}
	var options []option
	canvas := area.Canvas
	for _, share := range []float64{0.6, 0.5} {
		for columns := 1; columns <= min(3, len(side)); columns++ {
			for orderIndex, order := range orders {
				sideWidth := roomRowMinimumWidth(order, columns, minimums, area.Gap)
				widths := roomDistribute(float64(canvas.Right-canvas.Left), area.Gap,
					[]float64{float64(minimums[0].Width), sideWidth}, []float64{share, 1 - share})
				hero := wlRect{canvas.Left, canvas.Top, canvas.Left + widths[0], canvas.Bottom}
				column := wlRounded(float64(hero.Right)+area.Gap, float64(canvas.Top),
					float64(hero.Right)+area.Gap+float64(widths[1]), float64(canvas.Bottom))
				sideMin := make([]roomSize, 0, len(order))
				for _, index := range order {
					sideMin = append(sideMin, minimums[index])
				}
				cells := roomGridRects(len(order), columns, column, area.Gap, sideMin)
				rects := make([]wlRect, count)
				rects[0] = hero
				for i := 0; i < len(order) && i < len(cells); i++ {
					rects[order[i]] = cells[i]
				}
				options = append(options, option{
					rects:       rects,
					heroWidth:   widths[0],
					isPreferred: columns == preferredColumns && share == 0.6 && orderIndex == 0,
					isReordered: orderIndex > 0,
					rank:        len(options),
				})
			}
		}
	}
	slices.SortStableFunc(options, func(lhs, rhs option) int {
		if lhs.isPreferred != rhs.isPreferred {
			if lhs.isPreferred {
				return -1
			}
			return 1
		}
		if math.Abs(float64(lhs.heroWidth-rhs.heroWidth)) > 1 {
			if lhs.heroWidth > rhs.heroWidth {
				return -1
			}
			return 1
		}
		if lhs.isReordered != rhs.isReordered {
			if !lhs.isReordered {
				return -1
			}
			return 1
		}
		if lhs.rank < rhs.rank {
			return -1
		}
		if lhs.rank > rhs.rank {
			return 1
		}
		return 0
	})
	out := make([][]wlRect, len(options))
	for i := range options {
		out[i] = options[i].rects
	}
	return out
}

func roomStackArrangement(count int, area roomArea, minimums []roomSize) []wlRect {
	canvas := area.Canvas
	if count <= 1 {
		return []wlRect{canvas}
	}
	var sideMinimum roomSize
	for i := 1; i < count; i++ {
		sideMinimum.Width = max(sideMinimum.Width, minimums[i].Width)
		sideMinimum.Height = max(sideMinimum.Height, minimums[i].Height)
	}
	widths := roomDistribute(float64(canvas.Right-canvas.Left), area.Gap,
		[]float64{float64(minimums[0].Width), float64(sideMinimum.Width)}, []float64{0.6, 0.4})
	hero := wlRect{canvas.Left, canvas.Top, canvas.Left + widths[0], canvas.Bottom}
	behind := count - 2
	peek := min(roomPeek, math.Floor(max(0.0, (float64(canvas.Bottom-canvas.Top)-float64(sideMinimum.Height))/
		float64(max(1, behind)))))
	height := float64(canvas.Bottom-canvas.Top) - peek*float64(behind)
	x := float64(hero.Right) + area.Gap
	frames := []wlRect{hero}
	for index := 0; index < count-1; index++ {
		y := float64(canvas.Top) + peek*float64(behind-index)
		frames = append(frames, wlRounded(x, y, x+float64(widths[1]), y+height))
	}
	return frames
}

func roomArrangements(count int, kind roomKind, area roomArea, given []roomSize) [][]wlRect {
	minimums := slices.Clone(given)
	for i := range minimums {
		minimums[i].Width = max(minimums[i].Width, roomUsable.Width)
		minimums[i].Height = max(minimums[i].Height, roomUsable.Height)
	}
	if kind == roomFocus {
		return roomFocusArrangements(count, area, minimums)
	}
	if kind == roomColumns {
		preferred := min(count, 4)
		var out [][]wlRect
		for columns := preferred; columns >= 1; columns-- {
			out = append(out, roomGridRects(count, columns, area.Canvas, area.Gap, minimums))
		}
		return out
	}
	preferred := int(math.Ceil(math.Sqrt(float64(count))))
	candidates := []int{preferred, preferred + 1, max(1, preferred-1)}
	var out [][]wlRect
	for _, columns := range candidates {
		if columns <= count {
			out = append(out, roomGridRects(count, columns, area.Canvas, area.Gap, minimums))
		}
	}
	return out
}

func roomOverflow(rects []wlRect, box wlRect) float64 {
	sum := 0.0
	for _, r := range rects {
		sum += float64(max(0, box.Left-r.Left)) + float64(max(0, r.Right-box.Right)) +
			float64(max(0, box.Top-r.Top)) + float64(max(0, r.Bottom-box.Bottom))
	}
	return sum
}

func roomWorks(rects []wlRect, box wlRect) bool {
	if roomOverflow(rects, box) >= 1 {
		return false
	}
	for _, r := range rects {
		if r.Right-r.Left < roomUsable.Width-1 || r.Bottom-r.Top < roomUsable.Height-1 {
			return false
		}
	}
	return true
}

func roomFits(count int, kind roomKind, visible wlRect, gap float64, minimums []roomSize) bool {
	if count <= 0 {
		return false
	}
	if kind == roomAuto || kind == roomStack || kind == roomCustom || kind == roomSaved {
		return true
	}
	area := roomAreaFor(visible, gap)
	for _, rects := range roomArrangements(count, kind, area, roomPadded(minimums, count)) {
		if roomWorks(rects, area.Canvas) {
			return true
		}
	}
	return false
}

func roomAutoKind(count int, visible wlRect, gap float64, given []roomSize) roomKind {
	if count <= 1 {
		return roomFocus
	}
	area := roomAreaFor(visible, gap)
	minimums := roomPadded(given, count)
	order := [3]roomKind{roomGrid, roomColumns, roomFocus}
	if count <= 4 {
		order = [3]roomKind{roomFocus, roomColumns, roomGrid}
	} else {
		order = [3]roomKind{roomGrid, roomColumns, roomFocus}
	}
	for _, kind := range order {
		var options [][]wlRect
		for _, rects := range roomArrangements(count, kind, area, minimums) {
			if kind == roomColumns {
				singleRow := true
				for i := 1; i < len(rects); i++ {
					if rects[i].Top != rects[0].Top {
						singleRow = false
					}
				}
				if !singleRow {
					continue
				}
			}
			options = append(options, rects)
		}
		var fit []wlRect
		found := false
		for _, rects := range options {
			if roomWorks(rects, area.Canvas) {
				fit = rects
				found = true
				break
			}
		}
		if !found {
			continue
		}
		roomy := true
		for i := 1; i < len(fit); i++ {
			r := fit[i]
			if r.Right-r.Left < roomComfortable.Width-1 || r.Bottom-r.Top < roomComfortable.Height-1 {
				roomy = false
			}
		}
		if roomy {
			return kind
		}
	}
	return roomStack
}

func roomFrames(count int, kind roomKind, visible wlRect, gap float64, given []roomSize) []wlRect {
	if count <= 0 {
		return nil
	}
	area := roomAreaFor(visible, gap)
	minimums := roomPadded(given, count)
	if kind == roomAuto || kind == roomCustom || kind == roomSaved {
		tidy := roomAutoKind(count, visible, gap, minimums)
		return roomFrames(count, tidy, visible, gap, minimums)
	}
	if kind == roomStack {
		out := roomStackArrangement(count, area, minimums)
		for i := range out {
			out[i] = wlClamped(out[i], area.Canvas)
		}
		return out
	}
	candidates := roomArrangements(count, kind, area, minimums)
	var best []wlRect
	bestSet := false
	least := 0.0
	for _, rects := range candidates {
		if roomWorks(rects, area.Canvas) {
			best = rects
			bestSet = true
			break
		}
	}
	if !bestSet {
		for _, rects := range candidates {
			spill := roomOverflow(rects, area.Canvas)
			if !bestSet || spill < least {
				best = rects
				bestSet = true
				least = spill
			}
		}
	}
	out := append([]wlRect(nil), best...)
	for i := range out {
		out[i] = wlClamped(out[i], area.Canvas)
	}
	return out
}

func roomIsClean(rects []wlRect, box wlRect) bool {
	if roomOverflow(rects, box) >= 1 {
		return false
	}
	for i := 0; i < len(rects); i++ {
		for j := i + 1; j < len(rects); j++ {
			shared := wlIntersect(rects[i], rects[j])
			if shared.Right-shared.Left > 1 && shared.Bottom-shared.Top > 1 {
				return false
			}
		}
	}
	return true
}

// ---- The grid ----------------------------------------------------------------

const roomGridUnits = 12

func roomGridValid(cells []roomCell) bool {
	for _, c := range cells {
		if c.Column < 0 || c.Column >= roomGridUnits || c.Row < 0 || c.Row >= roomGridUnits {
			return false
		}
		if c.Columns <= 0 || c.Columns > roomGridUnits-c.Column {
			return false
		}
		if c.Rows <= 0 || c.Rows > roomGridUnits-c.Row {
			return false
		}
	}
	return true
}

func roomCellOverlaps(lhs, rhs roomCell) bool {
	return lhs.Column < rhs.Column+rhs.Columns && rhs.Column < lhs.Column+lhs.Columns &&
		lhs.Row < rhs.Row+rhs.Rows && rhs.Row < lhs.Row+lhs.Rows
}

// roomFillingHoles grows each window into empty grid space beside it, so no
// hole survives loose dragging.
func roomFillingHoles(cells []roomCell) []roomCell {
	if !roomGridValid(cells) {
		return cells
	}
	isFree := func(column, row int, except int) bool {
		if column < 0 || column >= roomGridUnits || row < 0 || row >= roomGridUnits {
			return false
		}
		for other := range cells {
			if other == except {
				continue
			}
			c := cells[other]
			if column >= c.Column && column < c.Column+c.Columns && row >= c.Row && row < c.Row+c.Rows {
				return false
			}
		}
		return true
	}
	grew := true
	for grew {
		grew = false
		for index := range cells {
			cell := cells[index]
			left, right := true, true
			for row := cell.Row; row < cell.Row+cell.Rows; row++ {
				if !isFree(cell.Column-1, row, index) {
					left = false
				}
				if !isFree(cell.Column+cell.Columns, row, index) {
					right = false
				}
			}
			if left {
				cells[index].Column--
				cells[index].Columns++
				grew = true
			}
			if right {
				cells[index].Columns++
				grew = true
			}
			columnStart := cells[index].Column
			columnEnd := cells[index].Column + cells[index].Columns
			up, down := true, true
			for column := columnStart; column < columnEnd; column++ {
				if !isFree(column, cell.Row-1, index) {
					up = false
				}
				if !isFree(column, cell.Row+cell.Rows, index) {
					down = false
				}
			}
			if up {
				cells[index].Row--
				cells[index].Rows++
				grew = true
			}
			if down {
				cells[index].Rows++
				grew = true
			}
		}
	}
	return cells
}

func roomCellsFor(framesIn []wlRect, visible wlRect, gap float64) ([]roomCell, bool) {
	if visible.Right-visible.Left <= 0 || visible.Bottom-visible.Top <= 0 {
		return nil, false
	}
	area := roomAreaFor(visible, gap)
	box := area.Canvas
	w := float64(box.Right - box.Left)
	h := float64(box.Bottom - box.Top)
	if math.IsNaN(w) || math.IsInf(w, 0) || math.IsNaN(h) || math.IsInf(h, 0) || w <= 0 || h <= 0 {
		return nil, false
	}
	snap := func(value, origin, length float64) int {
		v := int64(math.Round((value - origin) / length * roomGridUnits))
		return int(max(int64(0), min(int64(roomGridUnits), v)))
	}
	var cells []roomCell
	for _, frame := range framesIn {
		column := snap(float64(frame.Left), float64(box.Left), w)
		end := snap(float64(frame.Right), float64(box.Left), w)
		row := snap(float64(frame.Top), float64(box.Top), h)
		bottom := snap(float64(frame.Bottom), float64(box.Top), h)
		if end <= column || bottom <= row {
			return nil, false
		}
		cells = append(cells, roomCell{column, end - column, row, bottom - row})
	}
	for i := 0; i < len(cells); i++ {
		for j := i + 1; j < len(cells); j++ {
			if roomCellOverlaps(cells[i], cells[j]) {
				return nil, false
			}
		}
	}
	return roomFillingHoles(cells), true
}

func roomGridFrames(givenCells []roomCell, visible wlRect, gap float64, givenMinimums []roomSize) ([]wlRect, bool) {
	if !roomGridValid(givenCells) {
		return nil, false
	}
	area := roomAreaFor(visible, gap)
	box := area.Canvas
	var minimums []roomSize
	if len(givenMinimums) == len(givenCells) {
		minimums = givenMinimums
	} else {
		minimums = make([]roomSize, len(givenCells))
	}
	cells := roomFillingHoles(slices.Clone(givenCells))
	var columnMinimums, rowMinimums [roomGridUnits]float64
	for i := range cells {
		c := cells[i]
		perColumn := (float64(minimums[i].Width) - area.Gap*float64(c.Columns-1)) / float64(c.Columns)
		for column := c.Column; column < c.Column+c.Columns; column++ {
			columnMinimums[column] = max(columnMinimums[column], perColumn)
		}
		perRow := (float64(minimums[i].Height) - area.Gap*float64(c.Rows-1)) / float64(c.Rows)
		for row := c.Row; row < c.Row+c.Rows; row++ {
			rowMinimums[row] = max(rowMinimums[row], perRow)
		}
	}
	even := make([]float64, roomGridUnits)
	for i := range even {
		even[i] = 1.0
	}
	colMins := make([]float64, roomGridUnits)
	rowMins := make([]float64, roomGridUnits)
	copy(colMins, columnMinimums[:])
	copy(rowMins, rowMinimums[:])
	widths := roomDistribute(float64(box.Right-box.Left), area.Gap, colMins, even)
	heights := roomDistribute(float64(box.Bottom-box.Top), area.Gap, rowMins, even)
	edge := func(sizes []int, start float64, index int) float64 {
		value := start
		for i := 0; i < index; i++ {
			value += float64(sizes[i])
		}
		return value + area.Gap*float64(index)
	}
	out := make([]wlRect, 0, len(cells))
	for _, cell := range cells {
		left := edge(widths, float64(box.Left), cell.Column)
		right := edge(widths, float64(box.Left), cell.Column+cell.Columns) - area.Gap
		top := edge(heights, float64(box.Top), cell.Row)
		bottom := edge(heights, float64(box.Top), cell.Row+cell.Rows) - area.Gap
		out = append(out, wlRounded(left, top, right, bottom))
	}
	return out, true
}

// ---- The room record ---------------------------------------------------------

type roomUnitFrame struct {
	X, Y, Width, Height float64
}

func roomDefaultUnitFrame() roomUnitFrame {
	return roomUnitFrame{0, 0, 1, 1}
}

type roomWindow struct {
	App, AppID, AppName, Title string
	// shortcut: window handles are session-only, so rooms match by app and
	// title after a restart.
	Hwnd      uint64 // runtime only, never written to rooms.ini
	UnitFrame roomUnitFrame
	Cell      *roomCell
}

type room struct {
	Name             string
	Windows          []roomWindow
	Layout           roomKind
	LayoutsByDisplay map[string]roomKind
	LastEntered      int64 // unix seconds, 0 never
}

func (r room) layoutOn(display string) roomKind {
	if kind, ok := r.LayoutsByDisplay[layFolded(display)]; ok {
		return kind
	}
	return r.Layout
}

func roomMakeUnitFrame(frame, visible wlRect) roomUnitFrame {
	w := visible.Right - visible.Left
	h := visible.Bottom - visible.Top
	if w <= 0 || h <= 0 {
		return roomDefaultUnitFrame()
	}
	fraction := func(value float64) float64 { return math.Round(value*10000.0) / 10000.0 }
	return roomUnitFrame{
		X:      fraction(float64(frame.Left-visible.Left) / float64(w)),
		Y:      fraction(float64(frame.Top-visible.Top) / float64(h)),
		Width:  fraction(float64(frame.Right-frame.Left) / float64(w)),
		Height: fraction(float64(frame.Bottom-frame.Top) / float64(h)),
	}
}

func roomFrameIn(u roomUnitFrame, visible wlRect) wlRect {
	w := float64(visible.Right - visible.Left)
	h := float64(visible.Bottom - visible.Top)
	return wlRounded(float64(visible.Left)+u.X*w, float64(visible.Top)+u.Y*h,
		float64(visible.Left)+(u.X+u.Width)*w, float64(visible.Top)+(u.Y+u.Height)*h)
}

// ---- Reading and learning an arrangement ------------------------------------

type roomReading struct {
	Kind     roomKind
	Order    []int
	Distance float64
	Cells    []roomCell
}

func roomRectDistance(a, b wlRect) float64 {
	return (math.Abs(float64(a.Left-b.Left)) + math.Abs(float64(a.Top-b.Top)) +
		math.Abs(float64(a.Right-b.Right)) + math.Abs(float64(a.Bottom-b.Bottom))) / 4.0
}

const roomArrangementTolerance = 40.0

func roomReadArrangement(framesIn []wlRect, visible wlRect, gap float64, minimums []roomSize) roomReading {
	count := len(framesIn)
	identity := roomReading{Order: make([]int, count)}
	for i := 0; i < count; i++ {
		identity.Order[i] = i
	}
	if count <= 1 {
		identity.Kind = roomSaved
		if count == 1 {
			identity.Kind = roomFocus
		}
		identity.Distance = 0
		return identity
	}
	best := roomReading{Kind: roomSaved, Order: identity.Order, Distance: math.Inf(1)}
	for _, kind := range []roomKind{roomFocus, roomStack, roomColumns, roomGrid} {
		spots := roomFrames(count, kind, visible, gap, minimums)
		used := make([]bool, count)
		var order []int
		worst := 0.0
		for _, spot := range spots {
			nearest := -1
			nearestDistance := math.Inf(1)
			for i := 0; i < count; i++ {
				if used[i] {
					continue
				}
				d := roomRectDistance(framesIn[i], spot)
				if d < nearestDistance {
					nearestDistance = d
					nearest = i
				}
			}
			if nearest < 0 {
				break
			}
			used[nearest] = true
			order = append(order, nearest)
			worst = max(worst, nearestDistance)
		}
		if len(order) == count && worst < best.Distance {
			best.Kind = kind
			best.Order = order
			best.Distance = worst
			best.Cells = nil
		}
	}
	if best.Distance <= roomArrangementTolerance {
		return best
	}
	if cells, ok := roomCellsFor(framesIn, visible, gap); ok {
		return roomReading{Kind: roomCustom, Order: identity.Order, Distance: best.Distance, Cells: cells}
	}
	return roomReading{Kind: roomSaved, Order: identity.Order, Distance: best.Distance}
}

type roomLiveWindow struct {
	Hwnd      uint64
	App       string
	AppID     string
	AppName   string
	Title     string
	Frame     wlRect
	Minimized bool
	Maximized bool
}

// roomLearnRoom rebuilds room from open windows, then appends kept members no
// open window filled.
func roomLearnRoom(roomIn room, windows []roomLiveWindow, kept []roomWindow, screen roomDisplay,
	spansDisplays bool, gap float64, minimums []roomSize, keepsOrder bool) (room, roomReading) {
	framesIn := make([]wlRect, 0, len(windows))
	for _, w := range windows {
		framesIn = append(framesIn, w.Frame)
	}
	reading := roomReadArrangement(framesIn, screen.Work, gap, minimums)
	if spansDisplays || (keepsOrder && reading.Kind == roomSaved) {
		reading.Kind = roomAuto
		reading.Order = make([]int, len(windows))
		for i := range windows {
			reading.Order[i] = i
		}
		reading.Cells = nil
	}
	var ordered []int
	if keepsOrder {
		for i := range windows {
			ordered = append(ordered, i)
		}
	} else {
		for _, index := range reading.Order {
			if index >= 0 && index < len(windows) {
				ordered = append(ordered, index)
			}
		}
		if len(ordered) != len(windows) {
			ordered = ordered[:0]
			for i := range windows {
				ordered = append(ordered, i)
			}
		}
	}
	learned := make([]roomWindow, 0, len(ordered))
	for _, i := range ordered {
		live := windows[i]
		learned = append(learned, roomWindow{
			App:       live.App,
			AppID:     live.AppID,
			AppName:   live.AppName,
			Title:     live.Title,
			Hwnd:      live.Hwnd,
			UnitFrame: roomMakeUnitFrame(live.Frame, screen.Work),
		})
	}
	if reading.Kind == roomCustom && reading.Cells != nil && len(reading.Cells) == len(learned) {
		for i := range learned {
			c := reading.Cells[i]
			learned[i].Cell = &c
		}
	}
	updated := room{
		Name:             roomIn.Name,
		Layout:           roomIn.Layout,
		LastEntered:      roomIn.LastEntered,
		LayoutsByDisplay: make(map[string]roomKind, len(roomIn.LayoutsByDisplay)+1),
	}
	for k, v := range roomIn.LayoutsByDisplay {
		updated.LayoutsByDisplay[k] = v
	}
	updated.Windows = append(append([]roomWindow(nil), learned...), kept...)
	updated.LayoutsByDisplay[layFolded(screen.Device)] = reading.Kind
	return updated, reading
}

// ---- Matching ----------------------------------------------------------------

func roomSameAppStrings(appA, appIdA, appB, appIdB string) bool {
	return laySameIdentity(appA, appIdA, appB, appIdB)
}

// roomSameAppWindow matches a saved window to a live one; an app picked from
// the launcher has no exe path yet, so its launched window is found by name.
func roomSameAppWindow(saved roomWindow, live roomLiveWindow) bool {
	if laySameIdentity(saved.App, saved.AppID, live.App, live.AppID) {
		return true
	}
	return saved.App == "" && saved.AppName != "" && live.AppName != "" &&
		strings.EqualFold(saved.AppName, live.AppName)
}

func roomIsClaimed(window roomLiveWindow, claimed map[uint64]bool) bool {
	return window.Hwnd != 0 && claimed[window.Hwnd]
}

// roomMatchWindows maps room window index to open window index, or -1.
// Claimed windows go last: other rooms hold them.
func roomMatchWindows(saved []roomWindow, live []roomLiveWindow, claimed map[uint64]bool) []int {
	result := make([]int, len(saved))
	for i := range result {
		result[i] = -1
	}
	used := make([]bool, len(live))
	pass := func(accepts func(roomWindow, roomLiveWindow) bool) {
		for i := range saved {
			if result[i] >= 0 {
				continue
			}
			for j := range live {
				if used[j] || !roomSameAppWindow(saved[i], live[j]) || !accepts(saved[i], live[j]) {
					continue
				}
				result[i] = j
				used[j] = true
				break
			}
		}
	}
	pass(func(s roomWindow, l roomLiveWindow) bool { return s.Hwnd != 0 && s.Hwnd == l.Hwnd })
	pass(func(s roomWindow, l roomLiveWindow) bool { return s.Title != "" && s.Title == l.Title })
	pass(func(s roomWindow, l roomLiveWindow) bool {
		return laySimilarTitle(s.Title, l.Title) && !roomIsClaimed(l, claimed)
	})
	pass(func(_ roomWindow, l roomLiveWindow) bool { return !roomIsClaimed(l, claimed) })
	pass(func(roomWindow, roomLiveWindow) bool { return true })
	return result
}

// ---- Parking -----------------------------------------------------------------

func roomOverlapArea(a, b wlRect) int64 {
	shared := wlIntersect(a, b)
	return int64(shared.Right-shared.Left) * int64(shared.Bottom-shared.Top)
}

// roomParkingOrigin keeps a 1-px sliver on visible so Windows keeps the
// window; no corner may spill onto a display.
func roomParkingOrigin(size roomSize, visible wlRect, avoiding []wlRect) roomPoint {
	corners := [4]roomPoint{
		{visible.Right - 1, visible.Bottom - 1},
		{visible.Left + 1 - size.Width, visible.Bottom - 1},
		{visible.Right - 1, visible.Top + 1 - size.Height},
		{visible.Left + 1 - size.Width, visible.Top + 1 - size.Height},
	}
	parkedRect := func(p roomPoint) wlRect {
		return wlRect{p.X, p.Y, p.X + size.Width, p.Y + size.Height}
	}
	spill := func(p roomPoint) int64 {
		var sum int64
		parked := parkedRect(p)
		for _, other := range avoiding {
			sum += roomOverlapArea(other, parked)
		}
		return sum
	}
	for _, p := range corners {
		if spill(p) == 0 {
			return p
		}
	}
	best := corners[0]
	least := spill(best)
	for i := 1; i < 4; i++ {
		value := spill(corners[i])
		if value < least {
			least = value
			best = corners[i]
		}
	}
	return best
}

// roomReturnFrame gives a way back on a connected display; one on a gone
// display comes to the first display, fitted.
func roomReturnFrame(frame wlRect, screens []wlRect) wlRect {
	if len(screens) == 0 {
		return frame
	}
	for _, screen := range screens {
		if roomOverlapArea(screen, frame) > 0 {
			return frame
		}
	}
	first := screens[0]
	w := min(frame.Right-frame.Left, first.Right-first.Left)
	h := min(frame.Bottom-frame.Top, first.Bottom-first.Top)
	cx := (float64(first.Left) + float64(first.Right)) / 2.0
	cy := (float64(first.Top) + float64(first.Bottom)) / 2.0
	return wlRounded(cx-float64(w)/2.0, cy-float64(h)/2.0, cx+float64(w)/2.0, cy+float64(h)/2.0)
}

// ---- The plan ----------------------------------------------------------------

type roomPlacement struct {
	Index int
	Hwnd  uint64
	Frame wlRect
}

type roomPlan struct {
	Placements []roomPlacement
	Missing    []int
	Parks      []uint64
	Keeps      map[string]bool
}

func roomMinimumFor(minimums map[string]roomSize, w roomWindow) roomSize {
	if minimums == nil {
		return roomSize{}
	}
	if size, ok := minimums[roomAppKey(w.App, w.AppID, w.AppName)]; ok {
		return size
	}
	return roomSize{}
}

func roomPlanFrames(roomIn room, indices []int, kind roomKind, visible wlRect, gap float64, minimums []roomSize) []wlRect {
	count := len(indices)
	automatic := func() []wlRect {
		return roomFrames(count, roomAuto, visible, gap, minimums)
	}
	if kind == roomSaved {
		var rects []wlRect
		for _, index := range indices {
			if index < 0 || index >= len(roomIn.Windows) {
				continue
			}
			home := roomReturnFrame(roomFrameIn(roomIn.Windows[index].UnitFrame, visible), []wlRect{visible})
			rects = append(rects, wlClamped(home, visible))
		}
		inside := len(rects) == count && len(rects) == len(indices)
		for _, r := range rects {
			if r.Left < visible.Left || r.Top < visible.Top || r.Right > visible.Right || r.Bottom > visible.Bottom {
				inside = false
			}
		}
		if inside {
			return rects
		}
		return automatic()
	}
	if kind == roomCustom {
		var cells []roomCell
		for _, index := range indices {
			if index >= 0 && index < len(roomIn.Windows) && roomIn.Windows[index].Cell != nil {
				cells = append(cells, *roomIn.Windows[index].Cell)
			}
		}
		if len(cells) != count || count != len(roomIn.Windows) {
			return automatic()
		}
		rects, ok := roomGridFrames(cells, visible, gap, minimums)
		if !ok {
			return automatic()
		}
		box := roomAreaFor(visible, gap).Canvas
		expanded := wlRect{box.Left - 1, box.Top - 1, box.Right + 1, box.Bottom + 1}
		if roomIsClean(rects, expanded) {
			return rects
		}
		return automatic()
	}
	if kind == roomFocus || kind == roomColumns || kind == roomGrid {
		if !roomFits(count, kind, visible, gap, minimums) {
			return automatic()
		}
		return roomFrames(count, kind, visible, gap, minimums)
	}
	return roomFrames(count, kind, visible, gap, minimums)
}

func roomMakePlan(roomIn room, live []roomLiveWindow, screen roomDisplay, gap float64,
	minimums map[string]roomSize, claimed map[uint64]bool) roomPlan {
	plan := roomPlan{Keeps: map[string]bool{}}
	assignment := roomMatchWindows(roomIn.Windows, live, claimed)
	var found []int
	for i := range roomIn.Windows {
		if assignment[i] >= 0 {
			found = append(found, i)
		} else {
			plan.Missing = append(plan.Missing, i)
		}
	}
	sizes := make([]roomSize, 0, len(found))
	for _, index := range found {
		sizes = append(sizes, roomMinimumFor(minimums, roomIn.Windows[index]))
	}
	targetFrames := roomPlanFrames(roomIn, found, roomIn.layoutOn(screen.Device), screen.Work, gap, sizes)
	for i := 0; i < len(found) && i < len(targetFrames); i++ {
		liveIndex := assignment[found[i]]
		if liveIndex < 0 || liveIndex >= len(live) {
			continue
		}
		plan.Placements = append(plan.Placements, roomPlacement{found[i], live[liveIndex].Hwnd, targetFrames[i]})
	}
	placed := map[uint64]bool{}
	roomApps := map[string]bool{}
	for _, p := range plan.Placements {
		placed[p.Hwnd] = true
		w := roomIn.Windows[p.Index]
		roomApps[roomAppKey(w.App, w.AppID, w.AppName)] = true
	}
	for _, w := range live {
		if placed[w.Hwnd] || w.Minimized {
			continue
		}
		if roomApps[roomAppKey(w.App, w.AppID, w.AppName)] {
			plan.Parks = append(plan.Parks, w.Hwnd)
		}
	}
	for _, w := range roomIn.Windows {
		plan.Keeps[roomAppKey(w.App, w.AppID, w.AppName)] = true
	}
	return plan
}

// roomLayoutChoices returns every layout that fits here and looks unlike the
// others.
func roomLayoutChoices(roomIn room, live []roomLiveWindow, screen roomDisplay, gap float64,
	minimums map[string]roomSize, claimed map[uint64]bool) []roomKind {
	visible := screen.Work
	assignment := roomMatchWindows(roomIn.Windows, live, claimed)
	var present []int
	for i := range roomIn.Windows {
		if assignment[i] >= 0 {
			present = append(present, i)
		}
	}
	count := len(present)
	current := roomIn.layoutOn(screen.Device)
	if count <= 1 {
		if current == roomAuto {
			return []roomKind{roomAuto}
		}
		return []roomKind{roomAuto, current}
	}
	sizes := make([]roomSize, 0, len(present))
	for _, index := range present {
		sizes = append(sizes, roomMinimumFor(minimums, roomIn.Windows[index]))
	}
	autoFrames := roomFrames(count, roomAuto, visible, gap, sizes)
	var seen [][]wlRect
	var choices []roomKind
	for _, kind := range roomAllKinds() {
		if kind == roomCustom {
			complete := count == len(roomIn.Windows)
			for _, index := range present {
				if roomIn.Windows[index].Cell == nil {
					complete = false
				}
			}
			if complete && !slices.Equal(roomPlanFrames(roomIn, present, roomCustom, visible, gap, sizes), autoFrames) {
				choices = append(choices, kind)
			}
		} else if kind == roomSaved {
			if current == roomSaved {
				choices = append(choices, kind)
			}
		} else {
			if !roomFits(count, kind, visible, gap, sizes) {
				continue
			}
			rects := roomFrames(count, kind, visible, gap, sizes)
			if kind != roomAuto && rectsIn(seen, rects) {
				continue
			}
			seen = append(seen, rects)
			choices = append(choices, kind)
		}
	}
	tidy := false
	for _, kind := range choices {
		if kind == roomFocus || kind == roomColumns || kind == roomGrid {
			tidy = true
		}
	}
	if current != roomStack && tidy {
		choices = slices.DeleteFunc(choices, func(k roomKind) bool { return k == roomStack })
	}
	return choices
}

func rectsIn(list [][]wlRect, rects []wlRect) bool {
	for _, other := range list {
		if slices.Equal(other, rects) {
			return true
		}
	}
	return false
}

func roomNextLayout(current roomKind, choices []roomKind, backwards bool) (roomKind, bool) {
	if len(choices) <= 1 {
		return 0, false
	}
	index := 0
	for i, kind := range choices {
		if kind == current {
			index = i
			break
		}
	}
	step := 1
	if backwards {
		step = len(choices) - 1
	}
	next := (index + step) % len(choices)
	return choices[next], true
}

// ---- rooms.ini ---------------------------------------------------------------

func roomParseUnitFrame(text string) (roomUnitFrame, bool) {
	parts := layCommaFields(text)
	if len(parts) != 4 {
		return roomUnitFrame{}, false
	}
	var v [4]float64
	for i := 0; i < 4; i++ {
		var ok bool
		v[i], ok = layParseNumber(parts[i])
		if !ok {
			return roomUnitFrame{}, false
		}
	}
	if math.IsNaN(v[0]) || math.IsInf(v[0], 0) || math.IsNaN(v[1]) || math.IsInf(v[1], 0) ||
		math.IsNaN(v[2]) || math.IsInf(v[2], 0) || math.IsNaN(v[3]) || math.IsInf(v[3], 0) ||
		v[2] <= 0 || v[3] <= 0 {
		return roomUnitFrame{}, false
	}
	return roomUnitFrame{v[0], v[1], v[2], v[3]}, true
}

func roomParseCell(text string) (roomCell, bool) {
	parts := layCommaFields(text)
	if len(parts) != 4 {
		return roomCell{}, false
	}
	var v [4]int
	for i := 0; i < 4; i++ {
		var ok bool
		v[i], ok = layParseInt(parts[i])
		if !ok {
			return roomCell{}, false
		}
	}
	c := roomCell{v[0], v[1], v[2], v[3]}
	if !roomGridValid([]roomCell{c}) {
		return roomCell{}, false
	}
	return c, true
}

func roomFormatUnitFrame(f roomUnitFrame) string {
	return layFormatFraction(f.X) + "," + layFormatFraction(f.Y) + "," +
		layFormatFraction(f.Width) + "," + layFormatFraction(f.Height)
}

func roomWriteRooms(all []room) string {
	var out strings.Builder
	out.WriteString("; NanoCast window rooms. One room per [Name] section.\n" +
		"; layout=auto|focus|stack|columns|grid|custom|saved; display.<device>=<layout>;\n" +
		"; frame=x,y,width,height as fractions of the display's work area; cell=column,columns,row,rows.\n")
	for _, roomVal := range all {
		out.WriteString("\n[" + layOneLine(roomVal.Name) + "]\n")
		out.WriteString("layout=" + roomKindName(roomVal.Layout) + "\n")
		if roomVal.LastEntered > 0 {
			out.WriteString("entered=" + strconv.FormatInt(roomVal.LastEntered, 10) + "\n")
		}
		displays := make([]string, 0, len(roomVal.LayoutsByDisplay))
		for display := range roomVal.LayoutsByDisplay {
			displays = append(displays, display)
		}
		sort.Strings(displays)
		for _, display := range displays {
			out.WriteString("display." + layOneLine(display) + "=" + roomKindName(roomVal.LayoutsByDisplay[display]) + "\n")
		}
		for i, w := range roomVal.Windows {
			p := strconv.Itoa(i+1) + "."
			if w.App != "" {
				out.WriteString(p + "app=" + layOneLine(w.App) + "\n")
			}
			if w.AppID != "" {
				out.WriteString(p + "appId=" + layOneLine(w.AppID) + "\n")
			}
			if w.AppName != "" {
				out.WriteString(p + "appName=" + layOneLine(w.AppName) + "\n")
			}
			if w.Title != "" {
				out.WriteString(p + "title=" + layOneLine(w.Title) + "\n")
			}
			out.WriteString(p + "frame=" + roomFormatUnitFrame(w.UnitFrame) + "\n")
			if w.Cell != nil {
				out.WriteString(p + "cell=" + strconv.Itoa(w.Cell.Column) + "," + strconv.Itoa(w.Cell.Columns) + "," +
					strconv.Itoa(w.Cell.Row) + "," + strconv.Itoa(w.Cell.Rows) + "\n")
			}
		}
	}
	return out.String()
}

func roomParseRooms(input string) []room {
	type builder struct {
		name             string
		layout           roomKind
		entered          int64
		layoutsByDisplay map[string]roomKind
		windows          map[int]*roomWindow
	}
	var raw []builder
	current := -1
	pos := 0
	if strings.HasPrefix(input, "\uFEFF") {
		pos = len("\uFEFF")
	}
	for pos < len(input) {
		end := pos
		for end < len(input) && input[end] != '\n' && input[end] != '\r' {
			end++
		}
		line := layTrim(input[pos:end])
		last := end >= len(input)
		pos = end
		if !last {
			pos = end + 1
			if input[end] == '\r' && pos < len(input) && input[pos] == '\n' {
				pos++
			}
		}
		if line == "" || line[0] == ';' || line[0] == '#' {
			if last {
				break
			}
			continue
		}
		if len(line) >= 2 && line[0] == '[' && line[len(line)-1] == ']' {
			name := layTrim(line[1 : len(line)-1])
			if name != "" && !strings.ContainsRune(name, 0) {
				raw = append(raw, builder{name: name, layout: roomAuto, layoutsByDisplay: map[string]roomKind{}, windows: map[int]*roomWindow{}})
				current = len(raw) - 1
			} else {
				current = -1
			}
			continue
		}
		if current < 0 {
			continue
		}
		eq := strings.IndexByte(line, '=')
		if eq < 0 {
			continue
		}
		key := layTrim(line[:eq])
		value := layTrim(line[eq+1:])
		if strings.ContainsRune(value, 0) {
			continue
		}
		b := &raw[current]
		if strings.EqualFold(key, "layout") {
			if kind, ok := roomParseKind(value); ok {
				b.layout = kind
			}
			continue
		}
		if strings.EqualFold(key, "entered") {
			if value == "" {
				b.entered = 0
			} else if v, err := strconv.ParseInt(value, 10, 64); err == nil && v >= 0 {
				b.entered = v
			}
			continue
		}
		if len(key) > 8 && strings.EqualFold(key[:8], "display.") {
			display := layTrim(key[8:])
			if kind, ok := roomParseKind(value); ok && display != "" {
				b.layoutsByDisplay[layFolded(display)] = kind
			}
			continue
		}
		dot := strings.IndexByte(key, '.')
		if dot < 0 {
			continue
		}
		number, ok := layParseInt(key[:dot])
		if !ok || number < 1 || number > roomMaxWindows {
			continue
		}
		field := key[dot+1:]
		w := b.windows[number]
		if w == nil {
			w = &roomWindow{UnitFrame: roomDefaultUnitFrame()}
			b.windows[number] = w
		}
		switch {
		case strings.EqualFold(field, "app"):
			w.App = value
		case strings.EqualFold(field, "appId") || strings.EqualFold(field, "aumid"):
			w.AppID = value
		case strings.EqualFold(field, "appName"):
			w.AppName = value
		case strings.EqualFold(field, "title"):
			w.Title = value
		case strings.EqualFold(field, "frame") || strings.EqualFold(field, "rect"):
			if u, ok := roomParseUnitFrame(value); ok {
				w.UnitFrame = u
			}
		case strings.EqualFold(field, "cell"):
			if c, ok := roomParseCell(value); ok {
				w.Cell = &c
			}
		}
	}

	cleaned := make([]room, 0, len(raw))
	names := map[string]bool{}
	for _, b := range raw {
		roomVal := room{
			Name:             layTrim(b.name),
			Layout:           b.layout,
			LastEntered:      b.entered,
			LayoutsByDisplay: make(map[string]roomKind, len(b.layoutsByDisplay)),
		}
		for k, v := range b.layoutsByDisplay {
			roomVal.LayoutsByDisplay[k] = v
		}
		numbers := make([]int, 0, len(b.windows))
		for number := range b.windows {
			numbers = append(numbers, number)
		}
		sort.Ints(numbers)
		for _, number := range numbers {
			w := *b.windows[number]
			if w.Cell != nil {
				c := *w.Cell
				w.Cell = &c
			}
			w.App = layOneLine(w.App)
			w.AppID = layOneLine(w.AppID)
			w.AppName = layOneLine(w.AppName)
			w.Title = layOneLine(w.Title)
			if w.App == "" && w.AppID == "" {
				continue
			}
			if w.AppName == "" {
				if w.App == "" {
					w.AppName = w.AppID
				} else {
					w.AppName = w.App
				}
			}
			if math.IsNaN(w.UnitFrame.X) || math.IsInf(w.UnitFrame.X, 0) ||
				math.IsNaN(w.UnitFrame.Y) || math.IsInf(w.UnitFrame.Y, 0) ||
				math.IsNaN(w.UnitFrame.Width) || math.IsInf(w.UnitFrame.Width, 0) ||
				math.IsNaN(w.UnitFrame.Height) || math.IsInf(w.UnitFrame.Height, 0) ||
				w.UnitFrame.Width <= 0 || w.UnitFrame.Height <= 0 {
				w.UnitFrame = roomDefaultUnitFrame()
			}
			if w.Cell != nil && !roomGridValid([]roomCell{*w.Cell}) {
				w.Cell = nil
			}
			roomVal.Windows = append(roomVal.Windows, w)
			if len(roomVal.Windows) >= roomMaxWindows {
				break
			}
		}
		if roomVal.Name == "" || strings.ContainsRune(roomVal.Name, 0) || len(roomVal.Windows) == 0 {
			continue
		}
		key := layFolded(roomVal.Name)
		if names[key] {
			continue
		}
		names[key] = true
		cleaned = append(cleaned, roomVal)
	}
	slices.SortStableFunc(cleaned, func(a, b room) int {
		return strings.Compare(layFolded(a.Name), layFolded(b.Name))
	})
	if len(cleaned) > roomMaxRooms {
		cleaned = cleaned[:roomMaxRooms]
	}
	return cleaned
}

// shortcut: rooms.ini is capped at 1 MB by layReadTextFile; move to a streaming
// format if rooms get huge.
func roomLoadRooms(path string) []room {
	return roomParseRooms(layReadTextFile(path))
}

func roomSaveRooms(all []room, path string) bool {
	return layWriteTextFile(path, roomWriteRooms(all))
}

// ---- Validation, lookup and ordering ----------------------------------------

func roomSanitizeWindow(w roomWindow) roomWindow {
	w.App = layTrim(w.App)
	w.AppID = layTrim(w.AppID)
	w.AppName = layTrim(w.AppName)
	w.Title = layTrim(w.Title)
	if w.AppName == "" {
		if w.App == "" {
			w.AppName = w.AppID
		} else {
			w.AppName = w.App
		}
	}
	if math.IsNaN(w.UnitFrame.X) || math.IsInf(w.UnitFrame.X, 0) ||
		math.IsNaN(w.UnitFrame.Y) || math.IsInf(w.UnitFrame.Y, 0) ||
		math.IsNaN(w.UnitFrame.Width) || math.IsInf(w.UnitFrame.Width, 0) ||
		math.IsNaN(w.UnitFrame.Height) || math.IsInf(w.UnitFrame.Height, 0) ||
		w.UnitFrame.Width <= 0 || w.UnitFrame.Height <= 0 {
		w.UnitFrame = roomDefaultUnitFrame()
	}
	if w.Cell != nil && !roomGridValid([]roomCell{*w.Cell}) {
		w.Cell = nil
	}
	return w
}

type roomValidation int

const (
	roomValidationOk roomValidation = iota
	roomValidationEmptyName
	roomValidationDuplicateName
	roomValidationNoWindows
	roomValidationInvalidCharacter
)

func roomValidateRoom(all []room, draft *room, replacing string) roomValidation {
	draft.Name = layTrim(draft.Name)
	var windows []roomWindow
	for _, w := range draft.Windows {
		w = roomSanitizeWindow(w)
		if w.App != "" || w.AppID != "" {
			windows = append(windows, w)
		}
	}
	draft.Windows = windows
	if draft.Name == "" {
		return roomValidationEmptyName
	}
	if strings.ContainsRune(draft.Name, 0) {
		return roomValidationInvalidCharacter
	}
	if len(draft.Windows) == 0 {
		return roomValidationNoWindows
	}
	for _, roomVal := range all {
		if replacing != "" && strings.EqualFold(roomVal.Name, replacing) {
			continue
		}
		if strings.EqualFold(roomVal.Name, draft.Name) {
			return roomValidationDuplicateName
		}
	}
	return roomValidationOk
}

func roomID(name string) string { return "room:" + name }

func roomFindByName(all []room, name string) int {
	trimmed := layTrim(name)
	for i := range all {
		if strings.EqualFold(all[i].Name, trimmed) {
			return i
		}
	}
	return -1
}

func roomFindByID(all []room, commandID string) int {
	for i := range all {
		if strings.EqualFold(roomID(all[i].Name), commandID) {
			return i
		}
	}
	return -1
}

func roomSummary(roomVal room) string {
	return strconv.Itoa(len(roomVal.Windows)) + " windows"
}

func roomAppNames(roomVal room) string {
	var out strings.Builder
	var seen []string
	for _, w := range roomVal.Windows {
		name := w.AppName
		if name == "" {
			if w.App == "" {
				name = w.AppID
			} else {
				name = w.App
			}
		}
		if name == "" {
			continue
		}
		duplicate := false
		for _, s := range seen {
			if strings.EqualFold(s, name) {
				duplicate = true
			}
		}
		if duplicate {
			continue
		}
		seen = append(seen, name)
		if out.Len() > 0 {
			out.WriteString(", ")
		}
		out.WriteString(name)
	}
	return out.String()
}

func roomEnteredMoreRecently(a, b room) bool {
	if a.LastEntered != b.LastEntered {
		return a.LastEntered > b.LastEntered
	}
	order := strings.Compare(layFolded(a.Name), layFolded(b.Name))
	return order != 0 && order < 0
}

// roomPrevious returns the room to go back to: the one entered last, other
// than currentName.
func roomPrevious(rooms []room, currentName string) int {
	var candidates []int
	for i := range rooms {
		if currentName != "" && strings.EqualFold(rooms[i].Name, currentName) {
			continue
		}
		if rooms[i].LastEntered != 0 {
			candidates = append(candidates, i)
		}
	}
	slices.SortStableFunc(candidates, func(a, b int) int {
		if roomEnteredMoreRecently(rooms[a], rooms[b]) {
			return -1
		}
		if roomEnteredMoreRecently(rooms[b], rooms[a]) {
			return 1
		}
		return 0
	})
	if len(candidates) == 0 {
		return -1
	}
	return candidates[0]
}

func roomSearch(all []room, query string) []int {
	recent := make([]int, len(all))
	for i := range all {
		recent[i] = i
	}
	slices.SortStableFunc(recent, func(a, b int) int {
		if roomEnteredMoreRecently(all[a], all[b]) {
			return -1
		}
		if roomEnteredMoreRecently(all[b], all[a]) {
			return 1
		}
		return 0
	})
	trimmed := layTrim(query)
	if trimmed == "" {
		return recent
	}
	q := Text(trimmed)
	type hit struct {
		score    int64
		position int
	}
	var hits []hit
	for position := range recent {
		roomVal := all[recent[position]]
		best := int64(math.MinInt64)
		score := func(text string) {
			if o, ok := Match(q, Text(text)); ok && Accepts(o, q.Len()) {
				best = max(best, o.Value())
			}
		}
		score(roomVal.Name)
		var seen []string
		for _, w := range roomVal.Windows {
			name := w.AppName
			if name == "" {
				name = w.App
			}
			duplicate := false
			for _, s := range seen {
				if strings.EqualFold(s, name) {
					duplicate = true
				}
			}
			if duplicate {
				continue
			}
			seen = append(seen, name)
			score(name)
		}
		if best != math.MinInt64 {
			hits = append(hits, hit{best, position})
		}
	}
	slices.SortStableFunc(hits, func(a, b hit) int {
		if a.score != b.score {
			if a.score > b.score {
				return -1
			}
			return 1
		}
		if a.position < b.position {
			return -1
		}
		if a.position > b.position {
			return 1
		}
		return 0
	})
	out := make([]int, len(hits))
	for i, h := range hits {
		out[i] = recent[h.position]
	}
	return out
}

func roomClaimedHwnds(all []room, excluding string) map[uint64]bool {
	out := map[uint64]bool{}
	for _, roomVal := range all {
		if excluding != "" && strings.EqualFold(roomVal.Name, excluding) {
			continue
		}
		for _, w := range roomVal.Windows {
			if w.Hwnd != 0 {
				out[w.Hwnd] = true
			}
		}
	}
	return out
}

// ---- Parking ledger ----------------------------------------------------------

type roomLedgerEntry struct {
	Hwnd    uint64
	Hidden  bool
	State   int // 0 normal, 1 maximized, 2 minimized
	App     string
	AppID   string
	AppName string
	Title   string
	Frame   wlRect
}

func roomWriteLedger(entriesIn []roomLedgerEntry) string {
	entries := slices.Clone(entriesIn)
	slices.SortStableFunc(entries, func(a, b roomLedgerEntry) int {
		if a.Hwnd != b.Hwnd {
			if a.Hwnd < b.Hwnd {
				return -1
			}
			return 1
		}
		if a.Hidden == b.Hidden {
			return 0
		}
		if !a.Hidden {
			return -1
		}
		return 1
	})
	var out strings.Builder
	out.WriteString("; NanoCast room parking ledger. Written before a window moves or hides.\n" +
		"; kind=parked|hidden; state=0 normal, 1 maximized, 2 minimized.\n")
	for i, e := range entries {
		out.WriteString("\n[" + strconv.Itoa(i+1) + "]\n")
		out.WriteString("hwnd=" + strconv.FormatUint(e.Hwnd, 10) + "\n")
		kind := "parked"
		if e.Hidden {
			kind = "hidden"
		}
		out.WriteString("kind=" + kind + "\n")
		out.WriteString("state=" + strconv.Itoa(e.State) + "\n")
		if e.App != "" {
			out.WriteString("app=" + layOneLine(e.App) + "\n")
		}
		if e.AppID != "" {
			out.WriteString("appId=" + layOneLine(e.AppID) + "\n")
		}
		if e.AppName != "" {
			out.WriteString("appName=" + layOneLine(e.AppName) + "\n")
		}
		if e.Title != "" {
			out.WriteString("title=" + layOneLine(e.Title) + "\n")
		}
		out.WriteString("frame=" + strconv.Itoa(e.Frame.Left) + "," + strconv.Itoa(e.Frame.Top) + "," +
			strconv.Itoa(e.Frame.Right) + "," + strconv.Itoa(e.Frame.Bottom) + "\n")
	}
	return out.String()
}

func roomParseLedger(input string) []roomLedgerEntry {
	type builder struct {
		entry    roomLedgerEntry
		hasFrame bool
	}
	var raw []builder
	current := -1
	pos := 0
	if strings.HasPrefix(input, "\uFEFF") {
		pos = len("\uFEFF")
	}
	for pos < len(input) {
		end := pos
		for end < len(input) && input[end] != '\n' && input[end] != '\r' {
			end++
		}
		line := layTrim(input[pos:end])
		last := end >= len(input)
		pos = end
		if !last {
			pos = end + 1
			if input[end] == '\r' && pos < len(input) && input[pos] == '\n' {
				pos++
			}
		}
		if line == "" || line[0] == ';' || line[0] == '#' {
			if last {
				break
			}
			continue
		}
		if len(line) >= 2 && line[0] == '[' && line[len(line)-1] == ']' {
			raw = append(raw, builder{})
			current = len(raw) - 1
			continue
		}
		if current < 0 {
			continue
		}
		eq := strings.IndexByte(line, '=')
		if eq < 0 {
			continue
		}
		key := layTrim(line[:eq])
		value := layTrim(line[eq+1:])
		if strings.ContainsRune(value, 0) {
			continue
		}
		e := &raw[current].entry
		switch {
		case strings.EqualFold(key, "hwnd"):
			if v, err := strconv.ParseUint(value, 10, 64); err == nil {
				e.Hwnd = v
			} else if value == "" {
				e.Hwnd = 0
			}
		case strings.EqualFold(key, "kind"):
			e.Hidden = strings.EqualFold(value, "hidden")
		case strings.EqualFold(key, "state"):
			if v, ok := layParseInt(value); ok && v >= 0 && v <= 2 {
				e.State = v
			}
		case strings.EqualFold(key, "app"):
			e.App = value
		case strings.EqualFold(key, "appId"):
			e.AppID = value
		case strings.EqualFold(key, "appName"):
			e.AppName = value
		case strings.EqualFold(key, "title"):
			e.Title = value
		case strings.EqualFold(key, "frame"):
			parts := layCommaFields(value)
			var v [4]int
			if len(parts) == 4 {
				ok := true
				for i := 0; i < 4; i++ {
					var good bool
					v[i], good = layParseInt(parts[i])
					if !good {
						ok = false
					}
				}
				if ok {
					e.Frame = wlRect{v[0], v[1], v[2], v[3]}
					raw[current].hasFrame = true
				}
			}
		}
	}
	type ledgerKey struct {
		hwnd   uint64
		hidden bool
	}
	seen := map[ledgerKey]bool{}
	var out []roomLedgerEntry
	for i := range raw {
		e := raw[i].entry
		key := ledgerKey{e.Hwnd, e.Hidden}
		if e.Hwnd == 0 || seen[key] {
			continue
		}
		seen[key] = true
		if e.App == "" && e.AppID == "" {
			continue
		}
		if !e.Hidden && (!raw[i].hasFrame || e.Frame.Right <= e.Frame.Left || e.Frame.Bottom <= e.Frame.Top) {
			continue
		}
		e.App = layOneLine(e.App)
		e.AppID = layOneLine(e.AppID)
		e.AppName = layOneLine(e.AppName)
		e.Title = layOneLine(e.Title)
		if e.AppName == "" {
			if e.App == "" {
				e.AppName = e.AppID
			} else {
				e.AppName = e.App
			}
		}
		out = append(out, e)
	}
	return out
}

type roomLedger struct {
	Entries []roomLedgerEntry
}

func (l *roomLedger) find(hwnd uint64, hidden bool) *roomLedgerEntry {
	for i := range l.Entries {
		if l.Entries[i].Hwnd == hwnd && l.Entries[i].Hidden == hidden {
			return &l.Entries[i]
		}
	}
	return nil
}

func (l *roomLedger) record(entry roomLedgerEntry, path string) bool {
	// Parking a parked window again keeps its first way back, not the parked frame.
	exists := false
	for _, e := range l.Entries {
		if e.Hwnd == entry.Hwnd && e.Hidden == entry.Hidden {
			exists = true
		}
	}
	if !exists {
		l.Entries = append(l.Entries, entry)
	}
	return l.save(path)
}

func (l *roomLedger) forget(ids []uint64, path string) {
	before := len(l.Entries)
	dropped := map[uint64]bool{}
	for _, id := range ids {
		dropped[id] = true
	}
	kept := l.Entries[:0]
	for _, e := range l.Entries {
		if !dropped[e.Hwnd] {
			kept = append(kept, e)
		}
	}
	l.Entries = kept
	if len(l.Entries) != before {
		l.save(path)
	}
}

func (l *roomLedger) save(path string) bool {
	return layWriteTextFile(path, roomWriteLedger(l.Entries))
}

func roomLoadLedger(path string) roomLedger {
	return roomLedger{Entries: roomParseLedger(layReadTextFile(path))}
}

// ---- Learned minimum sizes ---------------------------------------------------

type roomMinStore struct {
	sizes map[string]roomSize
}

func (m *roomMinStore) sizeFor(key string) roomSize {
	if m.sizes == nil {
		return roomSize{}
	}
	return m.sizes[key]
}

// learn reports true when size raised what was known: only then is laying the
// room out again worth it.
func (m *roomMinStore) learn(size roomSize, key string) bool {
	size.Width = max(0, size.Width)
	size.Height = max(0, size.Height)
	known := m.sizeFor(key)
	raised := roomSize{max(known.Width, size.Width), max(known.Height, size.Height)}
	if raised == known {
		return false
	}
	if m.sizes == nil {
		m.sizes = map[string]roomSize{}
	}
	m.sizes[key] = raised
	return true
}

func (m *roomMinStore) serialize() string {
	var out strings.Builder
	out.WriteString("; NanoCast room minimum window sizes learned by trying.\n")
	keys := make([]string, 0, len(m.sizes))
	for key := range m.sizes {
		keys = append(keys, key)
	}
	sort.Strings(keys)
	for index, key := range keys {
		size := m.sizes[key]
		out.WriteString("\n[" + strconv.Itoa(index+1) + "]\n")
		out.WriteString("key=" + layOneLine(key) + "\n")
		out.WriteString("width=" + strconv.Itoa(size.Width) + "\n")
		out.WriteString("height=" + strconv.Itoa(size.Height) + "\n")
	}
	return out.String()
}

func roomParseMinStore(input string) roomMinStore {
	var store roomMinStore
	key := ""
	var size roomSize
	flush := func() {
		if key != "" && (size.Width > 0 || size.Height > 0) {
			if store.sizes == nil {
				store.sizes = map[string]roomSize{}
			}
			store.sizes[key] = size
		}
		key = ""
		size = roomSize{}
	}
	pos := 0
	if strings.HasPrefix(input, "\uFEFF") {
		pos = len("\uFEFF")
	}
	for pos < len(input) {
		end := pos
		for end < len(input) && input[end] != '\n' && input[end] != '\r' {
			end++
		}
		line := layTrim(input[pos:end])
		last := end >= len(input)
		pos = end
		if !last {
			pos = end + 1
			if input[end] == '\r' && pos < len(input) && input[pos] == '\n' {
				pos++
			}
		}
		if line == "" || line[0] == ';' || line[0] == '#' {
			if last {
				break
			}
			continue
		}
		if len(line) >= 2 && line[0] == '[' && line[len(line)-1] == ']' {
			flush()
			continue
		}
		eq := strings.IndexByte(line, '=')
		if eq < 0 {
			continue
		}
		k := layTrim(line[:eq])
		v := layTrim(line[eq+1:])
		switch {
		case strings.EqualFold(k, "key"):
			key = layOneLine(v)
		case strings.EqualFold(k, "width"):
			if n, ok := layParseInt(v); ok {
				size.Width = n
			}
		case strings.EqualFold(k, "height"):
			if n, ok := layParseInt(v); ok {
				size.Height = n
			}
		}
	}
	flush()
	return store
}

func (m *roomMinStore) save(path string) bool {
	return layWriteTextFile(path, m.serialize())
}

func roomLoadMinStore(path string) roomMinStore {
	return roomParseMinStore(layReadTextFile(path))
}

// ---- Pure display helpers ----------------------------------------------------

func roomDisplayForRect(frame wlRect, displays []roomDisplay) int {
	if len(displays) == 0 {
		return -1
	}
	best := -1
	var bestArea int64
	for i := range displays {
		area := roomOverlapArea(displays[i].Frame, frame)
		if area > bestArea {
			best = i
			bestArea = area
		}
	}
	if best >= 0 {
		return best
	}
	cx := int64(frame.Left) + int64(frame.Right)
	cy := int64(frame.Top) + int64(frame.Bottom)
	nearest := int64(math.MaxInt64)
	for i := range displays {
		dx := cx - (int64(displays[i].Frame.Left) + int64(displays[i].Frame.Right))
		dy := cy - (int64(displays[i].Frame.Top) + int64(displays[i].Frame.Bottom))
		d := absInt64(dx) + absInt64(dy)
		if d < nearest {
			nearest = d
			best = i
		}
	}
	if best < 0 {
		return 0
	}
	return best
}

func roomProcessMatches(entry roomLedgerEntry, app, appId string) bool {
	if entry.App == "" && entry.AppID == "" {
		return true
	}
	return roomSameAppStrings(entry.App, entry.AppID, app, appId)
}

func roomLandsOn(actual, wanted wlRect, minimum roomSize) bool {
	width := absInt(actual.Right - actual.Left - (wanted.Right - wanted.Left))
	height := absInt(actual.Bottom - actual.Top - (wanted.Bottom - wanted.Top))
	allowedW := max(wanted.Right-wanted.Left, minimum.Width)
	allowedH := max(wanted.Bottom-wanted.Top, minimum.Height)
	okW := width <= 16 || actual.Right-actual.Left <= allowedW+4
	okH := height <= 16 || actual.Bottom-actual.Top <= allowedH+4
	return okW && okH && absInt(actual.Left-wanted.Left) <= 4 && absInt(actual.Top-wanted.Top) <= 4
}

// ---- Enter flow context (Win32 glue in rooms_windows.go) ---------------------

type roomEnterContext struct {
	gap          float64
	target       roomDisplay
	ledger       *roomLedger
	ledgerPath   string
	minimums     *roomMinStore
	minimumsPath string
	claimed      map[uint64]bool
}

type roomOutcome struct {
	placed  int
	parked  int
	missing []string
}
