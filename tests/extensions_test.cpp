#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
#include "../src/extensions.h"

using namespace extensions;

static const char* kManifest = R"JSON({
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
})JSON";

static const char* kTree = R"JSON({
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
})JSON";

static const char* kFilterTree = R"JSON({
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
})JSON";

static raycastimport::Json parseTree(const char* text) {
    raycastimport::Json tree;
    assert(raycastimport::parseJson((const BYTE*)text, strlen(text), tree));
    return tree;
}

static std::vector<std::wstring> titles(const RenderView& view, const std::vector<int>& indices) {
    std::vector<std::wstring> out;
    for (int i : indices) out.push_back(view.rows[(size_t)i].header ? L"#" + view.rows[(size_t)i].title
                                                                 : view.rows[(size_t)i].title);
    return out;
}

int main() {
    // Manifest parsing: ids, defaults, keywords and palette names.
    auto manifest = parseManifest(kManifest, L"C:\\ext\\demo");
    assert(manifest);
    assert(manifest->name == L"demo-ext");
    assert(manifest->title == L"Demo Extension");
    assert(manifest->commands.size() == 2);
    const Command& pick = manifest->commands[0];
    assert(pick.name == L"Demo Pick");
    assert(pick.id == L"tinycast:ext/demo-ext/pick");
    assert(pick.mode == L"view");
    assert(pick.entryFile == L"C:\\ext\\demo\\dist\\pick.js");
    assert(pick.keywords.size() == 2 && pick.keywords[0] == L"demo" && pick.keywords[1] == L"pick");
    const Command& run = manifest->commands[1];
    assert(run.mode == L"no-view" && run.disabledByDefault && run.id == L"tinycast:ext/demo-ext/run");
    assert(manifest->preferences.size() == 4);
    assert(jsonStringify(*effectivePreferenceDefault(manifest->preferences[0])) == "\"Hello\"");
    assert(jsonStringify(*effectivePreferenceDefault(manifest->preferences[1])) == "true");
    assert(jsonStringify(*effectivePreferenceDefault(manifest->preferences[2])) == "\"Windows\"");
    assert(jsonStringify(*effectivePreferenceDefault(manifest->preferences[3])) == "\"\"");

    // A malformed or command-less manifest is ignored.
    assert(!parseManifest("{}", L"C:\\ext"));
    assert(!parseManifest(R"({"name":"x","commands":[]})", L"C:\\ext"));
    assert(!parseManifest(R"({"name":"x","commands":[{"name":"only"}]})", L"C:\\ext"));

    // JSON quoting and protocol lines.
    assert(jsonQuote("a\"b\\c\n") == "\"a\\\"b\\\\c\\n\"");
    assert(jsonQuote(std::string("a\x01", 2)) == "\"a\\u0001\"");
    assert(requestSearch("h\xc3\xa9") == "{\"type\":\"search\",\"text\":\"h\xc3\xa9\"}");
    assert(requestAction("3:onAction") == "{\"type\":\"action\",\"handler\":\"3:onAction\",\"args\":[]}");
    assert(requestAction("3:onAction", "[\"x\"]") ==
           "{\"type\":\"action\",\"handler\":\"3:onAction\",\"args\":[\"x\"]}");
    assert(requestBack() == "{\"type\":\"back\"}");
    assert(requestStop() == "{\"type\":\"stop\"}");

    Event event;
    assert(parseEvent(R"({"type":"toast","style":"FAILURE","title":"Bad","message":"Nope"})", event));
    assert(event.type == Event::Type::Toast && event.style == L"FAILURE" && event.title == L"Bad" && event.message == L"Nope");
    assert(parseEvent(R"({"type":"clipboard","action":"copy","text":"hi"})", event));
    assert(event.type == Event::Type::ClipboardCopy && event.text == L"hi");
    assert(parseEvent(R"({"type":"clipboard","action":"paste","text":"bye"})", event));
    assert(event.type == Event::Type::ClipboardPaste && event.text == L"bye");
    assert(parseEvent(R"({"type":"open","url":"https://example.test/"})", event));
    assert(event.type == Event::Type::Open && event.url == L"https://example.test/");
    assert(parseEvent(R"({"type":"close"})", event) && event.type == Event::Type::Close);
    assert(parseEvent(R"({"type":"done"})", event) && event.type == Event::Type::Done);
    assert(parseEvent(R"({"type":"error","message":"boom"})", event));
    assert(event.type == Event::Type::Error && event.message == L"boom");
    assert(parseEvent(R"({"type":"log","level":"warn","message":"careful"})", event));
    assert(event.type == Event::Type::Log && event.message == L"careful");
    assert(!parseEvent("not json", event));
    assert(!parseEvent(R"({"type":"render"})", event));

    // Tree to rows: searchable List, sections, item fields, accessories, actions and list fallback.
    auto tree = parseTree(kTree);
    RenderView view = mapTree(tree);
    assert(view.valid && view.searchable);
    assert(view.searchHandler == "1:onSearchTextChange");
    assert(view.listActions.size() == 1 && view.listActions[0].title == L"List Copy");
    assert(view.rows.size() == 5);
    assert(view.rows[0].header && view.rows[0].title == L"First");
    assert(!view.rows[1].header && view.rows[1].title == L"Alpha");
    assert(view.rows[1].subtitle == L"One");
    assert(view.rows[1].iconText == L"A");
    assert(view.rows[1].detail == L"1  tag");
    assert(view.rows[1].actions.size() == 2);
    assert(view.rows[1].actions[0].title == L"Copy" && view.rows[1].actions[0].handler == "7:onAction");
    assert(view.rows[1].actions[1].title == L"Auto" && view.rows[1].actions[1].handler == "8:onAction");
    assert(primaryAction(view.rows[1].actions) == &view.rows[1].actions[1]);
    assert(view.rows[2].title == L"Beta");
    assert(view.rows[2].actions.size() == 1 && view.rows[2].actions[0].handler == "3:onAction");
    assert(view.rows[3].header && view.rows[3].title == L"Second");
    assert(view.rows[4].title == L"Gamma");
    assert(filteredRows(view, L"zzz").size() == 5);  // extension filters its own search

    // Default palette-side filtering keeps headers only above matching items.
    RenderView filterView = mapTree(parseTree(kFilterTree));
    assert(filterView.valid && !filterView.searchable);
    assert(filteredRows(filterView, L"").size() == 5);
    assert((titles(filterView, filteredRows(filterView, L"alpha")) == std::vector<std::wstring>{L"#First", L"Alpha"}));
    assert((titles(filterView, filteredRows(filterView, L"TWO")) == std::vector<std::wstring>{L"#First", L"Beta"}));
    assert((titles(filterView, filteredRows(filterView, L"hidden")) == std::vector<std::wstring>{L"#Second", L"Gamma"}));
    assert(filteredRows(filterView, L"missing").empty());
    assert(filterView.rows[1].actions.size() == 1 && filterView.rows[1].actions[0].title == L"Fallback");
    assert(primaryAction(filterView.rows[1].actions) == &filterView.rows[1].actions[0]);
    assert(primaryAction({}) == nullptr);

    // Markdown: headings, bullets, inline bold/code/links and fenced code blocks.
    auto markdown = parseMarkdown(L"# Head\n\nA **bold** and `code` and [site](https://example.test/)\n- point\n```\nx = 1;\n```");
    assert(markdown.size() == 4);
    assert(markdown[0].style == MarkdownLine::Style::Heading1 && markdown[0].text == L"Head");
    assert(markdown[1].style == MarkdownLine::Style::Paragraph && markdown[1].text == L"A bold and code and site");
    bool boldRun = false, codeRun = false, linkRun = false;
    for (const auto& textRun : markdown[1].runs) {
        if (textRun.text == L"bold" && textRun.bold) boldRun = true;
        if (textRun.text == L"code" && textRun.code) codeRun = true;
        if (textRun.text == L"site" && textRun.url == L"https://example.test/") linkRun = true;
    }
    assert(boldRun && codeRun && linkRun);
    assert(markdown[2].style == MarkdownLine::Style::Bullet && markdown[2].text == L"\u2022 point");
    assert(markdown[3].style == MarkdownLine::Style::Code && markdown[3].text == L"x = 1;");

    // Grid props: columns, aspectRatio, fit and inset with upstream defaults.
    auto gridDefault = mapTree(parseTree(R"JSON({"children":[{"type":"__screen","props":{"active":true},"children":[{"type":"Grid","props":{},"children":[]}]}]})JSON"));
    assert(gridDefault.valid && gridDefault.kind == RenderView::Kind::Grid && gridDefault.columns == 5);
    assert(gridDefault.aspectRatio == 1.0 && gridDefault.fit == GridFit::Contain && gridDefault.inset == GridInset::Zero);
    auto gridTwo = mapTree(parseTree(R"JSON({"children":[{"type":"__screen","props":{"active":true},"children":[{"type":"Grid","props":{"columns":2},"children":[]}]}]})JSON"));
    assert(gridTwo.valid && gridTwo.columns == 2);
    auto gridZero = mapTree(parseTree(R"JSON({"children":[{"type":"__screen","props":{"active":true},"children":[{"type":"Grid","props":{"columns":0},"children":[]}]}]})JSON"));
    assert(gridZero.valid && gridZero.columns == 5);

    auto gridLayout = mapTree(parseTree(R"JSON({"children":[{"type":"__screen","props":{"active":true},"children":[{"type":"Grid","props":{"columns":4,"aspectRatio":"16/9","fit":"fill","inset":"lg"},"children":[{"type":"Grid.Item","props":{"title":"Wide","aspectRatio":"9/16","fit":"contain","inset":"sm"}}]}]}]})JSON"));
    assert(gridLayout.valid && gridLayout.kind == RenderView::Kind::Grid);
    assert(gridLayout.columns == 4 && gridLayout.fit == GridFit::Fill && gridLayout.inset == GridInset::Large);
    assert(std::fabs(gridLayout.aspectRatio - 16.0 / 9.0) < 1e-9);
    assert(gridLayout.rows.size() == 1 && gridLayout.rows[0].title == L"Wide");
    // Grid.Item forwards the props through the runtime, but upstream lays out the whole grid from Grid.
    assert(gridLayout.aspectRatio > 1.0 && gridLayout.fit == GridFit::Fill && gridLayout.inset == GridInset::Large);

    assert(std::fabs(parseAspectRatio("1") - 1.0) < 1e-9);
    assert(std::fabs(parseAspectRatio("4/3") - 4.0 / 3.0) < 1e-9);
    assert(std::fabs(parseAspectRatio("3/2") - 1.5) < 1e-9);
    assert(std::fabs(parseAspectRatio("2/3") - 2.0 / 3.0) < 1e-9);
    assert(std::fabs(parseAspectRatio("3/4") - 0.75) < 1e-9);
    assert(std::fabs(parseAspectRatio("9/16") - 9.0 / 16.0) < 1e-9);
    assert(parseAspectRatio("2") == 2.0);
    assert(parseAspectRatio("0") == 1.0);       // non-positive and malformed fall back to square
    assert(parseAspectRatio("-3/2") == 1.0);
    assert(parseAspectRatio("16/0") == 1.0);
    assert(parseAspectRatio("wide") == 1.0);
    assert(parseAspectRatio("") == 1.0);
    assert(parseAspectRatio("16/x") == 16.0);   // upstream drops the invalid denominator via compactMap
    assert(parseGridInset("zero") == GridInset::Zero);
    assert(parseGridInset("sm") == GridInset::Small);
    assert(parseGridInset("md") == GridInset::Medium);
    assert(parseGridInset("lg") == GridInset::Large);
    assert(parseGridInset("none") == GridInset::Zero);
    assert(parseGridInset("huge") == GridInset::Zero);
    // Numeric aspectRatio is not a Raycast enum string; upstream reads strings only, so it defaults to 1.
    auto gridNumeric = mapTree(parseTree(R"JSON({"children":[{"type":"__screen","props":{"active":true},"children":[{"type":"Grid","props":{"aspectRatio":2,"fit":"contain","inset":"md"},"children":[]}]}]})JSON"));
    assert(gridNumeric.aspectRatio == 1.0 && gridNumeric.fit == GridFit::Contain && gridNumeric.inset == GridInset::Medium);

    // TextArea values from Win32 edit controls use CRLF; extensions receive LF only.
    assert(normalizeNewlines(L"a\r\nb\rc\nd") == L"a\nb\nc\nd");
    assert(normalizeNewlines(L"line one\r\n\r\nline three") == L"line one\n\nline three");
    assert(normalizeNewlines(L"") == L"");

    // EmptyView renders a placeholder row with its actions only when the view has no items.
    auto emptyTree = parseTree(R"JSON({"children":[{"type":"__screen","props":{"active":true},"children":[{"type":"List","props":{},"children":[
      {"type":"List.EmptyView","props":{"title":"Nothing here","description":"Try again","actions":{
        "id":3,"type":"ActionPanel","props":{},"children":[
          {"id":4,"type":"Action","props":{"title":"Reset","onAction":{"$fn":"4:onAction"}},"children":[]}
        ]
      }},"children":[]}
    ]}]}]})JSON");
    auto emptyView = mapTree(emptyTree);
    assert(emptyView.valid && emptyView.rows.size() == 1);
    assert(emptyView.rows[0].title == L"Nothing here" && emptyView.rows[0].subtitle == L"Try again");
    assert(emptyView.rows[0].actions.size() == 1 && emptyView.rows[0].actions[0].title == L"Reset");
    assert(emptyView.rows[0].actions[0].handler == "4:onAction");
    auto filledTree = parseTree(R"JSON({"children":[{"type":"__screen","props":{"active":true},"children":[{"type":"List","props":{},"children":[
      {"type":"List.Item","props":{"title":"Real item"},"children":[]},
      {"type":"List.EmptyView","props":{"title":"Nothing here"},"children":[]}
    ]}]}]})JSON");
    auto filledView = mapTree(filledTree);
    assert(filledView.rows.size() == 1 && filledView.rows[0].title == L"Real item");

    // Glyph icons stay as text; remote/data image URLs are never rendered as glyphs.
    auto iconTree = parseTree(R"JSON({"children":[{"type":"__screen","props":{"active":true},"children":[{"type":"List","props":{},"children":[
      {"type":"List.Item","props":{"title":"Emoji","icon":"\ud83d\ude00"},"children":[]},
      {"type":"List.Item","props":{"title":"Remote","icon":"https://example.test/a.jpg"},"children":[]},
      {"type":"List.Item","props":{"title":"Data","icon":{"source":"data:image/svg+xml,<svg/>"}},"children":[]}
    ]}]}]})JSON");
    auto iconView = mapTree(iconTree, L"C:\\ext");
    assert(iconView.rows.size() == 3);
    assert(iconView.rows[0].iconText == L"\U0001f600");
    assert(iconView.rows[1].iconText.empty() && iconView.rows[1].iconPath.empty());
    assert(iconView.rows[2].iconText.empty() && iconView.rows[2].iconPath.empty());

    // Support folder names cannot escape the data directory.
    assert(supportDirFor(L"C:\\data", L"a/b:c") == L"C:\\data\\a_b_c");
    assert(sanitizeName(L"..") == L"extension");

    std::puts("extensions tests passed");
    return 0;
}
