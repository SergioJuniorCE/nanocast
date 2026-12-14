#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/bindings.h"

struct TestApp {
    std::wstring name, id;
};

int main() {
    const wchar_t raw[] = L"Ctrl+Alt+T=Windows Terminal\0"
                          L"; comment\0"
                          L" Ctrl+Alt+C = tinycast:clipboard \0"
                          L"badline\0"
                          L"Hyper+Space=Notepad\0"
                          L"Ctrl+F5=\0"
                          L"Ctrl+Shift+N=My=App\0";
    auto parsed = bindings::parseSection(std::wstring(raw, sizeof raw / sizeof raw[0] - 1));
    assert(parsed.bindings.size() == 3);
    assert(parsed.bindings[0].hotkeyText == L"Ctrl+Alt+T");
    assert(parsed.bindings[0].target == L"Windows Terminal");
    assert(parsed.bindings[0].key.mods == (MOD_CONTROL | MOD_ALT));
    assert(parsed.bindings[0].key.vk == 'T');
    assert(parsed.bindings[1].hotkeyText == L"Ctrl+Alt+C");
    assert(parsed.bindings[1].target == L"tinycast:clipboard");
    assert(parsed.bindings[2].target == L"My=App");  // only the first '=' separates
    assert(parsed.invalid.size() == 3);
    assert(parsed.invalid[0] == L"badline");
    assert(parsed.invalid[1] == L"Hyper+Space=Notepad");
    assert(parsed.invalid[2] == L"Ctrl+F5=");

    assert(bindings::parseSection(L"").bindings.empty());
    auto single = bindings::parseSection(L"Alt+1=Notepad");
    assert(single.bindings.size() == 1);
    assert(single.invalid.empty());

    std::vector<TestApp> apps = {
        {L"Windows Terminal", L"Microsoft.WindowsTerminal_8wekyb3d8bbwe!App"},
        {L"Notepad", L"notepad-id"},
    };
    std::vector<std::wstring> commands = {L"tinycast:clipboard"};

    auto r = bindings::resolve(L"notepad-id", apps, commands);
    assert(r.kind == bindings::Resolved::Kind::App && r.app == 1);
    r = bindings::resolve(L"tinycast:clipboard", apps, commands);
    assert(r.kind == bindings::Resolved::Kind::Command && r.command == L"tinycast:clipboard");
    r = bindings::resolve(L"windows terminal", apps, commands);
    assert(r.kind == bindings::Resolved::Kind::App && r.app == 0);
    r = bindings::resolve(L"Windows Term", apps, commands);
    assert(r.kind == bindings::Resolved::Kind::None);
    r = bindings::resolve(L"missing", apps, commands);
    assert(r.kind == bindings::Resolved::Kind::None);

    // Saved layout ids resolve like any other command id for [Hotkeys].
    std::vector<std::wstring> withLayout = {L"tinycast:clipboard", L"layout:Office"};
    r = bindings::resolve(L"layout:Office", apps, withLayout);
    assert(r.kind == bindings::Resolved::Kind::Command && r.command == L"layout:Office");
    r = bindings::resolve(L"layout:Missing", apps, withLayout);
    assert(r.kind == bindings::Resolved::Kind::None);

    // An exact app ID beats a command ID of the same text.
    std::vector<TestApp> idWins = {{L"Other", L"tinycast:clipboard"}};
    r = bindings::resolve(L"tinycast:clipboard", idWins, commands);
    assert(r.kind == bindings::Resolved::Kind::App && r.app == 0);
    // A command ID beats an app name of the same text.
    std::vector<TestApp> commandWins = {{L"tinycast:clipboard", L"other-id"}};
    r = bindings::resolve(L"tinycast:clipboard", commandWins, commands);
    assert(r.kind == bindings::Resolved::Kind::Command);

    std::puts("bindings_test: all passed");
}
