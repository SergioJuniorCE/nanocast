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

static std::vector<uint8_t> hexBytes(const char* hex) {
    std::vector<uint8_t> out;
    for (size_t i = 0; hex[i] && hex[i + 1]; i += 2) {
        auto nib = [](char c) { return (c >= '0' && c <= '9') ? c - '0' : (c | 32) - 'a' + 10; };
        out.push_back((uint8_t)(nib(hex[i]) << 4 | nib(hex[i + 1])));
    }
    return out;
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

    printf("backup_test: format tests passed\n");
    return 0;
}
