// Windows system commands, ported from Tinycast's Features/SystemActions with Win32 equivalents.
// AGPL-3.0, as Tinycast. Pure logic (which commands confirm, dark-mode flip, volume grid) plus the
// thin Win32/Shell/Core Audio calls; no state stays resident between commands.
// shortcut: eject and media-key/playback commands are not ported; add them when requested.
#pragma once
#include <windows.h>
#include <shellapi.h>
#include <shldisp.h>
#include <shlobj.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <powrprof.h>
#include <algorithm>
#include <cmath>
#include <string>
#pragma comment(lib, "user32")
#pragma comment(lib, "shell32")
#pragma comment(lib, "ole32")
#pragma comment(lib, "advapi32")
#pragma comment(lib, "powrprof")

namespace sys {

// [General] confirmSystemCommands: default on; 0/off/false/no skips destructive confirmations.
inline bool confirmEnabled(const std::wstring& value) {
    size_t a = 0, b = value.size();
    while (a < b && iswspace(value[a])) ++a;
    while (b > a && iswspace(value[b - 1])) --b;
    if (a == b) return true;
    std::wstring v;
    for (size_t i = a; i < b; ++i) v += (wchar_t)towlower(value[i]);
    return v != L"0" && v != L"off" && v != L"false" && v != L"no";
}

// Registry AppsUseLightTheme / SystemUsesLightTheme: 1 is light, 0 is dark.
inline DWORD flippedTheme(DWORD lightTheme) {
    return lightTheme ? 0u : 1u;
}

// Port of upstream VolumeLevel: 20 steps of 5%, measured from the nearest line to the current level.
namespace volume {
constexpr int kSteps = 20;
constexpr double kStep = 1.0 / kSteps;

inline double clamped(double level) {
    return (std::min)((std::max)(level, 0.0), 1.0);
}

inline double stepped(double level, bool up) {
    double line = std::round(clamped(level) * kSteps) + (up ? 1 : -1);
    return clamped(line / kSteps);
}
}  // namespace volume

struct Action {
    const wchar_t* name;
    const wchar_t* id;
    void (*run)();
    bool (*enabled)();
    bool confirms;  // destructive actions ask first unless confirmSystemCommands=0
    const wchar_t* confirmTitle;
    const wchar_t* confirmMessage;
};

inline bool g_confirm = true;
inline void setConfirm(bool on) { g_confirm = on; }

inline bool always() { return true; }

// Queried for every command on every keystroke, so ask the power API once.
inline bool sleepEnabled() {
    static const bool allowed = IsPwrSuspendAllowed() != FALSE;
    return allowed;
}

inline bool hibernateEnabled() {
    static const bool allowed = IsPwrHibernateAllowed() != FALSE;
    return allowed;
}

void lockScreen();
void sleep();
void hibernate();
void shutDown();
void restart();
void signOut();
void emptyRecycleBin();
void showDesktop();
void toggleMute();
void volumeUp();
void volumeDown();
void toggleDarkMode();
void openWindowsSettings();
void turnOffDisplay();

inline constexpr Action kLockScreen{L"Lock Screen", L"tinycast:lock-screen", lockScreen, always, false, nullptr, nullptr};
inline constexpr Action kSleep{L"Sleep", L"tinycast:sleep", sleep, sleepEnabled, false, nullptr, nullptr};
inline constexpr Action kHibernate{L"Hibernate", L"tinycast:hibernate", hibernate, hibernateEnabled, false, nullptr, nullptr};
inline constexpr Action kShutDown{L"Shut Down", L"tinycast:shut-down", shutDown, always, true,
                                  L"Shut down this PC?", L"Applications with unsaved changes may ask you to save."};
inline constexpr Action kRestart{L"Restart", L"tinycast:restart", restart, always, true,
                                 L"Restart this PC?", L"Applications with unsaved changes may ask you to save."};
inline constexpr Action kSignOut{L"Sign Out", L"tinycast:sign-out", signOut, always, true,
                                 L"Sign out now?", L"Applications with unsaved changes may ask you to save."};
inline constexpr Action kEmptyRecycleBin{L"Empty Recycle Bin", L"tinycast:empty-recycle-bin", emptyRecycleBin, always, true,
                                         L"Empty Recycle Bin?",
                                         L"The items in the Recycle Bin will be permanently deleted."};
inline constexpr Action kShowDesktop{L"Show Desktop", L"tinycast:show-desktop", showDesktop, always, false, nullptr, nullptr};
inline constexpr Action kToggleMute{L"Toggle Mute", L"tinycast:toggle-mute", toggleMute, always, false, nullptr, nullptr};
inline constexpr Action kVolumeUp{L"Turn Volume Up", L"tinycast:volume-up", volumeUp, always, false, nullptr, nullptr};
inline constexpr Action kVolumeDown{L"Turn Volume Down", L"tinycast:volume-down", volumeDown, always, false, nullptr, nullptr};
inline constexpr Action kToggleDarkMode{L"Toggle Dark Mode", L"tinycast:toggle-dark-mode", toggleDarkMode, always, false, nullptr, nullptr};
inline constexpr Action kOpenWindowsSettings{L"Open Windows Settings", L"tinycast:open-windows-settings", openWindowsSettings,
                                             always, false, nullptr, nullptr};
inline constexpr Action kTurnOffDisplay{L"Turn Off Display", L"tinycast:turn-off-display", turnOffDisplay, always, false,
                                        nullptr, nullptr};

inline constexpr Action kActions[] = {
    kLockScreen,      kSleep,          kHibernate,       kShutDown,        kRestart,
    kSignOut,         kEmptyRecycleBin, kShowDesktop,    kToggleMute,      kVolumeUp,
    kVolumeDown,      kToggleDarkMode, kOpenWindowsSettings, kTurnOffDisplay,
};

inline bool confirm(const Action& action) {
    if (!action.confirms || !g_confirm) return true;
    return MessageBoxW(nullptr, action.confirmMessage, action.confirmTitle,
                       MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) == IDOK;
}

inline bool enableShutdownPrivilege() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) return false;
    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    bool ok = LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid) != 0;
    if (ok) {
        SetLastError(ERROR_SUCCESS);
        ok = AdjustTokenPrivileges(token, FALSE, &tp, sizeof tp, nullptr, nullptr) != 0 &&
             GetLastError() == ERROR_SUCCESS;
    }
    CloseHandle(token);
    return ok;
}

inline void endSession(UINT flags) {
    if (enableShutdownPrivilege()) ExitWindowsEx(flags, 0);
}

// Set up a fresh endpoint volume object for one command, released at once; nothing is cached.
inline IAudioEndpointVolume* endpointVolume() {
    IMMDeviceEnumerator* enumerator = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))))
        return nullptr;
    IMMDevice* device = nullptr;
    IAudioEndpointVolume* volume = nullptr;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device))) {
        device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&volume));
        device->Release();
    }
    enumerator->Release();
    return volume;
}

inline void lockScreen() { LockWorkStation(); }

inline void sleep() { SetSuspendState(FALSE, FALSE, FALSE); }

inline void hibernate() { SetSuspendState(TRUE, FALSE, FALSE); }

inline void shutDown() {
    if (confirm(kShutDown)) endSession(EWX_SHUTDOWN | EWX_POWEROFF);
}

inline void restart() {
    if (confirm(kRestart)) endSession(EWX_REBOOT);
}

inline void signOut() {
    if (confirm(kSignOut)) endSession(EWX_LOGOFF);
}

inline void emptyRecycleBin() {
    if (confirm(kEmptyRecycleBin))
        SHEmptyRecycleBinW(nullptr, nullptr, SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);
}

inline void showDesktop() {
    IShellDispatch4* shell = nullptr;
    if (SUCCEEDED(CoCreateInstance(__uuidof(Shell), nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&shell)))) {
        shell->ToggleDesktop();
        shell->Release();
    }
}

inline void toggleMute() {
    IAudioEndpointVolume* volume = endpointVolume();
    if (!volume) return;
    BOOL muted = FALSE;
    if (SUCCEEDED(volume->GetMute(&muted))) volume->SetMute(!muted, nullptr);
    volume->Release();
}

inline void stepVolume(bool up) {
    IAudioEndpointVolume* volume = endpointVolume();
    if (!volume) return;
    float level = 0.0f;
    if (SUCCEEDED(volume->GetMasterVolumeLevelScalar(&level))) {
        float next = (float)volume::stepped(level, up);
        volume->SetMasterVolumeLevelScalar(next, nullptr);
        if (next > 0.0f) volume->SetMute(FALSE, nullptr);  // upstream setVolume unmutes above zero
    }
    volume->Release();
}

inline void volumeUp() { stepVolume(true); }

inline void volumeDown() { stepVolume(false); }

inline void toggleDarkMode() {
    static const wchar_t* kPersonalize = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
    DWORD light = 1, size = sizeof light;
    if (RegGetValueW(HKEY_CURRENT_USER, kPersonalize, L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size))
        light = 1;
    DWORD next = flippedTheme(light);
    RegSetKeyValueW(HKEY_CURRENT_USER, kPersonalize, L"AppsUseLightTheme", REG_DWORD, &next, sizeof next);
    RegSetKeyValueW(HKEY_CURRENT_USER, kPersonalize, L"SystemUsesLightTheme", REG_DWORD, &next, sizeof next);
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet", SMTO_ABORTIFHUNG, 5000, nullptr);
}

inline void openWindowsSettings() {
    ShellExecuteW(nullptr, L"open", L"ms-settings:", nullptr, nullptr, SW_SHOWNORMAL);
}

inline void turnOffDisplay() {
    PostMessageW(HWND_BROADCAST, WM_SYSCOMMAND, SC_MONITORPOWER, 2);  // posted: a hung window must not freeze the palette
}

}  // namespace sys
