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
              {Id::Open, Id::RunAsAdmin, Id::OpenFileLocation, Id::CopyName, Id::CopyAppId, Id::Uninstall}, 6);
    checkList(itemsFor(Kind::App, false, false), {Id::Open, Id::CopyName, Id::CopyAppId, Id::Uninstall}, 4);
    checkList(itemsFor(Kind::App, true, false),
              {Id::Open, Id::RunAsAdmin, Id::CopyName, Id::CopyAppId, Id::Uninstall}, 5);
    checkList(itemsFor(Kind::App, false, true),
              {Id::Open, Id::OpenFileLocation, Id::CopyName, Id::CopyAppId, Id::Uninstall}, 5);

    checkList(itemsFor(Kind::Answer), {Id::CopyAnswer, Id::CopyAnswerGrouped}, 2);
    checkList(itemsFor(Kind::File), {Id::Open, Id::OpenFileLocation, Id::CopyPath}, 3);
    checkList(itemsFor(Kind::ClipboardCommand), {Id::Open}, 1);
    checkList(itemsFor(Kind::Window), {Id::CloseWindow, Id::MinimizeWindow}, 2);
    checkList(itemsFor(Kind::Emoji), {Id::Paste, Id::Copy}, 2);
    checkList(itemsFor(Kind::Layout), {Id::DeleteLayout}, 1);
    checkList(itemsFor(Kind::Room),
              {Id::EnterRoom, Id::NextLayout, Id::RememberArrangement, Id::ChooseWindows, Id::DeleteRoom}, 5);
    checkList(itemsFor(Kind::Note), {Id::Open, Id::CopyContents, Id::DeleteNote}, 3);
    checkList(itemsFor(Kind::Dictionary), {Id::CopyWord, Id::CopyDefinition}, 2);
    checkList(itemsFor(Kind::McpTool), {Id::CopyToolName}, 1);
    checkList(itemsFor(Kind::Clip), {Id::Paste, Id::Copy, Id::TogglePin, Id::DeleteEntry}, 4);
    checkList(itemsFor(Kind::Clip, false, false, true), {Id::Paste, Id::Copy, Id::TogglePin, Id::DeleteEntry}, 4);
    checkList(itemsFor(Kind::Calendar, false, false, false, true), {Id::JoinMeeting, Id::CopyMeetingLink}, 2);
    assert(itemsFor(Kind::Calendar).empty());
    auto plain = [](const wchar_t* label) {
        std::wstring out;
        for (; *label; ++label)
            if (*label != L'&') out += *label;
        return out;
    };
    assert(plain(itemsFor(Kind::Layout)[0].label) == L"Delete layout");
    assert(plain(itemsFor(Kind::Clip)[2].label) == L"Pin");
    assert(plain(itemsFor(Kind::Clip, false, false, true)[2].label) == L"Unpin");

    // An app's available shell verbs decide which two entries exist; store apps have neither.

    // The owner-drawn menu shows and answers the '&' letter; "&&" is a literal ampersand.
    assert(theme::mnemonic(L"Open &file location") == L'F');
    assert(theme::mnemonic(L"Copy && &paste") == L'P');
    assert(theme::mnemonic(L"Copy && paste") == 0);
    assert(theme::mnemonic(L"No key") == 0);
    assert(itemsFor(Kind::App).size() == 4);
    assert(itemsFor(Kind::App, true, true).size() == 6);

    std::vector<UninstallEntry> entries = {
        {L"Visual Studio Code", L"C:\\Program Files\\Microsoft VS Code",
         L"\"C:\\Program Files\\Microsoft VS Code\\unins000.exe\" /s"},
        {L"Windows Terminal", L"", L""},  // no UninstallString: skipped
        {L"Notepad++", L"C:\\Program Files\\Notepad++\\", L"C:\\Program Files\\Notepad++\\uninstall.exe"},
        {L"Notepad", L"C:\\Program Files (x86)\\Notepad", L"uninstall.exe"},
    };
    assert(findUninstallEntry(entries, L"  visual studio code ") == 0);
    assert(findUninstallEntry(entries, L"WINDOWS TERMINAL") == -1);
    assert(findUninstallEntry(entries, L"Notepad++") == 2);
    assert(findUninstallEntry(entries, L"Notepad") == 3);
    assert(findUninstallEntry(entries, L"unknown") == -1);
    assert(findUninstallEntry(entries, L"", L"C:\\Program Files\\Notepad++\\bin") == 2);
    assert(findUninstallEntry(entries, L"something else", L"C:/Program Files/Microsoft VS Code/Code.exe") == 0);
    assert(findUninstallEntry(entries, L"x", L"C:\\Program Files\\Notepad++Extra") == -1);

    // The longest InstallLocation wins, unless the display name matches outright.
    std::vector<UninstallEntry> nested = {
        {L"A", L"C:\\App", L"a.exe"},
        {L"B", L"C:\\App\\Sub", L"b.exe"},
    };
    assert(findUninstallEntry(nested, L"x", L"C:\\App\\Sub\\bin") == 1);
    assert(findUninstallEntry(nested, L"x", L"C:\\App\\Other") == 0);
    assert(findUninstallEntry(nested, L"a", L"C:\\App\\Sub\\bin") == 0);
    assert(findUninstallEntry({}, L"x") == -1);

    assert(isPackagedAppId(L"Microsoft.WindowsTerminal_8wekyb3d8bbwe!App"));
    assert(!isPackagedAppId(L"Microsoft.AutoGenerated.{ABC}"));
    assert(!isPackagedAppId(L"Chrome"));

    std::puts("actions_test: all passed");
}
