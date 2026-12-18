// Window management: pure rect math ported from Tinycast's
// WindowPlacementEngine (src/windowlayout.h), plus the per-window restore
// memory. Win32 glue lives in windowlayout_windows.go.
package main

import (
	"math"
	"slices"
)

type wlRect struct {
	Left, Top, Right, Bottom int
}

func wlWidth(r wlRect) int  { return r.Right - r.Left }
func wlHeight(r wlRect) int { return r.Bottom - r.Top }

func wlIntersect(a, b wlRect) wlRect {
	r := wlRect{
		Left:   max(a.Left, b.Left),
		Top:    max(a.Top, b.Top),
		Right:  min(a.Right, b.Right),
		Bottom: min(a.Bottom, b.Bottom),
	}
	if r.Right > r.Left && r.Bottom > r.Top {
		return r
	}
	return wlRect{}
}

func wlContains(r wlRect, x, y int) bool {
	return x >= r.Left && x < r.Right && y >= r.Top && y < r.Bottom
}

// wlClamped keeps frame inside box unresized; an oversized window pins its
// leading edge.
func wlClamped(frame, box wlRect) wlRect {
	maxX := max(box.Left, box.Right-wlWidth(frame))
	maxY := max(box.Top, box.Bottom-wlHeight(frame))
	x := min(max(frame.Left, box.Left), maxX)
	y := min(max(frame.Top, box.Top), maxY)
	return wlRect{x, y, x + wlWidth(frame), y + wlHeight(frame)}
}

func wlLLRound(v float64) int { return int(math.Round(v)) }

func wlRounded(left, top, right, bottom float64) wlRect {
	l, t := wlLLRound(left), wlLLRound(top)
	r, b := wlLLRound(right), wlLLRound(bottom)
	return wlRect{l, t, max(l, r), max(t, b)}
}

// wlSanitizedGap is finite and positive, capped at a tenth of the shorter side.
func wlSanitizedGap(gap float64, visible wlRect) float64 {
	if math.IsNaN(gap) || math.IsInf(gap, 0) || gap <= 0 || wlWidth(visible) <= 0 || wlHeight(visible) <= 0 {
		return 0
	}
	return min(gap, float64(min(wlWidth(visible), wlHeight(visible)))/10.0)
}

func wlCanvas(visible wlRect, gap float64) wlRect {
	g := wlSanitizedGap(gap, visible)
	return wlRounded(float64(visible.Left)+g, float64(visible.Top)+g,
		float64(visible.Right)-g, float64(visible.Bottom)-g)
}

type wlScreen struct {
	ID    uintptr
	Frame wlRect // full display bounds, for orientation and overlap
	Work  wlRect // work area
}

type wlCommand int

const (
	wlLeftHalf wlCommand = iota
	wlRightHalf
	wlTopHalf
	wlBottomHalf
	wlTopLeftQuarter
	wlTopRightQuarter
	wlBottomLeftQuarter
	wlBottomRightQuarter
	wlFirstThird
	wlCenterThird
	wlLastThird
	wlMaximize
	wlAlmostMaximize
	wlCenter
	wlReasonableSize
	wlNextDisplay
	wlPreviousDisplay
	wlRestore
)

type wlPlacement struct {
	Rect     wlRect
	ScreenID uintptr
	Tile     *wlCommand // the tile it landed as, for re-deriving on another display
}

type wlInput struct {
	Command  wlCommand
	Frame    wlRect
	Screens  []wlScreen
	Restore  *wlRect
	LastTile *wlCommand
}

// wlScreenContaining picks the display a window lives on: most overlapping
// area wins, else the one holding its centre.
func wlScreenContaining(frame wlRect, screens []wlScreen) *wlScreen {
	if len(screens) == 0 {
		return nil
	}
	var best *wlScreen
	var bestArea int64
	for i := range screens {
		o := wlIntersect(screens[i].Frame, frame)
		area := int64(wlWidth(o)) * int64(wlHeight(o))
		if area > bestArea {
			best = &screens[i]
			bestArea = area
		}
	}
	if best != nil {
		return best
	}
	cx := frame.Left + wlWidth(frame)/2
	cy := frame.Top + wlHeight(frame)/2
	for i := range screens {
		if wlContains(screens[i].Frame, cx, cy) {
			return &screens[i]
		}
	}
	return &screens[0]
}

type wlFractions struct {
	X0, X1, Y0, Y1 float64
}

func wlTransposed(f wlFractions) wlFractions {
	return wlFractions{f.Y0, f.Y1, f.X0, f.X1}
}

// wlFollowsLongSide: upstream names thirds by order rather than side, so a
// portrait display stacks them top to bottom.
func wlFollowsLongSide(c wlCommand) bool {
	return c == wlFirstThird || c == wlCenterThird || c == wlLastThird
}

func wlTileFractions(c wlCommand) (wlFractions, bool) {
	const third, twoThirds = 1.0 / 3.0, 2.0 / 3.0
	switch c {
	case wlLeftHalf:
		return wlFractions{0, 0.5, 0, 1}, true
	case wlRightHalf:
		return wlFractions{0.5, 1, 0, 1}, true
	case wlTopHalf:
		return wlFractions{0, 1, 0, 0.5}, true
	case wlBottomHalf:
		return wlFractions{0, 1, 0.5, 1}, true
	case wlTopLeftQuarter:
		return wlFractions{0, 0.5, 0, 0.5}, true
	case wlTopRightQuarter:
		return wlFractions{0.5, 1, 0, 0.5}, true
	case wlBottomLeftQuarter:
		return wlFractions{0, 0.5, 0.5, 1}, true
	case wlBottomRightQuarter:
		return wlFractions{0.5, 1, 0.5, 1}, true
	case wlFirstThird:
		return wlFractions{0, third, 0, 1}, true
	case wlCenterThird:
		return wlFractions{third, twoThirds, 0, 1}, true
	case wlLastThird:
		return wlFractions{twoThirds, 1, 0, 1}, true
	default:
		return wlFractions{}, false
	}
}

func wlIsTile(c wlCommand) bool {
	_, ok := wlTileFractions(c)
	return ok
}

func wlTile(work wlRect, f wlFractions) wlRect {
	left := float64(work.Left) + f.X0*float64(wlWidth(work))
	right := float64(work.Left) + f.X1*float64(wlWidth(work))
	top := float64(work.Top) + f.Y0*float64(wlHeight(work))
	bottom := float64(work.Top) + f.Y1*float64(wlHeight(work))
	return wlRounded(left, top, right, bottom)
}

// wlCentered centres a size in box, clamped unresized so an oversized window
// pins its leading edge.
func wlCentered(box wlRect, w, h float64) wlRect {
	left := float64(box.Left) + (float64(wlWidth(box))-w)/2.0
	top := float64(box.Top) + (float64(wlHeight(box))-h)/2.0
	maxLeft := max(float64(box.Left), float64(box.Right)-w)
	maxTop := max(float64(box.Top), float64(box.Bottom)-h)
	left = min(max(left, float64(box.Left)), maxLeft)
	top = min(max(top, float64(box.Top)), maxTop)
	return wlRounded(left, top, left+w, top+h)
}

func wlOrdered(screens []wlScreen) []wlScreen {
	out := slices.Clone(screens)
	slices.SortStableFunc(out, func(a, b wlScreen) int {
		if a.Frame.Left != b.Frame.Left {
			return a.Frame.Left - b.Frame.Left
		}
		return a.Frame.Top - b.Frame.Top
	})
	return out
}

func wlMoved(in wlInput, host, destination wlScreen) wlPlacement {
	if in.LastTile != nil && wlIsTile(*in.LastTile) {
		f, _ := wlTileFractions(*in.LastTile)
		if wlHeight(destination.Frame) > wlWidth(destination.Frame) {
			f = wlTransposed(f)
		}
		return wlPlacement{wlTile(destination.Work, f), destination.ID, in.LastTile}
	}
	if wlWidth(host.Work) <= 0 || wlHeight(host.Work) <= 0 {
		return wlPlacement{in.Frame, destination.ID, nil}
	}
	sw, sh := float64(wlWidth(host.Work)), float64(wlHeight(host.Work))
	tw, th := float64(wlWidth(destination.Work)), float64(wlHeight(destination.Work))
	relativeX := float64(in.Frame.Left-host.Work.Left) / sw
	relativeY := float64(in.Frame.Top-host.Work.Top) / sh
	w := min(tw, float64(wlWidth(in.Frame))/sw*tw)
	h := min(th, float64(wlHeight(in.Frame))/sh*th)
	left := float64(destination.Work.Left) + relativeX*tw
	top := float64(destination.Work.Top) + relativeY*th
	maxLeft := max(float64(destination.Work.Left), float64(destination.Work.Right)-w)
	maxTop := max(float64(destination.Work.Top), float64(destination.Work.Bottom)-h)
	left = min(max(left, float64(destination.Work.Left)), maxLeft)
	top = min(max(top, float64(destination.Work.Top)), maxTop)
	return wlPlacement{wlRounded(left, top, left+w, top+h), destination.ID, nil}
}

func wlPlacementFor(in wlInput) (wlPlacement, bool) {
	if len(in.Screens) == 0 {
		return wlPlacement{}, false
	}
	if in.Command == wlRestore {
		if in.Restore == nil {
			return wlPlacement{}, false
		}
		host := wlScreenContaining(*in.Restore, in.Screens)
		if host == nil {
			return wlPlacement{}, false
		}
		overlap := wlIntersect(host.Work, *in.Restore)
		stranded := wlWidth(overlap) < 40 || wlHeight(overlap) < 40
		frame := *in.Restore
		if stranded {
			frame = wlCentered(host.Work, float64(wlWidth(frame)), float64(wlHeight(frame)))
		}
		return wlPlacement{frame, host.ID, nil}, true
	}
	host := wlScreenContaining(in.Frame, in.Screens)
	if host == nil || wlWidth(host.Work) <= 0 || wlHeight(host.Work) <= 0 {
		return wlPlacement{}, false
	}
	if in.Command == wlNextDisplay || in.Command == wlPreviousDisplay {
		strip := wlOrdered(in.Screens)
		if len(strip) <= 1 {
			return wlPlacement{}, false
		}
		index := -1
		for i := range strip {
			if strip[i].ID == host.ID {
				index = i
				break
			}
		}
		if index < 0 {
			return wlPlacement{}, false
		}
		var next int
		if in.Command == wlNextDisplay {
			next = (index + 1) % len(strip)
		} else {
			next = (index + len(strip) - 1) % len(strip)
		}
		return wlMoved(in, *host, strip[next]), true
	}
	if f, ok := wlTileFractions(in.Command); ok {
		if wlFollowsLongSide(in.Command) && wlHeight(host.Frame) > wlWidth(host.Frame) {
			f = wlTransposed(f)
		}
		cmd := in.Command
		return wlPlacement{wlTile(host.Work, f), host.ID, &cmd}, true
	}
	switch in.Command {
	case wlMaximize:
		return wlPlacement{host.Work, host.ID, nil}, true
	case wlAlmostMaximize:
		return wlPlacement{wlCentered(host.Work, float64(wlWidth(host.Work))*0.9, float64(wlHeight(host.Work))*0.9),
			host.ID, nil}, true
	case wlReasonableSize:
		return wlPlacement{wlCentered(host.Work,
			min(float64(wlWidth(host.Work))*0.6, 1025.0),
			min(float64(wlHeight(host.Work))*0.6, 900.0)), host.ID, nil}, true
	case wlCenter:
		return wlPlacement{wlCentered(host.Work,
			min(float64(wlWidth(in.Frame)), float64(wlWidth(host.Work))),
			min(float64(wlHeight(in.Frame)), float64(wlHeight(host.Work)))), host.ID, nil}, true
	default:
		return wlPlacement{}, false
	}
}

// wlWindowRectFor shifts the target by DWM's invisible resize margins so the
// visible window lines up flush.
func wlWindowRectFor(visibleTarget, windowRect, extendedBounds wlRect) wlRect {
	marginLeft := extendedBounds.Left - windowRect.Left
	marginTop := extendedBounds.Top - windowRect.Top
	marginRight := windowRect.Right - extendedBounds.Right
	marginBottom := windowRect.Bottom - extendedBounds.Bottom
	return wlRect{
		visibleTarget.Left - marginLeft,
		visibleTarget.Top - marginTop,
		visibleTarget.Right + marginRight,
		visibleTarget.Bottom + marginBottom,
	}
}

const wlDriftTolerance = 2

func wlApproximatelyEqual(a, b wlRect, tolerance int) bool {
	return absInt(a.Left-b.Left) <= tolerance && absInt(a.Top-b.Top) <= tolerance &&
		absInt(a.Right-b.Right) <= tolerance && absInt(a.Bottom-b.Bottom) <= tolerance
}

func absInt(v int) int {
	if v < 0 {
		return -v
	}
	return v
}

// wlRecord is a window's restore point and last tile.
type wlRecord struct {
	Restore wlRect
	Applied wlRect
	Tile    *wlCommand
}

// wlMemory is the bounded LRU per-window restore memory; oldest evicted first.
type wlMemory[K comparable] struct {
	capacity int
	entries  []wlMemoryEntry[K]
}

type wlMemoryEntry[K comparable] struct {
	key    K
	record wlRecord
}

func newWlMemory[K comparable](capacity int) *wlMemory[K] {
	return &wlMemory[K]{capacity: capacity}
}

func (m *wlMemory[K]) find(key K) *wlRecord {
	for i := range m.entries {
		if m.entries[i].key == key {
			return &m.entries[i].record
		}
	}
	return nil
}

func (m *wlMemory[K]) commit(key K, restore, applied wlRect, tile *wlCommand) {
	for i := range m.entries {
		if m.entries[i].key == key {
			m.entries = append(m.entries[:i], m.entries[i+1:]...)
			break
		}
	}
	m.entries = append(m.entries, wlMemoryEntry[K]{key, wlRecord{restore, applied, tile}})
	if len(m.entries) > m.capacity {
		m.entries = m.entries[len(m.entries)-m.capacity:]
	}
}

func (m *wlMemory[K]) forget(key K) {
	for i := range m.entries {
		if m.entries[i].key == key {
			m.entries = append(m.entries[:i], m.entries[i+1:]...)
			return
		}
	}
}

func (m *wlMemory[K]) size() int { return len(m.entries) }
