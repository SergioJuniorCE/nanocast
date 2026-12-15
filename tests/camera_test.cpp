#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "../src/camera.h"
#include "../src/cameraui.h"  // compile check: the live window header must stay warning-free

using namespace camera;

static void testFrames() {
    // 2x2 BGRA pixels: top row red, green; bottom row blue, white.
    Frame source;
    source.width = 2;
    source.height = 2;
    source.bgra = {0, 0, 255, 255, 0, 255, 0, 255, 255, 0, 0, 255, 255, 255, 255, 255};

    Frame out;
    assert(convertToFrame(source.bgra.data(), 2, 2, 8, false, out));
    assert(out.width == 2 && out.height == 2 && out.bgra == source.bgra);

    assert(convertToFrame(source.bgra.data(), 2, 2, 8, true, out));
    assert(out.bgra[0] == 0 && out.bgra[1] == 255 && out.bgra[2] == 0);  // green moved left
    assert(out.bgra[4] == 0 && out.bgra[5] == 0 && out.bgra[6] == 255);  // red moved right
    assert(out.bgra[8] == 255 && out.bgra[9] == 255 && out.bgra[10] == 255);
    assert(out.bgra[12] == 255 && out.bgra[13] == 0 && out.bgra[14] == 0);

    // Bottom-up storage: top row sits last in memory and the pitch is negative.
    const std::vector<BYTE> bottomUp = {255, 0, 0, 0, 255, 255, 255, 0, 0, 0, 255, 0, 0, 255, 0, 0};
    const BYTE* topRow = bottomUp.data() + 8;
    assert(convertToFrame(topRow, 2, 2, -8, false, out));
    assert(out.bgra[0] == 0 && out.bgra[1] == 0 && out.bgra[2] == 255 && out.bgra[3] == 255);
    assert(out.bgra[4] == 0 && out.bgra[5] == 255 && out.bgra[6] == 0 && out.bgra[7] == 255);
    assert(out.bgra[8] == 255 && out.bgra[9] == 0 && out.bgra[10] == 0 && out.bgra[11] == 255);

    // Padded top-down stride skips the trailing bytes.
    const std::vector<BYTE> padded = {1, 2, 3, 0, 4, 5, 6, 0, 9, 9, 9, 9,
                                      7, 8, 9, 0, 10, 11, 12, 0, 9, 9, 9, 9};
    assert(convertToFrame(padded.data(), 2, 2, 12, false, out));
    assert(out.bgra[0] == 1 && out.bgra[4] == 4 && out.bgra[8] == 7 && out.bgra[12] == 10);

    // Invalid geometry is rejected rather than reading past rows.
    assert(!convertToFrame(nullptr, 2, 2, 8, false, out));
    assert(!convertToFrame(source.bgra.data(), 0, 2, 8, false, out));
    assert(!convertToFrame(source.bgra.data(), 2, 2, 4, false, out));
    assert(!convertToFrame(source.bgra.data(), 2, 2, -4, false, out));

    Frame copy = source;
    mirrorFrame(copy);
    assert(copy.bgra[0] == 0 && copy.bgra[1] == 255 && copy.bgra[2] == 0);
    assert(copy.bgra[4] == 0 && copy.bgra[5] == 0 && copy.bgra[6] == 255);
}

static void testAspectFit() {
    RECT r = aspectFitRect(640, 480, 560, 315);
    assert(r.left == 70 && r.top == 0 && r.right == 490 && r.bottom == 315);
    r = aspectFitRect(480, 640, 560, 315);
    assert(r.left == 162 && r.top == 0 && r.right == 398 && r.bottom == 315);
    r = aspectFitRect(100, 50, 300, 300);
    assert(r.left == 0 && r.top == 75 && r.right == 300 && r.bottom == 225);
    r = aspectFitRect(0, 50, 300, 300);
    assert(r.left == 0 && r.top == 0 && r.right == 0 && r.bottom == 0);
}

static void testFrameSelection() {
    assert(largestFrame({}).width == 0 && largestFrame({}).height == 0);
    assert(largestFrame({{0, 0}, {-640, 480}, {640, 0}}).width == 0);
    assert(largestFrame({{640, 480}}).width == 640);
    FrameSize best = largestFrame({{640, 480}, {1920, 1080}, {1280, 720}, {1920, 1080}});
    assert(best.width == 1920 && best.height == 1080);
    // Portrait wins on pixel count, not width alone.
    best = largestFrame({{1080, 1920}, {2560, 720}});
    assert(best.width == 1080 && best.height == 1920);
    // Equal pixel count breaks toward the wider frame.
    best = largestFrame({{1000, 1200}, {1200, 1000}});
    assert(best.width == 1200 && best.height == 1000);
}

static void testNaming() {
    SYSTEMTIME when{};
    when.wYear = 2026;
    when.wMonth = 12;
    when.wDay = 4;
    when.wHour = 9;
    when.wMinute = 5;
    when.wSecond = 7;
    assert(photoFileName(when) == L"Camera-20261204-090507.png");
    assert(photoFileName(when, 2) == L"Camera-20261204-090507-2.png");
    assert(photoFileName(when, 10) == L"Camera-20261204-090507-10.png");
}

static void testErrors() {
    assert(classify(S_OK) == Status::Ok);
    assert(classify(E_ACCESSDENIED) == Status::Denied);
    assert(classify(HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED)) == Status::Denied);
    assert(classify(MF_E_NO_CAPTURE_DEVICES_AVAILABLE) == Status::NoCamera);
    assert(classify(MF_E_VIDEO_RECORDING_DEVICE_PREEMPTED) == Status::InUse);
    assert(classify(MF_E_VIDEO_RECORDING_DEVICE_INVALIDATED) == Status::InUse);
    assert(classify(MF_E_VIDEO_DEVICE_LOCKED) == Status::InUse);
    assert(classify(HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION)) == Status::InUse);
    assert(classify(E_FAIL) == Status::Failed);
    assert(std::wstring(message(Status::NoCamera)).find(L"No camera") != std::wstring::npos);
    assert(std::wstring(message(Status::Denied)).find(L"access") != std::wstring::npos);
    assert(std::wstring(message(Status::InUse)).find(L"in use") != std::wstring::npos);
    assert(std::wstring(message(Status::Failed)).find(L"Couldn't") != std::wstring::npos);
}

static void testSettings() {
    assert(!enabledFromSection(L""));
    assert(!enabledFromSection(L"enabled=0"));
    assert(enabledFromSection(L"enabled=1"));
    assert(enabledFromSection(L"Enabled = Yes"));
    assert(enabledFromSection(L"enabled=on"));
    assert(!enabledFromSection(L"other=1"));
    std::wstring section = L"other=1";
    section.push_back(L'\0');
    section += L"enabled=true";
    assert(enabledFromSection(section));
    assert(!enabledFromSection(L"enabled=false"));
}

static bool readAll(const std::wstring& path, std::vector<BYTE>& bytes) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                              nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= (1 << 24);
    if (ok) {
        bytes.resize((size_t)size.QuadPart);
        DWORD read = 0;
        ok = ReadFile(file, bytes.data(), (DWORD)bytes.size(), &read, nullptr) && read == bytes.size();
    }
    CloseHandle(file);
    return ok;
}

static void testPngToTempFile() {
    wchar_t temp[MAX_PATH];
    assert(GetTempPathW(MAX_PATH, temp) > 0);
    std::wstring dir = std::wstring(temp) + L"camera_test_" + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(dir.c_str(), nullptr);

    const std::vector<BYTE> raw = {10, 20, 30, 0, 40, 50, 60, 0, 70, 80, 90, 0, 100, 110, 120, 0};
    Frame frame;
    assert(convertToFrame(raw.data(), 2, 2, 8, false, frame));

    SYSTEMTIME when{};
    when.wYear = 2026;
    when.wMonth = 12;
    when.wDay = 14;
    when.wHour = 13;
    when.wMinute = 14;
    when.wSecond = 15;
    std::wstring path;
    assert(savePng(dir, when, frame, path));
    assert(path == dir + L"\\Camera-20261214-131415.png");

    std::vector<BYTE> png;
    assert(readAll(path, png));
    int width = 0, height = 0;
    assert(clipimage::pngSize(png.data(), png.size(), width, height));
    assert(width == 2 && height == 2);
    std::vector<BYTE> dib;
    assert(clipimage::pngToDib(png.data(), png.size(), dib, width, height));
    assert(width == 2 && height == 2 && dib.size() == sizeof(BITMAPINFOHEADER) + 16);
    const BYTE* pixels = dib.data() + sizeof(BITMAPINFOHEADER);
    // CF_DIB is bottom-up: first stored row is the bottom row; first pixel is (0,0).
    const BYTE* bottomLeft = pixels;
    assert(bottomLeft[0] == 70 && bottomLeft[1] == 80 && bottomLeft[2] == 90);

    // Same-second collision gets -2, then -3.
    std::wstring path2, path3;
    assert(savePng(dir, when, frame, path2));
    assert(path2 == dir + L"\\Camera-20261214-131415-2.png");
    assert(savePng(dir, when, frame, path3));
    assert(path3 == dir + L"\\Camera-20261214-131415-3.png");

    DeleteFileW(path.c_str());
    DeleteFileW(path2.c_str());
    DeleteFileW(path3.c_str());
    RemoveDirectoryW(dir.c_str());
}

int main() {
    assert(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    testFrames();
    testAspectFit();
    testFrameSelection();
    testNaming();
    testErrors();
    testSettings();
    testPngToTempFile();
    CoUninitialize();
    return 0;
}
