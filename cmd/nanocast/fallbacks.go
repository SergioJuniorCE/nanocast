package main

import "strings"

// Root-search fallback commands: [Fallbacks] items parsing and fixed-order
// resolution, ported from NanoCast's src/fallbacks.h.
const (
	fallbacksQuickAIID  = "nanocast:quick-ai"
	fallbacksSnippetsID = "nanocast:snippets"
	fallbacksFilesID    = "nanocast:files"
)

type fallbacksKind int

const (
	fallbacksKindQuickAI fallbacksKind = iota
	fallbacksKindSnippets
	fallbacksKindFiles
	fallbacksKindQuicklink
)

type fallbacksEntry struct {
	kind      fallbacksKind
	quicklink int // index into the caller's quicklink list
	id        string
}

type fallbacksQuicklink struct {
	id            string // "quicklink:<name>"
	takesArgument bool
}

func fallbacksTrim(s string) string {
	return strings.Trim(s, " \t\r\n")
}

// fallbacksParseItems parses a comma-separated list of custom command IDs;
// blank entries are skipped and the first mention wins.
func fallbacksParseItems(text string) []string {
	var out []string
	start := 0
	for start <= len(text) {
		end := len(text)
		if comma := strings.IndexByte(text[start:], ','); comma >= 0 {
			end = start + comma
		}
		item := fallbacksTrim(text[start:end])
		if end == len(text) {
			start = len(text) + 1
		} else {
			start = end + 1
		}
		if item == "" {
			continue
		}
		duplicate := false
		for _, id := range out {
			if strings.EqualFold(id, item) {
				duplicate = true
				break
			}
		}
		if !duplicate {
			out = append(out, item)
		}
	}
	return out
}

// fallbacksSectionTitle is the section header above fallback rows.
func fallbacksSectionTitle(query string) string {
	return `Use "` + query + `" with...`
}

// fallbacksResolve resolves [Fallbacks] items, or the defaults when empty:
// Ask Quick AI when AI is on, then quicklinks that take an argument in
// settings order. Callers only show the entries whose target feature exists.
func fallbacksResolve(items string, aiEnabled bool, quicklinks []fallbacksQuicklink) []fallbacksEntry {
	ids := fallbacksParseItems(items)
	if len(ids) == 0 {
		if aiEnabled {
			ids = append(ids, fallbacksQuickAIID)
		}
		ids = append(ids, fallbacksSnippetsID, fallbacksFilesID)
		for _, q := range quicklinks {
			if q.takesArgument {
				ids = append(ids, q.id)
			}
		}
	}
	var out []fallbacksEntry
	seen := func(kind fallbacksKind, quicklink int) bool {
		for _, e := range out {
			if e.kind == kind && (kind != fallbacksKindQuicklink || e.quicklink == quicklink) {
				return true
			}
		}
		return false
	}
	for _, id := range ids {
		switch {
		case strings.EqualFold(id, fallbacksQuickAIID):
			if aiEnabled && !seen(fallbacksKindQuickAI, -1) {
				out = append(out, fallbacksEntry{kind: fallbacksKindQuickAI, quicklink: -1, id: id})
			}
		case strings.EqualFold(id, fallbacksSnippetsID):
			if !seen(fallbacksKindSnippets, -1) {
				out = append(out, fallbacksEntry{kind: fallbacksKindSnippets, quicklink: -1, id: id})
			}
		case strings.EqualFold(id, fallbacksFilesID):
			if !seen(fallbacksKindFiles, -1) {
				out = append(out, fallbacksEntry{kind: fallbacksKindFiles, quicklink: -1, id: id})
			}
		default:
			for i, q := range quicklinks {
				if q.takesArgument && strings.EqualFold(id, q.id) {
					if !seen(fallbacksKindQuicklink, i) {
						out = append(out, fallbacksEntry{kind: fallbacksKindQuicklink, quicklink: i, id: q.id})
					}
					break
				}
			}
		}
	}
	return out
}

// --- Launcher integration ---

// Hooks for features owned by other files (Quick AI): set fallbackAIEnabledHook
// when AI is on and fallbackQuickAIRunHook to answer a query.
var (
	fallbackAIEnabledHook  func(*launcher) bool
	fallbackQuickAIRunHook func(*launcher, string) error
)

func fallbackAIOn(l *launcher) bool {
	if fallbackAIEnabledHook != nil {
		return fallbackAIEnabledHook(l)
	}
	return l.commandByID(fallbacksQuickAIID) != nil
}

func fallbackResults(l *launcher, query string) []result {
	cfg := featureConfigFor(l)
	links := make([]fallbacksQuicklink, 0, len(cfg.quicklinks))
	for _, q := range cfg.quicklinks {
		links = append(links, fallbacksQuicklink{id: q.id, takesArgument: quicklinksHasQuery(q.target)})
	}
	entries := fallbacksResolve(cfg.fallbackItems, fallbackAIOn(l), links)
	if len(entries) == 0 {
		return nil
	}
	section := fallbacksSectionTitle(query)
	var out []result
	for _, e := range entries {
		switch e.kind {
		case fallbacksKindQuickAI:
			row := result{
				key: fallbacksQuickAIID, kind: kindItem, title: "Ask Quick AI", right: "Quick AI",
				action: "Ask Quick AI", keepOpen: true,
				run: func() error {
					if fallbackQuickAIRunHook != nil {
						l.record(fallbacksQuickAIID)
						return fallbackQuickAIRunHook(l, query)
					}
					if cmd := l.commandByID(fallbacksQuickAIID); cmd != nil {
						l.record(fallbacksQuickAIID)
						return cmd.run()
					}
					return nil
				},
			}
			out = append(out, row)
		case fallbacksKindSnippets, fallbacksKindFiles:
			targetID := fallbacksSnippetsID
			if e.kind == fallbacksKindFiles {
				targetID = fallbacksFilesID
			}
			cmd := l.commandByID(targetID)
			if cmd == nil {
				continue
			}
			c := cmd
			row := result{
				key: "fallback:" + targetID, kind: kindItem, title: c.title, right: "Command",
				action: "Open Command", keepOpen: c.keepOpen,
				run: func() error {
					l.record(targetID)
					if err := c.run(); err != nil {
						return err
					}
					if c.keepOpen && l.topScreen() != nil {
						l.query.Set(query) // the pushed screen starts with the query typed at the root
					}
					return nil
				},
			}
			out = append(out, row)
		case fallbacksKindQuicklink:
			if e.quicklink < 0 || e.quicklink >= len(cfg.quicklinks) {
				continue
			}
			q := cfg.quicklinks[e.quicklink]
			row := result{
				key: "fallback:" + q.id, kind: kindItem, title: q.name, right: "Quicklink",
				action: "Open Quicklink",
				run: func() error {
					l.record(q.id)
					return quicklinksOpen(l, q, query)
				},
			}
			out = append(out, row)
		}
	}
	if len(out) > 0 {
		out[0].section = section
	}
	return out
}

func init() {
	registerFeature(feature{name: "fallbacks", afterResults: fallbackResults})
}
