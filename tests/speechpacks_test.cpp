#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "../src/listeditorsui.h"
#include "../src/settingsui.h"

using namespace settingsui;

// A short-lived child stands in for DISM. No elevation, downloads or settings writes.
int wmain(int argc, wchar_t** argv) {
    if (argc > 1) {
        Sleep(300);
        return wcscmp(argv[1], L"success") == 0 ? ERROR_SUCCESS : ERROR_SUCCESS_REBOOT_REQUIRED;
    }
    assert(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    int failures = 0;
    for (bool close : {false, true}) {
        assert(ensureWindow());
        assert(GetDlgItem(g->hwnd, kShowWelcome) == g->showWelcome);
        assert(GetDlgItem(g->hwnd, kSpeechPack) == g->speechPack);
        selectTab(kPageFeatures);
        const std::wstring tag = close ? L"es-MX" : L"es-ES";
        SetWindowTextW(g->dictationLanguage, tag.c_str());
        g->availableSpeech.emplace(); // Simulate the list before the language becomes available.
        STARTUPINFOW si{sizeof si};
        PROCESS_INFORMATION pi{};
        wchar_t args[64]{};
        wcscpy_s(args, close ? L"speechpacks_test reboot" : L"speechpacks_test success");
        assert(CreateProcessW(argv[0], args, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi));
        CloseHandle(pi.hThread);
        g_install.process = pi.hProcess;
        g_install.tag = tag;
        updateSpeechPack(false);
        assert(windowText(g->speechPack) == L"Installing...");
        if (close) closeRequested();

        auto end = GetTickCount64() + 3000;
        while (g_install.process && GetTickCount64() < end) {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            Sleep(20);
        }
        printf("Settings %s: %s\n", close ? "closed" : "open", g_install.process ? "still waiting" : "finished");
        if (g_install.process) {
            ++failures;
            assert(g_install.poll());
        }
        const DWORD expected = close ? ERROR_SUCCESS_REBOOT_REQUIRED : ERROR_SUCCESS;
        assert(g_install.result == expected);
        if (!close) {
            // The timer must update the button without another user action or refresh.
            assert(windowText(g->speechPack) == L"Installed");
            assert(!IsWindowEnabled(g->speechPack));
            // The WinRT list can remain stale in the process that started DISM.
            g->availableSpeech.emplace();
            updateSpeechPack(false);
            printf("After success with stale language list: %ls\n", windowText(g->speechPack).c_str());
            if (windowText(g->speechPack) != L"Installed" || IsWindowEnabled(g->speechPack)) return 2;
        }
        assert(!g_packTimer);
        if (close) {
            assert(ensureWindow());
            selectTab(kPageFeatures);
            SetWindowTextW(g->dictationLanguage, tag.c_str());
            g->availableSpeech.emplace();
            updateSpeechPack(false);
            assert(windowText(g->speechPack) == L"Restart needed");
        }
        if (g) {
            assert(windowText(g->speechPack) != L"Installing...");
            closeRequested();
        }
    }
    CoUninitialize();
    return failures;
}
