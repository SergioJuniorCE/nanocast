#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/notes.h"

using namespace notes;

static std::wstring runPlan(const std::wstring& source, const EditPlan& plan) {
    assert(plan.valid);
    return replaceRange(source, plan.range, plan.replacement);
}

static void testParser() {
    std::wstring source =
        L"# Title\n"
        L"- [ ] task\n"
        L"- item\n"
        L"> quote\n"
        L"```cpp\n"
        L"code\n"
        L"```\n"
        L"| a | b |\n"
        L"| - | - |\n"
        L"| c | d |\n"
        L"---\n";
    Markdown md = parse(source);
    assert(md.lines.size() == 12);  // trailing empty line for the caret after the last newline
    assert(md.lines[0].kind.type == LineKind::Type::Heading && md.lines[0].kind.headingLevel == 1);
    assert(md.lines[0].contentRange.location == 2 && md.units.substr(2, 5) == L"Title");
    assert(md.lines[1].kind.type == LineKind::Type::Task && !md.lines[1].kind.checked);
    assert(md.lines[1].level == 0 && md.lines[1].checkboxRange && md.lines[1].checkboxRange->location == 10);
    assert(md.lines[1].markerRange && md.lines[1].markerRange->length == 6);
    assert(md.lines[2].kind.type == LineKind::Type::Bullet);
    assert(md.lines[3].kind.type == LineKind::Type::Quote && md.lines[3].kind.quoteDepth == 1);
    assert(md.lines[4].kind.type == LineKind::Type::FenceOpen && md.lines[4].kind.language == L"cpp");
    assert(md.lines[5].kind.type == LineKind::Type::Code);
    assert(md.lines[6].kind.type == LineKind::Type::FenceClose);
    assert(md.fenceBlocks.size() == 1 && md.fenceBlocks[0].first == 4 && md.fenceBlocks[0].second == 6);
    assert(md.lines[7].kind.type == LineKind::Type::Table);
    assert(md.lines[8].kind.type == LineKind::Type::Table);
    assert(md.lines[9].kind.type == LineKind::Type::Table);
    assert(md.lines[10].kind.type == LineKind::Type::Rule);
    assert(md.lines[11].kind.type == LineKind::Type::Blank);

    Markdown ordered = parse(L"1. first\n2) second\n");
    assert(ordered.lines[0].kind.type == LineKind::Type::Ordered && ordered.lines[0].kind.orderedNumber == 1);
    assert(ordered.lines[1].kind.type == LineKind::Type::Ordered && ordered.lines[1].kind.orderedNumber == 2);

    Markdown nested = parse(L"- a\n  - b\n\t- c\n");
    assert(nested.lines[0].level == 0 && nested.lines[1].level == 1 && nested.lines[2].level == 2);
    Markdown dedent = parse(L"- a\n    - b\n- c\n");
    assert(dedent.lines[1].level == 1 && dedent.lines[2].level == 0);

    Markdown task = parse(L"- [x] done\n- [ ] todo\n");
    assert(task.lines[0].kind.checked && !task.lines[1].kind.checked);

    Markdown crlf = parse(L"one\r\ntwo\r\n");
    assert(crlf.lines.size() == 3 && crlf.lines[0].range.length == 5 && crlf.lines[1].range.location == 5);

    Markdown empty = parse(L"");
    assert(empty.lines.size() == 1 && empty.lines[0].kind.type == LineKind::Type::Blank);

    Markdown notTable = parse(L"| a | b |\n| - |\n");
    assert(notTable.lines[0].kind.type == LineKind::Type::Paragraph);

    // Fences only close with at least as many markers and nothing after them.
    Markdown fence = parse(L"~~~\ncode\n~~~\n");
    assert(fence.lines[0].kind.type == LineKind::Type::FenceOpen && fence.lines[1].kind.type == LineKind::Type::Code);
    assert(fence.lines[2].kind.type == LineKind::Type::FenceClose);
    Markdown unclosed = parse(L"```\ncode\n");
    assert(unclosed.fenceBlocks.size() == 1 && unclosed.fenceBlocks[0].first == 0 &&
           unclosed.fenceBlocks[0].second == 1);
}

static void testInlines() {
    auto para = [](const std::wstring& text, int lineIndex = 0) {
        Markdown md = parse(text);
        return md.inlinesOf(md.lines[lineIndex]);
    };

    auto strong = para(L"**bold**");
    assert(strong.size() == 1 && strong[0].type == Inline::Type::Strong);
    assert(strong[0].range == (Range{0, 8}) && strong[0].contentRange == (Range{2, 4}));
    assert(strong[0].markerRanges.size() == 2 && strong[0].markerRanges[1] == (Range{6, 2}));

    auto triple = para(L"***both***");
    assert(triple.size() == 1 && triple[0].type == Inline::Type::StrongEmphasis);
    assert(triple[0].contentRange == (Range{3, 4}));

    auto emph = para(L"_em_ and *it* and ~~del~~");
    assert(emph.size() == 3);
    assert(emph[0].type == Inline::Type::Emphasis && emph[1].type == Inline::Type::Emphasis);
    assert(emph[2].type == Inline::Type::Strikethrough);

    auto code = para(L"`a` and ``b`c``");
    assert(code.size() == 2 && code[0].type == Inline::Type::Code && code[1].type == Inline::Type::Code);
    assert(code[1].contentRange == (Range{10, 3}));

    auto link = para(L"a [link](https://x.com) b");
    assert(link.size() == 1 && link[0].type == Inline::Type::Link);
    assert(link[0].destination == L"https://x.com");
    assert(link[0].contentRange == (Range{3, 4}));
    assert(link[0].markerRanges.size() == 2);

    auto nested = para(L"[**bold**](u)");
    assert(nested.size() == 2);
    bool sawLink = false, sawStrong = false;
    for (auto& span : nested) {
        if (span.type == Inline::Type::Link) sawLink = true;
        if (span.type == Inline::Type::Strong) sawStrong = true;
    }
    assert(sawLink && sawStrong);

    auto autoLink = para(L"see https://example.com. ok");
    assert(autoLink.size() == 1 && autoLink[0].type == Inline::Type::Autolink);
    assert(autoLink[0].contentRange.location == 4 && autoLink[0].contentRange.length == 19);

    assert(para(L"snake_case_word").empty());
    assert(para(L"\\*not\\*").empty());
    assert(para(L"![alt](image.png)").empty());  // images stay literal
    assert(para(L"a*b*c").size() == 1);
    assert(para(L"``unclosed").empty());
}

static void testTitle() {
    assert(isUnnamed(L"Untitled"));
    assert(isUnnamed(L"Untitled 2"));
    assert(isUnnamed(L"Untitled 12"));
    assert(!isUnnamed(L"Untitled 2a"));
    assert(!isUnnamed(L"Untitledx"));
    assert(!isUnnamed(L"My Note"));
    assert(displayName(L"Untitled 3") == L"Untitled 3");
    assert(displayName(L"My Note") == L"My Note");

    assert(firstLine(L"") == std::nullopt);
    assert(firstLine(L"\n\n   \n") == std::nullopt);
    assert(firstLine(L"# **Hello** *world*") == std::wstring(L"Hello world"));
    assert(firstLine(L"- [ ] buy milk") == std::wstring(L"buy milk"));
    assert(firstLine(L"> quote [link](url)") == std::wstring(L"quote link"));
    assert(firstLine(L"---\n## Real Title") == std::wstring(L"Real Title"));
    std::wstring longLine(200, L'x');
    assert(firstLine(longLine)->size() == 120);
}

static void testNaming() {
    assert(validatedTitle(L"  My Note  ") == std::wstring(L"My Note"));
    assert(validatedTitle(L"Note.md") == std::wstring(L"Note"));
    assert(validatedTitle(L"note.MD") == std::wstring(L"note"));
    assert(validatedTitle(L"  .md  ") == std::nullopt);
    assert(validatedTitle(L"") == std::nullopt);
    assert(validatedTitle(L".") == std::nullopt);
    assert(validatedTitle(L"..") == std::nullopt);
    assert(validatedTitle(L".hidden") == std::nullopt);
    assert(validatedTitle(L"a/b") == std::nullopt);
    assert(validatedTitle(L"a\\b") == std::nullopt);
    assert(validatedTitle(L"a:b") == std::nullopt);
    assert(validatedTitle(L"a?b") == std::nullopt);
    assert(validatedTitle(L"CON") == std::nullopt);
    assert(validatedTitle(L"nul") == std::nullopt);
    assert(validatedTitle(L"COM1") == std::nullopt);
    assert(validatedTitle(L"Notes 2026") == std::wstring(L"Notes 2026"));

    assert(uniqueCandidate(L"Untitled", 1) == L"Untitled.md");
    assert(uniqueCandidate(L"Untitled", 2) == L"Untitled 2.md");
    assert(chooseUniqueName(L"Untitled", {L"Untitled.md", L"untitled 2.md"}) == L"Untitled 3.md");
    assert(chooseUniqueName(L"Untitled", {L"Untitled.md"}, L"Untitled.md") == L"Untitled.md");
    assert(chooseUniqueName(L"My Note", {L"my note.md"}, L"my note.md") == L"My Note.md");
    assert(chooseUniqueName(L"CAF\u00c9", {L"cafe.md"}) == L"CAF\u00c9 2.md");

    assert(validNoteId(L"Untitled.md"));
    assert(validNoteId(L"Note.MD"));
    assert(!validNoteId(L"a/b.md"));
    assert(!validNoteId(L"a\\b.md"));
    assert(!validNoteId(L"a.txt"));
    assert(!validNoteId(L".."));
}

static void testStorage() {
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    std::wstring root = std::wstring(temp) + L"tinycast_notes_test_" + std::to_wstring(GetCurrentProcessId());
    std::wstring dir = root + L"\\notes";
    // Start clean in case a previous run left files.
    DeleteFileW((dir + L"\\Untitled.md").c_str());
    DeleteFileW((dir + L"\\Untitled 2.md").c_str());
    DeleteFileW((dir + L"\\Project Plan.md").c_str());
    DeleteFileW((dir + L"\\Bad.md").c_str());
    RemoveDirectoryW(dir.c_str());
    RemoveDirectoryW(root.c_str());

    assert(ensureDirectory(dir));
    assert(list(dir).empty());

    auto first = createNote(dir);
    assert(first && first->id == L"Untitled.md");
    auto second = createNote(dir);
    assert(second && second->id == L"Untitled 2.md");
    auto named = createNote(dir, L"Project Plan.md", L"# Plan\n");
    assert(named && named->id == L"Project Plan.md");

    std::wstring unicode = L"h\u00e9llo \u2192 \u4e16\u754c\nline two";
    assert(saveNote(dir, L"Untitled.md", unicode));
    auto loaded = readNote(dir, L"Untitled.md");
    assert(loaded && *loaded == unicode);
    assert(!readNote(dir, L"../x.md"));

    // Invalid UTF-8 is unreadable, not silently replaced.
    HANDLE file = CreateFileW((dir + L"\\Bad.md").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    assert(file != INVALID_HANDLE_VALUE);
    DWORD wrote = 0;
    const char bad[] = "\xC3(\n";
    WriteFile(file, bad, 3, &wrote, nullptr);
    CloseHandle(file);
    assert(!readNote(dir, L"Bad.md"));

    auto summaries = list(dir);
    assert(summaries.size() == 4);
    auto byId = [&](const std::wstring& id) -> const Summary* {
        for (auto& s : summaries)
            if (s.id == id) return &s;
        return nullptr;
    };
    auto* untitled = byId(L"Untitled.md");
    assert(untitled && untitled->firstLine && *untitled->firstLine == L"h\u00e9llo \u2192 \u4e16\u754c");
    assert(untitled->displayTitle() == L"h\u00e9llo \u2192 \u4e16\u754c");
    auto* plan = byId(L"Project Plan.md");
    assert(plan && !plan->firstLine && plan->displayTitle() == L"Project Plan");

    // Newest edit sorts first.
    file = CreateFileW((dir + L"\\Project Plan.md").c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                       nullptr, OPEN_EXISTING, 0, nullptr);
    assert(file != INVALID_HANDLE_VALUE);
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    uint64_t ticks = fileTimeTicks(ft) + 10000000ULL * 60;  // one minute ahead
    ft.dwLowDateTime = (DWORD)ticks;
    ft.dwHighDateTime = (DWORD)(ticks >> 32);
    assert(SetFileTime(file, nullptr, nullptr, &ft));
    CloseHandle(file);
    summaries = list(dir);
    assert(summaries.front().id == L"Project Plan.md");
    assert(summaries.back().id != L"Project Plan.md");

    DeleteFileW((dir + L"\\Untitled.md").c_str());
    DeleteFileW((dir + L"\\Untitled 2.md").c_str());
    DeleteFileW((dir + L"\\Project Plan.md").c_str());
    DeleteFileW((dir + L"\\Bad.md").c_str());
    RemoveDirectoryW(dir.c_str());
    RemoveDirectoryW(root.c_str());
}

static void testRename() {
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    std::wstring root = std::wstring(temp) + L"tinycast_notes_rename_" + std::to_wstring(GetCurrentProcessId());
    std::wstring dir = root + L"\\notes";
    for (const wchar_t* name : {L"Untitled.md", L"Other.md", L"New Name.md", L"Other 2.md", L"Case.md", L"case.md"})
        DeleteFileW((dir + L"\\" + name).c_str());
    RemoveDirectoryW(dir.c_str());
    RemoveDirectoryW(root.c_str());
    assert(ensureDirectory(dir));

    auto first = createNote(dir, L"Untitled", L"body one");
    auto other = createNote(dir, L"Other", L"body two");
    auto cased = createNote(dir, L"Case", L"body case");
    assert(first && other && cased);

    auto renamed = renameNote(dir, first->id, L"New Name");
    assert(renamed && *renamed == L"New Name.md");
    assert(!readNote(dir, first->id));
    auto moved = readNote(dir, *renamed);
    assert(moved && *moved == L"body one");

    auto collided = renameNote(dir, other->id, L"New Name");
    assert(collided && *collided == L"New Name 2.md");
    auto collidedText = readNote(dir, *collided);
    assert(collidedText && *collidedText == L"body two");

    assert(renameNote(dir, *renamed, L"   ") == std::nullopt);
    assert(renameNote(dir, *renamed, L"a/b") == std::nullopt);
    assert(renameNote(dir, L"missing.md", L"Fine") == std::nullopt);
    assert(renameNote(dir, L"../x.md", L"Fine") == std::nullopt);
    assert(readNote(dir, *renamed));

    assert(renameNote(dir, *renamed, L"New Name.md") == *renamed);  // unchanged
    assert(renameNote(dir, cased->id, L"case") == L"case.md");
    auto casedText = readNote(dir, L"case.md");
    assert(casedText && *casedText == L"body case");

    for (const wchar_t* name : {L"New Name.md", L"New Name 2.md", L"case.md"})
        DeleteFileW((dir + L"\\" + name).c_str());
    RemoveDirectoryW(dir.c_str());
    RemoveDirectoryW(root.c_str());
}

static void testSearch() {
    Summary alpha;
    alpha.id = L"Untitled.md";
    alpha.title = L"Untitled";
    alpha.firstLine = L"Alpha Project";
    alpha.modified = 100;

    Summary other;
    other.id = L"Other.md";
    other.title = L"Other";
    other.modified = 200;

    Query q = makeQuery(L"  alpha   beta ");
    assert(q.terms.size() == 2 && q.terms[0] == L"alpha" && q.terms[1] == L"beta");
    assert(makeQuery(L"   ").empty());

    std::wstring sourceText = L"body about BETA and caf\u00e9";
    const std::wstring* source = &sourceText;
    auto titleAndBody = scoreNote(makeQuery(L"alpha beta"), alpha, source);
    assert(titleAndBody && *titleAndBody >= 1000000 && *titleAndBody < 2000000);
    auto allTitle = scoreNote(makeQuery(L"alpha project"), alpha, nullptr);
    assert(allTitle && *allTitle >= 2000000);
    auto bodyOnly = scoreNote(makeQuery(L"cafe"), other, source);
    assert(bodyOnly && *bodyOnly >= 0 && *bodyOnly < 1000000);
    auto missing = scoreNote(makeQuery(L"alpha"), other, source);
    assert(!missing);
    auto noSource = scoreNote(makeQuery(L"alpha"), other, nullptr);
    assert(!noSource);
    Summary plain;
    plain.id = L"Plain.md";
    plain.title = L"Plain";
    std::wstring bodyText = L"alphaproj body";
    auto fuzzyBody = scoreNote(makeQuery(L"alpa"), plain, &bodyText);
    assert(fuzzyBody && *fuzzyBody < 1000000);
    auto empty = scoreNote(makeQuery(L"  "), alpha, source);
    assert(!empty);

    // End-to-end search over a temp folder: title matches outrank body-only matches.
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    std::wstring root = std::wstring(temp) + L"tinycast_notes_search_" + std::to_wstring(GetCurrentProcessId());
    std::wstring dir = root + L"\\notes";
    DeleteFileW((dir + L"\\Untitled.md").c_str());
    DeleteFileW((dir + L"\\Other.md").c_str());
    RemoveDirectoryW(dir.c_str());
    RemoveDirectoryW(root.c_str());
    assert(saveNote(dir, L"Untitled.md", L"Alpha Project\nbody beta"));
    assert(saveNote(dir, L"Other.md", L"body about alpha"));
    auto results = search(dir, L"alpha");
    assert(results.size() == 2);
    assert(results[0].summary.id == L"Untitled.md");
    assert(results[1].summary.id == L"Other.md");
    auto both = search(dir, L"alpha beta");
    assert(both.size() == 1 && both[0].summary.id == L"Untitled.md");
    assert(search(dir, L"   ").empty());

    // Cached search matches list() and search() identically across queries, and releases on clear().
    SearchCache cache;
    auto listed = list(dir);
    auto cachedEmpty = searchCached(dir, cache, L"");
    assert(cachedEmpty.size() == listed.size());
    for (size_t i = 0; i < listed.size(); ++i) assert(cachedEmpty[i].id == listed[i].id);
    auto cachedAlpha = searchCached(dir, cache, L"alpha");
    assert(cachedAlpha.size() == 2 && cachedAlpha[0].id == L"Untitled.md" && cachedAlpha[1].id == L"Other.md");
    auto cachedBoth = searchCached(dir, cache, L"alpha beta");
    assert(cachedBoth.size() == 1 && cachedBoth[0].id == L"Untitled.md");
    assert(searchCached(dir, cache, L"zzzzzz").empty());
    cache.clear();
    assert(!cache.loaded && cache.notes.empty());

    DeleteFileW((dir + L"\\Untitled.md").c_str());
    DeleteFileW((dir + L"\\Other.md").c_str());
    RemoveDirectoryW(dir.c_str());
    RemoveDirectoryW(root.c_str());
}

static void testFind() {
    auto matches = findMatches(L"One two one ONE", L"one");
    assert(matches.size() == 3);
    assert(matches[0] == (Range{0, 3}));
    assert(matches[1] == (Range{8, 3}));
    assert(matches[2] == (Range{12, 3}));
    assert(findMatches(L"aaa", L"aa").size() == 1);
    assert(findMatches(L"anything", L"").empty());
    assert(findMatches(L"", L"x").empty());
    assert(findMatches(L"short", L"longer query").empty());
    assert(findNextIndex(matches, 0, false) == 0);
    assert(findNextIndex(matches, 3, false) == 1);
    assert(findNextIndex(matches, 13, false) == 0);  // wraps
    assert(findNextIndex(matches, 13, true) == 2);
    assert(findNextIndex(matches, 2, true) == 0);
    assert(findNextIndex(matches, -1, true) == 2);  // wraps
    assert(findNextIndex({}, 0, false) == -1);
}

static void testReveal() {
    Markdown md = parse(L"# Head\nhello **bold**\n- item\n```\ncode\n```\n- [ ] task\n");
    auto none = revealedLines({0, 0}, md, false);
    assert(std::none_of(none.begin(), none.end(), [](char c) { return c != 0; }));
    auto heading = revealedLines({2, 0}, md, true);
    assert(heading[0] && !heading[1]);
    assert(!hidesMarker(md.lines[0], true));
    assert(hidesMarker(md.lines[0], false));
    auto fence = revealedLines({33, 0}, md, true);  // inside code line in the fence block
    assert(fence[3] && fence[4] && fence[5]);
    // "- item" starts at 24; put the caret on it.
    auto bullet = revealedLines({25, 0}, md, true);
    assert(bullet[2] && hidesMarker(md.lines[2], true));  // bullet markers stay hidden under the caret
    assert(hidesMarker(md.lines[6], false));
}

static void testEditing() {
    // Newline continues lists and quotes; an empty item ends the list.
    auto plan = planNewline(L"- item", 6);
    assert(plan && runPlan(L"- item", plan) == L"- item\n- ");
    assert(plan.selection.location == 9);

    plan = planNewline(L"- [ ] one", 9);
    assert(plan && runPlan(L"- [ ] one", plan) == L"- [ ] one\n- [ ] ");

    plan = planNewline(L"1. one", 6);
    assert(plan && runPlan(L"1. one", plan) == L"1. one\n2. ");

    plan = planNewline(L"- ", 2);
    assert(plan && runPlan(L"- ", plan) == L"");

    plan = planNewline(L"> hi", 4);
    assert(plan && runPlan(L"> hi", plan) == L"> hi\n> ");

    assert(!planNewline(L"plain", 5));

    // Backspace at the content start removes the list/quote marker.
    plan = planDeleteBackward(L"- item", 2);
    assert(plan && runPlan(L"- item", plan) == L"item");
    plan = planDeleteBackward(L"- item", 3);
    assert(!plan);

    // [] + space becomes a task list.
    plan = planTypedSpace(L"[]", 2);
    assert(plan && runPlan(L"[]", plan) == L"- [ ] ");
    plan = planTypedSpace(L"[ ]", 3);
    assert(plan && runPlan(L"[ ]", plan) == L"- [ ] ");
    assert(!planTypedSpace(L"abc", 2));

    // Inline toggles wrap and unwrap.
    plan = planToggleInline(L"hello", {0, 5}, InlineStyle::Bold);
    assert(plan && runPlan(L"hello", plan) == L"**hello**");
    assert(plan.selection == (Range{2, 5}));
    plan = planToggleInline(L"**hello**", {2, 5}, InlineStyle::Bold);
    assert(plan && runPlan(L"**hello**", plan) == L"hello");
    assert(plan.selection == (Range{0, 5}));

    plan = planToggleInline(L"hello", {0, 5}, InlineStyle::Italic);
    assert(plan && runPlan(L"hello", plan) == L"_hello_");
    plan = planToggleInline(L"hello", {0, 5}, InlineStyle::Strikethrough);
    assert(plan && runPlan(L"hello", plan) == L"~~hello~~");
    plan = planToggleInline(L"a`b", {0, 3}, InlineStyle::Code);
    assert(plan && runPlan(L"a`b", plan) == L"`` a`b ``");
    plan = planToggleInline(L"hello world", {5, 0}, InlineStyle::Bold);
    assert(plan && runPlan(L"hello world", plan) == L"**hello** world");

    // Links.
    plan = planToggleLink(L"click", {0, 5});
    assert(plan && runPlan(L"click", plan) == L"[click](url)");
    assert(plan.selection == (Range{8, 3}));
    plan = planToggleLink(L"https://x.com", {0, 13});
    assert(plan && runPlan(L"https://x.com", plan) == L"[](https://x.com)");
    plan = planToggleLink(L"[link](https://x.com)", {6, 0});
    assert(plan && runPlan(L"[link](https://x.com)", plan) == L"link");

    // Headings, lists, quotes, tasks, code blocks.
    plan = planSetHeading(L"Title", {0, 5}, 2);
    assert(plan && runPlan(L"Title", plan) == L"## Title");
    plan = planSetHeading(L"## Title", {0, 8}, 2);
    assert(plan && runPlan(L"## Title", plan) == L"Title");
    plan = planSetHeading(L"Title", {0, 5}, 0);
    assert(!plan);  // already a paragraph: nothing to change

    plan = planToggleList(L"item", {0, 4}, ListStyle::Bullet);
    assert(plan && runPlan(L"item", plan) == L"- item");
    plan = planToggleList(L"- item", {0, 6}, ListStyle::Bullet);
    assert(plan && runPlan(L"- item", plan) == L"item");
    plan = planToggleList(L"- item", {0, 6}, ListStyle::Ordered);
    assert(plan && runPlan(L"- item", plan) == L"1. item");
    plan = planToggleList(L"item", {0, 4}, ListStyle::Task);
    assert(plan && runPlan(L"item", plan) == L"- [ ] item");

    plan = planIndent(L"- a\n- b\n", {4, 0});
    assert(plan && runPlan(L"- a\n- b\n", plan) == L"- a\n    - b\n");
    plan = planOutdent(L"- a\n    - b\n", {8, 0});
    assert(plan && runPlan(L"- a\n    - b\n", plan) == L"- a\n- b\n");

    plan = planToggleQuote(L"text", {0, 4});
    assert(plan && runPlan(L"text", plan) == L"> text");
    plan = planToggleQuote(L"> text", {0, 6});
    assert(plan && runPlan(L"> text", plan) == L"text");

    plan = planToggleTask(L"- [ ] task", 0, {0, 0});
    assert(plan && runPlan(L"- [ ] task", plan) == L"- [x] task");
    plan = planToggleTask(L"- [x] task", 0, {0, 0});
    assert(plan && runPlan(L"- [x] task", plan) == L"- [ ] task");

    plan = planToggleCodeBlock(L"", {0, 0});
    assert(plan && runPlan(L"", plan) == L"```\n\n```");
    plan = planToggleCodeBlock(L"line", {0, 4});
    assert(plan && runPlan(L"line", plan) == L"```\nline\n```");
    plan = planToggleCodeBlock(L"```\nline\n```", {5, 0});
    assert(plan && runPlan(L"```\nline\n```", plan) == L"line");

    // Ordered lists renumber after a new item is inserted.
    std::wstring list = L"1. one\n2. two";
    plan = planNewline(list, 6);
    assert(plan);
    std::wstring result = runPlan(list, plan);
    assert(result == L"1. one\n2. \n3. two");
}

int main() {
    testParser();
    testInlines();
    testTitle();
    testNaming();
    testStorage();
    testRename();
    testSearch();
    testFind();
    testReveal();
    testEditing();
    std::puts("notes_test: all passed");
    return 0;
}
