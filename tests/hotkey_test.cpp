#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "../src/hotkey.h"

static bool is(const wchar_t* text, UINT mods, UINT vk) {
    auto k = hotkey::parse(text);
    return k && k->mods == mods && k->vk == vk;
}

int main() {
    assert(is(L"Alt+Space", MOD_ALT, VK_SPACE));
    assert(is(L"ctrl + alt + SPACE", MOD_CONTROL | MOD_ALT, VK_SPACE));
    assert(is(L"Control+Shift+K", MOD_CONTROL | MOD_SHIFT, 'K'));
    assert(is(L"Win+7", MOD_WIN, '7'));
    assert(is(L"F12", 0, VK_F12));
    assert(is(L"Ctrl+F24", MOD_CONTROL, VK_F24));
    assert(is(L"Ctrl++", MOD_CONTROL, VK_OEM_PLUS));  // US layout; "+" is the key when it ends the text

    hotkey::WinTap tap;
    for (UINT win : {VK_LWIN, VK_RWIN}) {
        assert(!tap.event(win, false));
        assert(!tap.event(win, true));
        assert(!tap.event(win, true));
        assert(tap.event(win, false));
        tap.event(win, true);
        tap.event('E', true);
        tap.event('E', false);
        tap.event(win, true);
        assert(!tap.event(win, false));
        tap.event(win, true, true);
        assert(!tap.event(win, false));
    }
    tap.event(VK_LWIN, true);
    tap.event(VK_RWIN, true);
    assert(!tap.event(VK_LWIN, false));
    assert(!tap.event(VK_RWIN, false));
    assert(!hotkey::parse(L"Win"));
    assert(!hotkey::parse(L""));
    assert(!hotkey::parse(L"Ctrl+Alt"));     // no key
    assert(!hotkey::parse(L"Ctrl+A+B"));     // two keys
    assert(!hotkey::parse(L"Ctrl+"));        // empty part
    assert(!hotkey::parse(L"Ctrl+F25"));
    assert(!hotkey::parse(L"Ctrl+F01"));
    assert(!hotkey::parse(L"Hyper+Space"));  // unknown name

    std::puts("hotkey_test: all passed");
}
