// Pure logic and PNG writer tests for the headless screenshot mode helpers.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <vector>
#include "../src/shot.h"

static bool parse(std::initializer_list<const wchar_t*> args, shot::Options& out, std::wstring& error) {
    std::vector<std::wstring> storage;
    storage.reserve(args.size() + 1);
    storage.push_back(L"nanocast.exe");
    for (const wchar_t* arg : args) storage.push_back(arg);
    std::vector<wchar_t*> argv;
    argv.reserve(storage.size());
    for (auto& arg : storage) argv.push_back(arg.data());
    return shot::parseArgs((int)argv.size(), argv.data(), out, error);
}

static void parsing() {
    shot::Options o;
    std::wstring e;
    assert(!parse({}, o, e) && e.empty());
    assert(!parse({L"nanocast://commands/window-maximize"}, o, e));

    assert(parse({L"--shot", L"out.png"}, o, e) && e.empty());
    assert(o.active && o.outPath == L"out.png" && o.query.empty() && !o.actions && o.dpi == 96 && !o.hasSelect);

    assert(parse({L"--snap", L"rel\\shot.png", L"--scene", L"apps"}, o, e) && e.empty());
    assert(o.outPath == L"rel\\shot.png" && o.sceneName == L"apps" && o.query == L"settings" && !o.actions);

    assert(parse({L"--shot", L"a.png", L"--scene", L"calculator", L"--dpi", L"144", L"--tree", L"a.json", L"--settle",
                  L"--actions", L"--select", L"2"},
                 o, e) &&
           e.empty());
    assert(o.sceneName == L"calculator" && o.query == L"10 km to miles" && o.dpi == 144 && o.hasDpi);
    assert(o.treePath == L"a.json" && o.settle && o.actions && o.hasSelect && o.select == 2);

    assert(parse({L"--shot", L"a.png", L"--scene", L"home", L"--query", L"custom text"}, o, e) && e.empty());
    assert(o.hasQuery && o.query == L"custom text");
    assert(parse({L"--shot", L"a.png", L"--scene", L"actions", L"--query", L""}, o, e) && e.empty());
    assert(o.hasQuery && o.query.empty() && o.actions);

    assert(parse({L"--shot", L"a.png", L"--scale", L"1.5"}, o, e) && e.empty());
    assert(o.hasScale && o.dpi == 144);
    assert(parse({L"--shot", L"a.png", L"--scale", L"1.25"}, o, e) && o.dpi == 120);
    assert(parse({L"--shot", L"a.png", L"--dpi", L"120", L"--scale", L"2"}, o, e) && o.dpi == 192);

    assert(parse({L"--list-scenes"}, o, e) && e.empty());
    assert(o.listScenes && o.outPath.empty());
    assert(parse({L"--tree", L"tree.json"}, o, e) && e.empty());
    assert(o.treePath == L"tree.json" && o.outPath.empty());
    assert(parse({L"--help"}, o, e) && e.empty() && o.help);
    assert(shot::scenesText().find(L"calculator") != std::wstring::npos);
    assert(shot::usage().find(L"--snap") != std::wstring::npos);

    assert(parse({L"--shot"}, o, e) && !e.empty());
    assert(parse({L"--shot", L"a.png", L"--scene", L"nope"}, o, e) && e.find(L"unknown scene") != std::wstring::npos);
    assert(parse({L"--shot", L"a.png", L"--dpi", L"0"}, o, e) && !e.empty());
    assert(parse({L"--shot", L"a.png", L"--scale", L"9"}, o, e) && !e.empty());
    assert(parse({L"--shot", L"a.png", L"--select", L"-1"}, o, e) && !e.empty());
    assert(parse({L"--scene", L"home"}, o, e) && e.find(L"no output requested") != std::wstring::npos);
    assert(parse({L"--shot", L"a.png", L"--bogus"}, o, e) && e.find(L"unknown option") != std::wstring::npos);
}

static void jsonAndRects() {
    assert(shot::escapeJson(L"a\"b\\c\n\t\x01") == "a\\\"b\\\\c\\n\\t\\u0001");
    assert(shot::escapeJson(L"caf\u00e9 \u2192") == "caf\xC3\xA9 \xE2\x86\x92");
    assert(shot::escapeJson(L"").empty());
    RECT outer{0, 0, 100, 100};
    assert(shot::rectInside(RECT{10, 10, 90, 90}, outer));
    assert(!shot::rectInside(RECT{10, 10, 110, 90}, outer));
    assert(!shot::rectInside(RECT{-1, 10, 90, 90}, outer));
}

static void popoverLayout() {
    std::vector<actionmenu::Entry> entries = {
        {0xE8A7, L"&Open", L"\uE751", 0}, {0xE8C8, L"&Copy name", nullptr, 1},
        {0xE8C8, L"Copy app &ID", nullptr, 1}, {0xE74D, L"&Uninstall", nullptr, 3}};
    shot::PopoverGeometry geo;
    assert(shot::layoutActionPopover(POINT{700, 500}, 96, entries, geo));
    assert(geo.shown.size() == 4);
    assert(geo.width == 350);
    assert(geo.rect.right == 700 && geo.rect.bottom == 500);
    assert(geo.rect.left == 350);
    assert(geo.height > 0 && geo.height <= 420);
    assert(geo.rect.top == 500 - geo.height);
    shot::PopoverGeometry scaled;
    assert(shot::layoutActionPopover(POINT{1050, 750}, 144, entries, scaled));
    assert(scaled.width == 525 && scaled.rect.left == 525);
    assert(shot::PopoverGeometry{}.width == 0);
    assert(!shot::layoutActionPopover(POINT{0, 0}, 96, {}, geo));
}

static void pngWriter() {
    wchar_t temp[MAX_PATH] = L"";
    DWORD n = GetTempPathW(MAX_PATH, temp);
    assert(n > 0 && n < MAX_PATH);
    std::wstring path = std::wstring(temp, n) + L"nanocast_shot_test_" + std::to_wstring(GetCurrentProcessId()) + L".png";
    std::wstring error;
    const UINT w = 4, h = 3;
    BYTE pixels[w * h * 4]{};
    for (UINT i = 0; i < w * h; ++i) {
        pixels[i * 4 + 0] = (BYTE)(i * 13 + 7);
        pixels[i * 4 + 1] = (BYTE)(i * 29 + 3);
        pixels[i * 4 + 2] = (BYTE)(i * 47 + 11);
        pixels[i * 4 + 3] = 0;  // GDI DIB alpha; savePng must write opaque PNG
    }
    assert(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED) == S_OK || true);
    assert(shot::savePng(L"Z:\\no\\such\\dir\\shot.png", w, h, pixels, error) == false && !error.empty());
    assert(shot::savePng(path, w, h, pixels, error));
    assert(error.empty());
    assert(shot::savePng(path, 0, h, pixels, error) == false);

    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;
    assert(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))));
    assert(SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                        WICDecodeMetadataCacheOnDemand, &decoder)));
    assert(SUCCEEDED(decoder->GetFrame(0, &frame)));
    UINT dw = 0, dh = 0;
    assert(SUCCEEDED(frame->GetSize(&dw, &dh)) && dw == w && dh == h);
    assert(SUCCEEDED(factory->CreateFormatConverter(&converter)));
    assert(SUCCEEDED(converter->Initialize(frame, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0,
                                           WICBitmapPaletteTypeCustom)));
    BYTE decoded[w * h * 4]{};
    assert(SUCCEEDED(converter->CopyPixels(nullptr, w * 4, sizeof decoded, decoded)));
    for (UINT i = 0; i < w * h; ++i) {
        assert(decoded[i * 4 + 0] == pixels[i * 4 + 0]);
        assert(decoded[i * 4 + 1] == pixels[i * 4 + 1]);
        assert(decoded[i * 4 + 2] == pixels[i * 4 + 2]);
        assert(decoded[i * 4 + 3] == 255);  // opaque
    }
    converter->Release();
    frame->Release();
    decoder->Release();
    factory->Release();
    CoUninitialize();
    DeleteFileW(path.c_str());
}

int main() {
    parsing();
    jsonAndRects();
    popoverLayout();
    pngWriter();
    std::puts("shot tests passed");
    return 0;
}
