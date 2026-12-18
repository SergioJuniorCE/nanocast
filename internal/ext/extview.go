// @raycast/api render-tree mapping to palette rows, ported from src/extensions.h.
package ext

import (
	"encoding/json"
	"math"
	"os"
	"path/filepath"
	"strconv"
	"strings"
)

type Action struct {
	Title     string
	Handler   string
	AutoFocus bool
}

type TextRun struct {
	Text string
	Bold bool
	Code bool
	URL  string
}

type MarkdownStyle int

const (
	MarkdownParagraph MarkdownStyle = iota
	MarkdownHeading1
	MarkdownHeading2
	MarkdownHeading3
	MarkdownBullet
	MarkdownCode
)

type MarkdownLine struct {
	Style MarkdownStyle
	Text  string
	Runs  []TextRun
}

type MetadataItem struct {
	Separator bool
	Title     string
	Value     string
	Link      string
}

type RowItem struct {
	Header    bool
	Title     string
	Subtitle  string
	IconText  string
	Detail    string
	IconPath  string
	LinkURL   string
	Keywords  []string
	Actions   []Action
	Runs      []TextRun
	MDStyle   MarkdownStyle
	FormField int
}

type FormOption struct {
	Title string
	Value string
}

type FormField struct {
	ID          string
	Type        string
	Title       string
	Placeholder string
	Error       string
	Value       string
	Options     []FormOption
	Handler     string
}

type GridFit int

const (
	GridContain GridFit = iota
	GridFill
)

type GridInset int

const (
	GridInsetZero GridInset = iota
	GridInsetSmall
	GridInsetMedium
	GridInsetLarge
)

type ViewKind int

const (
	ViewList ViewKind = iota
	ViewDetail
	ViewForm
	ViewGrid
)

type RenderView struct {
	Kind          ViewKind
	Valid         bool
	Searchable    bool
	Columns       int
	AspectRatio   float64
	Fit           GridFit
	Inset         GridInset
	SearchHandler string
	ListActions   []Action
	Rows          []RowItem
	Markdown      []MarkdownLine
	Metadata      []MetadataItem
	DetailActions []Action
	Fields        []FormField
	FormActions   []Action
	CanGoBack     bool
}

func nodeText(v any) string {
	switch x := v.(type) {
	case string:
		return x
	case json.Number:
		return string(x)
	case bool:
		if x {
			return "true"
		}
		return "false"
	default:
		return ""
	}
}

func nodeProp(node any, key string) (any, bool) {
	props, ok := get(node, "props")
	if !ok {
		return nil, false
	}
	if _, ok := props.(map[string]any); !ok {
		return nil, false
	}
	return get(props, key)
}

// ParseAspectRatio ports upstream ExtensionGridLayout.ratio.
func ParseAspectRatio(text string) float64 {
	var parts [3]float64
	count := 0
	for start := 0; start <= len(text); {
		slash := strings.IndexByte(text[start:], '/')
		end := len(text)
		if slash >= 0 {
			end = start + slash
		}
		if end > start {
			token := text[start:end]
			if value, err := strconv.ParseFloat(token, 64); err == nil {
				if count < 3 {
					parts[count] = value
				}
				count++
			}
		}
		if slash < 0 {
			break
		}
		start = end + 1
	}
	if count == 1 {
		if !math.IsInf(parts[0], 0) && !math.IsNaN(parts[0]) && parts[0] > 0 {
			return parts[0]
		}
		return 1.0
	}
	if count == 2 && !math.IsInf(parts[0], 0) && !math.IsNaN(parts[0]) &&
		!math.IsInf(parts[1], 0) && !math.IsNaN(parts[1]) && parts[0] > 0 && parts[1] > 0 {
		ratio := parts[0] / parts[1]
		if !math.IsInf(ratio, 0) && !math.IsNaN(ratio) && ratio > 0 {
			return ratio
		}
		return 1.0
	}
	return 1.0
}

func ParseGridInset(text string) GridInset {
	switch text {
	case "sm":
		return GridInsetSmall
	case "md":
		return GridInsetMedium
	case "lg":
		return GridInsetLarge
	default:
		return GridInsetZero
	}
}

func handlerID(v any, ok bool) string {
	if !ok {
		return ""
	}
	m, ok := v.(map[string]any)
	if !ok {
		return ""
	}
	s, _ := m["$fn"].(string)
	return s
}

func collectActions(node any, out *[]Action) {
	switch x := node.(type) {
	case []any:
		for _, entry := range x {
			collectActions(entry, out)
		}
		return
	case map[string]any:
		t, _ := x["type"].(string)
		if t == "Action" {
			action := Action{}
			if v, ok := nodeProp(x, "title"); ok {
				action.Title = nodeText(v)
			}
			if action.Title == "" {
				action.Title = "Action"
			}
			if v, ok := nodeProp(x, "onAction"); ok {
				action.Handler = handlerID(v, true)
			}
			if v, ok := nodeProp(x, "autoFocus"); ok {
				if b, ok := v.(bool); ok && b {
					action.AutoFocus = true
				}
			}
			*out = append(*out, action)
			return
		}
		if t == "ActionPanel" || t == "ActionPanel.Section" || t == "ActionPanel.Submenu" || t == "__slot" {
			if children, ok := x["children"].([]any); ok {
				for _, child := range children {
					collectActions(child, out)
				}
			}
		}
	}
}

func accessoryText(accessories any) string {
	arr, ok := accessories.([]any)
	if !ok {
		return ""
	}
	var out strings.Builder
	for _, entry := range arr {
		text := ""
		switch x := entry.(type) {
		case string:
			text = x
		case map[string]any:
			if v, ok := x["text"]; ok {
				text = nodeText(v)
			}
			if text == "" {
				if v, ok := x["value"]; ok {
					text = nodeText(v)
				}
			}
			if text == "" {
				if tag, ok := x["tag"]; ok {
					if tm, ok := tag.(map[string]any); ok {
						text = nodeText(tm["value"])
					} else {
						text = nodeText(tag)
					}
				}
			}
		}
		if text == "" {
			continue
		}
		if out.Len() > 0 {
			out.WriteString("  ")
		}
		out.WriteString(text)
	}
	return out.String()
}

func hasImageExtension(name string) bool {
	lower := strings.ToLower(name)
	for _, ext := range []string{".png", ".jpg", ".jpeg", ".bmp", ".gif", ".ico", ".webp"} {
		if strings.HasSuffix(lower, ext) {
			return true
		}
	}
	return false
}

func resolveExtensionAsset(extensionDir, name string) string {
	if extensionDir == "" || name == "" {
		return ""
	}
	for _, rel := range []string{name, filepath.Join("assets", name)} {
		candidate := filepath.Join(extensionDir, rel)
		if _, err := os.Stat(candidate); err == nil {
			return candidate
		}
	}
	return ""
}

func isRemoteOrDataURL(text string) bool {
	if strings.HasPrefix(text, "data:") || strings.HasPrefix(text, "//") {
		return true
	}
	colon := strings.IndexByte(text, ':')
	if colon <= 0 {
		return false
	}
	for i := 0; i < colon; i++ {
		c := text[i]
		if !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.') {
			return false
		}
	}
	return true
}

func mapIcon(icon any, ok bool, extensionDir string, item *RowItem) {
	if !ok {
		return
	}
	switch x := icon.(type) {
	case string:
		if hasImageExtension(x) {
			if path := resolveExtensionAsset(extensionDir, x); path != "" {
				item.IconPath = path
				return
			}
		}
		if isRemoteOrDataURL(x) {
			return
		}
		item.IconText = x
	case map[string]any:
		if source, ok := x["source"].(string); ok {
			if hasImageExtension(source) {
				if path := resolveExtensionAsset(extensionDir, source); path != "" {
					item.IconPath = path
				}
			}
		}
	}
}

func ParseInlineMarkdown(text string) []TextRun {
	runes := []rune(text)
	var runs []TextRun
	var plain strings.Builder
	flush := func() {
		if plain.Len() == 0 {
			return
		}
		runs = append(runs, TextRun{Text: plain.String()})
		plain.Reset()
	}
	findRunes := func(from int, needle []rune) int {
		for i := from; i+len(needle) <= len(runes); i++ {
			match := true
			for j := range needle {
				if runes[i+j] != needle[j] {
					match = false
					break
				}
			}
			if match {
				return i
			}
		}
		return -1
	}
	for i := 0; i < len(runes); {
		if runes[i] == '*' && i+1 < len(runes) && runes[i+1] == '*' {
			if close := findRunes(i+2, []rune{'*', '*'}); close >= 0 {
				flush()
				runs = append(runs, TextRun{Text: string(runes[i+2 : close]), Bold: true})
				i = close + 2
				continue
			}
		}
		if runes[i] == '`' {
			if close := findRunes(i+1, []rune{'`'}); close >= 0 {
				flush()
				runs = append(runs, TextRun{Text: string(runes[i+1 : close]), Code: true})
				i = close + 1
				continue
			}
		}
		if runes[i] == '[' {
			if close := findRunes(i+1, []rune{']'}); close >= 0 && close+1 < len(runes) && runes[close+1] == '(' {
				if end := findRunes(close+2, []rune{')'}); end >= 0 {
					flush()
					runs = append(runs, TextRun{Text: string(runes[i+1 : close]), URL: string(runes[close+2 : end])})
					i = end + 1
					continue
				}
			}
		}
		plain.WriteRune(runes[i])
		i++
	}
	flush()
	if len(runs) == 0 {
		runs = append(runs, TextRun{})
	}
	return runs
}

func ParseMarkdown(markdown string) []MarkdownLine {
	var lines []MarkdownLine
	inCode := false
	text := strings.ReplaceAll(markdown, "\r\n", "\n")
	rawLines := strings.Split(text, "\n")
	// strings.Split adds a trailing empty element for a final newline; the C++
	// loop visits start <= size so it also processes a trailing empty line,
	// which is skipped outside code and added as an empty code line in code.
	for _, raw := range rawLines {
		raw = strings.TrimSuffix(raw, "\r")
		trimmed := strings.TrimLeft(raw, " \t")
		if strings.HasPrefix(trimmed, "```") {
			inCode = !inCode
			continue
		}
		if inCode {
			lines = append(lines, MarkdownLine{
				Style: MarkdownCode,
				Text:  raw,
				Runs:  []TextRun{{Text: raw, Code: true}},
			})
			continue
		}
		if trimmed == "" {
			continue
		}
		var line MarkdownLine
		hashes := 0
		for hashes < len(trimmed) && trimmed[hashes] == '#' {
			hashes++
		}
		switch {
		case hashes >= 1 && hashes <= 3 && hashes < len(trimmed) && trimmed[hashes] == ' ':
			body := trimmed[hashes+1:]
			body = strings.TrimLeft(body, " ")
			switch hashes {
			case 1:
				line.Style = MarkdownHeading1
			case 2:
				line.Style = MarkdownHeading2
			default:
				line.Style = MarkdownHeading3
			}
			line.Runs = ParseInlineMarkdown(body)
		case strings.HasPrefix(trimmed, "- ") || strings.HasPrefix(trimmed, "* "):
			line.Style = MarkdownBullet
			line.Runs = ParseInlineMarkdown("\u2022 " + trimmed[2:])
		default:
			line.Runs = ParseInlineMarkdown(trimmed)
		}
		var joined strings.Builder
		for _, run := range line.Runs {
			joined.WriteString(run.Text)
		}
		line.Text = joined.String()
		lines = append(lines, line)
	}
	return lines
}

func mapListItem(node map[string]any, listActions []Action, extDir string, out *[]RowItem) {
	item := RowItem{FormField: -1}
	if v, ok := nodeProp(node, "title"); ok {
		item.Title = nodeText(v)
	}
	if v, ok := nodeProp(node, "subtitle"); ok {
		item.Subtitle = nodeText(v)
	}
	icon, iconOK := nodeProp(node, "icon")
	mapIcon(icon, iconOK, extDir, &item)
	if v, ok := nodeProp(node, "accessories"); ok {
		item.Detail = accessoryText(v)
	}
	if v, ok := nodeProp(node, "keywords"); ok {
		if arr, ok := v.([]any); ok {
			for _, entry := range arr {
				if s, ok := entry.(string); ok {
					item.Keywords = append(item.Keywords, s)
				}
			}
		}
	}
	if v, ok := nodeProp(node, "actions"); ok {
		collectActions(v, &item.Actions)
	}
	if len(item.Actions) == 0 {
		item.Actions = listActions
	}
	*out = append(*out, item)
}

func mapGridItem(node map[string]any, listActions []Action, extDir string, out *[]RowItem) {
	item := RowItem{FormField: -1}
	if v, ok := nodeProp(node, "title"); ok {
		item.Title = nodeText(v)
	}
	if v, ok := nodeProp(node, "subtitle"); ok {
		item.Subtitle = nodeText(v)
	}
	content, contentOK := nodeProp(node, "content")
	mapIcon(content, contentOK, extDir, &item)
	if item.IconPath == "" && item.IconText == "" {
		icon, iconOK := nodeProp(node, "icon")
		mapIcon(icon, iconOK, extDir, &item)
	}
	if v, ok := nodeProp(node, "accessories"); ok {
		item.Detail = accessoryText(v)
	}
	if v, ok := nodeProp(node, "keywords"); ok {
		if arr, ok := v.([]any); ok {
			for _, entry := range arr {
				if s, ok := entry.(string); ok {
					item.Keywords = append(item.Keywords, s)
				}
			}
		}
	}
	if v, ok := nodeProp(node, "actions"); ok {
		collectActions(v, &item.Actions)
	}
	if len(item.Actions) == 0 {
		item.Actions = listActions
	}
	*out = append(*out, item)
}

func mapGridChild(node any, listActions []Action, out *[]RowItem, extDir string) {
	m, ok := node.(map[string]any)
	if !ok {
		return
	}
	t, _ := m["type"].(string)
	switch t {
	case "Grid.Section":
		title := ""
		if v, ok := nodeProp(m, "title"); ok {
			title = nodeText(v)
		}
		if title != "" {
			*out = append(*out, RowItem{Header: true, Title: title, FormField: -1})
		}
		if children, ok := m["children"].([]any); ok {
			for _, child := range children {
				mapGridChild(child, listActions, out, extDir)
			}
		}
	case "Grid.Item":
		mapGridItem(m, listActions, extDir, out)
	case "__fragment":
		if children, ok := m["children"].([]any); ok {
			for _, child := range children {
				mapGridChild(child, listActions, out, extDir)
			}
		}
	}
}

func findEmptyView(node any) map[string]any {
	m, ok := node.(map[string]any)
	if !ok {
		return nil
	}
	t, _ := m["type"].(string)
	if t == "List.EmptyView" || t == "Grid.EmptyView" {
		return m
	}
	if children, ok := m["children"].([]any); ok {
		for _, child := range children {
			if found := findEmptyView(child); found != nil {
				return found
			}
		}
	}
	return nil
}

func hasRealRows(rows []RowItem) bool {
	for _, row := range rows {
		if !row.Header {
			return true
		}
	}
	return false
}

func mapEmptyView(emptyView map[string]any, fallbackActions []Action, extDir string, rows *[]RowItem) {
	if emptyView == nil || hasRealRows(*rows) {
		return
	}
	item := RowItem{FormField: -1}
	if v, ok := nodeProp(emptyView, "title"); ok {
		item.Title = nodeText(v)
	}
	if v, ok := nodeProp(emptyView, "description"); ok {
		item.Subtitle = nodeText(v)
	}
	icon, iconOK := nodeProp(emptyView, "icon")
	mapIcon(icon, iconOK, extDir, &item)
	if v, ok := nodeProp(emptyView, "actions"); ok {
		collectActions(v, &item.Actions)
	}
	if len(item.Actions) == 0 {
		item.Actions = fallbackActions
	}
	if item.Title != "" || item.Subtitle != "" {
		*rows = append(*rows, item)
	}
}

func mapListChild(node any, listActions []Action, out *[]RowItem, extDir string) {
	m, ok := node.(map[string]any)
	if !ok {
		return
	}
	t, _ := m["type"].(string)
	switch t {
	case "List.Section":
		title := ""
		if v, ok := nodeProp(m, "title"); ok {
			title = nodeText(v)
		}
		if title != "" {
			*out = append(*out, RowItem{Header: true, Title: title, FormField: -1})
		}
		if children, ok := m["children"].([]any); ok {
			for _, child := range children {
				mapListChild(child, listActions, out, extDir)
			}
		}
	case "List.Item":
		mapListItem(m, listActions, extDir, out)
	case "__fragment":
		if children, ok := m["children"].([]any); ok {
			for _, child := range children {
				mapListChild(child, listActions, out, extDir)
			}
		}
	}
}

func mapMetadataNode(node any, out *[]MetadataItem) {
	switch x := node.(type) {
	case []any:
		for _, entry := range x {
			mapMetadataNode(entry, out)
		}
		return
	case map[string]any:
		t, _ := x["type"].(string)
		switch t {
		case "Detail.Metadata.Separator":
			*out = append(*out, MetadataItem{Separator: true})
			return
		case "Detail.Metadata.Label", "Detail.Metadata.Link":
			item := MetadataItem{}
			if v, ok := nodeProp(x, "title"); ok {
				item.Title = nodeText(v)
			}
			if v, ok := nodeProp(x, "text"); ok {
				item.Value = nodeText(v)
			}
			if item.Value == "" {
				if v, ok := nodeProp(x, "value"); ok {
					item.Value = nodeText(v)
				}
			}
			if t == "Detail.Metadata.Link" {
				if v, ok := nodeProp(x, "target"); ok {
					item.Link = nodeText(v)
				}
			}
			*out = append(*out, item)
			return
		case "Detail.Metadata.TagList.Tag":
			item := MetadataItem{Title: "Tag"}
			if v, ok := nodeProp(x, "value"); ok {
				item.Value = nodeText(v)
			}
			if item.Value == "" {
				if v, ok := nodeProp(x, "text"); ok {
					item.Value = nodeText(v)
				}
			}
			if item.Value == "" {
				if v, ok := nodeProp(x, "title"); ok {
					item.Value = nodeText(v)
				}
			}
			*out = append(*out, item)
			return
		}
		if children, ok := x["children"].([]any); ok {
			for _, child := range children {
				mapMetadataNode(child, out)
			}
		}
	}
}

// MapTree maps a serialized render tree to a RenderView.
func MapTree(tree any, extensionDir string) RenderView {
	view := RenderView{Columns: 5, AspectRatio: 1.0, Fit: GridContain, Inset: GridInsetZero}
	treeMap, ok := tree.(map[string]any)
	if !ok {
		return view
	}
	children, ok := treeMap["children"].([]any)
	if !ok {
		return view
	}
	var active map[string]any
	for _, entry := range children {
		screen, ok := entry.(map[string]any)
		if !ok {
			continue
		}
		if t, _ := screen["type"].(string); t != "__screen" {
			continue
		}
		active = screen
		if props, ok := screen["props"].(map[string]any); ok {
			if b, ok := props["active"].(bool); ok && b {
				break
			}
		}
	}
	if active == nil {
		return view
	}
	screenChildren, ok := active["children"].([]any)
	if !ok {
		return view
	}
	var root map[string]any
	for _, entry := range screenChildren {
		node, ok := entry.(map[string]any)
		if !ok {
			continue
		}
		t, _ := node["type"].(string)
		if t != "" && t != "#text" {
			root = node
			break
		}
	}
	if root == nil {
		return view
	}
	rootType, _ := root["type"].(string)
	if rootType == "" {
		return view
	}
	view.Valid = true
	if screenProps, ok := active["props"].(map[string]any); ok {
		if b, ok := screenProps["canGoBack"].(bool); ok && b {
			view.CanGoBack = true
		}
	}
	var rootProps map[string]any
	if props, ok := root["props"].(map[string]any); ok {
		rootProps = props
	}
	switch rootType {
	case "List":
		if rootProps != nil {
			if b, ok := rootProps["filtering"].(bool); ok && !b {
				view.Searchable = true
			}
			search, hasSearch := rootProps["onSearchTextChange"]
			if hasSearch {
				view.SearchHandler = handlerID(search, true)
			}
			if view.SearchHandler != "" {
				view.Searchable = true
			} else if _, ok := search.(string); ok {
				view.Searchable = true
			}
			if actions, ok := rootProps["actions"]; ok {
				collectActions(actions, &view.ListActions)
			}
		}
		if listChildren, ok := root["children"].([]any); ok {
			for _, child := range listChildren {
				mapListChild(child, view.ListActions, &view.Rows, extensionDir)
			}
		}
		mapEmptyView(findEmptyView(root), view.ListActions, extensionDir, &view.Rows)
		return view
	case "Grid":
		view.Kind = ViewGrid
		if rootProps != nil {
			if columns, ok := rootProps["columns"].(json.Number); ok {
				if f, err := strconv.ParseFloat(string(columns), 64); err == nil {
					if value := int(f); value > 0 {
						view.Columns = value
					}
				}
			}
			view.AspectRatio = ParseAspectRatio(StringField(rootProps, "aspectRatio"))
			if StringField(rootProps, "fit") == "fill" {
				view.Fit = GridFill
			}
			view.Inset = ParseGridInset(StringField(rootProps, "inset"))
			if b, ok := rootProps["filtering"].(bool); ok && !b {
				view.Searchable = true
			}
			search, hasSearch := rootProps["onSearchTextChange"]
			if hasSearch {
				view.SearchHandler = handlerID(search, true)
			}
			if view.SearchHandler != "" {
				view.Searchable = true
			} else if _, ok := search.(string); ok {
				view.Searchable = true
			}
			if actions, ok := rootProps["actions"]; ok {
				collectActions(actions, &view.ListActions)
			}
		}
		if gridChildren, ok := root["children"].([]any); ok {
			for _, child := range gridChildren {
				mapGridChild(child, view.ListActions, &view.Rows, extensionDir)
			}
		}
		mapEmptyView(findEmptyView(root), view.ListActions, extensionDir, &view.Rows)
		return view
	case "Form":
		view.Kind = ViewForm
		if rootProps != nil {
			if actions, ok := rootProps["actions"]; ok {
				collectActions(actions, &view.FormActions)
			}
		}
		addField := func(node map[string]any, kindName string) {
			field := FormField{Type: kindName}
			if v, ok := nodeProp(node, "id"); ok {
				field.ID = nodeText(v)
			}
			if v, ok := nodeProp(node, "title"); ok {
				field.Title = nodeText(v)
			}
			if field.Title == "" {
				if v, ok := nodeProp(node, "label"); ok {
					field.Title = nodeText(v)
				}
			}
			if field.ID == "" {
				field.ID = field.Title
			}
			if field.Title == "" {
				field.Title = field.ID
			}
			if v, ok := nodeProp(node, "placeholder"); ok {
				field.Placeholder = nodeText(v)
			}
			if v, ok := nodeProp(node, "error"); ok {
				field.Error = nodeText(v)
			}
			if v, ok := nodeProp(node, "onChange"); ok {
				field.Handler = handlerID(v, true)
			}
			value, hasValue := nodeProp(node, "value")
			defaultValue, hasDefault := nodeProp(node, "defaultValue")
			if kindName == "checkbox" {
				on := false
				if hasValue {
					if b, ok := value.(bool); ok {
						on = b
					} else if s, ok := value.(string); ok {
						on = s == "true"
					} else if hasDefault {
						if b, ok := defaultValue.(bool); ok {
							on = b
						}
					}
				} else if hasDefault {
					if b, ok := defaultValue.(bool); ok {
						on = b
					}
				}
				if on {
					field.Value = "true"
				} else {
					field.Value = "false"
				}
			} else {
				if hasValue {
					field.Value = nodeText(value)
				} else if hasDefault {
					field.Value = nodeText(defaultValue)
				}
			}
			if kindName == "dropdown" {
				if children, ok := node["children"].([]any); ok {
					for _, entry := range children {
						child, ok := entry.(map[string]any)
						if !ok {
							continue
						}
						ct, _ := child["type"].(string)
						if ct != "Form.Dropdown.Item" {
							continue
						}
						var option FormOption
						if v, ok := nodeProp(child, "title"); ok {
							option.Title = nodeText(v)
						}
						if v, ok := nodeProp(child, "value"); ok {
							option.Value = nodeText(v)
						}
						if option.Value == "" {
							option.Value = option.Title
						}
						if option.Title == "" {
							option.Title = option.Value
						}
						field.Options = append(field.Options, option)
					}
				}
				if field.Value == "" && len(field.Options) > 0 {
					field.Value = field.Options[0].Value
				}
			}
			view.Fields = append(view.Fields, field)
		}
		var walkForm func(node any)
		walkForm = func(node any) {
			switch x := node.(type) {
			case []any:
				for _, entry := range x {
					walkForm(entry)
				}
				return
			case map[string]any:
				t, _ := x["type"].(string)
				switch t {
				case "Form.TextField":
					addField(x, "textfield")
				case "Form.TextArea":
					addField(x, "textarea")
				case "Form.Checkbox":
					addField(x, "checkbox")
				case "Form.Dropdown":
					addField(x, "dropdown")
				case "Form.Separator":
					return
				}
				if children, ok := x["children"].([]any); ok {
					if t != "Form.Dropdown" {
						for _, child := range children {
							walkForm(child)
						}
					}
				}
			}
		}
		if formChildren, ok := root["children"].([]any); ok {
			for _, child := range formChildren {
				walkForm(child)
			}
		}
		for i, field := range view.Fields {
			row := RowItem{Title: field.Title, FormField: i, Actions: view.FormActions}
			switch field.Type {
			case "checkbox":
				if field.Value == "true" {
					row.Subtitle = "[x]"
				} else {
					row.Subtitle = "[ ]"
				}
			case "dropdown":
				for _, option := range field.Options {
					if option.Value == field.Value {
						row.Subtitle = option.Title
						break
					}
				}
				if row.Subtitle == "" {
					row.Subtitle = field.Value
				}
			default:
				row.Subtitle = field.Value
			}
			if field.Error != "" {
				row.Detail = field.Error
			}
			view.Rows = append(view.Rows, row)
		}
		for _, action := range view.FormActions {
			view.Rows = append(view.Rows, RowItem{Title: action.Title, Detail: "Action", Actions: []Action{action}, FormField: -1})
		}
		return view
	case "Detail":
		view.Kind = ViewDetail
		if rootProps != nil {
			if actions, ok := rootProps["actions"]; ok {
				collectActions(actions, &view.DetailActions)
			}
			if metadata, ok := rootProps["metadata"]; ok {
				mapMetadataNode(metadata, &view.Metadata)
			}
			if md, ok := rootProps["markdown"].(string); ok {
				view.Markdown = ParseMarkdown(md)
			}
		}
		if detailChildren, ok := root["children"].([]any); ok {
			for _, child := range detailChildren {
				collectActions(child, &view.DetailActions)
			}
		}
		if len(view.Metadata) > 0 {
			anyItem := false
			for _, entry := range view.Metadata {
				if !entry.Separator {
					anyItem = true
				}
			}
			if anyItem {
				view.Rows = append(view.Rows, RowItem{Header: true, Title: "Details", FormField: -1})
			}
			for _, entry := range view.Metadata {
				if entry.Separator {
					continue
				}
				view.Rows = append(view.Rows, RowItem{
					Title: entry.Title, Subtitle: entry.Value, LinkURL: entry.Link,
					Actions: view.DetailActions, FormField: -1,
				})
			}
		}
		for _, line := range view.Markdown {
			row := RowItem{Title: line.Text, Runs: line.Runs, MDStyle: line.Style, Actions: view.DetailActions, FormField: -1}
			for _, run := range line.Runs {
				if run.URL != "" {
					row.LinkURL = run.URL
					break
				}
			}
			view.Rows = append(view.Rows, row)
		}
		return view
	}
	return view
}

// NormalizeNewlines turns CRLF and lone CR into LF.
func NormalizeNewlines(text string) string {
	if !strings.ContainsRune(text, '\r') {
		return text
	}
	var b strings.Builder
	b.Grow(len(text))
	for i := 0; i < len(text); i++ {
		if text[i] != '\r' {
			b.WriteByte(text[i])
			continue
		}
		if i+1 < len(text) && text[i+1] == '\n' {
			i++
		}
		b.WriteByte('\n')
	}
	return b.String()
}

func itemMatches(item RowItem, queryLower string) bool {
	if queryLower == "" {
		return true
	}
	haystack := strings.ToLower(item.Title + " " + item.Subtitle + " " + item.Detail)
	for _, keyword := range item.Keywords {
		haystack += " " + strings.ToLower(keyword)
	}
	return strings.Contains(haystack, queryLower)
}

// FilteredRows keeps section headers only when one of their items matched.
func FilteredRows(view RenderView, query string) []int {
	var out []int
	if view.Searchable || view.Kind == ViewDetail || view.Kind == ViewForm {
		for i := range view.Rows {
			out = append(out, i)
		}
		return out
	}
	if query == "" {
		for i := range view.Rows {
			out = append(out, i)
		}
		return out
	}
	lower := strings.ToLower(query)
	pendingHeader := -1
	for i, item := range view.Rows {
		if item.Header {
			pendingHeader = i
			continue
		}
		if !itemMatches(item, lower) {
			continue
		}
		if pendingHeader >= 0 {
			out = append(out, pendingHeader)
			pendingHeader = -1
		}
		out = append(out, i)
	}
	return out
}

func PrimaryAction(actions []Action) *Action {
	for i := range actions {
		if actions[i].AutoFocus {
			return &actions[i]
		}
	}
	if len(actions) == 0 {
		return nil
	}
	return &actions[0]
}
