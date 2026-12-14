#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cwchar>
#include <string>
#include <unordered_set>
#include "../src/emoji.h"

using namespace emoji;

static const wchar_t* topFor(const std::wstring& q) {
    auto hits = search(q, match::text(q));
    assert(!hits.empty());
    return at(hits[0].index).glyph;
}

int main() {
    // Table integrity: every offset is in range, increasing, and holds glyph/name/keywords.
    assert(count() > 1500);
    uint32_t previous = 0;
    std::unordered_set<std::wstring> ids;
    bool sawZwj = false;
    for (uint32_t i = 0; i < count(); ++i) {
        uint32_t off = emoji_data::kOffsets[i];
        assert(off < emoji_data::kBlobSize && off >= previous);
        previous = off;
        Entry e = at(i);
        assert(e.glyph && *e.glyph);
        assert(e.name && *e.name);
        assert(e.keywords != nullptr);
        const wchar_t* end = e.keywords + wcslen(e.keywords);
        assert(end < emoji_data::kBlob + emoji_data::kBlobSize);
        // No skin-tone modifiers in the base table.
        for (const wchar_t* p = e.glyph; *p;) {
            uint32_t cp = (uint32_t)*p++;
            if (cp >= 0xD800 && cp <= 0xDBFF && *p) cp = 0x10000 + ((cp - 0xD800) << 10) + ((uint32_t)*p++ - 0xDC00);
            assert(cp < 0x1F3FB || cp > 0x1F3FF);
            if (cp == 0x200D) sawZwj = true;
        }
        std::wstring key = id(i);
        assert(key.starts_with(L"emoji:"));
        assert(glyphFromId(key) == e.glyph);
        assert(ids.insert(key).second);
    }
    assert(sawZwj);

    // Known lookups by name and by keyword.
    assert(std::wstring(topFor(L"grinning face")) == L"\U0001F600");
    assert(std::wstring(topFor(L"cat")) == L"\U0001F408");      // full name ranks first
    assert(std::wstring(topFor(L"cat face")) == L"\U0001F431");
    assert(std::wstring(topFor(L"kitten")) == L"\U0001F431");   // keyword
    assert(std::wstring(topFor(L"rocket")) == L"\U0001F680");
    assert(std::wstring(topFor(L"launch")) == L"\U0001F680");   // keyword
    assert(std::wstring(topFor(L":kitten:")) == L"\U0001F431"); // colon-wrapped query unwraps
    assert(search(L"", match::text(L"")).empty());
    assert(search(L"zzzzzz", match::text(L"zzzzzz")).empty());

    // The known emoji id is the codepoint in lowercase hex, and parsing is the inverse.
    for (uint32_t i = 0; i < count(); ++i)
        if (std::wstring(at(i).glyph) == L"\U0001F600") {
            assert(id(i) == L"emoji:1f600");
            assert(glyphFromId(L"emoji:1f600") == L"\U0001F600");
            assert(displayName(i) == L"Grinning face");
        }
    assert(glyphFromId(L"emoji:not-hex").empty());
    assert(glyphFromId(L"clip:foo").empty());

    // Recently used emoji come back most frecent first, and other ranking keys are ignored.
    ranking::Table visits;
    ranking::visit(visits, L"emoji:1f600", L"", 1000);
    ranking::visit(visits, L"emoji:1f602", L"", 1060);
    ranking::visit(visits, L"some.app", L"", 1000);
    auto rec = recent(visits, 1200);
    assert(rec.size() == 2);
    assert(std::wstring(at(rec[0]).glyph) == L"\U0001F602");
    assert(std::wstring(at(rec[1]).glyph) == L"\U0001F600");
    assert(recent(visits, 1e12).empty());  // long-decayed entries are not recent

    std::puts("emoji_test: all passed");
}
