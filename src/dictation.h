// Dictation logic: settings, upstream text formatting, transcript assembly and error mapping.
// AGPL-3.0, as Tinycast. The WinRT speech binding lives in dictationsource.h.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cwctype>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace dictation {

struct Settings {
    bool enabled = false;
    std::wstring language;  // empty uses the Windows speech language
};

inline std::wstring_view trimView(std::wstring_view text) {
    size_t a = 0, b = text.size();
    while (a < b && iswspace(text[a])) ++a;
    while (b > a && iswspace(text[b - 1])) --b;
    return text.substr(a, b - a);
}

inline std::wstring trim(const std::wstring& text) {
    auto v = trimView(text);
    return std::wstring(v);
}

inline bool truthy(std::wstring_view value) {
    auto v = trimView(value);
    std::wstring lower;
    lower.reserve(v.size());
    for (wchar_t c : v) lower += (wchar_t)towlower(c);
    return lower == L"1" || lower == L"on" || lower == L"true" || lower == L"yes";
}

// [Dictation] comes from GetPrivateProfileSectionW: NUL-separated "key=value" lines.
inline Settings parseSettings(std::wstring_view section) {
    Settings out;
    size_t pos = 0;
    while (pos < section.size()) {
        size_t end = pos;
        while (end < section.size() && section[end] != L'\0' && section[end] != L'\n' && section[end] != L'\r') ++end;
        std::wstring_view entry = section.substr(pos, end - pos);
        size_t eq = entry.find(L'=');
        if (eq != std::wstring_view::npos) {
            std::wstring key;
            for (wchar_t c : trimView(entry.substr(0, eq))) key += (wchar_t)towlower(c);
            auto value = trimView(entry.substr(eq + 1));
            if (key == L"enabled") out.enabled = truthy(value);
            else if (key == L"language") out.language = std::wstring(value);
        }
        pos = end;
        while (pos < section.size() && (section[pos] == L'\0' || section[pos] == L'\n' || section[pos] == L'\r')) ++pos;
    }
    return out;
}

inline bool isNewline(wchar_t c) {
    return c == L'\n' || c == L'\r' || c == 0x85 || c == 0x2028 || c == 0x2029;
}

inline bool isWhitespace(wchar_t c) { return iswspace(c) != 0 || isNewline(c) || c == 0xFEFF; }

inline bool isLetter(wchar_t c) { return iswalpha(c) != 0; }

inline bool isAlphanumeric(wchar_t c) { return iswalnum(c) != 0; }

inline wchar_t upper(wchar_t c) {
    wchar_t out = (wchar_t)towupper(c);
    return out ? out : c;
}

inline wchar_t lower(wchar_t c) {
    wchar_t out = (wchar_t)towlower(c);
    return out ? out : c;
}

// Port of DictationTextFormatter.Context (Upstream DictationTextFormatter.swift).
struct Context {
    std::optional<wchar_t> trailing;
    std::optional<wchar_t> lastNonWhitespace;
    bool newParagraph = false;
    std::optional<wchar_t> following;

    static Context from(std::wstring_view before, std::wstring_view after) {
        Context context;
        if (!before.empty()) context.trailing = before.back();
        if (!after.empty()) context.following = after.front();
        for (size_t i = before.size(); i-- > 0;) {
            wchar_t c = before[i];
            if (!isWhitespace(c)) {
                context.lastNonWhitespace = c;
                break;
            }
            if (isNewline(c)) context.newParagraph = true;
        }
        return context;
    }
};

inline bool contains(std::wstring_view set, wchar_t c) { return set.find(c) != std::wstring_view::npos; }

inline std::wstring plainWord(std::wstring_view word) {
    auto trimmed = trimView(word);
    size_t a = 0, b = trimmed.size();
    while (a < b && !isAlphanumeric(trimmed[a])) ++a;
    while (b > a && !isAlphanumeric(trimmed[b - 1])) --b;
    std::wstring out;
    out.reserve(b - a);
    for (size_t i = a; i < b; ++i) out += lower(trimmed[i]);
    return out;
}

inline std::vector<std::wstring_view> splitSpaces(std::wstring_view text) {
    std::vector<std::wstring_view> words;
    size_t pos = 0;
    while (pos < text.size()) {
        while (pos < text.size() && text[pos] == L' ') ++pos;
        size_t end = pos;
        while (end < text.size() && text[end] != L' ') ++end;
        if (end > pos) words.push_back(text.substr(pos, end - pos));
        pos = end;
    }
    return words;
}

// Port of DictationTextFormatter.stripEcho: drops overlapped words repeated from previous chunk.
inline std::wstring stripEcho(const std::wstring& text, const std::wstring& previous) {
    if (text.empty() || previous.empty()) return text;
    auto previousWords = splitSpaces(previous);
    auto head = splitSpaces(text);
    const size_t tailCount = (std::min)(previousWords.size(), (size_t)8);
    const size_t tailStart = previousWords.size() - tailCount;
    size_t drop = 0;
    for (size_t skip = 0; skip < (std::min)((size_t)3, head.size()); ++skip) {
        const size_t minimum = skip == 0 ? 1 : skip + 1;
        size_t run = (std::min)(tailCount, head.size() - skip);
        while (run >= minimum) {
            bool same = true;
            for (size_t i = 0; i < run; ++i)
                if (plainWord(head[skip + i]) != plainWord(previousWords[tailStart + tailCount - run + i])) {
                    same = false;
                    break;
                }
            if (!same) {
                --run;
                continue;
            }
            if (skip + run > drop) drop = skip + run;
            break;
        }
    }
    if (drop == 0) return text;
    size_t index = 0;
    for (size_t i = 0; i < drop; ++i) {
        while (index < text.size() && isWhitespace(text[index])) ++index;
        while (index < text.size() && !isWhitespace(text[index])) ++index;
    }
    std::wstring rest = text.substr(index);
    return trim(rest).empty() ? L"" : rest;
}

// Port of DictationTextFormatter.format: capitalization adaptation and spacing around the caret.
inline std::wstring formatText(const std::wstring& transcription, const Context* context, bool adaptCapitalization = true) {
    std::wstring text = trim(transcription);
    if (text.empty() || !context) return text;
    if (adaptCapitalization && isLetter(text.front())) {
        const bool sentenceStart = !context->lastNonWhitespace || context->newParagraph ||
                                   contains(L".!?", *context->lastNonWhitespace);
        text.front() = sentenceStart ? upper(text.front()) : lower(text.front());
    }
    if (context->trailing && !isWhitespace(*context->trailing) && !contains(L"([{/\"'\u2018\u2019\u201C\u2014-", *context->trailing)) {
        const wchar_t leading = text.front();
        if (!contains(L".,!?;:)]}/\"'\u201D", leading)) text.insert(text.begin(), L' ');
    }
    if (context->following && !isWhitespace(*context->following) && !isWhitespace(text.back())) {
        if (!contains(L".,!?;:)]}/\"'\u201D", *context->following)) text += L' ';
    }
    return text;
}

enum class Error {
    None,
    Cancelled,
    OnlineSpeechOff,
    MicrophoneDenied,
    NoMicrophone,
    LanguageNotInstalled,
    Network,
    Generic,
};

// Windows speech errors: SPERR_SPEECH_PRIVACY_POLICY_NOT_ACCEPTED, E_ACCESSDENIED,
// MF_E_NO_CAPTURE_DEVICES_AVAILABLE, SPERR_AUDIO_NOT_FOUND/NO_DRIVER/DEVICE_NOT_ENABLED,
// SPERR_NOT_FOUND/UNSUPPORTED_LANG/RECOGNIZER_NOT_FOUND, WinINet 12000..12175.
inline Error errorFromHresult(uint32_t code) {
    switch (code) {
    case 0x80045509u: return Error::OnlineSpeechOff;
    case 0x80070005u: return Error::MicrophoneDenied;
    case 0xC00DABE0u:
    case 0x80045078u:
    case 0x80045009u:
    case 0x80045008u:
    case 0x80045007u:
        return Error::NoMicrophone;
    case 0x8004503Au:
    case 0x80045059u:
    case 0x80045077u:
        return Error::LanguageNotInstalled;
    default:
        if (code >= 0x80072EE0u && code <= 0x80072F8Fu) return Error::Network;
        return Error::Generic;
    }
}

inline Error errorFromStatus(int status) {
    switch (status) {
    case 0: return Error::None;
    case 1:  // TopicLanguageNotSupported
    case 2:  // GrammarLanguageMismatch
        return Error::LanguageNotInstalled;
    case 5: return Error::Cancelled;
    case 9: return Error::Network;
    case 10: return Error::NoMicrophone;
    default: return Error::Generic;
    }
}

inline std::wstring message(Error error) {
    switch (error) {
    case Error::None: return L"";
    case Error::Cancelled: return L"";
    case Error::OnlineSpeechOff:
        return L"Online speech recognition is off. Turn it on in Settings > Privacy & security > Speech.";
    case Error::MicrophoneDenied:
        return L"Microphone access is denied. Allow desktop apps to use the microphone in Settings > Privacy & security > Microphone.";
    case Error::NoMicrophone:
        return L"No microphone was found. Connect a microphone and try again.";
    case Error::LanguageNotInstalled:
        return L"The dictation language is not installed. Add its speech pack in Settings > Time & language > Language & region.";
    case Error::Network:
        return L"Could not reach Windows speech recognition. Check your internet connection.";
    case Error::Generic:
        return L"Dictation failed. Check Windows speech settings and try again.";
    }
    return L"";
}

enum class Phase { Idle, Starting, Listening, Stopping, Finished, Cancelled, Error };

// Partial hypotheses replace one another; final results append with the formatter's spacing.
struct Session {
    Phase phase = Phase::Idle;
    Error error = Error::None;
    std::wstring finalText;
    std::wstring partialText;
    bool adaptCapitalization = true;

    bool start() {
        if (phase != Phase::Idle) return false;
        phase = Phase::Starting;
        error = Error::None;
        finalText.clear();
        partialText.clear();
        return true;
    }

    void started() {
        if (phase == Phase::Starting) phase = Phase::Listening;
    }

    void hypothesis(const std::wstring& text) {
        if (phase != Phase::Starting && phase != Phase::Listening) return;
        partialText = trim(text);
    }

    bool result(const std::wstring& text) {
        if (phase != Phase::Starting && phase != Phase::Listening && phase != Phase::Stopping) return false;
        partialText.clear();
        std::wstring formatted;
        if (finalText.empty()) {
            formatted = formatText(text, nullptr, adaptCapitalization);
        } else {
            Context context = Context::from(finalText, L"");
            formatted = formatText(text, &context, adaptCapitalization);
        }
        if (formatted.empty()) return false;
        finalText += formatted;
        return true;
    }

    bool finish() {
        if (phase != Phase::Starting && phase != Phase::Listening) return false;
        phase = Phase::Stopping;
        return true;
    }

    bool cancel() {
        if (phase == Phase::Idle || phase == Phase::Finished || phase == Phase::Cancelled || phase == Phase::Error)
            return false;
        phase = Phase::Cancelled;
        error = Error::Cancelled;
        finalText.clear();
        partialText.clear();
        return true;
    }

    bool complete(Error result) {
        if (phase == Phase::Idle || phase == Phase::Finished || phase == Phase::Cancelled || phase == Phase::Error)
            return false;
        if (result == Error::OnlineSpeechOff || result == Error::MicrophoneDenied || result == Error::NoMicrophone ||
            result == Error::LanguageNotInstalled || result == Error::Network || result == Error::Generic) {
            error = result;
            phase = Phase::Error;
            partialText.clear();
            return true;
        }
        if (result == Error::Cancelled || phase == Phase::Cancelled) {
            error = Error::Cancelled;
            phase = Phase::Cancelled;
            partialText.clear();
            return true;
        }
        error = Error::None;
        phase = Phase::Finished;
        partialText.clear();
        return true;
    }

    bool completeStatus(int status) { return complete(errorFromStatus(status)); }

    bool fail(uint32_t hresult) { return complete(errorFromHresult(hresult)); }

    std::wstring displayText() const {
        if (partialText.empty()) return finalText;
        if (finalText.empty()) return partialText;
        Context context = Context::from(finalText, L"");
        return finalText + formatText(partialText, &context, false);
    }
};

}  // namespace dictation
