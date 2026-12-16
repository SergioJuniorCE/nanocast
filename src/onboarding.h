// Onboarding state: page order, navigation and the first-run marker. Pure logic plus two file
// checks, so the window in onboardingui.h and the tests share one definition. AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <string>

namespace onboarding {

enum class Step : int { Welcome = 0, Import = 1, Shortcut = 2 };
inline constexpr int kStepCount = 3;
inline constexpr wchar_t kMarkerName[] = L"onboarded";
inline constexpr wchar_t kPendingName[] = L"onboarding-pending";

inline std::wstring markerPath(const std::wstring& dataDir) {
    return dataDir.empty() ? std::wstring() : dataDir + L"\\" + kMarkerName;
}

inline std::wstring pendingPath(const std::wstring& dataDir) {
    return dataDir.empty() ? std::wstring() : dataDir + L"\\" + kPendingName;
}

inline bool createMarker(const std::wstring& path) {
    if (path.empty()) return false;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    CloseHandle(file);
    return true;
}

inline bool fileExists(const std::wstring& path) {
    return !path.empty() && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

// Upstream keeps the first-run marker as a file, not a setting, so deleting settings.ini is not enough
// to make the wizard appear again.
inline bool hasOnboarded(const std::wstring& dataDir) { return fileExists(markerPath(dataDir)); }
inline bool markOnboarded(const std::wstring& dataDir) { return createMarker(markerPath(dataDir)); }

// The pending marker remembers a first run that began but did not close the wizard. The settings.ini
// template is written on that same first launch, so without it quitting halfway would look like an
// existing install on the next launch.
inline bool isOnboardingPending(const std::wstring& dataDir) { return fileExists(pendingPath(dataDir)); }
inline bool beginOnboarding(const std::wstring& dataDir) { return createMarker(pendingPath(dataDir)); }

inline bool finishOnboarding(const std::wstring& dataDir) {
    bool marked = markOnboarded(dataDir);
    if (!dataDir.empty()) DeleteFileW(pendingPath(dataDir).c_str());
    return marked;
}

// A brand-new profile is one with no settings.ini before the first-launch template is written and no marker.
// Existing installs already have settings.ini, so updates never interrupt them with the wizard.
inline bool isFreshProfile(const std::wstring& settingsPath, const std::wstring& dataDir) {
    if (settingsPath.empty()) return false;
    if (fileExists(settingsPath)) return false;
    return !hasOnboarded(dataDir);
}

// Should the wizard open automatically on this launch? True for a brand-new profile and for a first-run
// profile whose wizard was left open when the app quit (pending marker, no onboarded marker yet).
inline bool needsOnboarding(const std::wstring& settingsPath, const std::wstring& dataDir) {
    if (settingsPath.empty() || dataDir.empty()) return false;
    if (hasOnboarded(dataDir)) return false;
    if (!fileExists(settingsPath)) return true;
    return isOnboardingPending(dataDir);
}

inline Step next(Step step) {
    int value = static_cast<int>(step);
    return value + 1 < kStepCount ? static_cast<Step>(value + 1) : step;
}

inline Step previous(Step step) {
    int value = static_cast<int>(step);
    return value > 0 ? static_cast<Step>(value - 1) : step;
}

inline bool isLast(Step step) { return step == Step::Shortcut; }

// The import page is the only optional page; its Skip button moves on to the shortcut page.
inline bool showsSkip(Step step) { return step == Step::Import; }

}  // namespace onboarding
