#pragma once
#include <windows.h>
#include <string>
#include <vector>

namespace dictationlanguages {

inline constexpr const wchar_t* speechLocales[] = {
    L"de-DE", L"en-AU", L"en-CA", L"en-GB", L"en-IN", L"en-US", L"es-ES", L"es-MX",
    L"fr-CA", L"fr-FR", L"it-IT", L"ja-JP", L"pt-BR", L"zh-Hans-CN", L"zh-Hant-HK", L"zh-Hant-TW"
};

// Only fixed capability names can reach the elevated installer, never arbitrary settings text.
inline std::wstring speechCapability(const std::wstring& tag) {
    for (auto locale : speechLocales) {
        if (_wcsicmp(locale, tag.c_str())) continue;
        std::wstring name = locale;
        if (name.starts_with(L"zh-")) name = L"zh-" + name.substr(name.size() - 2);
        return L"Language.Speech~~~" + name + L"~0.0.1.0";
    }
    return {};
}

struct Language {
    std::wstring tag, label, english;

    bool matches(const std::wstring& query) const {
        auto contains = [&](const std::wstring& value) {
            return !value.empty() && FindNLSStringEx(LOCALE_NAME_INVARIANT,
                FIND_FROMSTART | NORM_IGNORECASE | NORM_IGNORENONSPACE, value.c_str(), -1,
                query.c_str(), -1, nullptr, nullptr, nullptr, 0) >= 0;
        };
        return query.empty() || contains(label) || contains(english) || contains(tag);
    }
};

inline std::vector<Language> choices(const std::wstring& saved) {
    std::vector<Language> result{{L"", L"Windows default", L""}};
    auto add = [&](const wchar_t* tag) {
        wchar_t native[128]{}, english[128]{};
        GetLocaleInfoEx(tag, LOCALE_SNATIVEDISPLAYNAME, native, 128);
        GetLocaleInfoEx(tag, LOCALE_SENGLISHDISPLAYNAME, english, 128);
        result.push_back({tag, *native ? native : tag, english});
    };
    // Offer common speech locales even before their Windows speech packs are installed.
    for (auto tag : speechLocales) add(tag);
    for (const auto& language : result)
        if (!_wcsicmp(language.tag.c_str(), saved.c_str())) return result;
    add(saved.c_str());
    return result;
}

}  // namespace dictationlanguages
