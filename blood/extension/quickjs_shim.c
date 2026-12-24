// The C side of NanoCast's QuickJS helper: the only code that touches JSValue.
// Blood calls these functions with integer and pointer arguments only, so the 16-byte JSValue struct
// never crosses the FFI boundary.
#include <stdlib.h>
#include <string.h>
#include "quickjs.h"

typedef int32_t (*qjs_native_cb)(uint64_t id, uint64_t ctx, uint64_t argc, uint64_t argv, uint64_t out);
static qjs_native_cb g_native_cb = NULL;

enum {
    NATIVE_EMIT = 0,
    NATIVE_LOG = 1,
    NATIVE_STORAGE_LOAD = 2,
    NATIVE_STORAGE_SAVE = 3,
    NATIVE_CACHE_LOAD = 4,
    NATIVE_CACHE_SAVE = 5,
    NATIVE_RANDOM_BYTES = 6,
    NATIVE_READ_FILE = 7,
    NATIVE_FILE_EXISTS = 8,
    NATIVE_FETCH = 9,
};

void qjs_set_native_callback(qjs_native_cb cb) { g_native_cb = cb; }

void *qjs_new_runtime(void) { return JS_NewRuntime(); }
void qjs_set_memory_limit(void *rt, uint64_t bytes) { JS_SetMemoryLimit((JSRuntime *)rt, (size_t)bytes); }
void qjs_set_max_stack(void *rt, uint64_t bytes) { JS_SetMaxStackSize((JSRuntime *)rt, (size_t)bytes); }
void *qjs_new_context(void *rt) { return JS_NewContext((JSRuntime *)rt); }
void qjs_free_context(void *ctx) { JS_FreeContext((JSContext *)ctx); }
void qjs_free_runtime(void *rt) { JS_FreeRuntime((JSRuntime *)rt); }

static JSValue invoke(JSContext *ctx, uint64_t id, int argc, JSValueConst *argv) {
    JSValue ret = JS_UNDEFINED;
    if (!g_native_cb) return ret;
    g_native_cb(id, (uint64_t)(uintptr_t)ctx, (uint64_t)(int64_t)argc,
                (uint64_t)(uintptr_t)argv, (uint64_t)(uintptr_t)&ret);
    return ret;
}

static JSValue native_emit(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    (void)self;
    return invoke(ctx, NATIVE_EMIT, argc, argv);
}
static JSValue native_log(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    (void)self;
    return invoke(ctx, NATIVE_LOG, argc, argv);
}
static JSValue native_storage_load(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    (void)self;
    return invoke(ctx, NATIVE_STORAGE_LOAD, argc, argv);
}
static JSValue native_storage_save(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    (void)self;
    return invoke(ctx, NATIVE_STORAGE_SAVE, argc, argv);
}
static JSValue native_cache_load(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    (void)self;
    return invoke(ctx, NATIVE_CACHE_LOAD, argc, argv);
}
static JSValue native_cache_save(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    (void)self;
    return invoke(ctx, NATIVE_CACHE_SAVE, argc, argv);
}
static JSValue native_random_bytes(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    (void)self;
    return invoke(ctx, NATIVE_RANDOM_BYTES, argc, argv);
}
static JSValue native_read_file(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    (void)self;
    return invoke(ctx, NATIVE_READ_FILE, argc, argv);
}
static JSValue native_file_exists(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    (void)self;
    return invoke(ctx, NATIVE_FILE_EXISTS, argc, argv);
}
static JSValue native_fetch(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    (void)self;
    return invoke(ctx, NATIVE_FETCH, argc, argv);
}

void qjs_setup_native(void *ctx_ptr) {
    JSContext *ctx = (JSContext *)ctx_ptr;
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue native = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, native, "emit", JS_NewCFunction(ctx, native_emit, "emit", 1));
    JS_SetPropertyStr(ctx, native, "log", JS_NewCFunction(ctx, native_log, "log", 2));
    JS_SetPropertyStr(ctx, native, "storageLoad",
                      JS_NewCFunction(ctx, native_storage_load, "storageLoad", 0));
    JS_SetPropertyStr(ctx, native, "storageSave",
                      JS_NewCFunction(ctx, native_storage_save, "storageSave", 1));
    JS_SetPropertyStr(ctx, native, "cacheLoad", JS_NewCFunction(ctx, native_cache_load, "cacheLoad", 0));
    JS_SetPropertyStr(ctx, native, "cacheSave", JS_NewCFunction(ctx, native_cache_save, "cacheSave", 1));
    JS_SetPropertyStr(ctx, native, "randomBytes",
                      JS_NewCFunction(ctx, native_random_bytes, "randomBytes", 1));
    JS_SetPropertyStr(ctx, native, "readFile", JS_NewCFunction(ctx, native_read_file, "readFile", 1));
    JS_SetPropertyStr(ctx, native, "fileExists",
                      JS_NewCFunction(ctx, native_file_exists, "fileExists", 1));
    JS_SetPropertyStr(ctx, native, "fetch", JS_NewCFunction(ctx, native_fetch, "fetch", 6));
    JS_SetPropertyStr(ctx, global, "__native", native);
    JS_FreeValue(ctx, global);
}

int32_t qjs_eval(void *ctx_ptr, const char *code, uint64_t len, const char *filename,
                 uint64_t filename_len) {
    JSContext *ctx = (JSContext *)ctx_ptr;
    char *name = (char *)malloc((size_t)filename_len + 1);
    if (!name) return 0;
    memcpy(name, filename, (size_t)filename_len);
    name[filename_len] = 0;
    JSValue evaluated = JS_Eval(ctx, code, (size_t)len, name, JS_EVAL_TYPE_GLOBAL);
    free(name);
    int32_t ok = !JS_IsException(evaluated);
    JS_FreeValue(ctx, evaluated);
    return ok;
}

// Copies handed to Blood keep their length in front, since a JavaScript string may hold NUL.
void qjs_free(void *ptr) {
    if (ptr) free((char *)ptr - sizeof(uint64_t));
}

static char *copy_cstr(const char *text, size_t len) {
    char *block = (char *)malloc(sizeof(uint64_t) + len + 1);
    if (!block) return NULL;
    uint64_t kept = len;
    memcpy(block, &kept, sizeof kept);
    char *out = block + sizeof kept;
    if (len) memcpy(out, text, len);
    out[len] = 0;
    return out;
}

void *qjs_take_exception(void *ctx_ptr) {
    JSContext *ctx = (JSContext *)ctx_ptr;
    JSValue exception = JS_GetException(ctx);
    size_t len = 0;
    const char *text = JS_ToCStringLen(ctx, &len, exception);
    char *out;
    if (text) {
        out = copy_cstr(text, len);
        JS_FreeCString(ctx, text);
    } else {
        out = copy_cstr("", 0);
    }
    JS_FreeValue(ctx, exception);
    return out;
}

uint64_t qjs_cstr_len(const char *text) {
    uint64_t len = 0;
    if (text) memcpy(&len, text - sizeof len, sizeof len);
    return len;
}

void qjs_copy_bytes(uint64_t from_addr, uint8_t *out, uint64_t count) {
    if (count) memcpy(out, (const void *)(uintptr_t)from_addr, (size_t)count);
}

uint64_t qjs_arg_string(void *ctx_ptr, uint64_t argc, uint64_t argv, uint64_t index) {
    if (!ctx_ptr || !argv || index >= argc) return (uint64_t)(uintptr_t)copy_cstr("", 0);
    JSContext *ctx = (JSContext *)ctx_ptr;
    JSValueConst *args = (JSValueConst *)(uintptr_t)argv;
    size_t len = 0;
    const char *text = JS_ToCStringLen(ctx, &len, args[index]);
    char *out;
    if (text) {
        out = copy_cstr(text, len);
        JS_FreeCString(ctx, text);
    } else {
        out = copy_cstr("", 0);
    }
    return (uint64_t)(uintptr_t)out;
}

int32_t qjs_arg_to_i32(void *ctx_ptr, uint64_t argc, uint64_t argv, uint64_t index, int32_t *out) {
    if (!ctx_ptr || !argv || index >= argc) return -1;
    JSContext *ctx = (JSContext *)ctx_ptr;
    JSValueConst *args = (JSValueConst *)(uintptr_t)argv;
    return JS_ToInt32(ctx, out, args[index]);
}

int32_t qjs_arg_bool(void *ctx_ptr, uint64_t argc, uint64_t argv, uint64_t index) {
    if (!ctx_ptr || !argv || index >= argc) return 0;
    JSContext *ctx = (JSContext *)ctx_ptr;
    JSValueConst *args = (JSValueConst *)(uintptr_t)argv;
    return JS_ToBool(ctx, args[index]) != 0 ? 1 : 0;
}

void qjs_ret_undefined(uint64_t out) { *(JSValue *)(uintptr_t)out = JS_UNDEFINED; }

void qjs_ret_null(uint64_t out) { *(JSValue *)(uintptr_t)out = JS_NULL; }

void qjs_ret_bool(uint64_t out, void *ctx, int32_t value) {
    *(JSValue *)(uintptr_t)out = JS_NewBool((JSContext *)ctx, value != 0);
}

void qjs_ret_string(uint64_t out, void *ctx, const char *data, uint64_t len) {
    if (!data || len == 0) {
        *(JSValue *)(uintptr_t)out = JS_NewStringLen((JSContext *)ctx, "", 0);
        return;
    }
    *(JSValue *)(uintptr_t)out = JS_NewStringLen((JSContext *)ctx, data, (size_t)len);
}

static int32_t call_method(JSContext *ctx, const char *method, int argc, JSValueConst *args) {
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue api = JS_GetPropertyStr(ctx, global, "__nanocast");
    JSValue fn = JS_GetPropertyStr(ctx, api, method);
    JSValue result = JS_Call(ctx, fn, api, argc, args);
    int32_t ok = !JS_IsException(result);
    JS_FreeValue(ctx, result);
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, api);
    JS_FreeValue(ctx, global);
    return ok;
}

static JSValue make_string(JSContext *ctx, const char *data, uint64_t len) {
    if (!data || len == 0) return JS_NewStringLen(ctx, "", 0);
    return JS_NewStringLen(ctx, data, (size_t)len);
}

int32_t qjs_call_start(void *ctx_ptr, const char *config, uint64_t config_len, const char *code,
                       uint64_t code_len, const char *filename, uint64_t filename_len, const char *dirname,
                       uint64_t dirname_len) {
    JSContext *ctx = (JSContext *)ctx_ptr;
    JSValue args[4];
    args[0] = make_string(ctx, config, config_len);
    args[1] = make_string(ctx, code, code_len);
    args[2] = make_string(ctx, filename, filename_len);
    args[3] = make_string(ctx, dirname, dirname_len);
    int32_t ok = call_method(ctx, "start", 4, args);
    for (int i = 0; i < 4; i++) JS_FreeValue(ctx, args[i]);
    return ok;
}

int32_t qjs_call_search(void *ctx_ptr, const char *text, uint64_t len) {
    JSContext *ctx = (JSContext *)ctx_ptr;
    JSValue arg = make_string(ctx, text, len);
    int32_t ok = call_method(ctx, "search", 1, &arg);
    JS_FreeValue(ctx, arg);
    return ok;
}

int32_t qjs_call_back(void *ctx_ptr) {
    return call_method((JSContext *)ctx_ptr, "back", 0, NULL);
}

int32_t qjs_call_action(void *ctx_ptr, const char *handler, uint64_t handler_len, const char *args,
                        uint64_t args_len) {
    JSContext *ctx = (JSContext *)ctx_ptr;
    JSValue argv[2];
    argv[0] = make_string(ctx, handler, handler_len);
    argv[1] = make_string(ctx, args, args_len);
    int32_t ok = call_method(ctx, "action", 2, argv);
    JS_FreeValue(ctx, argv[0]);
    JS_FreeValue(ctx, argv[1]);
    return ok;
}

int32_t qjs_call_flush_render(void *ctx_ptr, int32_t *rendered) {
    JSContext *ctx = (JSContext *)ctx_ptr;
    if (rendered) *rendered = 0;
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue api = JS_GetPropertyStr(ctx, global, "__nanocast");
    JSValue fn = JS_GetPropertyStr(ctx, api, "flushRender");
    JSValue result = JS_Call(ctx, fn, api, 0, NULL);
    int32_t ok = !JS_IsException(result);
    if (ok && rendered) {
        int32_t value = 0;
        if (JS_ToInt32(ctx, &value, result) == 0) *rendered = value;
    }
    JS_FreeValue(ctx, result);
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, api);
    JS_FreeValue(ctx, global);
    return ok;
}

int32_t qjs_call_run_timers(void *ctx_ptr) {
    return call_method((JSContext *)ctx_ptr, "runTimers", 0, NULL);
}

int32_t qjs_call_next_timer_delay(void *ctx_ptr, double *delay) {
    JSContext *ctx = (JSContext *)ctx_ptr;
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue api = JS_GetPropertyStr(ctx, global, "__nanocast");
    JSValue fn = JS_GetPropertyStr(ctx, api, "nextTimerDelay");
    JSValue result = JS_Call(ctx, fn, api, 0, NULL);
    int32_t ok = !JS_IsException(result);
    if (ok && delay) {
        double value = 0;
        if (JS_ToFloat64(ctx, &value, result) == 0) *delay = value;
    }
    JS_FreeValue(ctx, result);
    JS_FreeValue(ctx, fn);
    JS_FreeValue(ctx, api);
    JS_FreeValue(ctx, global);
    return ok;
}

int32_t qjs_execute_pending_job(void *rt, void **job_ctx) {
    if (job_ctx) *job_ctx = NULL;
    return JS_ExecutePendingJob((JSRuntime *)rt, (JSContext **)job_ctx);
}

void qjs_set_opaque(void *ctx_ptr, uint64_t opaque) {
    JSContext *ctx = (JSContext *)ctx_ptr;
    JS_SetRuntimeOpaque(JS_GetRuntime(ctx), (void *)(uintptr_t)opaque);
}

uint64_t qjs_get_opaque(void *ctx_ptr) {
    JSContext *ctx = (JSContext *)ctx_ptr;
    return (uint64_t)(uintptr_t)JS_GetRuntimeOpaque(JS_GetRuntime(ctx));
}
