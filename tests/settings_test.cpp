#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include "../src/settings.h"
#include "../src/dictationlanguages.h"

static bool has(const std::wstring& text, const std::wstring& part) {
    return text.find(part) != std::wstring::npos;
}

int main() {
    using dictationlanguages::speechCapability;
    assert(speechCapability(L"es-MX") == L"Language.Speech~~~es-MX~0.0.1.0");
    assert(speechCapability(L"ES-es") == L"Language.Speech~~~es-ES~0.0.1.0");
    assert(speechCapability(L"zh-Hans-CN") == L"Language.Speech~~~zh-CN~0.0.1.0");
    assert(speechCapability(L"").empty());
    assert(speechCapability(L"es-MX /Restart").empty());
    assert(speechCapability(L"nl-NL").empty());
    const auto languages = dictationlanguages::choices(L"nl-NL");
    assert(languages.front().tag.empty());
    assert(languages.back().tag == L"nl-NL");
    for (auto query : {L"español", L"ESPANOL", L"spanish"}) {
        std::vector<std::wstring> tags;
        for (const auto& language : languages)
            if (language.matches(query)) tags.push_back(language.tag);
        assert((tags == std::vector<std::wstring>{L"es-ES", L"es-MX"}));
    }

    const std::wstring templ =
        L"; top comment\r\n[General]\r\n; hotkey comment\r\n; hotkey=Ctrl+Shift+Space\r\n"
        L"; uninstallKey looks missing\r\n[Extensions]\r\n; enabled=1\r\n[mcp]\r\nenabled=on\r\n";
    settings::Values d = settings::load(templ);
    assert(d.hotkey.empty());
    assert(d.clipboardHotkey.empty());
    assert(d.uninstallKey == L"Delete");
    assert(!d.checkUpdates && d.confirmSystemCommands && !d.snippetKeywords && d.clipboardHistory);
    assert(!d.extensionsEnabled && !d.quickActionsEnabled && !d.cameraEnabled);
    assert(d.mcpEnabled);  // section names are case-blind
    assert(!d.dictationEnabled && d.dictationLanguage.empty());
    assert(!d.aiEnabled && d.aiProvider == ai::Provider::OpenAICompatible && d.aiModel.empty() && d.aiBaseUrl.empty());
    assert(!d.syncEnabled && d.syncFolder.empty());

    const std::wstring full =
        L"; keep me\r\n[General]\r\nhotkey = Ctrl+Alt+Space\r\nclipboardHotkey=Alt+Shift+V\r\n"
        L"uninstallKey=Shift+Delete\r\ncheckUpdates=yes\r\nconfirmSystemCommands=off\r\nsnippetKeywords=1\r\n"
        L"clipboardHistory=OFF\r\nsyncEnabled=true\r\nsyncFolder = C:\\Sync \r\nunknown=keep\r\n"
        L"[Extensions]\r\nenabled=1\r\n[QuickActions]\r\nenabled=0\r\n[Camera]\r\nenabled=1\r\n"
        L"[MCP]\r\nenabled=1\r\n[Dictation]\r\nenabled=1\r\nlanguage=en-US\r\n"
        L"[AI]\r\nenabled=1\r\nprovider=claude\r\nmodel=gpt-4o-mini\r\nbaseUrl=http://localhost:11434/v1\r\n"
        L"[Aliases]\r\nvs=Visual Studio Code\r\n";
    settings::Values v = settings::load(full);
    assert(v.hotkey == L"Ctrl+Alt+Space" && v.clipboardHotkey == L"Alt+Shift+V");
    assert(v.uninstallKey == L"Shift+Delete");
    assert(v.checkUpdates && !v.confirmSystemCommands && v.snippetKeywords && !v.clipboardHistory);
    assert(v.syncEnabled && v.syncFolder == L"C:\\Sync");
    assert(v.extensionsEnabled && !v.quickActionsEnabled && v.cameraEnabled && v.mcpEnabled);
    assert(v.dictationEnabled && v.dictationLanguage == L"en-US");
    assert(v.aiEnabled && v.aiProvider == ai::Provider::Anthropic && v.aiModel == L"gpt-4o-mini" &&
           v.aiBaseUrl == L"http://localhost:11434/v1");

    // Explicit empty uninstallKey means off, not the Delete default.
    settings::Values off = settings::load(L"[General]\r\nuninstallKey=\r\n");
    assert(off.uninstallKey.empty());
    assert(settings::load(L"[General]\r\nconfirmSystemCommands=\r\n").confirmSystemCommands);  // blank stays on

    // Unchanged values leave the text byte-for-byte alone.
    bool changed = true;
    std::wstring same = settings::apply(full, v, v, changed);
    assert(!changed && same == full);

    // Changes land in their own sections; comments and unknown keys survive.
    settings::Values next = v;
    next.hotkey = L"Ctrl+Shift+Space";
    next.uninstallKey.clear();
    next.confirmSystemCommands = true;
    next.clipboardHistory = true;
    next.extensionsEnabled = false;
    next.quickActionsEnabled = true;
    next.aiProvider = ai::Provider::OpenAICompatible;
    next.aiModel = L"llama3";
    next.aiBaseUrl.clear();
    next.syncEnabled = false;
    next.dictationLanguage = L"fr-FR";
    changed = false;
    std::wstring updated = settings::apply(full, v, next, changed);
    assert(changed);
    assert(has(updated, L"; keep me\r\n[General]\r\n"));
    assert(has(updated, L"hotkey=Ctrl+Shift+Space\r\n"));
    assert(has(updated, L"uninstallKey=\r\n"));
    assert(has(updated, L"confirmSystemCommands=1\r\n"));
    assert(has(updated, L"clipboardHistory=on\r\n"));
    assert(has(updated, L"unknown=keep\r\n"));
    assert(has(updated, L"[Extensions]\r\nenabled=0\r\n"));
    assert(has(updated, L"[QuickActions]\r\nenabled=1\r\n"));
    assert(has(updated, L"[AI]\r\nenabled=1\r\nprovider=openai-compatible\r\nmodel=llama3\r\nbaseUrl=\r\n"));
    assert(has(updated, L"[Dictation]\r\nenabled=1\r\nlanguage=fr-FR\r\n"));
    assert(has(updated, L"[Aliases]\r\nvs=Visual Studio Code\r\n"));
    assert(has(updated, L"syncEnabled=0\r\n"));
    settings::Values reread = settings::load(updated);
    assert(reread.hotkey == L"Ctrl+Shift+Space" && reread.uninstallKey.empty());
    assert(reread.confirmSystemCommands && reread.clipboardHistory);
    assert(!reread.extensionsEnabled && reread.quickActionsEnabled);
    assert(reread.aiProvider == ai::Provider::OpenAICompatible && reread.aiModel == L"llama3" &&
           reread.aiBaseUrl.empty());
    assert(reread.dictationLanguage == L"fr-FR" && !reread.syncEnabled);

    // A legacy base_url key is updated in place instead of creating a second key with the same meaning.
    settings::Values legacy = settings::load(L"[AI]\r\nbase_url=https://old.example/v1\r\n");
    assert(legacy.aiBaseUrl == L"https://old.example/v1");
    settings::Values legacyNext = legacy;
    legacyNext.aiBaseUrl = L"https://new.example/v1";
    changed = false;
    std::wstring legacyText = settings::apply(L"[AI]\r\nbase_url=https://old.example/v1\r\n", legacy, legacyNext,
                                              changed);
    assert(changed && has(legacyText, L"base_url=https://new.example/v1\r\n"));
    assert(!has(legacyText, L"baseUrl="));

    // Missing sections are appended without touching what was there.
    settings::Values empty = settings::load(L"; only comment\r\n");
    settings::Values setFromEmpty = empty;
    setFromEmpty.extensionsEnabled = true;
    setFromEmpty.aiEnabled = true;
    setFromEmpty.dictationEnabled = true;
    setFromEmpty.syncEnabled = true;
    setFromEmpty.syncFolder = L"C:\\Users\\me\\OneDrive";
    setFromEmpty.clipboardHistory = false;
    changed = false;
    std::wstring added = settings::apply(L"; only comment\r\n", empty, setFromEmpty, changed);
    assert(changed);
    assert(has(added, L"; only comment\r\n\r\n[General]\r\nclipboardHistory=off\r\nsyncEnabled=1\r\n"));
    assert(has(added, L"syncFolder=C:\\Users\\me\\OneDrive\r\n"));
    assert(has(added, L"[Extensions]\r\nenabled=1\r\n"));
    assert(has(added, L"[AI]\r\nenabled=1\r\n"));
    assert(has(added, L"[Dictation]\r\nenabled=1\r\n"));
    auto again = settings::load(added);
    assert(again.syncFolder == L"C:\\Users\\me\\OneDrive" && again.clipboardHistory == false);
    assert(again.extensionsEnabled && again.aiEnabled && again.dictationEnabled && again.syncEnabled);

    // Validation: hotkey syntax, conflicts, and provider URLs.
    settings::Issues none = settings::validate(settings::Values{});
    assert(none.ok());
    settings::Values bad;
    bad.hotkey = L"Hyper+Space";
    bad.clipboardHotkey = L"Ctrl+A+B";
    bad.uninstallKey = L"Ctrl+";
    bad.aiBaseUrl = L"ftp://example.com";
    settings::Issues issues = settings::validate(bad);
    assert(!issues.ok());
    assert(issues.hotkey == L"Not a hotkey NanoCast can read.");
    assert(issues.clipboardHotkey == L"Not a hotkey NanoCast can read.");
    assert(issues.uninstallKey == L"Not a key NanoCast can read.");
    assert(issues.aiBaseUrl == L"Enter a valid provider base URL.");
    bad.aiBaseUrl = L"http://example.com/v1";
    assert(!settings::validate(bad).aiBaseUrl.empty());
    bad.aiBaseUrl = L"https://api.example.com/v1";
    assert(settings::validate(bad).aiBaseUrl.empty());
    bad.aiBaseUrl = L"http://127.0.0.1:8080/v1";
    assert(settings::validate(bad).aiBaseUrl.empty());
    settings::Values okEmpty;
    okEmpty.hotkey.clear();
    okEmpty.clipboardHotkey.clear();
    okEmpty.uninstallKey.clear();  // empty turns the uninstall key off
    assert(settings::validate(okEmpty).ok());

    okEmpty.hotkey = L"win";
    assert(settings::validate(okEmpty).ok());
    okEmpty.clipboardHotkey = L"Win";
    assert(!settings::validate(okEmpty).clipboardHotkey.empty());

    settings::Values clash;
    clash.hotkey = L"Ctrl+Alt+Space";
    clash.clipboardHotkey = L"ctrl+alt+space";
    clash.clipboardHistory = true;
    settings::Issues conflict = settings::validate(clash);
    assert(conflict.hotkey == L"Already used by Clipboard History.");
    assert(conflict.clipboardHotkey == L"Already used by the launcher hotkey.");
    clash.clipboardHistory = false;  // clipboard listener is off, so the key isn't registered
    assert(settings::validate(clash).ok());

    // Key capture formatting round-trips through hotkey::parse.
    assert(settings::formatHotkey(MOD_CONTROL | MOD_ALT, VK_SPACE) == L"Ctrl+Alt+Space");
    assert(settings::formatHotkey(MOD_ALT, VK_SPACE) == L"Alt+Space");
    assert(settings::formatHotkey(0, VK_DELETE) == L"Delete");
    assert(settings::formatHotkey(MOD_CONTROL | MOD_SHIFT, 'K') == L"Ctrl+Shift+K");
    assert(settings::formatHotkey(MOD_WIN, VK_F12) == L"Win+F12");
    assert(settings::formatHotkey(MOD_CONTROL, VK_CONTROL).empty());
    assert(settings::formatHotkey(0, VK_F24) == L"F24");
    assert(hotkey::parse(settings::formatHotkey(MOD_CONTROL | MOD_ALT, VK_SPACE)));

    std::puts("settings_test: all passed");
}
