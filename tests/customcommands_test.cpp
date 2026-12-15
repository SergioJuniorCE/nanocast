#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/customcommands.h"
#pragma comment(lib, "shell32")

using namespace customcommands;

static std::wstring parseSingle(const std::wstring& quoted) {
    std::wstring line = L"prog.exe " + quoted;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(line.c_str(), &argc);
    assert(argv && argc == 2);
    std::wstring result = argv[1];
    LocalFree(argv);
    return result;
}

int main() {
    const wchar_t raw[] = L"Open=C:\\Windows\\notepad.exe\0"
                          L"; comment\0"
                          L"# comment\0"
                          L" Echo = cmd.exe /d /c echo {query} \0"
                          L"Bang=!cmd.exe /k echo hi\0"
                          L"Equals=set X=a=b\0"
                          L"broken\0"
                          L"Empty=\0"
                          L"=no name\0"
                          L"echo=duplicate ignored\0";
    auto entries = parseSection(std::wstring(raw, sizeof raw / sizeof raw[0] - 1));
    assert(entries.size() == 4);
    assert(entries[0].name == L"Open" && entries[0].line == L"C:\\Windows\\notepad.exe");
    assert(entries[0].id == L"command:Open");
    assert(entries[1].name == L"Echo" && entries[1].line == L"cmd.exe /d /c echo {query}");
    assert(entries[2].name == L"Bang" && showsOutput(entries[2].line));
    assert(commandText(entries[2].line) == L"cmd.exe /k echo hi");
    assert(entries[3].name == L"Equals" && entries[3].line == L"set X=a=b");
    assert(parseSection(L"").empty());

    assert(hasPlaceholder(L"echo {query}"));
    assert(!hasPlaceholder(L"echo hi"));
    assert(hasPlaceholder(entries[1].line));

    std::wstring head, arg;
    assert(takeArgument(L"Echo hello world", L"echo", head, arg));
    assert(head == L"Echo" && arg == L"hello world");
    assert(takeArgument(L"Echo", L"echo", head, arg));
    assert(head == L"Echo" && arg.empty());
    assert(takeArgument(L"Echo   a  b ", L"Echo", head, arg));
    assert(arg == L"a  b");
    assert(takeArgument(L"My Cmd x", L"my cmd", head, arg));
    assert(head == L"My Cmd" && arg == L"x");
    assert(!takeArgument(L"Echoes x", L"echo", head, arg));
    assert(!takeArgument(L"Ech x", L"echo", head, arg));
    assert(!takeArgument(L"", L"echo", head, arg));

    // Quoting must round-trip through the Win32/C runtime command line parser.
    const std::wstring tricky[] = {
        L"", L"plain", L"with space", L"a\"b", L"a\\\"b", L"a\\b", L"C:\\a b\\c\\",
        L"\\\\server\\share", L"one\\\"two\"\\three", L"tab\there", L"\"quoted\"", L"back\\\\slash",
    };
    for (auto& value : tricky) assert(parseSingle(quoteArg(value)) == value);
    assert(quoteArg(L"") == L"\"\"");
    assert(quoteArg(L"a b") == L"\"a b\"");
    assert(quoteArg(L"a\"b") == L"\"a\\\"b\"");
    assert(quoteArg(L"a\\") == L"\"a\\\\\"");

    assert(expand(L"echo {query}", L"hi") == L"echo \"hi\"");
    assert(expand(L"echo {query}", L"") == L"echo ");
    assert(expand(L"!echo {query} {query}", L"a b") == L"echo \"a b\" \"a b\"");
    assert(expand(L"! notepad", L"ignored") == L"notepad");
    assert(expand(L"tool --q={query}", L"x\"y") == L"tool --q=\"x\\\"y\"");

    assert(scriptLine(L"C:\\s\\a.ps1", L".ps1") ==
           L"powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"C:\\s\\a.ps1\" {query}");
    assert(scriptLine(L"C:\\s\\a.cmd", L".CMD") == L"cmd.exe /d /c call \"C:\\s\\a.cmd\" {query}");
    assert(scriptLine(L"C:\\s\\a.bat", L".bat") == L"cmd.exe /d /c call \"C:\\s\\a.bat\" {query}");
    assert(scriptLine(L"C:\\s\\a.lnk", L".lnk") == L"cmd.exe /d /c start \"\" \"C:\\s\\a.lnk\" {query}");
    assert(scriptLine(L"C:\\s\\a.exe", L".exe") == L"\"C:\\s\\a.exe\" {query}");
    assert(expand(scriptLine(L"C:\\s\\a.exe", L".exe"), L"arg one") == L"\"C:\\s\\a.exe\" \"arg one\"");
    assert(expand(scriptLine(L"C:\\s\\a.exe", L".exe"), L"") == L"\"C:\\s\\a.exe\" ");

    // Folder scan: extensions filtered, sorted by name, ini commands win on collision.
    wchar_t temp[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, temp);
    assert(n > 0 && n < MAX_PATH);
    std::wstring dir = std::wstring(temp) + L"tinycast-customcommands-" + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(dir.c_str(), nullptr);
    auto touch = [&](const wchar_t* name) {
        HANDLE f = CreateFileW((dir + L"\\" + name).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        assert(f != INVALID_HANDLE_VALUE);
        CloseHandle(f);
    };
    touch(L"b tool.ps1");
    touch(L"A Script.CMD");
    touch(L"readme.txt");
    touch(L"noext");
    CreateDirectoryW((dir + L"\\sub.exe").c_str(), nullptr);
    auto scanned = scanFolder(dir);
    assert(scanned.size() == 2);
    assert(scanned[0].name == L"A Script" && scanned[0].id == L"command:A Script");
    assert(scanned[1].name == L"b tool" && scanned[1].line.find(L"powershell.exe") == 0);
    std::vector<Entry> merged = {Entry{L"a script", L"echo ini", L"command:a script"}};
    appendScripts(merged, dir);
    assert(merged.size() == 2 && merged[0].line == L"echo ini" && merged[1].name == L"b tool");
    DeleteFileW((dir + L"\\b tool.ps1").c_str());
    DeleteFileW((dir + L"\\A Script.CMD").c_str());
    DeleteFileW((dir + L"\\readme.txt").c_str());
    DeleteFileW((dir + L"\\noext").c_str());
    RemoveDirectoryW((dir + L"\\sub.exe").c_str());
    RemoveDirectoryW(dir.c_str());

    // Script output parsing: tail clipping keeps valid UTF-8, decoding normalises line breaks, lines are capped.
    assert(tailBytes("abcdef", 4) == "cdef");
    assert(tailBytes("abc", 10) == "abc");
    assert(tailBytes("", 4).empty());
    const std::string utf8 = "\xE4\xBD\xA0\xE5\xA5\xBD";  // two 3-byte characters
    assert(tailBytes(utf8, 3) == utf8.substr(3));
    assert(tailBytes(utf8, 4) == utf8.substr(3));  // cut inside the first character drops its tail bytes
    assert(tailBytes(utf8, 6) == utf8);
    auto outLines = prepareOutput("one\r\ntwo\n\nthree\n");
    assert(outLines.size() == 4 && outLines[0] == L"one" && outLines[1] == L"two" && outLines[2].empty() &&
           outLines[3] == L"three");
    assert(prepareOutput("").empty());
    assert(prepareOutput("\n").size() == 1 && prepareOutput("\n")[0].empty());
    assert(prepareOutput("\n\n").size() == 2 && prepareOutput("\n\n")[1].empty());
    auto clippedOut = prepareOutput("0123456789", 4);
    assert(clippedOut.size() == 1 && clippedOut[0] == L"6789");
    auto capped = prepareOutput("a\nb\nc\n", 100, 2);
    assert(capped.size() == 2 && capped[0] == L"b" && capped[1] == L"c");
    auto unicodeOut = prepareOutput(utf8 + "\n");
    assert(unicodeOut.size() == 1 && unicodeOut[0] == L"\u4F60\u597D");

    // Capturing a real hidden process: stdout is read, failures are reported, timeout terminates.
    auto captured = captureOutput(L"cmd.exe /d /c echo hello", L"", 4096, 5000);
    assert(captured.started && !captured.timedOut && captured.exitCode == 0);
    assert(captured.lines.size() == 1 && captured.lines[0] == L"hello");
    auto failedRun = captureOutput(L"Z:\\no\\such\\tinycast-missing.exe", L"", 4096, 1000);
    assert(!failedRun.started && !failedRun.error.empty());
    auto timedOut = captureOutput(L"ping.exe -n 10 127.0.0.1", L"", 4096, 150);
    assert(timedOut.started && timedOut.timedOut);

    std::puts("customcommands_test: all passed");
}
