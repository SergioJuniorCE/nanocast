#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include "../src/quicklinks.h"

using namespace quicklinks;

static std::wstring section(std::initializer_list<std::wstring> lines) {
    std::wstring s;
    for (auto& line : lines) {
        s += line;
        s += L'\0';
    }
    return s;
}

int main() {
    // [Quicklinks]: NUL-separated INI section or newline text; comments, blanks and malformed lines skipped.
    auto links = parse(section({L"Search Google=https://www.google.com/search?q={query}",
                                L"; comment",
                                L"Notes = C:\\Users\\me\\Notes",
                                L"broken",
                                L"Empty=   "}));
    assert(links.size() == 2);
    assert(links[0].first == L"Search Google");
    assert(links[0].second == L"https://www.google.com/search?q={query}");
    assert(links[1].first == L"Notes");
    assert(links[1].second == L"C:\\Users\\me\\Notes");
    assert(parse(L"").empty());

    // Which placeholders need a typed argument.
    assert(hasQuery(L"https://www.google.com/search?q={query}"));
    assert(hasQuery(L"https://example.com/{argument}"));
    assert(hasQuery(L"https://example.com/?q={argument name=\"Repository\"}"));
    assert(hasQuery(L"https://example.com/?q={query | raw}"));
    assert(!hasQuery(L"https://www.google.com/"));
    assert(!hasQuery(L"https://example.com/{clipboard}"));
    assert(!hasQuery(L"https://example.com/{date}"));
    assert(!hasQuery(L"https://example.com/{unknown}"));
    assert(hasQuery(L"C:\\Docs\\{query}"));
    assert(!hasQuery(L"C:\\Docs\\file.txt"));
    assert(hasClipboard(L"https://example.com/?q={clipboard}"));
    assert(hasClipboard(L"https://example.com/?q={CLIPBOARD | raw}"));
    assert(!hasClipboard(L"https://example.com/?q={query}"));

    // Splitting "name argument" from the query, case-insensitive on the name.
    assert(argumentFor(L"Search Google cats", L"Search Google") == L"cats");
    assert(argumentFor(L"search google   hot dogs  ", L"Search Google") == L"hot dogs");
    assert(argumentFor(L"Search Google", L"Search Google") == L"");
    assert(argumentFor(L"Search Google   ", L"Search Google") == L"");
    assert(!argumentFor(L"SearchGoogle cats", L"Search Google"));
    assert(!argumentFor(L"Search Googlex", L"Search Google"));
    assert(!argumentFor(L"Search", L"Search Google"));
    assert(!argumentFor(L"anything", L""));

    // Only http(s) targets get URL encoding.
    assert(isWebTarget(L"https://example.com/?q={query}"));
    assert(isWebTarget(L"HTTP://example.com/"));
    assert(!isWebTarget(L"file:///C:/Docs/{query}"));
    assert(!isWebTarget(L"C:\\Docs\\{query}"));
    assert(!isWebTarget(L"mailto:{query}"));
    assert(!isWebTarget(L"ftp://host/{query}"));

    // UTF-8 percent-encoding: space becomes %20, non-ASCII is UTF-8, unreserved stays.
    assert(percentEncode(L"cats & dogs") == L"cats%20%26%20dogs");
    assert(percentEncode(L"a/b?c=d") == L"a%2Fb%3Fc%3Dd");
    assert(percentEncode(L"AZaz09-_.~") == L"AZaz09-_.~");
    assert(percentEncode(L"caf\u00e9") == L"caf%C3%A9");
    assert(percentEncode(L"100%") == L"100%25");
    assert(percentEncode(L"").empty());

    Context ctx;
    ctx.argument = L"cats & dogs";
    ctx.clipboard = L"copied text";
    // SYSTEMTIME fields in order: wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds.
    ctx.now = SYSTEMTIME{2026, 7, 6, 24, 13, 5, 9, 0};  // Saturday 24 July 2026, 13:05:09

    // Substitution, with encoding selected by the target scheme.
    assert(expand(L"https://www.google.com/search?q={query}", ctx) ==
           L"https://www.google.com/search?q=cats%20%26%20dogs");
    assert(expand(L"https://example.com/?q={argument}", ctx) == L"https://example.com/?q=cats%20%26%20dogs");
    assert(expand(L"https://example.com/?q={argument name=\"Repository\"}", ctx) ==
           L"https://example.com/?q=cats%20%26%20dogs");
    assert(expand(L"https://example.com/?q={query | raw}", ctx) == L"https://example.com/?q=cats & dogs");
    assert(expand(L"https://example.com/?q={query | uppercase}", ctx) == L"https://example.com/?q=CATS%20%26%20DOGS");
    assert(expand(L"https://example.com/?q={query | lowercase}", ctx) == L"https://example.com/?q=cats%20%26%20dogs");
    assert(expand(L"https://example.com/?q={query | trim}", ctx) == L"https://example.com/?q=cats%20%26%20dogs");
    assert(expand(L"https://example.com/?q={query | percent-encode}", ctx) ==
           L"https://example.com/?q=cats%20%26%20dogs");
    assert(expand(L"C:\\Docs\\{query}.txt", ctx) == L"C:\\Docs\\cats & dogs.txt");
    assert(expand(L"mailto:{query}", ctx) == L"mailto:cats & dogs");
    assert(expand(L"https://example.com/?q={clipboard}", ctx) == L"https://example.com/?q=copied%20text");
    assert(expand(L"C:\\Docs\\{clipboard}.txt", ctx) == L"C:\\Docs\\copied text.txt");
    assert(expand(L"https://example.com/{unknown}", ctx) == L"https://example.com/{unknown}");
    assert(expand(L"https://example.com/{broken", ctx) == L"https://example.com/{broken");
    assert(expand(L"plain literal", ctx) == L"plain literal");

    // Defaults apply only when no argument was typed.
    assert(expand(L"https://example.com/?q={argument default=\"fallback\"}", ctx) ==
           L"https://example.com/?q=cats%20%26%20dogs");
    Context emptyArg = ctx;
    emptyArg.argument.clear();
    assert(expand(L"https://example.com/?q={argument default=\"a b\"}", emptyArg) ==
           L"https://example.com/?q=a%20b");

    // Date placeholders.
    assert(expand(L"C:\\Notes\\{date}.md", ctx) == L"C:\\Notes\\2026-07-24.md");
    assert(expand(L"C:\\Notes\\{date format=\"dd/MM/yyyy\"}.md", ctx) == L"C:\\Notes\\24/07/2026.md");
    assert(expand(L"C:\\Notes\\{date format=\"yy-M-d\"}.md", ctx) == L"C:\\Notes\\26-7-24.md");
    assert(expand(L"C:\\Notes\\{time}.md", ctx) == L"C:\\Notes\\13:05.md");
    assert(expand(L"C:\\Notes\\{time format=\"hh:mm:ss\"}.md", ctx) == L"C:\\Notes\\01:05:09.md");
    assert(expand(L"C:\\Notes\\{datetime}.md", ctx) == L"C:\\Notes\\2026-07-24 13:05.md");
    assert(!expand(L"C:\\Notes\\{day}.md", ctx).empty());

    std::puts("quicklinks_test: all passed");
}
