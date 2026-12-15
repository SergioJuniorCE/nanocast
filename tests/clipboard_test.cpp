#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cwchar>
#include "../src/clipboard.h"
#include "../src/clipimage.h"

using namespace clip;

static std::wstring tempPath(const wchar_t* name) {
    wchar_t dir[MAX_PATH];
    GetTempPathW(MAX_PATH, dir);
    return std::wstring(dir) + name + L"_" + std::to_wstring(GetCurrentProcessId());
}

int main() {
    History h;
    assert(h.add(L"first", 1));
    assert(h.add(L"second", 2));
    assert(!h.add(L"  \r\n ", 3));                       // blank
    assert(!h.add(std::wstring(kMaxChars + 1, L'x'), 3));  // too long to hold
    assert(h.entries.size() == 2 && h.entries[0].text == L"second");

    // Copying something again moves it back on top instead of adding a second row.
    assert(h.add(L"first", 4));
    assert(h.entries.size() == 2 && h.entries[0].text == L"first" && h.entries[0].copiedAt == 4);

    // The oldest falls off past the cap.
    History full;
    for (int i = 0; i < (int)kMaxEntries + 5; ++i) full.add(std::to_wstring(i), i);
    assert(full.entries.size() == kMaxEntries && full.entries.back().text == L"5");

    // Search is newest first, case- and accent-blind, and an empty query lists everything.
    History s;
    s.add(L"Café au lait", 1);
    s.add(L"git commit -m", 2);
    s.add(L"CAFE order", 3);
    auto hits = search(s, L"cafe", 10);
    assert(hits.size() == 2 && s.entries[hits[0]].text == L"CAFE order" && s.entries[hits[1]].text == L"Café au lait");
    assert(search(s, L"", 2).size() == 2);
    assert(search(s, L"zzz", 10).empty());

    assert(preview(L"\n\n  hello \t\r\n  world  ") == L"hello world");
    assert(age(0, 30) == L"Just now" && age(0, 7200) == L"2 hr ago");

    // Files: CF_HDROP paths are deduped case-insensitively, searched by path, and shown with a file-count subtitle.
    History files;
    assert(files.addFiles({L"C:\\a\\one.txt"}, 1));
    assert(files.entries[0].kind == Kind::Files && title(files.entries[0]) == L"one.txt");
    assert(files.addFiles({L"C:\\a\\one.txt", L"C:\\b\\two.txt"}, 2));
    assert(files.entries.size() == 2 && title(files.entries[0]) == L"one.txt +1");
    assert(subtitle(files.entries[0], 10) == L"2 files");
    assert(files.addFiles({L"c:\\A\\ONE.TXT"}, 3));
    assert(files.entries.size() == 2 && files.entries[0].paths.size() == 1 && files.entries[0].copiedAt == 3);
    auto fileHits = search(files, L"two.txt", 10);
    assert(fileHits.size() == 1 && files.entries[fileHits[0]].paths[1] == L"C:\\b\\two.txt");
    assert(search(files, L"c:\\b", 10).size() == 1);
    assert(!files.addFiles({}, 4));

    // Pins sort first in pin order, are exempt from the 200 cap, and survive Clear.
    History pins;
    pins.add(L"a", 1);
    pins.add(L"b", 2);
    pins.add(L"c", 3);  // [c, b, a]
    pins.togglePin(1, 10);
    pins.togglePin(2, 20);  // pins: b then a
    auto order = search(pins, L"", 10);
    assert(order.size() == 3 && pins.entries[order[0]].text == L"b" && pins.entries[order[1]].text == L"a" &&
           pins.entries[order[2]].text == L"c");
    assert(nthPinned(pins, 0) == 1 && nthPinned(pins, 1) == 2 && nthPinned(pins, 2) == -1);
    assert(subtitle(pins.entries[order[0]], 30).starts_with(L"Pinned"));
    assert(pins.add(L"b", 30));  // copying a pin again leaves its place and time alone
    assert(pins.entries[1].text == L"b" && pins.entries[1].copiedAt == 2 && pins.entries[1].pinnedAt == 10);
    pins.add(L"d", 40);
    order = search(pins, L"", 10);
    assert(pins.entries[order[0]].text == L"b" && pins.entries[order[1]].text == L"a" &&
           pins.entries[order[2]].text == L"d" && pins.entries[order[3]].text == L"c");
    pins.clear();
    assert(pins.entries.size() == 2 && pins.entries[0].text == L"b" && pins.entries[1].text == L"a");
    assert(!pins.hasUnpinned());

    History pinnedCap;
    pinnedCap.add(L"keep", 0);
    pinnedCap.togglePin(0, 1);
    for (int i = 0; i < (int)kMaxEntries + 5; ++i) pinnedCap.add(L"t" + std::to_wstring(i), i + 2);
    assert(pinnedCap.entries.size() == kMaxEntries + 1);
    assert(pinnedCap.entries.back().text == L"keep" && pinnedCap.entries.back().isPinned());
    assert(pinnedCap.entries.back().copiedAt == 0);

    // Encrypted round trip, and a truncated file keeps the entries before the cut.
    wchar_t dir[MAX_PATH];
    GetTempPathW(MAX_PATH, dir);
    std::wstring path = std::wstring(dir) + L"tinycast_clipboard_test.bin";
    assert(save(s, path));
    History back = load(path);
    DeleteFileW(path.c_str());
    assert(back.entries.size() == 3 && back.entries[2].text == L"Café au lait" && back.entries[0].copiedAt == 3);
    auto bytes = serialize(s);
    assert(deserialize(bytes.data(), bytes.size() - 1).entries.size() == 2);
    assert(load(L"Z:\\does\\not\\exist").entries.empty());

    // Legacy clipboard.bin (no version header, text entries only) still loads.
    std::vector<BYTE> legacy;
    auto putLegacy = [&](const std::wstring& text, double ts) {
        UINT32 n = (UINT32)text.size();
        legacy.insert(legacy.end(), (const BYTE*)&ts, (const BYTE*)&ts + 8);
        legacy.insert(legacy.end(), (const BYTE*)&n, (const BYTE*)&n + 4);
        legacy.insert(legacy.end(), (const BYTE*)text.data(), (const BYTE*)text.data() + n * sizeof(wchar_t));
    };
    putLegacy(L"old one", 1);
    putLegacy(L"old two", 2);
    History legacyDirect = deserialize(legacy.data(), legacy.size());
    assert(legacyDirect.entries.size() == 2 && legacyDirect.entries[0].kind == Kind::Text &&
           legacyDirect.entries[0].text == L"old one" && legacyDirect.entries[1].text == L"old two");
    std::vector<BYTE> legacyEnc;
    assert(protectData(legacy, legacyEnc));
    std::wstring legacyPath = tempPath(L"tinycast_clipboard_legacy.bin");
    assert(writeBytesAtomic(legacyPath, legacyEnc.data(), legacyEnc.size()));
    History legacyLoaded = load(legacyPath);
    DeleteFileW(legacyPath.c_str());
    assert(legacyLoaded.entries.size() == 2 && legacyLoaded.entries[1].text == L"old two" &&
           legacyLoaded.entries[1].copiedAt == 2);

    // Image metadata stays in history while the encrypted bytes live in clips/<hash>.bin.
    std::wstring clipsDir = tempPath(L"tinycast_clips");
    CreateDirectoryW(clipsDir.c_str(), nullptr);
    std::vector<BYTE> blob = {1, 2, 3, 4};
    std::wstring h1 = hashBytes(blob.data(), blob.size());
    assert(h1.size() == 64);
    assert(hashBytes(blob.data(), blob.size()) == h1);
    std::vector<BYTE> wrong = {1, 2, 3, 5};
    assert(hashBytes(wrong.data(), wrong.size()) != h1);
    assert(writeImage(clipsDir, h1, blob));
    std::vector<BYTE> readBack;
    assert(readImage(clipsDir, h1, readBack) && readBack == blob);
    assert(!writeImage(clipsDir, L"../bad", blob));
    assert(!readImage(clipsDir, L"../bad", readBack));

    History im;
    im.dir = clipsDir;
    assert(im.addImage(h1, 1920, 1080, (UINT32)blob.size(), 1));
    assert(title(im.entries[0]) == L"Image 1920×1080");
    assert(search(im, L"1920x1080", 10).size() == 1);
    assert(im.addImage(h1, 1920, 1080, (UINT32)blob.size(), 5));  // dedupe identical image moves it to top
    assert(im.entries.size() == 1 && im.entries[0].copiedAt == 5);
    assert(!im.addImage(std::wstring(64, L'a'), 10, 10, (UINT32)kMaxImageBytes + 1, 6));
    assert(!im.addImage(L"", 10, 10, 4, 6));
    // Removing an image entry deletes its blob.
    im.remove(0);
    assert(im.entries.empty());
    assert(GetFileAttributesW(imagePath(clipsDir, h1).c_str()) == INVALID_FILE_ATTRIBUTES);

    // The image-count cap evicts the oldest unpinned image and deletes its blob; all-pinned keeps new out.
    History cap;
    cap.dir = clipsDir;
    std::wstring firstHash = L"img0";
    assert(writeImage(clipsDir, firstHash, blob));
    for (size_t i = 0; i < kMaxImages; ++i)
        assert(cap.addImage(L"img" + std::to_wstring(i), 10, 10, 3, (double)i));
    assert(GetFileAttributesW(imagePath(clipsDir, firstHash).c_str()) != INVALID_FILE_ATTRIBUTES);
    assert(cap.addImage(L"img" + std::to_wstring(kMaxImages), 10, 10, 3, 1000));
    assert(cap.entries.size() == kMaxImages);
    assert(GetFileAttributesW(imagePath(clipsDir, firstHash).c_str()) == INVALID_FILE_ATTRIBUTES);
    for (auto& e : cap.entries) e.pinnedAt = 1;  // every image pinned
    assert(!cap.addImage(L"imgnew", 10, 10, 3, 2000));

    // Clear drops unpinned image blobs but keeps pinned ones.
    History clearTest;
    clearTest.dir = clipsDir;
    std::vector<BYTE> blob2 = {9, 9};
    std::wstring h2 = hashBytes(blob2.data(), blob2.size());
    assert(writeImage(clipsDir, h2, blob2));
    assert(clearTest.addImage(h2, 20, 20, 2, 1));
    clearTest.togglePin(0, 2);
    std::vector<BYTE> blob3 = {8, 8};
    std::wstring h3 = hashBytes(blob3.data(), blob3.size());
    assert(writeImage(clipsDir, h3, blob3));
    assert(clearTest.addImage(h3, 20, 20, 2, 3));
    clearTest.clear();
    assert(clearTest.entries.size() == 1 && clearTest.entries[0].hash == h2);
    assert(GetFileAttributesW(imagePath(clipsDir, h2).c_str()) != INVALID_FILE_ATTRIBUTES);
    assert(GetFileAttributesW(imagePath(clipsDir, h3).c_str()) == INVALID_FILE_ATTRIBUTES);
    DeleteFileW(imagePath(clipsDir, h2).c_str());

    // Full round trip with all three kinds and a pin.
    History all;
    all.dir = clipsDir;
    assert(all.add(L"hello", 1));
    assert(all.addFiles({L"C:\\a\\one.txt", L"C:\\a\\two.txt"}, 2));
    assert(all.addImage(h1, 640, 480, (UINT32)blob.size(), 3));
    assert(writeImage(clipsDir, h1, blob));
    all.togglePin(1, 4);
    std::wstring allPath = tempPath(L"tinycast_clipboard_all.bin");
    assert(save(all, allPath));
    History restored = load(allPath);
    DeleteFileW(allPath.c_str());
    assert(restored.entries.size() == 3);
    assert(restored.entries[0].kind == Kind::Image && restored.entries[0].hash == h1 &&
           restored.entries[0].width == 640 && restored.entries[0].height == 480 && restored.entries[0].bytes == 4);
    assert(restored.entries[1].kind == Kind::Files && restored.entries[1].paths.size() == 2 &&
           restored.entries[1].paths[1] == L"C:\\a\\two.txt" && restored.entries[1].isPinned() &&
           restored.entries[1].pinnedAt == 4);
    assert(restored.entries[2].kind == Kind::Text && restored.entries[2].text == L"hello");
    auto restoredOrder = search(restored, L"", 10);
    assert(restoredOrder.size() == 3 && restoredOrder[0] == 1);
    DeleteFileW(imagePath(clipsDir, h1).c_str());

    // Long text keeps only a preview resident; full text lives in an encrypted blob and loads on demand.
    std::wstring longText = L"start " + std::wstring(1000, L'x') + L" tail-marker";
    History longH;
    longH.dir = clipsDir;
    assert(longH.add(longText, 10));
    const Entry& le = longH.entries[0];
    assert(le.onDisk && le.length == longText.size() && le.text.size() == kPreviewChars && le.hash.size() == 64);
    assert(GetFileAttributesW(imagePath(clipsDir, le.hash).c_str()) != INVALID_FILE_ATTRIBUTES);
    std::wstring loaded;
    assert(longH.loadText(le, loaded) && loaded == longText);
    assert(search(longH, L"start", 10).size() == 1 && search(longH, L"tail-marker", 10).empty());
    assert(longH.add(longText, 11));  // dedupe by hash promotes instead of adding a second row
    assert(longH.entries.size() == 1 && longH.entries[0].copiedAt == 11);
    std::wstring longPath = tempPath(L"tinycast_clipboard_long.bin");
    assert(save(longH, longPath));
    History longBack = load(longPath, clipsDir);
    DeleteFileW(longPath.c_str());
    assert(longBack.entries.size() == 1 && longBack.entries[0].onDisk &&
           longBack.entries[0].text == longText.substr(0, kPreviewChars) &&
           longBack.entries[0].length == longText.size());
    assert(longBack.loadText(longBack.entries[0], loaded) && loaded == longText);
    std::wstring longHash = longBack.entries[0].hash;
    longBack.remove(0);
    assert(GetFileAttributesW(imagePath(clipsDir, longHash).c_str()) == INVALID_FILE_ATTRIBUTES);

    // Short text stays inline and creates no blob.
    History shortH;
    shortH.dir = clipsDir;
    assert(shortH.add(L"short text", 1));
    assert(!shortH.entries[0].onDisk && shortH.entries[0].text == L"short text" &&
           shortH.entries[0].length == 10);
    assert(GetFileAttributesW(imagePath(clipsDir, shortH.entries[0].hash).c_str()) == INVALID_FILE_ATTRIBUTES);

    // Old TCB2 files with full text migrate long entries to blobs on load; Clear removes the blob.
    std::vector<BYTE> tcb2 = {'T', 'C', 'B', '2'};
    auto put2 = [&](const void* p, size_t n) { tcb2.insert(tcb2.end(), (const BYTE*)p, (const BYTE*)p + n); };
    double ts = 42, pin = 0;
    UINT8 textKind = (UINT8)Kind::Text;
    UINT32 n = (UINT32)longText.size();
    put2(&ts, sizeof ts);
    put2(&pin, sizeof pin);
    put2(&textKind, sizeof textKind);
    put2(&n, sizeof n);
    put2(longText.data(), longText.size() * sizeof(wchar_t));
    std::vector<BYTE> tcb2Enc;
    assert(protectData(tcb2, tcb2Enc));
    std::wstring tcb2Path = tempPath(L"tinycast_clipboard_tcb2.bin");
    assert(writeBytesAtomic(tcb2Path, tcb2Enc.data(), tcb2Enc.size()));
    History migrated = load(tcb2Path, clipsDir);
    DeleteFileW(tcb2Path.c_str());
    assert(migrated.entries.size() == 1 && migrated.entries[0].onDisk &&
           migrated.entries[0].text.size() == kPreviewChars && migrated.entries[0].length == longText.size() &&
           migrated.entries[0].copiedAt == 42);
    std::wstring migratedHash = migrated.entries[0].hash;
    assert(GetFileAttributesW(imagePath(clipsDir, migratedHash).c_str()) != INVALID_FILE_ATTRIBUTES);
    assert(migrated.loadText(migrated.entries[0], loaded) && loaded == longText);
    migrated.clear();
    assert(GetFileAttributesW(imagePath(clipsDir, migratedHash).c_str()) == INVALID_FILE_ATTRIBUTES);

    // DIB -> PNG -> DIB through WIC, so paste can hand apps a CF_DIB.
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    assert(SUCCEEDED(hr));
    std::vector<BYTE> dib(sizeof(BITMAPINFOHEADER) + 16, 0);
    BITMAPINFOHEADER bi{};
    bi.biSize = sizeof bi;
    bi.biWidth = 2;
    bi.biHeight = 2;
    bi.biPlanes = 1;
    bi.biBitCount = 32;
    bi.biCompression = BI_RGB;
    bi.biSizeImage = 16;
    memcpy(dib.data(), &bi, sizeof bi);
    BYTE px[16] = {0, 0, 255, 255, 0, 255, 0, 255, 255, 0, 0, 255, 255, 255, 255, 255};
    memcpy(dib.data() + sizeof bi, px, sizeof px);
    std::vector<BYTE> png, backDib;
    int dw = 0, dh = 0;
    assert(clipimage::dibToPng(dib.data(), dib.size(), png, dw, dh));
    assert(dw == 2 && dh == 2 && png.size() > 8 && png[0] == 0x89 && png[1] == 'P');
    int pw = 0, ph = 0;
    assert(clipimage::pngSize(png.data(), png.size(), pw, ph) && pw == 2 && ph == 2);
    assert(clipimage::pngToDib(png.data(), png.size(), backDib, dw, dh));
    assert(dw == 2 && dh == 2 && backDib.size() == dib.size());
    assert(memcmp(backDib.data(), dib.data(), sizeof bi) == 0);
    assert(memcmp(backDib.data() + sizeof bi, dib.data() + sizeof bi, 16) == 0);
    int badW = 0, badH = 0;
    assert(!clipimage::dibToPng(dib.data(), 10, png, badW, badH));
    assert(!clipimage::pngToDib("nope", 4, backDib, badW, badH));
    CoUninitialize();

    assert(contains(L"Hello\r\nWorld", L"world"));
    assert(contains(L"Café au lait", L"cafe"));
    assert(contains(L"CAFE au lait", L"café"));
    assert(!contains(L"co-op", L"coop"));
    assert(!contains(L"short", L"much longer query"));
    assert(contains(L"a", L"A") && !contains(L"a", L"b"));

    RemoveDirectoryW(clipsDir.c_str());
    std::puts("clipboard_test: all passed");
}
