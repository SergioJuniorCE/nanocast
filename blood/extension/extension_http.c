// WinHTTP fetch for the extension helper: the platform half of extmain.cpp's performFetch/nativeFetch.
// Runs the request on a worker thread and times out without waiting for a slow server.
#include <stdlib.h>
#include <string.h>
#include "windows.h"

typedef void *HINTERNET;
typedef unsigned short INTERNET_PORT;
typedef const WCHAR *LPCWSTR;

#define WINHTTP_ACCESS_TYPE_DEFAULT_PROXY 0
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#define WINHTTP_FLAG_SECURE 0x00800000
#define WINHTTP_QUERY_STATUS_CODE 19
#define WINHTTP_QUERY_STATUS_TEXT 20
#define WINHTTP_QUERY_RAW_HEADERS_CRLF 22
#define WINHTTP_QUERY_FLAG_NUMBER 0x20000000
#define INTERNET_SCHEME_HTTP 1
#define INTERNET_SCHEME_HTTPS 2
#define MAX_RESPONSE_BYTES (16u << 20)

typedef struct _URL_COMPONENTS {
    DWORD dwStructSize;
    LPWSTR lpszScheme;
    DWORD dwSchemeLength;
    DWORD nScheme;
    LPWSTR lpszHostName;
    DWORD dwHostNameLength;
    INTERNET_PORT nPort;
    LPWSTR lpszUserName;
    DWORD dwUserNameLength;
    LPWSTR lpszPassword;
    DWORD dwPasswordLength;
    LPWSTR lpszUrlPath;
    DWORD dwUrlPathLength;
    LPWSTR lpszExtraInfo;
    DWORD dwExtraInfoLength;
} URL_COMPONENTS;

__declspec(dllimport) BOOL WINAPI WinHttpCrackUrl(LPCWSTR, DWORD, DWORD, URL_COMPONENTS *);
__declspec(dllimport) HINTERNET WINAPI WinHttpOpen(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD);
__declspec(dllimport) BOOL WINAPI WinHttpSetTimeouts(HINTERNET, int, int, int, int);
__declspec(dllimport) HINTERNET WINAPI WinHttpConnect(HINTERNET, LPCWSTR, INTERNET_PORT, DWORD);
__declspec(dllimport) HINTERNET WINAPI WinHttpOpenRequest(HINTERNET, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR *, DWORD);
__declspec(dllimport) BOOL WINAPI WinHttpSendRequest(HINTERNET, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, ULONG_PTR);
__declspec(dllimport) BOOL WINAPI WinHttpReceiveResponse(HINTERNET, LPVOID);
__declspec(dllimport) BOOL WINAPI WinHttpQueryHeaders(HINTERNET, DWORD, LPCWSTR, LPVOID, LPDWORD, LPDWORD);
__declspec(dllimport) BOOL WINAPI WinHttpQueryDataAvailable(HINTERNET, LPDWORD);
__declspec(dllimport) BOOL WINAPI WinHttpReadData(HINTERNET, LPVOID, DWORD, LPDWORD);
__declspec(dllimport) BOOL WINAPI WinHttpCloseHandle(HINTERNET);

typedef struct {
    int kind;
    unsigned long status;
    char *status_text;
    size_t status_text_len;
    char *body;
    size_t body_len;
    char *headers;
    size_t headers_len;
    char *error;
    size_t error_len;
} HttpOut;

typedef struct HttpShared {
    CRITICAL_SECTION lock;
    LONG refs;
    HttpOut out;
    char *method;
    char *url;
    char *headers;
    char *body;
    size_t body_len;
    int has_body;
    int timeout_ms;
} HttpShared;

typedef struct {
    char *data;
    size_t len;
    size_t cap;
    int failed;
} Buf;

static void buf_add(Buf *b, const char *data, size_t len) {
    if (b->failed) return;
    if (b->len + len + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap < b->len + len + 1) cap *= 2;
        char *next = (char *)realloc(b->data, cap);
        if (!next) {
            b->failed = 1;
            return;
        }
        b->data = next;
        b->cap = cap;
    }
    if (len) memcpy(b->data + b->len, data, len);
    b->len += len;
    b->data[b->len] = 0;
}

static char *dup_bytes(const char *data, size_t len) {
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    if (len) memcpy(out, data, len);
    out[len] = 0;
    return out;
}

static WCHAR *wide_from_utf8(const char *text, size_t len) {
    int count = MultiByteToWideChar(CP_UTF8, 0, text, (int)len, NULL, 0);
    if (count <= 0) {
        if (len == 0) {
            WCHAR *empty = (WCHAR *)malloc(sizeof(WCHAR));
            if (empty) empty[0] = 0;
            return empty;
        }
        return NULL;
    }
    WCHAR *out = (WCHAR *)malloc(((size_t)count + 1) * sizeof(WCHAR));
    if (!out) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, text, (int)len, out, count);
    out[count] = 0;
    return out;
}

static char *utf8_from_wide(const WCHAR *text, int units, size_t *out_len) {
    if (out_len) *out_len = 0;
    if (!text || units <= 0) return dup_bytes("", 0);
    int bytes = WideCharToMultiByte(CP_UTF8, 0, text, units, NULL, 0, NULL, NULL);
    if (bytes <= 0) return dup_bytes("", 0);
    char *out = (char *)malloc((size_t)bytes + 1);
    if (!out) return NULL;
    WideCharToMultiByte(CP_UTF8, 0, text, units, out, bytes, NULL, NULL);
    out[bytes] = 0;
    if (out_len) *out_len = (size_t)bytes;
    return out;
}

static size_t wide_len(const WCHAR *text, size_t room) {
    size_t i = 0;
    while (i < room && text[i]) i++;
    return i;
}

static void set_error(HttpOut *out, const char *message) {
    out->kind = 0;
    out->error = dup_bytes(message, strlen(message));
    out->error_len = out->error ? strlen(message) : 0;
}

static void set_error_parts(HttpOut *out, const char *prefix, const char *text) {
    Buf b;
    memset(&b, 0, sizeof b);
    buf_add(&b, prefix, strlen(prefix));
    buf_add(&b, text ? text : "", text ? strlen(text) : 0);
    out->kind = 0;
    if (b.failed) {
        free(b.data);
        set_error(out, prefix);
        return;
    }
    out->error = b.data ? b.data : dup_bytes("", 0);
    out->error_len = out->error ? b.len : 0;
}

static void set_error_code(HttpOut *out, const char *prefix, unsigned long code) {
    char text[128];
    int n = 0;
    while (prefix[n] && n < 96) {
        text[n] = prefix[n];
        n++;
    }
    char digits[24];
    int d = 0;
    if (code == 0) digits[d++] = '0';
    while (code > 0 && d < 20) {
        digits[d++] = (char)('0' + code % 10);
        code /= 10;
    }
    while (d > 0 && n < 120) text[n++] = digits[--d];
    if (n < 126) text[n++] = ')';
    text[n] = 0;
    set_error(out, text);
}

static void perform_fetch(HttpShared *sh) {
    HttpOut *out = &sh->out;
    memset(out, 0, sizeof(*out));
    char *url_utf8 = sh->url ? sh->url : "";
    WCHAR *url = wide_from_utf8(url_utf8, strlen(url_utf8));
    URL_COMPONENTS uc;
    memset(&uc, 0, sizeof uc);
    uc.dwStructSize = sizeof uc;
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (!url || !*url || !WinHttpCrackUrl(url, (DWORD)wide_len(url, 32768), 0, &uc) ||
        (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS) || !uc.lpszHostName ||
        uc.dwHostNameLength == 0) {
        set_error_parts(out, "Invalid URL: ", url_utf8);
        free(url);
        return;
    }
    size_t host_len = 0;
    char *host_utf8 = utf8_from_wide(uc.lpszHostName, (int)uc.dwHostNameLength, &host_len);
    WCHAR *host = wide_from_utf8(host_utf8 ? host_utf8 : "", host_utf8 ? host_len : 0);
    if (!host) {
        set_error(out, "Could not open WinHTTP.");
        free(host_utf8);
        free(url);
        return;
    }
    size_t path_len = uc.lpszUrlPath ? uc.dwUrlPathLength : 0;
    size_t extra_len = uc.lpszExtraInfo ? uc.dwExtraInfoLength : 0;
    WCHAR *target = (WCHAR *)malloc((path_len + extra_len + 2) * sizeof(WCHAR));
    if (!target) {
        set_error(out, "Could not open WinHTTP.");
        free(host);
        free(host_utf8);
        free(url);
        return;
    }
    size_t target_len = 0;
    if (path_len) {
        memcpy(target, uc.lpszUrlPath, path_len * sizeof(WCHAR));
        target_len = path_len;
    }
    if (extra_len) {
        memcpy(target + target_len, uc.lpszExtraInfo, extra_len * sizeof(WCHAR));
        target_len += extra_len;
    }
    if (target_len == 0) {
        target[0] = L'/';
        target_len = 1;
    }
    target[target_len] = 0;

    const char *method_text = (sh->method && *sh->method) ? sh->method : "GET";
    WCHAR *method = wide_from_utf8(method_text, strlen(method_text));
    WCHAR *header_block = NULL;
    if (sh->headers && sh->headers[0]) {
        header_block = wide_from_utf8(sh->headers, strlen(sh->headers));
    }

    HINTERNET session = NULL, connect = NULL, request = NULL;
    session = WinHttpOpen(L"NanoCast/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, NULL, NULL, 0);
    if (!session) session = WinHttpOpen(L"NanoCast/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, NULL, NULL, 0);
    if (!session) {
        set_error(out, "Could not open WinHTTP.");
        goto done;
    }
    WinHttpSetTimeouts(session, sh->timeout_ms, sh->timeout_ms, sh->timeout_ms, sh->timeout_ms);
    connect = WinHttpConnect(session, host, uc.nPort, 0);
    if (!connect) {
        set_error_parts(out, "Could not connect to ", host_utf8 ? host_utf8 : "");
        goto done;
    }
    DWORD flags = uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
    request = WinHttpOpenRequest(connect, method, target, NULL, NULL, NULL, flags);
    if (!request) {
        set_error(out, "Could not create the HTTP request.");
        goto done;
    }
    {
        DWORD header_len = header_block ? (DWORD)wide_len(header_block, 1u << 30) : 0;
        DWORD body_len = sh->has_body ? (DWORD)sh->body_len : 0;
        LPVOID body_ptr = sh->has_body && body_len ? (LPVOID)sh->body : NULL;
        if (!WinHttpSendRequest(request, header_block, header_len, body_ptr, body_len, body_len, 0)) {
            set_error_code(out, "Request failed (", GetLastError());
            goto done;
        }
    }
    if (!WinHttpReceiveResponse(request, NULL)) {
        set_error_code(out, "No response (", GetLastError());
        goto done;
    }
    {
        DWORD status = 0, status_size = sizeof status;
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &status,
                            &status_size, NULL);
        WCHAR status_text[256];
        memset(status_text, 0, sizeof status_text);
        DWORD status_text_size = sizeof status_text;
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_TEXT, NULL, status_text, &status_text_size, NULL);
        size_t status_units = wide_len(status_text, 256);
        size_t status_len = 0;
        out->status = status;
        out->status_text = utf8_from_wide(status_text, (int)status_units, &status_len);
        out->status_text_len = out->status_text ? status_len : 0;
    }
    {
        DWORD raw_size = 0;
        WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, NULL, NULL, &raw_size, NULL);
        if (raw_size > 0) {
            WCHAR *raw = (WCHAR *)calloc((size_t)(raw_size / sizeof(WCHAR)) + 1, sizeof(WCHAR));
            if (raw) {
                DWORD size = raw_size;
                if (WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, NULL, raw, &size, NULL)) {
                    size_t units = wide_len(raw, (size_t)(raw_size / sizeof(WCHAR)) + 1);
                    size_t converted = 0;
                    out->headers = utf8_from_wide(raw, (int)units, &converted);
                    out->headers_len = out->headers ? converted : 0;
                }
                free(raw);
            }
        }
    }
    {
        Buf body;
        memset(&body, 0, sizeof body);
        for (;;) {
            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(request, &available)) {
                set_error_code(out, "Could not read the response (", GetLastError());
                free(body.data);
                goto done;
            }
            if (!available) break;
            char buffer[8192];
            DWORD want = available < sizeof buffer ? available : (DWORD)sizeof buffer;
            DWORD got = 0;
            if (!WinHttpReadData(request, buffer, want, &got)) {
                set_error_code(out, "Could not read the response (", GetLastError());
                free(body.data);
                goto done;
            }
            if (!got) break;
            if (body.len + got > MAX_RESPONSE_BYTES) {
                set_error(out, "Response is too large.");
                free(body.data);
                goto done;
            }
            buf_add(&body, buffer, got);
            if (body.failed) {
                set_error(out, "Response is too large.");
                free(body.data);
                goto done;
            }
        }
        out->kind = 1;
        out->body = body.data ? body.data : dup_bytes("", 0);
        out->body_len = body.len;
        if (!out->status_text) out->status_text = dup_bytes("", 0);
        if (!out->headers) out->headers = dup_bytes("", 0);
    }

done:
    if (request) WinHttpCloseHandle(request);
    if (connect) WinHttpCloseHandle(connect);
    if (session) WinHttpCloseHandle(session);
    free(header_block);
    free(method);
    free(target);
    free(host);
    free(host_utf8);
    free(url);
}

static void free_out(HttpOut *out) {
    free(out->status_text);
    free(out->body);
    free(out->headers);
    free(out->error);
    memset(out, 0, sizeof(*out));
}

static void release_shared(HttpShared *sh) {
    EnterCriticalSection(&sh->lock);
    sh->refs--;
    LONG last = sh->refs == 0;
    LeaveCriticalSection(&sh->lock);
    if (!last) return;
    DeleteCriticalSection(&sh->lock);
    free_out(&sh->out);
    free(sh->method);
    free(sh->url);
    free(sh->headers);
    free(sh->body);
    free(sh);
}

static DWORD WINAPI http_thread(LPVOID arg) {
    HttpShared *sh = (HttpShared *)arg;
    perform_fetch(sh);
    release_shared(sh);
    return 0;
}

static char *copy_param(uint64_t ptr, uint64_t len) {
    if (!ptr || len == 0) return dup_bytes("", 0);
    return dup_bytes((const char *)(uintptr_t)ptr, (size_t)len);
}

static HttpOut *alloc_out(void) {
    HttpOut *out = (HttpOut *)calloc(1, sizeof(HttpOut));
    return out;
}

uint64_t ext_http_fetch(uint64_t method_ptr, uint64_t method_len, uint64_t url_ptr, uint64_t url_len,
                        uint64_t headers_ptr, uint64_t headers_len, uint64_t body_ptr, uint64_t body_len,
                        int32_t has_body, uint32_t timeout_ms) {
    HttpShared *sh = (HttpShared *)calloc(1, sizeof(HttpShared));
    if (!sh) {
        HttpOut *out = alloc_out();
        if (out) set_error(out, "Could not open WinHTTP.");
        return (uint64_t)(uintptr_t)out;
    }
    InitializeCriticalSection(&sh->lock);
    sh->refs = 2;
    sh->method = copy_param(method_ptr, method_len);
    sh->url = copy_param(url_ptr, url_len);
    sh->headers = copy_param(headers_ptr, headers_len);
    sh->body = copy_param(body_ptr, body_len);
    sh->body_len = body_len;
    sh->has_body = has_body != 0;
    sh->timeout_ms = (int)timeout_ms;
    if (!sh->method || !sh->url || !sh->headers || !sh->body) {
        HttpOut *out = alloc_out();
        if (out) set_error(out, "Could not open WinHTTP.");
        release_shared(sh);
        return (uint64_t)(uintptr_t)out;
    }
    DWORD thread_id = 0;
    HANDLE thread = CreateThread(NULL, 0, http_thread, sh, 0, &thread_id);
    if (!thread) {
        HttpOut *out = alloc_out();
        if (out) set_error(out, "Could not open WinHTTP.");
        release_shared(sh);
        return (uint64_t)(uintptr_t)out;
    }
    DWORD waited = WaitForSingleObject(thread, timeout_ms);
    if (waited == WAIT_OBJECT_0) {
        CloseHandle(thread);
        HttpOut *out = alloc_out();
        if (!out) {
            release_shared(sh);
            return 0;
        }
        /* Move the completed result out of the shared block. */
        *out = sh->out;
        memset(&sh->out, 0, sizeof sh->out);
        release_shared(sh);
        return (uint64_t)(uintptr_t)out;
    }
    /* Timed out: the worker keeps its copy alive and finishes on its own. */
    CloseHandle(thread);
    release_shared(sh);
    HttpOut *out = alloc_out();
    if (out) set_error(out, "Request timed out");
    return (uint64_t)(uintptr_t)out;
}

int32_t ext_http_result_kind(uint64_t handle) {
    HttpOut *out = (HttpOut *)(uintptr_t)handle;
    return out ? out->kind : 0;
}

uint32_t ext_http_result_status(uint64_t handle) {
    HttpOut *out = (HttpOut *)(uintptr_t)handle;
    return out ? (uint32_t)out->status : 0;
}

uint64_t ext_http_result_status_text(uint64_t handle) {
    HttpOut *out = (HttpOut *)(uintptr_t)handle;
    return out ? (uint64_t)(uintptr_t)out->status_text : 0;
}

uint64_t ext_http_result_status_text_len(uint64_t handle) {
    HttpOut *out = (HttpOut *)(uintptr_t)handle;
    return out ? (uint64_t)out->status_text_len : 0;
}

uint64_t ext_http_result_body(uint64_t handle) {
    HttpOut *out = (HttpOut *)(uintptr_t)handle;
    return out ? (uint64_t)(uintptr_t)out->body : 0;
}

uint64_t ext_http_result_body_len(uint64_t handle) {
    HttpOut *out = (HttpOut *)(uintptr_t)handle;
    return out ? (uint64_t)out->body_len : 0;
}

uint64_t ext_http_result_headers(uint64_t handle) {
    HttpOut *out = (HttpOut *)(uintptr_t)handle;
    return out ? (uint64_t)(uintptr_t)out->headers : 0;
}

uint64_t ext_http_result_headers_len(uint64_t handle) {
    HttpOut *out = (HttpOut *)(uintptr_t)handle;
    return out ? (uint64_t)out->headers_len : 0;
}

uint64_t ext_http_result_error(uint64_t handle) {
    HttpOut *out = (HttpOut *)(uintptr_t)handle;
    return out ? (uint64_t)(uintptr_t)out->error : 0;
}

uint64_t ext_http_result_error_len(uint64_t handle) {
    HttpOut *out = (HttpOut *)(uintptr_t)handle;
    return out ? (uint64_t)out->error_len : 0;
}

void ext_http_result_free(uint64_t handle) {
    HttpOut *out = (HttpOut *)(uintptr_t)handle;
    if (!out) return;
    free_out(out);
    free(out);
}
