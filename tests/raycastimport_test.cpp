#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/raycastimport.h"

using namespace raycastimport;

static std::vector<BYTE> fromHex(const char* text) {
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    std::vector<BYTE> out;
    for (size_t i = 0; text[i] && text[i + 1]; i += 2) out.push_back((BYTE)((nibble(text[i]) << 4) | nibble(text[i + 1])));
    return out;
}

static std::string hexOf(const std::vector<BYTE>& bytes) {
    static const char digits[] = "0123456789abcdef";
    std::string out;
    for (BYTE b : bytes) {
        out += digits[b >> 4];
        out += digits[b & 15];
    }
    return out;
}

// Synthetic header and payload compressed with gzip; no real Raycast export is used.
static const char* kGzippedHeader =
    "1f8b080000000000000aab564a2c28084b2d2acecccf53b25232d233d033d53350d2514acd4b2eaa2c28010b572b65"
    "962959291913004a3a4ac589392520630800a55a1da5e2e48cd4dc44b8d5c6b500c6d2b25e8b000000";

static const char* kGzippedSchema4 =
    "1f8b080000000000000aab564a2c28084b2d2acecccf53b25232d233d033d53350d2514acd4b2eaa2c28010b572b659629"
    "59291913004a3a4ac589392520630800a55a1da5e2e48cd4dc44b8d526b5000144f3118b000000";

static const char* kGzippedPayload =
    "1f8b080000000000020aad936d6fd33010c7bf0adc6bb769bbbd18661b2a0fd2266d02b449488c0ab9c925391a3fccbe8c4655be3bb25b"
    "ba760ca469447ee187bbf3efff776e055e75b90afcfd0e7d206b40c278381e1d0e278720e0b6a57cd190590490abbdd5cd0a8cd2"
    "0812ae50f9bc0601f10424d4cc2ec82cc3a5d2aec1616e75f6e6f664f5b945dff5d08b6de67b1576f20a156a9965dbb89900ebd0"
    "7c21ae3f358a4beb75bc77d60b08869c434e50f7f39b1530719398a802018c4b06096f31b0f8662e11042cb0fb697d01125e06a"
    "aa04fd590994c95aa5568d0ab264ee3e553beb0151990ec5bec05e4566b658af56514cb28e71aca15933541ca1329b3e9ce4e7"
    "6a54ae569a89c0301b86434d1e4f39889d2cbdd6c105b4753120828d59df5c4f8d117e8418e05a886540009736f7f06f42040ab"
    "dc8633cb0bec22f5824c916ca9ade7bce538d7b6a092d0afb17faf40c225b24a0fb2b3376d3879bfa9c79d8b4817aab32d9f9b02"
    "1d9a020d4334a34090e33e7e626347de909b5be58b414d81adef1e95fd58d4ffd6715553f93425477b4a50db1f3470942f92cd7f"
    "8a7810f01cfe77ec9be7bec3e1ab841f7fe8adbd671b77e5ea7eef83614fb846c83d2ac6621abb64321a8d07695c8f46328de178"
    "72f015043832068b7513082046bd4ef7e83c0634bcf981932ad278bd668ded97d5ac9bc46838d24a389e9f2e8fb3f9e95aef8368"
    "d72832aff35af9807cd2723938da4b4ee72f525ff7b3a8f52f1a265b0dbbfca56ac29305a42bf720ac2fc828dffd1be1e0518427"
    "5a485a55983953dd036c4e5abf6f6b163ac33532e599a610c854c3989610677dff0bd2195a10e8050000";

static const char* kExpectedJsonPrefix = "{\"raycast_version\":\"1.104.24\"";

static std::vector<BYTE> buildFixture(const char* headerHex, const BYTE key[32], const char* payloadGzipHex,
                                      const BYTE iv[16]) {
    auto headerGz = fromHex(headerHex);
    auto payloadGz = fromHex(payloadGzipHex);
    std::vector<BYTE> cipher;
    BYTE tag[16];
    assert(aesGcmSeal(key, iv, 16, payloadGz.data(), payloadGz.size(), cipher, tag));
    std::vector<BYTE> file = {'R', 'A', 'Y', 'C', 'F', 'G', '3', '\n'};
    uint32_t len = (uint32_t)headerGz.size();
    for (int i = 0; i < 4; ++i) file.push_back((BYTE)(len >> (i * 8)));
    file.insert(file.end(), headerGz.begin(), headerGz.end());
    file.insert(file.end(), cipher.begin(), cipher.end());
    file.insert(file.end(), tag, tag + 16);
    return file;
}

int main() {
    // RFC 7914 scrypt vectors 1 and 2 (N=16 and N=1024, r=8, p=16).
    {
        std::vector<BYTE> pass, salt;
        auto key = scrypt(pass, salt, 16, 1, 1, 64);
        assert(hexOf(key) ==
               "77d6576238657b203b19ca42c18a0497f16b4844e3074ae8dfdffa3fede21442"
               "fcd0069ded0948f8326a753a0fc81f17e8d3e0fb2e0d3628cf35e20c38d18906");
        std::string pw = "password", sa = "NaCl";
        pass.assign(pw.begin(), pw.end());
        salt.assign(sa.begin(), sa.end());
        key = scrypt(pass, salt, 1024, 8, 16, 64);
        assert(hexOf(key) ==
               "fdbabe1c9d3472007856e7190d01e9fe7c6ad7cbc8237830e77376634b373162"
               "2eaf30d92e22a3886ff109279d9830dac727afb94a83ee6d8360cbdfa2cc0640");
        assert(scrypt(pass, salt, 3, 8, 1, 32).empty());
    }

    // AES-256-GCM known vectors, including the 16-byte nonce CryptoKit accepts.
    {
        BYTE key[32], iv12[12], iv16[16], tag[16];
        for (int i = 0; i < 32; ++i) key[i] = (BYTE)i;
        for (int i = 0; i < 12; ++i) iv12[i] = (BYTE)i;
        for (int i = 0; i < 16; ++i) iv16[i] = (BYTE)i;
        const std::string pt = "synthetic raycast payload example";
        std::vector<BYTE> ct, back;
        assert(aesGcmSeal(key, iv12, 12, (const BYTE*)pt.data(), pt.size(), ct, tag));
        assert(hexOf(ct) == "347bb86fad80b672ee61e5eac88a191ef7f6f7558917301d5c4780fd7c0470de64");
        assert(hexOf(std::vector<BYTE>(tag, tag + 16)) == "586c6149bccc9035a9083be21389212f");
        assert(aesGcmOpen(key, iv12, 12, ct.data(), ct.size(), tag, back));
        assert(std::string(back.begin(), back.end()) == pt);
        assert(aesGcmSeal(key, iv16, 16, (const BYTE*)pt.data(), pt.size(), ct, tag));
        assert(hexOf(ct) == "1415ce0251813e41fedfa9482cc74dc020931bc01ee1bc22201e28adef94bca60d");
        assert(hexOf(std::vector<BYTE>(tag, tag + 16)) == "7e5b159252705fdf0373c72410529357");
        assert(aesGcmOpen(key, iv16, 16, ct.data(), ct.size(), tag, back));
        assert(std::string(back.begin(), back.end()) == pt);
        tag[0] ^= 1;
        assert(!aesGcmOpen(key, iv16, 16, ct.data(), ct.size(), tag, back));
        BYTE zeroKey[32] = {}, zeroIv[12] = {};
        BYTE zeroPt[16] = {};
        assert(aesGcmSeal(zeroKey, zeroIv, 12, zeroPt, 16, ct, tag));
        assert(hexOf(ct) == "cea7403d4d606b6e074ec5d3baf39d18");
        assert(hexOf(std::vector<BYTE>(tag, tag + 16)) == "d0d1c8a799996bf0265b98b5d48ab919");
    }

    // gzip framing and inflate, including the dynamic-Huffman synthetic payload.
    {
        std::vector<BYTE> out;
        auto headerGz = fromHex(kGzippedHeader);
        assert(gunzip(headerGz.data(), headerGz.size(), 1 << 20, out) == GunzipStatus::Ok);
        std::string header(out.begin(), out.end());
        assert(header.find("\"schemaVersion\":3") != std::string::npos);
        auto payloadGz = fromHex(kGzippedPayload);
        assert(gunzip(payloadGz.data(), payloadGz.size(), 512u << 20, out) == GunzipStatus::Ok);
        assert(std::string(out.begin(), out.end()).rfind(kExpectedJsonPrefix, 0) == 0);
        assert(gunzip(payloadGz.data(), payloadGz.size(), 16, out) == GunzipStatus::TooLarge);
        BYTE junk[32] = {};
        assert(gunzip(junk, sizeof junk, 1000, out) == GunzipStatus::NotGzip);
        assert(gunzip(junk, sizeof junk, 1000, out) != GunzipStatus::Ok);
        auto corrupt = payloadGz;
        corrupt[corrupt.size() / 2] ^= 0xff;
        assert(gunzip(corrupt.data(), corrupt.size(), 1000, out) != GunzipStatus::Ok);
    }

    // Container decrypt with the synthetic fixture.
    BYTE salt[16], iv[16];
    memset(salt, 0x22, sizeof salt);
    memset(iv, 0x33, sizeof iv);
    std::vector<BYTE> passBytes = {'1', '2', '3', '4', '5', '6', '7', '8'};
    auto keyVec = scrypt(passBytes, std::vector<BYTE>(salt, salt + 16), 16384, 8, 1, 32);
    assert(keyVec.size() == 32);
    auto file = buildFixture(kGzippedHeader, keyVec.data(), kGzippedPayload, iv);
    assert(isExport(file.data(), file.size()));
    assert(!isExport(file.data(), 7));
    std::vector<BYTE> payload;
    assert(decrypt(file, "12345678", payload) == Error::None);
    std::string payloadText(payload.begin(), payload.end());
    assert(payloadText.rfind(kExpectedJsonPrefix, 0) == 0);
    Json root;
    assert(parseJson(payload.data(), payload.size(), root));
    assert(decrypt(file, "wrong-passphrase", payload) == Error::IncorrectPassphrase);
    auto badTag = file;
    badTag.back() ^= 1;
    assert(decrypt(badTag, "12345678", payload) == Error::IncorrectPassphrase);
    std::vector<BYTE> notRaycast = {'H', 'I'};
    assert(decrypt(notRaycast, "12345678", payload) == Error::NotRaycastFile);
    auto cut = std::vector<BYTE>(file.begin(), file.begin() + 10);
    assert(decrypt(cut, "12345678", payload) == Error::Corrupt);
    auto badLen = file;
    badLen[8] = 0;
    badLen[9] = 0;
    badLen[10] = 0;
    badLen[11] = 0;
    assert(decrypt(badLen, "12345678", payload) == Error::Corrupt);
    auto schema4 = buildFixture(kGzippedSchema4, keyVec.data(), kGzippedPayload, iv);
    assert(decrypt(schema4, "12345678", payload) == Error::Corrupt);

    // JSON reader: escapes, unicode, numbers, invalid input.
    {
        std::string text = R"({"s":"a\n\"b\" \u00e9 \ud83d\ude00","n":-12,"b":true,"z":null,"a":[1,2]})";
        Json j;
        assert(parseJson((const BYTE*)text.data(), text.size(), j));
        assert(j.type == Json::Type::Object);
        const Json* s = j.get("s");
        assert(s && s->type == Json::Type::String);
        assert(s->string == "a\n\"b\" \xc3\xa9 \xf0\x9f\x98\x80");
        long long n = 0;
        assert(j.get("n")->getInt(n) && n == -12);
        assert(j.get("b")->boolean);
        assert(j.get("z")->type == Json::Type::Null);
        assert(j.get("a")->array.size() == 2);
        std::string bad = "{\"a\":1,}";
        assert(!parseJson((const BYTE*)bad.data(), bad.size(), j));
        bad = "{\"a\":1} x";
        assert(!parseJson((const BYTE*)bad.data(), bad.size(), j));
        bad = "\"\\ud800\"";
        assert(!parseJson((const BYTE*)bad.data(), bad.size(), j));
    }

    // Payload mapping: quicklinks, snippets, aliases, favorites, hotkeys, text clipboard.
    Parsed parsed;
    mapPayload(root, 1700000000.0, parsed);
    assert(parsed.quicklinks.size() == 2);
    assert(parsed.quicklinks[0].name == L"Search" && parsed.quicklinks[0].link == L"https://example.com/?q={argument}");
    assert(parsed.quicklinks[1].name == L"Dash" && parsed.quicklinks[1].link == L"dash://{argument}");
    assert(parsed.snippets.size() == 1);
    assert(parsed.snippets[0].name == L"Sig" && parsed.snippets[0].keyword == L"!sig");
    assert(parsed.snippets[0].text == L"Best,\nMe");
    assert(parsed.aliases.size() == 1);
    assert(parsed.aliases[0].name == L"browser" && parsed.aliases[0].target == L"Safari");
    assert(parsed.favorites.size() == 1 && parsed.favorites[0].target == L"Safari");
    assert(parsed.hotkeys.size() == 3);
    bool sawSafari = false, sawClip = false, sawEmoji = false;
    for (auto& h : parsed.hotkeys) {
        if (h.target == L"Safari") {
            sawSafari = true;
            assert(h.chord == L"Alt+Win+S");
        } else if (h.target == L"tinycast:clipboard") {
            sawClip = true;
            assert(h.chord == L"Shift+Win+C");
        } else if (h.target == L"tinycast:emoji") {
            sawEmoji = true;
            assert(h.chord == L"Ctrl+Alt+Space");
        }
    }
    assert(sawSafari && sawClip && sawEmoji);
    assert(parsed.clips.size() == 2);
    assert(parsed.clips[0].text == L"plain text" && parsed.clips[0].pinned);
    assert(std::fabs(parsed.clips[0].createdAt - 978307200.123) < 0.000001);
    assert(parsed.clips[1].text == L"ordinary" && !parsed.clips[1].pinned);
    assert(std::fabs(parsed.clips[1].createdAt - 978393600.0) < 0.000001);
    assert(parsed.skippedClips == 1);

    // Rewritten links and dates, including edge cases.
    assert(rewrittenLink(L"https://x/{query}") == L"https://x/{argument}");
    assert(rewrittenLink(L"https://x/{Query | raw}") == L"https://x/{argument | raw}");
    assert(rewrittenLink(L"https://x/{clipboard}") == L"https://x/{clipboard}");
    assert(rewrittenLink(L"https://x/{broken") == L"https://x/{broken");
    assert(parseIso8601("2001-01-01T00:00:00.123Z").has_value());
    assert(std::fabs(*parseIso8601("2001-01-01T00:00:00.123Z") - 978307200.123) < 0.000001);
    assert(*parseIso8601("2001-01-01T01:00:00+01:00") == 978307200.0);
    assert(!parseIso8601("invalid").has_value());
    assert(!parseIso8601("2001-13-01T00:00:00Z").has_value());
    assert(appNameFromPath(L"/Applications/Google Chrome.app") == L"Google Chrome");
    assert(!appNameFromPath(L"/Applications/.app").has_value());

    // Merging settings.ini: append only, preserve comments and existing entries, skip duplicates.
    std::wstring ini =
        L"; keep this comment\r\n[General]\r\nhotkey=Ctrl+Shift+Space\r\n\r\n[Quicklinks]\r\nSearch=old-link\r\n"
        L"Existing=https://existing.example/\r\n\r\n[Aliases]\r\nbrowser=OldApp\r\n\r\n[Favorites]\r\n1=Safari\r\n\r\n"
        L"[Hotkeys]\r\nCtrl+Alt+T=Notepad\r\n";
    Summary summary;
    parsed.quicklinks = {{L"Existing", L"https://new.example/"}, {L"New Link", L"https://new.example/"}};
    parsed.aliases = {{L"Browser", L"Other"}, {L"newalias", L"NewApp"}};
    parsed.favorites = {{L"Safari"}, {L"Notes"}};
    parsed.hotkeys = {{L"Ctrl+Alt+T", L"Safari"},
                      {L"Ctrl+Alt+T", L"NewApp"},
                      {L"Ctrl+Alt+J", L"Notepad"},
                      {L"Ctrl+Alt+K", L"NewApp"}};
    std::wstring merged = mergeSettings(ini, parsed, summary);
    assert(summary.settingsChanged);
    assert(summary.quicklinks.imported == 1 && summary.quicklinks.skipped == 1);
    assert(summary.aliases.imported == 1 && summary.aliases.skipped == 1);
    assert(summary.favorites.imported == 1 && summary.favorites.skipped == 1);
    assert(summary.hotkeys.imported == 1 && summary.hotkeys.skipped == 3);
    assert(merged.find(L"; keep this comment") != std::wstring::npos);
    assert(merged.find(L"hotkey=Ctrl+Shift+Space") != std::wstring::npos);
    auto ql = userlists::parse([&] {
        size_t s = 0, e = 0;
        return detail::findSection(merged, L"Quicklinks", s, e) ? merged.substr(s, e - s) : std::wstring();
    }());
    assert(ql.size() == 3);
    assert(ql[0].first == L"Search" && ql[0].second == L"old-link");
    assert(ql[2].first == L"New Link" && ql[2].second == L"https://new.example/");
    auto aliases = userlists::parseAliases([&] {
        size_t s = 0, e = 0;
        return detail::findSection(merged, L"Aliases", s, e) ? merged.substr(s, e - s) : std::wstring();
    }());
    assert(aliases.size() == 2 && aliases[1].name == L"newalias" && aliases[1].target == L"NewApp");
    auto favs = userlists::parseFavorites([&] {
        size_t s = 0, e = 0;
        return detail::findSection(merged, L"Favorites", s, e) ? merged.substr(s, e - s) : std::wstring();
    }());
    assert(favs.size() == 2 && favs[1] == L"Notes");
    auto hk = detail::sectionEntries(merged, L"Hotkeys");
    assert(hk.size() == 2 && hk[1].first == L"Ctrl+Alt+K" && hk[1].second == L"NewApp");
    // Sections absent from the file are appended.
    Summary freshSummary;
    Parsed fresh;
    fresh.quicklinks.push_back({L"Q", L"https://q/"});
    std::wstring freshText = mergeSettings(L"[General]\r\nhotkey=Alt+Space", fresh, freshSummary);
    assert(freshText.find(L"\r\n[Quicklinks]\r\nQ=https://q/") != std::wstring::npos);
    assert(freshSummary.settingsChanged);

    // Merging snippets.ini: dedupe by (name, text), preserve bodies including newlines.
    Summary summary2;
    std::wstring snippetsExisting = L"[Existing]\nkeyword=!e\n---\nOld body\n===\n";
    Parsed sp;
    sp.snippets.push_back({L"Existing", L"", L"Old body"});
    sp.snippets.push_back({L"New", L" !n ", L"Line 1\nLine 2"});
    sp.snippets.push_back({L"Trailing", L"", L"Ends with newline\n"});
    sp.snippets.push_back({L"Bad", L"", L"a\n===\nb"});
    sp.snippets.push_back({L"Other", L"!n", L"Line 1\nLine 2"});
    summary2.snippets.skipped = 0;
    std::wstring snippetsMerged = mergeSnippets(snippetsExisting, sp, summary2);
    assert(summary2.snippetsChanged);
    assert(summary2.snippets.imported == 3 && summary2.snippets.skipped == 2);
    auto parsedBack = snippets::parse(snippetsMerged);
    assert(parsedBack.size() == 4);
    assert(parsedBack[0].name == L"Existing" && parsedBack[0].text == L"Old body");
    assert(parsedBack[1].name == L"New" && parsedBack[1].keyword == L"!n" && parsedBack[1].text == L"Line 1\nLine 2");
    assert(parsedBack[2].name == L"Trailing" && parsedBack[2].text == L"Ends with newline\n");
    assert(parsedBack[3].name == L"Other" && parsedBack[3].text == L"Line 1\nLine 2");
    // Merging the same snippets again only skips.
    Summary summary3;
    Parsed again;
    again.snippets = sp.snippets;
    std::wstring noChange = mergeSnippets(snippetsMerged, again, summary3);
    assert(!summary3.snippetsChanged && noChange == snippetsMerged);
    assert(summary3.snippets.imported == 0 && summary3.snippets.skipped == 5);
    // Combined summary counts snippets once when both merges share it.
    Summary combined;
    mergeSettings(L"", Parsed{}, combined);
    mergeSnippets(snippetsExisting, sp, combined);
    assert(combined.snippets.imported == 3 && combined.snippets.skipped == 2);

    // Clipboard merge into clip::History: skip duplicates, preserve pin/date, cap overlong text.
    clip::History history;
    assert(history.add(L"plain text", 1.0));
    Summary clipSummary;
    Parsed cp;
    cp.clips.push_back({L"plain text", 10.0, false});
    cp.clips.push_back({L"imported pinned", 978307200.123, true});
    cp.clips.push_back({L"imported plain", 978393600.0, false});
    cp.clips.push_back({std::wstring(clip::kMaxChars + 1, L'x'), 5.0, false});
    cp.skippedClips = 1;
    mergeClipboard(history, cp, 1700000000.0, clipSummary);
    assert(clipSummary.clipboardChanged);
    assert(clipSummary.clipboard.imported == 2 && clipSummary.clipboard.skipped == 3);
    assert(history.entries.size() == 3);
    bool foundPinned = false, foundPlain = false;
    for (auto& e : history.entries) {
        if (e.text == L"imported pinned") {
            foundPinned = true;
            assert(e.isPinned() && std::fabs(e.pinnedAt - 978307200.123) < 0.000001);
            assert(std::fabs(e.copiedAt - 978307200.123) < 0.000001);
        }
        if (e.text == L"imported plain") {
            foundPlain = true;
            assert(!e.isPinned() && std::fabs(e.copiedAt - 978393600.0) < 0.000001);
        }
    }
    assert(foundPinned && foundPlain);
    Summary clipSummary2;
    Parsed cp2;
    cp2.clips.push_back({L"plain text", 2.0, false});
    mergeClipboard(history, cp2, 1700000000.0, clipSummary2);
    assert(!clipSummary2.clipboardChanged && clipSummary2.clipboard.skipped == 1);

    std::puts("raycastimport_test: all passed");
    return 0;
}
