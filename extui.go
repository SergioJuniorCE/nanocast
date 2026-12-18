// MyGo views for Raycast extensions: List/Detail rows, Grid tiles with 2D
// arrows, Form fields (TextArea Ctrl+Enter submits), ActionPanel menu.
package main

import (
	"os"
	"reflect"
	"strconv"
	"strings"

	"github.com/SergioJuniorCE/nanocast/internal/ext"
	s "github.com/egoist/mygo/style"
	"github.com/egoist/mygo/ui"
	_ "image/jpeg"
)

type extUIRow struct {
	key     string
	section string
	row     ext.RowItem
}

type extGridState struct {
	rows    []extUIRow
	columns int
	aspect  float64
	fit     ext.GridFit
	inset   ext.GridInset
}

type extUI struct {
	run *extRun

	kind   *ui.Signal[ext.ViewKind]
	status *ui.Signal[string]
	rows   *ui.Signal[[]extUIRow]
	sel    *ui.Signal[string]
	tick   *ui.Signal[int]
	grid   *ui.Signal[extGridState]

	list *ui.ListElement[extUIRow, string]

	formGen    *ui.Signal[int]
	formSig    string
	fields     []ext.FormField
	fieldVals  []*ui.Signal[string]
	fieldBools []*ui.Signal[bool]
	fieldHost  []string
	fieldFocus []func()

	menuOpen  *ui.Signal[bool]
	menuItems *ui.Signal[[]ext.Action]
	menuIdx   *ui.Signal[int]

	icons map[string]*ui.Bitmap
}

func newExtUI(run *extRun) *extUI {
	return &extUI{
		run:       run,
		kind:      ui.NewSignal(ext.ViewList),
		status:    ui.NewSignal(""),
		rows:      ui.NewSignalFunc[[]extUIRow](nil, func(a, b []extUIRow) bool { return reflect.DeepEqual(a, b) }),
		sel:       ui.NewSignal(""),
		tick:      ui.NewSignal(0),
		grid:      ui.NewSignalFunc(extGridState{columns: 5, aspect: 1}, func(a, b extGridState) bool { return reflect.DeepEqual(a, b) }),
		formGen:   ui.NewSignal(0),
		menuOpen:  ui.NewSignal(false),
		menuItems: ui.NewSignalFunc[[]ext.Action](nil, func(a, b []ext.Action) bool { return reflect.DeepEqual(a, b) }),
		menuIdx:   ui.NewSignal(0),
		icons:     map[string]*ui.Bitmap{},
	}
}

func (u *extUI) closeIcons() {
	if u.icons != nil {
		clear(u.icons)
	}
}

func (u *extUI) bitmap(path string) *ui.Bitmap {
	if u.icons == nil {
		u.icons = map[string]*ui.Bitmap{}
	}
	if bmp, ok := u.icons[path]; ok {
		return bmp
	}
	if len(u.icons) >= 64 {
		clear(u.icons)
	}
	data, err := os.ReadFile(path)
	if err != nil {
		u.icons[path] = nil
		return nil
	}
	bmp, err := ui.DecodeBitmap(data)
	if err != nil {
		u.icons[path] = nil
		return nil
	}
	u.icons[path] = bmp
	return bmp
}

var (
	extStatusStyle = s.Of(s.Padding(16), s.FontSize(13), s.TextColor(s.Palette.TextMuted))

	extFormPane = s.Of(s.Grow(1), s.Padding(16, 16), s.Overflow(s.Scroll))
	extFormActs = s.Of(s.Direction(s.Horizontal), s.Gap(8), s.Padding(0, 12, 4, 12))

	extGlyphStyle = s.Of(
		s.Width(iconSize), s.Height(iconSize), s.NoShrink(true),
		s.Align(s.Center), s.Justify(s.Center),
	)
	extGlyphText = s.Of(s.FontSize(15), s.SingleLine(true))

	extActionMenuStyle = s.Of(
		s.Position(s.Absolute), s.Right(16), s.Bottom(52), s.Width(220), s.Padding(6),
		s.Background(s.Palette.Background), s.BorderWidth(1), s.BorderColor(s.Palette.Border),
		s.Radius(10), s.Gap(2),
	)
	extActionItemStyle = s.Of(
		s.Direction(s.Horizontal), s.Align(s.Center), s.Padding(8, 10), s.Radius(6),
		s.Hover(s.Background(s.RGBA(255, 255, 255, 0.06))),
	)
	extActionItemSelStyle = s.Of(extActionItemStyle, s.Background(s.RGBA(255, 255, 255, 0.12)))
)

func buildUIRows(view ext.RenderView, display []int) []extUIRow {
	var rows []extUIRow
	section := ""
	for _, idx := range display {
		if idx < 0 || idx >= len(view.Rows) {
			continue
		}
		row := view.Rows[idx]
		if row.Header {
			section = row.Title
			continue
		}
		rows = append(rows, extUIRow{key: strconv.Itoa(idx), section: section, row: row})
		section = ""
	}
	return rows
}

func (u *extUI) apply(run *extRun) {
	status := run.session.Status()
	if u.status.Peek() != status {
		u.status.Set(status)
	}
	if status != "" {
		u.bumpTick()
		return
	}
	view := run.session.View
	if u.kind.Peek() != view.Kind {
		u.kind.Set(view.Kind)
	}
	rows := buildUIRows(view, run.session.Display)
	switch view.Kind {
	case ext.ViewForm:
		u.syncForm(view)
		if run.l.chosen != nil && len(view.Rows) > 0 && run.l.chosen.Peek() == "" {
			run.l.chosen.Set("0")
		}
	case ext.ViewGrid:
		state := extGridState{
			rows: rows, columns: max(1, view.Columns), aspect: view.AspectRatio,
			fit: view.Fit, inset: view.Inset,
		}
		u.grid.Set(state)
		u.syncSelection(rows, run)
	default:
		u.rows.Set(rows)
		u.syncSelection(rows, run)
	}
	u.bumpTick()
}

func (u *extUI) bumpTick() {
	u.tick.Update(func(v int) int { return v + 1 })
}

func (u *extUI) syncSelection(rows []extUIRow, run *extRun) {
	if len(rows) == 0 {
		if u.sel.Peek() != "" {
			u.sel.Set("")
		}
		return
	}
	cur := u.sel.Peek()
	found := false
	for _, row := range rows {
		if row.key == cur {
			found = true
			break
		}
	}
	if !found {
		cur = rows[0].key
		u.sel.Set(cur)
	}
	if run.l.chosen != nil && run.l.chosen.Peek() != cur {
		run.l.chosen.Set(cur)
	}
}

func formSignature(fields []ext.FormField, actions []ext.Action) string {
	var b strings.Builder
	for _, f := range fields {
		for _, part := range []string{f.ID, f.Type, f.Title, f.Placeholder, f.Error} {
			b.WriteString(part)
			b.WriteByte(0)
		}
		for _, o := range f.Options {
			b.WriteString(o.Title)
			b.WriteByte(1)
			b.WriteString(o.Value)
			b.WriteByte(0)
		}
		b.WriteByte(2)
	}
	b.WriteByte(3)
	for _, a := range actions {
		b.WriteString(a.Title)
		b.WriteByte(1)
		b.WriteString(a.Handler)
		b.WriteByte(0)
	}
	return b.String()
}

func (u *extUI) syncForm(view ext.RenderView) {
	sig := formSignature(view.Fields, view.FormActions)
	if sig != u.formSig {
		u.formSig = sig
		u.fields = append([]ext.FormField(nil), view.Fields...)
		u.fieldVals = make([]*ui.Signal[string], len(u.fields))
		u.fieldBools = make([]*ui.Signal[bool], len(u.fields))
		u.fieldHost = make([]string, len(u.fields))
		u.fieldFocus = make([]func(), len(u.fields))
		for i, f := range u.fields {
			u.fieldHost[i] = f.Value
			u.fieldVals[i] = ui.NewSignal(f.Value)
			u.fieldBools[i] = ui.NewSignal(f.Value == "true")
		}
		u.formGen.Update(func(v int) int { return v + 1 })
		return
	}
	for i := range u.fields {
		if i >= len(view.Fields) {
			break
		}
		u.fields[i].Handler = view.Fields[i].Handler
		u.fields[i].Error = view.Fields[i].Error
		host := view.Fields[i].Value
		if u.fieldHost[i] == host {
			continue
		}
		u.fieldHost[i] = host
		if u.fields[i].Type == "checkbox" {
			b := host == "true"
			if u.fieldBools[i].Peek() != b {
				u.fieldBools[i].Set(b)
			}
		} else if u.fieldVals[i].Peek() != host {
			u.fieldVals[i].Set(host)
		}
	}
}

func (run *extRun) body() {
	run.uiCtx.Store(ui.Current())
	u := run.ui
	if u == nil {
		return
	}
	run.drainPending()
	ui.Watch(func() string { return strings.TrimSpace(run.l.query.Get()) }, func(q, _ string) {
		run.onQuery(q)
	})
	run.registerShortcuts()
	ui.DynamicOn(func() ext.ViewKind { return u.kind.Get() }, func(kind ext.ViewKind) {
		switch kind {
		case ext.ViewForm:
			run.formComponent()
		case ext.ViewGrid:
			run.gridComponent()
		default:
			run.listComponent()
		}
	})
	run.menuComponent()
}

func (run *extRun) registerShortcuts() {
	u := run.ui
	l := run.l
	ui.Shortcut(0, ui.KeyUp, func() {
		if u.menuOpen.Peek() {
			run.moveMenu(-1)
			return
		}
		switch run.session.View.Kind {
		case ext.ViewGrid:
			run.moveGrid(0, -1)
		case ext.ViewList, ext.ViewDetail:
			run.moveSelection(-1)
		}
	})
	ui.Shortcut(0, ui.KeyDown, func() {
		if u.menuOpen.Peek() {
			run.moveMenu(1)
			return
		}
		switch run.session.View.Kind {
		case ext.ViewGrid:
			run.moveGrid(0, 1)
		case ext.ViewList, ext.ViewDetail:
			run.moveSelection(1)
		}
	})
	ui.Shortcut(0, ui.KeyLeft, func() {
		if u.menuOpen.Peek() {
			return
		}
		if run.session.View.Kind == ext.ViewGrid {
			run.moveGrid(-1, 0)
		}
	})
	ui.Shortcut(0, ui.KeyRight, func() {
		if u.menuOpen.Peek() {
			return
		}
		if run.session.View.Kind == ext.ViewGrid {
			run.moveGrid(1, 0)
		}
	})
	ui.Shortcut(0, ui.KeyEnter, func() {
		if u.menuOpen.Peek() {
			run.runMenuAction(u.menuIdx.Peek())
			return
		}
		if run.session.View.Kind == ext.ViewForm {
			run.submitForm()
			return
		}
		rows := u.currentRows()
		if idx := indexOfExtKey(rows, u.sel.Peek()); idx >= 0 {
			run.activateKey(rows[idx].key)
		}
	})
	ui.Shortcut(0, ui.KeyEscape, func() {
		if u.menuOpen.Peek() {
			run.closeMenu()
			return
		}
		if l.query.Peek() != "" {
			l.resetQuery()
			return
		}
		if run.session.View.CanGoBack {
			run.sendRaw(ext.RequestBack())
			return
		}
		if !l.pop() {
			l.hide()
		}
	})
	ui.Shortcut(ui.Cmd, ui.KeyK, func() {
		if u.menuOpen.Peek() {
			run.closeMenu()
		} else {
			run.openActionMenu()
		}
	})
}

func indexOfExtKey(rows []extUIRow, key string) int {
	for i, row := range rows {
		if row.key == key {
			return i
		}
	}
	return -1
}

func (u *extUI) currentRows() []extUIRow {
	if u.kind.Peek() == ext.ViewGrid {
		return u.grid.Peek().rows
	}
	return u.rows.Peek()
}

func (run *extRun) selectRowKey(key string) {
	u := run.ui
	if u == nil {
		return
	}
	if u.sel.Peek() != key {
		u.sel.Set(key)
	}
	if run.l.chosen != nil && run.l.chosen.Peek() != key {
		run.l.chosen.Set(key)
	}
	if run.session.View.Kind != ext.ViewGrid && u.list != nil {
		rows := u.rows.Peek()
		for i, row := range rows {
			if row.key == key {
				u.list.ScrollTo(i, s.Start)
				break
			}
		}
	}
}

func (run *extRun) moveSelection(by int) {
	rows := run.ui.currentRows()
	if len(rows) == 0 {
		return
	}
	idx := indexOfExtKey(rows, run.ui.sel.Peek())
	if idx < 0 {
		idx = 0
		if by < 0 {
			idx = len(rows) - 1
		}
	} else {
		idx = max(0, min(idx+by, len(rows)-1))
	}
	run.selectRowKey(rows[idx].key)
}

func (run *extRun) moveGrid(dx, dy int) {
	st := run.ui.grid.Peek()
	rows := st.rows
	if len(rows) == 0 {
		return
	}
	cols := max(1, st.columns)
	idx := indexOfExtKey(rows, run.ui.sel.Peek())
	if idx < 0 {
		idx = 0
	}
	n := len(rows)
	switch {
	case dx < 0:
		idx = max(0, idx-1)
	case dx > 0:
		idx = min(n-1, idx+1)
	case dy < 0:
		idx = max(0, idx-cols)
	case dy > 0:
		if idx+cols >= n && idx/cols < (n-1)/cols {
			idx = n - 1
		} else {
			idx = min(n-1, idx+cols)
		}
	}
	run.selectRowKey(rows[idx].key)
}

func (run *extRun) openActionMenu() {
	u := run.ui
	rows := u.currentRows()
	idx := indexOfExtKey(rows, u.sel.Peek())
	if idx < 0 || len(rows[idx].row.Actions) == 0 {
		return
	}
	u.menuItems.Set(append([]ext.Action(nil), rows[idx].row.Actions...))
	u.menuIdx.Set(0)
	u.menuOpen.Set(true)
}

func (run *extRun) closeMenu() {
	run.ui.menuOpen.Set(false)
}

func (run *extRun) moveMenu(by int) {
	u := run.ui
	items := u.menuItems.Peek()
	if len(items) == 0 {
		u.menuOpen.Set(false)
		return
	}
	idx := u.menuIdx.Peek() + by
	if idx < 0 {
		idx = len(items) - 1
	} else if idx >= len(items) {
		idx = 0
	}
	u.menuIdx.Set(idx)
}

func (run *extRun) runMenuAction(i int) {
	u := run.ui
	items := u.menuItems.Peek()
	if i < 0 || i >= len(items) {
		return
	}
	u.menuOpen.Set(false)
	run.sendAction(items[i].Handler)
}

func (run *extRun) listComponent() {
	u := run.ui
	ui.Show(func() bool { return u.status.Get() != "" }, func() {
		ui.Text(u.status.Get).Style(extStatusStyle)
	})
	ui.Show(func() bool { return u.status.Get() == "" }, func() {
		u.list = ui.List(u.rows, func(r extUIRow) string { return r.key }, func(r extUIRow, lr ui.ListRow) {
			run.renderListRow(r, lr)
		}).Select(u.sel).
			SelectionColor(s.Transparent).
			EstimatedRowHeight(44).
			RowLabel(func(r extUIRow) string { return r.row.Title }).
			RowStyle(listRowStyle).
			OnActivate(func(r extUIRow) {
				run.selectRowKey(r.key)
				run.activateKey(r.key)
			}).
			Style(listStyle)
		ui.Show(func() bool { return len(u.rows.Get()) == 0 }, func() {
			ui.Text("No results").Style(emptyTitleStyle)
		})
	})
}

func (run *extRun) renderListRow(r extUIRow, lr ui.ListRow) {
	item := r.row
	ui.Column().Style(listRowStyle).Children(func() {
		if r.section != "" {
			ui.Text(r.section).Style(sectionStyle)
		}
		ui.Row().Style(s.Dynamic(func() s.Attr {
			if lr.Selected() {
				return rowSelectedStyle
			}
			return rowStyle
		})).Children(func() {
			run.rowIcon(item, iconSize)
			ui.Column().Style(s.Grow(1), s.Gap(2)).Children(func() {
				titleStyle := rowTitle
				switch item.MDStyle {
				case ext.MarkdownHeading1:
					titleStyle = s.Of(rowTitle, s.FontSize(18), s.FontWeight(s.Semibold))
				case ext.MarkdownHeading2:
					titleStyle = s.Of(rowTitle, s.FontSize(16), s.FontWeight(s.Semibold))
				case ext.MarkdownHeading3:
					titleStyle = s.Of(rowTitle, s.FontSize(15), s.FontWeight(s.Semibold))
				case ext.MarkdownCode:
					titleStyle = s.Of(rowTitle, s.FontSize(12))
				case ext.MarkdownBullet:
					titleStyle = s.Of(rowTitle, s.TextColor(s.Palette.Text))
				}
				ui.Text(item.Title).Style(titleStyle)
				if item.Subtitle != "" {
					ui.Text(item.Subtitle).Style(s.FontSize(12), s.TextColor(s.Palette.TextMuted), s.SingleLine(true))
				}
			})
			if item.Detail != "" {
				ui.Text(item.Detail).Style(rowRight)
			}
		})
	})
}

func (run *extRun) rowIcon(item ext.RowItem, size float32) {
	if item.IconPath != "" {
		if bmp := run.ui.bitmap(item.IconPath); bmp != nil {
			ui.Image(bmp).Fit(ui.Contain).Style(s.Width(size), s.Height(size), s.NoShrink(true))
			return
		}
	}
	if item.IconText != "" {
		ui.Box().Style(extGlyphStyle, s.Width(size), s.Height(size)).Children(func() {
			ui.Text(item.IconText).Style(extGlyphText)
		})
		return
	}
	ui.Avatar(item.Title, nil).Style(s.Width(size), s.Height(size), s.NoShrink(true))
}

func (run *extRun) formComponent() {
	u := run.ui
	ui.Show(func() bool { return u.status.Get() != "" }, func() {
		ui.Text(u.status.Get).Style(extStatusStyle)
	})
	ui.Show(func() bool { return u.status.Get() == "" }, func() {
		ui.DynamicOn(func() int { return u.formGen.Get() }, func(int) {
			run.buildForm()
		})
	})
}

func (run *extRun) buildForm() {
	u := run.ui
	u.fieldFocus = make([]func(), len(u.fields))
	ui.Column().Style(extFormPane).Children(func() {
		ui.Form(func() {
			for i := range u.fields {
				idx := i
				f := u.fields[i]
				fieldEl := ui.Field(f.Title, func() {
					switch f.Type {
					case "checkbox":
						ui.Checkbox(u.fieldBools[idx], "")
						ui.Watch(func() bool { return u.fieldBools[idx].Get() }, func(v, _ bool) {
							run.fieldChanged(idx, strconv.FormatBool(v), true)
						})
					case "textarea":
						ta := ui.TextArea(u.fieldVals[idx]).
							Placeholder(f.Placeholder).
							Lines(1, 6).
							OnSubmit(func() { run.submitForm() })
						ta.Label(f.Title)
						u.fieldFocus[idx] = func() { ta.Focus() }
						ui.Watch(func() string { return u.fieldVals[idx].Get() }, func(v, _ string) {
							run.fieldChanged(idx, v, false)
						})
					case "dropdown":
						values := make([]string, 0, len(f.Options))
						names := make(map[string]string, len(f.Options))
						for _, o := range f.Options {
							values = append(values, o.Value)
							names[o.Value] = o.Title
						}
						sel := ui.SelectNamed(u.fieldVals[idx], values, func(v string) string {
							if title, ok := names[v]; ok {
								return title
							}
							return v
						})
						sel.Label(f.Title)
						u.fieldFocus[idx] = func() { sel.Focus() }
						ui.Watch(func() string { return u.fieldVals[idx].Get() }, func(v, _ string) {
							run.fieldChanged(idx, v, false)
						})
					default:
						ti := ui.TextInput(u.fieldVals[idx]).
							Placeholder(f.Placeholder).
							OnSubmit(func() { run.submitForm() })
						ti.Label(f.Title)
						u.fieldFocus[idx] = func() { ti.Focus() }
						ui.Watch(func() string { return u.fieldVals[idx].Get() }, func(v, _ string) {
							run.fieldChanged(idx, v, false)
						})
					}
				})
				if f.Error != "" {
					fieldEl.Error(f.Error)
				}
			}
		})
		if actions := run.session.View.FormActions; len(actions) > 0 {
			ui.Row().Style(extFormActs).Children(func() {
				for _, action := range actions {
					a := action
					ui.Button(a.Title).OnClick(func() { run.sendAction(a.Handler) })
				}
			})
		}
	})
	for i := range u.fields {
		t := u.fields[i].Type
		if (t == "textfield" || t == "textarea") && u.fieldFocus[i] != nil {
			u.fieldFocus[i]()
			break
		}
	}
}

func (run *extRun) gridComponent() {
	u := run.ui
	ui.Show(func() bool { return u.status.Get() != "" }, func() {
		ui.Text(u.status.Get).Style(extStatusStyle)
	})
	ui.Show(func() bool { return u.status.Get() == "" }, func() {
		ui.Dynamic(func() {
			st := u.grid.Get()
			sel := u.sel.Get()
			if len(st.rows) == 0 {
				ui.Text("No results").Style(emptyTitleStyle)
				return
			}
			ui.Column().Style(s.Grow(1), s.Padding(8), s.Gap(8), s.Overflow(s.Scroll)).Children(func() {
				cols := max(1, st.columns)
				var sections [][]extUIRow
				var titles []string
				for _, row := range st.rows {
					if len(sections) == 0 || row.section != "" {
						sections = append(sections, nil)
						titles = append(titles, row.section)
					}
					last := len(sections) - 1
					sections[last] = append(sections[last], row)
				}
				for si, secRows := range sections {
					if titles[si] != "" {
						ui.Text(titles[si]).Style(sectionStyle)
					}
					for start := 0; start < len(secRows); start += cols {
						end := min(start+cols, len(secRows))
						chunk := secRows[start:end]
						ui.Row().Style(s.Gap(8), s.Width(s.Fill), s.Align(s.Stretch)).Children(func() {
							for _, row := range chunk {
								run.gridCell(row, row.key == sel, st)
							}
							for j := end - start; j < cols; j++ {
								ui.Box().Style(s.Grow(1), s.Width(0))
							}
						})
					}
				}
			})
		})
	})
}

func (run *extRun) gridCell(r extUIRow, selected bool, st extGridState) {
	item := r.row
	aspect := st.aspect
	if aspect <= 0 {
		aspect = 1
	}
	cellW := float32(640)/float32(max(1, st.columns)) - 8
	h := max(float32(56), min(cellW/float32(aspect), float32(200)))
	bg := s.Transparent
	if selected {
		bg = s.RGBA(255, 255, 255, 0.10)
	}
	key := r.key
	ui.Column().Style(
		s.Grow(1), s.Width(0), s.Height(h), s.Padding(8), s.Gap(4), s.Radius(8),
		s.Align(s.Center), s.Justify(s.Center), s.Background(bg),
		s.Hover(s.Background(s.RGBA(255, 255, 255, 0.05))), s.Overflow(s.Clip),
	).OnClick(func() { run.selectRowKey(key) }).Children(func() {
		run.rowIcon(item, 40)
		ui.Text(item.Title).Style(s.FontSize(13), s.SingleLine(true), s.TextAlign(s.Center))
		if item.Subtitle != "" {
			ui.Text(item.Subtitle).Style(s.FontSize(11), s.TextColor(s.Palette.TextMuted), s.SingleLine(true))
		}
	})
}

func (run *extRun) menuComponent() {
	u := run.ui
	ui.Show(u.menuOpen, func() {
		ui.Overlay(func() {
			ui.Dynamic(func() {
				items := u.menuItems.Get()
				idx := u.menuIdx.Get()
				if len(items) == 0 {
					return
				}
				ui.Column().Style(extActionMenuStyle).Children(func() {
					for i, action := range items {
						itemIdx := i
						itemStyle := extActionItemStyle
						if i == idx {
							itemStyle = extActionItemSelStyle
						}
						ui.Row().Style(itemStyle).OnClick(func() { run.runMenuAction(itemIdx) }).Children(func() {
							ui.Text(action.Title).Style(s.FontSize(13), s.Grow(1), s.SingleLine(true))
						})
					}
				})
			})
		})
	})
}
