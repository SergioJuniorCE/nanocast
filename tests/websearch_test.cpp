#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "../src/websearch.h"

int main() {
    assert(websearch::googleTerm(L"hora CDMX !g") == L"hora CDMX");
    assert(websearch::googleTerm(L"hora CDMX!g") == L"hora CDMX");
    assert(websearch::googleTerm(L"  cats & dogs !G  ") == L"cats & dogs");
    assert(!websearch::googleTerm(L"hora CDMX"));
    assert(!websearch::googleTerm(L"!g"));
    assert(!websearch::googleTerm(L"!g extra"));
    assert(!websearch::googleTerm(L"!x"));
    assert(websearch::googleUrl(L"hora CDMX") == L"https://www.google.com/search?q=hora%20CDMX");
    assert(websearch::googleUrl(L"cats & dogs") == L"https://www.google.com/search?q=cats%20%26%20dogs");
    std::puts("websearch_test: all passed");
}
