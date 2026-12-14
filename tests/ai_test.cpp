#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/ai.h"

using namespace ai;

static std::wstring tempPath(const wchar_t* name) {
    wchar_t dir[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, dir);
    assert(n > 0 && n < MAX_PATH);
    return std::wstring(dir) + name;
}

static std::string joinDeltas(const std::vector<std::wstring>& deltas) {
    std::string out;
    for (const auto& d : deltas) out += toUtf8(d);
    return out;
}

static void testRequestBodies() {
    Request openai;
    openai.system = L"Be brief";
    openai.model = L"gpt-4o-mini";
    openai.messages = {{L"user", L"Hi \"there\"\n"}, {L"assistant", L"Hello"}};
    std::string body = requestBody(Provider::OpenAICompatible, openai);
    assert(body ==
           "{\"model\":\"gpt-4o-mini\",\"stream\":true,\"messages\":[{\"role\":\"system\",\"content\":\"Be brief\"},"
           "{\"role\":\"user\",\"content\":\"Hi \\\"there\\\"\\n\"},{\"role\":\"assistant\",\"content\":\"Hello\"}]}");

    Request noSystem;
    noSystem.model = L"local";
    noSystem.messages = {{L"user", L"hi"}};
    assert(requestBody(Provider::OpenAICompatible, noSystem) ==
           "{\"model\":\"local\",\"stream\":true,\"messages\":[{\"role\":\"user\",\"content\":\"hi\"}]}");

    Request anthropic;
    anthropic.system = L"Reply in French";
    anthropic.model = L"claude-sonnet-4-5";
    anthropic.messages = {{L"user", L"Hello"}, {L"system", L"Also be polite"}, {L"assistant", L"Bonjour"}};
    std::string abody = requestBody(Provider::Anthropic, anthropic);
    assert(abody.find("\"model\":\"claude-sonnet-4-5\"") != std::string::npos);
    assert(abody.find("\"max_tokens\":32000") != std::string::npos);
    assert(abody.find("\"stream\":true") != std::string::npos);
    assert(abody.find("\"system\":\"Reply in French\\n\\nAlso be polite\"") != std::string::npos);
    assert(abody.find("{\"role\":\"user\",\"content\":\"Hello\"},{\"role\":\"assistant\",\"content\":\"Bonjour\"}") !=
           std::string::npos);
    assert(abody.find("Also be polite\",\"content") == std::string::npos);

    // Blank messages are dropped rather than sent as an empty turn.
    Request blank;
    blank.model = L"m";
    blank.messages = {{L"user", L"  "}, {L"user", L"real"}};
    assert(requestBody(Provider::Anthropic, blank).find("\"content\":\"real\"") != std::string::npos);
    assert(requestBody(Provider::OpenAICompatible, blank).find("\"content\":\"real\"") != std::string::npos);
}

static void testEndpoints() {
    assert(endpointUrl(Provider::OpenAICompatible, L"") == L"https://api.openai.com/v1/chat/completions");
    assert(endpointUrl(Provider::OpenAICompatible, L"https://api.openai.com/v1/") ==
           L"https://api.openai.com/v1/chat/completions");
    assert(endpointUrl(Provider::OpenAICompatible, L"http://localhost:11434/v1") ==
           L"http://localhost:11434/v1/chat/completions");
    assert(endpointUrl(Provider::OpenAICompatible, L"https://x/v1/chat/completions") ==
           L"https://x/v1/chat/completions");
    assert(endpointUrl(Provider::Anthropic, L"") == L"https://api.anthropic.com/v1/messages");
    assert(endpointUrl(Provider::Anthropic, L"https://api.anthropic.com/") ==
           L"https://api.anthropic.com/v1/messages");
    assert(endpointUrl(Provider::Anthropic, L"https://proxy/v1/messages") == L"https://proxy/v1/messages");

    URL_COMPONENTS uc{};
    std::wstring host, target, error;
    assert(crackEndpoint(L"http://localhost:11434/v1/chat/completions", uc, host, target, error));
    assert(host == L"localhost" && target == L"/v1/chat/completions");
    assert(!crackEndpoint(L"http://example.com/v1", uc, host, target, error));
    assert(error == L"Remote AI providers require an HTTPS base URL.");
    assert(!crackEndpoint(L"ftp://localhost/v1", uc, host, target, error));
    assert(!crackEndpoint(L"", uc, host, target, error));
}

static void testSettings() {
    Config c;
    c.enabled = true;
    c.provider = Provider::Anthropic;
    std::wstring section;
    for (const wchar_t* line : {L"enabled=0", L"provider=anthropic", L"model=claude-x", L"base URL=bad",
                                L"baseUrl= https://proxy ", L"apiKey=secret"}) {
        section += line;
        section += L'\0';
    }
    section += L'\0';
    parseSettings(section, c);
    assert(!c.enabled);
    assert(c.provider == Provider::Anthropic);
    assert(c.model == L"claude-x");
    assert(c.baseUrl == L"https://proxy");
    assert(c.apiKey.empty());  // apiKey is never read from settings.ini
    parseSettings(L"enabled=yes\n", c);
    assert(c.enabled && c.provider == Provider::OpenAICompatible);
    assert(c.baseUrl == L"https://api.openai.com/v1");
    assert(parseProvider(L"OpenAI-Compatible") == Provider::OpenAICompatible);
    assert(parseProvider(L" Anthropic ") == Provider::Anthropic);
    std::wstring local;
    for (const wchar_t* line : {L"provider=openai", L"model=local", L"baseUrl=http://localhost:11434/v1"}) {
        local += line;
        local += L'\0';
    }
    parseSettings(local, c);
    assert(c.baseUrl == L"http://localhost:11434/v1" && c.model == L"local");
}

static void testSSEParser() {
    SSEParser parser;
    auto first = parser.feed("data: hel");
    assert(first.empty());
    auto second = parser.feed("lo\n\n");
    assert(second.size() == 1 && second[0] == "hello");
    auto third = parser.feed(": keepalive\r\n\r\ndata:one\ndata: two\r\n\r\n");
    assert(third.size() == 1 && third[0] == "one\ntwo");
    auto fourth = parser.feed("event: x\ndata: tail");
    assert(fourth.empty());
    auto last = parser.finish();
    assert(last.size() == 1 && last[0] == "tail");
    assert(parser.feed("data:no-space\n\n") == std::vector<std::string>{"no-space"});
    assert(parser.feed("data\n\n") == std::vector<std::string>{""});
    assert(parser.feed(": only comment\n\n").empty());
}

static void testOpenAIDecoder() {
    // Recorded-shape OpenAI chat completions stream, split at odd byte boundaries.
    const std::string fixture =
        "data: {\"id\":\"chatcmpl-1\",\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\"}}]}\n\n"
        "data: {\"id\":\"chatcmpl-1\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"Hel\"}}]}\n\n"
        "data: {\"id\":\"chatcmpl-1\",\"choices\":[{\"index\":0,\"delta\":{\"content\":\"lo \\u263a\"}}]}\n\n"
        "data: {\"id\":\"chatcmpl-1\",\"choices\":[],\"usage\":{\"prompt_tokens\":3,\"completion_tokens\":2}}\n\n"
        "data: [DONE]\n\n";
    Decoder decoder(Provider::OpenAICompatible);
    std::vector<std::wstring> deltas;
    std::wstring error;
    for (size_t i = 0; i < fixture.size(); i += 7) {
        assert(decoder.feed(fixture.data() + i, (std::min)((size_t)7, fixture.size() - i), deltas, error));
    }
    assert(error.empty() && decoder.isTerminal());
    assert(joinDeltas(deltas) == "Hello \xe2\x98\xba");
    std::vector<std::wstring> more;
    assert(decoder.feed("data: {\"choices\":[{\"delta\":{\"content\":\"ignored\"}}]}\n\n", more, error));
    assert(more.empty());

    // A 200 response can carry an error payload; the provider message is kept.
    const std::string errFixture =
        "data: {\"error\":{\"message\":\"upstream rate limit\"}}\n\n";
    Decoder errDecoder(Provider::OpenAICompatible);
    std::vector<std::wstring> ed;
    std::wstring err;
    for (char c : errFixture) {
        if (!errDecoder.feed(&c, 1, ed, err)) break;
    }
    assert(errDecoder.isTerminal());
    assert(err == L"upstream rate limit");

    Decoder malformed(Provider::OpenAICompatible);
    assert(!malformed.feed("data: not json\n\n", ed, err));
    assert(malformed.isTerminal() && err == L"The provider returned malformed streaming data.");
}

static void testAnthropicDecoder() {
    // Recorded-shape Anthropic Messages stream.
    const std::string fixture =
        "event: message_start\n"
        "data: {\"type\":\"message_start\",\"message\":{\"id\":\"msg_1\",\"usage\":{\"input_tokens\":4}}}\n\n"
        "event: content_block_start\n"
        "data: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
        "event: ping\n"
        "data: {\"type\":\"ping\"}\n\n"
        "event: content_block_delta\n"
        "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"Hi\"}}\n\n"
        "event: content_block_delta\n"
        "data: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\" there\"}}\n\n"
        "event: content_block_stop\n"
        "data: {\"type\":\"content_block_stop\",\"index\":0}\n\n"
        "event: message_delta\n"
        "data: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"end_turn\"},\"usage\":{\"output_tokens\":2}}\n\n"
        "event: message_stop\n"
        "data: {\"type\":\"message_stop\"}\n\n";
    Decoder decoder(Provider::Anthropic);
    std::vector<std::wstring> deltas;
    std::wstring error;
    for (size_t i = 0; i < fixture.size(); i += 11) {
        assert(decoder.feed(fixture.data() + i, (std::min)((size_t)11, fixture.size() - i), deltas, error));
    }
    assert(error.empty() && decoder.isTerminal());
    assert(joinDeltas(deltas) == "Hi there");

    Decoder errDecoder(Provider::Anthropic);
    std::vector<std::wstring> ed;
    std::wstring err;
    const std::string errFixture =
        "event: error\ndata: {\"type\":\"error\",\"error\":{\"type\":\"authentication_error\","
        "\"message\":\"invalid x-api-key\"}}\n\n";
    assert(!errDecoder.feed(errFixture, ed, err));
    assert(errDecoder.isTerminal() && err == L"invalid x-api-key");

    Decoder malformed(Provider::Anthropic);
    assert(!malformed.feed("data: {\"type\":\"content_block_delta\"\n\n", ed, err));
    assert(malformed.isTerminal() && err == L"The provider returned malformed streaming data.");
}

static void testStatusDescription() {
    assert(statusDescription(401, L"", "{\"error\":{\"message\":\"bad key sk-1234567890\"}}", L"sk-1234567890") ==
           L"API key rejected - check it in Settings.\n\nbad key [redacted]");
    assert(statusDescription(429, L"12", "", L"") == L"Rate limit reached - retry after 12 seconds.");
    assert(statusDescription(429, L"", "", L"") == L"Rate limit reached - try again later.");
    assert(statusDescription(503, L"", "", L"") == L"The provider is temporarily unavailable (HTTP 503).");
    assert(statusDescription(400, L"", "{\"error\":\"bad request\"}", L"") ==
           L"The provider rejected the model or request (HTTP 400).\n\nbad request");
}

static void testDpapiRoundTrip() {
    std::wstring path = tempPath(L"tinycast-ai-test-keys.bin");
    DeleteFileW(path.c_str());
    DeleteFileW((path + L".tmp").c_str());
    std::map<std::wstring, std::wstring> keys;
    keys[L"openai-compatible"] = L"sk-test-secret-value-123456";
    keys[L"anthropic"] = L"sk-ant-test-987654";
    assert(storeKeys(path, keys));
    // The file must not hold the plaintext key.
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    assert(h != INVALID_HANDLE_VALUE);
    std::string raw;
    char buf[4096];
    DWORD got = 0;
    while (ReadFile(h, buf, sizeof buf, &got, nullptr) && got) raw.append(buf, got);
    CloseHandle(h);
    assert(raw.size() > 8 && raw.compare(0, 4, "TCK1") == 0);
    assert(raw.find("sk-test-secret-value-123456") == std::string::npos);
    auto loaded = loadKeys(path);
    assert(loaded == keys);
    assert(storedKey(path, L"anthropic") == L"sk-ant-test-987654");
    assert(storedKey(path, L"missing").empty());
    assert(setStoredKey(path, L"openai-compatible", L"sk-new-key-abcdef"));
    assert(storedKey(path, L"openai-compatible") == L"sk-new-key-abcdef");
    assert(storedKey(path, L"anthropic") == L"sk-ant-test-987654");
    assert(setStoredKey(path, L"anthropic", L""));
    assert(storedKey(path, L"anthropic").empty());
    // A corrupt file fails closed instead of returning garbage.
    HANDLE bad = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    assert(bad != INVALID_HANDLE_VALUE);
    DWORD wrote = 0;
    WriteFile(bad, "TCK1garbage", 11, &wrote, nullptr);
    CloseHandle(bad);
    assert(loadKeys(path).empty());
    DeleteFileW(path.c_str());
    DeleteFileW((path + L".tmp").c_str());
    assert(loadKeys(path).empty());
}

int main() {
    testRequestBodies();
    testEndpoints();
    testSettings();
    testSSEParser();
    testOpenAIDecoder();
    testAnthropicDecoder();
    testStatusDescription();
    testDpapiRoundTrip();
    std::printf("ai tests passed\n");
    return 0;
}
