package main

import (
	"math"
	"os"
	"path/filepath"
	"reflect"
	"testing"

	"github.com/SergioJuniorCE/nanocast/internal/ext"
)

const kManifest = `{
  "name": "demo-ext",
  "title": "Demo Extension",
  "platforms": ["macOS"],
  "commands": [
    {
      "name": "pick",
      "title": "Demo Pick",
      "mode": "view",
      "description": "Pick something",
      "keywords": ["demo", "pick"]
    },
    {
      "name": "run",
      "title": "Demo Run",
      "mode": "no-view",
      "disabledByDefault": true
    }
  ],
  "preferences": [
    { "name": "greeting", "type": "textfield", "default": "Hello" },
    { "name": "loud", "type": "checkbox", "default": true },
    { "name": "platformName", "type": "textfield", "default": { "windows": "Windows", "macOS": "Mac" } },
    { "name": "empty" }
  ]
}`

const kTree = `{
  "children": [
    {
      "id": 0,
      "type": "__screen",
      "props": { "active": true },
      "children": [
        {
          "id": 1,
          "type": "List",
          "props": {
            "filtering": false,
            "onSearchTextChange": { "$fn": "1:onSearchTextChange" },
            "actions": {
              "id": 2,
              "type": "ActionPanel",
              "props": {},
              "children": [
                { "id": 3, "type": "Action", "props": { "title": "List Copy", "onAction": { "$fn": "3:onAction" } }, "children": [] }
              ]
            }
          },
          "children": [
            {
              "id": 4,
              "type": "List.Section",
              "props": { "title": "First" },
              "children": [
                {
                  "id": 5,
                  "type": "List.Item",
                  "props": {
                    "title": "Alpha",
                    "subtitle": "One",
                    "icon": "A",
                    "accessories": [{ "text": "1" }, { "text": "tag" }],
                    "actions": {
                      "id": 6,
                      "type": "ActionPanel",
                      "props": {},
                      "children": [
                        { "id": 7, "type": "Action", "props": { "title": "Copy", "onAction": { "$fn": "7:onAction" } }, "children": [] },
                        { "id": 8, "type": "Action", "props": { "title": "Auto", "autoFocus": true, "onAction": { "$fn": "8:onAction" } }, "children": [] }
                      ]
                    }
                  },
                  "children": []
                },
                { "id": 9, "type": "List.Item", "props": { "title": "Beta", "subtitle": "Two" }, "children": [] }
              ]
            },
            {
              "id": 10,
              "type": "List.Section",
              "props": { "title": "Second" },
              "children": [
                { "id": 11, "type": "List.Item", "props": { "title": "Gamma", "keywords": ["hidden"] }, "children": [] }
              ]
            }
          ]
        }
      ]
    }
  ]
}`

const kFilterTree = `{
  "children": [
    {
      "id": 0,
      "type": "__screen",
      "props": { "active": true },
      "children": [
        {
          "id": 1,
          "type": "List",
          "props": {
            "actions": {
              "id": 2,
              "type": "ActionPanel",
              "props": {},
              "children": [
                { "id": 3, "type": "Action", "props": { "title": "Fallback", "onAction": { "$fn": "3:onAction" } }, "children": [] }
              ]
            }
          },
          "children": [
            {
              "id": 4,
              "type": "List.Section",
              "props": { "title": "First" },
              "children": [
                { "id": 5, "type": "List.Item", "props": { "title": "Alpha", "subtitle": "One" }, "children": [] },
                { "id": 6, "type": "List.Item", "props": { "title": "Beta", "subtitle": "Two" }, "children": [] }
              ]
            },
            {
              "id": 7,
              "type": "List.Section",
              "props": { "title": "Second" },
              "children": [
                { "id": 8, "type": "List.Item", "props": { "title": "Gamma", "keywords": ["hidden"] }, "children": [] }
              ]
            }
          ]
        }
      ]
    }
  ]
}`

func parseTree(t *testing.T, text string) any {
	t.Helper()
	v, ok := ext.ParseJSON([]byte(text))
	if !ok {
		t.Fatal("parseTree: invalid JSON")
	}
	return v
}

func viewTitles(view ext.RenderView, indices []int) []string {
	var out []string
	for _, i := range indices {
		if view.Rows[i].Header {
			out = append(out, "#"+view.Rows[i].Title)
		} else {
			out = append(out, view.Rows[i].Title)
		}
	}
	return out
}

func TestExtensionManifestAndProtocol(t *testing.T) {
	manifest, ok := ext.ParseManifest([]byte(kManifest), `C:\ext\demo`)
	if !ok {
		t.Fatal("manifest parse failed")
	}
	if manifest.Name != "demo-ext" || manifest.Title != "Demo Extension" {
		t.Fatalf("manifest = %+v", manifest)
	}
	if len(manifest.Commands) != 2 {
		t.Fatalf("commands = %d", len(manifest.Commands))
	}
	pick := manifest.Commands[0]
	if pick.Name != "Demo Pick" || pick.ID != "nanocast:ext/demo-ext/pick" || pick.Mode != "view" {
		t.Errorf("pick = %+v", pick)
	}
	if pick.EntryFile != filepath.Join(`C:\ext\demo`, "dist", "pick.js") {
		t.Errorf("entryFile = %q", pick.EntryFile)
	}
	if !reflect.DeepEqual(pick.Keywords, []string{"demo", "pick"}) {
		t.Errorf("keywords = %v", pick.Keywords)
	}
	run := manifest.Commands[1]
	if run.Mode != "no-view" || !run.DisabledByDefault || run.ID != "nanocast:ext/demo-ext/run" {
		t.Errorf("run = %+v", run)
	}
	if len(manifest.Preferences) != 4 {
		t.Fatalf("preferences = %d", len(manifest.Preferences))
	}
	if got := ext.Stringify(ext.EffectivePreferenceDefault(manifest.Preferences[0])); got != `"Hello"` {
		t.Errorf("default greeting = %s", got)
	}
	if got := ext.Stringify(ext.EffectivePreferenceDefault(manifest.Preferences[1])); got != "true" {
		t.Errorf("default loud = %s", got)
	}
	if got := ext.Stringify(ext.EffectivePreferenceDefault(manifest.Preferences[2])); got != `"Windows"` {
		t.Errorf("default platformName = %s", got)
	}
	if got := ext.Stringify(ext.EffectivePreferenceDefault(manifest.Preferences[3])); got != `""` {
		t.Errorf("default empty = %s", got)
	}

	for _, bad := range []string{
		`{}`,
		`{"name":"x","commands":[]}`,
		`{"name":"x","commands":[{"name":"only"}]}`,
	} {
		if _, ok := ext.ParseManifest([]byte(bad), `C:\ext`); ok {
			t.Errorf("malformed manifest accepted: %s", bad)
		}
	}

	if got := ext.Quote("a\"b\\c\n"); got != `"a\"b\\c\n"` {
		t.Errorf("quote = %s", got)
	}
	if got := ext.Quote("a\x01"); got != `"a\u0001"` {
		t.Errorf("quote control = %s", got)
	}
	if got := ext.RequestSearch("hé"); got != `{"type":"search","text":"hé"}` {
		t.Errorf("requestSearch = %s", got)
	}
	if got := ext.RequestAction("3:onAction"); got != `{"type":"action","handler":"3:onAction","args":[]}` {
		t.Errorf("requestAction = %s", got)
	}
	if got := ext.RequestActionArgs("3:onAction", `["x"]`); got != `{"type":"action","handler":"3:onAction","args":["x"]}` {
		t.Errorf("requestActionArgs = %s", got)
	}
	if ext.RequestBack() != `{"type":"back"}` || ext.RequestStop() != `{"type":"stop"}` {
		t.Error("back/stop request mismatch")
	}

	event, ok := ext.ParseEvent(`{"type":"toast","style":"FAILURE","title":"Bad","message":"Nope"}`)
	if !ok || event.Type != ext.EventToast || event.Style != "FAILURE" || event.Title != "Bad" || event.Message != "Nope" {
		t.Errorf("toast event = %+v ok=%v", event, ok)
	}
	event, ok = ext.ParseEvent(`{"type":"clipboard","action":"copy","text":"hi"}`)
	if !ok || event.Type != ext.EventClipboardCopy || event.Text != "hi" {
		t.Errorf("copy event = %+v", event)
	}
	event, ok = ext.ParseEvent(`{"type":"clipboard","action":"paste","text":"bye"}`)
	if !ok || event.Type != ext.EventClipboardPaste || event.Text != "bye" {
		t.Errorf("paste event = %+v", event)
	}
	event, ok = ext.ParseEvent(`{"type":"open","url":"https://example.test/"}`)
	if !ok || event.Type != ext.EventOpen || event.URL != "https://example.test/" {
		t.Errorf("open event = %+v", event)
	}
	if event, ok = ext.ParseEvent(`{"type":"close"}`); !ok || event.Type != ext.EventClose {
		t.Error("close event")
	}
	if event, ok = ext.ParseEvent(`{"type":"done"}`); !ok || event.Type != ext.EventDone {
		t.Error("done event")
	}
	event, ok = ext.ParseEvent(`{"type":"error","message":"boom"}`)
	if !ok || event.Type != ext.EventError || event.Message != "boom" {
		t.Errorf("error event = %+v", event)
	}
	event, ok = ext.ParseEvent(`{"type":"log","level":"warn","message":"careful"}`)
	if !ok || event.Type != ext.EventLog || event.Message != "careful" {
		t.Errorf("log event = %+v", event)
	}
	if _, ok := ext.ParseEvent("not json"); ok {
		t.Error("parsed invalid line")
	}
	if _, ok := ext.ParseEvent(`{"type":"render"}`); ok {
		t.Error("parsed render without tree")
	}
}

func TestExtensionTreeMapping(t *testing.T) {
	tree := parseTree(t, kTree)
	view := ext.MapTree(tree, "")
	if !view.Valid || !view.Searchable {
		t.Fatalf("view = %+v", view)
	}
	if view.SearchHandler != "1:onSearchTextChange" {
		t.Errorf("searchHandler = %q", view.SearchHandler)
	}
	if len(view.ListActions) != 1 || view.ListActions[0].Title != "List Copy" {
		t.Errorf("listActions = %+v", view.ListActions)
	}
	if len(view.Rows) != 5 {
		t.Fatalf("rows = %d: %+v", len(view.Rows), view.Rows)
	}
	row := view.Rows[0]
	if !row.Header || row.Title != "First" {
		t.Errorf("row0 = %+v", row)
	}
	alpha := view.Rows[1]
	if alpha.Header || alpha.Title != "Alpha" || alpha.Subtitle != "One" || alpha.IconText != "A" || alpha.Detail != "1  tag" {
		t.Errorf("alpha = %+v", alpha)
	}
	if len(alpha.Actions) != 2 || alpha.Actions[0].Title != "Copy" || alpha.Actions[0].Handler != "7:onAction" ||
		alpha.Actions[1].Title != "Auto" || alpha.Actions[1].Handler != "8:onAction" {
		t.Errorf("alpha actions = %+v", alpha.Actions)
	}
	if ext.PrimaryAction(alpha.Actions) != &alpha.Actions[1] {
		t.Errorf("primary action = %+v", ext.PrimaryAction(alpha.Actions))
	}
	if beta := view.Rows[2]; beta.Title != "Beta" || len(beta.Actions) != 1 || beta.Actions[0].Handler != "3:onAction" {
		t.Errorf("beta = %+v", beta)
	}
	if second := view.Rows[3]; !second.Header || second.Title != "Second" {
		t.Errorf("second = %+v", second)
	}
	if gamma := view.Rows[4]; gamma.Title != "Gamma" {
		t.Errorf("gamma = %+v", gamma)
	}
	if got := ext.FilteredRows(view, "zzz"); len(got) != 5 {
		t.Errorf("searchable rows = %d", len(got))
	}

	filterView := ext.MapTree(parseTree(t, kFilterTree), "")
	if !filterView.Valid || filterView.Searchable {
		t.Fatalf("filterView = %+v", filterView)
	}
	if got := len(ext.FilteredRows(filterView, "")); got != 5 {
		t.Errorf("empty filter = %d", got)
	}
	cases := []struct {
		query string
		want  []string
	}{
		{"alpha", []string{"#First", "Alpha"}},
		{"TWO", []string{"#First", "Beta"}},
		{"hidden", []string{"#Second", "Gamma"}},
		{"missing", nil},
	}
	for _, c := range cases {
		got := viewTitles(filterView, ext.FilteredRows(filterView, c.query))
		if !reflect.DeepEqual(got, c.want) {
			t.Errorf("filter %q = %v, want %v", c.query, got, c.want)
		}
	}
	if len(filterView.Rows[1].Actions) != 1 || filterView.Rows[1].Actions[0].Title != "Fallback" {
		t.Errorf("fallback actions = %+v", filterView.Rows[1].Actions)
	}
	if ext.PrimaryAction(filterView.Rows[1].Actions) != &filterView.Rows[1].Actions[0] {
		t.Error("fallback primary action")
	}
	if ext.PrimaryAction(nil) != nil {
		t.Error("primary action of none")
	}

	markdown := ext.ParseMarkdown("# Head\n\nA **bold** and `code` and [site](https://example.test/)\n- point\n```\nx = 1;\n```")
	if len(markdown) != 4 {
		t.Fatalf("markdown lines = %d: %+v", len(markdown), markdown)
	}
	if markdown[0].Style != ext.MarkdownHeading1 || markdown[0].Text != "Head" {
		t.Errorf("md0 = %+v", markdown[0])
	}
	if markdown[1].Style != ext.MarkdownParagraph || markdown[1].Text != "A bold and code and site" {
		t.Errorf("md1 = %+v", markdown[1])
	}
	boldRun, codeRun, linkRun := false, false, false
	for _, r := range markdown[1].Runs {
		if r.Text == "bold" && r.Bold {
			boldRun = true
		}
		if r.Text == "code" && r.Code {
			codeRun = true
		}
		if r.Text == "site" && r.URL == "https://example.test/" {
			linkRun = true
		}
	}
	if !boldRun || !codeRun || !linkRun {
		t.Errorf("md1 runs = %+v", markdown[1].Runs)
	}
	if markdown[2].Style != ext.MarkdownBullet || markdown[2].Text != "\u2022 point" {
		t.Errorf("md2 = %+v", markdown[2])
	}
	if markdown[3].Style != ext.MarkdownCode || markdown[3].Text != "x = 1;" {
		t.Errorf("md3 = %+v", markdown[3])
	}
}

func TestExtensionGridAspectAndMisc(t *testing.T) {
	tree := func(body string) any {
		return parseTree(t, `{"children":[{"type":"__screen","props":{"active":true},"children":[`+body+`]}]}`)
	}
	gridDefault := ext.MapTree(tree(`{"type":"Grid","props":{},"children":[]}`), "")
	if !gridDefault.Valid || gridDefault.Kind != ext.ViewGrid || gridDefault.Columns != 5 {
		t.Fatalf("gridDefault = %+v", gridDefault)
	}
	if gridDefault.AspectRatio != 1.0 || gridDefault.Fit != ext.GridContain || gridDefault.Inset != ext.GridInsetZero {
		t.Errorf("grid defaults = %+v", gridDefault)
	}
	if got := ext.MapTree(tree(`{"type":"Grid","props":{"columns":2},"children":[]}`), ""); got.Columns != 2 {
		t.Errorf("columns = %d", got.Columns)
	}
	if got := ext.MapTree(tree(`{"type":"Grid","props":{"columns":0},"children":[]}`), ""); got.Columns != 5 {
		t.Errorf("columns zero = %d", got.Columns)
	}
	gridLayout := ext.MapTree(tree(`{"type":"Grid","props":{"columns":4,"aspectRatio":"16/9","fit":"fill","inset":"lg"},"children":[{"type":"Grid.Item","props":{"title":"Wide","aspectRatio":"9/16","fit":"contain","inset":"sm"}}]}`), "")
	if gridLayout.Kind != ext.ViewGrid || gridLayout.Columns != 4 || gridLayout.Fit != ext.GridFill || gridLayout.Inset != ext.GridInsetLarge {
		t.Errorf("gridLayout = %+v", gridLayout)
	}
	if math.Abs(gridLayout.AspectRatio-16.0/9.0) > 1e-9 {
		t.Errorf("aspect = %v", gridLayout.AspectRatio)
	}
	if len(gridLayout.Rows) != 1 || gridLayout.Rows[0].Title != "Wide" {
		t.Errorf("grid rows = %+v", gridLayout.Rows)
	}

	ratioCases := map[string]float64{
		"1": 1, "4/3": 4.0 / 3.0, "3/2": 1.5, "2/3": 2.0 / 3.0, "3/4": 0.75, "9/16": 9.0 / 16.0,
		"2": 2.0, "0": 1.0, "-3/2": 1.0, "16/0": 1.0, "wide": 1.0, "": 1.0, "16/x": 16.0,
	}
	for input, want := range ratioCases {
		if got := ext.ParseAspectRatio(input); math.Abs(got-want) > 1e-9 {
			t.Errorf("ParseAspectRatio(%q) = %v, want %v", input, got, want)
		}
	}
	if ext.ParseGridInset("zero") != ext.GridInsetZero || ext.ParseGridInset("sm") != ext.GridInsetSmall ||
		ext.ParseGridInset("md") != ext.GridInsetMedium || ext.ParseGridInset("lg") != ext.GridInsetLarge ||
		ext.ParseGridInset("none") != ext.GridInsetZero || ext.ParseGridInset("huge") != ext.GridInsetZero {
		t.Error("parseGridInset")
	}
	gridNumeric := ext.MapTree(tree(`{"type":"Grid","props":{"aspectRatio":2,"fit":"contain","inset":"md"},"children":[]}`), "")
	if gridNumeric.AspectRatio != 1.0 || gridNumeric.Fit != ext.GridContain || gridNumeric.Inset != ext.GridInsetMedium {
		t.Errorf("numeric aspect grid = %+v", gridNumeric)
	}

	if got := ext.NormalizeNewlines("a\r\nb\rc\nd"); got != "a\nb\nc\nd" {
		t.Errorf("normalize = %q", got)
	}
	if got := ext.NormalizeNewlines("line one\r\n\r\nline three"); got != "line one\n\nline three" {
		t.Errorf("normalize2 = %q", got)
	}
	if got := ext.NormalizeNewlines(""); got != "" {
		t.Errorf("normalize empty = %q", got)
	}

	emptyTree := parseTree(t, `{"children":[{"type":"__screen","props":{"active":true},"children":[{"type":"List","props":{},"children":[
      {"type":"List.EmptyView","props":{"title":"Nothing here","description":"Try again","actions":{
        "id":3,"type":"ActionPanel","props":{},"children":[
          {"id":4,"type":"Action","props":{"title":"Reset","onAction":{"$fn":"4:onAction"}},"children":[]}
        ]
      }},"children":[]}
    ]}]}]}`)
	emptyView := ext.MapTree(emptyTree, "")
	if !emptyView.Valid || len(emptyView.Rows) != 1 {
		t.Fatalf("emptyView rows = %+v", emptyView.Rows)
	}
	if emptyView.Rows[0].Title != "Nothing here" || emptyView.Rows[0].Subtitle != "Try again" {
		t.Errorf("empty row = %+v", emptyView.Rows[0])
	}
	if len(emptyView.Rows[0].Actions) != 1 || emptyView.Rows[0].Actions[0].Title != "Reset" ||
		emptyView.Rows[0].Actions[0].Handler != "4:onAction" {
		t.Errorf("empty actions = %+v", emptyView.Rows[0].Actions)
	}
	filledTree := parseTree(t, `{"children":[{"type":"__screen","props":{"active":true},"children":[{"type":"List","props":{},"children":[
      {"type":"List.Item","props":{"title":"Real item"},"children":[]},
      {"type":"List.EmptyView","props":{"title":"Nothing here"},"children":[]}
    ]}]}]}`)
	filledView := ext.MapTree(filledTree, "")
	if len(filledView.Rows) != 1 || filledView.Rows[0].Title != "Real item" {
		t.Errorf("filled rows = %+v", filledView.Rows)
	}

	iconTree := parseTree(t, `{"children":[{"type":"__screen","props":{"active":true},"children":[{"type":"List","props":{},"children":[
      {"type":"List.Item","props":{"title":"Emoji","icon":"😀"},"children":[]},
      {"type":"List.Item","props":{"title":"Remote","icon":"https://example.test/a.jpg"},"children":[]},
      {"type":"List.Item","props":{"title":"Data","icon":{"source":"data:image/svg+xml,<svg/>"}},"children":[]}
    ]}]}]}`)
	iconView := ext.MapTree(iconTree, `C:\ext`)
	if len(iconView.Rows) != 3 {
		t.Fatalf("icon rows = %d", len(iconView.Rows))
	}
	if iconView.Rows[0].IconText != "😀" {
		t.Errorf("emoji icon = %q", iconView.Rows[0].IconText)
	}
	if iconView.Rows[1].IconText != "" || iconView.Rows[1].IconPath != "" {
		t.Errorf("remote icon = %+v", iconView.Rows[1])
	}
	if iconView.Rows[2].IconText != "" || iconView.Rows[2].IconPath != "" {
		t.Errorf("data icon = %+v", iconView.Rows[2])
	}

	if got := ext.SupportDirFor(`C:\data`, "a/b:c"); got != filepath.Join(`C:\data`, "a_b_c") {
		t.Errorf("supportDir = %q", got)
	}
	if got := ext.SanitizeName(".."); got != "extension" {
		t.Errorf("sanitize = %q", got)
	}

	// Extensions stay off unless settings.ini explicitly enables them.
	dir := t.TempDir()
	settings := filepath.Join(dir, "settings.ini")
	if ext.ExtensionsEnabled(settings) {
		t.Error("enabled without settings.ini")
	}
	if err := writeFileText(settings, "[Extensions]\nenabled=0\n"); err != nil {
		t.Fatal(err)
	}
	if ext.ExtensionsEnabled(settings) {
		t.Error("enabled with enabled=0")
	}
	if err := writeFileText(settings, "[Extensions]\nenabled=1\n"); err != nil {
		t.Fatal(err)
	}
	if !ext.ExtensionsEnabled(settings) {
		t.Error("disabled with enabled=1")
	}
	if err := writeFileText(settings, "[extensions]\nENABLED = true\n"); err != nil {
		t.Fatal(err)
	}
	if !ext.ExtensionsEnabled(settings) {
		t.Error("disabled with true")
	}
}

func writeFileText(path, text string) error {
	return os.WriteFile(path, []byte(text), 0o644)
}
