// Tiny fake MCP server for tests/mcp_test.cpp: newline-delimited JSON-RPC on stdin/stdout.
#undef NDEBUG
#include <fcntl.h>
#include <io.h>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include "../src/mcp.h"

using namespace mcp;

static void sendLine(const std::string& line) {
    std::fwrite(line.data(), 1, line.size(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

static std::string resultLine(int id, const std::string& resultJson) {
    return "{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(id) + ",\"result\":" + resultJson + "}";
}

static std::string errorLine(int id, int code, const std::string& message) {
    return "{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(id) + ",\"error\":{\"code\":" + std::to_string(code) +
           ",\"message\":\"" + message + "\"}}";
}

int main() {
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        Message msg = parseMessage(line);
        if (msg.kind != Message::Kind::Request) continue;
        if (msg.method == "initialize") {
            sendLine(resultLine(msg.id,
                "{\"protocolVersion\":\"2025-06-18\",\"capabilities\":{\"tools\":{}},\"serverInfo\":{\"name\":\"fake\","
                "\"version\":\"1\"}}"));
        } else if (msg.method == "tools/list") {
            // Noise the client must skip: notification, server request, unrelated response id.
            sendLine(notificationJson("notifications/tools/list_changed"));
            sendLine(requestJson(77, "sampling/createMessage", "{}"));
            sendLine(resultLine(9999, "{\"ignored\":true}"));
            sendLine(resultLine(msg.id,
                "{\"tools\":["
                "{\"name\":\"echo\",\"description\":\"Echo text\",\"inputSchema\":{\"type\":\"object\","
                "\"properties\":{\"text\":{\"type\":\"string\"}}}},"
                "{\"name\":\"fail\",\"description\":\"Always fails\"},"
                "{\"name\":\"env\",\"description\":\"Reads an env var\"}"
                "]}"));
        } else if (msg.method == "tools/call") {
            const Json* name = msg.params.get("name");
            const Json* arguments = msg.params.get("arguments");
            std::string tool = name && name->type == Json::Type::String ? name->string : "";
            if (tool == "echo") {
                std::string text;
                if (arguments)
                    if (const Json* t = arguments->get("text"); t && t->type == Json::Type::String) text = t->string;
                std::string content = "[{\"type\":\"text\",\"text\":\"echo: ";
                for (char c : text) {
                    if (c == '"' || c == '\\') content += '\\';
                    content += c;
                }
                content += "\"}]";
                sendLine(resultLine(msg.id, "{\"content\":" + content + "}"));
            } else if (tool == "fail") {
                sendLine(resultLine(msg.id, "{\"isError\":true,\"content\":[{\"type\":\"text\",\"text\":\"boom\"}]}"));
            } else if (tool == "env") {
                char value[256] = "";
                GetEnvironmentVariableA("MCP_TEST_VAR", value, (DWORD)sizeof value);
                std::string content = "[{\"type\":\"text\",\"text\":\"";
                content += value;
                content += "\"}]";
                sendLine(resultLine(msg.id, "{\"content\":" + content + "}"));
            } else {
                sendLine(errorLine(msg.id, -32602, "Unknown tool: " + tool));
            }
        }
    }
    return 0;
}
