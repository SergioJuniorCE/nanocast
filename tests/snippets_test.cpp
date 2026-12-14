#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include "../src/snippets.h"

using namespace snippets;

static std::wstring uuidCounter() {
    static int n = 0;
    return L"uuid-" + std::to_wstring(++n);
}

static Context testContext() {
    Context ctx;
    ctx.clipboardHistory = {L"  newest  ", L"older", L"oldest"};
    ctx.now = SYSTEMTIME{2026, 7, 0, 24, 13, 5, 0, 0};  // wDayOfWeek filled in by date formatting
    ctx.locale = L"en-US";
    ctx.makeUUID = &uuidCounter;
    return ctx;
}

static void testParse() {
    std::wstring file =
        L"; leading comment\n"
        L"[ Meeting Notes ]\n"
        L"keyword = !notes\n"
        L"---\n"
        L"Hello\r\n"
        L"world {date}\n"
        L"===\n"
        L"\n"
        L"[Signature]\n"
        L"---\n"
        L"Best,\n"
        L"===\n"
        L"[Broken\n"
        L"keyword=x\n";
    auto parsed = parse(file);
    assert(parsed.size() == 2);
    assert(parsed[0].name == L"Meeting Notes");
    assert(parsed[0].keyword == L"!notes");
    assert(parsed[0].text == L"Hello\r\nworld {date}");
    assert(parsed[1].name == L"Signature");
    assert(parsed[1].keyword.empty());
    assert(parsed[1].text == L"Best,");

    // BOM, LF endings, body comment lines stay literal, unicode body.
    auto bom = parse(L"\xFEFF[One]\n---\n; not a comment\nCaf\u00e9\n===");
    assert(bom.size() == 1 && bom[0].name == L"One");
    assert(bom[0].text == L"; not a comment\nCaf\u00e9");

    // Missing --- is malformed and skipped; body without trailing === ends at EOF.
    auto few = parse(L"[A]\nkeyword=x\n[B]\n---\nline\n");
    assert(few.size() == 1 && few[0].name == L"B" && few[0].text == L"line");

    // Empty snippets and comments outside bodies.
    assert(parse(L"").empty());
    assert(parse(L"# comment\nnonsense\n").empty());
}

static void testLoad() {
    wchar_t dir[MAX_PATH];
    GetTempPathW(MAX_PATH, dir);
    std::wstring path = std::wstring(dir) + L"tinycast_snippets_test.ini";
    const char bytes[] = "\xEF\xBB\xBF[Hi]\nkeyword=!hi\n---\nCaf\xC3\xA9\n===\n";
    FILE* f = nullptr;
    assert(_wfopen_s(&f, path.c_str(), L"wb") == 0 && f);
    fwrite(bytes, 1, sizeof bytes - 1, f);
    fclose(f);
    auto loaded = load(path);
    DeleteFileW(path.c_str());
    assert(loaded.size() == 1 && loaded[0].name == L"Hi" && loaded[0].keyword == L"!hi");
    assert(loaded[0].text == L"Caf\u00e9");
    assert(load(L"Z:\\does\\not\\exist.ini").empty());
}

static void testSearch() {
    std::vector<Snippet> all{
        {L"Meeting Notes", L"!notes", L"Line one\nLine two"},
        {L"Signature", L"", L"Best,\nSergi"},
        {L"Caf\u00e9", L"!coffee", L"Espresso"},
    };
    auto empty = search(all, L"   ");
    assert((empty == std::vector<int>{0, 1, 2}));
    auto meet = search(all, L"meet");
    assert(meet.size() == 1 && meet[0] == 0);
    auto keyword = search(all, L"!coffee");
    assert(keyword.size() == 1 && keyword[0] == 2);
    auto exact = search(all, L"Caf\u00e9");
    assert(!exact.empty() && exact[0] == 2);
    assert(search(all, L"cafe").size() == 1);
    assert(search(all, L"zzzz").empty());
    assert(preview(L"\n  hello \t\r\n  world  ") == L"hello world");
}

static void testExpand() {
    Context ctx = testContext();

    assert(expandText(L"{clipboard}", ctx).text == L"  newest  ");
    assert(expandText(L"{clipboard offset=1}|{clipboard offset=2}", ctx).text == L"older|oldest");
    assert(expandText(L"{clipboard offset=9}", ctx).text == L"");
    assert(expandText(L"{clipboard | trim | uppercase}", ctx).text == L"NEWEST");
    assert(expandText(L"{clipboard | raw}", ctx).text == L"  newest  ");

    Context enc = testContext();
    enc.clipboardHistory = {L"a b/c?d&e=f~g-h"};
    assert(expandText(L"{clipboard | percent-encode}", enc).text == L"a%20b%2Fc%3Fd%26e%3Df~g-h");
    enc.clipboardHistory = {L"a\"b\\c\nd"};
    assert(expandText(L"{clipboard | json-stringify}", enc).text == L"a\\\"b\\\\c\\nd");

    static int uuidCount = 0;
    auto makeUuid = []() { return L"u" + std::to_wstring(++uuidCount); };
    Context ids = testContext();
    ids.makeUUID = makeUuid;
    assert(expandText(L"{uuid}|{uuid}", ids).text == L"u1|u2");

    // Dates, offsets, formats and literal braces around valid tokens.
    assert(expandText(L"{date}", ctx).text == L"Jul 24, 2026");
    assert(expandText(L"{time}", ctx).text == L"1:05 PM");
    assert(expandText(L"{datetime}", ctx).text == L"Jul 24, 2026 1:05 PM");
    assert(expandText(L"{day}", ctx).text == L"Friday");
    assert(expandText(L"{date format=\"yyyy-MM-dd\"}", ctx).text == L"2026-07-24");
    assert(expandText(L"{date format=MMMM d, yyyy}", ctx).text == L"July 24, 2026");
    assert(expandText(L"{date format=MMM d offset=+1d}", ctx).text == L"Jul 25");
    assert(expandText(L"{date offset=\"+2y +5M\"}", ctx).text == L"Dec 24, 2028");
    assert(expandText(L"{time offset=\"+3h +30m\"}", ctx).text == L"4:35 PM");
    assert(expandText(L"{date format=\"yyyy|MM\"}", ctx).text == L"2026|07");
    assert(expandText(L"{date format=\u201Cyyyy|MM\u201D}", ctx).text == L"2026|07");
    assert(expandText(L"{\"generated\":\"{date}\"}|struct { value: {time} }", ctx).text ==
           L"{\"generated\":\"Jul 24, 2026\"}|struct { value: 1:05 PM }");

    // Invalid placeholders stay verbatim.
    const wchar_t* invalid[] = {
        L"{date offset=\"+1w\"}", L"{date offset=\"d\"}", L"{date format=\"yyyy\" locale=\"fr-FR\"}",
        L"{date format=}", L"{clipboard offset=-1}", L"{clipboard | shout}", L"{cursor | uppercase}",
        L"{weather}", L"{date style=\"long\"}", L"{date offset=\"+1d\" offset=\"+2d\"}",
        L"{date format=\"yyyy}", L"{uuid offset=1}",
    };
    for (auto* token : invalid) assert(expandText(token, ctx).text == token);

    // {cursor} is removed; the first one wins and its offset counts code points from the end.
    auto cursor = expandText(L"A{cursor}B{cursor}", ctx);
    assert(cursor.text == L"AB" && cursor.cursorOffsetFromEnd && *cursor.cursorOffsetFromEnd == 1);
    auto end = expandText(L"ab{cursor}", ctx);
    assert(end.text == L"ab" && end.cursorOffsetFromEnd && *end.cursorOffsetFromEnd == 0);
    assert(!expandText(L"ab", ctx).cursorOffsetFromEnd);
    auto emoji = expandText(L"\U0001F642{cursor}x", ctx);
    assert(emoji.cursorOffsetFromEnd && *emoji.cursorOffsetFromEnd == 1);
    auto crlf = expandText(L"{cursor}a\r\nb", ctx);  // CRLF is one line break for caret movement
    assert(crlf.text == L"a\r\nb" && crlf.cursorOffsetFromEnd && *crlf.cursorOffsetFromEnd == 3);

    Snippet s{L"Name", L"!kw", L"{clipboard | trim}!"};
    assert(expand(s, ctx).text == L"newest!");
}

static void testKeywords() {
    std::vector<KeywordMatcher::Keyword> list;
    list.emplace_back(0, L"bc");
    list.emplace_back(1, L"abc");
    list.emplace_back(2, L"!DUP");
    list.emplace_back(3, L"!dup");
    list.emplace_back(4, L"  !trim  ");
    list.emplace_back(5, std::wstring(KeywordMatcher::maximumBufferLength + 1, L'x'));
    KeywordMatcher m(std::move(list));

    // Longest suffix wins; equal keywords break ties by snippet index.
    auto hit = m.process(KeywordMatcher::textInput(L"abc"), 1000);
    assert(hit && hit->snippet == 1 && hit->keyword == L"abc" && hit->deletionCount == 3);
    hit = m.process(KeywordMatcher::textInput(L"!DuP"), 1001);
    assert(hit && hit->snippet == 2 && hit->deletionCount == 4);
    hit = m.process(KeywordMatcher::textInput(L"!trim"), 1001.5);
    assert(hit && hit->snippet == 4 && hit->keyword == L"!trim" && hit->deletionCount == 5);
    assert(m.keywords.size() == 5);  // oversized keyword excluded

    // Ignored input leaves the buffer untouched.
    m.reset();
    assert(!m.process(KeywordMatcher::textInput(L"!du"), 1002));
    assert(!m.process(KeywordMatcher::ignoredInput(), 1002.5));
    hit = m.process(KeywordMatcher::textInput(L"p"), 1003);
    assert(hit && hit->snippet == 2);

    // Deferred timeout, backspace and explicit reset.
    m.reset();
    assert(!m.process(KeywordMatcher::textInput(L"!dux"), 1060));
    assert(!m.process(KeywordMatcher::deleteInput(), 1061));
    hit = m.process(KeywordMatcher::textInput(L"p"), 1062);
    assert(hit && hit->snippet == 2);

    m.reset();
    assert(!m.process(KeywordMatcher::textInput(L"a"), 1040));
    hit = m.process(KeywordMatcher::textInput(L"bc"), 1056);
    assert(hit && hit->snippet == 0);

    m.reset();
    assert(!m.process(KeywordMatcher::textInput(L"!du"), 1070));
    assert(!m.process(KeywordMatcher::resetInput(), 1071));
    assert(m.buffer.empty());
    hit = m.process(KeywordMatcher::textInput(L"!dup"), 1072);
    assert(hit && hit->snippet == 2);

    // Buffer is capped, and clearing on focus change drops the prefix.
    m.reset();
    assert(!m.process(KeywordMatcher::textInput(std::wstring(300, L'x')), 1080));
    assert(m.buffer.size() == KeywordMatcher::maximumBufferLength);
    m.reset();
    assert(m.buffer.empty());
    assert(!m.process(KeywordMatcher::textInput(L"!du"), 1081));
    m.reset();  // focus change
    hit = m.process(KeywordMatcher::textInput(L"p"), 1082);
    assert(!hit);
    hit = m.process(KeywordMatcher::textInput(L"!DUP"), 1083);
    assert(hit && hit->snippet == 2);

    assert(isKeywordResetKey(VK_RETURN) && isKeywordResetKey(VK_TAB) && isKeywordResetKey(VK_ESCAPE));
    assert(isKeywordResetKey(VK_LEFT) && isKeywordResetKey(VK_DOWN) && isKeywordResetKey(VK_DELETE));
    assert(!isKeywordResetKey('A') && !isKeywordResetKey(VK_BACK));
    assert(isModifierKey(VK_SHIFT) && isModifierKey(VK_CONTROL) && !isModifierKey('A'));
}

int main() {
    testParse();
    testLoad();
    testSearch();
    testExpand();
    testKeywords();
    std::puts("snippets_test: all passed");
}
