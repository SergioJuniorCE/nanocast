// WordNet dictionary file reader: compact sorted index, memory-mapped on demand.
// AGPL-3.0, as Tinycast. Dictionary data is WordNet 3.1 (Princeton license, see res/WORDNET-LICENSE.txt).
// Format matches res/make-dictionary.ps1: 32-byte header, sorted 12-byte index entries, 16-byte sense
// records (three offsets plus packed lengths and part of speech) and UTF-8 string blobs. All reads are
// bounds-checked so a corrupt file cannot crash the app.
#pragma once
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace dictionary {

inline constexpr char kMagic[4] = {'T', 'C', 'D', 'B'};
inline constexpr uint32_t kVersion = 1;
inline constexpr size_t kHeaderSize = 32;
inline constexpr size_t kIndexSize = 12;
inline constexpr size_t kSenseSize = 16;
inline constexpr uint32_t kMaxFieldLength = 1023;  // 10-bit lengths in the packed sense word

inline uint16_t readU16(const uint8_t* p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

inline uint32_t readU32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

inline wchar_t foldChar(wchar_t c) {
    return c >= L'A' && c <= L'Z' ? (wchar_t)(c - L'A' + L'a') : c;
}

struct Sense {
    uint8_t pos = 0;                 // 0 noun, 1 verb, 2 adjective, 3 adverb
    std::string_view definition;     // UTF-8
    std::string_view examples;       // newline-separated UTF-8, may be empty
    std::string_view synonyms;       // newline-separated UTF-8, may be empty
};

class Dictionary {
public:
    bool openView(const uint8_t* data, size_t size) {
        reset();
        if (!data || size < kHeaderSize || std::memcmp(data, kMagic, sizeof kMagic) != 0) return false;
        if (readU32(data + 4) != kVersion) return false;
        uint32_t entries = readU32(data + 8), senses = readU32(data + 12);
        uint32_t indexOff = readU32(data + 16), senseOff = readU32(data + 20), fileSize = readU32(data + 24);
        if (fileSize != size) return false;
        if (indexOff < kHeaderSize || indexOff > size) return false;
        if (entries > (size - indexOff) / kIndexSize) return false;
        if (senses > 0) {
            if (senseOff < kHeaderSize || senseOff > size) return false;
            if (senses > (size - senseOff) / kSenseSize) return false;
        }
        data_ = data;
        size_ = size;
        entryCount_ = entries;
        senseCount_ = senses;
        indexOffset_ = indexOff;
        senseOffset_ = senseOff;
        return true;
    }

    void reset() {
        data_ = nullptr;
        size_ = 0;
        entryCount_ = senseCount_ = indexOffset_ = senseOffset_ = 0;
    }

    bool valid() const { return data_ != nullptr; }
    uint32_t count() const { return entryCount_; }

    // The stored spelling, original case (UTF-8 view into the file).
    bool key(uint32_t entry, std::string_view& out) const {
        uint32_t keyOff, sensesOff;
        uint16_t keyLen, senseCount;
        if (!readIndex(entry, keyOff, keyLen, sensesOff, senseCount)) return false;
        return slice(keyOff, keyLen, out);
    }

    uint32_t senseCount(uint32_t entry) const {
        uint32_t keyOff, sensesOff;
        uint16_t keyLen, senseCount;
        return readIndex(entry, keyOff, keyLen, sensesOff, senseCount) ? senseCount : 0;
    }

    bool senseAt(uint32_t entry, uint32_t senseIndex, Sense& out) const {
        if (!data_) return false;
        uint32_t keyOff, sensesOff;
        uint16_t keyLen, senseCount;
        if (!readIndex(entry, keyOff, keyLen, sensesOff, senseCount) || senseIndex >= senseCount) return false;
        uint64_t idOff = (uint64_t)sensesOff + (uint64_t)senseIndex * 4;
        if (idOff > size_ || size_ - idOff < 4) return false;
        uint32_t record = readU32(data_ + idOff);
        if (record >= senseCount_) return false;
        uint64_t recOff = (uint64_t)senseOffset_ + (uint64_t)record * kSenseSize;
        if (recOff > size_ || size_ - recOff < kSenseSize) return false;
        const uint8_t* r = data_ + recOff;
        uint32_t defOff = readU32(r), exOff = readU32(r + 4), synOff = readU32(r + 8);
        uint32_t packed = readU32(r + 12);
        uint16_t defLen = (uint16_t)(packed & 0x3FF), exLen = (uint16_t)((packed >> 10) & 0x3FF),
                 synLen = (uint16_t)((packed >> 20) & 0x3FF);
        uint8_t pos = (uint8_t)(packed >> 30);
        if (pos > 3) return false;
        if (!slice(defOff, defLen, out.definition)) return false;
        if (!slice(exOff, exLen, out.examples)) return false;
        if (!slice(synOff, synLen, out.synonyms)) return false;
        out.pos = pos;
        return true;
    }

    // Case-insensitive exact match, returning the entry whose folded key equals the folded query.
    bool find(const std::wstring& query, uint32_t& entryOut) const {
        if (!data_ || query.empty()) return false;
        uint32_t lo = 0, hi = entryCount_;
        while (lo < hi) {
            uint32_t mid = lo + (hi - lo) / 2;
            int c = compareToQuery(mid, query);
            if (c < 0) lo = mid + 1;
            else hi = mid;
        }
        if (lo < entryCount_ && compareToQuery(lo, query) == 0) {
            entryOut = lo;
            return true;
        }
        return false;
    }

    // Entries whose folded key starts with the folded prefix, in sorted order.
    std::vector<uint32_t> suggest(const std::wstring& prefix, size_t limit) const {
        std::vector<uint32_t> out;
        if (!data_ || prefix.empty() || limit == 0) return out;
        uint32_t lo = 0, hi = entryCount_;
        while (lo < hi) {
            uint32_t mid = lo + (hi - lo) / 2;
            if (compareToQuery(mid, prefix) < 0) lo = mid + 1;
            else hi = mid;
        }
        for (uint32_t i = lo; i < entryCount_ && out.size() < limit; ++i) {
            if (!startsWith(i, prefix)) break;
            out.push_back(i);
        }
        return out;
    }

private:
    bool readIndex(uint32_t entry, uint32_t& keyOff, uint16_t& keyLen, uint32_t& sensesOff,
                   uint16_t& senseCount) const {
        if (!data_ || entry >= entryCount_) return false;
        uint64_t off = (uint64_t)indexOffset_ + (uint64_t)entry * kIndexSize;
        if (off > size_ || size_ - off < kIndexSize) return false;
        const uint8_t* e = data_ + off;
        keyOff = readU32(e);
        sensesOff = readU32(e + 4);
        keyLen = readU16(e + 8);
        senseCount = readU16(e + 10);
        return true;
    }

    bool slice(uint32_t off, uint32_t len, std::string_view& out) const {
        if (!data_ || off > size_ || len > size_ - off) return false;
        out = std::string_view((const char*)data_ + off, len);
        return true;
    }

    int compareToQuery(uint32_t entry, const std::wstring& query) const {
        uint32_t keyOff, sensesOff;
        uint16_t keyLen, senseCount;
        if (!readIndex(entry, keyOff, keyLen, sensesOff, senseCount)) return -1;
        std::string_view k;
        if (!slice(keyOff, keyLen, k)) return -1;
        size_t n = (std::min)(k.size(), query.size());
        for (size_t i = 0; i < n; ++i) {
            wchar_t a = foldChar((wchar_t)(unsigned char)k[i]), b = foldChar(query[i]);
            if (a != b) return a < b ? -1 : 1;
        }
        if (k.size() != query.size()) return k.size() < query.size() ? -1 : 1;
        return 0;
    }

    bool startsWith(uint32_t entry, const std::wstring& prefix) const {
        uint32_t keyOff, sensesOff;
        uint16_t keyLen, senseCount;
        if (!readIndex(entry, keyOff, keyLen, sensesOff, senseCount)) return false;
        std::string_view k;
        if (!slice(keyOff, keyLen, k)) return false;
        if (k.size() < prefix.size()) return false;
        for (size_t i = 0; i < prefix.size(); ++i)
            if (foldChar((wchar_t)(unsigned char)k[i]) != foldChar(prefix[i])) return false;
        return true;
    }

    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    uint32_t entryCount_ = 0, senseCount_ = 0, indexOffset_ = 0, senseOffset_ = 0;
};

inline std::wstring utf8ToWide(std::string_view s) {
    std::wstring out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        uint8_t b = (uint8_t)s[i++];
        uint32_t cp = 0;
        if (b < 0x80) {
            out += (wchar_t)b;
            continue;
        }
        if ((b & 0xE0) == 0xC0 && i < s.size()) {
            cp = ((uint32_t)(b & 0x1F) << 6) | ((uint8_t)s[i++] & 0x3F);
        } else if ((b & 0xF0) == 0xE0 && i + 1 < s.size()) {
            cp = ((uint32_t)(b & 0x0F) << 12) | (((uint32_t)(uint8_t)s[i] & 0x3F) << 6) |
                 ((uint32_t)(uint8_t)s[i + 1] & 0x3F);
            i += 2;
        } else if ((b & 0xF8) == 0xF0 && i + 2 < s.size()) {
            cp = ((uint32_t)(b & 0x07) << 18) | (((uint32_t)(uint8_t)s[i] & 0x3F) << 12) |
                 (((uint32_t)(uint8_t)s[i + 1] & 0x3F) << 6) | ((uint32_t)(uint8_t)s[i + 2] & 0x3F);
            i += 3;
        } else {
            out += L'?';
            continue;
        }
        if (cp <= 0xFFFF) {
            out += (wchar_t)cp;
        } else {
            cp -= 0x10000;
            out += (wchar_t)(0xD800 + (cp >> 10));
            out += (wchar_t)(0xDC00 + (cp & 0x3FF));
        }
    }
    return out;
}

inline const wchar_t* posName(uint8_t pos) {
    switch (pos) {
    case 0: return L"noun";
    case 1: return L"verb";
    case 2: return L"adjective";
    default: return L"adverb";
    }
}

inline void appendLines(std::wstring& out, std::string_view blob, size_t maxCount, const wchar_t* prefix,
                        const wchar_t* separator) {
    size_t count = 0;
    for (size_t start = 0; start < blob.size() && count < maxCount;) {
        size_t nl = blob.find('\n', start);
        size_t end = nl == std::string_view::npos ? blob.size() : nl;
        if (end > start) {
            if (count == 0) out += prefix;
            else out += separator;
            out += utf8ToWide(blob.substr(start, end - start));
            ++count;
        }
        start = nl == std::string_view::npos ? blob.size() : nl + 1;
    }
}

// A short second line for a sense row: a couple of examples, then a few synonyms.
inline std::wstring formatExtras(const Sense& s, size_t maxExamples = 2, size_t maxSynonyms = 4) {
    std::wstring out;
    size_t count = 0;
    for (size_t start = 0; start < s.examples.size() && count < maxExamples;) {
        size_t nl = s.examples.find('\n', start);
        size_t end = nl == std::string_view::npos ? s.examples.size() : nl;
        if (end > start) {
            if (!out.empty()) out += L"; ";
            out += L"\"";
            out += utf8ToWide(s.examples.substr(start, end - start));
            out += L"\"";
            ++count;
        }
        start = nl == std::string_view::npos ? s.examples.size() : nl + 1;
    }
    std::wstring syn;
    appendLines(syn, s.synonyms, maxSynonyms, L"syn: ", L", ");
    if (!syn.empty()) {
        if (!out.empty()) out += L"  ";
        out += syn;
    }
    return out;
}

// UTF-8 encoding of a wide string, for building test files and lookups.
inline std::string wideToUtf8(const std::wstring& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        uint32_t cp = (uint32_t)s[i];
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < s.size()) {
            uint32_t lo = (uint32_t)s[i + 1];
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                ++i;
            }
        }
        if (cp < 0x80) {
            out += (char)cp;
        } else if (cp < 0x800) {
            out += (char)(0xC0 | (cp >> 6));
            out += (char)(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += (char)(0xE0 | (cp >> 12));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        } else {
            out += (char)(0xF0 | (cp >> 18));
            out += (char)(0x80 | ((cp >> 12) & 0x3F));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        }
    }
    return out;
}

// Maps dictionary.bin read-only while the dictionary screen is open; unmaps on close.
class MappedFile {
public:
    MappedFile() = default;
    ~MappedFile() { close(); }
    MappedFile(const MappedFile&) = delete;
    MappedFile& operator=(const MappedFile&) = delete;

    bool open(const std::wstring& path) {
        close();
        HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_RANDOM_ACCESS, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > 0xFFFFFFFFLL) {
            CloseHandle(file);
            return false;
        }
        HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        if (!mapping) {
            CloseHandle(file);
            return false;
        }
        void* view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
        if (!view) {
            CloseHandle(mapping);
            CloseHandle(file);
            return false;
        }
        file_ = file;
        mapping_ = mapping;
        view_ = view;
        if (!dict_.openView((const uint8_t*)view, (size_t)size.QuadPart)) {
            close();
            return false;
        }
        return true;
    }

    void close() {
        if (view_) {
            UnmapViewOfFile(view_);
            view_ = nullptr;
        }
        if (mapping_) {
            CloseHandle(mapping_);
            mapping_ = nullptr;
        }
        if (file_ != INVALID_HANDLE_VALUE) {
            CloseHandle(file_);
            file_ = INVALID_HANDLE_VALUE;
        }
        dict_.reset();
    }

    bool isOpen() const { return view_ != nullptr; }
    const Dictionary& dict() const { return dict_; }

private:
    HANDLE file_ = INVALID_HANDLE_VALUE;
    HANDLE mapping_ = nullptr;
    void* view_ = nullptr;
    Dictionary dict_;
};

}  // namespace dictionary
