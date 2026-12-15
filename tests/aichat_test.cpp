#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/aichat.h"

using namespace aichat;

static std::wstring tempDir() {
    wchar_t dir[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, dir);
    assert(n > 0 && n < MAX_PATH);
    std::wstring path = std::wstring(dir) + L"tinycast-aichat-test-" + std::to_wstring(GetCurrentProcessId());
    ensureDirectory(path);
    return path;
}

static bool anySpan(const std::vector<Span>& spans, const std::wstring& text, const std::wstring& needle, bool bold,
                    bool italic, bool mono, bool codeBlock, int heading, int list) {
    size_t pos = text.find(needle);
    assert(pos != std::wstring::npos);
    int a = (int)pos, b = (int)(pos + needle.size());
    for (const auto& s : spans) {
        if (bold && !s.bold) continue;
        if (italic && !s.italic) continue;
        if (mono && !s.mono) continue;
        if (codeBlock && !s.codeBlock) continue;
        if (heading && s.heading != heading) continue;
        if (list && s.list != list) continue;
        bool startOk = s.start == a || (list && s.start <= a);
        bool endOk = s.end == b || (codeBlock && s.end == b + 1) || (list && s.end >= b);
        if (startOk && endOk && !s.marker) return true;
    }
    return false;
}

static void testTitlesAndIds() {
    assert(titleFrom(L"") == L"New Chat");
    assert(titleFrom(L"   \n\t ") == L"New Chat");
    assert(titleFrom(L"  hello\nworld  ") == L"hello world");
    std::wstring longText(80, L'a');
    auto title = titleFrom(longText);
    assert(title.size() == 60 && title.back() == 0x2026);
    std::wstring id = newId();
    assert(validId(id));
    assert(!validId(L""));
    assert(!validId(L"../escape"));
    assert(!validId(L"a/b"));
    assert(!validId(L"ABC"));
    assert(validId(L"abc-123_x"));
}

static void testStorage() {
    std::wstring dir = tempDir();
    Conversation c;
    c.id = newId();
    c.title = L"Test \"chat\"";
    c.created = 100;
    c.updated = 200;
    c.messages = {{L"user", L"Hello\nworld \u263a", L"complete"},
                  {L"assistant", L"**Bold** and `code`\nline 2", L"complete"}};
    assert(saveConversation(dir, c));

    std::string raw;
    assert(readFileBytes(chatPath(dir, c.id), raw));
    assert(raw.find("Hello\\nworld") != std::string::npos);
    assert(raw.find("\\u263a") == std::string::npos);  // written as UTF-8, not escaped

    auto loaded = loadConversation(dir, c.id);
    assert(loaded && loaded->id == c.id && loaded->title == c.title && loaded->created == 100 &&
           loaded->updated == 200 && loaded->messages.size() == 2);
    assert(loaded->messages[0].text == c.messages[0].text);
    assert(loaded->messages[1].text == c.messages[1].text);
    assert(loaded->messages[1].role == L"assistant" && loaded->messages[1].state == L"complete");

    Conversation older = c;
    older.id = newId();
    older.title = L"Older";
    older.updated = 50;
    older.messages.clear();
    older.messages.push_back({L"user", L"first", L"complete"});
    assert(saveConversation(dir, older));
    auto all = listConversations(dir);
    assert(all.size() == 2 && all[0].id == c.id && all[1].id == older.id);

    // Text with JSON escapes, tabs, backslashes and a surrogate pair survives the round trip.
    c.messages.push_back({L"assistant", L"tab\there \"quote\" back\\slash \U0001F600", L"complete"});
    c.updated = 300;
    assert(saveConversation(dir, c));
    auto again = loadConversation(dir, c.id);
    assert(again && again->messages.back().text == c.messages.back().text);

    // Tool calls and tool results survive saving and loading.
    Conversation withTools;
    withTools.id = newId();
    withTools.title = L"Tools";
    withTools.created = withTools.updated = 400;
    Message assistant{L"assistant", L"Checking", L"complete"};
    assistant.toolCalls = {{L"call_1", L"echo", L"{\"text\":\"hi\"}"}};
    Message result{L"tool", L"echo: hi", L"complete"};
    result.toolCallId = L"call_1";
    result.toolName = L"echo";
    result.toolError = true;
    withTools.messages = {{L"user", L"run", L"complete"}, assistant, result};
    assert(saveConversation(dir, withTools));
    auto loadedTools = loadConversation(dir, withTools.id);
    assert(loadedTools && loadedTools->messages.size() == 3);
    assert(loadedTools->messages[1].toolCalls.size() == 1);
    assert(loadedTools->messages[1].toolCalls[0].id == L"call_1" &&
           loadedTools->messages[1].toolCalls[0].name == L"echo" &&
           loadedTools->messages[1].toolCalls[0].arguments == L"{\"text\":\"hi\"}");
    assert(loadedTools->messages[2].role == L"tool" && loadedTools->messages[2].toolCallId == L"call_1" &&
           loadedTools->messages[2].toolName == L"echo" && loadedTools->messages[2].toolError);
    assert(deleteConversation(dir, withTools.id));

    assert(!loadConversation(dir, L"../bad"));
    assert(!loadConversation(dir, newId()));  // missing file
    assert(parseConversation("{not json}") == std::nullopt);
    assert(parseConversation("{\"id\":\"../x\",\"title\":\"\",\"created\":0,\"updated\":0,\"messages\":[]}") ==
           std::nullopt);

    assert(deleteConversation(dir, older.id));
    assert(!loadConversation(dir, older.id));
    assert(deleteConversation(dir, c.id));
    assert(listConversations(dir).empty());
    RemoveDirectoryW(dir.c_str());
}

static void testCompactPreview() {
    assert(compactPreview(L"  a\n\n b\tc  ", 20) == L"a b c");
    assert(compactPreview(L"abcdef", 6) == L"abcdef");
    assert(compactPreview(L"abcdef", 4) == L"abc\u2026");
    assert(compactPreview(L"   ", 5).empty());
}

static void testMarkdownSpans() {
    std::wstring text =
        L"# Title\n"
        L"Some **bold** and *italic* and `code`.\n"
        L"- first\n"
        L"  - nested\n"
        L"1. ordered\n"
        L"```cpp\n"
        L"int x = 1;\n"
        L"```\n"
        L"---\n"
        L"> quoted\n";
    auto spans = markdownSpans(text);
    assert(anySpan(spans, text, L"# Title", true, false, false, false, 1, 0));
    assert(anySpan(spans, text, L"bold", true, false, false, false, 0, 0));
    assert(anySpan(spans, text, L"italic", false, true, false, false, 0, 0));
    assert(anySpan(spans, text, L"code", false, false, true, false, 0, 0));
    assert(anySpan(spans, text, L"- first", false, false, false, false, 0, 1));
    assert(anySpan(spans, text, L"  - nested", false, false, false, false, 0, 2));
    assert(anySpan(spans, text, L"1. ordered", false, false, false, false, 0, 1));
    assert(anySpan(spans, text, L"int x = 1;", false, false, true, true, 0, 0));
    assert(anySpan(spans, text, L"> quoted", false, true, false, false, 0, 0));

    int markers = 0, boldSpanStart = -1, boldSpanEnd = -1, codeFenceMarkers = 0;
    for (const auto& s : spans) {
        if (s.marker) {
            ++markers;
            if (s.mono && s.codeBlock) ++codeFenceMarkers;
        }
        if (s.bold && !s.marker && s.start == (int)text.find(L"bold") && s.end == (int)text.find(L"bold") + 4) {
            boldSpanStart = s.start;
            boldSpanEnd = s.end;
        }
    }
    assert(markers >= 8 && codeFenceMarkers == 2);
    assert(boldSpanStart >= 0 && boldSpanEnd == boldSpanStart + 4);

    // Nested emphasis and inline code inside a list item.
    std::wstring nested = L"- item with **bold** and `x`\n";
    auto nspans = markdownSpans(nested);
    assert(anySpan(nspans, nested, L"item with **bold** and `x`", false, false, false, false, 0, 1));
    assert(anySpan(nspans, nested, L"bold", true, false, false, false, 0, 0));
    assert(anySpan(nspans, nested, L"x", false, false, true, false, 0, 0));

    // An unclosed fence keeps the rest of the reply monospaced.
    std::wstring unclosed = L"```\nline one\nline two";
    auto uspans = markdownSpans(unclosed);
    assert(anySpan(uspans, unclosed, L"line one", false, false, true, true, 0, 0));
    assert(anySpan(uspans, unclosed, L"line two", false, false, true, true, 0, 0));

    assert(markdownSpans(L"").empty());
    assert(markdownSpans(L"plain text").empty());
}

int main() {
    testTitlesAndIds();
    testStorage();
    testCompactPreview();
    testMarkdownSpans();
    std::printf("aichat tests passed\n");
    return 0;
}
