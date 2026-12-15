// Palette side of dictation: starts `tinycast.exe --dictation-helper` for one session, streams events over
// pipes, and kills the helper through a job object if the palette exits. No WinRT/speech DLLs here.
// AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include "dictation.h"
#include "dictationpipe.h"

namespace dictationsource {

struct Snapshot {
    dictation::Phase phase = dictation::Phase::Idle;
    std::wstring display;
    dictation::Error error = dictation::Error::None;
};

struct Done {
    dictation::Error error = dictation::Error::None;
    std::wstring text;
};

class Session : public std::enable_shared_from_this<Session> {
public:
    Session(HWND notify, UINT updateMessage, UINT doneMessage, std::wstring language)
        : notify_(notify), updateMessage_(updateMessage), doneMessage_(doneMessage), language_(std::move(language)) {
        state_.start();
    }
    ~Session() = default;
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    void begin() {
        auto self = shared_from_this();
        std::thread([self] { self->run(); }).detach();
    }

    void finish() {
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (state_.phase == dictation::Phase::Starting || state_.phase == dictation::Phase::Listening ||
                state_.phase == dictation::Phase::Stopping) {
                changed = state_.finish();
                finishRequested_.store(true);
            }
        }
        if (changed) sendControl(dictationpipe::Type::Finish);
    }

    void cancel() {
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            changed = state_.cancel();
            if (changed) cancelRequested_.store(true);
        }
        if (changed) sendControl(dictationpipe::Type::Cancel);
    }

    Snapshot snapshot() {
        std::lock_guard<std::mutex> lock(mutex_);
        return Snapshot{state_.phase, state_.displayText(), state_.error};
    }

    const std::wstring& language() const { return language_; }
    bool finishRequested() const { return finishRequested_.load(); }
    bool cancelRequested() const { return cancelRequested_.load(); }

    void onStarted() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            state_.started();
        }
        postUpdate();
    }
    void onHypothesis(const std::wstring& text) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            state_.hypothesis(text);
        }
        postUpdate();
    }
    void onResult(const std::wstring& text) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            state_.result(text);
        }
        postUpdate();
    }
    void onCompleted(int status) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            state_.completeStatus(status);
        }
        postUpdate();
    }
    void failError(dictation::Error error) {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.complete(error);
    }
    void fail(uint32_t hresult) {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.fail(hresult);
    }
    void failStatus(int status) {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.completeStatus(status);
    }

private:
    void postUpdate() {
        if (notify_) PostMessageW(notify_, updateMessage_, 0, 0);
    }
    Done* buildDone() {
        auto* done = new Done;
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_.phase == dictation::Phase::Finished) {
            done->text = state_.finalText;
        } else if (state_.phase == dictation::Phase::Error) {
            done->error = state_.error == dictation::Error::None ? dictation::Error::Generic : state_.error;
        } else if (state_.phase == dictation::Phase::Cancelled) {
            done->error = dictation::Error::Cancelled;
        } else if (finishRequested_.load()) {
            done->text = state_.finalText;
        } else {
            done->error = dictation::Error::Cancelled;
        }
        return done;
    }
    void writeAll(HANDLE handle, const std::string& data) {
        size_t offset = 0;
        while (offset < data.size()) {
            DWORD written = 0;
            if (!WriteFile(handle, data.data() + offset, (DWORD)(data.size() - offset), &written, nullptr) || !written)
                return;
            offset += written;
        }
    }
    void sendControl(dictationpipe::Type type) {
        std::lock_guard<std::mutex> lock(pipeMutex_);
        if (inWrite_) writeAll(inWrite_, dictationpipe::encode(type, ""));
    }
    void handleFrame(const dictationpipe::Frame& frame) {
        switch (frame.type) {
        case dictationpipe::Type::Started:
            onStarted();
            break;
        case dictationpipe::Type::Hypothesis:
            onHypothesis(dictationpipe::wide(frame.payload));
            break;
        case dictationpipe::Type::Result:
            onResult(dictationpipe::wide(frame.payload));
            break;
        case dictationpipe::Type::Completed: {
            uint32_t status = 0;
            if (dictationpipe::payloadInt(frame, status)) onCompleted((int)status);
            break;
        }
        case dictationpipe::Type::FailedHResult: {
            uint32_t code = 0;
            if (dictationpipe::payloadInt(frame, code)) fail(code);
            break;
        }
        case dictationpipe::Type::FailedError: {
            uint32_t value = 0;
            if (dictationpipe::payloadInt(frame, value) && value <= (uint32_t)dictation::Error::Generic)
                failError((dictation::Error)value);
            break;
        }
        case dictationpipe::Type::FailedStatus: {
            uint32_t status = 0;
            if (dictationpipe::payloadInt(frame, status)) failStatus((int)status);
            break;
        }
        default:
            break;
        }
    }
    void finishRun() {
        Done* done = buildDone();
        if (!PostMessageW(notify_, doneMessage_, 0, (LPARAM)done)) delete done;
    }
    void run();

    HWND notify_ = nullptr;
    UINT updateMessage_ = 0, doneMessage_ = 0;
    std::wstring language_;
    std::mutex mutex_;
    dictation::Session state_;
    std::atomic<bool> finishRequested_{false}, cancelRequested_{false};
    std::mutex pipeMutex_;
    HANDLE inWrite_ = nullptr;
};

inline std::shared_ptr<Session> start(HWND notify, UINT updateMessage, UINT doneMessage, const std::wstring& language) {
    auto session = std::make_shared<Session>(notify, updateMessage, doneMessage, language);
    session->begin();
    return session;
}

inline void Session::run() {
    if (cancelRequested_.load()) {
        finishRun();
        return;
    }
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE inRead = nullptr, inWrite = nullptr, outRead = nullptr, outWrite = nullptr, nul = nullptr;
    auto closePipeHandles = [&] {
        if (inRead) CloseHandle(inRead);
        if (inWrite) CloseHandle(inWrite);
        if (outRead) CloseHandle(outRead);
        if (outWrite) CloseHandle(outWrite);
        if (nul) CloseHandle(nul);
    };
    if (!CreatePipe(&inRead, &inWrite, &sa, 0) || !CreatePipe(&outRead, &outWrite, &sa, 0)) {
        closePipeHandles();
        fail((uint32_t)E_FAIL);
        finishRun();
        return;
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
    bool attrOk = attrs && InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize) &&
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
    DWORD exeLen = GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
    std::wstring line;
    if (exeLen && exeLen < ARRAYSIZE(exe)) {
        line = L"\"" + std::wstring(exe, exeLen) + L"\" --dictation-helper";
        line.push_back(L'\0');
    }
    PROCESS_INFORMATION pi{};
    const DWORD flags = CREATE_NO_WINDOW | CREATE_SUSPENDED | (attrOk ? EXTENDED_STARTUPINFO_PRESENT : 0);
    BOOL ok = !line.empty() &&
              CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, flags, nullptr, nullptr, &si.StartupInfo, &pi);
    if (attrOk) DeleteProcThreadAttributeList(attrs);
    CloseHandle(inRead);
    CloseHandle(outWrite);
    if (nul) CloseHandle(nul);
    inRead = outWrite = nul = nullptr;
    if (!ok) {
        if (inWrite) CloseHandle(inWrite);
        if (outRead) CloseHandle(outRead);
        if (job) CloseHandle(job);
        fail((uint32_t)E_FAIL);
        finishRun();
        return;
    }
    if (job && !AssignProcessToJobObject(job, pi.hProcess)) {
        CloseHandle(job);
        job = nullptr;
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    {
        std::lock_guard<std::mutex> lock(pipeMutex_);
        inWrite_ = inWrite;
        writeAll(inWrite_, dictationpipe::encodeText(dictationpipe::Type::Start, language_));
        if (cancelRequested_.load())
            writeAll(inWrite_, dictationpipe::encode(dictationpipe::Type::Cancel, ""));
        else if (finishRequested_.load())
            writeAll(inWrite_, dictationpipe::encode(dictationpipe::Type::Finish, ""));
    }

    dictationpipe::Parser parser;
    dictationpipe::Frame frame;
    char buffer[4096];
    for (;;) {
        DWORD n = 0;
        if (!ReadFile(outRead, buffer, sizeof buffer, &n, nullptr) || n == 0) break;
        parser.append(buffer, n);
        for (;;) {
            int r = parser.next(frame);
            if (r == 0) break;
            if (r < 0) break;
            handleFrame(frame);
        }
        if (parser.failed()) break;
    }
    CloseHandle(outRead);
    outRead = nullptr;

    if (WaitForSingleObject(pi.hProcess, 5000) == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 0);
        WaitForSingleObject(pi.hProcess, 1000);
    }
    CloseHandle(pi.hProcess);
    if (job) CloseHandle(job);

    {
        std::lock_guard<std::mutex> lock(pipeMutex_);
        if (inWrite_) {
            CloseHandle(inWrite_);
            inWrite_ = nullptr;
        }
    }
    finishRun();
}

}  // namespace dictationsource
