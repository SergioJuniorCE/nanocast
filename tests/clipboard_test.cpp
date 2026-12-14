#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "../src/clipboard.h"

using namespace clip;

int main() {
    History h;
    assert(h.add(L"first", 1));
    assert(h.add(L"second", 2));
    assert(!h.add(L"  \r\n ", 3));                       // blank
    assert(!h.add(std::wstring(kMaxChars + 1, L'x'), 3));  // too long to hold
    assert(h.entries.size() == 2 && h.entries[0].text == L"second");

    // Copying something again moves it back on top instead of adding a second row.
    assert(h.add(L"first", 4));
    assert(h.entries.size() == 2 && h.entries[0].text == L"first" && h.entries[0].copiedAt == 4);

    // The oldest falls off past the cap.
    History full;
    for (int i = 0; i < (int)kMaxEntries + 5; ++i) full.add(std::to_wstring(i), i);
    assert(full.entries.size() == kMaxEntries && full.entries.back().text == L"5");

    // Search is newest first, case- and accent-blind, and an empty query lists everything.
    History s;
    s.add(L"Café au lait", 1);
    s.add(L"git commit -m", 2);
    s.add(L"CAFE order", 3);
    auto hits = search(s, L"cafe", 10);
    assert(hits.size() == 2 && s.entries[hits[0]].text == L"CAFE order" && s.entries[hits[1]].text == L"Café au lait");
    assert(search(s, L"", 2).size() == 2);
    assert(search(s, L"zzz", 10).empty());

    assert(preview(L"\n\n  hello \t\r\n  world  ") == L"hello world");
    assert(age(0, 30) == L"Just now" && age(0, 7200) == L"2 hr ago");

    // An encrypted round trip, and a truncated file keeps the entries before the cut.
    wchar_t dir[MAX_PATH];
    GetTempPathW(MAX_PATH, dir);
    std::wstring path = std::wstring(dir) + L"tinycast_clipboard_test.bin";
    assert(save(s, path));
    History back = load(path);
    DeleteFileW(path.c_str());
    assert(back.entries.size() == 3 && back.entries[2].text == L"Café au lait" && back.entries[0].copiedAt == 3);
    auto bytes = serialize(s);
    assert(deserialize(bytes.data(), bytes.size() - 1).entries.size() == 2);
    assert(load(L"Z:\\does\\not\\exist").entries.empty());

    std::puts("clipboard_test: all passed");
}
