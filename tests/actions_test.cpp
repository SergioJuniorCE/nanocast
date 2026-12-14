#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cwchar>
#include <vector>
#include "../src/actions.h"

using namespace actions;

static void checkList(const std::vector<Item>& items, const std::vector<Id>& ids, size_t minItems) {
    assert(items.size() >= minItems);
    bool seen[26] = {};
    for (size_t i = 0; i < items.size(); ++i) {
        assert(items[i].label && *items[i].label);
        if (i < ids.size()) assert(items[i].id == ids[i]);
        const wchar_t* amp = std::wcschr(items[i].label, L'&');
        assert(amp && amp[1]);
        wchar_t c = amp[1];
        int slot = c >= L'a' && c <= L'z' ? c - L'a' : c >= L'A' && c <= L'Z' ? c - L'A' : -1;
        assert(slot >= 0 && !seen[slot]);  // each label has a distinct accelerator
        seen[slot] = true;
    }
}

int main() {
    checkList(itemsFor(Kind::App, true, true),
              {Id::Open, Id::RunAsAdmin, Id::OpenFileLocation, Id::CopyName, Id::CopyAppId}, 5);
    checkList(itemsFor(Kind::App, false, false), {Id::Open, Id::CopyName, Id::CopyAppId}, 3);
    checkList(itemsFor(Kind::App, true, false), {Id::Open, Id::RunAsAdmin, Id::CopyName, Id::CopyAppId}, 4);
    checkList(itemsFor(Kind::App, false, true), {Id::Open, Id::OpenFileLocation, Id::CopyName, Id::CopyAppId}, 4);

    checkList(itemsFor(Kind::Answer), {Id::CopyAnswer, Id::CopyAnswerGrouped}, 2);
    checkList(itemsFor(Kind::ClipboardCommand), {Id::Open}, 1);
    checkList(itemsFor(Kind::Window), {Id::CloseWindow, Id::MinimizeWindow}, 2);
    checkList(itemsFor(Kind::Clip), {Id::Paste, Id::Copy, Id::TogglePin, Id::DeleteEntry}, 4);
    checkList(itemsFor(Kind::Clip, false, false, true), {Id::Paste, Id::Copy, Id::TogglePin, Id::DeleteEntry}, 4);
    auto plain = [](const wchar_t* label) {
        std::wstring out;
        for (; *label; ++label)
            if (*label != L'&') out += *label;
        return out;
    };
    assert(plain(itemsFor(Kind::Clip)[2].label) == L"Pin");
    assert(plain(itemsFor(Kind::Clip, false, false, true)[2].label) == L"Unpin");

    // An app's available shell verbs decide which two entries exist; store apps have neither.
    assert(itemsFor(Kind::App).size() == 3);
    assert(itemsFor(Kind::App, true, true).size() == 5);

    std::puts("actions_test: all passed");
}
