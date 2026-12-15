// Quick AI palette state: one question, streamed into the palette, Enter copies the answer.
// The stream posts its deltas and completion back to the palette window as WM_APP messages.
// AGPL-3.0, as Tinycast.
#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include "ai.h"

namespace quickai {

struct DeltaMsg {
    uint64_t generation = 0;
    std::wstring text;
};

struct DoneMsg {
    uint64_t generation = 0;
    std::wstring error;
};

struct State {
    std::wstring question, answer, error;
    bool streaming = false, hasResult = false;
    uint64_t generation = 0;
    ai::StreamHandle stream;
};

inline void cancel(State& state) {
    if (state.stream) ai::cancel(state.stream);
    state.stream.reset();
    ++state.generation;
    state.streaming = false;
}

inline void reset(State& state) {
    cancel(state);
    std::wstring().swap(state.question);
    std::wstring().swap(state.answer);
    std::wstring().swap(state.error);
    state.hasResult = false;
}

inline void start(State& state, const std::wstring& question, HWND notify, UINT deltaMessage, UINT doneMessage) {
    cancel(state);
    state.question = question;
    state.answer.clear();
    state.error.clear();
    state.hasResult = false;
    state.streaming = true;
    uint64_t gen = state.generation;
    ai::Request request;
    request.messages.push_back({L"user", question});
    state.stream = ai::stream(
        request,
        [notify, gen, deltaMessage](const std::wstring& delta) {
            auto* message = new DeltaMsg{gen, delta};
            if (!notify || !PostMessageW(notify, deltaMessage, 0, (LPARAM)message)) delete message;
        },
        [notify, gen, doneMessage](const std::wstring& error) {
            auto* message = new DoneMsg{gen, error};
            if (!notify || !PostMessageW(notify, doneMessage, 0, (LPARAM)message)) delete message;
        });
}

inline bool onDelta(State& state, uint64_t generation, const std::wstring& delta) {
    if (generation != state.generation || !state.streaming) return false;
    state.answer += delta;
    return true;
}

inline bool onDone(State& state, uint64_t generation, const std::wstring& error) {
    if (generation != state.generation) return false;
    state.streaming = false;
    state.hasResult = true;
    state.stream.reset();
    if (!error.empty() && error != ai::kCancelled) state.error = error;
    else if (error == ai::kCancelled && state.answer.empty()) state.error = L"Stopped.";
    return true;
}

}  // namespace quickai
