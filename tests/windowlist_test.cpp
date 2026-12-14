#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>
#include "../src/windowlist.h"

using namespace windowlist;

static Facts open() {
    Facts f;
    f.visible = true;
    f.hasTitle = true;
    return f;
}

int main() {
    assert(eligible(open()));

    Facts f = open();
    f.visible = false;
    assert(!eligible(f));
    f = open();
    f.cloaked = true;
    assert(!eligible(f));
    f = open();
    f.toolWindow = true;
    assert(!eligible(f));
    f.appWindow = true;
    assert(eligible(f));  // WS_EX_APPWINDOW puts a tool window back in the list
    f = open();
    f.owned = true;
    assert(!eligible(f));
    f = open();
    f.hasTitle = false;
    assert(!eligible(f));
    f = open();
    f.self = true;
    assert(!eligible(f));

    // Empty query: every item in recency order.
    auto a = makeItem(L"Visual Studio Code", L"Code");
    auto b = makeItem(L"Terminal", L"Windows Terminal");
    auto c = makeItem(L"Browser", L"Firefox");
    std::vector<Item> items{a, b, c};
    match::SearchText empty;
    assert((search(items, empty) == std::vector<int>{0, 1, 2}));

    // Title and process name both match; a better title hit leads.
    auto q = match::text(L"fire");
    auto foundFire = search(items, q);
    assert(foundFire.size() == 1 && foundFire[0] == 2);
    q = match::text(L"code");
    assert((search(items, q) == std::vector<int>{0}));
    q = match::text(L"terminal");
    auto foundTerm = search(items, q);
    assert(!foundTerm.empty() && foundTerm[0] == 1);
    q = match::text(L"zzz");
    assert(search(items, q).empty());

    // Equal scores keep the incoming order (stable sort).
    std::vector<Item> tied{makeItem(L"Notes", L"Notes"), makeItem(L"Notes", L"Notes")};
    q = match::text(L"notes");
    assert((search(tied, q) == std::vector<int>{0, 1}));

    // The result list is capped at upstream's limit.
    std::vector<Item> many(250, makeItem(L"Window", L"App"));
    assert(search(many, empty).size() == kMaxResults);

    std::puts("windowlist_test: all passed");
}
