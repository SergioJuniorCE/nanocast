// Input pipe reader for the extension helper: the platform half of extmain.cpp's stdin reader thread.
// Reads line-delimited JSON without blocking the helper's timer loop.
#include <stdlib.h>
#include <string.h>
#include "windows.h"

typedef struct {
    char *data;
    size_t len;
} Line;

typedef struct {
    Line *lines;
    size_t count;
    int eof;
} ExtInputBatch;

typedef struct {
    HANDLE input;
    HANDLE event;
    HANDLE thread;
    CRITICAL_SECTION lock;
    Line *lines;
    size_t count;
    size_t cap;
    int eof;
} ExtInput;

static void push_line(Line **lines, size_t *count, size_t *cap, char *data, size_t len) {
    if (*count == *cap) {
        size_t next = *cap ? *cap * 2 : 16;
        Line *grown = (Line *)realloc(*lines, next * sizeof(Line));
        if (!grown) {
            free(data);
            return;
        }
        *lines = grown;
        *cap = next;
    }
    (*lines)[*count].data = data;
    (*lines)[*count].len = len;
    (*count)++;
}

static DWORD WINAPI reader_main(LPVOID arg) {
    ExtInput *in = (ExtInput *)arg;
    char *pending = NULL;
    size_t pending_len = 0, pending_cap = 0;
    char buffer[4096];
    for (;;) {
        DWORD count = 0;
        if (!ReadFile(in->input, buffer, sizeof buffer, &count, NULL) || count == 0) break;
        if (pending_len + count > pending_cap) {
            size_t next = pending_cap ? pending_cap : 4096;
            while (next < pending_len + count) next *= 2;
            char *grown = (char *)realloc(pending, next);
            if (!grown) break;
            pending = grown;
            pending_cap = next;
        }
        memcpy(pending + pending_len, buffer, count);
        pending_len += count;
        Line *lines = NULL;
        size_t line_count = 0, line_cap = 0;
        size_t start = 0;
        for (;;) {
            size_t newline = start;
            while (newline < pending_len && pending[newline] != '\n') newline++;
            if (newline >= pending_len) break;
            size_t line_len = newline - start;
            if (line_len > 0 && pending[start + line_len - 1] == '\r') line_len--;
            if (line_len > 0) {
                char *copy = (char *)malloc(line_len + 1);
                if (copy) {
                    memcpy(copy, pending + start, line_len);
                    copy[line_len] = 0;
                    push_line(&lines, &line_count, &line_cap, copy, line_len);
                }
            }
            start = newline + 1;
        }
        if (start > 0) {
            memmove(pending, pending + start, pending_len - start);
            pending_len -= start;
        }
        if (line_count > 0) {
            EnterCriticalSection(&in->lock);
            for (size_t i = 0; i < line_count; i++)
                push_line(&in->lines, &in->count, &in->cap, lines[i].data, lines[i].len);
            LeaveCriticalSection(&in->lock);
            free(lines);
            SetEvent(in->event);
        }
    }
    free(pending);
    EnterCriticalSection(&in->lock);
    in->eof = 1;
    LeaveCriticalSection(&in->lock);
    SetEvent(in->event);
    return 0;
}

uint64_t ext_input_start(uint64_t input_handle) {
    ExtInput *in = (ExtInput *)calloc(1, sizeof(ExtInput));
    if (!in) return 0;
    in->input = (HANDLE)(uintptr_t)input_handle;
    InitializeCriticalSection(&in->lock);
    in->event = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!in->event) {
        DeleteCriticalSection(&in->lock);
        free(in);
        return 0;
    }
    DWORD thread_id = 0;
    in->thread = CreateThread(NULL, 0, reader_main, in, 0, &thread_id);
    if (!in->thread) {
        CloseHandle(in->event);
        DeleteCriticalSection(&in->lock);
        free(in);
        return 0;
    }
    return (uint64_t)(uintptr_t)in;
}

uint64_t ext_input_wait(uint64_t handle, uint32_t timeout_ms) {
    ExtInput *in = (ExtInput *)(uintptr_t)handle;
    if (!in) return 0;
    WaitForSingleObject(in->event, timeout_ms);
    ResetEvent(in->event);
    ExtInputBatch *batch = (ExtInputBatch *)calloc(1, sizeof(ExtInputBatch));
    if (!batch) return 0;
    EnterCriticalSection(&in->lock);
    batch->lines = in->lines;
    batch->count = in->count;
    in->lines = NULL;
    in->count = 0;
    in->cap = 0;
    batch->eof = in->eof;
    LeaveCriticalSection(&in->lock);
    return (uint64_t)(uintptr_t)batch;
}

uint64_t ext_batch_count(uint64_t handle) {
    ExtInputBatch *batch = (ExtInputBatch *)(uintptr_t)handle;
    return batch ? (uint64_t)batch->count : 0;
}

uint64_t ext_batch_line(uint64_t handle, uint64_t index) {
    ExtInputBatch *batch = (ExtInputBatch *)(uintptr_t)handle;
    if (!batch || index >= batch->count) return 0;
    return (uint64_t)(uintptr_t)batch->lines[index].data;
}

uint64_t ext_batch_line_len(uint64_t handle, uint64_t index) {
    ExtInputBatch *batch = (ExtInputBatch *)(uintptr_t)handle;
    if (!batch || index >= batch->count) return 0;
    return (uint64_t)batch->lines[index].len;
}

int32_t ext_batch_eof(uint64_t handle) {
    ExtInputBatch *batch = (ExtInputBatch *)(uintptr_t)handle;
    return batch ? batch->eof : 0;
}

void ext_batch_free(uint64_t handle) {
    ExtInputBatch *batch = (ExtInputBatch *)(uintptr_t)handle;
    if (!batch) return;
    for (size_t i = 0; i < batch->count; i++) free(batch->lines[i].data);
    free(batch->lines);
    free(batch);
}

void ext_input_abandon(uint64_t handle) {
    (void)handle;
}

void ext_input_free(uint64_t handle) {
    ExtInput *in = (ExtInput *)(uintptr_t)handle;
    if (!in) return;
    WaitForSingleObject(in->thread, INFINITE);
    CloseHandle(in->thread);
    CloseHandle(in->event);
    EnterCriticalSection(&in->lock);
    for (size_t i = 0; i < in->count; i++) free(in->lines[i].data);
    free(in->lines);
    LeaveCriticalSection(&in->lock);
    DeleteCriticalSection(&in->lock);
    free(in);
}
