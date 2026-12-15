#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <string>
#include <thread>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "../src/extensions.h"

#pragma comment(lib, "ws2_32")

using namespace extensions;

class Child {
public:
    ~Child() { close(); }

    bool start(const std::wstring& commandLine) {
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        HANDLE inRead = nullptr, outWrite = nullptr;
        if (!CreatePipe(&inRead, &inWrite, &sa, 0)) return false;
        if (!CreatePipe(&outRead, &outWrite, &sa, 0)) {
            CloseHandle(inRead);
            CloseHandle(inWrite);
            return false;
        }
        SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW si{sizeof si};
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        si.hStdInput = inRead;
        si.hStdOutput = outWrite;
        si.hStdError = outWrite;
        PROCESS_INFORMATION pi{};
        std::wstring mutableLine = commandLine;
        BOOL ok = CreateProcessW(nullptr, mutableLine.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr,
                                 &si, &pi);
        CloseHandle(inRead);
        CloseHandle(outWrite);
        if (!ok) {
            CloseHandle(inWrite);
            CloseHandle(outRead);
            return false;
        }
        CloseHandle(pi.hThread);
        process = pi.hProcess;
        return true;
    }

    bool send(const std::string& line) {
        std::string data = line + "\n";
        DWORD written = 0;
        return WriteFile(inWrite, data.data(), (DWORD)data.size(), &written, nullptr) && written == data.size();
    }

    bool readLine(std::string& out, DWORD timeoutMs = 5000) {
        ULONGLONG deadline = GetTickCount64() + timeoutMs;
        for (;;) {
            size_t newline = pending.find('\n');
            if (newline != std::string::npos) {
                out = pending.substr(0, newline);
                pending.erase(0, newline + 1);
                if (!out.empty() && out.back() == '\r') out.pop_back();
                return true;
            }
            DWORD available = 0;
            if (PeekNamedPipe(outRead, nullptr, 0, nullptr, &available, nullptr) && available > 0) {
                char buffer[4096];
                DWORD got = 0;
                DWORD want = available < sizeof buffer ? available : (DWORD)sizeof buffer;
                if (!ReadFile(outRead, buffer, want, &got, nullptr) || got == 0) return false;
                pending.append(buffer, got);
                continue;
            }
            if (WaitForSingleObject(process, 0) == WAIT_OBJECT_0) {
                DWORD left = 0;
                if (!PeekNamedPipe(outRead, nullptr, 0, nullptr, &left, nullptr) || left == 0) return false;
            }
            if (GetTickCount64() >= deadline) return false;
            Sleep(5);
        }
    }

    bool readEvent(Event& event, DWORD timeoutMs = 5000) {
        std::string line;
        assert(readLine(line, timeoutMs));
        assert(parseEvent(line, event));
        while (event.type == Event::Type::Log) {
            assert(readLine(line, timeoutMs));
            assert(parseEvent(line, event));
        }
        return true;
    }

    void close() {
        if (inWrite) {
            send(requestStop());
            CloseHandle(inWrite);
            inWrite = nullptr;
        }
        if (process) {
            if (WaitForSingleObject(process, 1000) != WAIT_OBJECT_0) TerminateProcess(process, 0);
            WaitForSingleObject(process, 1000);
            CloseHandle(process);
            process = nullptr;
        }
        if (outRead) {
            CloseHandle(outRead);
            outRead = nullptr;
        }
    }

    HANDLE process = nullptr, inWrite = nullptr, outRead = nullptr;
    std::string pending;
};

static std::wstring testSupportDir() {
    wchar_t temp[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, temp);
    assert(n > 0 && n < MAX_PATH);
    std::wstring dir = std::wstring(temp, n) + L"nanocast-ext-test-" + std::to_wstring(GetCurrentProcessId());
    DeleteFileW((dir + L"\\storage.json").c_str());
    DeleteFileW((dir + L"\\preferences.json").c_str());
    DeleteFileW((dir + L"\\cache.json").c_str());
    RemoveDirectoryW(dir.c_str());
    return dir;
}

static bool writeTextFile(const std::wstring& path, const std::string& text) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = text.empty() || (WriteFile(file, text.data(), (DWORD)text.size(), &written, nullptr) &&
                               written == text.size());
    CloseHandle(file);
    return ok;
}

static std::wstring quote(const std::wstring& value) { return L"\"" + value + L"\""; }

static std::wstring commandForExt(const std::wstring& fixture, const std::wstring& command,
                                  const std::wstring& supportDir) {
    return quote(L"build\\nanocast-ext.exe") + L" " + quote(fixture) + L" " + quote(command) + L" " +
           quote(supportDir);
}

static std::wstring commandFor(const std::wstring& command, const std::wstring& supportDir) {
    return commandForExt(L"tests\\fixtures\\raycast-hello", command, supportDir);
}

// Minimal loopback HTTP server for the fetch fixture; no internet, one connection at a time.
class LoopbackServer {
public:
    bool start() {
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;
        listenSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listenSocket == INVALID_SOCKET) return false;
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(47321);
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (bind(listenSocket, (sockaddr*)&addr, sizeof addr) != 0) return false;
        if (listen(listenSocket, 8) != 0) return false;
        thread = std::thread([this] { serve(); });
        return true;
    }

    void join() {
        if (thread.joinable()) thread.join();
    }

    ~LoopbackServer() {
        stop = true;
        if (listenSocket != INVALID_SOCKET) {
            closesocket(listenSocket);
            listenSocket = INVALID_SOCKET;
        }
        join();
        WSACleanup();
    }

    std::string seen;
    int limit = 4;

private:
    void serve() {
        for (int index = 0; index < limit && !stop; ++index) {
            SOCKET client = accept(listenSocket, nullptr, nullptr);
            if (client == INVALID_SOCKET) return;
            std::string request;
            char buffer[4096];
            size_t expected = std::string::npos;
            while (true) {
                int got = recv(client, buffer, sizeof buffer, 0);
                if (got <= 0) break;
                request.append(buffer, got);
                size_t headerEnd = request.find("\r\n\r\n");
                if (headerEnd != std::string::npos) {
                    if (expected == std::string::npos) {
                        expected = headerEnd + 4;
                        size_t lower = request.find("content-length:");
                        if (lower == std::string::npos) lower = request.find("Content-Length:");
                        if (lower != std::string::npos && lower < headerEnd) {
                            size_t lineEnd = request.find("\r\n", lower);
                            expected += (size_t)atoi(request.substr(lower + 15, lineEnd - lower - 15).c_str());
                        }
                    }
                    if (request.size() >= expected) break;
                }
            }
            seen += request + "\n---\n";
            std::string path = request.substr(request.find(' ') + 1);
            path = path.substr(0, path.find(' '));
            std::string status = "200 OK", extra = "", body;
            if (path == "/get") {
                body = "hello-get";
                extra = "X-Reply: pong\r\n";
            } else if (path == "/post") {
                size_t headerEnd = request.find("\r\n\r\n");
                std::string sent = headerEnd == std::string::npos ? "" : request.substr(headerEnd + 4);
                body = "{\"received\":" + extensions::jsonQuote(sent) + "}";
                extra = "Content-Type: application/json\r\n";
            } else if (path == "/missing") {
                status = "404 Not Found";
                body = "nope";
            } else if (path == "/slow") {
                Sleep(1500);
                body = "late";
            } else {
                status = "404 Not Found";
                body = "unknown";
            }
            std::string response = "HTTP/1.1 " + status + "\r\n" + extra + "Content-Length: " +
                                   std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
            send(client, response.data(), (int)response.size(), 0);
            closesocket(client);
        }
    }

    SOCKET listenSocket = INVALID_SOCKET;
    std::thread thread;
    volatile bool stop = false;
};

int main() {
    assert(GetFileAttributesW(L"build\\nanocast-ext.exe") != INVALID_FILE_ATTRIBUTES);
    assert(GetFileAttributesW(L"tests\\fixtures\\raycast-hello\\package.json") != INVALID_FILE_ATTRIBUTES);

    // View command: props, preferences, environment, LocalStorage effect, state update and actions.
    {
        std::wstring support = testSupportDir();
        Child child;
        assert(child.start(commandFor(L"hello", support)));
        Event event;
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        RenderView view = mapTree(event.tree);
        assert(view.valid && !view.searchable);
        assert(view.rows.size() == 3);
        assert(view.rows[0].header && view.rows[0].title == L"Greetings");
        assert(view.rows[1].title == L"Hello! 0");
        assert(view.rows[1].subtitle == L"hello@fixture-ext");
        assert(view.rows[1].iconText == L"H");
        assert(view.rows[1].detail == L"0");
        assert(view.rows[1].actions.size() == 2);
        assert(view.rows[1].actions[0].title == L"Copy Greeting");
        assert(view.rows[1].actions[1].title == L"Increment");
        assert(!view.rows[1].actions[0].handler.empty());
        assert(!view.rows[1].actions[1].handler.empty());
        assert(view.rows[2].title == L"Second item" && view.rows[2].subtitle == L"Subtitle" && view.rows[2].detail == L"two");

        std::string storage;
        assert(readTextFileUtf8(support + L"\\storage.json", storage));
        assert(storage.find("\"firstRun\"") != std::string::npos);
        assert(storage.find("\"yes\"") != std::string::npos);

        assert(child.send(requestAction(view.rows[1].actions[1].handler)));
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        RenderView incremented = mapTree(event.tree);
        assert(incremented.rows[1].title == L"Hello! 1");
        assert(incremented.rows[1].detail == L"1");

        assert(child.send(requestAction(incremented.rows[1].actions[0].handler)));
        bool sawCopy = false, sawClose = false;
        for (int i = 0; i < 2; ++i) {
            child.readEvent(event);
            if (event.type == Event::Type::ClipboardCopy) {
                assert(event.text == L"Hello!");
                sawCopy = true;
            } else if (event.type == Event::Type::Close) {
                sawClose = true;
            }
        }
        assert(sawCopy && sawClose);
        child.close();
        DeleteFileW((support + L"\\storage.json").c_str());
        RemoveDirectoryW(support.c_str());
    }

    // Searchable List: onSearchTextChange receives search and re-renders.
    {
        std::wstring support = testSupportDir();
        Child child;
        assert(child.start(commandFor(L"search", support)));
        Event event;
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        RenderView view = mapTree(event.tree);
        assert(view.valid && view.searchable && !view.searchHandler.empty());
        assert(view.rows.size() == 3);
        assert(view.rows[0].title == L"alpha" && view.rows[1].title == L"beta" && view.rows[2].title == L"gamma");
        assert(child.send(requestSearch("be")));
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        RenderView filtered = mapTree(event.tree);
        assert(filtered.rows.size() == 1 && filtered.rows[0].title == L"beta");
        child.close();
        RemoveDirectoryW(support.c_str());
    }

    // No-view command runs and reports toast, clipboard and done.
    {
        std::wstring support = testSupportDir();
        Child child;
        assert(child.start(commandFor(L"run", support)));
        bool sawToast = false, sawClipboard = false, sawDone = false;
        for (int i = 0; i < 3; ++i) {
            Event event;
            child.readEvent(event);
            if (event.type == Event::Type::Toast) {
                assert(event.title == L"Fixture" && event.message == L"running");
                sawToast = true;
            } else if (event.type == Event::Type::ClipboardCopy) {
                assert(event.text == L"fixture-run");
                sawClipboard = true;
            } else if (event.type == Event::Type::Done) {
                sawDone = true;
            }
        }
        assert(sawToast && sawClipboard && sawDone);
        child.close();
        RemoveDirectoryW(support.c_str());
    }

    // fetch: GET with request and response headers, POST JSON body, 404 and timeout.
    {
        LoopbackServer server;
        assert(server.start());
        std::wstring support = testSupportDir();
        Child child;
        assert(child.start(commandForExt(L"tests\\fixtures\\raycast-api", L"fetch", support)));
        std::vector<std::wstring> lines;
        Event event;
        for (int i = 0; i < 5 && lines.empty(); ++i) {
            child.readEvent(event, 8000);
            assert(event.type == Event::Type::Render);
            RenderView view = mapTree(event.tree);
            if (view.rows.size() >= 4) {
                for (const auto& row : view.rows) lines.push_back(row.title);
            }
        }
        assert(lines.size() == 4);
        assert(lines[0] == L"get:200:pong:hello-get");
        assert(lines[1] == L"post:200:{\"received\":\"{\\\"a\\\":1}\"}");
        assert(lines[2] == L"missing:404:false:nope");
        assert(lines[3] == L"timeout:true");
        child.close();
        server.join();
        std::string seen = server.seen;
        for (auto& c : seen) c = (char)tolower((unsigned char)c);
        assert(seen.find("x-test: yes") != std::string::npos);
        assert(seen.find("{\"a\":1}") != std::string::npos);
        RemoveDirectoryW(support.c_str());
    }

    // Timers: timeouts fire without input, intervals repeat, clearTimeout cancels.
    {
        std::wstring support = testSupportDir();
        Child child;
        assert(child.start(commandForExt(L"tests\\fixtures\\raycast-api", L"timers", support)));
        Event event;
        std::vector<std::wstring> lines;
        bool sawCancelled = false;
        for (int i = 0; i < 20; ++i) {
            child.readEvent(event);
            assert(event.type == Event::Type::Render);
            RenderView view = mapTree(event.tree);
            lines.clear();
            for (const auto& row : view.rows) {
                lines.push_back(row.title);
                if (row.title.find(L"cancelled") != std::wstring::npos) sawCancelled = true;
            }
            bool timeout = !lines.empty() && lines[1] == L"log: timeout";
            bool ticks = !lines.empty() && lines[0].starts_with(L"ticks:") &&
                         lines[0] != L"ticks:0" && lines[0] != L"ticks:1";
            if (timeout && ticks) break;
        }
        assert(lines.size() == 2);
        assert(lines[0] != L"ticks:0" && lines[0] != L"ticks:1");
        assert(lines[1] == L"log: timeout");
        assert(!sawCancelled);
        child.close();
        RemoveDirectoryW(support.c_str());
    }

    // Stored preferences override defaults; LocalStorage persists across helper launches.
    {
        std::wstring support = testSupportDir();
        CreateDirectoryW(support.c_str(), nullptr);
        assert(writeTextFile(support + L"\\preferences.json",
                             "{\"saved\":\"persisted\",\"enabled\":true,\"mode\":\"b\"}"));
        auto run = [&](const wchar_t* expectCounter) {
            Child child;
            assert(child.start(commandForExt(L"tests\\fixtures\\raycast-api", L"prefs", support)));
            Event event;
            std::vector<std::wstring> lines;
            for (int i = 0; i < 5; ++i) {
                child.readEvent(event);
                assert(event.type == Event::Type::Render);
                RenderView view = mapTree(event.tree);
                lines.clear();
                for (const auto& row : view.rows) lines.push_back(row.title);
                if (!lines.empty() && lines.back() == std::wstring(L"counter:") + expectCounter) break;
            }
            assert(lines.size() == 4);
            assert(lines[0] == L"saved:persisted");
            assert(lines[1] == L"enabled:true");
            assert(lines[2] == L"mode:b");
            assert(lines[3] == std::wstring(L"counter:") + expectCounter);
            child.close();
        };
        run(L"1");
        run(L"2");
        DeleteFileW((support + L"\\storage.json").c_str());
        DeleteFileW((support + L"\\preferences.json").c_str());
        RemoveDirectoryW(support.c_str());
    }

    // Detail: markdown lines, metadata items and actions map into rows.
    {
        std::wstring support = testSupportDir();
        Child child;
        assert(child.start(commandForExt(L"tests\\fixtures\\raycast-api", L"detail", support)));
        Event event;
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        RenderView view = mapTree(event.tree);
        assert(view.valid && view.kind == RenderView::Kind::Detail);
        assert(view.detailActions.size() == 1 && view.detailActions[0].title == L"Copy");
        assert(view.metadata.size() == 3 && view.metadata[2].separator);
        assert(view.rows.size() == 7);
        assert(view.rows[0].header && view.rows[0].title == L"Details");
        assert(view.rows[1].title == L"Field" && view.rows[1].subtitle == L"Value");
        assert(view.rows[2].title == L"Site" && view.rows[2].linkUrl == L"https://example.test/");
        assert(view.rows[3].mdStyle == MarkdownLine::Style::Heading1 && view.rows[3].title == L"Title");
        assert(view.rows[4].runs.size() == 7);
        assert(view.rows[4].linkUrl == L"https://example.test/");
        assert(view.rows[5].mdStyle == MarkdownLine::Style::Bullet && view.rows[5].title == L"\u2022 item one");
        assert(view.rows[6].mdStyle == MarkdownLine::Style::Code && view.rows[6].title == L"let x = 1;");
        assert(view.rows[3].actions.size() == 1 && view.rows[3].actions[0].title == L"Copy");
        child.close();
        RemoveDirectoryW(support.c_str());
    }

    // Form: fields, change handlers and submit action collecting values.
    {
        std::wstring support = testSupportDir();
        Child child;
        assert(child.start(commandForExt(L"tests\\fixtures\\raycast-api", L"form", support)));
        Event event;
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        RenderView view = mapTree(event.tree);
        assert(view.valid && view.kind == RenderView::Kind::Form);
        assert(view.fields.size() == 4);
        assert(view.fields[0].type == L"textfield" && view.fields[0].title == L"Name" && view.fields[0].value == L"start");
        assert(!view.fields[0].handler.empty());
        assert(view.fields[1].type == L"textarea" && view.fields[1].title == L"Bio" && !view.fields[1].handler.empty());
        assert(view.fields[2].type == L"checkbox" && view.fields[2].value == L"false");
        assert(view.fields[3].type == L"dropdown" && view.fields[3].value == L"red");
        assert(view.fields[3].options.size() == 2 && view.fields[3].options[1].value == L"blue" &&
               view.fields[3].options[1].title == L"Blue");
        assert(view.formActions.size() == 1 && view.formActions[0].title == L"Save");
        assert(view.rows.size() == 5);
        assert(view.rows[0].formField == 0 && view.rows[3].formField == 3);
        assert(view.rows[4].title == L"Save");

        assert(child.send(requestAction(view.fields[0].handler, "[\"Alice\"]")));
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        view = mapTree(event.tree);
        assert(view.fields[0].value == L"Alice" && view.rows[0].subtitle == L"Alice");

        assert(child.send(requestAction(view.fields[1].handler, "[\"line one\\nline two\"]")));
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        view = mapTree(event.tree);
        assert(view.fields[1].value == L"line one\nline two" && view.rows[1].subtitle == L"line one\nline two");

        assert(child.send(requestAction(view.fields[2].handler, "[true]")));
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        view = mapTree(event.tree);
        assert(view.fields[2].value == L"true" && view.rows[2].subtitle == L"[x]");

        assert(child.send(requestAction(view.fields[3].handler, "[\"blue\"]")));
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        view = mapTree(event.tree);
        assert(view.fields[3].value == L"blue" && view.rows[3].subtitle == L"Blue");

        assert(child.send(requestAction(view.formActions[0].handler)));
        child.readEvent(event);
        assert(event.type == Event::Type::Toast);
        assert(event.title == L"Saved");
        assert(event.message ==
               L"{\"name\":\"Alice\",\"bio\":\"line one\\nline two\",\"agree\":true,\"color\":\"blue\"}");
        child.close();
        RemoveDirectoryW(support.c_str());
    }

    // Navigation: push, back, pop via useNavigation, and root state after pop.
    {
        std::wstring support = testSupportDir();
        Child child;
        assert(child.start(commandForExt(L"tests\\fixtures\\raycast-api", L"nav", support)));
        Event event;
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        RenderView view = mapTree(event.tree);
        assert(view.valid && view.kind == RenderView::Kind::List && !view.canGoBack);
        assert(view.rows.size() == 1 && view.rows[0].title == L"Home");
        assert(view.rows[0].actions.size() == 1 && !view.rows[0].actions[0].handler.empty());

        assert(child.send(requestAction(view.rows[0].actions[0].handler)));
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        view = mapTree(event.tree);
        assert(view.canGoBack && view.rows.size() == 2);
        assert(view.rows[0].title == L"Second pushed");
        assert(view.rows[1].title == L"Pop via hook");

        assert(child.send(requestBack()));
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        view = mapTree(event.tree);
        assert(!view.canGoBack && view.rows.size() == 1 && view.rows[0].title == L"Home");

        assert(child.send(requestAction(view.rows[0].actions[0].handler)));
        child.readEvent(event);
        view = mapTree(event.tree);
        assert(view.canGoBack && view.rows.size() == 2 && view.rows[1].actions.size() == 1);
        assert(child.send(requestAction(view.rows[1].actions[0].handler)));
        child.readEvent(event);
        view = mapTree(event.tree);
        assert(!view.canGoBack && view.rows.size() == 1 && view.rows[0].title == L"Home");
        child.close();
        RemoveDirectoryW(support.c_str());
    }

    // Grid: sections, items, actions and asset icons.
    {
        std::wstring support = testSupportDir();
        Child child;
        assert(child.start(commandForExt(L"tests\\fixtures\\raycast-api", L"grid", support)));
        Event event;
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        RenderView view = mapTree(event.tree, L"tests\\fixtures\\raycast-api");
        assert(view.valid && view.kind == RenderView::Kind::Grid);
        assert(view.columns == 2);
        assert(view.aspectRatio > 1.77 && view.aspectRatio < 1.78);
        assert(view.fit == GridFit::Fill && view.inset == GridInset::Medium);
        assert(view.rows.size() == 3);
        assert(view.rows[0].header && view.rows[0].title == L"Tiles");
        assert(view.rows[1].title == L"First tile" && view.rows[1].subtitle == L"One" && view.rows[1].iconText == L"G");
        assert(view.rows[1].actions.size() == 1 && view.rows[1].actions[0].title == L"Copy");
        assert(view.rows[2].title == L"Second tile" && view.rows[2].iconPath == L"tests\\fixtures\\raycast-api\\assets\\icon.png");
        child.close();
        RemoveDirectoryW(support.c_str());
    }

    // Icons: PNG asset path resolution and glyph fallback.
    {
        std::wstring support = testSupportDir();
        Child child;
        assert(child.start(commandForExt(L"tests\\fixtures\\raycast-api", L"icon", support)));
        Event event;
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        RenderView view = mapTree(event.tree, L"tests\\fixtures\\raycast-api");
        assert(view.rows.size() == 2);
        assert(view.rows[0].iconPath == L"tests\\fixtures\\raycast-api\\assets\\icon.png" && view.rows[0].iconText.empty());
        assert(view.rows[1].iconPath.empty() && view.rows[1].iconText == L"G");
        child.close();
        RemoveDirectoryW(support.c_str());
    }

    // Node/Web APIs used by real store bundles: URL, Buffer, crypto, fs/path, events, text codecs.
    {
        std::wstring support = testSupportDir();
        Child child;
        assert(child.start(commandForExt(L"tests\\fixtures\\raycast-api", L"compat", support)));
        Event event;
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        RenderView view = mapTree(event.tree, L"tests\\fixtures\\raycast-api");
        assert(view.valid && view.rows.size() == 13);
        assert(view.rows[0].title == L"url:https:|example.test:8080|/b|?x=1|#h");
        assert(view.rows[1].title == L"urlparams:a=b+c&n=1&n=2|1|1,2|true");
        assert(view.rows[2].title == L"buffer:aGk=|hi|YQBiAA==|abc|true");
        assert(view.rows[3].title == L"cryptorand:true|true|true|5");
        assert(view.rows[4].title == L"sha1:a9993e364706816aba3e25717850c26c9cd0d89d|a9993e364706816aba3e25717850c26c9cd0d89d");
        assert(view.rows[5].title == L"text:h\u00e9llo \U0001f600|11");
        assert(view.rows[6].title == L"clone:2|3|true|1970-01-01T00:00:00.000Z");
        assert(view.rows[7].title == L"path:C:\\ext\\assets\\test.txt|c|.txt");
        assert(view.rows[8].title == L"fs:compat-asset");
        assert(view.rows[9].title == L"outside:ENOENT");
        assert(view.rows[10].title == L"events:function|ab");
        assert(view.rows[11].title == L"promisify:function");
        assert(view.rows[12].title == L"os:Windows_NT|win32");
        child.close();
        RemoveDirectoryW(support.c_str());
    }

    // React compatibility: jsx-runtime, stable setters, context, external stores, refs/memo/classes,
    // error boundaries and Cache.
    {
        std::wstring support = testSupportDir();
        Child child;
        assert(child.start(commandForExt(L"tests\\fixtures\\raycast-api", L"react", support)));
        Event event;
        RenderView view;
        bool settled = false;
        for (int i = 0; i < 6 && !settled; ++i) {
            child.readEvent(event);
            assert(event.type == Event::Type::Render);
            view = mapTree(event.tree);            if (view.rows.size() == 12 && view.rows[3].title == L"sync:s1:cached") settled = true;
        }
        assert(settled);
        assert(view.rows[0].title == L"id::r1:");
        assert(view.rows[1].title == L"hook:1");
        assert(view.rows[2].title == L"reducer:2");
        assert(view.rows[3].title == L"sync:s1:cached");
        assert(view.rows[4].title == L"memocb:42:cb");
        assert(view.rows[5].title == L"ctx:default");
        assert(view.rows[6].title == L"ctx:provided");
        assert(view.rows[7].title == L"fwd:x:r1");
        assert(view.rows[8].title == L"memo:7");
        assert(view.rows[9].title == L"class:1:c");
        assert(view.rows[10].title == L"boundary:boom");
        assert(view.rows[11].title == L"children:2:true:b");
        child.close();
        DeleteFileW((support + L"\\cache.json").c_str());
        RemoveDirectoryW(support.c_str());
    }

    // Dropdown default selection, Action.Push/back, EmptyView mapping and search re-render.
    {
        std::wstring support = testSupportDir();
        Child child;
        assert(child.start(commandForExt(L"tests\\fixtures\\raycast-api", L"dropdown", support)));
        Event event;
        RenderView view;
        bool ready = false;
        for (int i = 0; i < 6 && !ready; ++i) {
            child.readEvent(event);
            assert(event.type == Event::Type::Render);
            view = mapTree(event.tree);
            if (view.searchable && view.rows.size() >= 3) ready = true;
        }
        assert(ready);
        assert(view.valid && view.kind == RenderView::Kind::List);
        assert(view.rows[0].header && view.rows[0].title == L"Results");
        assert(view.rows[1].title == L"topic:front:search:");
        assert(view.rows[1].actions.size() == 1 && view.rows[1].actions[0].title == L"Open Details");
        assert(view.rows[2].title == L"second");
        assert(!view.canGoBack);

        assert(child.send(requestAction(view.rows[1].actions[0].handler)));
        bool detail = false;
        for (int i = 0; i < 4 && !detail; ++i) {
            child.readEvent(event);
            assert(event.type == Event::Type::Render);
            view = mapTree(event.tree);
            if (view.kind == RenderView::Kind::Detail) detail = true;
        }
        assert(detail && view.canGoBack);
        assert(view.rows.size() == 1 && view.rows[0].title == L"front");
        assert(view.detailActions.size() == 1 && view.detailActions[0].title == L"Pop Detail");

        assert(child.send(requestBack()));
        bool back = false;
        for (int i = 0; i < 4 && !back; ++i) {
            child.readEvent(event);
            assert(event.type == Event::Type::Render);
            view = mapTree(event.tree);
            if (view.kind == RenderView::Kind::List && !view.canGoBack && view.rows.size() >= 3) back = true;
        }
        assert(back && view.rows[1].title == L"topic:front:search:");

        assert(child.send(requestSearch("hidden")));
        bool empty = false;
        for (int i = 0; i < 4 && !empty; ++i) {
            child.readEvent(event);
            assert(event.type == Event::Type::Render);
            view = mapTree(event.tree);
            if (view.rows.size() == 1 && view.rows[0].title == L"Nothing here") empty = true;
        }
        assert(empty);
        assert(view.rows[0].subtitle == L"Try again");
        assert(view.rows[0].actions.size() == 1 && view.rows[0].actions[0].title == L"Reset" &&
               !view.rows[0].actions[0].handler.empty());

        assert(child.send(requestAction(view.rows[0].actions[0].handler)));
        bool reset = false;
        for (int i = 0; i < 4 && !reset; ++i) {
            child.readEvent(event);
            assert(event.type == Event::Type::Render);
            view = mapTree(event.tree);
            if (view.rows.size() >= 3 && view.rows[1].title == L"topic:front:search:") reset = true;
        }
        assert(reset);
        child.close();
        RemoveDirectoryW(support.c_str());
    }

    // Grid search handlers are wired to the helper's search message too.
    {
        std::wstring support = testSupportDir();
        Child child;
        assert(child.start(commandForExt(L"tests\\fixtures\\raycast-api", L"gridsearch", support)));
        Event event;
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        RenderView view = mapTree(event.tree);
        assert(view.valid && view.kind == RenderView::Kind::Grid && view.searchable);
        assert(!view.searchHandler.empty() && view.columns == 2);
        assert(view.rows.size() == 3 && view.rows[0].title == L"alpha" && view.rows[1].title == L"beta");
        assert(child.send(requestSearch("be")));
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        view = mapTree(event.tree);
        assert(view.rows.size() == 1 && view.rows[0].title == L"beta");
        child.close();
        RemoveDirectoryW(support.c_str());
    }

    // Uncontrolled Form fields keep typed values across re-renders and reach onSubmit.
    {
        std::wstring support = testSupportDir();
        Child child;
        assert(child.start(commandForExt(L"tests\\fixtures\\raycast-api", L"uncontrolled", support)));
        Event event;
        child.readEvent(event);
        assert(event.type == Event::Type::Render);
        RenderView view = mapTree(event.tree);
        assert(view.valid && view.kind == RenderView::Kind::Form && view.fields.size() == 5);
        assert(view.fields[0].value == L"start" && view.fields[2].value == L"" && view.fields[3].value == L"true" &&
               view.fields[4].value == L"red");
        for (const auto& field : view.fields) {
            assert(!field.handler.empty());
        }
        auto edit = [&](size_t index, const char* args, const wchar_t* expected) {
            assert(child.send(requestAction(view.fields[index].handler, args)));
            Event renderEvent;
            child.readEvent(renderEvent);
            assert(renderEvent.type == Event::Type::Render);
            view = mapTree(renderEvent.tree);
            assert(view.fields[index].value == expected);
        };
        edit(0, "[\"Alice\"]", L"Alice");
        edit(1, "[\"hello\"]", L"hello");
        assert(view.fields[0].value == L"Alice");
        edit(2, "[\"line1\\nline2\"]", L"line1\nline2");
        assert(view.fields[0].value == L"Alice" && view.fields[1].value == L"hello");
        edit(3, "[false]", L"false");
        edit(4, "[\"blue\"]", L"blue");
        assert(view.formActions.size() == 1 && !view.formActions[0].handler.empty());
        assert(child.send(requestAction(view.formActions[0].handler)));
        child.readEvent(event);
        assert(event.type == Event::Type::Toast);
        assert(event.title == L"Submitted");
        assert(event.message ==
               L"{\"name\":\"Alice\",\"note\":\"hello\",\"bio\":\"line1\\nline2\",\"agree\":false,\"color\":\"blue\"}");
        child.close();
        RemoveDirectoryW(support.c_str());
    }

    // node:http/node:url bridge for rss-parser-style requests against loopback HTTP.
    {
        LoopbackServer server;
        server.limit = 1;
        assert(server.start());
        std::wstring support = testSupportDir();
        Child child;
        assert(child.start(commandForExt(L"tests\\fixtures\\raycast-api", L"http", support)));
        Event event;
        RenderView view;
        bool done = false;
        for (int i = 0; i < 5 && !done; ++i) {
            child.readEvent(event, 8000);
            assert(event.type == Event::Type::Render);
            view = mapTree(event.tree);
            if (view.rows.size() == 1 && view.rows[0].title.rfind(L"http:", 0) == 0) done = true;
        }
        assert(done && view.rows[0].title == L"http:200:pong:hello-get");
        std::string seen = server.seen;
        for (auto& c : seen) c = (char)tolower((unsigned char)c);
        assert(seen.find("x-from: bridge") != std::string::npos);
        child.close();
        server.join();
        RemoveDirectoryW(support.c_str());
    }

    // Uncaught render errors surface as a clean Error event and the helper stays responsive.
    {
        std::wstring support = testSupportDir();
        Child child;
        assert(child.start(commandForExt(L"tests\\fixtures\\raycast-api", L"fail", support)));
        Event event;
        child.readEvent(event);
        assert(event.type == Event::Type::Error);
        assert(event.message.find(L"sync-fail") != std::wstring::npos);
        child.close();
        RemoveDirectoryW(support.c_str());
    }

    std::puts("extensions host tests passed");
    return 0;
}
