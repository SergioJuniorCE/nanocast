#pragma once
#include "dictationlanguages.h"
#include "dictationworker.h"
#include <shellapi.h>
#include <optional>
#include <vector>

namespace speechpacks {

// Check the recognizer used by dictation. Display languages and TTS voices are independent.
inline std::optional<std::vector<std::wstring>> available() {
    using namespace dictationworker::detail;
    using Statics = ABI::Windows::Media::SpeechRecognition::ISpeechRecognizerStatics;
    Com<Statics> factory;
    Com<__FIVectorView_1_Windows__CGlobalization__CLanguage> languages;
    UINT32 count = 0;
    if (FAILED(activateFactory(RuntimeClass_Windows_Media_SpeechRecognition_SpeechRecognizer,
                               __uuidof(Statics), reinterpret_cast<void**>(&factory.p))) ||
        FAILED(factory->get_SupportedTopicLanguages(&languages.p)) || FAILED(languages->get_Size(&count)))
        return std::nullopt;
    std::vector<std::wstring> tags;
    for (UINT32 i = 0; i < count; ++i) {
        Com<ABI::Windows::Globalization::ILanguage> language;
        HSTRING tag = nullptr;
        if (FAILED(languages->GetAt(i, &language.p)) || FAILED(language->get_LanguageTag(&tag)))
            return std::nullopt;
        tags.push_back(takeHString(tag));
    }
    return tags;
}

// Keep the process handle across Settings being closed and reopened. Closing it never stops DISM.
struct Installation {
    Installation() = default;
    Installation(const Installation&) = delete;
    Installation& operator=(const Installation&) = delete;
    HANDLE process = nullptr;
    std::wstring tag;
    DWORD result = ERROR_SUCCESS;
    ~Installation() { if (process) CloseHandle(process); }

    // The recognizer can become ready before DISM finishes, or retain its pre-install list.
    enum class Status { Ready, Installed, Installing, RestartRequired, Failed, Unknown };
    Status statusFor(const std::wstring& locale, const std::optional<std::vector<std::wstring>>& recognized) const {
        auto contains = [&](const std::vector<std::wstring>& tags) {
            for (const auto& item : tags)
                if (!_wcsicmp(item.c_str(), locale.c_str())) return true;
            return false;
        };
        if (recognized && contains(*recognized)) return Status::Ready;
        if (contains(installed)) return Status::Installed;
        if (process) return Status::Installing;
        if (tag.empty() || _wcsicmp(tag.c_str(), locale.c_str())) return Status::Unknown;
        return result == ERROR_SUCCESS_REBOOT_REQUIRED ? Status::RestartRequired : Status::Failed;
    }

    DWORD start(HWND owner, const std::wstring& locale) {
        auto capability = dictationlanguages::speechCapability(locale);
        if (capability.empty() || process) return ERROR_INVALID_PARAMETER;
        wchar_t system[MAX_PATH]{};
        UINT length = GetSystemDirectoryW(system, MAX_PATH);
        if (!length || length >= MAX_PATH) return ERROR_PATH_NOT_FOUND;
        std::wstring exe = std::wstring(system) + L"\\dism.exe";
        std::wstring args = L"/Online /Quiet /NoRestart /Add-Capability /CapabilityName:" + capability;
        SHELLEXECUTEINFOW request{sizeof request};
        request.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
        request.hwnd = owner;
        request.lpVerb = L"runas";
        request.lpFile = exe.c_str();
        request.lpDirectory = system;
        request.lpParameters = args.c_str();
        request.nShow = SW_HIDE;
        if (!ShellExecuteExW(&request)) return GetLastError();
        if (!request.hProcess) return ERROR_INVALID_HANDLE;
        process = request.hProcess;
        tag = locale;
        result = ERROR_SUCCESS;
        return ERROR_SUCCESS;
    }

    bool poll() {
        if (!process || WaitForSingleObject(process, 0) == WAIT_TIMEOUT) return false;
        if (!GetExitCodeProcess(process, &result)) result = GetLastError();
        if (result == ERROR_SUCCESS) installed.push_back(tag);
        CloseHandle(process);
        process = nullptr;
        return true;
    }

private:
    // Keep DISM confirmations in memory only. A fresh launcher queries Windows again.
    std::vector<std::wstring> installed;
};

}  // namespace speechpacks
