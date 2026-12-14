#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>
#include "../src/mcp.h"

using namespace mcp;

int main() {
    // JSON parsing, UTF-8 and serialization round trip.
    Json parsed;
    assert(parseJson(
        "{\"a\":1,\"b\":\"x\\n\\u00e9" "\\ud83d" "\\ude00\",\"c\":[true,null,-2.5e3],\"d\":{\"k\":\"v\"}}", parsed));
    assert(parsed.type == Json::Type::Object);
    assert(parsed.get("a") && parsed.get("a")->number == "1");
    assert(parsed.get("b")->string == "x\n\xc3\xa9\xf0\x9f\x98\x80");
    assert(parsed.get("c")->array.size() == 3 && parsed.get("c")->array[2].number == "-2.5e3");
    Json reparsed;
    assert(parseJson(serializeJson(parsed), reparsed));
    assert(serializeJson(reparsed) == serializeJson(parsed));
    assert(toWide(toUtf8(L"hello")) == L"hello");
    assert(!parseJson("{", parsed));
    assert(!parseJson("{} trailing", parsed));

    // JSON-RPC framing: params optional, newline only when asked.
    assert(requestJson(1, "initialize", "{\"capabilities\":{}}") ==
           "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"capabilities\":{}}}");
    assert(requestJson(2, "tools/list", "", true) == "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\"}\n");
    assert(notificationJson("notifications/initialized", "", true) ==
           "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n");
    assert(notificationJson("x", "{}") == "{\"jsonrpc\":\"2.0\",\"method\":\"x\",\"params\":{}}");
    assert(declineJson("7", true) ==
           "{\"jsonrpc\":\"2.0\",\"id\":7,\"error\":{\"code\":-32601,\"message\":\"Tinycast exposes no MCP "
           "capabilities.\"}}\n");
    // Methods containing quotes are escaped.
    assert(requestJson(1, "a\"b") == "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"a\\\"b\"}");

    // Message parsing and response matching by id.
    Message resp = parseMessage(R"({"jsonrpc":"2.0","id":42,"result":{"tools":[]}})");
    assert(resp.kind == Message::Kind::Response && resp.id == 42 && resp.result.get("tools"));
    Message fail = parseMessage(R"({"jsonrpc":"2.0","id":3,"error":{"code":-32602,"message":"bad args"}})");
    assert(fail.kind == Message::Kind::Failure && fail.id == 3 && fail.error == "bad args");
    Message failDefault = parseMessage(R"({"jsonrpc":"2.0","id":4,"error":{"code":-1}})");
    assert(failDefault.kind == Message::Kind::Failure && failDefault.error == "The server failed.");
    Message note = parseMessage(R"({"jsonrpc":"2.0","method":"notifications/tools/list_changed"})");
    assert(note.kind == Message::Kind::Notification && note.method == "notifications/tools/list_changed");
    Message req = parseMessage(R"({"jsonrpc":"2.0","id":"req-9","method":"roots/list"})");
    assert(req.kind == Message::Kind::Request && req.method == "roots/list" && req.idJson == "\"req-9\"");
    Message numReq = parseMessage(R"({"jsonrpc":"2.0","id":77,"method":"sampling/createMessage"})");
    assert(numReq.kind == Message::Kind::Request && numReq.id == 77 && numReq.idJson == "77");
    assert(declineJson(req.idJson).find("\"id\":\"req-9\"") != std::string::npos);
    assert(parseMessage("not json").kind == Message::Kind::Invalid);
    assert(parseMessage(R"({"jsonrpc":"2.0","id":"str","result":{}})").kind == Message::Kind::Invalid);
    assert(parseMessage(R"({"jsonrpc":"2.0","id":5})").kind == Message::Kind::Invalid);
    std::vector<Message> batch{note, fail, resp};
    assert(findResponse(batch, 42) == &batch[2]);
    assert(findResponse(batch, 3) == &batch[1]);
    assert(findResponse(batch, 99) == nullptr);

    // SSE: comments skipped, data lines joined with newline, CRLF and chunk boundaries handled.
    const std::string sse =
        ": keepalive\r\n"
        "event: message\r\n"
        "data: {\"jsonrpc\":\"2.0\",\"id\":1,\r\n"
        "data: \"result\":{\"ok\":true}}\r\n"
        "\r\n"
        "data: second\r\n"
        "\r\n"
        "data: tail";
    SSEParser sseParser;
    std::vector<std::string> frames;
    // Feed one byte at a time so boundaries split across chunks.
    for (char c : sse) {
        auto got = sseParser.feed(std::string(1, c));
        frames.insert(frames.end(), got.begin(), got.end());
    }
    auto rest = sseParser.finish();
    frames.insert(frames.end(), rest.begin(), rest.end());
    assert(frames.size() == 3);
    assert(frames[0] == "{\"jsonrpc\":\"2.0\",\"id\":1,\n\"result\":{\"ok\":true}}");
    assert(frames[1] == "second");
    assert(frames[2] == "tail");
    assert(SSEParser().finish().empty());

    // HTTP response decoding picks JSON or SSE from Content-Type.
    auto jsonMsgs = messagesFromHttp(R"({"jsonrpc":"2.0","id":1,"result":{}})", "application/json; charset=utf-8");
    assert(jsonMsgs.size() == 1 && jsonMsgs[0].kind == Message::Kind::Response && jsonMsgs[0].id == 1);
    auto sseMsgs = messagesFromHttp(
        "data: {\"jsonrpc\":\"2.0\",\"id\":2,\"result\":{\"v\":2}}\n\n"
        "data: {\"jsonrpc\":\"2.0\",\"method\":\"note\"}\n\n",
        "text/event-stream; charset=utf-8");
    assert(sseMsgs.size() == 2 && sseMsgs[0].kind == Message::Kind::Response && sseMsgs[0].id == 2);
    assert(sseMsgs[1].kind == Message::Kind::Notification && sseMsgs[1].method == "note");
    assert(isEventStream(" Text/Event-Stream ; charset=utf-8"));
    assert(!isEventStream("application/json"));

    // tools/list extraction: malformed entries dropped, schema defaults.
    Json toolsResult;
    assert(parseJson(R"({"tools":[
        {"name":"echo","description":"Echo text","inputSchema":{"type":"object","properties":{"text":{"type":"string"}}}},
        {"name":"bare"},
        {"name":""},
        {"description":"no name"},
        "junk"
    ]})", toolsResult));
    auto tools = parseTools(toolsResult);
    assert(tools.size() == 2);
    assert(tools[0].name == "echo" && tools[0].description == "Echo text");
    assert(tools[0].inputSchema == R"({"type":"object","properties":{"text":{"type":"string"}}})");
    assert(tools[1].name == "bare" && tools[1].description.empty());
    assert(tools[1].inputSchema == R"({"type":"object"})");

    // tools/call flattening follows MCPToolOutput.
    Json outResult;
    assert(parseJson(R"({"content":[
        {"type":"text","text":"hello"},
        {"type":"resource","resource":{"text":"res text"}},
        {"type":"resource","resource":{"uri":"file:///a"}},
        {"type":"resource_link","uri":"https://x/y"},
        {"type":"image","data":"abc"},
        {"type":"audio"},
        {"type":"unknown"}
    ]})", outResult));
    ToolOutput flat = flattenToolResult(outResult);
    assert(!flat.isError);
    assert(flat.content ==
           "hello\nres text\n[resource file:///a]\n[resource https://x/y]\n[image content omitted]\n[audio content "
           "omitted]");
    Json errResult;
    assert(parseJson(R"({"isError":true,"content":[]})", errResult));
    ToolOutput none = flattenToolResult(errResult);
    assert(none.isError && none.content == "The tool returned no content.");
    Json structured;
    assert(parseJson("{\"structuredContent\":{\"x\":1,\"s\":\"a\\\"b\"}}", structured));
    ToolOutput structuredOut = flattenToolResult(structured);
    assert(!structuredOut.isError && structuredOut.content == "{\"x\":1,\"s\":\"a\\\"b\"}");

    // Config: Claude Desktop mcpServers shape, with stdio, env, args, HTTP headers and disabled entries.
    const std::string claudeConfig = R"({
      "mcpServers": {
        "Files": {
          "command": "C:\\Program Files\\nodejs\\node.exe",
          "args": ["server.js", "--stdio"],
          "env": {"TOKEN": "abc", "NUM": 1}
        },
        "Remote": {
          "url": "https://example.invalid/mcp",
          "headers": {"Authorization": "Bearer s3cret"}
        },
        "Off": {"command": "tool.exe", "disabled": true},
        "Broken": {"args": ["x"]},
        "Bad": "not-an-object"
      }
    })";
    auto claude = parseConfig(claudeConfig);
    assert(claude.size() == 3);
    assert(claude[0].name == "Files" && claude[0].slug == "files" && claude[0].enabled);
    assert(claude[0].transport == Transport::Stdio);
    assert(claude[0].command == "C:\\Program Files\\nodejs\\node.exe");
    assert(claude[0].args.size() == 2 && claude[0].args[0] == "server.js" && claude[0].args[1] == "--stdio");
    assert(claude[0].env.size() == 1 && claude[0].env[0].first == "TOKEN" && claude[0].env[0].second == "abc");
    assert(claude[0].summary() == "C:\\Program Files\\nodejs\\node.exe server.js --stdio");
    assert(claude[1].name == "Remote" && claude[1].slug == "remote");
    assert(claude[1].transport == Transport::Http && claude[1].url == "https://example.invalid/mcp");
    assert(claude[1].headerName == "Authorization" && claude[1].headerValue == "Bearer s3cret");
    assert(claude[2].name == "Off" && !claude[2].enabled && claude[2].command == "tool.exe");

    // Config: upstream Tinycast's stored [MCPServer] array shape.
    const std::string upstreamConfig = R"([
      {"name":"Local Tools","slug":"local-tools","isEnabled":true,
       "transport":{"stdio":{"command":"fake.exe","arguments":["--mcp"],"environmentKeys":["K"]}}},
      {"name":"Local Tools","slug":"local-tools","isEnabled":false,
       "transport":{"stdio":{"_0":"other.exe","_1":["-x"]}}},
      {"name":"Cloud","slug":"cloud",
       "transport":{"http":{"url":"https://example.invalid/rpc","headerName":"X-Key","headerValue":"k"}}},
      {"name":"Invalid","transport":{"http":{"headerName":"X"}}},
      {"name":"","transport":{"stdio":{"command":"x.exe"}}}
    ])";
    auto upstream = parseConfig(upstreamConfig);
    assert(upstream.size() == 3);
    assert(upstream[0].name == "Local Tools" && upstream[0].slug == "local-tools" && upstream[0].enabled);
    assert(upstream[0].command == "fake.exe" && upstream[0].args.size() == 1 && upstream[0].args[0] == "--mcp");
    assert(upstream[1].slug == "local-tools-2" && !upstream[1].enabled);
    assert(upstream[1].command == "other.exe" && upstream[1].args.size() == 1 && upstream[1].args[0] == "-x");
    assert(upstream[2].transport == Transport::Http && upstream[2].headerName == "X-Key" &&
           upstream[2].headerValue == "k");
    assert(parseConfig("").empty());
    assert(parseConfig("[]").empty());
    assert(parseConfig("{}").empty());

    // Slugs port MCPSlug: lowercase letters/digits, single separators, fallback "server", unique suffix.
    assert(normalizeSlug("My  Fancy__Server!!") == "my-fancy-server");
    assert(normalizeSlug("!!!") == "server");
    assert(normalizeSlug("Server Name That Is Much Too Long To Keep") == "server-name-that-is-much");
    assert(makeSlug("a", {"a"}) == "a-2");
    assert(makeSlug("a", {"a", "a-2"}) == "a-3");

    // [MCP] enabled=... section parsing: off unless explicitly on.
    assert(!enabledFromSection(L""));
    assert(!enabledFromSection(L"enabled=0"));
    assert(!enabledFromSection(L"enabled=off"));
    assert(!enabledFromSection(L"other=1"));
    assert(enabledFromSection(std::wstring(L"other=0\0enabled=1", 17)));
    assert(enabledFromSection(std::wstring(L" enabled = ON \0", 14)));
    assert(!enabledFromSection(L"enabled=false"));

    // Real stdio round trip against the fake server built next to this test.
    wchar_t selfPath[MAX_PATH] = L"";
    assert(GetModuleFileNameW(nullptr, selfPath, MAX_PATH));
    std::wstring fakePath = selfPath;
    fakePath.resize(fakePath.find_last_of(L"\\/") + 1);
    fakePath += L"mcp_fake_server.exe";
    Server server;
    server.name = "Fake";
    server.slug = "fake";
    server.command = toUtf8(fakePath);
    server.args = {"--mcp"};
    server.env = {{"MCP_TEST_VAR", "hello-env"}};
    Client client(server);
    std::wstring error;
    assert(client.connect(error));
    assert(client.connected());
    auto liveTools = client.listTools(error);
    assert(liveTools.size() == 3);
    assert(liveTools[0].name == "echo" && liveTools[0].description == "Echo text");
    assert(liveTools[0].inputSchema.find("\"text\"") != std::string::npos);
    assert(liveTools[1].name == "fail" && liveTools[2].name == "env");
    ToolOutput out;
    assert(client.callTool("echo", "{\"text\":\"hi \\\"there\\\"\"}", out, error));
    assert(!out.isError && out.content == "echo: hi \"there\"");
    // Invalid or non-object arguments fall back to {}.
    assert(client.callTool("echo", "not json", out, error) && out.content == "echo: ");
    assert(client.callTool("fail", "{}", out, error));
    assert(out.isError && out.content == "boom");
    assert(client.callTool("env", "{}", out, error) && out.content == "hello-env");
    assert(!client.callTool("nope", "{}", out, error));
    assert(error == L"Unknown tool: nope");
    client.disconnect();
    assert(!client.connected());
    assert(!client.callTool("echo", "{}", out, error));
    assert(error == L"The server is not running.");
    // Reconnect after disconnect spawns a fresh server.
    assert(client.connect(error));
    assert(client.listTools(error).size() == 3);
    client.disconnect();

    // Manager: connect on demand, listTools, callTool, disconnectAll.
    Manager manager({server, server});
    assert(manager.servers().size() == 2);
    assert(!manager.connected(0));
    assert(!manager.callTool(1, "echo", "{}", out, error));
    assert(error == L"The server is not running.");
    assert(manager.connect(0, error) && manager.connected(0) && !manager.connected(1));
    assert(manager.listTools(0, error).size() == 3);
    assert(manager.callTool(0, "echo", "{\"text\":\"x\"}", out, error) && out.content == "echo: x");
    manager.disconnectAll();
    assert(!manager.connected(0));

    // Bad command fails cleanly and leaves no connection behind.
    Server missing = server;
    missing.command = "definitely-not-an-mcp-server-xyz.exe";
    Client bad(missing);
    assert(!bad.connect(error));
    assert(!bad.connected());
    assert(!error.empty());
    Server badUrl = server;
    badUrl.transport = Transport::Http;
    badUrl.url = "ftp://example.invalid/mcp";
    Client badHttp(badUrl);
    assert(!badHttp.connect(error));
    assert(error == L"The server address is not valid.");

    std::puts("mcp_test: all passed");
}
