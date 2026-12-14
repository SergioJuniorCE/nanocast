// Text clipboard history: the store and search behind Tinycast's Features/Clipboard, cut to text.
// AGPL-3.0, as Tinycast. No UI; capture and paste live in main.cpp.
// shortcut: text only (no images, files, pins, edit or paste sequentially), and a substring search over the
// in-memory list rather than upstream's SQLite FTS; port ClipboardStore.swift when history outgrows a list.
#pragma once
#include <windows.h>
#include <dpapi.h>
#include <cstring>
#include <string>
#include <vector>
#pragma comment(lib, "crypt32")

namespace clip {

// Bounds memory: at most 200 entries of 32K characters, about 12 MB in the worst case.
constexpr size_t kMaxEntries = 200, kMaxChars = 32768;

struct Entry {
    std::wstring text;
    double copiedAt;  // seconds since the Unix epoch
};

struct History {
    std::vector<Entry> entries;  // newest first

    // False when the text is not worth keeping: blank, or too long to hold.
    bool add(const std::wstring& text, double now) {
        if (text.size() > kMaxChars || text.find_first_not_of(L" \t\r\n") == std::wstring::npos) return false;
        for (size_t i = 0; i < entries.size(); ++i)
            if (entries[i].text == text) return promote(i, now), true;  // copied again: back on top
        entries.insert(entries.begin(), {text, now});
        if (entries.size() > kMaxEntries) entries.pop_back();
        return true;
    }

    void promote(size_t i, double now) {
        Entry e = std::move(entries[i]);
        e.copiedAt = now;
        entries.erase(entries.begin() + i);
        entries.insert(entries.begin(), std::move(e));
    }
};

// Newest first; case- and accent-blind substring, as upstream's search reads to a person.
inline std::vector<int> search(const History& h, const std::wstring& query, size_t limit) {
    std::vector<int> found;
    for (int i = 0; i < (int)h.entries.size() && found.size() < limit; ++i) {
        const std::wstring& t = h.entries[i].text;
        if (query.empty() || FindNLSStringEx(LOCALE_NAME_INVARIANT, FIND_FROMSTART | LINGUISTIC_IGNORECASE |
                                                 LINGUISTIC_IGNOREDIACRITIC, t.c_str(), (int)t.size(),
                                             query.c_str(), (int)query.size(), nullptr, nullptr, nullptr, 0) >= 0)
            found.push_back(i);
    }
    return found;
}

// One line for a row: the text from its first non-blank character, whitespace runs folded to one space.
inline std::wstring preview(const std::wstring& text, size_t max = 200) {
    std::wstring out;
    bool space = false;
    for (wchar_t c : text) {
        if (out.size() >= max) break;
        if (c == ' ' || (c >= 9 && c <= 13)) { space = !out.empty(); continue; }
        if (space) out += L' ';
        space = false;
        out += c;
    }
    return out;
}

inline std::wstring age(double copiedAt, double now) {
    double s = now - copiedAt;
    if (s < 60) return L"Just now";
    if (s < 3600) return std::to_wstring((int)(s / 60)) + L" min ago";
    if (s < 86400) return std::to_wstring((int)(s / 3600)) + L" hr ago";
    return std::to_wstring((int)(s / 86400)) + L" d ago";
}

// Each entry as its time, its length and its UTF-16 text.
inline std::vector<BYTE> serialize(const History& h) {
    std::vector<BYTE> out;
    auto put = [&](const void* p, size_t n) { out.insert(out.end(), (const BYTE*)p, (const BYTE*)p + n); };
    for (auto& e : h.entries) {
        UINT32 n = (UINT32)e.text.size();
        put(&e.copiedAt, sizeof e.copiedAt);
        put(&n, sizeof n);
        put(e.text.data(), n * sizeof(wchar_t));
    }
    return out;
}

// Stops at the first entry that does not fit, keeping those before it.
inline History deserialize(const BYTE* p, size_t size) {
    History h;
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
        h.entries.push_back(std::move(e));
    }
    return h;
}

// Encrypted with DPAPI for this Windows user, since copied text often holds secrets.
inline bool save(const History& h, const std::wstring& path) {
    std::vector<BYTE> plain = serialize(h);
    DATA_BLOB in{(DWORD)plain.size(), plain.data()}, out{};
    if (!CryptProtectData(&in, L"Tinycast clipboard", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return false;
    SecureZeroMemory(plain.data(), plain.size());
    std::wstring tmp = path + L".tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD written = 0;
    bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, out.pbData, out.cbData, &written, nullptr) && written == out.cbData;
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    LocalFree(out.pbData);
    return ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

inline History load(const std::wstring& path) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    LARGE_INTEGER size;
    std::vector<BYTE> data;
    DWORD read = 0;
    if (GetFileSizeEx(f, &size) && size.QuadPart < 64 << 20) {
        data.resize((size_t)size.QuadPart);
        if (!ReadFile(f, data.data(), (DWORD)data.size(), &read, nullptr)) read = 0;
    }
    CloseHandle(f);
    DATA_BLOB in{read, data.data()}, out{};
    if (!read || !CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return {};
    History h = deserialize(out.pbData, out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return h;
}

}  // namespace clip
