#undef NDEBUG
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>
#include "../src/dictionary.h"

using namespace dictionary;

namespace {

struct Builder {
    struct EntrySpec {
        std::string key;
        std::vector<uint32_t> senseIds;
    };
    struct SenseSpec {
        uint8_t pos = 0;
        std::string def, examples, synonyms;
    };
    struct ExceptionSpec {
        std::string form;
        std::vector<std::string> lemmas;
    };
    std::vector<EntrySpec> entries;
    std::vector<SenseSpec> senses;
    std::vector<ExceptionSpec> exceptions;

    static void putU16(std::vector<uint8_t>& b, size_t off, uint16_t v) {
        b[off] = (uint8_t)(v & 0xFF);
        b[off + 1] = (uint8_t)(v >> 8);
    }
    static void putU32(std::vector<uint8_t>& b, size_t off, uint32_t v) {
        for (int i = 0; i < 4; ++i) b[off + i] = (uint8_t)((v >> (8 * i)) & 0xFF);
    }

    std::vector<uint8_t> build() const {
        const uint32_t entryCount = (uint32_t)entries.size();
        const uint32_t senseCount = (uint32_t)senses.size();
        const size_t indexOff = kHeaderSize;
        const size_t senseOff = indexOff + entries.size() * kIndexSize;
        const size_t dataStart = senseOff + senses.size() * kSenseSize;
        std::vector<uint8_t> b(dataStart, 0);

        auto append = [&](const std::string& s) -> uint32_t {
            uint32_t off = (uint32_t)b.size();
            b.insert(b.end(), s.begin(), s.end());
            return off;
        };

        for (size_t i = 0; i < entries.size(); ++i) {
            const auto& e = entries[i];
            uint32_t keyOff = append(e.key);
            for (uint32_t id : e.senseIds) {
                uint32_t at = (uint32_t)b.size();
                b.resize(b.size() + 4);
                putU32(b, at, id);
            }
            size_t ie = indexOff + i * kIndexSize;
            putU32(b, ie, keyOff);
            putU16(b, ie + 4, (uint16_t)e.key.size());
            putU16(b, ie + 6, (uint16_t)e.senseIds.size());
        }
        for (size_t i = 0; i < senses.size(); ++i) {
            const auto& s = senses[i];
            assert(s.def.size() <= kMaxFieldLength && s.examples.size() <= kMaxFieldLength &&
                   s.synonyms.size() <= kMaxFieldLength);
            uint32_t defOff = append(s.def);
            append(s.examples);
            append(s.synonyms);
            size_t r = senseOff + i * kSenseSize;
            uint32_t packed = (uint32_t)s.def.size() | ((uint32_t)s.examples.size() << 10) |
                              ((uint32_t)s.synonyms.size() << 20) | ((uint32_t)s.pos << 30);
            putU32(b, r, defOff);
            putU32(b, r + 4, packed);
        }
        uint32_t excOff = 0;
        if (!exceptions.empty()) {
            excOff = (uint32_t)b.size();
            size_t strStart = b.size() + 4 + exceptions.size() * 8;
            std::vector<uint8_t> strings;
            std::vector<std::pair<uint32_t, uint32_t>> records;
            uint32_t cursor = (uint32_t)strStart;
            for (const auto& ex : exceptions) {
                uint32_t formOff = cursor;
                strings.insert(strings.end(), ex.form.begin(), ex.form.end());
                strings.push_back(0);
                cursor += (uint32_t)ex.form.size() + 1;
                std::string joined;
                for (size_t i = 0; i < ex.lemmas.size(); ++i) {
                    if (i) joined += '\n';
                    joined += ex.lemmas[i];
                }
                uint32_t lemmaOff = cursor;
                strings.insert(strings.end(), joined.begin(), joined.end());
                strings.push_back(0);
                cursor += (uint32_t)joined.size() + 1;
                records.push_back({formOff, lemmaOff});
            }
            b.resize(strStart, 0);
            putU32(b, excOff, (uint32_t)exceptions.size());
            for (size_t i = 0; i < records.size(); ++i) {
                putU32(b, excOff + 4 + i * 8, records[i].first);
                putU32(b, excOff + 4 + i * 8 + 4, records[i].second);
            }
            b.insert(b.end(), strings.begin(), strings.end());
        }
        std::memcpy(b.data(), kMagic, 4);
        putU32(b, 4, kVersion);
        putU32(b, 8, entryCount);
        putU32(b, 12, senseCount);
        putU32(b, 16, (uint32_t)indexOff);
        putU32(b, 20, (uint32_t)senseOff);
        putU32(b, 24, (uint32_t)b.size());
        putU32(b, 28, excOff);
        return b;
    }
};

std::vector<uint8_t> tinyDictionary() {
    Builder b;
    b.senses = {
        {0, "a small domesticated carnivorous mammal", "the dog barked all night\nmy dog is old", "dog\ndomestic dog\nCanis familiaris"},
        {1, "go after with the intent to catch", "", "chase\ntrail\ntail"},
        {0, "a domestic animal kept for companionship", "", "pet"},
        {0, "a nocturnal burrowing rodent", "", "dormouse"},
        {1, "give up in the face of defeat", "", "surrender"},
        {2, "having or showing great knowledge", "", "wise"},
    };
    b.entries = {
        {"cat", {2}},
        {"dog", {0, 1}},
        {"dormouse", {3}},
        {"give up", {4}},
        {"wise", {5}},
    };
    return b.build();
}

std::vector<uint8_t> lemmaDictionary() {
    Builder b;
    b.senses = {
        {0, "a small rodent", "", "mouse"},
        {1, "move fast on foot", "", "run"},
        {0, "a small feline", "", "cat"},
        {0, "a container", "", "box"},
        {0, "a large town", "", "city"},
        {1, "move by walking", "", "walk"},
        {1, "create something", "", "make"},
        {2, "having little weight", "", "light"},
    };
    b.entries = {
        {"box", {3}}, {"cat", {2}}, {"city", {4}}, {"light", {7}},
        {"make", {6}}, {"mouse", {0}}, {"run", {1}}, {"running", {1}}, {"walk", {5}},
    };
    b.exceptions = {
        {"mice", {"mouse"}},
        {"ran", {"run"}},
        {"running", {"run"}},
    };
    return b.build();
}

bool hasCandidate(const std::vector<std::wstring>& candidates, const std::wstring& word) {
    return std::find(candidates.begin(), candidates.end(), word) != candidates.end();
}

void testLemmatizer() {
    assert(hasCandidate(suffixLemmas(L"cats"), L"cat"));
    assert(hasCandidate(suffixLemmas(L"boxes"), L"box"));
    assert(hasCandidate(suffixLemmas(L"cities"), L"city"));
    assert(hasCandidate(suffixLemmas(L"tried"), L"try"));
    assert(hasCandidate(suffixLemmas(L"running"), L"run"));
    assert(hasCandidate(suffixLemmas(L"making"), L"make"));
    assert(hasCandidate(suffixLemmas(L"walked"), L"walk"));
    assert(hasCandidate(suffixLemmas(L"stopped"), L"stop"));
    assert(hasCandidate(suffixLemmas(L"wolves"), L"wolf"));
    assert(hasCandidate(suffixLemmas(L"knives"), L"knife"));
    assert(hasCandidate(suffixLemmas(L"nicer"), L"nice"));
    assert(hasCandidate(suffixLemmas(L"bigger"), L"big"));
    assert(suffixLemmas(L"cat").empty());
    assert(suffixLemmas(L"is").empty());

    auto bytes = lemmaDictionary();
    Dictionary d;
    assert(d.openView(bytes.data(), bytes.size()));
    uint32_t entry = 99;
    std::string_view key;
    assert(d.find(L"mouse", entry) && entry == 5);
    assert(d.find(L"running", entry) && entry == 7);
    assert(!d.find(L"mice", entry));
    std::vector<std::wstring> exc;
    assert(d.exceptionLemmas(L"MiCe", exc) && exc.size() == 1 && exc[0] == L"mouse");
    assert(d.resolve(L"mice", entry) && d.key(entry, key) && key == "mouse");
    assert(d.resolve(L"MiCe", entry) && d.key(entry, key) && key == "mouse");
    assert(d.resolve(L"running", entry) && entry == 6 && d.key(entry, key) && key == "run");
    assert(d.resolve(L"ran", entry) && d.key(entry, key) && key == "run");
    assert(d.resolve(L"cats", entry) && entry == 1);
    assert(d.resolve(L"Cats", entry) && entry == 1);
    assert(d.resolve(L"boxes", entry) && entry == 0);
    assert(d.resolve(L"cities", entry) && entry == 2);
    assert(d.resolve(L"walked", entry) && entry == 8);
    assert(d.resolve(L"making", entry) && entry == 4);
    assert(!d.resolve(L"zzz", entry));
    assert(!d.resolve(L"", entry));

    // Verb forms win over an exact noun entry; words like "news" keep their exact entry.
    Builder b;
    b.senses = {{0, "a thing", "", ""}};
    b.entries = {{"make", {0}}, {"making", {0}}, {"news", {0}}, {"run", {0}}, {"running", {0}}};
    auto verbBytes = b.build();
    Dictionary verbs;
    assert(verbs.openView(verbBytes.data(), verbBytes.size()));
    assert(verbs.resolve(L"running", entry) && entry == 3);
    assert(verbs.resolve(L"making", entry) && entry == 0);
    assert(verbs.resolve(L"news", entry) && entry == 2);
}

}  // namespace

int main() {
    auto bytes = tinyDictionary();
    Dictionary d;
    assert(d.openView(bytes.data(), bytes.size()));
    assert(d.valid());
    assert(d.count() == 5);

    // Exact lookups are case-insensitive and return the stored spelling.
    uint32_t entry = 99;
    assert(d.find(L"dog", entry) && entry == 1);
    std::string_view key;
    assert(d.key(entry, key) && key == "dog");
    assert(d.find(L"DoG", entry) && entry == 1);
    assert(d.find(L"give up", entry) && entry == 3);
    assert(d.key(entry, key) && key == "give up");
    assert(!d.find(L"doge", entry));
    assert(!d.find(L"", entry));
    assert(!d.find(L"zzz", entry));

    // Senses decode with part of speech, definition, examples and synonyms.
    assert(d.senseCount(1) == 2);
    Sense s;
    assert(d.senseAt(1, 0, s));
    assert(s.pos == 0);
    assert(s.definition == "a small domesticated carnivorous mammal");
    assert(s.examples == "the dog barked all night\nmy dog is old");
    assert(s.synonyms == "dog\ndomestic dog\nCanis familiaris");
    assert(d.senseAt(1, 1, s));
    assert(s.pos == 1 && s.definition == "go after with the intent to catch" && s.examples.empty());
    assert(!d.senseAt(1, 2, s));
    assert(!d.senseAt(99, 0, s));

    // Formatting helpers.
    assert(std::wstring(posName(0)) == L"noun");
    assert(std::wstring(posName(1)) == L"verb");
    assert(std::wstring(posName(2)) == L"adjective");
    assert(std::wstring(posName(3)) == L"adverb");
    assert(d.senseAt(1, 0, s));
    assert(formatExtras(s) ==
           L"\"the dog barked all night\"; \"my dog is old\"  syn: dog, domestic dog, Canis familiaris");
    assert(formatExtras(s, 1, 2) == L"\"the dog barked all night\"  syn: dog, domestic dog");
    assert(utf8ToWide("caf\xC3\xA9") == L"caf\u00e9");
    assert(wideToUtf8(L"caf\u00e9") == "caf\xC3\xA9");
    assert(formatExtras(Sense{}) == L"");

    // Prefix suggestions are sorted, case-insensitive and limited.
    auto doPrefix = d.suggest(L"do", 10);
    assert(doPrefix.size() == 2);
    assert(d.key(doPrefix[0], key) && key == "dog");
    assert(d.key(doPrefix[1], key) && key == "dormouse");
    assert(d.suggest(L"DO", 1).size() == 1);
    assert(d.suggest(L"gi", 10).size() == 1);
    assert(d.key(d.suggest(L"gi", 10)[0], key) && key == "give up");
    assert(d.suggest(L"zz", 10).empty());
    assert(d.suggest(L"", 10).empty());
    assert(d.suggest(L"do", 0).empty());

    // Corrupt or truncated inputs are rejected or handled without reading out of bounds.
    Dictionary bad;
    assert(!bad.openView(nullptr, 0));
    assert(!bad.openView(bytes.data(), 4));
    auto corrupt = bytes;
    corrupt[0] = 'X';
    assert(!bad.openView(corrupt.data(), corrupt.size()));
    corrupt = bytes;
    corrupt[4] = (uint8_t)(kVersion + 1);  // version
    assert(!bad.openView(corrupt.data(), corrupt.size()));
    corrupt = bytes;
    corrupt.resize(corrupt.size() - 1);  // fileSize mismatch
    assert(!bad.openView(corrupt.data(), corrupt.size()));
    corrupt = bytes;
    corrupt.resize(kHeaderSize + 3);  // truncated index
    assert(!bad.openView(corrupt.data(), corrupt.size()));
    corrupt = bytes;
    corrupt[16] = 0xFF;  // index offset out of range
    corrupt[17] = 0xFF;
    corrupt[18] = 0xFF;
    corrupt[19] = 0xFF;
    assert(!bad.openView(corrupt.data(), corrupt.size()));

    // A corrupt key/sense offset is bounds-checked on access.
    corrupt = bytes;
    // Index entry 0 starts at kHeaderSize; point its key at the end of the file and give it a huge length.
    size_t e0 = kHeaderSize;
    corrupt[e0] = 0xFE;
    corrupt[e0 + 1] = 0xFF;
    corrupt[e0 + 2] = 0xFF;
    corrupt[e0 + 3] = 0xFF;
    corrupt[e0 + 4] = 0xFF;
    corrupt[e0 + 5] = 0xFF;
    assert(bad.openView(corrupt.data(), corrupt.size()));
    assert(!bad.key(0, key));
    assert(!bad.find(L"cat", entry));
    assert(bad.suggest(L"c", 10).empty());

    corrupt = bytes;
    // Corrupt the definition offset of sense record 0.
    uint32_t senseOffField = readU32(bytes.data() + 20);
    size_t r0 = senseOffField;
    corrupt[r0] = 0xFF;
    corrupt[r0 + 1] = 0xFF;
    corrupt[r0 + 2] = 0xFF;
    corrupt[r0 + 3] = 0x7F;
    assert(bad.openView(corrupt.data(), corrupt.size()));
    assert(!bad.senseAt(1, 0, s));

    corrupt = bytes;
    corrupt = [&] {
        auto c = bytes;
        // Point sense 0 of "dog" at a non-existent sense record id.
        size_t entry1 = kHeaderSize + kIndexSize;
        uint32_t keyOff = readU32(c.data() + entry1);
        uint16_t keyLen = readU16(c.data() + entry1 + 4);
        uint32_t sensesOff = keyOff + keyLen;
        c[sensesOff] = 0xEE;
        c[sensesOff + 1] = 0xEE;
        c[sensesOff + 2] = 0xEE;
        c[sensesOff + 3] = 0xEE;
        return c;
    }();
    assert(bad.openView(corrupt.data(), corrupt.size()));
    assert(!bad.senseAt(1, 0, s));

    corrupt = bytes;
    {
        uint32_t off = readU32(corrupt.data() + 20);
        // Max out the packed 10-bit lengths in the first sense record; they run past the end of the file.
        for (int i = 0; i < 4; ++i) corrupt[off + 4 + i] = 0xFF;
    }
    assert(bad.openView(corrupt.data(), corrupt.size()));
    assert(!bad.senseAt(1, 0, s));

    // MappedFile maps a real temp file and unmaps on close.
    wchar_t tmpDir[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, tmpDir);
    assert(n > 0 && n < MAX_PATH);
    std::wstring path = std::wstring(tmpDir) + L"tinycast-dictionary-test.bin";
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    assert(f != INVALID_HANDLE_VALUE);
    DWORD written = 0;
    assert(WriteFile(f, bytes.data(), (DWORD)bytes.size(), &written, nullptr) &&
           written == (DWORD)bytes.size());
    CloseHandle(f);
    {
        MappedFile m;
        assert(!m.isOpen());
        assert(m.open(path));
        assert(m.isOpen());
        assert(m.dict().find(L"dog", entry) && entry == 1);
        m.close();
        assert(!m.isOpen());
        assert(!m.dict().valid());
    }
    {
        MappedFile m;
        assert(!m.open(path + L".missing"));
        assert(!m.isOpen());
    }
    // A corrupt file next to the exe fails to open cleanly.
    f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    assert(f != INVALID_HANDLE_VALUE);
    const char junk[] = "not a dictionary";
    assert(WriteFile(f, junk, sizeof junk, &written, nullptr));
    CloseHandle(f);
    {
        MappedFile m;
        assert(!m.open(path));
        assert(!m.isOpen());
    }
    DeleteFileW(path.c_str());

    testLemmatizer();
    std::puts("dictionary_test: all passed");
}
