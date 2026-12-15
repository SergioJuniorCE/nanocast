#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/listeditors.h"

using namespace listeditors;

static bool contains(const std::wstring& text, const std::wstring& needle) {
    return text.find(needle) != std::wstring::npos;
}

int main() {
    // Reading a section keeps order and skips comments, blanks and malformed lines.
    {
        std::wstring ini = L"; top comment\r\n[General]\r\nhotkey=Alt+Space\r\n\r\n[Aliases]\r\n"
                           L"; alias comment\r\nvs = Visual Studio Code\r\ncode=nanocast:clipboard\r\n"
                           L"broken\r\n; trailing\r\n\r\n[Quicklinks]\r\nGoogle=https://example.com/?q={query}\r\n";
        auto aliases = readSection(ini, L"Aliases");
        assert(aliases.size() == 2);
        assert(aliases[0].first == L"vs" && aliases[0].second == L"Visual Studio Code");
        assert(aliases[1].first == L"code" && aliases[1].second == L"nanocast:clipboard");
        assert(readSection(ini, L"Missing").empty());
    }

    // Replacing one section keeps comments, other sections, unknown keys and their order.
    {
        std::wstring ini =
            L"; top comment\r\n[General]\r\nunknownKey=keep me\r\nhotkey=Alt+Space\r\n\r\n"
            L"[Aliases]\r\n; alias comment\r\naa=old\r\nbb=old2\r\n\r\n"
            L"[Other]\r\nz=last\r\nx=first\r\n\r\n"
            L"[Quicklinks]\r\n; quicklink comment\r\nOld=https://old.example/?a=b&c=d\r\n"
            L"Keep=C:\\My Docs\\file.txt\r\n";
        std::vector<Entry> aliases{{L"bb", L"new2"}, {L"aa", L"new1"}, {L"caf\u00e9", L"Notepad"}};
        std::wstring updated = replaceSection(ini, L"Aliases", aliases);
        assert(updated.rfind(L"; top comment\r\n", 0) == 0);
        assert(contains(updated, L"; alias comment\r\n"));
        assert(contains(updated, L"[General]\r\nunknownKey=keep me\r\nhotkey=Alt+Space\r\n"));
        assert(contains(updated, L"[Other]\r\nz=last\r\nx=first\r\n"));
        // Untouched Quicklinks section is byte-for-byte identical, including '=' in the URL.
        assert(contains(updated, L"[Quicklinks]\r\n; quicklink comment\r\nOld=https://old.example/?a=b&c=d\r\n"
                                  L"Keep=C:\\My Docs\\file.txt\r\n"));
        auto readBack = readSection(updated, L"Aliases");
        assert(readBack == aliases);
        std::wstring aliasSection = L"bb=new2";
        aliasSection.push_back(L'\0');
        aliasSection += L"aa=new1";
        aliasSection.push_back(L'\0');
        assert(userlists::parseAliases(aliasSection).size() == 2);
        assert(contains(updated, L"caf\u00e9=Notepad\r\n"));

        // Empty list removes the section's entries but keeps its comment and other keys.
        std::wstring cleared = replaceSection(ini, L"Aliases", {});
        assert(readSection(cleared, L"Aliases").empty());
        assert(contains(cleared, L"; alias comment\r\n"));
        assert(contains(cleared, L"unknownKey=keep me\r\n"));

        // A missing section is appended without touching the rest.
        std::wstring added = replaceSection(L"[General]\r\nx=y\r\n", L"Quicklinks",
                                            {{L"Caf\u00e9", L"https://example.com/?x=1&y={query}"}});
        auto q = readSection(added, L"Quicklinks");
        assert(q.size() == 1 && q[0].first == L"Caf\u00e9");
        assert(q[0].second == L"https://example.com/?x=1&y={query}");
        assert(contains(added, L"[General]\r\nx=y\r\n"));
        assert(quicklinks::parse(L"Caf\u00e9=https://example.com/?x=1&y={query}\0")[0].second ==
               L"https://example.com/?x=1&y={query}");
    }

    // Name validation: non-empty, no '=', no newlines, no comment marker, unique case-insensitively.
    {
        std::vector<Entry> entries{{L"Google", L"https://google.com"}, {L"caf\u00e9", L"Notepad"}};
        assert(validateName(L"", entries) == L"Enter a name.");
        assert(validateName(L"   \t ", entries) == L"Enter a name.");
        assert(!validateName(L"bad=name", entries).empty());
        assert(!validateName(L"line\nbreak", entries).empty());
        assert(!validateName(L"line\rbreak", entries).empty());
        assert(!validateName(L";comment", entries).empty());
        assert(!validateName(L"#hashed", entries).empty());
        assert(!validateName(L"google", entries).empty());
        assert(!validateName(L"GOOGLE", entries).empty());
        assert(validateName(L"new name", entries).empty());
        assert(validateName(L"\u00dcber", entries).empty());
        // Editing a row may change only its case.
        assert(validateName(L"google", entries, 0).empty());
        assert(!validateName(L"google", entries, 1).empty());
        assert(validateName(L"  Google  ", entries, 0).empty());
    }

    // Target validation: required and single-line; '=' is allowed in URLs and targets.
    {
        assert(validateAliasTarget(L"") == L"Enter an app name, app ID, or command ID.");
        assert(validateAliasTarget(L"   ").size() > 0);
        assert(validateAliasTarget(L"Notepad").empty());
        assert(validateAliasTarget(L"nanocast:clipboard").empty());
        assert(!validateAliasTarget(L"a\nb").empty());
        assert(validateQuicklinkTarget(L"https://example.com/?q=a=b&x={query}").empty());
        assert(validateQuicklinkTarget(L"C:\\My Docs\\a=b.txt").empty());
        assert(validateQuicklinkTarget(L"").size() > 0);
        assert(!validateQuicklinkTarget(L"line\r\nbreak").empty());
        assert(targetKnown(L"notepad", {L"Notepad", L"nanocast:clipboard"}));
        assert(targetKnown(L"NANOCAST:CLIPBOARD", {L"Notepad", L"nanocast:clipboard"}));
        assert(!targetKnown(L"Unknown", {L"Notepad"}));
        assert(!targetKnown(L"", {L"Notepad"}));
    }

    // Shape warning for quicklink targets (warning only; valid targets stay accepted).
    {
        assert(looksLikeQuicklinkTarget(L"https://example.com/?q={query}"));
        assert(looksLikeQuicklinkTarget(L"http://localhost:8080/x"));
        assert(looksLikeQuicklinkTarget(L"mailto:someone@example.com"));
        assert(looksLikeQuicklinkTarget(L"example.com"));
        assert(looksLikeQuicklinkTarget(L"example.com/path?q=1"));
        assert(looksLikeQuicklinkTarget(L"C:\\Users\\me\\Notes"));
        assert(looksLikeQuicklinkTarget(L"C:/Users/me/Notes"));
        assert(looksLikeQuicklinkTarget(L"\\\\server\\share\\file.txt"));
        assert(looksLikeQuicklinkTarget(L"file:///C:/Docs/x"));
        assert(looksLikeQuicklinkTarget(L"{query}"));
        assert(!looksLikeQuicklinkTarget(L"not a link"));
        assert(!looksLikeQuicklinkTarget(L"justwords"));
        assert(!looksLikeQuicklinkTarget(L""));
        assert(validateQuicklinkTarget(L"not a link").empty());  // still allowed, only warned about
    }

    // File round trip through a temp settings.ini: unicode, '=' in URLs, comments and other sections.
    {
        wchar_t tempDir[MAX_PATH];
        DWORD n = GetTempPathW(MAX_PATH, tempDir);
        assert(n > 0 && n < MAX_PATH);
        std::wstring path = std::wstring(tempDir) + L"listeditors_test_" + std::to_wstring(GetCurrentProcessId()) + L".ini";
        DeleteFileW(path.c_str());
        std::wstring original =
            L"; nanocast test file\r\n[General]\r\ncomment=kept\r\nhotkey=Alt+Space\r\n\r\n"
            L"[Aliases]\r\n; aliases comment\r\nvs=Visual Studio Code\r\n\r\n"
            L"[Quicklinks]\r\n; quicklinks comment\r\nSearch=https://example.com/search?q={query}&lang=en\r\n";
        assert(writeSettingsText(path, original));
        assert(saveSection(path, L"Aliases", {{L"vs", L"Notepad"}, {L"caf\u00e9", L"nanocast:clipboard"}}));
        assert(saveSection(path, L"Quicklinks",
                           {{L"Search", L"https://example.com/search?q={query}&lang=en"},
                            {L"\u65e5\u672c", L"C:\\Users\\me\\Docs"}}));
        std::wstring saved;
        assert(readSettingsText(path, saved));
        assert(contains(saved, L"; nanocast test file\r\n"));
        assert(contains(saved, L"comment=kept\r\n"));
        assert(contains(saved, L"; quicklinks comment\r\n"));
        assert(readSection(saved, L"Aliases").size() == 2);
        assert(readSection(saved, L"Aliases")[1].first == L"caf\u00e9");
        assert(readSection(saved, L"Quicklinks")[0].second == L"https://example.com/search?q={query}&lang=en");
        assert(readSection(saved, L"Quicklinks")[1].first == L"\u65e5\u672c");
        // Win32 profile API sees the saved aliases through the same path the app reads.
        wchar_t buf[256] = L"";
        GetPrivateProfileStringW(L"Aliases", L"caf\u00e9", L"", buf, 256, path.c_str());
        assert(std::wstring(buf) == L"nanocast:clipboard");
        // Reading a missing file yields empty text so save can create it.
        std::wstring missing = path + L".missing";
        DeleteFileW(missing.c_str());
        std::wstring empty;
        assert(readSettingsText(missing, empty) && empty.empty());
        DeleteFileW(path.c_str());
        DeleteFileW(missing.c_str());
    }

    wprintf(L"listeditors tests passed\n");
    return 0;
}
