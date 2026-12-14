// File search through the Windows Search index: SQL building from the user's text and an OLE DB lookup.
// AGPL-3.0, as Tinycast. Upstream's FileSearchQuery/FileSearchScope adapted to SystemIndex.
#pragma once
#include <windows.h>
#include <oledb.h>
#include <cstddef>
#include <string>
#include <vector>
#pragma comment(lib, "ole32")
#pragma comment(lib, "oledb")

namespace filesearch {

constexpr size_t kMinChars = 2, kMaxResults = 50;
constexpr UINT kDebounceMs = 150;

struct Hit {
    std::wstring path, name, parent;
};

struct QueryResult {
    bool ok = false;
    std::vector<Hit> hits;
};

inline std::wstring trim(const std::wstring& s) {
    size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return L"";
    size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

// As upstream: whitespace and path separators split the query into terms, each of which must match.
inline std::vector<std::wstring> terms(const std::wstring& query) {
    std::vector<std::wstring> out;
    std::wstring current;
    for (wchar_t c : query) {
        bool separator = c == L'/' || c == L'\\' || c == L' ' || (c >= 9 && c <= 13);
        if (separator) {
            if (!current.empty()) {
                out.push_back(current);
                current.clear();
            }
        } else {
            current += c;
        }
    }
    if (!current.empty()) out.push_back(current);
    return out;
}

inline bool wantsSearch(const std::wstring& query) {
    std::wstring t = trim(query);
    return t.size() >= kMinChars && !terms(t).empty();
}

// LIKE metacharacters become bracket literals so typed %, _ and [ only match themselves.
inline std::wstring escapeLike(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size() + 8);
    for (wchar_t c : s) {
        if (c == L'\0') continue;
        if (c == L'[') out += L"[[]";
        else if (c == L'%') out += L"[%]";
        else if (c == L'_') out += L"[_]";
        else out += c;
    }
    return out;
}

inline std::wstring sqlQuote(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size() + 2);
    for (wchar_t c : s) {
        if (c == L'\0') continue;
        if (c == L'\'') out += L"''";
        else out += c;
    }
    return out;
}

// A single-quoted SQL string literal with single quotes doubled.
inline std::wstring sqlLiteral(const std::wstring& s) {
    return L"'" + sqlQuote(s) + L"'";
}

// A single-quoted LIKE pattern matching `term` anywhere in the name.
inline std::wstring likeContains(const std::wstring& term) {
    return L"'%" + sqlQuote(escapeLike(term)) + L"%'";
}

// A single-quoted LIKE pattern matching every path under `prefix`.
inline std::wstring likePrefix(const std::wstring& prefix) {
    return L"'" + sqlQuote(escapeLike(prefix)) + L"%'";
}

// Windows Search SQL against SystemIndex, limited to the user's profile.
inline std::wstring buildQuery(const std::wstring& userQuery, const std::wstring& profile) {
    std::wstring scope = trim(profile);
    if (!wantsSearch(userQuery) || scope.empty()) return L"";
    auto parts = terms(trim(userQuery));
    while (scope.size() > 3 && (scope.back() == L'\\' || scope.back() == L'/')) scope.pop_back();
    std::wstring sql = L"SELECT TOP " + std::to_wstring(kMaxResults) +
                       L" System.ItemPathDisplay, System.ItemNameDisplay, System.DateModified FROM SystemIndex WHERE ";
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) sql += L" AND ";
        sql += L"System.FileName LIKE " + likeContains(parts[i]);
    }
    sql += L" AND System.ItemPathDisplay LIKE " + likePrefix(scope);
    // System.Search.Rank cannot be named in ORDER BY; newest matches lead.
    sql += L" ORDER BY System.DateModified DESC";
    return sql;
}

inline std::wstring parentFolder(const std::wstring& path) {
    size_t separator = path.find_last_of(L"\\/");
    if (separator == std::wstring::npos) return L"";
    if (separator == 0) return path.substr(0, 1);
    if (separator == 2 && path.size() > 2 && path[1] == L':') return path.substr(0, 3);
    return path.substr(0, separator);
}

// `~` for the home folder and under it, as upstream's FileSearchResult.parentPath.
inline std::wstring abbreviateHome(const std::wstring& path, const std::wstring& home) {
    std::wstring h = home;
    while (h.size() > 3 && (h.back() == L'\\' || h.back() == L'/')) h.pop_back();
    if (h.empty()) return path;
    if (path.size() == h.size() && _wcsicmp(path.c_str(), h.c_str()) == 0) return L"~";
    if (path.size() > h.size() &&
        (path[h.size()] == L'\\' || path[h.size()] == L'/') &&
        _wcsicmp(path.substr(0, h.size()).c_str(), h.c_str()) == 0)
        return L"~" + path.substr(h.size());
    return path;
}

namespace detail {

template <class T>
inline void release(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

inline std::wstring columnText(const wchar_t* text, DBLENGTH bytes, size_t capacity) {
    size_t chars = (size_t)(bytes / sizeof(wchar_t));
    if (chars >= capacity) chars = capacity - 1;
    return std::wstring(text, wcsnlen(text, chars));
}

}  // namespace detail

// Runs one query on the calling thread, which must not already be an initialized COM apartment.
// Every OLE DB object is released before returning and unused provider modules are unloaded.
inline QueryResult queryIndex(const std::wstring& userQuery, const std::wstring& profile, size_t limit = kMaxResults) {
    QueryResult result;
    std::wstring sql = buildQuery(userQuery, profile);
    if (sql.empty()) return result;
    if (limit == 0 || limit > kMaxResults) limit = kMaxResults;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return result;

    static const CLSID collator = {0x9e175b8b, 0xf52a, 0x11d8, {0xb9, 0xa5, 0x50, 0x50, 0x54, 0x50, 0x30, 0x30}};
    IDBInitialize* init = nullptr;
    IDBCreateSession* session = nullptr;
    IDBCreateCommand* create = nullptr;
    ICommandText* command = nullptr;
    IRowset* rowset = nullptr;
    IAccessor* accessor = nullptr;
    HACCESSOR hAccessor = DB_NULL_HACCESSOR;
    bool initialized = false;
    if (SUCCEEDED(CoCreateInstance(collator, nullptr, CLSCTX_INPROC_SERVER, IID_IDBInitialize,
                                   reinterpret_cast<void**>(&init))) &&
        SUCCEEDED(init->Initialize())) {
        initialized = true;
        if (SUCCEEDED(init->QueryInterface(IID_IDBCreateSession, reinterpret_cast<void**>(&session))) &&
            SUCCEEDED(session->CreateSession(nullptr, IID_IDBCreateCommand, reinterpret_cast<IUnknown**>(&create))) &&
            SUCCEEDED(create->CreateCommand(nullptr, IID_ICommandText, reinterpret_cast<IUnknown**>(&command))) &&
            SUCCEEDED(command->SetCommandText(DBGUID_DEFAULT, sql.c_str())) &&
            SUCCEEDED(command->Execute(nullptr, IID_IRowset, nullptr, nullptr,
                                       reinterpret_cast<IUnknown**>(&rowset))) &&
            SUCCEEDED(rowset->QueryInterface(IID_IAccessor, reinterpret_cast<void**>(&accessor)))) {
            struct Row {
                wchar_t path[2048];
                wchar_t name[512];
                DBLENGTH pathLen, nameLen;
                DBSTATUS pathStatus, nameStatus;
            };
            Row row{};
            DBBINDING bindings[2]{};
            for (int i = 0; i < 2; ++i) {
                DBBINDING& b = bindings[i];
                b.iOrdinal = (DBORDINAL)(i + 1);
                b.obValue = (DBBYTEOFFSET)(i == 0 ? offsetof(Row, path) : offsetof(Row, name));
                b.obLength = (DBBYTEOFFSET)(i == 0 ? offsetof(Row, pathLen) : offsetof(Row, nameLen));
                b.obStatus = (DBBYTEOFFSET)(i == 0 ? offsetof(Row, pathStatus) : offsetof(Row, nameStatus));
                b.dwPart = DBPART_VALUE | DBPART_LENGTH | DBPART_STATUS;
                b.dwMemOwner = DBMEMOWNER_CLIENTOWNED;
                b.eParamIO = DBPARAMIO_NOTPARAM;
                b.cbMaxLen = (DBLENGTH)(i == 0 ? sizeof(row.path) : sizeof(row.name));
                b.wType = DBTYPE_WSTR;
            }
            if (SUCCEEDED(accessor->CreateAccessor(DBACCESSOR_ROWDATA, 2, bindings, sizeof(Row), &hAccessor, nullptr))) {
                result.ok = true;
                DBCOUNTITEM obtained = 0;
                HROW* rows = nullptr;
                if (SUCCEEDED(rowset->GetNextRows(DB_NULL_HROW, 0, (DBROWCOUNT)limit, &obtained, &rows)) && rows) {
                    for (DBCOUNTITEM i = 0; i < obtained && result.hits.size() < limit; ++i) {
                        row = Row{};
                        if (FAILED(rowset->GetData(rows[i], hAccessor, &row))) continue;
                        if (row.pathStatus != DBSTATUS_S_OK || row.nameStatus != DBSTATUS_S_OK) continue;
                        Hit hit;
                        // shortcut: indexed paths over 2047 characters are cut off, use DBTYPE_BYREF if long paths matter.
                        hit.path = detail::columnText(row.path, row.pathLen, sizeof(row.path) / sizeof(wchar_t));
                        hit.name = detail::columnText(row.name, row.nameLen, sizeof(row.name) / sizeof(wchar_t));
                        if (hit.path.empty()) continue;
                        if (hit.name.empty()) hit.name = hit.path.substr(hit.path.find_last_of(L"\\/") + 1);
                        hit.parent = abbreviateHome(parentFolder(hit.path), profile);
                        result.hits.push_back(std::move(hit));
                    }
                    rowset->ReleaseRows(obtained, rows, nullptr, nullptr, nullptr);
                    CoTaskMemFree(rows);
                }
            }
        }
    }

    if (accessor && hAccessor != DB_NULL_HACCESSOR) accessor->ReleaseAccessor(hAccessor, nullptr);
    detail::release(accessor);
    detail::release(rowset);
    detail::release(command);
    detail::release(create);
    detail::release(session);
    if (initialized) init->Uninitialize();
    detail::release(init);
    CoFreeUnusedLibrariesEx(0, 0);
    CoUninitialize();
    return result;
}

}  // namespace filesearch
