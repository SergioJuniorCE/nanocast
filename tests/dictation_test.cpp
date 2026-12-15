// Pure logic tests for dictation: upstream formatter, partial/final assembly, settings and error mapping.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include "../src/dictation.h"
#include "../src/dictationsource.h"  // compile check: the palette-side helper client must stay warning-free
#include "../src/dictationworker.h"  // compile check: the raw WinRT header must stay warning-free
#include "../src/dictationui.h"      // compile check: the GDI indicator header must stay warning-free

using namespace dictation;

static Context ctx(const std::wstring& before, const std::wstring& after = L"") {
    return Context::from(before, after);
}

static std::wstring section(const std::wstring& a, const std::wstring& b = L"") {
    std::wstring out = a;
    out.push_back(L'\0');
    if (!b.empty()) {
        out += b;
        out.push_back(L'\0');
    }
    return out;
}

static void formatting() {
    assert(formatText(L"  hello world  ", nullptr) == L"hello world");

    Context empty = ctx(L"");
    assert(formatText(L"  hello  ", &empty) == L"Hello");
    assert(formatText(L"hello", &empty) == L"Hello");
    assert(formatText(L"hello", &empty, false) == L"hello");
    assert(formatText(L"", &empty).empty());
    assert(formatText(L"   ", &empty).empty());
    assert(formatText(L"H\u00E9llo", &empty) == L"H\u00E9llo");  // non-ASCII stays as is in the C locale

    Context mid = ctx(L"hello ");
    assert(formatText(L"World", &mid) == L"world");
    assert(formatText(L"WORLD", &mid) == L"wORLD");  // upstream replaces only the first character
    assert(formatText(L"WORLD", &mid, false) == L"WORLD");

    Context touching = ctx(L"hello");
    assert(formatText(L"world", &touching) == L" world");

    Context sentence = ctx(L"Hi!");
    assert(formatText(L"there", &sentence) == L" There");
    Context question = ctx(L"Really?");
    assert(formatText(L"yes", &question) == L" Yes");
    Context periodic = ctx(L"Done.");
    assert(formatText(L"next", &periodic) == L" Next");

    Context paragraph = ctx(L"line\n");
    assert(formatText(L"next", &paragraph) == L"Next");
    Context paragraphMid = ctx(L"line\n  ");
    assert(formatText(L"next", &paragraphMid) == L"Next");
    Context laterParagraph = ctx(L"old line\nnew ");
    assert(formatText(L"next", &laterParagraph) == L"next");

    Context open = ctx(L"(");
    assert(formatText(L"word", &open) == L"word");  // no space after an opener; '(' is not sentence punctuation
    Context openQuote = ctx(L"\"");
    assert(formatText(L"word", &openQuote) == L"word");
    Context openDash = ctx(L"-");
    assert(formatText(L"word", &openDash) == L"word");

    Context beforePunct = ctx(L"hello");
    assert(formatText(L", there", &beforePunct) == L", there");
    assert(formatText(L". there", &beforePunct) == L". there");
    assert(formatText(L"; there", &beforePunct) == L"; there");

    Context followingWord = ctx(L"", L"next");
    assert(formatText(L"hello", &followingWord) == L"Hello ");
    Context followingPunct = ctx(L"", L",");
    assert(formatText(L"hello", &followingPunct) == L"Hello");
    Context followingSpace = ctx(L"", L" next");
    assert(formatText(L"hello", &followingSpace) == L"Hello");

    Context both = ctx(L"say", L"please");
    assert(formatText(L"hello", &both) == L" hello ");
}

static void echo() {
    assert(stripEcho(L"", L"hello") == L"");
    assert(stripEcho(L"hello", L"") == L"hello");
    assert(stripEcho(L"world", L"hello world") == L"");
    assert(stripEcho(L"world again", L"hello world") == L" again");
    assert(stripEcho(L"World, again", L"hello world") == L" again");
    assert(stripEcho(L"one two three", L"zero one two three") == L"");
    assert(stripEcho(L"x one two three", L"zero one two three") == L"");
    assert(stripEcho(L"a b c", L"a b c") == L"");
    assert(stripEcho(L"brand new", L"hello world") == L"brand new");
    // Only the last eight words of the previous text count.
    assert(stripEcho(L"first", L"first 2 3 4 5 6 7 8 9") == L"first");
    assert(stripEcho(L"9", L"first 2 3 4 5 6 7 8 9") == L"");
}

static void settingsParsing() {
    Settings defaults = parseSettings(L"");
    assert(!defaults.enabled && defaults.language.empty());

    Settings off = parseSettings(section(L"enabled=0"));
    assert(!off.enabled && off.language.empty());
    Settings on = parseSettings(section(L"enabled=1", L"language=fr-FR"));
    assert(on.enabled && on.language == L"fr-FR");
    assert(parseSettings(section(L"Enabled = YES")).enabled);
    assert(parseSettings(section(L"enabled=on")).enabled);
    assert(parseSettings(section(L"enabled=true")).enabled);
    assert(!parseSettings(section(L"enabled=0")).enabled);
    assert(parseSettings(section(L"language= de-DE ")).language == L"de-DE");
    assert(parseSettings(section(L"other=1", L"language=")).language.empty());
}

static void transcript() {
    Session s;
    assert(s.start());
    assert(s.phase == Phase::Starting);
    assert(!s.start());
    s.started();
    assert(s.phase == Phase::Listening);

    s.hypothesis(L"  hel  ");
    assert(s.partialText == L"hel");
    assert(s.displayText() == L"hel");
    assert(s.result(L"hello"));
    assert(s.finalText == L"hello");
    assert(s.partialText.empty());

    s.hypothesis(L"wor");
    assert(s.displayText() == L"hello wor");
    assert(s.result(L"world"));
    assert(s.finalText == L"hello world");
    assert(s.partialText.empty());

    assert(s.result(L"Again."));
    assert(s.finalText == L"hello world again.");
    assert(s.finish());
    assert(s.phase == Phase::Stopping);
    assert(!s.finish());
    assert(s.result(L"Done"));
    assert(s.finalText == L"hello world again. Done");
    assert(s.completeStatus(0));
    assert(s.phase == Phase::Finished && s.error == Error::None);
    assert(s.displayText() == L"hello world again. Done");
    assert(!s.result(L"late"));
    assert(!s.completeStatus(0));
}

static void finishDuringStartAndCancel() {
    Session early;
    assert(early.start());
    assert(early.finish());
    assert(early.phase == Phase::Stopping);
    early.started();
    assert(early.phase == Phase::Stopping);
    assert(early.result(L"hi"));
    assert(early.completeStatus(0));
    assert(early.phase == Phase::Finished && early.finalText == L"hi");

    Session cancelled;
    assert(cancelled.start());
    cancelled.started();
    assert(cancelled.result(L"hello"));
    cancelled.hypothesis(L"part");
    assert(cancelled.cancel());
    assert(cancelled.phase == Phase::Cancelled && cancelled.error == Error::Cancelled);
    assert(cancelled.finalText.empty() && cancelled.displayText().empty());
    assert(!cancelled.result(L"late"));
    assert(!cancelled.completeStatus(0));
    assert(!cancelled.cancel());

    Session failed;
    assert(failed.start());
    failed.started();
    assert(failed.result(L"hello"));
    assert(failed.completeStatus(10));
    assert(failed.phase == Phase::Error && failed.error == Error::NoMicrophone);
    assert(failed.finalText == L"hello");  // main discards text on Error

    Session hresult;
    assert(hresult.start());
    assert(hresult.fail(0x80045509u));
    assert(hresult.phase == Phase::Error && hresult.error == Error::OnlineSpeechOff);

    Session userCanceled;
    assert(userCanceled.start());
    userCanceled.started();
    assert(userCanceled.completeStatus(5));
    assert(userCanceled.phase == Phase::Cancelled && userCanceled.error == Error::Cancelled);
}

static void errorMapping() {
    assert(errorFromHresult(0x80045509u) == Error::OnlineSpeechOff);
    assert(errorFromHresult(0x80070005u) == Error::MicrophoneDenied);
    assert(errorFromHresult(0xC00DABE0u) == Error::NoMicrophone);
    assert(errorFromHresult(0x80045078u) == Error::NoMicrophone);
    assert(errorFromHresult(0x8004503Au) == Error::LanguageNotInstalled);
    assert(errorFromHresult(0x80045059u) == Error::LanguageNotInstalled);
    assert(errorFromHresult(0x80045077u) == Error::LanguageNotInstalled);
    assert(errorFromHresult(0x80072EE7u) == Error::Network);
    assert(errorFromHresult(0x80072F8Fu) == Error::Network);
    assert(errorFromHresult(0x80004005u) == Error::Generic);

    assert(errorFromStatus(0) == Error::None);
    assert(errorFromStatus(1) == Error::LanguageNotInstalled);
    assert(errorFromStatus(2) == Error::LanguageNotInstalled);
    assert(errorFromStatus(5) == Error::Cancelled);
    assert(errorFromStatus(6) == Error::Generic);
    assert(errorFromStatus(9) == Error::Network);
    assert(errorFromStatus(10) == Error::NoMicrophone);

    assert(message(Error::None).empty());
    assert(message(Error::Cancelled).empty());
    const dictation::Error cases[] = {dictation::Error::OnlineSpeechOff, dictation::Error::MicrophoneDenied,
                                      dictation::Error::NoMicrophone, dictation::Error::LanguageNotInstalled,
                                      dictation::Error::Network, dictation::Error::Generic};
    for (size_t i = 0; i < std::size(cases); ++i) {
        assert(!message(cases[i]).empty());
        for (size_t j = i + 1; j < std::size(cases); ++j) assert(message(cases[i]) != message(cases[j]));
    }
    assert(message(Error::OnlineSpeechOff).find(L"Online speech recognition") != std::wstring::npos);
    assert(message(Error::MicrophoneDenied).find(L"Microphone") != std::wstring::npos);
    assert(message(Error::NoMicrophone).find(L"microphone") != std::wstring::npos);
    assert(message(Error::LanguageNotInstalled).find(L"language") != std::wstring::npos);
}

static void framingParsing() {
    using namespace dictationpipe;

    const std::wstring spoken = L"Hello \u2014 world\nsecond line";
    const std::string textFrame = encodeText(Type::Hypothesis, spoken);
    Parser p;
    p.append(textFrame.data(), textFrame.size());
    Frame f;
    assert(p.next(f) == 1);
    assert(f.type == Type::Hypothesis && wide(f.payload) == spoken);
    assert(p.next(f) == 0);

    const std::string emptyFrame = encode(Type::Started, "");
    Parser pe;
    pe.append(emptyFrame.data(), emptyFrame.size());
    assert(pe.next(f) == 1);
    assert(f.type == Type::Started && f.payload.empty());

    const std::string intFrame = encodeInt(Type::Completed, 0xC00DABE0u);
    Parser pi;
    pi.append(intFrame.data(), intFrame.size());
    assert(pi.next(f) == 1);
    assert(f.type == Type::Completed);
    uint32_t value = 0;
    assert(payloadInt(f, value) && value == 0xC00DABE0u);
    Frame wrongSize;
    wrongSize.payload = "abc";
    assert(!payloadInt(wrongSize, value));

    // Concatenated frames fed one byte at a time must decode in order.
    const std::string stream = encode(Type::Start, "") + encodeText(Type::Hypothesis, L"a\nb") +
                               encodeInt(Type::Result, 123) + encodeText(Type::Result, L"done");
    Parser ps;
    size_t decoded = 0;
    for (char c : stream) {
        ps.append(&c, 1);
        while (ps.next(f) == 1) ++decoded;
    }
    assert(decoded == 4);
    Parser ps2;
    ps2.append(stream.data(), stream.size());
    assert(ps2.next(f) == 1 && f.type == Type::Start);
    assert(ps2.next(f) == 1 && f.type == Type::Hypothesis && wide(f.payload) == L"a\nb");
    assert(ps2.next(f) == 1 && f.type == Type::Result);
    assert(payloadInt(f, value) && value == 123);
    assert(ps2.next(f) == 1 && f.type == Type::Result && wide(f.payload) == L"done");
    assert(ps2.next(f) == 0);

    // Unknown type and oversized length are protocol errors and stay failed.
    std::string unknown = encode(Type::Started, "");
    unknown[0] = 0;
    Parser pu;
    pu.append(unknown.data(), unknown.size());
    assert(pu.next(f) == -1 && pu.failed() && pu.next(f) == -1);
    std::string oversized = encode(Type::Started, "");
    oversized[1] = 0x01;
    oversized[2] = 0x00;
    oversized[3] = 0x40;
    oversized[4] = 0x00;
    Parser po;
    po.append(oversized.data(), oversized.size());
    assert(po.next(f) == -1 && po.failed());

    // Partial frames left at EOF are distinguishable from an empty stream.
    Parser pp;
    assert(!pp.pending());
    pp.append(stream.data(), 3);
    assert(pp.pending());
    assert(pp.next(f) == 0);
    Parser ppHeader;
    ppHeader.append(stream.data(), stream.size());
    while (ppHeader.next(f) == 1) {
    }
    assert(!ppHeader.pending());
    const std::string partialPayload = encodeText(Type::Hypothesis, L"abc");
    Parser ppPayload;
    ppPayload.append(partialPayload.data(), 6);
    assert(ppPayload.pending() && ppPayload.next(f) == 0);
    ppPayload.append(partialPayload.data() + 6, partialPayload.size() - 6);
    assert(ppPayload.next(f) == 1 && f.type == Type::Hypothesis && wide(f.payload) == L"abc");
    assert(!ppPayload.pending());

    assert(utf8(L"").empty());
    assert(wide("").empty());
}

int main() {
    formatting();
    echo();
    settingsParsing();
    transcript();
    finishDuringStartAndCancel();
    errorMapping();
    framingParsing();
    std::puts("dictation_test: all passed");
    return 0;
}
