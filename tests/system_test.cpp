#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include "../src/system.h"

using namespace sys;

static const Action* find(const wchar_t* id) {
    for (const Action& a : kActions)
        if (std::wcscmp(a.id, id) == 0) return &a;
    return nullptr;
}

int main() {
    // [General] confirmSystemCommands: confirmations are on unless explicitly turned off.
    assert(confirmEnabled(L""));
    assert(confirmEnabled(L"   "));
    assert(confirmEnabled(L"1"));
    assert(confirmEnabled(L"on"));
    assert(!confirmEnabled(L"0"));
    assert(!confirmEnabled(L"off"));
    assert(!confirmEnabled(L" OFF "));
    assert(!confirmEnabled(L"False"));
    assert(!confirmEnabled(L"no"));

    // 1 is light, 0 is dark; toggling flips between the two.
    assert(flippedTheme(0) == 1);
    assert(flippedTheme(1) == 0);
    assert(flippedTheme(2) == 0);

    // VolumeLevel: 20 steps of 5%, rounded from the nearest line.
    auto close = [](double a, double b) { return std::fabs(a - b) < 1e-9; };
    assert(close(volume::clamped(-1.0), 0.0));
    assert(close(volume::clamped(2.0), 1.0));
    assert(close(volume::clamped(0.4), 0.4));
    assert(close(volume::stepped(0.5, true), 0.55));
    assert(close(volume::stepped(0.5, false), 0.45));
    assert(close(volume::stepped(0.0, false), 0.0));
    assert(close(volume::stepped(0.0, true), 0.05));
    assert(close(volume::stepped(1.0, true), 1.0));
    assert(close(volume::stepped(0.02, true), 0.05));  // 0.4 rounds to 0, then up one
    assert(close(volume::stepped(0.52, true), 0.55));  // 10.4 rounds to 10, then up one
    assert(close(volume::stepped(0.53, false), 0.5));  // 10.6 rounds to 11, then down one

    // Command catalog: every entry has a name, id, handlers, and unique keys.
    constexpr size_t kCount = std::size(kActions);
    assert(kCount == 14);
    for (size_t i = 0; i < kCount; ++i) {
        const Action& a = kActions[i];
        assert(a.name && *a.name);
        assert(a.id && *a.id);
        assert(std::wcsncmp(a.id, L"nanocast:", 9) == 0);
        assert(a.run && a.enabled);
        for (size_t j = i + 1; j < kCount; ++j) {
            assert(std::wcscmp(a.id, kActions[j].id) != 0);
            assert(std::wcscmp(a.name, kActions[j].name) != 0);
        }
    }
    assert(find(L"nanocast:lock-screen"));
    assert(find(L"nanocast:sleep"));
    assert(find(L"nanocast:hibernate"));
    assert(find(L"nanocast:empty-recycle-bin"));
    assert(find(L"nanocast:show-desktop"));
    assert(find(L"nanocast:toggle-mute"));
    assert(find(L"nanocast:volume-up"));
    assert(find(L"nanocast:volume-down"));
    assert(find(L"nanocast:toggle-dark-mode"));
    assert(find(L"nanocast:open-windows-settings"));
    assert(find(L"nanocast:turn-off-display"));

    // Only destructive actions confirm, and each confirmation has copy; the others never ask.
    auto confirms = [](const wchar_t* id) {
        return std::wcscmp(id, L"nanocast:shut-down") == 0 || std::wcscmp(id, L"nanocast:restart") == 0 ||
               std::wcscmp(id, L"nanocast:sign-out") == 0 || std::wcscmp(id, L"nanocast:empty-recycle-bin") == 0;
    };
    for (const Action& a : kActions) {
        assert(a.confirms == confirms(a.id));
        if (a.confirms) {
            assert(a.confirmTitle && *a.confirmTitle);
            assert(a.confirmMessage && *a.confirmMessage);
        } else {
            assert(!a.confirmTitle && !a.confirmMessage);
        }
    }

    // Confirmation state defaults on and can be switched off as settings.ini asks.
    setConfirm(true);
    assert(g_confirm);
    setConfirm(confirmEnabled(L"0"));
    assert(!g_confirm);
    setConfirm(confirmEnabled(L"1"));
    assert(g_confirm);

    std::puts("system_test: all passed");
}
