// Pure logic tests for the icon helper protocol: framing, request/reply validation and binary pixels.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include "../src/iconpipe.h"
#include "../src/iconworker.h"  // compile check: the helper side must stay warning-free
#include "../src/iconsource.h"  // compile check: the palette client must stay warning-free

using namespace iconpipe;

static void requests() {
    Request r;
    std::string frame;

    assert(encodeRequest(L"C:\\Windows\\notepad.exe", 48, frame));
    Parser p;
    p.append(frame.data(), frame.size());
    Frame f;
    assert(p.next(f) == 1 && f.type == Type::Request);
    assert(decodeRequest(f, r) && r.name == L"C:\\Windows\\notepad.exe" && r.size == 48);
    assert(p.next(f) == 0 && !p.pending());

    assert(encodeRequest(L"shell:AppsFolder\\Microsoft.WindowsNotepad_8wekyb3d8bbwe!App", 20, frame));
    Parser p2;
    p2.append(frame.data(), frame.size());
    assert(p2.next(f) == 1 && decodeRequest(f, r));
    assert(r.name == L"shell:AppsFolder\\Microsoft.WindowsNotepad_8wekyb3d8bbwe!App" && r.size == 20);

    assert(encodeRequest(L"C:\\Users\\Jos\u00E9\\files\\\u6587\u4EF6.txt", kMaxDim, frame));
    Parser p3;
    p3.append(frame.data(), frame.size());
    assert(p3.next(f) == 1 && decodeRequest(f, r));
    assert(r.name == L"C:\\Users\\Jos\u00E9\\files\\\u6587\u4EF6.txt" && r.size == kMaxDim);

    // Boundary validation on encode.
    assert(!encodeRequest(L"", 48, frame));
    assert(!encodeRequest(L"C:\\x", 0, frame));
    assert(!encodeRequest(L"C:\\x", kMaxDim + 1, frame));
    std::wstring tooLong(kMaxNameBytes + 1, L'a');
    assert(!encodeRequest(tooLong, 48, frame));

    // Boundary validation on decode.
    Frame bad;
    bad.type = Type::Request;
    bad.payload = std::string(4, '\0');  // size 0, no name
    assert(!decodeRequest(bad, r));
    bad.payload = std::string(4, '\0');
    bad.payload[0] = 48;
    assert(!decodeRequest(bad, r));  // empty name
    bad.payload.assign(4, '\0');
    write32(bad.payload.data(), kMaxDim + 1);
    bad.payload.push_back('x');
    assert(!decodeRequest(bad, r));
    bad.payload = std::string(4 + kMaxNameBytes + 1, 'x');
    bad.payload[0] = 48;
    assert(!decodeRequest(bad, r));
    bad.type = Type::Failed;
    bad.payload.clear();
    assert(!decodeRequest(bad, r));
}

static void iconsAndFailures() {
    const uint32_t w = 3, h = 2;
    std::string pixels((size_t)w * h * 4, '\0');
    for (size_t i = 0; i < pixels.size(); ++i) pixels[i] = (char)(uint8_t)(i * 37 + 11);
    pixels[0] = '\0';
    pixels[1] = static_cast<char>(0xFFu);
    pixels[2] = '\n';
    const std::string frame = encodeIcon(w, h, pixels.data(), pixels.size());
    assert(!frame.empty());

    Parser p;
    p.append(frame.data(), frame.size());
    Frame f;
    assert(p.next(f) == 1 && f.type == Type::Icon);
    uint32_t outW = 0, outH = 0;
    const char* outPixels = nullptr;
    size_t outBytes = 0;
    assert(decodeIcon(f, outW, outH, outPixels, outBytes));
    assert(outW == w && outH == h && outBytes == pixels.size());
    assert(memcmp(outPixels, pixels.data(), pixels.size()) == 0);
    assert(p.next(f) == 0 && !p.pending());

    // Max payload fits exactly.
    std::string big((size_t)kMaxDim * kMaxDim * 4, (char)0x5A);
    const std::string bigFrame = encodeIcon(kMaxDim, kMaxDim, big.data(), big.size());
    assert(bigFrame.size() == kHeaderSize + kMaxPayload);
    Parser pb;
    pb.append(bigFrame.data(), bigFrame.size());
    assert(pb.next(f) == 1 && decodeIcon(f, outW, outH, outPixels, outBytes));
    assert(outW == kMaxDim && outH == kMaxDim && outBytes == big.size());

    // Reject impossible dimensions and mismatched pixel byte counts.
    assert(encodeIcon(0, 1, pixels.data(), pixels.size()).empty());
    assert(encodeIcon(1, 0, pixels.data(), pixels.size()).empty());
    assert(encodeIcon(kMaxDim + 1, 1, pixels.data(), pixels.size()).empty());
    assert(encodeIcon(w, h, pixels.data(), pixels.size() - 1).empty());
    assert(encodeIcon(w, h, nullptr, pixels.size()).empty());
    Frame bad;
    bad.type = Type::Icon;
    bad.payload.assign(8, '\0');
    assert(!decodeIcon(bad, outW, outH, outPixels, outBytes));  // zero dimensions
    bad.payload.assign(7, '\0');
    assert(!decodeIcon(bad, outW, outH, outPixels, outBytes));
    bad.payload = std::string(8 + 4 * 3 * 2 - 1, '\0');
    bad.payload[0] = 3;
    bad.payload[4] = 2;
    assert(!decodeIcon(bad, outW, outH, outPixels, outBytes));
    bad.payload.resize(8 + 4 * 3 * 2);
    bad.payload[0] = 3;
    bad.payload[4] = 2;
    bad.payload[5] = 1;  // height 258 -> wrong byte count for this payload
    assert(!decodeIcon(bad, outW, outH, outPixels, outBytes));

    const std::string failed = encodeFailed(0x80004005u);
    Parser pf;
    pf.append(failed.data(), failed.size());
    assert(pf.next(f) == 1 && f.type == Type::Failed);
    uint32_t code = 0;
    assert(decodeFailed(f, code) && code == 0x80004005u);
    Frame badFailed;
    badFailed.type = Type::Failed;
    badFailed.payload = "abc";
    assert(!decodeFailed(badFailed, code));
    badFailed.type = Type::Icon;
    assert(!decodeFailed(badFailed, code));
}

static void framing() {
    Request r;
    std::string req, icon, fail;
    assert(encodeRequest(L"shell:AppsFolder\\App!Id", 32, req));
    const std::string pixels(16, 'x');
    icon = encodeIcon(2, 2, pixels.data(), pixels.size());
    fail = encodeFailed(0x80070002u);
    const std::string stream = req + icon + fail;

    // Concatenated frames fed one byte at a time decode in order, including binary pixel data.
    Parser p;
    Frame f;
    size_t decoded = 0;
    for (char c : stream) {
        p.append(&c, 1);
        while (p.next(f) == 1) {
            if (decoded == 0) assert(f.type == Type::Request && decodeRequest(f, r) && r.size == 32);
            if (decoded == 1) assert(f.type == Type::Icon);
            if (decoded == 2) assert(f.type == Type::Failed);
            ++decoded;
        }
    }
    assert(decoded == 3);
    assert(!p.pending());

    // Unknown frame type and oversized length are protocol errors and stay failed.
    std::string unknown = encode(Type::Request, "");
    unknown[0] = 0;
    Parser pu;
    pu.append(unknown.data(), unknown.size());
    assert(pu.next(f) == -1 && pu.failed() && pu.next(f) == -1);
    std::string oversized = encode(Type::Request, "");
    write32(oversized.data() + 1, (uint32_t)(kMaxPayload + 1));
    Parser po;
    po.append(oversized.data(), oversized.size());
    assert(po.next(f) == -1 && po.failed());

    // Partial frames left at EOF are distinguishable from an empty stream.
    Parser pp;
    assert(!pp.pending());
    pp.append(stream.data(), 3);
    assert(pp.pending() && pp.next(f) == 0);
    const std::string partial = encode(Type::Icon, "abcdef");
    Parser ppPayload;
    ppPayload.append(partial.data(), 7);
    assert(ppPayload.pending() && ppPayload.next(f) == 0);
    ppPayload.append(partial.data() + 7, partial.size() - 7);
    assert(ppPayload.next(f) == 1 && f.type == Type::Icon && f.payload == "abcdef");
    assert(!ppPayload.pending());
}

static void premultiply() {
    std::string straight("\xff\x80\x00\x80" "\x10\x20\x30\xff", 8);  // half-alpha pixel, opaque pixel
    iconworker::detail::premultiplyIfStraight(straight);
    assert(straight == std::string("\x80\x40\x00\x80" "\x10\x20\x30\xff", 8));
    std::string pre("\x40\x20\x00\x80", 4);  // already premultiplied: left alone
    iconworker::detail::premultiplyIfStraight(pre);
    assert(pre == std::string("\x40\x20\x00\x80", 4));
}

static void scale() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::string px;
    for (int i = 0; i < 48 * 48; ++i) px += std::string("\x00\x00\xff\xff", 4);  // opaque red
    uint32_t w = 48, h = 48;
    assert(iconworker::detail::scaleTo(px, w, h, 20) && w == 20 && h == 20 && px.size() == 20 * 20 * 4);
    assert(px.substr(0, 4) == std::string("\x00\x00\xff\xff", 4));
    CoUninitialize();
}

int main() {
    premultiply();
    scale();
    requests();
    iconsAndFailures();
    framing();
    std::puts("icon_test: all passed");
    return 0;
}
