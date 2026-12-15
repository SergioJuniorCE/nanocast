#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include "../src/deeplink.h"

using namespace deeplink;

int main() {
    auto link = parse(L"tinycast://commands/clipboard");
    assert(link && link->kind == Link::Kind::Command && link->target == L"tinycast:clipboard");

    link = parse(L"tinycast://commands/window-left-half");
    assert(link && link->kind == Link::Kind::Command && link->target == L"tinycast:window-left-half");

    link = parse(L"tinycast://commands/tinycast:clipboard");
    assert(link && link->target == L"tinycast:clipboard");

    link = parse(L"tinycast://commands/layout:Office");
    assert(link && link->kind == Link::Kind::Command && link->target == L"layout:Office");
    link = parse(L"tinycast://commands/layout:My%20Office");
    assert(link && link->kind == Link::Kind::Command && link->target == L"layout:My Office");
    link = parse(L"tinycast://commands/room:Build");
    assert(link && link->kind == Link::Kind::Command && link->target == L"room:Build");

    link = parse(L"TINYCAST://Commands/Clipboard");
    assert(link && link->kind == Link::Kind::Command && link->target == L"tinycast:Clipboard");

    link = parse(L"tinycast://open?query=visual%20studio%20code");
    assert(link && link->kind == Link::Kind::Open && link->query == L"visual studio code");

    link = parse(L"tinycast://Open?Query=a%26b%3Dc&other=x");
    assert(link && link->kind == Link::Kind::Open && link->query == L"a&b=c");

    link = parse(L"tinycast://open?query=caf%C3%A9");
    assert(link && link->query == L"caf\u00E9");

    link = parse(L"tinycast://open?query=%E2%9C%93");
    assert(link && link->query == L"\u2713");

    link = parse(L"tinycast://open?query=caf\u00E9");
    assert(link && link->query == L"caf\u00E9");

    link = parse(L"tinycast://open?query=a#frag");
    assert(link && link->query == L"a");

    link = parse(L"tinycast://open?query=");
    assert(link && link->kind == Link::Kind::Open && link->query.empty());

    link = parse(L"tinycast://open");
    assert(link && link->kind == Link::Kind::Open && link->query.empty());

    link = parse(L"tinycast://");
    assert(link && link->kind == Link::Kind::Open && link->query.empty());

    link = parse(L"tinycast://apps/Microsoft.WindowsTerminal_8wekyb3d8bbwe!App");
    assert(link && link->kind == Link::Kind::App &&
           link->target == L"Microsoft.WindowsTerminal_8wekyb3d8bbwe!App");

    link = parse(L"tinycast://apps/Windows%20Terminal");
    assert(link && link->kind == Link::Kind::App && link->target == L"Windows Terminal");

    // Malformed or unknown links never produce a link to run.
    assert(!parse(L""));
    assert(!parse(L"tinycast:"));
    assert(!parse(L"http://commands/clipboard"));
    assert(!parse(L"tinycast://unknown/thing"));
    assert(!parse(L"tinycast://commands"));
    assert(!parse(L"tinycast://commands/"));
    assert(!parse(L"tinycast://apps"));
    assert(!parse(L"tinycast://apps/"));
    assert(!parse(L"tinycast://open/extra?query=x"));
    assert(!parse(L"tinycast://commands/%"));
    assert(!parse(L"tinycast://commands/%2"));
    assert(!parse(L"tinycast://commands/%GG"));
    assert(!parse(L"tinycast://commands/%00"));
    assert(!parse(L"tinycast://commands/%FF"));       // invalid UTF-8
    assert(!parse(L"tinycast://commands/%C3%28"));    // truncated UTF-8
    assert(!parse(L"tinycast://open?query=%ZZ"));
    assert(!parse(L"tinycast://open?%ZZ=x"));
    assert(!parse(L"tinycast://" + std::wstring(kMaxLength, L'a')));

    assert(openCommand(L"C:\\Program Files\\Tinycast\\tinycast.exe") ==
           L"\"C:\\Program Files\\Tinycast\\tinycast.exe\" \"%1\"");

    std::puts("deeplink_test: all passed");
}
