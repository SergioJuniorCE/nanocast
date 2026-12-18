package main

// File search through the Windows Search index, ported from src/filesearch.h and
// the file screen in src/main.cpp. Query building and parsing are pure; the OLE
// DB lookup lives in filesearch_windows.go with a stub elsewhere.

import (
	"os"
	"strings"
	"time"

	"github.com/egoist/mygo"
	"github.com/egoist/mygo/ui"
)

const (
	fileSearchMinChars   = 2
	fileSearchMaxResults = 50
	fileSearchDebounce   = 150 * time.Millisecond
	fileSearchCommandID  = "nanocast:files"
)

type fileHit struct {
	Path   string
	Name   string
	Parent string
}

type fileQueryResult struct {
	OK   bool
	Hits []fileHit
}

var (
	fileSearchQuery   = queryFileIndex
	fileOpenPath      = mygo.Shell.OpenPath
	fileRevealInDir   = mygo.Shell.ShowItemInFolder
	fileSearchRowIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M14.5 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V7.5L14.5 2z"/><polyline points="14 2 14 8 20 8"/></svg>`))
	fileSearchCmdIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><circle cx="11" cy="11" r="8"/><path d="m21 21-4.3-4.3"/></svg>`))
)

func init() {
	registerFeature(feature{
		name: "files",
		commands: func(l *launcher) []command {
			return []command{{
				id:       fileSearchCommandID,
				title:    "Search Files",
				keywords: "files file search find explorer",
				icon:     fileSearchCmdIcon,
				keepOpen: true,
				run: func() error {
					l.searchFiles("")
					return nil
				},
			}}
		},
	})
}

func fileTrim(s string) string { return strings.Trim(s, " \t\r\n") }

// fileTerms splits on whitespace and path separators, as upstream's
// FileSearchQuery.terms: every term must match.
func fileTerms(query string) []string {
	var out []string
	var current strings.Builder
	flush := func() {
		if current.Len() > 0 {
			out = append(out, current.String())
			current.Reset()
		}
	}
	for _, c := range query {
		separator := c == '/' || c == '\\' || c == ' ' || (c >= 9 && c <= 13)
		if separator {
			flush()
		} else {
			current.WriteRune(c)
		}
	}
	flush()
	return out
}

func fileWantsSearch(query string) bool {
	t := fileTrim(query)
	return len([]rune(t)) >= fileSearchMinChars && len(fileTerms(t)) > 0
}

// fileEscapeLike turns LIKE metacharacters into bracket literals so typed %, _
// and [ only match themselves.
func fileEscapeLike(s string) string {
	var out strings.Builder
	out.Grow(len(s) + 8)
	for _, c := range s {
		switch c {
		case 0:
		case '[':
			out.WriteString("[[]")
		case '%':
			out.WriteString("[%]")
		case '_':
			out.WriteString("[_]")
		default:
			out.WriteRune(c)
		}
	}
	return out.String()
}

func fileSQLQuote(s string) string {
	var out strings.Builder
	out.Grow(len(s) + 2)
	for _, c := range s {
		if c == 0 {
			continue
		}
		if c == '\'' {
			out.WriteString("''")
		} else {
			out.WriteRune(c)
		}
	}
	return out.String()
}

func fileSQLLiteral(s string) string { return "'" + fileSQLQuote(s) + "'" }

func fileLikeContains(term string) string {
	return "'%" + fileSQLQuote(fileEscapeLike(term)) + "%'"
}

func fileLikePrefix(prefix string) string {
	return "'" + fileSQLQuote(fileEscapeLike(prefix)) + "%'"
}

// buildFileQuery builds Windows Search SQL against SystemIndex, limited to the
// user's profile. An empty string means no query should run.
func buildFileQuery(userQuery, profile string) string {
	scope := fileTrim(profile)
	if !fileWantsSearch(userQuery) || scope == "" {
		return ""
	}
	parts := fileTerms(fileTrim(userQuery))
	for len(scope) > 3 && (scope[len(scope)-1] == '\\' || scope[len(scope)-1] == '/') {
		scope = scope[:len(scope)-1]
	}
	var b strings.Builder
	b.WriteString("SELECT TOP 50 System.ItemPathDisplay, System.ItemNameDisplay, System.DateModified FROM SystemIndex WHERE ")
	for i, part := range parts {
		if i > 0 {
			b.WriteString(" AND ")
		}
		b.WriteString("System.FileName LIKE ")
		b.WriteString(fileLikeContains(part))
	}
	b.WriteString(" AND System.ItemPathDisplay LIKE ")
	b.WriteString(fileLikePrefix(scope))
	b.WriteString(" ORDER BY System.DateModified DESC")
	return b.String()
}

func parentFolder(path string) string {
	separator := strings.LastIndexAny(path, `\/`)
	if separator < 0 {
		return ""
	}
	if separator == 0 {
		return path[:1]
	}
	if separator == 2 && len(path) > 2 && path[1] == ':' {
		return path[:3]
	}
	return path[:separator]
}

// abbreviateHome shortens a path under the home folder to ~, as upstream's
// FileSearchResult.parentPath.
func abbreviateHome(path, home string) string {
	h := home
	for len(h) > 3 && (h[len(h)-1] == '\\' || h[len(h)-1] == '/') {
		h = h[:len(h)-1]
	}
	if h == "" {
		return path
	}
	if len(path) == len(h) && strings.EqualFold(path, h) {
		return "~"
	}
	if len(path) > len(h) && (path[len(h)] == '\\' || path[len(h)] == '/') && strings.EqualFold(path[:len(h)], h) {
		return "~" + path[len(h):]
	}
	return path
}

func fileSearchProfile() string {
	return fileSearchProfileFunc()
}

var fileSearchProfileFunc = func() string {
	if p := os.Getenv("USERPROFILE"); p != "" {
		return p
	}
	if h, err := os.UserHomeDir(); err == nil {
		return h
	}
	return ""
}

type fileSearchState struct {
	l       *launcher
	tick    *ui.Signal[int]
	query   string
	hits    []fileHit
	pending bool
	gen     uint64
	timer   *time.Timer
	closed  bool
}

// searchFiles opens the Search Files screen for the fallbacks agent. A non-empty
// query is typed into the screen so it starts filtering immediately.
func (l *launcher) searchFiles(q string) {
	st := &fileSearchState{l: l, tick: ui.NewSignal(0)}
	sc := &screen{
		title:       "Search Files",
		placeholder: "Search files\u2026",
		tick:        st.tick,
		items:       st.items,
		onClose:     st.close,
	}
	l.push(sc)
	if q != "" {
		l.query.Set(q)
	}
}

func (st *fileSearchState) close() {
	st.closed = true
	st.gen++
	if st.timer != nil {
		st.timer.Stop()
		st.timer = nil
	}
	st.hits = nil
	st.pending = false
}

func (st *fileSearchState) run(query string, gen uint64) {
	res := fileSearchQuery(query, fileSearchProfile(), fileSearchMaxResults)
	apply := func() {
		if st.closed || gen != st.gen {
			return
		}
		st.pending = false
		if res.OK {
			st.hits = res.Hits
		} else {
			st.hits = nil
		}
		st.tick.Update(func(v int) int { return v + 1 })
	}
	if st.l.panel != nil {
		st.l.panel.Update(apply)
	} else {
		apply()
	}
}

func (st *fileSearchState) items(q string) []result {
	if st.closed {
		return nil
	}
	trimmed := fileTrim(q)
	wants := fileWantsSearch(trimmed)
	if trimmed != st.query {
		st.query = trimmed
		st.gen++
		if st.timer != nil {
			st.timer.Stop()
			st.timer = nil
		}
		if !wants {
			st.hits = nil
			st.pending = false
		} else {
			st.pending = true
			gen := st.gen
			query := trimmed
			if st.l.panel == nil {
				// Headless/test path: no debounce timer to wait for.
				st.pending = false
				res := fileSearchQuery(query, fileSearchProfile(), fileSearchMaxResults)
				if res.OK {
					st.hits = res.Hits
				} else {
					st.hits = nil
				}
			} else {
				st.timer = time.AfterFunc(fileSearchDebounce, func() {
					go st.run(query, gen)
				})
			}
		}
	}
	if !wants || len(st.hits) == 0 {
		return nil
	}
	out := make([]result, 0, len(st.hits))
	for _, h := range st.hits {
		hit := h
		path := hit.Path
		row := result{
			key:    "file:" + hit.Path,
			kind:   kindItem,
			title:  hit.Name,
			right:  hit.Parent,
			icon:   fileSearchRowIcon,
			action: "Open File",
			run:    func() error { return fileOpenPath(hit.Path) },
		}
		row.actions = []action{
			{id: "open", label: "Open", icon: actionOpenIcon, keys: "↵", group: 0, run: func() error {
				if st.l.hide != nil {
					st.l.hide()
				}
				return fileOpenPath(path)
			}},
			{id: "open-file-location", label: "Open File Location", icon: actionFolderIcon, group: 0, run: func() error {
				if st.l.hide != nil {
					st.l.hide()
				}
				if fileRevealInDir != nil {
					fileRevealInDir(path)
				}
				return nil
			}},
			{id: "copy-path", label: "Copy Path", icon: actionCopyIcon, group: 1, run: func() error {
				if st.l.hide != nil {
					st.l.hide()
				}
				if st.l.copyText != nil {
					st.l.copyText(path)
				}
				return nil
			}},
		}
		out = append(out, row)
	}
	return out
}
