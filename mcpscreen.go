// MCP Servers screen: lists configured servers from mcp.json and, on Enter,
// connects on demand and lists the server's tools while the screen is open.
package main

import (
	"fmt"
	"path/filepath"
	"strings"

	"github.com/egoist/mygo/ui"
)

var mcpIcon = ui.MustParseSVG([]byte(`<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M12 22v-5"/><path d="M9 8V2"/><path d="M15 8V2"/><path d="M18 8v5a4 4 0 0 1-4 4h-4a4 4 0 0 1-4-4V8Z"/></svg>`))

func init() {
	registerFeature(feature{
		name:     "mcp",
		commands: mcpFeatureCommands,
	})
}

func mcpFeatureCommands(l *launcher) []command {
	text := ncReadText(filepath.Join(l.configDir, "settings.ini"))
	if !mcpEnabledFromSection(ncIniSectionLines(text, "MCP")) {
		return nil
	}
	return []command{{
		id: "nanocast:mcp", title: "MCP Servers", keywords: "mcp model context protocol tools",
		icon: mcpIcon, keepOpen: true,
		run: func() error { l.openMCPScreen(); return nil },
	}}
}

func mcpContainsFold(haystack, needle string) bool {
	if needle == "" {
		return true
	}
	return strings.Contains(strings.ToLower(haystack), strings.ToLower(needle))
}

func shortenRight(text string, max int) string {
	runes := []rune(text)
	if len(runes) > max {
		if max <= 1 {
			return string(runes[:max])
		}
		return string(runes[:max-1]) + "…"
	}
	return text
}

type mcpScreenState struct {
	l          *launcher
	servers    []mcpServer
	client     *mcpClient
	tools      []mcpTool
	selected   int
	connecting bool
	toolsView  bool
	errText    string
	generation uint64
	tick       *ui.Signal[int]
	closed     bool
}

func (st *mcpScreenState) tickBump() {
	if st.tick != nil {
		st.tick.Update(func(v int) int { return v + 1 })
	}
}

func (l *launcher) openMCPScreen() {
	st := &mcpScreenState{
		l:        l,
		servers:  mcpLoadServers(l.configDir),
		selected: -1,
		tick:     ui.NewSignal(0),
	}
	sc := &screen{
		title:       "Search MCP…",
		placeholder: "Search MCP servers and tools...",
		tick:        st.tick,
	}
	sc.items = func(q string) []result { return st.items(q) }
	sc.onClose = func() {
		st.closed = true
		st.generation++
		if st.client != nil {
			st.client.disconnect()
			st.client = nil
		}
		st.tools = nil
		st.connecting = false
		st.toolsView = false
		st.errText = ""
	}
	l.push(sc)
}

func (st *mcpScreenState) items(q string) []result {
	if len(st.servers) == 0 {
		return []result{{
			key: "mcp:hint", kind: kindItem, title: "No MCP servers in mcp.json",
			right: "MCP", icon: mcpIcon, keepOpen: true,
		}}
	}
	if st.toolsView {
		var out []result
		for i, tool := range st.tools {
			if !mcpContainsFold(tool.Name, q) && !mcpContainsFold(tool.Description, q) {
				continue
			}
			right := shortenRight(compactPreview(tool.Description, 120), 60)
			if right == "" {
				right = "Tool"
			}
			name := tool.Name
			row := result{
				key: fmt.Sprintf("mcp:tool:%d", i), kind: kindItem, title: tool.Name,
				right: right, icon: mcpIcon, keepOpen: true,
			}
			row.actions = []action{{
				id: "copy-tool-name", label: "Copy tool name", icon: actionCopyIcon, group: 1,
				run: func() error {
					if st.l.hide != nil {
						st.l.hide()
					}
					if st.l.copyText != nil {
						st.l.copyText(name)
					}
					return nil
				},
			}}
			out = append(out, row)
		}
		if len(out) == 0 {
			title := "No tools"
			if q != "" {
				title = "No matching tools"
			}
			out = append(out, result{
				key: "mcp:hint", kind: kindItem, title: title, right: "MCP", icon: mcpIcon, keepOpen: true,
			})
		}
		return out
	}
	var out []result
	for i, server := range st.servers {
		if !mcpContainsFold(server.Name, q) && !mcpContainsFold(server.Summary(), q) {
			continue
		}
		status := "Stopped"
		if !server.Enabled {
			status = "Disabled"
		} else if i == st.selected {
			switch {
			case st.connecting:
				status = "Connecting…"
			case st.client != nil:
				status = fmt.Sprintf("%d tools", len(st.tools))
			case st.errText != "":
				status = "Failed: " + st.errText
			}
		}
		index := i
		out = append(out, result{
			key: fmt.Sprintf("mcp:server:%d", i), kind: kindItem, title: server.Name,
			right: status, icon: mcpIcon, action: "Open", keepOpen: true,
			run: func() error { return st.activate(index) },
		})
	}
	if len(out) == 0 {
		out = append(out, result{
			key: "mcp:hint", kind: kindItem, title: "No matching servers",
			right: "MCP", icon: mcpIcon, keepOpen: true,
		})
	}
	return out
}

func (st *mcpScreenState) activate(index int) error {
	if index < 0 || index >= len(st.servers) || st.toolsView || st.connecting {
		return nil
	}
	server := st.servers[index]
	if !server.Enabled {
		return nil
	}
	st.selected = index
	st.connecting = true
	st.errText = ""
	st.generation++
	gen := st.generation
	st.tickBump()
	go func() {
		client := newMCPClient(server)
		var tools []mcpTool
		err := client.connect()
		if err == nil {
			tools, err = client.listTools()
		}
		if err != nil {
			client.disconnect()
		}
		apply := func() {
			if st.closed || st.generation != gen {
				if err == nil {
					client.disconnect()
				}
				return
			}
			st.connecting = false
			if err != nil || !client.connected {
				st.toolsView = false
				st.errText = ""
				if err != nil {
					st.errText = err.Error()
				}
				if st.errText == "" {
					st.errText = "The server could not connect."
				}
			} else {
				if st.client != nil {
					st.client.disconnect()
				}
				st.client = client
				st.tools = tools
				st.toolsView = true
				st.errText = ""
			}
			st.tickBump()
		}
		if st.l.panel != nil {
			st.l.panel.Update(apply)
		} else {
			apply()
		}
	}()
	return nil
}
