// nanocast-ext helper: runs one Raycast extension command with goja in its own
// process, speaking the same line-delimited JSON protocol as the C++ helper.
package exthelper

import (
	"bufio"
	"context"
	"crypto/rand"
	_ "embed"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"os"
	"path/filepath"
	"runtime"
	"strings"
	"time"

	"github.com/SergioJuniorCE/nanocast/internal/ext"
	"github.com/dop251/goja"
)

//go:embed extruntime.js
var runtimeJS string

// runtimePrelude supplies the web globals QuickJS provided to the C++ helper
// but goja does not implement: queueMicrotask, btoa and atob.
const runtimePrelude = `(function () {
  if (typeof globalThis.queueMicrotask !== "function") {
    globalThis.queueMicrotask = function (fn) {
      Promise.resolve().then(function () { fn(); });
    };
  }
  var alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  if (typeof globalThis.btoa !== "function") {
    globalThis.btoa = function (input) {
      var s = String(input), out = "";
      for (var i = 0; i < s.length; i += 3) {
        var a = s.charCodeAt(i), b = i + 1 < s.length ? s.charCodeAt(i + 1) : 0,
            c = i + 2 < s.length ? s.charCodeAt(i + 2) : 0;
        var n = (a << 16) | (b << 8) | c;
        out += alphabet[(n >> 18) & 63] + alphabet[(n >> 12) & 63] +
               (i + 1 < s.length ? alphabet[(n >> 6) & 63] : "=") +
               (i + 2 < s.length ? alphabet[n & 63] : "=");
      }
      return out;
    };
  }
  if (typeof globalThis.atob !== "function") {
    globalThis.atob = function (input) {
      var s = String(input).replace(/[^A-Za-z0-9+/=]/g, ""), out = "";
      for (var i = 0; i < s.length; i += 4) {
        var a = alphabet.indexOf(s[i]), b = alphabet.indexOf(s[i + 1] || "=");
        var c = s[i + 2] && s[i + 2] !== "=" ? alphabet.indexOf(s[i + 2]) : -1;
        var d = s[i + 3] && s[i + 3] !== "=" ? alphabet.indexOf(s[i + 3]) : -1;
        var n = (a << 18) | (b << 12) | ((c < 0 ? 0 : c) << 6) | (d < 0 ? 0 : d);
        out += String.fromCharCode((n >> 16) & 255);
        if (c >= 0) out += String.fromCharCode((n >> 8) & 255);
        if (d >= 0) out += String.fromCharCode(n & 255);
      }
      return out;
    };
  }
})();
`

type helper struct {
	vm           *goja.Runtime
	extensionDir string
	supportDir   string
	storagePath  string
	cachePath    string
	out          *os.File
}

func emitLine(w io.Writer, line string) {
	_, _ = io.WriteString(w, line+"\n")
}

func (h *helper) emitError(message string) {
	emitLine(h.out, `{"type":"error","message":`+ext.Quote(message)+`}`)
}

func exceptionText(err error) string {
	if ex, ok := err.(*goja.Exception); ok {
		if v := ex.Value(); v != nil && !goja.IsUndefined(v) && !goja.IsNull(v) {
			return v.String()
		}
	}
	if err == nil {
		return "JavaScript error"
	}
	return err.Error()
}

func (h *helper) call(method string, args ...goja.Value) (goja.Value, bool) {
	api := h.vm.Get("__nanocast")
	if api == nil || goja.IsUndefined(api) || goja.IsNull(api) {
		h.emitError("Extension runtime has no __nanocast API.")
		return nil, false
	}
	obj := api.ToObject(h.vm)
	fn, ok := goja.AssertFunction(obj.Get(method))
	if !ok {
		h.emitError("Extension runtime is missing " + method + ".")
		return nil, false
	}
	res, err := fn(obj, args...)
	if err != nil {
		h.emitError(exceptionText(err))
		return nil, false
	}
	return res, true
}

func (h *helper) callString(method string, args ...string) (string, bool) {
	vals := make([]goja.Value, len(args))
	for i, a := range args {
		vals[i] = h.vm.ToValue(a)
	}
	res, ok := h.call(method, vals...)
	if !ok {
		return "", false
	}
	if res == nil || goja.IsUndefined(res) || goja.IsNull(res) {
		return "", true
	}
	return res.String(), true
}

func (h *helper) callNumber(method string, fallback float64) float64 {
	res, ok := h.call(method)
	if !ok {
		return fallback
	}
	if res == nil || goja.IsUndefined(res) || goja.IsNull(res) {
		return fallback
	}
	f := res.ToFloat()
	if f != f { // NaN
		return fallback
	}
	return f
}

func (h *helper) pump() {
	for round := 0; round < 100; round++ {
		did := false
		res, ok := h.call("flushRender")
		if ok && res != nil && !goja.IsUndefined(res) && !goja.IsNull(res) {
			if res.ToInteger() != 0 {
				did = true
			}
		}
		if !did {
			break
		}
	}
}

func argString(call goja.FunctionCall, idx int) string {
	if idx >= len(call.Arguments) {
		return ""
	}
	v := call.Arguments[idx]
	if v == nil {
		return ""
	}
	return v.String()
}

func readStateFile(path string) string {
	if path == "" {
		return ""
	}
	info, err := os.Stat(path)
	if err != nil || info.IsDir() || info.Size() < 0 || info.Size() > 8<<20 {
		return ""
	}
	data, err := os.ReadFile(path)
	if err != nil {
		return ""
	}
	return string(data)
}

func writeStateFile(path, text string) bool {
	if path == "" {
		return false
	}
	if err := os.MkdirAll(filepath.Dir(path), 0o755); err != nil {
		return false
	}
	return os.WriteFile(path, []byte(text), 0o644) == nil
}

// hostPath maps the Windows separators the embedded extension runtime uses
// onto the host filesystem when the helper runs off Windows (tests on Linux
// and macOS). Windows builds keep the path unchanged.
func hostPath(input string) string {
	if runtime.GOOS == "windows" {
		return input
	}
	return strings.ReplaceAll(input, `\`, "/")
}

func normalizePath(input string) (string, bool) {
	if input == "" {
		return "", false
	}
	abs, err := filepath.Abs(hostPath(input))
	if err != nil {
		return "", false
	}
	return filepath.Clean(abs), true
}

func pathInside(path, root string) bool {
	if root == "" {
		return false
	}
	fullPath, ok := normalizePath(path)
	if !ok {
		return false
	}
	fullRoot, ok := normalizePath(root)
	if !ok {
		return false
	}
	if runtime.GOOS == "windows" {
		fullPath = strings.ToLower(fullPath)
		fullRoot = strings.ToLower(fullRoot)
	}
	fullRoot = strings.TrimRight(fullRoot, `\/`)
	if fullRoot == "" {
		return false
	}
	if len(fullPath) < len(fullRoot) {
		return false
	}
	if fullPath[:len(fullRoot)] != fullRoot {
		return false
	}
	if len(fullPath) == len(fullRoot) {
		return true
	}
	c := fullPath[len(fullRoot)]
	return c == '\\' || c == '/'
}

func (h *helper) allowedFilePath(path string) bool {
	return pathInside(path, h.extensionDir) || (h.supportDir != "" && pathInside(path, h.supportDir))
}

func errorJSON(message string) string {
	return `{"ok":false,"error":` + ext.Quote(message) + `}`
}

func (h *helper) performFetch(method, rawURL, headersJSON, body string, hasBody bool, timeoutMs int) string {
	u, err := url.Parse(rawURL)
	if rawURL == "" || err != nil || (u.Scheme != "http" && u.Scheme != "https") || u.Host == "" {
		return errorJSON("Invalid URL: " + rawURL)
	}
	if method == "" {
		method = "GET"
	}
	ctx, cancel := context.WithTimeout(context.Background(), time.Duration(timeoutMs)*time.Millisecond)
	defer cancel()
	var bodyReader io.Reader
	if hasBody && body != "" {
		bodyReader = strings.NewReader(body)
	}
	req, err := http.NewRequestWithContext(ctx, method, rawURL, bodyReader)
	if err != nil {
		return errorJSON("Could not create the HTTP request.")
	}
	req.Header.Set("User-Agent", "NanoCast/1.0")
	if parsed, ok := ext.ParseJSON([]byte(headersJSON)); ok {
		if list, ok := parsed.([]any); ok {
			for _, entry := range list {
				pair, ok := entry.([]any)
				if !ok || len(pair) != 2 {
					continue
				}
				name, ok1 := pair[0].(string)
				value, ok2 := pair[1].(string)
				if !ok1 || !ok2 {
					continue
				}
				name = strings.NewReplacer("\r", "_", "\n", "_", ":", "_").Replace(name)
				value = strings.NewReplacer("\r", " ", "\n", " ").Replace(value)
				if name == "" {
					continue
				}
				req.Header.Add(name, value)
			}
		}
	}
	client := &http.Client{}
	resp, err := client.Do(req)
	if err != nil {
		if ctx.Err() == context.DeadlineExceeded || os.IsTimeout(err) {
			return errorJSON("Request timed out")
		}
		return errorJSON("Request failed (" + err.Error() + ")")
	}
	defer resp.Body.Close()
	data, err := io.ReadAll(io.LimitReader(resp.Body, 16<<20+1))
	if err != nil {
		if ctx.Err() == context.DeadlineExceeded || os.IsTimeout(err) {
			return errorJSON("Request timed out")
		}
		return errorJSON("Could not read the response (" + err.Error() + ")")
	}
	if len(data) > 16<<20 {
		return errorJSON("Response is too large.")
	}
	statusText := http.StatusText(resp.StatusCode)
	var headers strings.Builder
	headers.WriteByte('[')
	first := true
	for name, values := range resp.Header {
		for _, value := range values {
			if !first {
				headers.WriteByte(',')
			}
			first = false
			headers.WriteByte('[')
			headers.WriteString(ext.Quote(name))
			headers.WriteByte(',')
			headers.WriteString(ext.Quote(value))
			headers.WriteByte(']')
		}
	}
	headers.WriteByte(']')
	return `{"ok":true,"status":` + fmt.Sprintf("%d", resp.StatusCode) +
		`,"statusText":` + ext.Quote(statusText) +
		`,"body":` + ext.Quote(string(data)) +
		`,"headers":` + headers.String() + `}`
}

func (h *helper) installNative() error {
	native := h.vm.NewObject()
	set := func(name string, fn any) {
		_ = native.Set(name, fn)
	}
	set("emit", func(call goja.FunctionCall) goja.Value {
		if len(call.Arguments) > 0 {
			emitLine(h.out, argString(call, 0))
		}
		return goja.Undefined()
	})
	set("log", func(call goja.FunctionCall) goja.Value {
		level := "log"
		if len(call.Arguments) > 0 {
			level = argString(call, 0)
		}
		message := ""
		if len(call.Arguments) > 1 {
			message = argString(call, 1)
		}
		emitLine(h.out, `{"type":"log","level":`+ext.Quote(level)+`,"message":`+ext.Quote(message)+`}`)
		return goja.Undefined()
	})
	set("storageLoad", func(goja.FunctionCall) goja.Value {
		return h.vm.ToValue(readStateFile(h.storagePath))
	})
	set("storageSave", func(call goja.FunctionCall) goja.Value {
		ok := false
		if len(call.Arguments) > 0 {
			ok = writeStateFile(h.storagePath, argString(call, 0))
		}
		return h.vm.ToValue(ok)
	})
	set("cacheLoad", func(goja.FunctionCall) goja.Value {
		return h.vm.ToValue(readStateFile(h.cachePath))
	})
	set("cacheSave", func(call goja.FunctionCall) goja.Value {
		ok := false
		if len(call.Arguments) > 0 {
			ok = writeStateFile(h.cachePath, argString(call, 0))
		}
		return h.vm.ToValue(ok)
	})
	set("randomBytes", func(call goja.FunctionCall) goja.Value {
		if len(call.Arguments) < 1 {
			return h.vm.ToValue("")
		}
		count := call.Arguments[0].ToInteger()
		if count < 0 || count > 65536 {
			return h.vm.ToValue("")
		}
		bytes := make([]byte, count)
		if count > 0 {
			if _, err := rand.Read(bytes); err != nil {
				return h.vm.ToValue("")
			}
		}
		return h.vm.ToValue(hex.EncodeToString(bytes))
	})
	set("readFile", func(call goja.FunctionCall) goja.Value {
		if len(call.Arguments) < 1 {
			return goja.Null()
		}
		path := hostPath(argString(call, 0))
		if !h.allowedFilePath(path) {
			return goja.Null()
		}
		text, ok := ext.ReadTextFileUtf8(path, 16<<20)
		if !ok {
			return goja.Null()
		}
		return h.vm.ToValue(text)
	})
	set("fileExists", func(call goja.FunctionCall) goja.Value {
		if len(call.Arguments) < 1 {
			return h.vm.ToValue(false)
		}
		path := hostPath(argString(call, 0))
		if !h.allowedFilePath(path) {
			return h.vm.ToValue(false)
		}
		info, err := os.Stat(path)
		ok := err == nil && !info.IsDir()
		return h.vm.ToValue(ok)
	})
	set("fetch", func(call goja.FunctionCall) goja.Value {
		method := "GET"
		if len(call.Arguments) > 0 {
			method = argString(call, 0)
		}
		urlText := ""
		if len(call.Arguments) > 1 {
			urlText = argString(call, 1)
		}
		headers := "[]"
		if len(call.Arguments) > 2 {
			headers = argString(call, 2)
		}
		body := ""
		if len(call.Arguments) > 3 {
			body = argString(call, 3)
		}
		hasBody := len(call.Arguments) > 4 && call.Arguments[4].ToBoolean()
		timeoutMs := 30000
		if len(call.Arguments) > 5 {
			if value := call.Arguments[5].ToInteger(); value > 0 {
				timeoutMs = int(value)
			}
		}
		return h.vm.ToValue(h.performFetch(method, urlText, headers, body, hasBody, timeoutMs))
	})
	return h.vm.GlobalObject().Set("__native", native)
}

func preferenceOverrideJSON(preference ext.Preference, value any) string {
	chosen := value
	if m, ok := value.(map[string]any); ok {
		if v, ok := m["windows"]; ok {
			chosen = v
		} else if v, ok := m["macOS"]; ok {
			chosen = v
		}
	}
	if preference.Type == "checkbox" {
		on := false
		switch x := chosen.(type) {
		case bool:
			on = x
		case json.Number:
			text := string(x)
			on = text != "" && text != "0"
		case string:
			lower := strings.ToLower(x)
			on = lower == "1" || lower == "true" || lower == "on" || lower == "yes"
		}
		if on {
			return "true"
		}
		return "false"
	}
	text := ""
	switch x := chosen.(type) {
	case string:
		text = x
	case json.Number:
		text = string(x)
	case bool:
		if x {
			text = "true"
		} else {
			text = "false"
		}
	}
	return ext.Quote(text)
}

func preferredJSON(extensionPrefs, commandPrefs []ext.Preference, supportDir string) string {
	type entry struct {
		pref ext.Preference
		json string
	}
	var values []entry
	set := func(p ext.Preference) {
		j := ext.Stringify(ext.EffectivePreferenceDefault(p))
		for i := range values {
			if values[i].pref.Name == p.Name {
				values[i].pref = p
				values[i].json = j
				return
			}
		}
		values = append(values, entry{pref: p, json: j})
	}
	for _, p := range extensionPrefs {
		set(p)
	}
	for _, p := range commandPrefs {
		set(p)
	}
	if supportDir != "" {
		if stored, ok := ext.ReadTextFileUtf8(filepath.Join(supportDir, "preferences.json"), 1<<20); ok {
			if parsed, ok := ext.ParseJSON([]byte(stored)); ok {
				if overrides, ok := parsed.(map[string]any); ok {
					for i := range values {
						if value, ok := overrides[values[i].pref.Name]; ok {
							values[i].json = preferenceOverrideJSON(values[i].pref, value)
						}
					}
				}
			}
		}
	}
	var b strings.Builder
	b.WriteByte('{')
	for i, v := range values {
		if i > 0 {
			b.WriteByte(',')
		}
		b.WriteString(ext.Quote(v.pref.Name))
		b.WriteByte(':')
		b.WriteString(v.json)
	}
	b.WriteByte('}')
	return b.String()
}

// Run is the helper process main; args are <extensionDir> <commandName> <supportDir>.
func Run(args []string) int {
	out := os.Stdout
	emitErr := func(message string) {
		emitLine(out, `{"type":"error","message":`+ext.Quote(message)+`}`)
	}
	if len(args) < 3 {
		emitErr("Usage: nanocast-ext.exe <extensionDir> <commandName> <supportDir>")
		return 2
	}
	extensionDir, commandName, supportDir := args[0], args[1], args[2]
	h := &helper{
		extensionDir: extensionDir,
		supportDir:   supportDir,
		out:          out,
	}
	if supportDir != "" {
		h.storagePath = filepath.Join(supportDir, "storage.json")
		h.cachePath = filepath.Join(supportDir, "cache.json")
	}
	manifest, ok := ext.LoadManifest(extensionDir)
	if !ok {
		emitErr("Couldn't read the extension's package.json.")
		return 1
	}
	var command *ext.Command
	for i := range manifest.Commands {
		if manifest.Commands[i].CommandName == commandName {
			command = &manifest.Commands[i]
			break
		}
	}
	if command == nil {
		emitErr("Unknown command: " + commandName)
		return 1
	}
	code, ok := ext.ReadTextFileUtf8(command.EntryFile, 16<<20)
	if !ok {
		emitErr("Couldn't read " + command.EntryFile)
		return 1
	}
	assetsPath := extensionDir + string(filepath.Separator) + "assets"
	envJSON := func() string {
		var b strings.Builder
		b.WriteByte('{')
		fields := []struct {
			key string
			raw string
		}{}
		add := func(key, value string, raw bool) {
			if raw {
				fields = append(fields, struct {
					key string
					raw string
				}{key, value})
			} else {
				fields = append(fields, struct {
					key string
					raw string
				}{key, ext.Quote(value)})
			}
		}
		add("extensionName", manifest.Name, false)
		add("extensionTitle", manifest.Title, false)
		add("ownerOrAuthorName", manifest.Title, false)
		add("commandName", command.CommandName, false)
		add("commandMode", command.Mode, false)
		add("assetsPath", assetsPath, false)
		add("supportPath", supportDir, false)
		add("isDevelopment", "false", true)
		add("raycastVersion", "2.0.3", false)
		add("textSize", "medium", false)
		add("appearance", "dark", false)
		add("launchType", "userInitiated", false)
		add("canAccess", "false", true)
		for i, f := range fields {
			if i > 0 {
				b.WriteByte(',')
			}
			b.WriteString(ext.Quote(f.key))
			b.WriteByte(':')
			b.WriteString(f.raw)
		}
		b.WriteByte('}')
		return b.String()
	}()
	config := `{"environment":` + envJSON +
		`,"preferences":` + preferredJSON(manifest.Preferences, command.Preferences, supportDir) +
		`,"launchProps":{"launchType":"userInitiated","arguments":{}},"mode":` + ext.Quote(command.Mode) + `}`

	vm := goja.New()
	h.vm = vm
	if err := h.installNative(); err != nil {
		emitErr("Could not create the JavaScript runtime.")
		return 1
	}
	if _, err := vm.RunString(runtimePrelude + runtimeJS); err != nil {
		emitErr("Extension runtime failed: " + exceptionText(err))
		return 1
	}
	vals := []goja.Value{
		vm.ToValue(config),
		vm.ToValue(code),
		vm.ToValue(command.EntryFile),
		vm.ToValue(extensionDir),
	}
	api := vm.Get("__nanocast").ToObject(vm)
	startFn, ok := goja.AssertFunction(api.Get("start"))
	if !ok {
		emitErr("Extension runtime failed: missing start.")
		return 1
	}
	if _, err := startFn(api, vals...); err != nil {
		emitErr(exceptionText(err))
	}
	h.pump()

	lines := make(chan string)
	go func() {
		defer close(lines)
		reader := bufio.NewReader(os.Stdin)
		for {
			line, err := reader.ReadString('\n')
			if err == nil {
				line = strings.TrimSuffix(line, "\n")
				line = strings.TrimSuffix(line, "\r")
				if line != "" {
					lines <- line
				}
				continue
			}
			return
		}
	}()

	processLine := func(line string) bool {
		parsed, ok := ext.ParseJSON([]byte(line))
		if !ok {
			return false
		}
		message, ok := parsed.(map[string]any)
		if !ok {
			return false
		}
		switch ext.StringField(message, "type") {
		case "stop":
			return true
		case "search":
			text := ext.StringField(message, "text")
			h.callString("search", text)
			h.pump()
		case "back":
			h.call("back")
			h.pump()
		case "action":
			handler := ext.StringField(message, "handler")
			argsJSON := "[]"
			if args, ok := message["args"]; ok {
				argsJSON = ext.Stringify(args)
			}
			h.callString("action", handler, argsJSON)
			h.pump()
		}
		return false
	}

	runTimersAndPump := func() {
		h.call("runTimers")
		h.pump()
	}

	for {
		delay := h.callNumber("nextTimerDelay", -1)
		var timerC <-chan time.Time
		var timer *time.Timer
		if delay >= 0 {
			timer = time.NewTimer(time.Duration(delay * float64(time.Millisecond)))
			timerC = timer.C
		}
		select {
		case line, ok := <-lines:
			if timer != nil {
				timer.Stop()
			}
			if !ok {
				return 0
			}
			batch := []string{line}
		drain:
			for {
				select {
				case more, ok := <-lines:
					if !ok {
						break drain
					}
					batch = append(batch, more)
				default:
					break drain
				}
			}
			for _, l := range batch {
				if processLine(l) {
					return 0
				}
			}
			runTimersAndPump()
		case <-timerC:
			runTimersAndPump()
		}
	}
}
