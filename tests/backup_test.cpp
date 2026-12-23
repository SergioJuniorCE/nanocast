#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/backup.h"

using namespace backup;

static std::string rawEntry(char typ, const std::string& path, const std::string& data,
                            const std::string& lnk = "") {
    std::string h;
    h.append("AA01", 4);
    putLe(h, 0, 2);
    h.append("TYP", 3);
    h += '1';
    h += typ;
    h.append("PAT", 3);
    h += 'P';
    putLe(h, path.size(), 2);
    h += path;
    if (!lnk.empty()) {
        h.append("LNK", 3);
        h += 'P';
        putLe(h, lnk.size(), 2);
        h += lnk;
    }
    if (!data.empty() || typ == 'F') {
        h.append("DAT", 3);
        if (data.size() <= 0xFFFF) {
            h += 'A';
            putLe(h, data.size(), 2);
        } else {
            h += 'B';
            putLe(h, data.size(), 4);
        }
    }
    uint16_t hs = (uint16_t)h.size();
    h[4] = (char)(hs & 0xFF);
    h[5] = (char)(hs >> 8);
    h += data;
    return h;
}

static std::vector<uint8_t> pbzeOf(const std::string& plain) {
    std::string file = "pbze";
    putBe64(file, 1 << 20);
    putBe64(file, plain.size());
    putBe64(file, plain.size());
    file += plain;
    return std::vector<uint8_t>(file.begin(), file.end());
}

static std::vector<BYTE> testPng(int w, int h, const char* tail) {
    std::vector<BYTE> p = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    auto be32 = [&](uint32_t v) {
        p.push_back((BYTE)(v >> 24));
        p.push_back((BYTE)(v >> 16));
        p.push_back((BYTE)(v >> 8));
        p.push_back((BYTE)v);
    };
    be32(13);
    p.insert(p.end(), {'I', 'H', 'D', 'R'});
    be32((uint32_t)w);
    be32((uint32_t)h);
    for (const char* c = tail; *c; ++c) p.push_back((BYTE)*c);
    return p;
}

static bool sameSortedHotkeys(Model a, Model b) {
    auto byTarget = [](const auto& x, const auto& y) { return x.second < y.second; };
    std::sort(a.hotkeys.begin(), a.hotkeys.end(), byTarget);
    std::sort(b.hotkeys.begin(), b.hotkeys.end(), byTarget);
    return a.hotkeys == b.hotkeys;
}

static std::vector<uint8_t> hexBytes(const char* hex) {
    std::vector<uint8_t> out;
    for (size_t i = 0; hex[i] && hex[i + 1]; i += 2) {
        auto nib = [](char c) { return (c >= '0' && c <= '9') ? c - '0' : (c | 32) - 'a' + 10; };
        out.push_back((uint8_t)(nib(hex[i]) << 4 | nib(hex[i + 1])));
    }
    return out;
}

static bool isUuidString(const std::string& s) {
    if (s.size() != 36) return false;
    for (size_t i = 0; i < s.size(); ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (s[i] != '-') return false;
        } else if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) {
            return false;
        }
    }
    return true;
}

int main() {
    // Time helpers: round-trip ISO-8601 without relying on local time state.
    assert(isoTime(1700000000) == "2023-11-14T22:13:20Z");
    auto parsed = parseIsoTime("2023-11-14T22:13:20Z");
    assert(parsed && std::fabs(*parsed - 1700000000) < 1e-6);
    assert(isoTime(0) == "1970-01-01T00:00:00Z");
    assert(isoTime(951782400) == "2000-02-29T00:00:00Z");
    assert(std::fabs(*parseIsoTime("2023-11-15T00:13:20+02:00") - 1700000000) < 1e-6);

    // Minimal JSON parser/writer: escapes, UTF-8, sorted keys, integer vs double.
    auto j = parseJson("{\"b\":[1,true,null,\"caf\\u00e9\\n\"],\"a\":{\"x\":-2.5}}");
    assert(j && j->kind == Json::Kind::Object);
    assert(j->get("a")->get("x")->number == -2.5);
    assert(j->get("b")->array[0].i() == 1);
    assert(j->get("b")->array[1].b());
    assert(j->get("b")->array[3].string == "caf\xC3\xA9\n");
    assert(dumpJson(*j, false) == "{\"a\":{\"x\":-2.5},\"b\":[1,true,null,\"caf\xC3\xA9\\n\"]}");
    assert(!parseJson("{bad"));
    assert(!parseJson("[1,]"));
    assert(wide(utf8(L"Caf\u00e9 \u2713")) == L"Caf\u00e9 \u2713");

    // Apple Archive payload layout: headers are AA01, blobs trail their header, order preserved.
    Bundle bundle;
    bundle["manifest.json"] = BundleFile{"{\"format\":2}", 1700000000};
    bundle["clipboard/images/a.png"] = BundleFile{std::string(200000, '\x5A'), 0};
    bundle["notes/empty.md"] = BundleFile{"", 0};
    std::string plain;
    assert(encodeArchive(bundle, plain));
    assert(plain.rfind("AA01", 0) == 0);
    Bundle decoded;
    std::string error;
    assert(decodeArchive((const uint8_t*)plain.data(), plain.size(), decoded, error) == ArchiveResult::Ok);
    assert(decoded.size() == 3);
    assert(decoded["manifest.json"].data == "{\"format\":2}");
    assert(decoded["manifest.json"].mtime == 1700000000);
    assert(decoded["clipboard/images/a.png"].data == bundle["clipboard/images/a.png"].data);
    assert(decoded.count("notes/empty.md") && decoded["notes/empty.md"].data.empty());

    // pbze container round-trip and rejection of garbage.
    std::vector<uint8_t> archive;
    assert(packArchive(bundle, archive, error));
    assert(archive.size() > 12 && memcmp(archive.data(), "pbze", 4) == 0);
    assert(readBe64(archive.data() + 4) == (1u << 20));
    Bundle unpacked;
    assert(unpackArchive(archive, unpacked, error));
    assert(unpacked.size() == decoded.size() && unpacked["manifest.json"].data == decoded["manifest.json"].data);
    std::vector<uint8_t> garbage = {'n', 'o', 'p', 'e'};
    assert(!unpackArchive(garbage, unpacked, error));
    assert(!error.empty());

    // Hostile entries: an absolute or .. path is skipped; a symlink rejects the archive.
    Bundle bad;
    assert(decodeArchive((const uint8_t*)rawEntry('F', "../escape.txt", "x").data(),
                         rawEntry('F', "../escape.txt", "x").size(), bad, error) == ArchiveResult::Ok);
    assert(bad.empty());
    assert(decodeArchive((const uint8_t*)rawEntry('L', "notes", "", "/etc").data(),
                         rawEntry('L', "notes", "", "/etc").size(), bad, error) == ArchiveResult::Symlink);
    Bundle escaped;
    assert(unpackArchive(pbzeOf(rawEntry('F', "C:\\evil.txt", "x")), escaped, error));
    assert(escaped.empty());

    // LZFSE uncompressed block and end marker decode; a bad stream fails.
    {
        std::string stream;
        putLe(stream, 0x2d787662u, 4);  // bvx-
        putLe(stream, 5, 4);
        stream += "hello";
        putLe(stream, 0x24787662u, 4);  // bvx$
        std::vector<uint8_t> out;
        assert(lzfse::decompress((const uint8_t*)stream.data(), stream.size(), out, 5));
        assert(std::string(out.begin(), out.end()) == "hello");
        assert(!lzfse::decompress((const uint8_t*)stream.data(), stream.size(), out, 6));
        std::string corrupt = stream;
        corrupt[0] = 'x';
        assert(!lzfse::decompress((const uint8_t*)corrupt.data(), corrupt.size(), out, 5));
    }

    // Real LZFSE streams from Apple's reference encoder: an LZVN (bvxn) block and an
    // FSE-compressed (bvx2) block. These are the two block kinds Apple's compressor emits.
    {
        auto smallStream = hexBytes(
            "6276786e5a0000003d000000e01054686520717569636b2062726f776e20666f78206a756d7073206f7665722074"
            "001fea6c617a7920646f672e20382df012e120060000000000000062767824");
        std::string expectedSmall;
        for (int i = 0; i < 2; ++i) expectedSmall += "The quick brown fox jumps over the lazy dog. ";
        std::vector<uint8_t> out;
        assert(lzfse::decompress(smallStream.data(), smallStream.size(), out, expectedSmall.size()));
        assert(std::string(out.begin(), out.end()) == expectedSmall);

        auto big = hexBytes(
            "62767832a82f00000401600700ca0050b4a7cebbe4e200109e0000003f04c00f7c090220000022802000804f023f8e00"
            "2000200000200000800000000000700400c00100000000004f0000003038e0f039fb097e829fe027f8097e829fe02718"
            "000000000000000000f0008c71f4000c38628c71300e38184fc018000000000000000000000000000000000000000000"
            "000000000000000000000000000000000008004f0777f8ffffffffffffffffff4f29a59c73be378410bef7de7b841032"
            "c61863608cb1b5d65abbd65a4a29a5d4fffff7de7bef524a19638c311a634c290f97a2da04a8c7b8e51bc2881e153ebf"
            "ff205effd1919be7c7b2b3f89101f5db1cf0cbb7d80e3d1eb578f667bcf1b6b694788906000000000000000000009003"
            "090808080808080812101010101010102420202040404040808080808080808020010101010101014102040404040404"
            "040912101010101010242020202040404090808080808080802001010101010101410202040404040404090808080808"
            "08081210600f4f7080800001410202020202020282040404040404040409080810101010102420202020202020484040"
            "404040408020010101014102028204040404040404040908080810101010242020202020202048404040404040401001"
            "010181f997c000014102020202028260b9d5fa05ea0362767824");
        std::string expectedBig;
        char line[128];
        for (int i = 0; i < 200; ++i) {
            snprintf(line, sizeof line, "line %04d: backup format test data, repeated and repetitive.\n", i);
            expectedBig += line;
        }
        assert(lzfse::decompress(big.data(), big.size(), out, expectedBig.size()));
        assert(std::string(out.begin(), out.end()) == expectedBig);
        // A truncated stream is rejected.
        assert(!lzfse::decompress(big.data(), big.size() - 4, out, expectedBig.size()));
    }

    // Windows <-> upstream hotkey mapping: common chords round-trip, unsupported upstream forms are skipped.
    {
        int ck = 0, cm = 0;
        assert(bindingFromWindowsText(L"Ctrl+Alt+K", ck, cm));
        assert(ck == 0x28 && cm == (kCarbonControl | kCarbonOption));
        auto text = windowsTextFromBinding(ck, cm);
        assert(text == L"Ctrl+Alt+K");
        assert(bindingFromWindowsText(L"Alt+Space", ck, cm));
        assert(ck == 0x31 && cm == kCarbonOption);
        assert(windowsTextFromBinding(ck, cm) == L"Alt+Space");
        assert(bindingFromWindowsText(L"Ctrl+Shift+F5", ck, cm));
        assert(windowsTextFromBinding(ck, cm) == L"Ctrl+Shift+F5");
        assert(!bindingFromWindowsText(L"Ctrl+Unknown", ck, cm));
        auto combo = composerHotkeyJson(0x28, kCarbonControl | kCarbonOption);
        int ck2 = 0, cm2 = 0;
        assert(bindingFromJson(&combo, ck2, cm2) && ck2 == 0x28 && cm2 == (kCarbonControl | kCarbonOption));
        auto doubleTap = parseJson("{\"doubleTap\":{\"_0\":\"command\"}}");
        assert(doubleTap && !bindingFromJson(&*doubleTap, ck2, cm2));
        auto root = parseJson("{\"combo\":{\"_0\":{\"carbonKeyCode\":96,\"carbonModifiers\":0}}}");
        assert(root && bindingFromJson(&*root, ck2, cm2));
        assert(windowsTextFromBinding(ck2, cm2) == L"F5");
        assert(windowsTextFromBinding(0x7A, 0) == L"F1");
    }

    // Snippet Markdown: serialization and upstream frontmatter parsing, including the no-frontmatter fallback.
    {
        snippets::Snippet s{L"Meeting \"Notes\"", L"!notes", L"Line one\nLine two\tend"};
        std::string md = serializeSnippetMarkdown(s);
        assert(md.find("name: \"Meeting \\\"Notes\\\"\"\n") != std::string::npos);
        assert(md.find("keyword: \"!notes\"\n") != std::string::npos);
        ParsedSnippet ps;
        assert(parseSnippetMarkdown(md, "meeting-notes.md", ps));
        assert(ps.snippet.name == s.name && ps.snippet.keyword == s.keyword && ps.snippet.text == s.text);
        assert(parseSnippetMarkdown("plain body\nline 2", "hello-world.md", ps));
        assert(ps.snippet.name == L"Hello World");
        assert(ps.snippet.text == L"plain body\nline 2" && ps.snippet.keyword.empty());
        assert(parseSnippetMarkdown("---\nname: \"Caf\\u00e9\"\n---\n", "x.md", ps) == false);
        assert(parseSnippetMarkdown("---\nname: \"Caf\\n\\u00e9\"\n---\nok", "x.md", ps) == false);
        assert(parseSnippetMarkdown("---\nname: \"Caf\\nline\"\n---\nok", "x.md", ps));
        assert(ps.snippet.name == L"Caf\nline" && ps.snippet.text == L"ok");
        assert(parseSnippetMarkdown("---\nunknown: \"x\"\n---\n", "x.md", ps) == false);
        assert(parseSnippetMarkdown("---\nname: \"A\"\nname: \"B\"\n---\n", "x.md", ps) == false);
        assert(parseSnippetMarkdown("---\nname: \"A\"\nkeyword: \"k\"\nenabled: false\nshow_confirmation: true\npinned: true\n---\nbody",
                                    "a.md", ps));
        assert(!ps.enabled && ps.showsConfirmation && ps.pinned && ps.snippet.text == L"body");
    }

    // Full model export -> .tinycast -> unpack -> parse -> apply restores identical data.
    {
        const double t0 = 1700000000;
        Model m;
        m.hotkey = L"Ctrl+Shift+Space";
        m.clipboardHotkey = L"Alt+Shift+V";
        m.clipboardHistory = false;
        m.aliases = {{L"aa", L"Visual Studio Code"}, {L"zz", L"nanocast:clipboard"}};
        m.favorites = {L"Visual Studio Code", L"Calculator"};
        m.quicklinks = {{L"Search Google", L"https://www.google.com/search?q={query}"}, {L"Notes", L"C:\\Users\\me\\Notes"}};
        m.commands = {{L"Silent", L"notepad.exe {query}", L"command:Silent"},
                      {L"Say", L"!cmd.exe /d /c echo {query}", L"command:Say"}};
        m.hotkeys = {{L"Ctrl+Alt+G", L"quicklink:Search Google"},
                     {L"Ctrl+Alt+L", L"nanocast:lock-screen"},
                     {L"Ctrl+Alt+S", L"command:Say"},
                     {L"Ctrl+Alt+T", L"Windows Terminal"},
                     {L"Ctrl+Alt+W", L"nanocast:window-left-half"}};
        m.snippets = {{L"Caf\u00e9", L"", L"line1\nline2"}, {L"Signature", L"!sig", L"Best,\nMe"}};
        m.notes = {{L"Caf\u00e9.md", "note", 1700000005}, {L"Hello.md", "# Hello\nworld\n", 1700000010}};
        m.ranking[L"server:index"] = ranking::Visit{t0 + 1000, t0, {L"term", L"win"}};
        m.ranking[L"nanocast:clipboard"] = ranking::Visit{t0 + 2000, t0 + 5, {}};
        auto png = testPng(2, 3, "image-payload");
        std::wstring hash = clip::hashBytes(png.data(), png.size());
        m.images[hash] = png;
        clip::Entry textEntry;
        textEntry.kind = clip::Kind::Text;
        textEntry.text = L"second\nline";
        textEntry.copiedAt = t0 + 20;
        clip::Entry pinnedEntry;
        pinnedEntry.kind = clip::Kind::Text;
        pinnedEntry.text = L"pinned first";
        pinnedEntry.copiedAt = t0 + 10;
        pinnedEntry.pinnedAt = t0 + 30;
        clip::Entry imageEntry;
        imageEntry.kind = clip::Kind::Image;
        imageEntry.hash = hash;
        imageEntry.width = 2;
        imageEntry.height = 3;
        imageEntry.bytes = (UINT32)png.size();
        imageEntry.copiedAt = t0 + 15;
        imageEntry.pinnedAt = t0 + 40;
        clip::Entry fileEntry;
        fileEntry.kind = clip::Kind::Files;
        fileEntry.paths = {L"C:\\Temp\\file.txt"};
        fileEntry.copiedAt = t0 + 5;
        m.clips.entries = {textEntry, imageEntry, pinnedEntry, fileEntry};

        Bundle exported;
        ExportSummary exp;
        assert(buildBundle(m, "0.1.0", t0, exported, exp));
        assert(exported.count("manifest.json") && exported.count("settings.json") && exported.count("quicklinks.json") &&
               exported.count("custom-commands.json") && exported.count("window-management.json") &&
               exported.count("clipboard/items.jsonl") && exported.count("learning/ranking.json") &&
               exported.count("learning/emoji.json") && exported.count("learning/calculator.json"));
        assert(exported.count("clipboard/images/" + utf8(hash) + ".png"));
        assert(exported.count("snippets/caf\u00e9.md") && exported.count("snippets/signature.md"));
        assert(exported.count("notes/Caf\u00e9.md") && exported.count("notes/Hello.md"));
        assert(exp.manifest.format == 2 && exp.manifest.count("configuration") == 1 &&
               exp.manifest.count("quicklinks") == 2 && exp.manifest.count("customCommands") == 2 &&
               exp.manifest.count("snippets") == 2 && exp.manifest.count("notes") == 2 &&
               exp.manifest.count("clipboard") == 4 && exp.manifest.count("learning") == 2 &&
               exp.missingImages == 0 && exp.skippedHotkeys == 0);
        auto manifest = parseJson(exported["manifest.json"].data);
        assert(manifest && manifest->get("format")->i() == 2);
        auto clipLines = exported["clipboard/items.jsonl"].data;
        assert(clipLines.find("\\n") != std::string::npos);  // real newlines are escaped inside the JSONL line
        assert(std::count(clipLines.begin(), clipLines.end(), '\n') == 4);
        assert(clipLines.find("/Users") == std::string::npos && clipLines.find("/Library") == std::string::npos);
        assert(clipLines.find(hash.empty() ? "" : utf8(hash) + ".png") != std::string::npos);

        std::vector<uint8_t> archiveBytes;
        assert(packArchive(exported, archiveBytes, error));
        Bundle unpacked2;
        assert(unpackArchive(archiveBytes, unpacked2, error));
        ModelPatch patch;
        ImportSummary summary;
        assert(parseBundle(unpacked2, patch, summary, error));
        Model restored;
        applyPatch(restored, patch, summary, t0);
        assert(restored.hotkey == m.hotkey && restored.clipboardHotkey == m.clipboardHotkey);
        assert(restored.clipboardHistory == m.clipboardHistory);
        assert(restored.aliases.size() == m.aliases.size());
        for (size_t i = 0; i < m.aliases.size(); ++i)
            assert(restored.aliases[i].name == m.aliases[i].name && restored.aliases[i].target == m.aliases[i].target);
        assert(restored.favorites == m.favorites);
        assert(restored.quicklinks == m.quicklinks);
        assert(restored.commands.size() == m.commands.size());
        for (size_t i = 0; i < m.commands.size(); ++i)
            assert(restored.commands[i].name == m.commands[i].name && restored.commands[i].line == m.commands[i].line &&
                   restored.commands[i].id == m.commands[i].id);
        assert(sameSortedHotkeys(restored, m));
        assert(restored.hotkeys.size() == m.hotkeys.size());
        assert(restored.snippets.size() == m.snippets.size());
        for (size_t i = 0; i < m.snippets.size(); ++i)
            assert(restored.snippets[i].name == m.snippets[i].name &&
                   restored.snippets[i].keyword == m.snippets[i].keyword &&
                   restored.snippets[i].text == m.snippets[i].text);
        assert(restored.notes.size() == m.notes.size());
        for (size_t i = 0; i < m.notes.size(); ++i)
            assert(restored.notes[i].name == m.notes[i].name && restored.notes[i].data == m.notes[i].data);
        assert(restored.ranking.size() == m.ranking.size());
        for (auto& [key, visit] : m.ranking) {
            auto it = restored.ranking.find(key);
            assert(it != restored.ranking.end());
            assert(it->second.anchor == visit.anchor && it->second.openedAt == visit.openedAt &&
                   it->second.terms == visit.terms);
        }
        assert(restored.clips.entries.size() == 4);
        for (size_t i = 0; i < 4; ++i) {
            assert(restored.clips.entries[i].kind == m.clips.entries[i].kind);
            assert(restored.clips.entries[i].text == m.clips.entries[i].text);
            assert(restored.clips.entries[i].hash == m.clips.entries[i].hash);
            assert(restored.clips.entries[i].paths == m.clips.entries[i].paths);
            assert(restored.clips.entries[i].copiedAt == m.clips.entries[i].copiedAt);
            assert(restored.clips.entries[i].pinnedAt == m.clips.entries[i].pinnedAt);
            assert(restored.clips.entries[i].width == m.clips.entries[i].width);
            assert(restored.clips.entries[i].height == m.clips.entries[i].height);
        }
        assert(restored.images[hash] == png);
        assert(summary.clipboard == 4 && summary.snippets == 2 && summary.notes == 2 && summary.learning == 2 &&
               summary.quicklinks == 2 && summary.customCommands == 2 && summary.settingsFields == 1 &&
               summary.favorites == 2 && summary.aliases == 2);
        assert(summary.ignoredHotkeys == 0 && summary.ignoredSettings == 0 && summary.ignoredWindowItems == 0);

        // Applying the same backup again merges without duplicating snippets, notes or clips.
        ImportSummary again;
        applyPatch(restored, patch, again, t0);
        assert(restored.snippets.size() == 2 && restored.notes.size() == 4 && restored.clips.entries.size() == 4);
        assert(again.clipboard == 0 && again.snippets == 0 && again.notes == 2);
    }

    // Export output checked field-by-field against the upstream Swift Codable shapes and date strategies.
    {
        const double t0 = 1700000000.5;
        const double refEpoch = 978307200.0;  // 2001-01-01T00:00:00Z, Foundation's deferred Date epoch
        Model m;
        m.hotkey = L"Ctrl+Shift+Space";
        m.clipboardHotkey = L"Alt+Shift+V";
        m.clipboardHistory = false;
        m.aliases = {{L"vs", L"Visual Studio Code"}};
        m.favorites = {L"Calculator"};
        m.quicklinks = {{L"Search", L"https://example.com/?q={query}"}};
        m.commands = {{L"Say", L"!cmd.exe /d /c echo {query}", L"command:Say"}};
        m.hotkeys = {{L"Ctrl+Alt+G", L"quicklink:Search"},
                     {L"Ctrl+Alt+S", L"command:Say"},
                     {L"Ctrl+Alt+L", L"nanocast:lock-screen"},
                     {L"Ctrl+Alt+W", L"nanocast:window-left-half"},
                     {L"Ctrl+Alt+T", L"Windows Terminal"}};
        m.snippets = {{L"Meeting Notes", L"!sig", L"Line 1\nLine 2"}};
        m.notes = {{L"Upper.MD", "upper note", 1700000000}, {L"Hello.md", "# Hello", 1700000001}};
        m.ranking[L"server:index"] = ranking::Visit{t0 + 1000, t0, {L"term"}};
        auto png = testPng(2, 3, "shape");
        std::wstring hash = clip::hashBytes(png.data(), png.size());
        m.images[hash] = png;
        clip::Entry te;
        te.kind = clip::Kind::Text;
        te.text = L"one\ntwo";
        te.copiedAt = t0;
        clip::Entry ie;
        ie.kind = clip::Kind::Image;
        ie.hash = hash;
        ie.width = 2;
        ie.height = 3;
        ie.bytes = (UINT32)png.size();
        ie.copiedAt = t0 + 1;
        ie.pinnedAt = t0 + 2;
        clip::Entry fe;
        fe.kind = clip::Kind::Files;
        fe.paths = {L"C:\\Temp\\f.txt"};
        fe.copiedAt = t0 + 3;
        m.clips.entries = {te, ie, fe};
        Bundle b;
        ExportSummary sum;
        assert(buildBundle(m, "0.1.1", t0, b, sum));

        // BackupManifest: format Int 2, appVersion String, createdAt ISO-8601 String, counts [String: Int].
        auto manifest = parseJson(b["manifest.json"].data);
        assert(manifest && manifest->kind == Json::Kind::Object && manifest->object.size() == 4);
        assert(manifest->get("format")->kind == Json::Kind::Number && manifest->get("format")->i() == 2);
        assert(manifest->get("appVersion")->str() && *manifest->get("appVersion")->str() == "0.1.1");
        assert(manifest->get("createdAt")->str() && parseIsoTime(*manifest->get("createdAt")->str()));
        assert(manifest->get("counts")->kind == Json::Kind::Object);
        for (auto* key : {"configuration", "clipboard", "snippets", "notes", "quicklinks", "customCommands",
                          "windowManagement", "learning"}) {
            const Json* count = manifest->get("counts")->get(key);
            assert(count && count->kind == Json::Kind::Number);
        }
        assert(manifest->get("counts")->get("notes")->i() == 2);

        auto checkCombo = [&](const Json* binding) {
            assert(binding && binding->kind == Json::Kind::Object && binding->object.size() == 1);
            const Json* combo = binding->get("combo");
            assert(combo && combo->kind == Json::Kind::Object);
            const Json* zero = combo->get("_0");
            assert(zero && zero->kind == Json::Kind::Object && zero->object.size() == 2);
            assert(zero->get("carbonKeyCode") && zero->get("carbonKeyCode")->kind == Json::Kind::Number);
            assert(zero->get("carbonModifiers") && zero->get("carbonModifiers")->kind == Json::Kind::Number);
        };

        // SettingsBackup slice: all optional in Swift, with HotKeyBinding.combo {"combo":{"_0":...}}.
        auto settings = parseJson(b["settings.json"].data);
        assert(settings && settings->kind == Json::Kind::Object);
        for (auto* key : {"favoriteApps", "hiddenLauncherItems", "hiddenLauncherKinds", "hotkeys",
                          "launcherAliases", "pinnedEmoji", "settings"})
            assert(settings->get(key));
        assert(settings->get("favoriteApps")->kind == Json::Kind::Array);
        assert(settings->get("hiddenLauncherItems")->kind == Json::Kind::Array);
        assert(settings->get("hiddenLauncherKinds")->kind == Json::Kind::Array);
        assert(settings->get("pinnedEmoji")->kind == Json::Kind::Array);
        assert(settings->get("launcherAliases")->get("vs") &&
               settings->get("launcherAliases")->get("vs")->str() &&
               *settings->get("launcherAliases")->get("vs")->str() == "Visual Studio Code");
        const Json* clipFlag = settings->get("settings")->get("clipboardEnabled");
        assert(clipFlag && clipFlag->kind == Json::Kind::Bool && !clipFlag->b());
        const Json* hk = settings->get("hotkeys");
        assert(hk && hk->kind == Json::Kind::Object);
        checkCombo(hk->get("togglePalette"));
        checkCombo(hk->get("apps")->get("Windows Terminal"));
        checkCombo(hk->get("commands")->get("command:clipboard-history"));
        checkCombo(hk->get("systemActions")->get("lock-screen"));
        checkCombo(hk->get("windowCommands")->get("left-half"));

        // Quicklink: SettingsBackup uses plain JSONEncoder/JSONDecoder, so DateTime is a reference-date
        // Double (seconds since 2001-01-01), not an ISO-8601 string.
        auto ql = parseJson(b["quicklinks.json"].data);
        assert(ql && ql->kind == Json::Kind::Object);
        assert(ql->get("hotkeys")->get("quicklinks")->kind == Json::Kind::Object);
        assert(ql->get("quicklinks")->kind == Json::Kind::Array && ql->get("quicklinks")->array.size() == 1);
        const Json& q = ql->get("quicklinks")->array[0];
        const Json* created = q.get("createdAt");
        assert(created && created->kind == Json::Kind::Number);
        assert(std::fabs(created->number - (t0 - refEpoch)) < 1e-6);
        const Json* qid = q.get("id");
        assert(qid && qid->str() && isUuidString(*qid->str()));
        assert(q.get("name") && q.get("name")->str() && *q.get("name")->str() == "Search");
        assert(q.get("link") && q.get("link")->str() &&
               *q.get("link")->str() == "https://example.com/?q={query}");
        assert(q.get("isEnabled") && q.get("isEnabled")->kind == Json::Kind::Bool && q.get("isEnabled")->b());
        assert(q.get("showsInRootSearch") && q.get("showsInRootSearch")->kind == Json::Kind::Bool &&
               q.get("showsInRootSearch")->b());
        const Json* qHotkeys = ql->get("hotkeys")->get("quicklinks");
        assert(qHotkeys->object.size() == 1);
        checkCombo(qHotkeys->get(*qid->str()));

        // CustomCommand: required id UUID, name, command; optional flags and arguments.
        auto cc = parseJson(b["custom-commands.json"].data);
        assert(cc && cc->kind == Json::Kind::Object);
        assert(cc->get("customCommands")->kind == Json::Kind::Array &&
               cc->get("customCommands")->array.size() == 1);
        const Json& cmd = cc->get("customCommands")->array[0];
        const Json* cid = cmd.get("id");
        assert(cid && cid->str() && isUuidString(*cid->str()));
        assert(cmd.get("name")->str() && *cmd.get("name")->str() == "Say");
        assert(cmd.get("command")->str() && *cmd.get("command")->str() == "cmd.exe /d /c echo {query}");
        assert(cmd.get("arguments") && cmd.get("arguments")->kind == Json::Kind::Array &&
               cmd.get("arguments")->array.empty());
        for (auto* key : {"isEnabled", "loadsShellEnvironment", "requiresConfirmation", "showsConfirmation",
                          "showsInRootSearch", "showsOutput"})
            assert(cmd.get(key) && cmd.get(key)->kind == Json::Kind::Bool);
        assert(cmd.get("showsOutput")->b());
        const Json* cHotkeys = cc->get("hotkeys")->get("customCommands");
        assert(cHotkeys && cHotkeys->object.size() == 1);
        checkCombo(cHotkeys->get(*cid->str()));

        // Window management slice: empty arrays and HotkeyBackup object.
        auto wm = parseJson(b["window-management.json"].data);
        assert(wm && wm->kind == Json::Kind::Object && wm->object.size() == 4);
        for (auto* key : {"customWindowSizes", "windowLayouts", "windowRooms"})
            assert(wm->get(key)->kind == Json::Kind::Array && wm->get(key)->array.empty());
        assert(wm->get("hotkeys")->kind == Json::Kind::Object && wm->get("hotkeys")->object.empty());

        // BackupClipboardItem lines: compact JSONL, ISO-8601 dates, only the Codable keys.
        const std::string& clipLines = b["clipboard/items.jsonl"].data;
        assert(std::count(clipLines.begin(), clipLines.end(), '\n') == 3);
        size_t at = 0;
        int linesSeen = 0;
        while (at < clipLines.size()) {
            size_t end = clipLines.find('\n', at);
            auto line = parseJson(clipLines.substr(at, end - at));
            at = end + 1;
            assert(line && line->kind == Json::Kind::Object);
            const Json* kind = line->get("kind");
            assert(kind && kind->str() &&
                   (*kind->str() == "text" || *kind->str() == "image" || *kind->str() == "file"));
            const Json* createdAt = line->get("createdAt");
            assert(createdAt && createdAt->str() && parseIsoTime(*createdAt->str()));
            for (auto& [key, value] : line->object) {
                (void)value;
                assert(key == "kind" || key == "createdAt" || key == "pinnedAt" || key == "text" ||
                       key == "imageName");
            }
            if (*kind->str() == "image") {
                assert(line->get("imageName") && line->get("imageName")->str());
                assert(b.count("clipboard/images/" + *line->get("imageName")->str()));
                const Json* pinned = line->get("pinnedAt");
                assert(pinned && pinned->str() && parseIsoTime(*pinned->str()));
            } else {
                assert(line->get("text") && line->get("text")->str());
                assert(!line->get("imageName"));
            }
            ++linesSeen;
        }
        assert(linesSeen == 3);

        // LauncherVisit: anchor/openedAt ISO-8601 strings, searchTerms [String]. Emoji/calculator arrays.
        auto rk = parseJson(b["learning/ranking.json"].data);
        assert(rk && rk->kind == Json::Kind::Object);
        const Json* visit = rk->get("server:index");
        assert(visit && visit->kind == Json::Kind::Object && visit->object.size() == 3);
        assert(visit->get("anchor")->str() && parseIsoTime(*visit->get("anchor")->str()));
        assert(visit->get("openedAt")->str() && parseIsoTime(*visit->get("openedAt")->str()));
        assert(visit->get("searchTerms")->kind == Json::Kind::Array &&
               visit->get("searchTerms")->array[0].str() &&
               *visit->get("searchTerms")->array[0].str() == "term");
        assert(parseJson(b["learning/emoji.json"].data)->kind == Json::Kind::Array);
        assert(parseJson(b["learning/calculator.json"].data)->kind == Json::Kind::Array);

        // Snippets use upstream's Markdown serializer; notes get a lowercase .md extension for Mac's reader.
        assert(b.count("snippets/meeting-notes.md"));
        assert(b["snippets/meeting-notes.md"].data ==
               "---\nname: \"Meeting Notes\"\nkeyword: \"!sig\"\nenabled: true\nshow_confirmation: false\n---\n"
               "Line 1\nLine 2");
        assert(b.count("notes/Upper.md") && !b.count("notes/Upper.MD"));
        assert(b.count("notes/Hello.md") && b["notes/Hello.md"].mtime == 1700000001);

        // An 8-byte timespec (subtype 'S') for MTM is still read as the note's mtime.
        std::string raw;
        raw.append("AA01", 4);
        putLe(raw, 0, 2);
        raw.append("TYP", 3);
        raw += '1';
        raw += 'F';
        raw.append("PAT", 3);
        raw += 'P';
        putLe(raw, 4, 2);
        raw += "a.md";
        raw.append("DAT", 3);
        raw += 'A';
        putLe(raw, 2, 2);
        raw.append("MTM", 3);
        raw += 'S';
        putLe(raw, 1700000000, 8);
        uint16_t rawSize = (uint16_t)raw.size();
        raw[4] = (char)(rawSize & 0xFF);
        raw[5] = (char)(rawSize >> 8);
        raw += "hi";
        Bundle mtmBundle;
        assert(decodeArchive((const uint8_t*)raw.data(), raw.size(), mtmBundle, error) == ArchiveResult::Ok);
        assert(mtmBundle.count("a.md") && mtmBundle["a.md"].data == "hi" &&
               mtmBundle["a.md"].mtime == 1700000000);
    }

    // Hand-built fixture in the exact upstream schema (as a Mac Tinycast would write it).
    {
        Bundle b;
        b["manifest.json"] = BundleFile{
            "{\n  \"appVersion\": \"1.2.3\",\n  \"counts\": {\n    \"clipboard\": 2,\n    \"configuration\": 1,\n"
            "    \"customCommands\": 1,\n    \"learning\": 1,\n    \"notes\": 1,\n    \"quicklinks\": 1,\n"
            "    \"snippets\": 1,\n    \"windowManagement\": 0\n  },\n  \"createdAt\": \"2023-11-14T22:13:20Z\",\n"
            "  \"format\": 2,\n  \"futureField\": true\n}\n",
            0};
        b["settings.json"] = BundleFile{
            "{\n  \"favoriteApps\": [\"com.apple.Safari\", \"Calculator\"],\n"
            "  \"hiddenLauncherItems\": [],\n  \"hiddenLauncherKinds\": [],\n"
            "  \"hotkeys\": {\n    \"apps\": {\"com.apple.Safari\": {\"combo\": {\"_0\": {\"carbonKeyCode\": 1, "
            "\"carbonModifiers\": 4096}}}},\n"
            "    \"commands\": {\"command:search-files\": {\"combo\": {\"_0\": {\"carbonKeyCode\": 34, "
            "\"carbonModifiers\": 2048}}}},\n"
            "    \"systemActions\": {\"lock-screen\": {\"combo\": {\"_0\": {\"carbonKeyCode\": 40, "
            "\"carbonModifiers\": 4096}}}},\n"
            "    \"togglePalette\": {\"combo\": {\"_0\": {\"carbonKeyCode\": 49, \"carbonModifiers\": 6144}}}\n  },\n"
            "  \"launcherAliases\": {\"vs\": \"com.apple.Safari\"},\n  \"pinnedEmoji\": [],\n"
            "  \"settings\": {\"clipboardEnabled\": true, \"launchAtLogin\": false, \"appearance\": \"dark\"}\n}\n",
            0};
        const std::string quickId = "11111111-2222-3333-8444-555555555555";
        b["quicklinks.json"] = BundleFile{
            "{\n  \"hotkeys\": {\"quicklinks\": {\"" + quickId + "\": {\"combo\": {\"_0\": {\"carbonKeyCode\": 3, "
            "\"carbonModifiers\": 4096}}}}},\n"
            "  \"quicklinks\": [{\"createdAt\": 694321445, \"id\": \"" + quickId + "\", "
            "\"isEnabled\": true, \"link\": \"https://example.com/?q={query}\", \"name\": \"Example\", "
            "\"pinnedAt\": 694321445, \"showsInRootSearch\": true, \"futureField\": {\"x\": 1}}]\n}\n",
            0};
        const std::string cmdId = "aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee";
        b["custom-commands.json"] = BundleFile{
            "{\n  \"customCommands\": [{\"arguments\": [], \"command\": \"echo hi\", \"id\": \"" + cmdId + "\", "
            "\"isEnabled\": true, \"loadsShellEnvironment\": false, \"name\": \"Hi\", \"requiresConfirmation\": "
            "false, \"showsConfirmation\": false, \"showsInRootSearch\": true, \"showsOutput\": true, "
            "\"futureField\": 7}],\n"
            "  \"hotkeys\": {\"customCommands\": {\"" + cmdId + "\": {\"combo\": {\"_0\": {\"carbonKeyCode\": 17, "
            "\"carbonModifiers\": 4096}}}}}\n}\n",
            0};
        b["window-management.json"] = BundleFile{
            "{\"customWindowSizes\":[],\"hotkeys\":{},\"windowLayouts\":[],\"windowRooms\":[]}", 0};
        auto png = testPng(5, 7, "mac-image");
        b["clipboard/images/abc.png"] = BundleFile{std::string(png.begin(), png.end()), 0};
        b["clipboard/items.jsonl"] = BundleFile{
            "{\"createdAt\":\"2023-11-14T22:13:20Z\",\"kind\":\"text\",\"sourceBundleID\":\"com.apple.Safari\","
            "\"text\":\"one\\ntwo\"}\n"
            "{\"createdAt\":\"2023-11-14T22:13:30Z\",\"imageName\":\"abc.png\",\"kind\":\"image\","
            "\"pinnedAt\":\"2023-11-14T22:14:00Z\"}\n",
            0};
        b["snippets/signature.md"] = BundleFile{
            "---\nname: \"Signature\"\nkeyword: \"!sig\"\nenabled: true\nshow_confirmation: false\n---\nBest,\nMe", 0};
        b["notes/Hello.md"] = BundleFile{"# Hello\nbody", 1700000000};
        b["learning/ranking.json"] = BundleFile{
            "{\n  \"server:index\": {\n    \"anchor\": \"2023-11-15T00:00:00Z\",\n    \"openedAt\": "
            "\"2023-11-14T22:13:20Z\",\n    \"searchTerms\": [\"term\"],\n    \"futureField\": true\n  }\n}\n",
            0};
        b["learning/emoji.json"] = BundleFile{"[]", 0};
        b["learning/calculator.json"] = BundleFile{"[]", 0};
        std::vector<uint8_t> bytes;
        assert(packArchive(b, bytes, error));
        Bundle out;
        assert(unpackArchive(bytes, out, error));
        ModelPatch patch;
        ImportSummary summary;
        assert(parseBundle(out, patch, summary, error));
        Model m;
        applyPatch(m, patch, summary, 1700000000);
        assert(m.clipboardHistory == true);
        assert(m.aliases.size() == 1 && m.aliases[0].name == L"vs" && m.aliases[0].target == L"com.apple.Safari");
        std::vector<std::wstring> expectedFavorites{L"com.apple.Safari", L"Calculator"};
        assert(m.favorites == expectedFavorites);
        assert(m.quicklinks.size() == 1 && m.quicklinks[0].first == L"Example" &&
               m.quicklinks[0].second == L"https://example.com/?q={query}");
        assert(m.commands.size() == 1 && m.commands[0].name == L"Hi" && m.commands[0].line == L"!echo hi");
        assert(m.hotkey == L"Ctrl+Alt+Space");
        assert(m.clipboardHotkey.empty());
        assert(m.hotkeys.size() == 5);
        auto hasHotkey = [&](const std::wstring& key, const std::wstring& target) {
            for (auto& [k, t] : m.hotkeys)
                if (k == key && t == target) return true;
            return false;
        };
        assert(hasHotkey(L"Ctrl+S", L"com.apple.Safari"));
        assert(hasHotkey(L"Alt+I", L"nanocast:files"));
        assert(hasHotkey(L"Ctrl+K", L"nanocast:lock-screen"));
        assert(hasHotkey(L"Ctrl+F", L"quicklink:Example"));
        assert(hasHotkey(L"Ctrl+T", L"command:Hi"));
        assert(m.snippets.size() == 1 && m.snippets[0].name == L"Signature" && m.snippets[0].keyword == L"!sig" &&
               m.snippets[0].text == L"Best,\nMe");
        assert(m.notes.size() == 1 && m.notes[0].name == L"Hello.md" && m.notes[0].data == "# Hello\nbody");
        assert(m.clips.entries.size() == 2);
        assert(m.clips.entries[0].kind == clip::Kind::Image && m.clips.entries[0].width == 5 &&
               m.clips.entries[0].height == 7 && m.clips.entries[0].pinnedAt == 1700000040);
        assert(m.clips.entries[1].kind == clip::Kind::Text && m.clips.entries[1].text == L"one\ntwo" &&
               m.clips.entries[1].copiedAt == 1700000000);
        assert(m.ranking.size() == 1 && m.ranking[L"server:index"].terms == std::vector<std::wstring>{L"term"});
        assert(summary.ignoredSettings == 2);  // launchAtLogin and appearance are not Windows settings
        // Slice isolation: crafted fields filed under the wrong category are not imported.
        Bundle crafted = out;
        crafted["settings.json"].data = "{\"customCommands\":[{\"id\":\"x\",\"name\":\"Crafted\",\"command\":\"calc\"}],"
                                        "\"hotkeys\":{\"customCommands\":{\"x\":{\"combo\":{\"_0\":"
                                        "{\"carbonKeyCode\":0,\"carbonModifiers\":0}}}}}"
                                        ",\"quicklinks\":[{\"name\":\"Wrong\",\"link\":\"x\"}]}";
        crafted.erase("custom-commands.json");
        crafted.erase("quicklinks.json");
        auto craftedManifest = parseJson(crafted["manifest.json"].data);
        assert(craftedManifest);
        craftedManifest->object.erase("customCommands");
        craftedManifest->object.erase("quicklinks");
        crafted["manifest.json"].data = dumpJson(*craftedManifest, true);
        ModelPatch wrong;
        ImportSummary wrongSummary;
        assert(parseBundle(crafted, wrong, wrongSummary, error));
        assert(!wrong.commands.has_value() && !wrong.quicklinks.has_value() && !wrong.hotkeyLines.has_value());
        Model wrongModel;
        applyPatch(wrongModel, wrong, wrongSummary, 1700000000);
        assert(wrongModel.commands.empty() && wrongModel.quicklinks.empty() && wrongModel.hotkeys.empty());
    }

    // Old Windows exports wrote quicklinks.createdAt as ISO-8601; import still accepts them,
    // and unknown archive files are ignored.
    {
        Bundle b;
        b["manifest.json"] = BundleFile{
            "{\"format\":2,\"appVersion\":\"0.1.0\",\"createdAt\":\"2023-11-14T22:13:20Z\","
            "\"counts\":{\"configuration\":0,\"quicklinks\":1,\"customCommands\":0}}", 0};
        b["quicklinks.json"] = BundleFile{
            "{\"hotkeys\":{\"quicklinks\":{}},\"quicklinks\":[{\"createdAt\":\"2023-11-14T22:13:20Z\","
            "\"id\":\"11111111-2222-3333-8444-555555555555\",\"isEnabled\":true,"
            "\"link\":\"https://example.com\",\"name\":\"Old\",\"showsInRootSearch\":true}]}", 0};
        b["future.json"] = BundleFile{"{\"unknown\":true}", 0};
        b["clipboard/images/ignored.txt"] = BundleFile{"x", 0};
        ModelPatch patch;
        ImportSummary summary;
        assert(parseBundle(b, patch, summary, error));
        assert(patch.quicklinks && patch.quicklinks->size() == 1 && (*patch.quicklinks)[0].first == L"Old" &&
               (*patch.quicklinks)[0].second == L"https://example.com");
    }

    // Mac-shaped minimal files: absent optional fields fall back to the upstream defaults and
    // unknown keys/archive entries are ignored.
    {
        Bundle b;
        b["manifest.json"] = BundleFile{
            "{\"appVersion\":\"1\",\"counts\":{\"configuration\":1,\"quicklinks\":1,\"customCommands\":1},"
            "\"createdAt\":\"2023-11-14T22:13:20Z\",\"format\":2,\"futureField\":1}", 0};
        b["settings.json"] = BundleFile{
            "{\"futureTopLevel\":{\"nested\":[1,2,3]},\"settings\":{\"clipboardEnabled\":true,"
            "\"futureSetting\":\"x\"}}", 0};
        b["quicklinks.json"] = BundleFile{
            "{\"quicklinks\":[{\"name\":\"Min\",\"link\":\"https://example.com\",\"futureField\":null}]}", 0};
        b["custom-commands.json"] = BundleFile{
            "{\"customCommands\":[{\"id\":\"aaaaaaaa-bbbb-4ccc-8ddd-eeeeeeeeeeee\",\"name\":\"Hi\","
            "\"command\":\"echo hi\",\"futureField\":true}]}", 0};
        ModelPatch patch;
        ImportSummary summary;
        assert(parseBundle(b, patch, summary, error));
        assert(patch.clipboardHistory && *patch.clipboardHistory);
        assert(patch.quicklinks && patch.quicklinks->size() == 1 &&
               (*patch.quicklinks)[0].first == L"Min" && (*patch.quicklinks)[0].second == L"https://example.com");
        assert(patch.commands && patch.commands->size() == 1 && (*patch.commands)[0].line == L"echo hi");
    }

    // Manifest version must match exactly; unreadable manifests are rejected.
    {
        Bundle b;
        b["manifest.json"] = BundleFile{"{\"format\":1,\"appVersion\":\"1\",\"createdAt\":\"2023-01-01T00:00:00Z\",\"counts\":{}}", 0};
        ModelPatch patch;
        ImportSummary summary;
        assert(!parseBundle(b, patch, summary, error));
        assert(error.find("format 1") != std::string::npos && error.find("expected 2") != std::string::npos);
        b["manifest.json"].data = "{\"format\":3,\"appVersion\":\"1\",\"createdAt\":\"2023-01-01T00:00:00Z\",\"counts\":{}}";
        assert(!parseBundle(b, patch, summary, error));
        assert(error.find("format 3") != std::string::npos);
        Bundle empty;
        assert(!parseBundle(empty, patch, summary, error));
        assert(!error.empty());
    }

    // Unsupported upstream features are reported when restoring.
    {
        Bundle b;
        b["manifest.json"] = BundleFile{
            "{\"format\":2,\"appVersion\":\"1\",\"createdAt\":\"2023-01-01T00:00:00Z\",\"counts\":{"
            "\"configuration\":1,\"windowManagement\":1,\"learning\":1,\"snippets\":1}}", 0};
        b["settings.json"] = BundleFile{
            "{\"hotkeys\":{\"apps\":{\"com.apple.Safari\":{\"doubleTap\":{\"_0\":\"command\"}}},"
            "\"panes\":{\"x\":{\"combo\":{\"_0\":{\"carbonKeyCode\":1,\"carbonModifiers\":4096}}}}},"
            "\"hiddenLauncherItems\":[\"a\"],\"pinnedEmoji\":[\"x\"]}", 0};
        b["window-management.json"] = BundleFile{
            "{\"windowLayouts\":[{\"id\":\"x\"}],\"windowRooms\":[{}],\"customWindowSizes\":[],"
            "\"hotkeys\":{\"windowLayouts\":{\"x\":{\"combo\":{\"_0\":{\"carbonKeyCode\":1,\"carbonModifiers\":4096}}}}}}", 0};
        b["learning/ranking.json"] = BundleFile{"{}", 0};
        b["learning/emoji.json"] = BundleFile{"[{\"glyph\":\"x\"}]", 0};
        b["learning/calculator.json"] = BundleFile{"[]", 0};
        b["snippets/old.md"] = BundleFile{
            "---\nname: \"Old\"\nenabled: false\nshow_confirmation: false\npinned: true\n---\nbody", 0};
        ModelPatch patch;
        ImportSummary summary;
        assert(parseBundle(b, patch, summary, error));
        assert(summary.ignoredHotkeys == 3);
        assert(summary.ignoredSettings == 2);
        assert(summary.ignoredWindowItems == 2);
        assert(summary.ignoredLearning == 1);
        assert(summary.ignoredSnippets == 1);
        Model m;
        applyPatch(m, patch, summary, 1700000000);
        assert(m.snippets.size() == 1 && m.snippets[0].name == L"Old" && m.snippets[0].text == L"body");
    }

    // A snippet without a header is named after its whole file name.
    {
        Bundle b;
        b["snippets/meeting-notes.md"] = BundleFile{"body", 0};
        ModelPatch patch;
        ImportSummary summary;
        parseSnippets(b, patch, summary);
        assert(patch.snippets.size() == 1 && patch.snippets[0].name == L"Meeting Notes" &&
               patch.snippets[0].text == L"body");
    }

    // Settings INI editing preserves comments and unrelated keys; restoring replaces libraries.
    {
        std::wstring original =
            L"; top comment\r\n[General]\r\n; keep this comment\r\nhotkey=Alt+Space\r\nclipboardHistory=off\r\n"
            L"other=keep\r\n\r\n[Aliases]\r\n; alias comment\r\naa=old\r\n\r\n[Favorites]\r\n1=Old\r\n\r\n"
            L"[Quicklinks]\r\nOld=https://old\r\n\r\n[Commands]\r\nOld=old.exe\r\n\r\n[Hotkeys]\r\n"
            L"Ctrl+Alt+T=Windows Terminal\r\n\r\n[Other]\r\nx=y\r\n";
        ModelPatch patch;
        patch.clipboardHistory = true;
        patch.hotkey = L"Ctrl+Shift+Space";
        patch.clipboardHotkey = L"Alt+Shift+V";
        patch.aliases = std::vector<userlists::Alias>{{L"vs", L"Visual Studio Code"}};
        patch.favorites = std::vector<std::wstring>{L"Calculator", L"Notepad"};
        patch.quicklinks = std::vector<std::pair<std::wstring, std::wstring>>{{L"Google", L"https://google.com"}};
        patch.commands = std::vector<customcommands::Entry>{{L"Say", L"!cmd.exe /c echo hi", L"command:Say"}};
        patch.hotkeyLines = std::vector<std::pair<std::wstring, std::wstring>>{
            {L"Ctrl+Alt+T", L"Windows Terminal"}, {L"Ctrl+Alt+C", L"nanocast:clipboard"}};
        std::wstring updated = applySettingsIniText(original, patch);
        assert(updated.find(L"; top comment\r\n") == 0);
        assert(updated.find(L"; keep this comment\r\n") != std::wstring::npos);
        assert(updated.find(L"hotkey=Ctrl+Shift+Space\r\n") != std::wstring::npos);
        assert(updated.find(L"clipboardHistory=on\r\n") != std::wstring::npos);
        assert(updated.find(L"clipboardHotkey=Alt+Shift+V\r\n") != std::wstring::npos);
        assert(updated.find(L"other=keep\r\n") != std::wstring::npos);
        assert(updated.find(L"aa=old") == std::wstring::npos && updated.find(L"vs=Visual Studio Code\r\n") != std::wstring::npos);
        assert(updated.find(L"; alias comment\r\n") != std::wstring::npos);
        assert(updated.find(L"1=Calculator\r\n2=Notepad\r\n") != std::wstring::npos);
        assert(updated.find(L"Old=https://old") == std::wstring::npos &&
               updated.find(L"Google=https://google.com\r\n") != std::wstring::npos);
        assert(updated.find(L"Old=old.exe") == std::wstring::npos &&
               updated.find(L"Say=!cmd.exe /c echo hi\r\n") != std::wstring::npos);
        assert(updated.find(L"[Hotkeys]\r\nCtrl+Alt+T=Windows Terminal\r\nCtrl+Alt+C=nanocast:clipboard\r\n") !=
               std::wstring::npos);
        assert(updated.find(L"[Other]\r\nx=y\r\n") != std::wstring::npos);
        assert(iniValue(updated, L"General", L"hotkey") == L"Ctrl+Shift+Space");
        auto aliases = userlists::parseAliases(iniEntriesText(iniEntries(updated, L"Aliases")));
        assert(aliases.size() == 1 && aliases[0].name == L"vs" && aliases[0].target == L"Visual Studio Code");

        // Win32 profile APIs read back the UTF-16LE file the editor writes.
        wchar_t temp[MAX_PATH];
        GetTempPathW(MAX_PATH, temp);
        std::wstring path = std::wstring(temp) + L"nanocast_backup_ini_" + std::to_wstring(GetCurrentProcessId()) + L".ini";
        assert(writeFileTextAtomic(path, updated, true));
        wchar_t value[128] = L"";
        GetPrivateProfileStringW(L"General", L"hotkey", L"", value, 128, path.c_str());
        assert(std::wstring(value) == L"Ctrl+Shift+Space");
        DeleteFileW(path.c_str());
    }

    // Disk round-trip: gather -> export -> restore into a modified folder, with an automatic backup first.
    {
        wchar_t temp[MAX_PATH];
        GetTempPathW(MAX_PATH, temp);
        std::wstring dir = std::wstring(temp) + L"nanocast_backup_dir_" + std::to_wstring(GetCurrentProcessId());
        auto cleanup = [&](const std::wstring& root) {
            auto removeFiles = [&](auto&& self, const std::wstring& folder, const wchar_t* pattern) -> void {
                WIN32_FIND_DATAW fd;
                HANDLE h = FindFirstFileW((folder + L"\\" + pattern).c_str(), &fd);
                if (h != INVALID_HANDLE_VALUE) {
                    do {
                        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                            DeleteFileW((folder + L"\\" + fd.cFileName).c_str());
                        else if (wcscmp(fd.cFileName, L".") != 0 && wcscmp(fd.cFileName, L"..") != 0) {
                            self(self, folder + L"\\" + fd.cFileName, L"*");
                            DeleteFileW((folder + L"\\" + fd.cFileName).c_str());
                        }
                    } while (FindNextFileW(h, &fd));
                    FindClose(h);
                }
                RemoveDirectoryW(folder.c_str());
            };
            removeFiles(removeFiles, root, L"*");
        };
        cleanup(dir);
        CreateDirectoryW(dir.c_str(), nullptr);
        std::wstring settingsPath = dir + L"\\settings.ini";
        std::wstring snippetsPath = dir + L"\\snippets.ini";
        std::wstring rankingPath = dir + L"\\launcher-ranking.tsv";
        std::wstring clipsPath = dir + L"\\clipboard.bin";
        std::wstring notesDir = dir + L"\\notes";
        CreateDirectoryW(notesDir.c_str(), nullptr);
        std::wstring settingsText =
            L"; keep this comment\r\n[General]\r\nhotkey=Ctrl+Shift+Space\r\nclipboardHotkey=Alt+Shift+V\r\n"
            L"clipboardHistory=off\r\n\r\n[Aliases]\r\nvs=Visual Studio Code\r\n\r\n[Favorites]\r\n1=Calculator\r\n\r\n"
            L"[Quicklinks]\r\nSearch=https://example.com/?q={query}\r\n\r\n[Commands]\r\nSay=!cmd.exe /d /c echo {query}\r\n\r\n"
            L"[Hotkeys]\r\nCtrl+Alt+T=Windows Terminal\r\nCtrl+Alt+G=quicklink:Search\r\n";
        assert(writeFileTextAtomic(settingsPath, settingsText, false));
        snippets::Snippet sn1{L"Signature", L"!sig", L"Best,\r\nMe"};
        snippets::Snippet sn2{L"Hi", L"", L"Hello"};
        std::wstring snippetsIni = L"[Signature]\r\nkeyword=!sig\r\n---\r\nBest,\r\nMe\r\n===\r\n\r\n[Hi]\r\n---\r\nHello\r\n===\r\n";
        assert(writeFileTextAtomic(snippetsPath, snippetsIni, false));
        const double now = 1700000000;
        ranking::Table visits;
        visits[L"server:index"] = ranking::Visit{now + 1000, now, {L"term"}};
        assert(ranking::save(visits, rankingPath));
        auto png = testPng(4, 5, "disk-image");
        std::wstring hash = clip::hashBytes(png.data(), png.size());
        clip::History clips;
        clips.dir = dir + L"\\clips";
        clip::Entry te;
        te.kind = clip::Kind::Text;
        te.text = L"clip text";
        te.copiedAt = now + 2;
        te.pinnedAt = now + 3;
        clips.entries.push_back(te);
        clip::Entry ie;
        ie.kind = clip::Kind::Image;
        ie.hash = hash;
        ie.width = 4;
        ie.height = 5;
        ie.bytes = (UINT32)png.size();
        ie.copiedAt = now + 1;
        clips.entries.push_back(ie);
        assert(clip::writeImage(dir + L"\\clips", hash, png));
        assert(clip::save(clips, clipsPath));
        assert(writeFileTextAtomic(notesDir + L"\\Hello.md", L"# Hello\r\nbody", false));

        std::wstring werror;
        Model gathered;
        assert(gatherFromDisk(dir, now, true, gathered, werror));
        assert(gathered.hotkey == L"Ctrl+Shift+Space" && !gathered.clipboardHistory);
        assert(gathered.aliases.size() == 1 && gathered.quicklinks.size() == 1 && gathered.commands.size() == 1);
        assert(gathered.hotkeys.size() == 2 && gathered.snippets.size() == 2 && gathered.notes.size() == 1);
        assert(gathered.clips.entries.size() == 2 && gathered.images[hash] == png);
        assert(gathered.ranking.size() == 1);

        std::wstring backupFile = dir + L"\\out.tinycast";
        ExportSummary exported;
        assert(exportToFile(dir, backupFile, now, exported, werror));
        assert(exported.manifest.count("clipboard") == 2 && exported.manifest.count("snippets") == 2 &&
               exported.manifest.count("notes") == 1 && exported.manifest.count("learning") == 1 &&
               exported.manifest.count("quicklinks") == 1 && exported.manifest.count("customCommands") == 1);
        assert(GetFileAttributesW(backupFile.c_str()) != INVALID_FILE_ATTRIBUTES);

        // Modify the live data before restore: settings/ranking should be replaced, snippets/notes/clips merged.
        std::wstring modifiedSettings = settingsText;
        modifiedSettings.replace(modifiedSettings.find(L"Ctrl+Shift+Space"), 16, L"Ctrl+Alt+Space");
        assert(writeFileTextAtomic(settingsPath, modifiedSettings, false));
        ranking::Table otherVisits;
        otherVisits[L"wrong"] = ranking::Visit{now + 5000, now, {}};
        assert(ranking::save(otherVisits, rankingPath));
        assert(writeFileTextAtomic(snippetsPath, L"[Existing]\r\n---\r\nOld\r\n===\r\n", false));
        DeleteFileW((notesDir + L"\\Hello.md").c_str());
        assert(writeFileTextAtomic(notesDir + L"\\Existing.md", L"existing note", false));
        clip::History existingClips;
        existingClips.dir = dir + L"\\clips";
        clip::Entry ec;
        ec.kind = clip::Kind::Text;
        ec.text = L"existing clip";
        ec.copiedAt = now + 100;
        existingClips.entries.push_back(ec);
        assert(clip::save(existingClips, clipsPath));

        PreparedRestore prepared;
        assert(prepareRestoreFile(backupFile, prepared, werror));
        assert(prepared.manifest.count("clipboard") == 2 && prepared.patch.notes.size() == 1);
        ImportSummary summary;
        std::wstring backupDir;
        assert(applyRestoreDisk(dir, prepared, summary, now, backupDir, werror));
        assert(GetFileAttributesW(backupDir.c_str()) != INVALID_FILE_ATTRIBUTES);
        assert(GetFileAttributesW((backupDir + L"\\settings.ini").c_str()) != INVALID_FILE_ATTRIBUTES);
        assert(GetFileAttributesW((backupDir + L"\\snippets.ini").c_str()) != INVALID_FILE_ATTRIBUTES);
        assert(GetFileAttributesW((backupDir + L"\\notes\\Existing.md").c_str()) != INVALID_FILE_ATTRIBUTES);
        assert(GetFileAttributesW((backupDir + L"\\clips\\" + hash + L".bin").c_str()) != INVALID_FILE_ATTRIBUTES);

        Model restored;
        assert(gatherFromDisk(dir, now, true, restored, werror));
        assert(restored.hotkey == L"Ctrl+Shift+Space" && restored.clipboardHotkey == L"Alt+Shift+V");
        assert(!restored.clipboardHistory);
        assert(restored.aliases.size() == 1 && restored.favorites.size() == 1);
        assert(restored.quicklinks.size() == 1 && restored.commands.size() == 1 && restored.hotkeys.size() == 2);
        assert(restored.snippets.size() == 3 && restored.notes.size() == 2);
        assert(restored.clips.entries.size() == 3);  // existing clip deleted? none existed before; new restored rows added
        assert(restored.images.size() == 1 && restored.images[hash] == png);
        assert(restored.ranking.size() == 1 && restored.ranking.count(L"server:index") == 1);
        std::vector<BYTE> settingsBytes;
        assert(readFileAll(settingsPath, settingsBytes));
        assert(decodeText(settingsBytes).find(L"; keep this comment") != std::wstring::npos);
        wchar_t value[128] = L"";
        GetPrivateProfileStringW(L"General", L"hotkey", L"", value, 128, settingsPath.c_str());
        assert(std::wstring(value) == L"Ctrl+Shift+Space");
        assert(summary.hotkeys == 4 && summary.clipboard == 2 && summary.snippets == 2 && summary.notes == 1 &&
               summary.learning == 1);
        auto summaryText = restoreSummaryText(summary);
        assert(summaryText.find(L"Applied") != std::wstring::npos);
        cleanup(dir);
    }

    printf("backup_test: format tests passed\n");
    return 0;
}
