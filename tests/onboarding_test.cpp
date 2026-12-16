// Onboarding state: page order, navigation, the marker file and fresh-profile detection.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include <windows.h>
#include "../src/onboarding.h"

static bool writeEmpty(const std::wstring& path, bool create) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, create ? CREATE_ALWAYS : OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    CloseHandle(file);
    return true;
}

int main() {
    using namespace onboarding;

    // Steps advance and clamp at the ends.
    assert(next(Step::Welcome) == Step::Import);
    assert(next(Step::Import) == Step::Shortcut);
    assert(next(Step::Shortcut) == Step::Shortcut);
    assert(previous(Step::Welcome) == Step::Welcome);
    assert(previous(Step::Shortcut) == Step::Import);
    assert(previous(Step::Import) == Step::Welcome);
    assert(isLast(Step::Shortcut) && !isLast(Step::Import) && !isLast(Step::Welcome));
    assert(showsSkip(Step::Import) && !showsSkip(Step::Welcome) && !showsSkip(Step::Shortcut));

    // Missing paths stay safe.
    assert(!hasOnboarded(L""));
    assert(!markOnboarded(L""));
    assert(!isFreshProfile(L"", L""));

    wchar_t temp[MAX_PATH] = L"";
    DWORD n = GetTempPathW(MAX_PATH, temp);
    assert(n > 0 && n < MAX_PATH);
    std::wstring dir = std::wstring(temp, n) + L"nanocast_onboarding_test_" + std::to_wstring(GetCurrentProcessId());
    std::wstring settings = dir + L"\\settings.ini";
    std::wstring marker = dir + L"\\onboarded";
    DeleteFileW(settings.c_str());
    DeleteFileW(marker.c_str());
    RemoveDirectoryW(dir.c_str());
    assert(CreateDirectoryW(dir.c_str(), nullptr));

    // Brand-new profile: no settings.ini and no marker.
    assert(!hasOnboarded(dir));
    assert(isFreshProfile(settings, dir));
    assert(needsOnboarding(settings, dir));
    // The first launch records a pending marker before writing the settings.ini template.
    assert(beginOnboarding(dir) && isOnboardingPending(dir));
    assert(writeEmpty(settings, true));
    assert(!isFreshProfile(settings, dir));
    // Quitting with the wizard still open leaves settings.ini and the pending marker: the next launch
    // asks for onboarding again from the start.
    assert(!hasOnboarded(dir));
    assert(needsOnboarding(settings, dir));
    // Closing the wizard writes the onboarded marker and clears the pending one.
    assert(finishOnboarding(dir));
    assert(hasOnboarded(dir) && !isOnboardingPending(dir));
    assert(!needsOnboarding(settings, dir));
    // Deleting settings.ini alone does not count as fresh once the marker exists.
    assert(DeleteFileW(settings.c_str()));
    assert(!isFreshProfile(settings, dir));
    assert(!needsOnboarding(settings, dir));
    // Fresh again only when both markers are gone (a wiped profile).
    assert(DeleteFileW(marker.c_str()));
    assert(!hasOnboarded(dir));
    assert(isFreshProfile(settings, dir));
    assert(needsOnboarding(settings, dir));
    // An existing profile without a marker (every v0.2.1 install) is not fresh and does not auto-open,
    // but finishing a wizard opened from the tray or Settings still writes the marker.
    assert(writeEmpty(settings, true));
    assert(!isFreshProfile(settings, dir));
    assert(!needsOnboarding(settings, dir));
    assert(finishOnboarding(dir) && hasOnboarded(dir));
    assert(!needsOnboarding(settings, dir));

    DeleteFileW(settings.c_str());
    DeleteFileW(marker.c_str());
    DeleteFileW((dir + L"\\onboarding-pending").c_str());
    RemoveDirectoryW(dir.c_str());
    std::puts("onboarding tests passed");
    return 0;
}
