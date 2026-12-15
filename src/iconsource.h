// Palette side of icon extraction: starts `tinycast.exe --icon-helper` on demand while icon requests are
// pending and closes it (stdin EOF, then terminate) when the queue drains or the palette hides.
// AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>
#include "iconpipe.h"

namespace iconsource {

struct Reply {
    bool icon = false;
    uint32_t width = 0, height = 0;
    std::string pixels;
};

// Not thread-safe by itself: callers serialize start/close/terminate under their lock. terminate() only
// touches the process handle so a UI thread can stop a helper while the worker is blocked in request().
class Client {
public:
    Client() = default;
    ~Client() = default;
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    bool running() const { return process_ != nullptr; }

    bool start() {
        close();
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        HANDLE inRead = nullptr, inWrite = nullptr, outRead = nullptr, outWrite = nullptr, nul = nullptr;
        auto closePipes = [&] {
            if (inRead) CloseHandle(inRead);
            if (inWrite) CloseHandle(inWrite);
            if (outRead) CloseHandle(outRead);
            if (outWrite) CloseHandle(outWrite);
            if (nul) CloseHandle(nul);
        };
        if (!CreatePipe(&inRead, &inWrite, &sa, 0) || !CreatePipe(&outRead, &outWrite, &sa, 0)) {
            closePipes();
            return false;
        }
        SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
        nul = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
        if (nul == INVALID_HANDLE_VALUE) nul = nullptr;

        HANDLE job = CreateJobObjectW(nullptr, nullptr);
        if (job) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
            info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof info);
        }

        SIZE_T attrSize = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
        std::vector<BYTE> attrBuf(attrSize);
        LPPROC_THREAD_ATTRIBUTE_LIST attrs =
            attrBuf.empty() ? nullptr : reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuf.data());
        HANDLE inherit[3] = {inRead, outWrite, nul};
        const DWORD inheritCount = nul ? 3 : 2;
        const bool attrOk = attrs && InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize) &&
                            UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit,
                                                      inheritCount * sizeof(HANDLE), nullptr, nullptr);
        STARTUPINFOEXW si{};
        si.StartupInfo.cb = attrOk ? (DWORD)sizeof si : (DWORD)sizeof(STARTUPINFOW);
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.StartupInfo.wShowWindow = SW_HIDE;
        si.StartupInfo.hStdInput = inRead;
        si.StartupInfo.hStdOutput = outWrite;
        si.StartupInfo.hStdError = nul;
        if (attrOk) si.lpAttributeList = attrs;

        wchar_t exe[MAX_PATH * 4] = L"";
        const DWORD exeLen = GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
        std::wstring line;
        if (exeLen && exeLen < ARRAYSIZE(exe)) {
            line = L"\"" + std::wstring(exe, exeLen) + L"\" --icon-helper";
            line.push_back(L'\0');
        }
        PROCESS_INFORMATION pi{};
        const DWORD flags = CREATE_NO_WINDOW | CREATE_SUSPENDED | (attrOk ? EXTENDED_STARTUPINFO_PRESENT : 0);
        const BOOL ok =
            !line.empty() && CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, flags, nullptr, nullptr,
                                            &si.StartupInfo, &pi);
        if (attrOk) DeleteProcThreadAttributeList(attrs);
        CloseHandle(inRead);
        CloseHandle(outWrite);
        if (nul) CloseHandle(nul);
        if (!ok) {
            CloseHandle(inWrite);
            CloseHandle(outRead);
            if (job) CloseHandle(job);
            return false;
        }
        if (job && !AssignProcessToJobObject(job, pi.hProcess)) {
            CloseHandle(job);
            job = nullptr;
        }
        ResumeThread(pi.hThread);
        CloseHandle(pi.hThread);
        inWrite_ = inWrite;
        outRead_ = outRead;
        process_ = pi.hProcess;
        job_ = job;
        return true;
    }

    // True when a complete Icon/Failed reply arrived; false means the pipe/framing failed and the helper
    // should be torn down. A request that cannot be encoded returns true with reply.icon == false.
    bool request(const std::wstring& name, int size, Reply& reply) {
        reply = Reply{};
        std::string frame;
        if (!inWrite_ || !outRead_ || size <= 0 || !iconpipe::encodeRequest(name, (uint32_t)size, frame))
            return true;
        if (!writeAll(frame)) return false;
        iconpipe::Parser parser;
        iconpipe::Frame f;
        char buffer[4096];
        for (;;) {
            const int r = parser.next(f);
            if (r > 0) {
                if (f.type == iconpipe::Type::Icon) {
                    const char* pixels = nullptr;
                    size_t bytes = 0;
                    if (!iconpipe::decodeIcon(f, reply.width, reply.height, pixels, bytes)) return false;
                    reply.pixels.assign(pixels, bytes);
                    reply.icon = true;
                    return true;
                }
                uint32_t code = 0;
                if (f.type == iconpipe::Type::Failed && iconpipe::decodeFailed(f, code)) return true;
                return false;
            }
            if (r < 0) return false;
            DWORD n = 0;
            if (!ReadFile(outRead_, buffer, sizeof buffer, &n, nullptr) || n == 0) return false;
            parser.append(buffer, n);
        }
    }

    // Stops the helper without touching pipe handles (safe while the worker owns them).
    void terminate() {
        if (!process_) return;
        TerminateProcess(process_, 1);
        WaitForSingleObject(process_, 1000);
    }

    // Graceful stop: stdin EOF lets the helper exit by itself; terminate only if it does not.
    void close() {
        if (inWrite_) {
            CloseHandle(inWrite_);
            inWrite_ = nullptr;
        }
        if (process_) {
            if (WaitForSingleObject(process_, 300) == WAIT_TIMEOUT) {
                TerminateProcess(process_, 1);
                WaitForSingleObject(process_, 1000);
            }
            CloseHandle(process_);
            process_ = nullptr;
        }
        if (outRead_) {
            CloseHandle(outRead_);
            outRead_ = nullptr;
        }
        if (job_) {
            CloseHandle(job_);
            job_ = nullptr;
        }
    }

private:
    bool writeAll(const std::string& data) const {
        const char* p = data.data();
        size_t size = data.size();
        while (size) {
            DWORD written = 0;
            if (!WriteFile(inWrite_, p, (DWORD)size, &written, nullptr) || written == 0) return false;
            p += written;
            size -= written;
        }
        return true;
    }

    HANDLE process_ = nullptr, job_ = nullptr, inWrite_ = nullptr, outRead_ = nullptr;
};

}  // namespace iconsource
