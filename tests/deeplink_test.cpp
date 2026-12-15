#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include "../src/deeplink.h"

using namespace deeplink;

int main() {
    auto link = parse(L"nanocast://commands/clipboard");
    assert(link && link->kind == Link::Kind::Command && link->target == L"nanocast:clipboard");

    link = parse(L"nanocast://commands/window-left-half");
    assert(link && link->kind == Link::Kind::Command && link->target == L"nanocast:window-left-half");

    link = parse(L"nanocast://commands/nanocast:clipboard");
    assert(link && link->target == L"nanocast:clipboard");

    link = parse(L"nanocast://commands/layout:Office");
    assert(link && link->kind == Link::Kind::Command && link->target == L"layout:Office");
    link = parse(L"nanocast://commands/layout:My%20Office");
    assert(link && link->kind == Link::Kind::Command && link->target == L"layout:My Office");
    link = parse(L"nanocast://commands/room:Build");
    assert(link && link->kind == Link::Kind::Command && link->target == L"room:Build");

    link = parse(L"NANOCAST://Commands/Clipboard");
    assert(link && link->kind == Link::Kind::Command && link->target == L"nanocast:Clipboard");

    link = parse(L"nanocast://open?query=visual%20studio%20code");
    assert(link && link->kind == Link::Kind::Open && link->query == L"visual studio code");

    link = parse(L"nanocast://Open?Query=a%26b%3Dc&other=x");
    assert(link && link->kind == Link::Kind::Open && link->query == L"a&b=c");

    link = parse(L"nanocast://open?query=caf%C3%A9");
    assert(link && link->query == L"caf\u00E9");

    link = parse(L"nanocast://open?query=%E2%9C%93");
    assert(link && link->query == L"\u2713");

    link = parse(L"nanocast://open?query=caf\u00E9");
    assert(link && link->query == L"caf\u00E9");

    link = parse(L"nanocast://open?query=a#frag");
    assert(link && link->query == L"a");

    link = parse(L"nanocast://open?query=");
    assert(link && link->kind == Link::Kind::Open && link->query.empty());

    link = parse(L"nanocast://open");
    assert(link && link->kind == Link::Kind::Open && link->query.empty());

    link = parse(L"nanocast://");
    assert(link && link->kind == Link::Kind::Open && link->query.empty());

    link = parse(L"nanocast://apps/Microsoft.WindowsTerminal_8wekyb3d8bbwe!App");
    assert(link && link->kind == Link::Kind::App &&
           link->target == L"Microsoft.WindowsTerminal_8wekyb3d8bbwe!App");

    link = parse(L"nanocast://apps/Windows%20Terminal");
    assert(link && link->kind == Link::Kind::App && link->target == L"Windows Terminal");

    // Malformed or unknown links never produce a link to run.
    assert(!parse(L""));
    assert(!parse(L"nanocast:"));
    assert(!parse(L"http://commands/clipboard"));
    assert(!parse(L"nanocast://unknown/thing"));
    assert(!parse(L"nanocast://commands"));
    assert(!parse(L"nanocast://commands/"));
    assert(!parse(L"nanocast://apps"));
    assert(!parse(L"nanocast://apps/"));
    assert(!parse(L"nanocast://open/extra?query=x"));
    assert(!parse(L"nanocast://commands/%"));
    assert(!parse(L"nanocast://commands/%2"));
    assert(!parse(L"nanocast://commands/%GG"));
    assert(!parse(L"nanocast://commands/%00"));
    assert(!parse(L"nanocast://commands/%FF"));       // invalid UTF-8
    assert(!parse(L"nanocast://commands/%C3%28"));    // truncated UTF-8
    assert(!parse(L"nanocast://open?query=%ZZ"));
    assert(!parse(L"nanocast://open?%ZZ=x"));
    assert(!parse(L"nanocast://" + std::wstring(kMaxLength, L'a')));

    assert(openCommand(L"C:\\Program Files\\NanoCast\\nanocast.exe") ==
           L"\"C:\\Program Files\\NanoCast\\nanocast.exe\" \"%1\"");

    std::puts("deeplink_test: all passed");
}
