// Helper-process side of dictation: Windows speech recognition through the raw WinRT ABI, events framed on
// stdout, control frames on stdin. Started only as `tinycast.exe --dictation-helper` while dictating.
// AGPL-3.0, as Tinycast. No microphone is opened until start(); the worker thread owns every COM object.
#pragma once
#include <windows.h>
#pragma warning(push, 0)
#include <windows.media.speechrecognition.h>
#include <windows.globalization.h>
#include <windows.foundation.h>
#include <windows.foundation.collections.h>
#include <roapi.h>
#include <winstring.h>
#include <inspectable.h>
#pragma warning(pop)
#include <objbase.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include "dictation.h"
#include "dictationpipe.h"
#pragma comment(lib, "runtimeobject")
#pragma comment(lib, "ole32")

namespace dictationworker {

class Session : public std::enable_shared_from_this<Session> {
public:
    Session(HANDLE out, std::wstring language) : out_(out), language_(std::move(language)) {
        wake_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        completedEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        state_.start();
    }
    ~Session() {
        if (wake_) CloseHandle(wake_);
        if (completedEvent_) CloseHandle(completedEvent_);
    }
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    void begin() {
        auto self = shared_from_this();
        thread_ = std::thread([self] { self->run(); });
    }

    void join() {
        if (thread_.joinable()) thread_.join();
    }

    void finish() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_.phase == dictation::Phase::Starting || state_.phase == dictation::Phase::Listening ||
            state_.phase == dictation::Phase::Stopping) {
            state_.finish();
            finishRequested_.store(true);
            if (wake_) SetEvent(wake_);
        }
    }

    void cancel() {
        std::lock_guard<std::mutex> lock(mutex_);
        if (state_.cancel()) {
            cancelRequested_.store(true);
            if (wake_) SetEvent(wake_);
        }
    }

    const std::wstring& language() const { return language_; }
    bool finishRequested() const { return finishRequested_.load(); }
    bool cancelRequested() const { return cancelRequested_.load(); }
    const std::atomic<bool>* cancelSignal() const { return &cancelRequested_; }
    bool completed() const { return completed_.load(); }
    HANDLE wakeEvent() const { return wake_; }
    HANDLE completedEvent() const { return completedEvent_; }

    void onStarted() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            state_.started();
        }
        emit(dictationpipe::Type::Started, "");
    }
    void onHypothesis(const std::wstring& text) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            state_.hypothesis(text);
        }
        emit(dictationpipe::Type::Hypothesis, dictationpipe::utf8(text));
    }
    void onResult(const std::wstring& text) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            state_.result(text);
        }
        emit(dictationpipe::Type::Result, dictationpipe::utf8(text));
    }
    void onCompleted(int status) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            state_.completeStatus(status);
            completed_.store(true);
        }
        if (completedEvent_) SetEvent(completedEvent_);
        if (wake_) SetEvent(wake_);
        emit(dictationpipe::Type::Completed, intPayload((uint32_t)status));
    }
    void failError(dictation::Error error) {
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            changed = state_.complete(error);
        }
        if (changed) emit(dictationpipe::Type::FailedError, intPayload((uint32_t)error));
    }
    void fail(uint32_t hresult) {
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            changed = state_.fail(hresult);
        }
        if (changed) emit(dictationpipe::Type::FailedHResult, intPayload(hresult));
    }
    void failStatus(int status) {
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            changed = state_.completeStatus(status);
        }
        if (changed) emit(dictationpipe::Type::FailedStatus, intPayload((uint32_t)status));
    }

private:
    static std::string intPayload(uint32_t value) {
        char bytes[4] = {(char)(value & 0xFF), (char)((value >> 8) & 0xFF), (char)((value >> 16) & 0xFF),
                         (char)((value >> 24) & 0xFF)};
        return std::string(bytes, sizeof bytes);
    }
    void emit(dictationpipe::Type type, std::string_view payload) {
        if (!out_) return;
        std::string data = dictationpipe::encode(type, payload);
        std::lock_guard<std::mutex> lock(writeMutex_);
        size_t offset = 0;
        while (offset < data.size()) {
            DWORD written = 0;
            if (!WriteFile(out_, data.data() + offset, (DWORD)(data.size() - offset), &written, nullptr) || !written)
                return;
            offset += written;
        }
    }
    void run();

    HANDLE out_ = nullptr;
    std::mutex writeMutex_;
    std::wstring language_;
    std::mutex mutex_;
    dictation::Session state_;
    std::atomic<bool> finishRequested_{false}, cancelRequested_{false}, completed_{false};
    HANDLE wake_ = nullptr, completedEvent_ = nullptr;
    std::thread thread_;
};

namespace detail {

template <class T>
struct Com {
    T* p = nullptr;
    Com() = default;
    explicit Com(T* raw) : p(raw) {}
    ~Com() { reset(); }
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    Com(Com&& other) noexcept : p(other.p) { other.p = nullptr; }
    Com& operator=(Com&& other) noexcept {
        if (this != &other) {
            reset();
            p = other.p;
            other.p = nullptr;
        }
        return *this;
    }
    void reset() {
        if (p) p->Release();
        p = nullptr;
    }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

inline std::wstring takeHString(HSTRING value) {
    if (!value) return {};
    UINT32 length = 0;
    PCWSTR raw = WindowsGetStringRawBuffer(value, &length);
    std::wstring out(raw ? raw : L"", length);
    WindowsDeleteString(value);
    return out;
}

inline HSTRING makeHString(const wchar_t* text) {
    HSTRING value = nullptr;
    if (FAILED(WindowsCreateString(text, (UINT32)wcslen(text), &value))) return nullptr;
    return value;
}

inline HRESULT activateFactory(const wchar_t* className, REFIID iid, void** out) {
    HSTRING name = makeHString(className);
    if (!name) return E_OUTOFMEMORY;
    HRESULT hr = RoGetActivationFactory(name, iid, out);
    WindowsDeleteString(name);
    return hr;
}

template <class TOp, class TResult>
inline HRESULT awaitOperation(TOp* op, TResult* result, DWORD timeoutMs = 15000,
                              const std::atomic<bool>* cancel = nullptr) {
    if (!op || !result) return E_POINTER;
    Com<ABI::Windows::Foundation::IAsyncInfo> info;
    HRESULT hr = op->QueryInterface(__uuidof(ABI::Windows::Foundation::IAsyncInfo),
                                    reinterpret_cast<void**>(&info.p));
    if (FAILED(hr) || !info) return FAILED(hr) ? hr : E_NOINTERFACE;
    ABI::Windows::Foundation::AsyncStatus status = ABI::Windows::Foundation::AsyncStatus::Started;
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    for (;;) {
        if (cancel && cancel->load()) {
            info->Cancel();
            return E_ABORT;
        }
        hr = info->get_Status(&status);
        if (FAILED(hr)) return hr;
        if (status != ABI::Windows::Foundation::AsyncStatus::Started) break;
        if (GetTickCount64() >= deadline) {
            info->Cancel();
            return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
        }
        Sleep(10);
    }
    if (status == ABI::Windows::Foundation::AsyncStatus::Completed) return op->GetResults(result);
    if (status == ABI::Windows::Foundation::AsyncStatus::Error) {
        HRESULT error = E_FAIL;
        info->get_ErrorCode(&error);
        return FAILED(error) ? error : E_FAIL;
    }
    return E_ABORT;
}

inline HRESULT awaitAction(ABI::Windows::Foundation::IAsyncAction* action, DWORD timeoutMs = 15000,
                            const std::atomic<bool>* cancel = nullptr) {
    if (!action) return E_POINTER;
    Com<ABI::Windows::Foundation::IAsyncInfo> info;
    HRESULT hr = action->QueryInterface(__uuidof(ABI::Windows::Foundation::IAsyncInfo),
                                        reinterpret_cast<void**>(&info.p));
    if (FAILED(hr) || !info) return FAILED(hr) ? hr : E_NOINTERFACE;
    ABI::Windows::Foundation::AsyncStatus status = ABI::Windows::Foundation::AsyncStatus::Started;
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    for (;;) {
        if (cancel && cancel->load()) {
            info->Cancel();
            return E_ABORT;
        }
        hr = info->get_Status(&status);
        if (FAILED(hr)) return hr;
        if (status != ABI::Windows::Foundation::AsyncStatus::Started) break;
        if (GetTickCount64() >= deadline) {
            info->Cancel();
            return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
        }
        Sleep(10);
    }
    if (status == ABI::Windows::Foundation::AsyncStatus::Completed) return S_OK;
    if (status == ABI::Windows::Foundation::AsyncStatus::Error) {
        HRESULT error = E_FAIL;
        info->get_ErrorCode(&error);
        return FAILED(error) ? error : E_FAIL;
    }
    return E_ABORT;
}

using ResultGeneratedHandlerBase =
    __FITypedEventHandler_2_Windows__CMedia__CSpeechRecognition__CSpeechContinuousRecognitionSession_Windows__CMedia__CSpeechRecognition__CSpeechContinuousRecognitionResultGeneratedEventArgs;
using CompletedHandlerBase =
    __FITypedEventHandler_2_Windows__CMedia__CSpeechRecognition__CSpeechContinuousRecognitionSession_Windows__CMedia__CSpeechRecognition__CSpeechContinuousRecognitionCompletedEventArgs;
using HypothesisHandlerBase =
    __FITypedEventHandler_2_Windows__CMedia__CSpeechRecognition__CSpeechRecognizer_Windows__CMedia__CSpeechRecognition__CSpeechRecognitionHypothesisGeneratedEventArgs;

struct ResultHandler : ResultGeneratedHandlerBase {
    explicit ResultHandler(std::shared_ptr<Session> s) : session(std::move(s)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(ResultGeneratedHandlerBase)) {
            *out = static_cast<ResultGeneratedHandlerBase*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)(refs.fetch_add(1) + 1); }
    ULONG STDMETHODCALLTYPE Release() override {
        LONG remaining = refs.fetch_sub(1) - 1;
        if (remaining == 0) delete this;
        return (ULONG)remaining;
    }
    HRESULT STDMETHODCALLTYPE Invoke(
        ABI::Windows::Media::SpeechRecognition::ISpeechContinuousRecognitionSession*,
        ABI::Windows::Media::SpeechRecognition::ISpeechContinuousRecognitionResultGeneratedEventArgs* args) override {
        if (!args) return S_OK;
        Com<ABI::Windows::Media::SpeechRecognition::ISpeechRecognitionResult> result;
        if (SUCCEEDED(args->get_Result(&result.p)) && result) {
            HSTRING text = nullptr;
            if (SUCCEEDED(result->get_Text(&text))) session->onResult(takeHString(text));
        }
        return S_OK;
    }
    std::shared_ptr<Session> session;
    std::atomic<LONG> refs{1};
};

struct CompletedHandler : CompletedHandlerBase {
    explicit CompletedHandler(std::shared_ptr<Session> s) : session(std::move(s)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(CompletedHandlerBase)) {
            *out = static_cast<CompletedHandlerBase*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)(refs.fetch_add(1) + 1); }
    ULONG STDMETHODCALLTYPE Release() override {
        LONG remaining = refs.fetch_sub(1) - 1;
        if (remaining == 0) delete this;
        return (ULONG)remaining;
    }
    HRESULT STDMETHODCALLTYPE Invoke(
        ABI::Windows::Media::SpeechRecognition::ISpeechContinuousRecognitionSession*,
        ABI::Windows::Media::SpeechRecognition::ISpeechContinuousRecognitionCompletedEventArgs* args) override {
        if (!args) return S_OK;
        ABI::Windows::Media::SpeechRecognition::SpeechRecognitionResultStatus status =
            ABI::Windows::Media::SpeechRecognition::SpeechRecognitionResultStatus_Success;
        if (SUCCEEDED(args->get_Status(&status))) session->onCompleted((int)status);
        return S_OK;
    }
    std::shared_ptr<Session> session;
    std::atomic<LONG> refs{1};
};

struct HypothesisHandler : HypothesisHandlerBase {
    explicit HypothesisHandler(std::shared_ptr<Session> s) : session(std::move(s)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(HypothesisHandlerBase)) {
            *out = static_cast<HypothesisHandlerBase*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)(refs.fetch_add(1) + 1); }
    ULONG STDMETHODCALLTYPE Release() override {
        LONG remaining = refs.fetch_sub(1) - 1;
        if (remaining == 0) delete this;
        return (ULONG)remaining;
    }
    HRESULT STDMETHODCALLTYPE Invoke(
        ABI::Windows::Media::SpeechRecognition::ISpeechRecognizer*,
        ABI::Windows::Media::SpeechRecognition::ISpeechRecognitionHypothesisGeneratedEventArgs* args) override {
        if (!args) return S_OK;
        Com<ABI::Windows::Media::SpeechRecognition::ISpeechRecognitionHypothesis> hypothesis;
        if (SUCCEEDED(args->get_Hypothesis(&hypothesis.p)) && hypothesis) {
            HSTRING text = nullptr;
            if (SUCCEEDED(hypothesis->get_Text(&text))) session->onHypothesis(takeHString(text));
        }
        return S_OK;
    }
    std::shared_ptr<Session> session;
    std::atomic<LONG> refs{1};
};

inline HRESULT createRecognizer(const std::wstring& tag,
                                Com<ABI::Windows::Media::SpeechRecognition::ISpeechRecognizer>& recognizer) {
    if (tag.empty()) {
        Com<IInspectable> instance;
        HSTRING className = makeHString(RuntimeClass_Windows_Media_SpeechRecognition_SpeechRecognizer);
        if (!className) return E_OUTOFMEMORY;
        HRESULT hr = RoActivateInstance(className, &instance.p);
        WindowsDeleteString(className);
        if (FAILED(hr)) return hr;
        return instance->QueryInterface(__uuidof(ABI::Windows::Media::SpeechRecognition::ISpeechRecognizer),
                                        reinterpret_cast<void**>(&recognizer.p));
    }
    Com<ABI::Windows::Globalization::ILanguageFactory> languageFactory;
    HRESULT hr = activateFactory(RuntimeClass_Windows_Globalization_Language,
                                 __uuidof(ABI::Windows::Globalization::ILanguageFactory),
                                 reinterpret_cast<void**>(&languageFactory.p));
    if (FAILED(hr)) return hr;
    HSTRING tagString = makeHString(tag.c_str());
    if (!tagString) return E_OUTOFMEMORY;
    Com<ABI::Windows::Globalization::ILanguage> language;
    hr = languageFactory->CreateLanguage(tagString, &language.p);
    WindowsDeleteString(tagString);
    if (FAILED(hr)) return hr;
    Com<ABI::Windows::Media::SpeechRecognition::ISpeechRecognizerFactory> factory;
    hr = activateFactory(RuntimeClass_Windows_Media_SpeechRecognition_SpeechRecognizer,
                         __uuidof(ABI::Windows::Media::SpeechRecognition::ISpeechRecognizerFactory),
                         reinterpret_cast<void**>(&factory.p));
    if (FAILED(hr)) return hr;
    return factory->Create(language.p, &recognizer.p);
}

inline void speechLoop(Session& session) {
    if (session.cancelRequested()) return;
    const std::wstring tag = session.language();
    Com<ABI::Windows::Media::SpeechRecognition::ISpeechRecognizer> recognizer;
    HRESULT hr = createRecognizer(tag, recognizer);
    if (session.cancelRequested()) return;
    if (FAILED(hr)) {
        if (!tag.empty() && hr == E_INVALIDARG) session.failError(dictation::Error::LanguageNotInstalled);
        else session.fail((uint32_t)hr);
        return;
    }

    Com<__FIVector_1_Windows__CMedia__CSpeechRecognition__CISpeechRecognitionConstraint> constraints;
    hr = recognizer->get_Constraints(&constraints.p);
    if (FAILED(hr)) {
        session.fail((uint32_t)hr);
        return;
    }
    Com<ABI::Windows::Media::SpeechRecognition::ISpeechRecognitionTopicConstraintFactory> constraintFactory;
    hr = activateFactory(RuntimeClass_Windows_Media_SpeechRecognition_SpeechRecognitionTopicConstraint,
                         __uuidof(ABI::Windows::Media::SpeechRecognition::ISpeechRecognitionTopicConstraintFactory),
                         reinterpret_cast<void**>(&constraintFactory.p));
    if (FAILED(hr)) {
        session.fail((uint32_t)hr);
        return;
    }
    HSTRING hint = makeHString(L"dictation");
    if (!hint) {
        session.fail((uint32_t)E_OUTOFMEMORY);
        return;
    }
    Com<ABI::Windows::Media::SpeechRecognition::ISpeechRecognitionTopicConstraint> topicConstraint;
    hr = constraintFactory->Create(ABI::Windows::Media::SpeechRecognition::SpeechRecognitionScenario_Dictation, hint,
                                   &topicConstraint.p);
    WindowsDeleteString(hint);
    if (FAILED(hr)) {
        session.fail((uint32_t)hr);
        return;
    }
    Com<ABI::Windows::Media::SpeechRecognition::ISpeechRecognitionConstraint> baseConstraint;
    hr = topicConstraint->QueryInterface(__uuidof(ABI::Windows::Media::SpeechRecognition::ISpeechRecognitionConstraint),
                                         reinterpret_cast<void**>(&baseConstraint.p));
    if (FAILED(hr)) {
        session.fail((uint32_t)hr);
        return;
    }
    hr = constraints->Append(baseConstraint.p);
    if (FAILED(hr)) {
        session.fail((uint32_t)hr);
        return;
    }

    Com<__FIAsyncOperation_1_Windows__CMedia__CSpeechRecognition__CSpeechRecognitionCompilationResult> compileOp;
    hr = recognizer->CompileConstraintsAsync(&compileOp.p);
    if (FAILED(hr)) {
        session.fail((uint32_t)hr);
        return;
    }
    Com<ABI::Windows::Media::SpeechRecognition::ISpeechRecognitionCompilationResult> compiled;
    hr = awaitOperation(compileOp.p, &compiled.p, 15000, session.cancelSignal());
    if (session.cancelRequested()) return;
    if (FAILED(hr)) {
        session.fail((uint32_t)hr);
        return;
    }
    ABI::Windows::Media::SpeechRecognition::SpeechRecognitionResultStatus compileStatus =
        ABI::Windows::Media::SpeechRecognition::SpeechRecognitionResultStatus_Unknown;
    if (FAILED(compiled->get_Status(&compileStatus))) {
        session.fail((uint32_t)E_FAIL);
        return;
    }
    if (compileStatus != ABI::Windows::Media::SpeechRecognition::SpeechRecognitionResultStatus_Success) {
        session.failStatus((int)compileStatus);
        return;
    }

    Com<ABI::Windows::Media::SpeechRecognition::ISpeechRecognizer2> recognizer2;
    hr = recognizer->QueryInterface(__uuidof(ABI::Windows::Media::SpeechRecognition::ISpeechRecognizer2),
                                    reinterpret_cast<void**>(&recognizer2.p));
    if (FAILED(hr)) {
        session.fail((uint32_t)hr);
        return;
    }
    Com<ABI::Windows::Media::SpeechRecognition::ISpeechContinuousRecognitionSession> recSession;
    hr = recognizer2->get_ContinuousRecognitionSession(&recSession.p);
    if (FAILED(hr) || !recSession) {
        session.fail(FAILED(hr) ? (uint32_t)hr : E_NOINTERFACE);
        return;
    }
    if (session.cancelRequested()) return;

    auto self = session.shared_from_this();
    auto* resultRaw = new ResultHandler(self);
    Com<ResultHandler> resultHandler(resultRaw);
    auto* completedRaw = new CompletedHandler(self);
    Com<CompletedHandler> completedHandler(completedRaw);
    auto* hypothesisRaw = new HypothesisHandler(self);
    Com<HypothesisHandler> hypothesisHandler(hypothesisRaw);

    EventRegistrationToken resultToken{}, completedToken{}, hypothesisToken{};
    bool hasResult = false, hasCompleted = false, hasHypothesis = false;
    auto detach = [&] {
        if (hasResult) recSession->remove_ResultGenerated(resultToken);
        if (hasCompleted) recSession->remove_Completed(completedToken);
        if (hasHypothesis) recognizer2->remove_HypothesisGenerated(hypothesisToken);
    };
    auto closeRecognizer = [&] {
        Com<ABI::Windows::Foundation::IClosable> closable;
        if (SUCCEEDED(recognizer->QueryInterface(__uuidof(ABI::Windows::Foundation::IClosable),
                                                 reinterpret_cast<void**>(&closable.p))))
            closable->Close();
    };
    auto abortWith = [&](HRESULT error) {
        detach();
        closeRecognizer();
        session.fail((uint32_t)error);
    };

    hr = recSession->add_ResultGenerated(resultRaw, &resultToken);
    if (FAILED(hr)) return abortWith(hr);
    hasResult = true;
    hr = recSession->add_Completed(completedRaw, &completedToken);
    if (FAILED(hr)) return abortWith(hr);
    hasCompleted = true;
    hr = recognizer2->add_HypothesisGenerated(hypothesisRaw, &hypothesisToken);
    if (FAILED(hr)) return abortWith(hr);
    hasHypothesis = true;

    Com<ABI::Windows::Foundation::IAsyncAction> startAction;
    hr = recSession->StartAsync(&startAction.p);
    if (FAILED(hr)) return abortWith(hr);
    hr = awaitAction(startAction.p, 15000, session.cancelSignal());
    if (session.cancelRequested()) return abortWith(E_ABORT);
    if (FAILED(hr)) return abortWith(hr);

    session.onStarted();
    while (!session.finishRequested() && !session.cancelRequested() && !session.completed()) {
        WaitForSingleObject(session.wakeEvent(), 50);
    }

    if (session.cancelRequested()) {
        Com<ABI::Windows::Foundation::IAsyncAction> cancelAction;
        if (SUCCEEDED(recSession->CancelAsync(&cancelAction.p))) awaitAction(cancelAction.p, 5000);
    } else if (session.finishRequested() && !session.completed()) {
        Com<ABI::Windows::Foundation::IAsyncAction> stopAction;
        hr = recSession->StopAsync(&stopAction.p);
        if (SUCCEEDED(hr)) hr = awaitAction(stopAction.p, 10000, session.cancelSignal());
        if (FAILED(hr) && !session.cancelRequested()) session.fail((uint32_t)hr);
        if (!session.completed() && !session.cancelRequested()) {
            WaitForSingleObject(session.completedEvent(), 1500);
            if (!session.completed()) session.failStatus(0);
        }
    }

    detach();
    closeRecognizer();
}

}  // namespace detail

inline void Session::run() {
    HRESULT ro = RoInitialize(RO_INIT_MULTITHREADED);
    if (SUCCEEDED(ro)) {
        detail::speechLoop(*this);
        RoUninitialize();
        CoFreeUnusedLibrariesEx(0, 0);
    } else {
        fail((uint32_t)ro);
    }
}

inline int runHelper() {
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!in || in == INVALID_HANDLE_VALUE || !out || out == INVALID_HANDLE_VALUE) return 1;
    dictationpipe::Parser parser;
    dictationpipe::Frame frame;
    std::wstring language;
    for (;;) {
        int r = parser.next(frame);
        if (r > 0) {
            if (frame.type != dictationpipe::Type::Start) return 1;
            language = dictationpipe::wide(frame.payload);
            break;
        }
        if (r < 0) return 1;
        char buffer[4096];
        DWORD n = 0;
        // EOF before Start is a clean no-op only when no partial frame is left buffered.
        if (!ReadFile(in, buffer, sizeof buffer, &n, nullptr)) {
            DWORD error = GetLastError();
            if (error == ERROR_BROKEN_PIPE || error == ERROR_HANDLE_EOF || error == ERROR_PIPE_NOT_CONNECTED)
                return parser.pending() ? 1 : 0;
            return 1;
        }
        if (n == 0) return parser.pending() ? 1 : 0;
        parser.append(buffer, n);
    }

    auto session = std::make_shared<Session>(out, std::move(language));
    session->begin();
    std::thread control([session, in, parser = std::move(parser)]() mutable {
        dictationpipe::Frame f;
        for (;;) {
            int r = parser.next(f);
            if (r > 0) {
                if (f.type == dictationpipe::Type::Finish) session->finish();
                else if (f.type == dictationpipe::Type::Cancel) {
                    session->cancel();
                    return;
                }
                continue;
            }
            if (r < 0) {
                session->cancel();
                return;
            }
            char buffer[1024];
            DWORD n = 0;
            if (!ReadFile(in, buffer, sizeof buffer, &n, nullptr) || n == 0) {
                session->cancel();
                return;
            }
            parser.append(buffer, n);
        }
    });
    session->join();
    control.detach();
    return 0;
}

}  // namespace dictationworker
