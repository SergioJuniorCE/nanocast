#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include "../src/filesearch.h"

using namespace filesearch;

int main() {
    // Minimum length is two non-blank characters, and a query needs at least one term.
    assert(!wantsSearch(L""));
    assert(!wantsSearch(L" a "));
    assert(wantsSearch(L"ab"));
    assert(wantsSearch(L"  ab  "));
    assert(!wantsSearch(L"//"));

    // Terms split on whitespace and path separators, as upstream's FileSearchQuery.terms.
    auto parts = terms(L"  some/report\\final  ");
    assert(parts.size() == 3 && parts[0] == L"some" && parts[1] == L"report" && parts[2] == L"final");
    assert(terms(L"   ").empty());

    // Quotes are doubled; LIKE wildcards become bracket literals.
    assert(sqlLiteral(L"O'Brien") == L"'O''Brien'");
    assert(sqlLiteral(L"plain") == L"'plain'");
    assert(escapeLike(L"100%_a[b]") == L"100[%][_]a[[]b]");
    assert(likeContains(L"O'Brien 50%") == L"'%O''Brien 50[%]%'");
    assert(likePrefix(L"C:\\Users\\O'Brien") == L"'C:\\Users\\O''Brien%'");

    // The generated query selects the three columns, matches every term on the file name and scopes to the profile.
    auto sql = buildQuery(L" report 2024 ", L"C:\\Users\\alice");
    assert(sql ==
           L"SELECT TOP 50 System.ItemPathDisplay, System.ItemNameDisplay, System.DateModified FROM SystemIndex WHERE "
           L"System.FileName LIKE '%report%' AND System.FileName LIKE '%2024%' AND "
           L"System.ItemPathDisplay LIKE 'C:\\Users\\alice%' ORDER BY System.DateModified DESC");
    // A trailing separator on the profile does not double up.
    assert(buildQuery(L"ab", L"C:\\Users\\alice\\").find(L"LIKE 'C:\\Users\\alice%'") != std::wstring::npos);
    // A single quote in the query and wildcard characters are escaped in the SQL.
    auto tricky = buildQuery(L"it's 100%", L"C:\\Users\\a'b");
    assert(tricky.find(L"LIKE '%it''s%'") != std::wstring::npos);
    assert(tricky.find(L"LIKE '%100[%]%'") != std::wstring::npos);
    assert(tricky.find(L"LIKE 'C:\\Users\\a''b%'") != std::wstring::npos);
    // No terms or no profile means no query.
    assert(buildQuery(L"a", L"C:\\Users\\alice").empty());
    assert(buildQuery(L"ab", L"").empty());
    assert(buildQuery(L"//", L"C:\\Users\\alice").empty());

    // Folder display: the parent folder, abbreviated under home like upstream's parentPath.
    assert(parentFolder(L"C:\\Users\\alice\\Docs\\report.pdf") == L"C:\\Users\\alice\\Docs");
    assert(parentFolder(L"C:\\file.txt") == L"C:\\");
    assert(parentFolder(L"plain.txt") == L"");
    assert(parentFolder(L"\\file.txt") == L"\\");
    assert(abbreviateHome(L"C:\\Users\\alice\\Docs", L"C:\\Users\\alice") == L"~\\Docs");
    assert(abbreviateHome(L"C:\\Users\\alice", L"C:\\Users\\alice\\") == L"~");
    assert(abbreviateHome(L"C:\\Users\\alice2\\Docs", L"C:\\Users\\alice") == L"C:\\Users\\alice2\\Docs");
    assert(abbreviateHome(L"D:\\Other", L"C:\\Users\\alice") == L"D:\\Other");
    assert(abbreviateHome(L"C:\\Users\\alice\\Docs", L"") == L"C:\\Users\\alice\\Docs");

    // An empty query never reaches COM.
    assert(!queryIndex(L"", L"C:\\Users\\alice").ok);

    // Optional live check against the Windows Search index; unavailable or empty index still passes.
    wchar_t live[MAX_PATH] = L"";
    if (GetEnvironmentVariableW(L"TINYCAST_LIVE_SEARCH", live, MAX_PATH) > 0 && live[0]) {
        wchar_t profile[MAX_PATH] = L"";
        GetEnvironmentVariableW(L"USERPROFILE", profile, MAX_PATH);
        auto found = queryIndex(live, profile, 10);
        std::wprintf(L"live query ok=%d hits=%zu\n", (int)found.ok, found.hits.size());
        if (found.ok) {
            assert(found.hits.size() <= 10);
            for (const Hit& hit : found.hits) {
                assert(!hit.path.empty() && !hit.name.empty());
                assert(abbreviateHome(parentFolder(hit.path), profile) == hit.parent);
            }
        }
    }

    std::puts("filesearch_test: all passed");
}
