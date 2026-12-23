// Clipboard history: the store and search behind Tinycast's Features/Clipboard, with text, files, images and
// pins. AGPL-3.0, as Tinycast. No UI; capture and paste live in main.cpp.
// shortcut: a substring search over the in-memory list rather than upstream's SQLite FTS, and image capture
// has no OCR; port ClipboardStore.swift when history outgrows a list.
#pragma once
#include <windows.h>
#include <bcrypt.h>
#include <dpapi.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#pragma comment(lib, "crypt32")
#pragma comment(lib, "bcrypt")

namespace clip {

// Bounds memory: at most 200 unpinned entries, 100 paths per file entry and 50 image files. Long text and
// image bytes live encrypted in clips/<hash>.bin; text keeps only its first kPreviewChars characters resident.
constexpr size_t kMaxEntries = 200, kMaxChars = 32768, kMaxFiles = 100, kPreviewChars = 256;
constexpr size_t kMaxImageBytes = 20u << 20, kMaxImages = 50;
constexpr size_t kMaxStoredEntries = kMaxEntries * 4;

enum class Kind : UINT8 { Text = 0, Image = 1, Files = 2 };

inline std::wstring textHash(const std::wstring& text);
inline bool writeTextBlob(const std::wstring& dir, const std::wstring& hash, const std::wstring& text);
inline bool readTextBlob(const std::wstring& dir, const std::wstring& hash, UINT32 length, std::wstring& out);

struct Entry {
    Kind kind = Kind::Text;
    std::wstring text;                // Text: full text when short; first kPreviewChars chars when onDisk
    std::vector<std::wstring> paths;  // Files: CF_HDROP paths
    std::wstring hash;                // Image / onDisk text: key of the encrypted blob in clips/
    int width = 0, height = 0;        // Image dimensions
    UINT32 bytes = 0;                 // Image: PNG size on disk
    UINT32 length = 0;                // Text: full length in UTF-16 code units (0 for hand-built entries)
    bool onDisk = false;              // Text: full text is in clips/<hash>.bin
    double copiedAt = 0;              // seconds since the Unix epoch
    double pinnedAt = 0;              // 0 when not pinned; pins sort first and outlive pruning and Clear

    bool isPinned() const { return pinnedAt != 0; }
};

inline size_t entryLength(const Entry& e) { return e.length ? e.length : e.text.size(); }

inline bool safeName(const std::wstring& name) {
    if (name.empty() || name.size() > 128) return false;
    for (wchar_t c : name)
        if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || c == L'_' ||
              c == L'-'))
            return false;
    return true;
}

// Blob file name shared by image PNGs and long text.
inline std::wstring imagePath(const std::wstring& dir, const std::wstring& hash) {
    return dir + L"\\" + hash + L".bin";
}

inline bool samePaths(const std::vector<std::wstring>& a, const std::vector<std::wstring>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (_wcsicmp(a[i].c_str(), b[i].c_str()) != 0) return false;
    return true;
}

struct History {
    std::vector<Entry> entries;  // storage order: newest first for unpinned; pinned entries keep their place
    std::wstring dir;            // clips/ directory; empty keeps blob operations in memory only

    size_t unpinnedCount() const {
        size_t n = 0;
        for (auto& e : entries)
            if (!e.isPinned()) ++n;
        return n;
    }
    bool hasUnpinned() const { return unpinnedCount() != 0; }

    void removeBlob(const std::wstring& hash) {
        if (!dir.empty()) DeleteFileW(imagePath(dir, hash).c_str());
    }

    void eraseAt(size_t i) {
        if (entries[i].kind == Kind::Image || (entries[i].kind == Kind::Text && entries[i].onDisk))
            removeBlob(entries[i].hash);
        entries.erase(entries.begin() + i);
    }

    int findText(const std::wstring& text) const {
        std::wstring hash = textHash(text);
        for (size_t i = 0; i < entries.size(); ++i) {
            const Entry& e = entries[i];
            if (e.kind != Kind::Text) continue;
            std::wstring eh = e.hash;
            if (eh.empty() && !e.onDisk) eh = textHash(e.text);
            if (eh == hash && entryLength(e) == text.size()) return (int)i;
        }
        return -1;
    }

    bool loadText(const Entry& e, std::wstring& out) const {
        if (e.kind != Kind::Text) return false;
        if (!e.onDisk) {
            out = e.text;
            return true;
        }
        return readTextBlob(dir, e.hash, e.length, out);
    }

    // Moves a long inline text to its encrypted blob (when dir is set) and shrinks text to the preview.
    bool externalizeText(Entry& e) {
        if (e.kind != Kind::Text || e.onDisk) return true;
        if (e.length == 0) e.length = (UINT32)e.text.size();
        if (e.hash.empty()) e.hash = textHash(e.text);
        if (e.text.size() <= kPreviewChars || dir.empty()) return true;
        if (!writeTextBlob(dir, e.hash, e.text)) return false;
        std::wstring full = std::move(e.text);
        std::wstring previewText(full.data(), kPreviewChars);
        e.text.swap(previewText);
        e.onDisk = true;
        return true;
    }

    // Pinned entries are never evicted by the 200-entry cap.
    void trim() {
        while (unpinnedCount() > kMaxEntries)
            for (size_t i = entries.size(); i-- > 0;)
                if (!entries[i].isPinned()) {
                    eraseAt(i);
                    break;
                }
    }

    // False when the text is not worth keeping: blank, or too long to hold.
    bool add(const std::wstring& text, double now) {
        if (text.size() > kMaxChars || text.find_first_not_of(L" \t\r\n") == std::wstring::npos) return false;
        int existing = findText(text);
        if (existing >= 0) return promote((size_t)existing, now), true;
        Entry e;
        e.kind = Kind::Text;
        e.text = text;
        e.hash = textHash(text);
        e.length = (UINT32)text.size();
        e.copiedAt = now;
        if (!externalizeText(e)) return false;
        entries.insert(entries.begin(), std::move(e));
        trim();
        return true;
    }

    bool addFiles(const std::vector<std::wstring>& paths, double now) {
        if (paths.empty() || paths.size() > kMaxFiles) return false;
        size_t total = 0;
        for (auto& p : paths) {
            if (p.empty()) return false;
            total += p.size();
            if (total > kMaxChars) return false;
        }
        for (size_t i = 0; i < entries.size(); ++i)
            if (entries[i].kind == Kind::Files && samePaths(entries[i].paths, paths)) return promote(i, now), true;
        Entry e;
        e.kind = Kind::Files;
        e.paths = paths;
        e.copiedAt = now;
        entries.insert(entries.begin(), std::move(e));
        trim();
        return true;
    }

    bool addImage(const std::wstring& hash, int width, int height, UINT32 bytes, double now) {
        if (!safeName(hash) || width <= 0 || height <= 0 || bytes == 0 || bytes > kMaxImageBytes) return false;
        for (size_t i = 0; i < entries.size(); ++i)
            if (entries[i].kind == Kind::Image && entries[i].hash == hash) return promote(i, now), true;
        size_t images = 0;
        for (auto& e : entries)
            if (e.kind == Kind::Image) ++images;
        if (images >= kMaxImages) {
            int victim = -1;
            for (size_t i = entries.size(); i-- > 0;)
                if (entries[i].kind == Kind::Image && !entries[i].isPinned()) {
                    victim = (int)i;
                    break;
                }
            if (victim < 0) return false;
            eraseAt((size_t)victim);
        }
        Entry e;
        e.kind = Kind::Image;
        e.hash = hash;
        e.width = width;
        e.height = height;
        e.bytes = bytes;
        e.copiedAt = now;
        entries.insert(entries.begin(), std::move(e));
        trim();
        return true;
    }

    void promote(size_t i, double now) {
        if (i >= entries.size() || entries[i].isPinned()) return;
        Entry e = std::move(entries[i]);
        e.copiedAt = now;
        entries.erase(entries.begin() + i);
        entries.insert(entries.begin(), std::move(e));
    }

    void togglePin(size_t i, double now) {
        if (i >= entries.size()) return;
        entries[i].pinnedAt = entries[i].isPinned() ? 0.0 : now;
    }

    void remove(size_t i) {
        if (i >= entries.size()) return;
        eraseAt(i);
    }

    // Clear history: pinned entries survive, as upstream's clearAll keeps them.
    void clear() {
        std::vector<Entry> kept;
        for (auto& e : entries) {
            if (e.isPinned()) {
                kept.push_back(std::move(e));
            } else if (e.kind == Kind::Image || (e.kind == Kind::Text && e.onDisk)) {
                removeBlob(e.hash);
            }
        }
        entries = std::move(kept);
    }
};

// SHA-256 as lowercase hex, used as the content key for identical-image dedupe and blob file names.
inline std::wstring hashBytes(const void* data, size_t size) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    BYTE digest[32] = {};
    DWORD got = 0;
    bool ok = SUCCEEDED(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0)) &&
              SUCCEEDED(BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, (PUCHAR)&got, sizeof got, &got, 0)) &&
              got == sizeof digest && SUCCEEDED(BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0));
    if (ok) {
        const BYTE* p = (const BYTE*)data;
        size_t left = size;
        while (ok && left) {
            ULONG chunk = (ULONG)(left > 0x40000000 ? 0x40000000 : left);
            ok = SUCCEEDED(BCryptHashData(hash, const_cast<PUCHAR>(p), chunk, 0));
            p += chunk;
            left -= chunk;
        }
        ok = ok && SUCCEEDED(BCryptFinishHash(hash, digest, sizeof digest, 0));
    }
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    if (!ok) return {};
    static const wchar_t* hex = L"0123456789abcdef";
    std::wstring out;
    out.reserve(64);
    for (BYTE b : digest) {
        out += hex[b >> 4];
        out += hex[b & 15];
    }
    return out;
}

inline std::wstring textHash(const std::wstring& text) {
    return hashBytes(text.data(), text.size() * sizeof(wchar_t));
}

inline bool protectData(const std::vector<BYTE>& plain, std::vector<BYTE>& out) {
    if (plain.size() > MAXDWORD) return false;
    DATA_BLOB in{(DWORD)plain.size(), const_cast<BYTE*>(plain.data())}, blob{};
    if (!CryptProtectData(&in, L"NanoCast clipboard", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &blob))
        return false;
    out.assign(blob.pbData, blob.pbData + blob.cbData);
    LocalFree(blob.pbData);
    return true;
}

inline bool unprotectData(const BYTE* data, size_t size, std::vector<BYTE>& out) {
    if (!data || !size || size > MAXDWORD) return false;
    DATA_BLOB in{(DWORD)size, const_cast<BYTE*>(data)}, blob{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &blob)) return false;
    out.assign(blob.pbData, blob.pbData + blob.cbData);
    SecureZeroMemory(blob.pbData, blob.cbData);
    LocalFree(blob.pbData);
    return true;
}

inline bool writeBytesAtomic(const std::wstring& path, const void* data, size_t size) {
    if (size > MAXDWORD) return false;
    std::wstring tmp = path + L".tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD written = 0;
    bool ok = f != INVALID_HANDLE_VALUE &&
              (size == 0 || (WriteFile(f, data, (DWORD)size, &written, nullptr) && written == size));
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

inline bool readFileBytes(const std::wstring& path, size_t maxSize, std::vector<BYTE>& out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size;
    bool ok = GetFileSizeEx(f, &size) && size.QuadPart >= 0 && (unsigned long long)size.QuadPart <= maxSize;
    DWORD read = 0;
    if (ok) {
        out.resize((size_t)size.QuadPart);
        ok = out.empty() || (ReadFile(f, out.data(), (DWORD)out.size(), &read, nullptr) && read == out.size());
    }
    CloseHandle(f);
    if (!ok) out.clear();
    return ok;
}

// Each entry as its time, pin, kind and payload. "TCB3" adds long-text blob metadata; "TCB2" and the legacy
// text-only layout still load.
inline std::vector<BYTE> serialize(const History& h) {
    std::vector<BYTE> out;
    auto put = [&](const void* p, size_t n) { out.insert(out.end(), (const BYTE*)p, (const BYTE*)p + n); };
    static const BYTE magic[4] = {'T', 'C', 'B', '3'};
    put(magic, sizeof magic);
    for (auto& e : h.entries) {
        UINT8 kind = (UINT8)e.kind;
        put(&e.copiedAt, sizeof e.copiedAt);
        put(&e.pinnedAt, sizeof e.pinnedAt);
        put(&kind, sizeof kind);
        if (e.kind == Kind::Text) {
            UINT32 n = (UINT32)e.text.size();
            UINT32 len = e.length ? e.length : n;
            UINT8 onDisk = e.onDisk ? 1 : 0;
            std::wstring hash = e.hash;
            if (hash.empty() && !e.onDisk) hash = textHash(e.text);
            UINT32 hl = (UINT32)hash.size();
            put(&n, sizeof n);
            put(e.text.data(), n * sizeof(wchar_t));
            put(&len, sizeof len);
            put(&onDisk, sizeof onDisk);
            put(&hl, sizeof hl);
            put(hash.data(), hl * sizeof(wchar_t));
        } else if (e.kind == Kind::Files) {
            UINT32 count = (UINT32)e.paths.size();
            put(&count, sizeof count);
            for (auto& p : e.paths) {
                UINT32 n = (UINT32)p.size();
                put(&n, sizeof n);
                put(p.data(), n * sizeof(wchar_t));
            }
        } else {
            UINT32 n = (UINT32)e.hash.size();
            INT32 w = e.width, hh = e.height;
            put(&n, sizeof n);
            put(e.hash.data(), n * sizeof(wchar_t));
            put(&w, sizeof w);
            put(&hh, sizeof hh);
            put(&e.bytes, sizeof e.bytes);
        }
    }
    return out;
}

// Parses "TCB3" and "TCB2"; falls back to the legacy text-only layout so old clipboard.bin files still load.
inline History deserialize(const BYTE* p, size_t size) {
    History h;
    static const BYTE magic3[4] = {'T', 'C', 'B', '3'};
    static const BYTE magic2[4] = {'T', 'C', 'B', '2'};
    auto get = [&](size_t& at, void* dst, size_t n) {
        if (at > size || n > size - at) return false;
        memcpy(dst, p + at, n);
        at += n;
        return true;
    };
    bool current = size >= sizeof magic3 && memcmp(p, magic3, sizeof magic3) == 0;
    if (current || (size >= sizeof magic2 && memcmp(p, magic2, sizeof magic2) == 0)) {
        size_t at = 4;
        while (at < size && h.entries.size() < kMaxStoredEntries) {
            Entry e;
            UINT8 kind;
            if (!get(at, &e.copiedAt, sizeof e.copiedAt) || !get(at, &e.pinnedAt, sizeof e.pinnedAt) ||
                !get(at, &kind, sizeof kind) || kind > (UINT8)Kind::Files)
                break;
            e.kind = (Kind)kind;
            if (e.kind == Kind::Text) {
                UINT32 n;
                if (!get(at, &n, sizeof n) || n > kMaxChars || at > size || (size - at) / sizeof(wchar_t) < n) break;
                e.text.assign((const wchar_t*)(p + at), n);
                at += (size_t)n * sizeof(wchar_t);
                if (current) {
                    UINT32 len, hl;
                    UINT8 onDisk;
                    if (!get(at, &len, sizeof len) || !get(at, &onDisk, sizeof onDisk) || onDisk > 1 ||
                        !get(at, &hl, sizeof hl) || hl > 128 || at > size || (size - at) / sizeof(wchar_t) < hl)
                        break;
                    if (hl) {
                        e.hash.assign((const wchar_t*)(p + at), hl);
                        at += (size_t)hl * sizeof(wchar_t);
                    }
                    e.length = len;
                    e.onDisk = onDisk != 0;
                    if (e.onDisk) {
                        if (n > kPreviewChars || len <= kPreviewChars || len > kMaxChars || !safeName(e.hash))
                            break;
                    } else {
                        if (len != n) break;
                        if (e.hash.empty()) e.hash = textHash(e.text);
                    }
                } else {
                    e.length = n;
                    e.hash = textHash(e.text);
                }
            } else if (e.kind == Kind::Files) {
                UINT32 count;
                if (!get(at, &count, sizeof count) || count > kMaxFiles) break;
                size_t chars = 0;
                bool ok = true;
                for (UINT32 i = 0; i < count; ++i) {
                    UINT32 n;
                    if (!get(at, &n, sizeof n) || n > kMaxChars || at > size ||
                        (size - at) / sizeof(wchar_t) < n || chars + n > kMaxChars) {
                        ok = false;
                        break;
                    }
                    chars += n;
                    e.paths.emplace_back((const wchar_t*)(p + at), n);
                    at += (size_t)n * sizeof(wchar_t);
                }
                if (!ok) break;
            } else {
                UINT32 n;
                if (!get(at, &n, sizeof n) || n == 0 || n > 128 || at > size ||
                    (size - at) / sizeof(wchar_t) < n)
                    break;
                e.hash.assign((const wchar_t*)(p + at), n);
                at += (size_t)n * sizeof(wchar_t);
                INT32 w, hh;
                if (!get(at, &w, sizeof w) || !get(at, &hh, sizeof hh) || !get(at, &e.bytes, sizeof e.bytes)) break;
                e.width = w;
                e.height = hh;
            }
            h.entries.push_back(std::move(e));
        }
        return h;
    }
    size_t at = 0;
    while (at + 12 <= size && h.entries.size() < kMaxEntries) {
        Entry e;
        UINT32 n;
        memcpy(&e.copiedAt, p + at, 8);
        memcpy(&n, p + at + 8, 4);
        at += 12;
        if (n > kMaxChars || size - at < n * sizeof(wchar_t)) break;
        e.text.assign((const wchar_t*)(p + at), n);
        at += n * sizeof(wchar_t);
        e.length = n;
        e.hash = textHash(e.text);
        h.entries.push_back(std::move(e));
    }
    return h;
}

// Encrypted with DPAPI for this Windows user, since copied text often holds secrets.
inline bool save(const History& h, const std::wstring& path) {
    std::vector<BYTE> plain = serialize(h), enc;
    bool ok = protectData(plain, enc);
    SecureZeroMemory(plain.data(), plain.size());
    return ok && writeBytesAtomic(path, enc.data(), enc.size());
}

// Why a history came back empty: Busy could not be read now, Damaged does not decrypt (a lost key or a broken file).
enum class Loaded { Ok, Missing, Busy, Damaged };

inline History load(const std::wstring& path, const std::wstring& dir = L"", Loaded* result = nullptr) {
    Loaded ignored;
    Loaded& status = result ? *result : ignored;
    std::vector<BYTE> data;
    if (!readFileBytes(path, (64u << 20) - 1, data)) {
        DWORD attributes = GetFileAttributesW(path.c_str()), err = GetLastError();
        bool missing = attributes == INVALID_FILE_ATTRIBUTES &&
                       (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND);
        status = missing ? Loaded::Missing : Loaded::Busy;
        return {};
    }
    std::vector<BYTE> plain;
    if (!unprotectData(data.data(), data.size(), plain)) {
        status = Loaded::Damaged;
        return {};
    }
    status = Loaded::Ok;
    History h = deserialize(plain.data(), plain.size());
    SecureZeroMemory(plain.data(), plain.size());
    h.dir = dir;
    for (auto& e : h.entries)
        if (e.kind == Kind::Text) h.externalizeText(e);  // old inline long text moves to a blob on load
    return h;
}

// Image blobs live encrypted in clips/<hash>.bin; only this metadata stays in the history.
inline bool writeImage(const std::wstring& dir, const std::wstring& hash, const std::vector<BYTE>& bytes) {
    if (dir.empty() || !safeName(hash) || bytes.empty() || bytes.size() > kMaxImageBytes) return false;
    CreateDirectoryW(dir.c_str(), nullptr);
    std::vector<BYTE> enc;
    if (!protectData(bytes, enc)) return false;
    return writeBytesAtomic(imagePath(dir, hash), enc.data(), enc.size());
}

inline bool readImage(const std::wstring& dir, const std::wstring& hash, std::vector<BYTE>& out) {
    if (dir.empty() || !safeName(hash)) return false;
    std::vector<BYTE> enc;
    if (!readFileBytes(imagePath(dir, hash), 64u << 20, enc)) return false;
    if (!unprotectData(enc.data(), enc.size(), out) || out.size() > kMaxImageBytes) {
        SecureZeroMemory(out.data(), out.size());
        out.clear();
        return false;
    }
    return true;
}

inline bool deleteImage(const std::wstring& dir, const std::wstring& hash) {
    if (dir.empty() || !safeName(hash)) return false;
    return DeleteFileW(imagePath(dir, hash).c_str()) != 0;
}

// Long clipboard text uses the same encrypted clips/<hash>.bin blobs as images, keyed by textHash.
inline bool writeTextBlob(const std::wstring& dir, const std::wstring& hash, const std::wstring& text) {
    if (text.empty() || text.size() > kMaxChars) return false;
    std::vector<BYTE> bytes(text.size() * sizeof(wchar_t));
    memcpy(bytes.data(), text.data(), bytes.size());
    bool ok = writeImage(dir, hash, bytes);
    SecureZeroMemory(bytes.data(), bytes.size());
    return ok;
}

inline bool readTextBlob(const std::wstring& dir, const std::wstring& hash, UINT32 length, std::wstring& out) {
    if (length == 0 || length > kMaxChars) return false;
    std::vector<BYTE> bytes;
    if (!readImage(dir, hash, bytes) || bytes.size() != (size_t)length * sizeof(wchar_t)) return false;
    out.assign((const wchar_t*)bytes.data(), bytes.size() / sizeof(wchar_t));
    SecureZeroMemory(bytes.data(), bytes.size());
    return true;
}

namespace detail {
inline bool isSafeAscii(wchar_t c) {
    return (c >= 0x20 && c < 0x80) || c == L'\t' || c == L'\r' || c == L'\n';
}
inline wchar_t asciiLower(wchar_t c) { return (c >= L'A' && c <= L'Z') ? (wchar_t)(c + 32) : c; }
inline bool containsNls(const std::wstring& hay, const std::wstring& query) {
    return FindNLSStringEx(LOCALE_NAME_INVARIANT, FIND_FROMSTART | LINGUISTIC_IGNORECASE | LINGUISTIC_IGNOREDIACRITIC,
                           hay.c_str(), (int)hay.size(), query.c_str(), (int)query.size(), nullptr, nullptr,
                           nullptr, 0) >= 0;
}
}  // namespace detail

inline bool contains(const std::wstring& hay, const std::wstring& query) {
    if (query.empty()) return true;
    // Fast ASCII path avoids slow Windows NLS collation on plain-ASCII clipboard text; any non-ASCII falls back to NLS.
    const size_t qLen = query.size();
    wchar_t qStack[256];
    std::wstring qHeap;
    wchar_t* qLow = qLen <= 256 ? qStack : (qHeap.resize(qLen), qHeap.data());
    for (size_t i = 0; i < qLen; ++i) {
        if (!detail::isSafeAscii(query[i])) return detail::containsNls(hay, query);
        qLow[i] = detail::asciiLower(query[i]);
    }
    const size_t hLen = hay.size();
    const wchar_t* h = hay.data();
    const wchar_t q0 = qLow[0];
    const wchar_t q0Up = (q0 >= L'a' && q0 <= L'z') ? (wchar_t)(q0 - 32) : q0;
    for (size_t i = 0; i < hLen; ++i) {
        wchar_t c = h[i];
        if (!detail::isSafeAscii(c)) return detail::containsNls(hay, query);
        if ((c == q0 || c == q0Up) && i + qLen <= hLen) {
            size_t k = 1;
            for (; k < qLen; ++k) {
                wchar_t hc = h[i + k];
                if (!detail::isSafeAscii(hc)) return detail::containsNls(hay, query);
                if (detail::asciiLower(hc) != qLow[k]) break;
            }
            if (k == qLen) return true;
        }
    }
    return false;
}

inline bool matches(const Entry& e, const std::wstring& query) {
    if (query.empty()) return true;
    // shortcut: search sees the first 256 chars of long clips, index full blobs if users need to search deeper.
    if (e.kind == Kind::Text) return contains(e.text, query);
    if (e.kind == Kind::Files) {
        for (auto& p : e.paths)
            if (contains(p, query)) return true;
        return false;
    }
    std::wstring label = L"Image " + std::to_wstring(e.width) + L"x" + std::to_wstring(e.height);
    return contains(label, query);
}

// Pinned matches first in pin order, then unpinned newest first, as upstream's search does.
inline std::vector<int> search(const History& h, const std::wstring& query, size_t limit) {
    std::vector<int> pinned, rest;
    for (int i = 0; i < (int)h.entries.size(); ++i)
        if (matches(h.entries[i], query)) (h.entries[i].isPinned() ? pinned : rest).push_back(i);
    std::stable_sort(pinned.begin(), pinned.end(),
                     [&](int a, int b) { return h.entries[a].pinnedAt < h.entries[b].pinnedAt; });
    std::vector<int> found;
    for (int i : pinned)
        if (found.size() < limit) found.push_back(i);
    for (int i : rest)
        if (found.size() < limit) found.push_back(i);
    return found;
}

// Zero-based nth pinned entry in pin order (oldest pin first), matching search's pin order; -1 when there is none.
inline int nthPinned(const History& h, size_t n) {
    std::vector<int> pins;
    for (int i = 0; i < (int)h.entries.size(); ++i)
        if (h.entries[i].isPinned()) pins.push_back(i);
    if (n >= pins.size()) return -1;
    std::stable_sort(pins.begin(), pins.end(),
                     [&](int a, int b) { return h.entries[a].pinnedAt < h.entries[b].pinnedAt; });
    return pins[n];
}

// One line for a row: the text from its first non-blank character, whitespace runs folded to one space.
inline std::wstring preview(const std::wstring& text, size_t max = 200) {
    std::wstring out;
    bool space = false;
    for (wchar_t c : text) {
        if (out.size() >= max) break;
        if (c == ' ' || (c >= 9 && c <= 13)) {
            space = !out.empty();
            continue;
        }
        if (space) out += L' ';
        space = false;
        out += c;
    }
    return out;
}

inline std::wstring fileName(const std::wstring& path) {
    size_t at = path.find_last_of(L"\\/");
    return at == std::wstring::npos ? path : path.substr(at + 1);
}

inline std::wstring title(const Entry& e) {
    if (e.kind == Kind::Text) return preview(e.text);
    if (e.kind == Kind::Image) return L"Image " + std::to_wstring(e.width) + L"×" + std::to_wstring(e.height);
    if (e.paths.empty()) return L"File";
    std::wstring first = fileName(e.paths[0]);
    if (first.empty()) first = e.paths[0];
    return e.paths.size() == 1 ? first : first + L" +" + std::to_wstring(e.paths.size() - 1);
}

inline std::wstring age(double copiedAt, double now) {
    double s = now - copiedAt;
    if (s < 60) return L"Just now";
    if (s < 3600) return std::to_wstring((int)(s / 60)) + L" min ago";
    if (s < 86400) return std::to_wstring((int)(s / 3600)) + L" hr ago";
    return std::to_wstring((int)(s / 86400)) + L" d ago";
}

inline std::wstring subtitle(const Entry& e, double now) {
    std::wstring base = e.kind == Kind::Files && e.paths.size() > 1
                            ? std::to_wstring(e.paths.size()) + L" files"
                            : age(e.copiedAt, now);
    return e.isPinned() ? L"Pinned · " + base : base;
}

}  // namespace clip
