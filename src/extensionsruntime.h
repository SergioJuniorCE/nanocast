// Minimal React + @raycast/api shim evaluated by nanocast-ext.exe inside QuickJS.
// AGPL-3.0, as Tinycast. Renders function components to the JSON tree extensions.h maps to rows.
#pragma once

inline const char* extensionRuntimeJs() {
    return
        R"TCEXT((function () {
  const native = globalThis.__native;
  const Fragment = Symbol.for("react.fragment");
  const ToastStyle = { Success: "SUCCESS", Failure: "FAILURE", Animated: "ANIMATED" };
  const ActionStyle = { Standard: "standard", Destructive: "destructive" };

  let config = { environment: {}, preferences: {}, launchProps: { launchType: "userInitiated", arguments: {} } };
  const environment = {};
  let storage = {};
  let searchFn = null;
  let handlers = new Map();
  let rootElement = null;
  let rootInstance = null;
  const navigationStack = [];
  let currentInstance = null;
  let hookIndex = 0;
  let dirty = false;
  let rendering = false;
  let nextNodeId = 1;
  let nextTimerId = 1;
  const timers = new Map();
  let formValues = {};

  function errorText(error) {
    if (error && typeof error === "object") {
      const message = error.message !== undefined ? String(error.message) : String(error);
      if (error.stack !== undefined) return message + "\n" + String(error.stack);
      return message;
    }
    return String(error);
  }

  function fail(error) {
    try {
      native.emit(JSON.stringify({ type: "error", message: errorText(error) }));
    } catch (ignored) {}
  }

  function log(level, args) {
    try {
      const text = args.map((arg) => {
        if (typeof arg === "string") return arg;
        if (arg instanceof Error) return errorText(arg);
        try { return JSON.stringify(arg); } catch (ignored) { return String(arg); }
      }).join(" ");
      native.log(level, text);
    } catch (ignored) {}
  }

  const console = {
    log: (...args) => log("log", args),
    info: (...args) => log("info", args),
    warn: (...args) => log("warn", args),
    error: (...args) => log("error", args),
  };

  // ---- Minimal React reconciler ----

  function createElement(type, props, ...children) {
    const p = Object.assign({}, props || {});
    if (children.length > 0) p.children = children.length === 1 ? children[0] : children;
    const key = p.key === undefined ? null : p.key;
    return { __el: true, type, props: p, key };
  }

  function jsx(type, props, key) {
    const p = Object.assign({}, props || {});
    return { __el: true, type, props: p, key: key === undefined ? (p.key === undefined ? null : p.key) : key };
  }

  function flatten(value, out) {
    if (value === null || value === undefined || typeof value === "boolean") return;
    if (Array.isArray(value)) {
      for (const item of value) flatten(item, out);
      return;
    }
    out.push(value);
  }

  function childrenOf(props) {
    const out = [];
    if (props) flatten(props.children, out);
    return out;
  }

  function sameDeps(a, b) {
    if (a === undefined || b === undefined) return false;
    if (a.length !== b.length) return false;
    for (let i = 0; i < a.length; i++) if (!Object.is(a[i], b[i])) return false;
    return true;
  }

  function unmount(inst) {
    if (!inst) return;
    if (inst.kind === "component") {
      for (const hook of inst.hooks) {
        if (hook && typeof hook.cleanup === "function") {
          const cleanup = hook.cleanup;
          hook.cleanup = null;
          try { cleanup(); } catch (error) { fail(error); }
        }
      }
      unmount(inst.child);
    } else if (inst.kind === "host" || inst.kind === "fragment") {
      for (const child of inst.children) unmount(child);
    }
  }

  function reconcileFragment(oldInst, key, children, parent) {
    const same = oldInst && oldInst.kind === "fragment" && oldInst.key === key;
    if (!same) unmount(oldInst);
    const inst = same ? oldInst : { kind: "fragment", key, children: [], parent };
    inst.parent = parent;
    inst.children = reconcileChildren(inst.children, children, inst);
    return inst;
  }

  function reconcileChildren(oldChildren, input, parent) {
    const flat = [];
    flatten(input, flat);
    const next = [];
    const used = new Set();
    const byKey = new Map();
    for (const old of oldChildren) if (old && old.key !== null && old.key !== undefined) byKey.set(old.key, old);
    for (let i = 0; i < flat.length; i++) {
      const el = flat[i];
      let old = null;
      const elKey = el && typeof el === "object" && el.__el ? el.key : null;
      if (elKey !== null && elKey !== undefined && byKey.has(elKey)) {
        const candidate = byKey.get(elKey);
        if (!used.has(candidate)) { old = candidate; used.add(candidate); }
      }
      if (!old) {
        const candidate = oldChildren[i];
        if (candidate && !used.has(candidate) && (candidate.key === null || candidate.key === undefined) &&
            (elKey === null || elKey === undefined)) {
          old = candidate;
          used.add(candidate);
        }
      }
      const inst = reconcile(old, el, parent);
      if (inst) next.push(inst);
    }
    for (const old of oldChildren) if (!used.has(old)) unmount(old);
    return next;
  }

  function reconcile(oldInst, element, parent) {
    if (element === null || element === undefined || typeof element === "boolean") {
      unmount(oldInst);
      return null;
    }
    if (typeof element === "string" || typeof element === "number") {
      const text = String(element);
      if (oldInst && oldInst.kind === "text") {
        oldInst.text = text;
        return oldInst;
      }
      unmount(oldInst);
      return { kind: "text", text, key: null };
    }
    if (Array.isArray(element)) return reconcileFragment(oldInst, null, element, parent);
    if (typeof element !== "object" || !element.__el) {
      unmount(oldInst);
      return null;
    }
    const type = element.type;
    const key = element.key === undefined ? null : element.key;
    if (type === Fragment) return reconcileFragment(oldInst, key, element.props.children, parent);
    if (typeof type === "function") {
      const same = oldInst && oldInst.kind === "component" && oldInst.type === type && oldInst.key === key;
      if (!same) unmount(oldInst);
      const inst = same ? oldInst : { kind: "component", type, key, hooks: [], child: null, parent };
      inst.props = element.props || {};
      inst.parent = parent;
      const prevInst = currentInstance, prevIndex = hookIndex;
      currentInstance = inst;
      hookIndex = 0;
      let out;
      try {
        out = type(inst.props);
      } finally {
        currentInstance = prevInst;
        hookIndex = prevIndex;
      }
      inst.child = reconcile(inst.child, out, inst);
      return inst;
    }
    if (typeof type === "string") {
      const same = oldInst && oldInst.kind === "host" && oldInst.type === type && oldInst.key === key;
      if (!same) unmount(oldInst);
      const inst = same ? oldInst : { kind: "host", type, key, id: nextNodeId++, children: [], parent };
      inst.props = element.props || {};
      inst.parent = parent;
      inst.children = reconcileChildren(inst.children, childrenOf(inst.props), inst);
      return inst;
    }
    unmount(oldInst);
    throw new Error("Invalid element type: " + String(type));
  }

  function hookList() {
    if (!currentInstance) throw new Error("Hooks can only be called inside a component");
    return currentInstance.hooks;
  }

  function useState(initial) {
    const hooks = hookList();
    const index = hookIndex++;
    let hook = hooks[index];
    if (!hook) {
      const value = typeof initial === "function" ? initial() : initial;
      hook = hooks[index] = { kind: "state", value };
    }
    const ref = hook;
    const setState = (update) => {
      const next = typeof update === "function" ? update(ref.value) : update;
      if (Object.is(ref.value, next)) return;
      ref.value = next;
      dirty = true;
    };
    return [hook.value, setState];
  }

  function useEffect(effect, deps) {
    const hooks = hookList();
    const index = hookIndex++;
    let hook = hooks[index];
    if (!hook) hook = hooks[index] = { kind: "effect", cleanup: null, deps: undefined, fn: null, pending: false };
    const changed = hook.deps === undefined || deps === undefined || !sameDeps(hook.deps, deps);
    hook.fn = effect;
    if (changed) {
      hook.pending = true;
      hook.deps = deps;
    }
  }

  function useMemo(factory, deps) {
    const hooks = hookList();
    const index = hookIndex++;
    let hook = hooks[index];
    if (!hook || hook.deps === undefined || deps === undefined || !sameDeps(hook.deps, deps)) {
      const value = factory();
      hook = hooks[index] = { kind: "memo", value, deps };
      return value;
    }
    if (hook.kind !== "memo") {
      const value = factory();
      hook = hooks[index] = { kind: "memo", value, deps };
      return value;
    }
    return hook.value;
  }

  function useCallback(fn, deps) {
    return useMemo(() => fn, deps);
  }

  function useRef(initial) {
    const hooks = hookList();
    const index = hookIndex++;
    if (!hooks[index]) hooks[index] = { kind: "ref", current: initial };
    return hooks[index];
  }

  function runEffects(inst) {
    if (!inst) return;
    if (inst.kind === "component") {
      for (const hook of inst.hooks) {
        if (hook && hook.kind === "effect" && hook.pending) {
          hook.pending = false;
          if (typeof hook.cleanup === "function") {
            const cleanup = hook.cleanup;
            hook.cleanup = null;
            try { cleanup(); } catch (error) { fail(error); }
          }
          try {
            const result = hook.fn();
            if (typeof result === "function") hook.cleanup = result;
          } catch (error) {
            fail(error);
          }
        }
      }
      runEffects(inst.child);
    } else if (inst.kind === "host" || inst.kind === "fragment") {
      for (const child of inst.children) runEffects(child);
    }
  }

  function encodeProp(value, nodeId, key) {
    if (value === undefined) return undefined;
    if (value === null) return null;
    const type = typeof value;
    if (type === "function") {
      const id = nodeId + ":" + key;
      handlers.set(id, value);
      return { $fn: id };
    }
    if (type === "string" || type === "number" || type === "boolean") return value;
    if (type === "bigint") return Number(value);
    if (type === "symbol") return undefined;
    if (Array.isArray(value)) {
      return value.map((entry, index) => {
        const encoded = encodeProp(entry, nodeId, key + "." + index);
        return encoded === undefined ? null : encoded;
      });
    }
    if (value instanceof Date) return { $date: value.toISOString() };
    if (value.__el || value.$$typeof) return undefined;
    const out = {};
    for (const name of Object.keys(value)) {
      const encoded = encodeProp(value[name], nodeId, key + "." + name);
      if (encoded !== undefined) out[name] = encoded;
    }
    return out;
  }

  function serializeInto(inst, out) {
    if (!inst) return;
    if (inst.kind === "component") {
      serializeInto(inst.child, out);
      return;
    }
    if (inst.kind === "fragment") {
      for (const child of inst.children) serializeInto(child, out);
      return;
    }
    if (inst.kind === "text") {
      out.push({ type: "#text", text: String(inst.text) });
      return;
    }
    if (inst.type.startsWith("Form.")) {
      const fieldId = inst.props.id !== undefined ? String(inst.props.id)
        : inst.props.title !== undefined ? String(inst.props.title) : "";
      if (inst.type === "Form.Checkbox") {
        formValues[fieldId] = inst.props.value !== undefined ? Boolean(inst.props.value)
          : Boolean(inst.props.defaultValue);
      } else if (inst.type === "Form.Dropdown" || inst.type === "Form.TextField" || inst.type === "Form.TextArea") {
        if (inst.type !== "Form.Dropdown.Item") {
          let value = inst.props.value !== undefined ? inst.props.value : inst.props.defaultValue;
          if (value === undefined && inst.type === "Form.Dropdown") {
            const item = inst.children.find((child) => child.kind === "host" && child.type === "Form.Dropdown.Item");
            if (item) value = item.props.value !== undefined ? item.props.value : item.props.title;
          }
          if (value === undefined) value = "";
          formValues[fieldId] = value;
        }
      }
    }
    const props = {};
    const node = { id: inst.id, type: inst.type, props, children: [] };
    if (inst.type === "List" && typeof inst.props.onSearchTextChange === "function")
      searchFn = inst.props.onSearchTextChange;
    for (const key of Object.keys(inst.props)) {
      if (key === "children") continue;
      const encoded = encodeProp(inst.props[key], inst.id, key);
      if (encoded !== undefined) props[key] = encoded;
    }
    for (const child of inst.children) {
      if (child.kind === "host" && child.type === "__slot") {
        const name = child.props.name;
        if (!name) continue;
        const contents = [];
        for (const slotChild of child.children) serializeInto(slotChild, contents);
        if (!contents.length) continue;
        if (child.props.single) {
          if (contents.length === 1) props[name] = contents[0];
          else {
            const first = contents[0];
)TCEXT"
        R"TCEXT(            const allSame = contents.every((entry) => entry.type === first.type);
            if (!allSame) props[name] = first;
            else props[name] = Object.assign({}, first, {
              props: Object.assign({}, first.props, ...contents.slice(1).map((entry) => entry.props)),
              children: [].concat(first.children, ...contents.slice(1).map((entry) => entry.children)),
            });
          }
        } else {
          props[name] = contents;
        }
        continue;
      }
      serializeInto(child, node.children);
    }
    out.push(node);
  }

  function serializeTree() {
    handlers = new Map();
    searchFn = null;
    formValues = {};
    const roots = [];
    serializeInto(rootInstance, roots);
    const screens = roots.length
      ? [{ id: 0, type: "__screen", props: { active: true, canGoBack: navigationStack.length > 1 }, children: roots }]
      : [];
    return { children: screens };
  }

  function flushRender() {
    if (!dirty) return 0;
    dirty = false;
    rendering = true;
    try {
      rootInstance = reconcile(rootInstance, rootElement, null);
      const top = navigationStack[navigationStack.length - 1];
      if (top) {
        top.element = rootElement;
        top.instance = rootInstance;
      }
      // Effects run before the render event leaves the process, so side effects such as storage
      // writes are on disk by the time the palette (or a test) sees the render.
      runEffects(rootInstance);
      rendering = false;
      const tree = serializeTree();
      native.emit(JSON.stringify({ type: "render", tree }));
    } catch (error) {
      rendering = false;
      fail(error);
    }
    return 1;
  }

  // ---- timers ----

  function addTimer(fn, delay, args, repeat) {
    if (typeof fn !== "function") return 0;
    const id = nextTimerId++;
    const wait = Math.max(0, Number(delay) || 0);
    timers.set(id, { id, fn, args, due: Date.now() + wait, interval: Math.max(1, wait), repeat });
    return id;
  }

  function setTimeout(fn, delay, ...args) { return addTimer(fn, delay, args, false); }
  function setInterval(fn, delay, ...args) { return addTimer(fn, delay, args, true); }
  function clearTimeout(id) { timers.delete(Number(id)); }
  function clearInterval(id) { timers.delete(Number(id)); }

  function nextTimerDelay() {
    let soonest = null;
    const now = Date.now();
    for (const timer of timers.values()) {
      const wait = timer.due - now;
      if (soonest === null || wait < soonest) soonest = wait;
    }
    return soonest === null ? -1 : Math.max(0, soonest);
  }

  function runTimers() {
    const now = Date.now();
    const due = [];
    for (const timer of timers.values()) if (timer.due <= now) due.push(timer.id);
    let ran = 0;
    for (const id of due) {
      const timer = timers.get(id);
      if (!timer) continue;
      if (timer.repeat) timer.due = now + timer.interval;
      else timers.delete(id);
      ran++;
      try {
        const result = timer.fn.apply(null, timer.args);
        if (result && typeof result.then === "function") Promise.resolve(result).catch((error) => fail(error));
      } catch (error) { fail(error); }
      if (ran > 1000) break;
    }
    return ran;
  }

  globalThis.setTimeout = setTimeout;
  globalThis.setInterval = setInterval;
  globalThis.clearTimeout = clearTimeout;
  globalThis.clearInterval = clearInterval;

  // ---- navigation ----

  function pushScreen(element) {
    const top = navigationStack[navigationStack.length - 1];
    if (top) top.instance = rootInstance;
    navigationStack.push({ element, instance: null });
    rootElement = element;
    rootInstance = null;
    dirty = true;
  }

  function popScreen() {
    if (navigationStack.length <= 1) return;
    const removed = navigationStack.pop();
    if (removed && removed.instance) unmount(removed.instance);
    const prev = navigationStack[navigationStack.length - 1];
    rootElement = prev.element;
    rootInstance = prev.instance;
    dirty = true;
  }

  const navigation = {
    push(component, props) {
      if (component && component.__el) pushScreen(component);
      else if (typeof component === "function") pushScreen(createElement(component, props || {}));
    },
    pop() {
      popScreen();
    },
    popToRoot() {
      while (navigationStack.length > 1) popScreen();
    },
  };

  function useNavigation() {
    return navigation;
  }

  // ---- @raycast/api components ----

  function omit(props, keys) {
    const out = {};
    for (const key of Object.keys(props || {})) if (!keys.includes(key)) out[key] = props[key];
    return out;
  }

  function slot(name, element, single) {
    if (element === undefined || element === null || element === false) return null;
    return createElement("__slot", { name, single: single !== false }, element);
  }

  function Section(type) {
    return function SectionComponent(props) {
      return createElement(type, omit(props, ["children"]), props.children);
    };
  }

  function List(props) {
    const rest = omit(props, ["children", "actions", "searchBarAccessory"]);
    if (rest.filtering === undefined) rest.filtering = props.onSearchTextChange === undefined;
    return createElement("List", rest,
      slot("actions", props.actions),
      slot("searchBarAccessory", props.searchBarAccessory),
      props.children);
  }

  function ListItem(props) {
    return createElement("List.Item", omit(props, ["children", "actions", "detail"]),
      slot("actions", props.actions),
      slot("detail", props.detail),
      props.children);
  }

  List.Item = ListItem;
  List.Section = Section("List.Section");
  List.EmptyView = Section("List.EmptyView");

  function Grid(props) {
    const rest = omit(props, ["children", "actions", "searchBarAccessory"]);
    if (rest.filtering === undefined) rest.filtering = props.onSearchTextChange === undefined;
    return createElement("Grid", rest,
      slot("actions", props.actions),
      slot("searchBarAccessory", props.searchBarAccessory),
      props.children);
  }
  function GridItem(props) {
    return createElement("Grid.Item", omit(props, ["children", "actions"]),
      slot("actions", props.actions),
      props.children);
  }
  Grid.Item = GridItem;
  Grid.Section = Section("Grid.Section");
  Grid.EmptyView = Section("Grid.EmptyView");

  function Detail(props) {
    return createElement("Detail", omit(props, ["children", "actions", "metadata"]),
      slot("actions", props.actions),
      slot("metadata", props.metadata),
      props.children);
  }
  Detail.Metadata = Section("Detail.Metadata");
  Detail.Metadata.Label = Section("Detail.Metadata.Label");
  Detail.Metadata.Link = Section("Detail.Metadata.Link");
  Detail.Metadata.TagList = Section("Detail.Metadata.TagList");
  Detail.Metadata.TagList.Item = Section("Detail.Metadata.TagList.Tag");
  Detail.Metadata.Separator = function Separator() {
    return createElement("Detail.Metadata.Separator", {});
  };

  function Form(props) {
    return createElement("Form", omit(props, ["children", "actions"]),
      slot("actions", props.actions),
      props.children);
  }
  function FormField(type) {
    return function FormFieldComponent(props) {
      return createElement(type, Object.assign({}, props));
    };
  }
  Form.TextField = FormField("Form.TextField");
  Form.TextArea = FormField("Form.TextArea");
  Form.Checkbox = FormField("Form.Checkbox");
  Form.Dropdown = FormField("Form.Dropdown");
  Form.Dropdown.Item = FormField("Form.Dropdown.Item");
  Form.Separator = function FormSeparator() {
    return createElement("Form.Separator", {});
  };
  Form.Description = function FormDescription(props) {
    return createElement("Form.Description", Object.assign({}, props));
  };

  function ActionPanel(props) {
    return createElement("ActionPanel", omit(props, ["children"]), props.children);
  }
  ActionPanel.Section = Section("ActionPanel.Section");
  ActionPanel.Submenu = Section("ActionPanel.Submenu");

  function Action(props) {
    return createElement("Action", omit(props, ["children"]));
  }
  Action.Style = ActionStyle;

  function clipboardText(content) {
    if (content === null || content === undefined) return "";
    if (typeof content === "string") return content;
    if (typeof content === "number") return String(content);
    if (typeof content === "object" && typeof content.text === "string") return content.text;
    if (typeof content === "object" && typeof content.html === "string") return content.html;
    return String(content);
  }

  function emitClipboard(action, content) {
    native.emit(JSON.stringify({ type: "clipboard", action, text: clipboardText(content) }));
    return Promise.resolve();
  }

  function closeMainWindow() {
    native.emit(JSON.stringify({ type: "close" }));
    return Promise.resolve();
  }

  function open(target) {
    native.emit(JSON.stringify({ type: "open", url: String(target === undefined || target === null ? "" : target) }));
    return Promise.resolve();
  }

)TCEXT"
        R"TCEXT(
  // ---- fetch ----

  class Headers {
    constructor(init) {
      this._pairs = [];
      if (init instanceof Headers) {
        for (const pair of init._pairs) this._pairs.push([pair[0], pair[1]]);
      } else if (Array.isArray(init)) {
        for (const pair of init) if (pair && pair.length >= 2) this.append(pair[0], pair[1]);
      } else if (init && typeof init === "object") {
        for (const key of Object.keys(init)) this.set(key, init[key]);
      }
    }
    append(name, value) { this._pairs.push([String(name).toLowerCase(), String(value)]); }
    set(name, value) {
      const key = String(name).toLowerCase();
      this._pairs = this._pairs.filter((pair) => pair[0] !== key);
      this._pairs.push([key, String(value)]);
    }
    get(name) {
      const key = String(name).toLowerCase();
      for (const pair of this._pairs) if (pair[0] === key) return pair[1];
      return null;
    }
    has(name) { return this.get(name) !== null; }
    delete(name) {
      const key = String(name).toLowerCase();
      this._pairs = this._pairs.filter((pair) => pair[0] !== key);
    }
    forEach(callback, thisArg) {
      for (const pair of this._pairs) callback.call(thisArg, pair[1], pair[0], this);
    }
    entries() { return this._pairs[Symbol.iterator](); }
    keys() { return this._pairs.map((pair) => pair[0])[Symbol.iterator](); }
    values() { return this._pairs.map((pair) => pair[1])[Symbol.iterator](); }
    [Symbol.iterator]() { return this.entries(); }
  }

  class AbortSignal {
    constructor() {
      this.aborted = false;
      this.timeout = null;
      this._listeners = [];
    }
    addEventListener(type, callback) {
      if (type === "abort" && typeof callback === "function") this._listeners.push(callback);
    }
    removeEventListener(type, callback) {
      if (type === "abort") this._listeners = this._listeners.filter((entry) => entry !== callback);
    }
    static timeout(ms) {
      const signal = new AbortSignal();
      signal.timeout = Math.max(0, Number(ms) || 0);
      return signal;
    }
  }

  function fetch(input, init) {
    return new Promise((resolve, reject) => {
      try {
        const options = init || {};
        const url = typeof input === "string" ? input : input && input.url ? String(input.url) : String(input);
        const method = String(options.method || (input && input.method) || "GET").toUpperCase();
        const headers = new Headers(options.headers || (input && input.headers));
        const bodyValue = options.body !== undefined ? options.body : input && input.body;
        let body = "";
        let hasBody = 0;
        if (bodyValue !== undefined && bodyValue !== null) {
          hasBody = 1;
          body = typeof bodyValue === "string" ? bodyValue : JSON.stringify(bodyValue);
        }
        let timeout = 30000;
        const signal = options.signal || (input && input.signal);
        if (signal && typeof signal.timeout === "number") timeout = signal.timeout;
        if (typeof options.timeout === "number") timeout = options.timeout;
        const raw = native.fetch(method, url, JSON.stringify(headers._pairs), body, hasBody, Math.floor(timeout));
        const data = JSON.parse(raw);
        if (!data || !data.ok) throw new Error(data && data.error ? data.error : "Network request failed");
        const response = {
          ok: data.status >= 200 && data.status < 300,
          status: data.status,
          statusText: data.statusText || "",
          url,
          redirected: false,
          headers: new Headers(data.headers || []),
          text: () => Promise.resolve(data.body || ""),
          json: () => Promise.resolve().then(() => JSON.parse(data.body || "")),
        };
        resolve(response);
      } catch (error) {
        reject(error);
      }
    });
  }

  globalThis.fetch = fetch;
  globalThis.Headers = Headers;
  globalThis.AbortSignal = AbortSignal;

  const Clipboard = {
    copy(content) { return emitClipboard("copy", content); },
    paste(content) { return emitClipboard("paste", content); },
    readText() { return Promise.resolve(""); },
    read() { return Promise.resolve({}); },
    clear() { return Promise.resolve(); },
  };

  Action.CopyToClipboard = function CopyToClipboard(props) {
    const action = async () => {
      await Clipboard.copy(props.content);
      if (props.onCopy) props.onCopy(props.content);
      await closeMainWindow();
    };
    return createElement(Action, {
      title: props.title === undefined ? "Copy to Clipboard" : props.title,
      icon: props.icon,
      shortcut: props.shortcut,
      style: props.style,
      autoFocus: props.autoFocus,
      onAction: action,
    });
  };

  Action.Paste = function Paste(props) {
    const action = async () => {
      await Clipboard.paste(props.content);
      if (props.onPaste) props.onPaste(props.content);
    };
    return createElement(Action, {
      title: props.title === undefined ? "Paste in Active App" : props.title,
      icon: props.icon,
      shortcut: props.shortcut,
      style: props.style,
      autoFocus: props.autoFocus,
      onAction: action,
    });
  };

  Action.OpenInBrowser = function OpenInBrowser(props) {
    const action = async () => {
      await open(props.url);
      if (props.onOpen) props.onOpen(props.url);
    };
    return createElement(Action, {
      title: props.title === undefined ? "Open in Browser" : props.title,
      icon: props.icon,
      shortcut: props.shortcut,
      style: props.style,
      autoFocus: props.autoFocus,
      onAction: action,
    });
  };

  Action.SubmitForm = function SubmitForm(props) {
    const action = async () => {
      if (typeof props.onSubmit === "function") await props.onSubmit(Object.assign({}, formValues));
    };
    return createElement(Action, {
      title: props.title === undefined ? "Submit" : props.title,
      icon: props.icon,
      shortcut: props.shortcut,
      style: props.style,
      autoFocus: props.autoFocus,
      onAction: action,
    });
  };

  ActionPanel.Item = Action;

  function showToast(optionsOrStyle, title, message) {
    const options = optionsOrStyle && typeof optionsOrStyle === "object"
      ? optionsOrStyle
      : { style: optionsOrStyle, title, message };
    native.emit(JSON.stringify({
      type: "toast",
      style: options.style === undefined ? ToastStyle.Success : String(options.style),
      title: options.title === undefined ? "" : String(options.title),
      message: options.message === undefined ? "" : String(options.message),
    }));
    return Promise.resolve({ hide: () => Promise.resolve(), show: () => Promise.resolve() });
  }

  function showHUD(title) {
    native.emit(JSON.stringify({ type: "toast", style: ToastStyle.Success, title: String(title), message: "" }));
    return Promise.resolve();
  }

  class Toast {
    constructor(options) {
      this._options = Object.assign({ style: ToastStyle.Success, title: "" }, options || {});
      this._id = null;
    }
    async show() {
      await showToast(this._options);
      return this;
    }
    async hide() { return this; }
  }
  Toast.Style = ToastStyle;

  function loadStorage() {
    storage = {};
    try {
      const raw = native.storageLoad();
      if (raw) {
        const parsed = JSON.parse(raw);
        if (parsed && typeof parsed === "object" && !Array.isArray(parsed)) storage = parsed;
      }
    } catch (ignored) {
      storage = {};
    }
  }

  function saveStorage() {
    try { native.storageSave(JSON.stringify(storage)); } catch (ignored) {}
  }

  const LocalStorage = {
    getItem(key) {
      const k = String(key);
      return Promise.resolve(Object.prototype.hasOwnProperty.call(storage, k) ? storage[k] : undefined);
    },
    setItem(key, value) {
      storage[String(key)] = value === undefined ? null : value;
      saveStorage();
      return Promise.resolve();
    },
    removeItem(key) {
      delete storage[String(key)];
      saveStorage();
      return Promise.resolve();
    },
    clear() {
      storage = {};
      saveStorage();
      return Promise.resolve();
    },
    allItems() { return Promise.resolve(Object.assign({}, storage)); },
  };

  function getPreferenceValues() {
    return Object.assign({}, config.preferences);
  }

  const Icon = new Proxy({}, { get: (_target, key) => (typeof key === "string" ? key : undefined) });
  const Color = Icon;
  const LaunchType = { UserInitiated: "userInitiated", Background: "background" };

  const raycastApi = {
    List,
    Grid,
    Detail,
    Form,
    useNavigation,
    ActionPanel,
    Action,
    Toast,
    Clipboard,
    LocalStorage,
    getPreferenceValues,
    environment,
    fetch,
    Headers,
    AbortSignal,
    showToast,
    showHUD,
    closeMainWindow,
    open,
    Icon,
    Color,
    LaunchType,
    ActionPanelItem: Action,
    ActionPanelSection: ActionPanel.Section,
    CopyToClipboardAction: Action.CopyToClipboard,
    OpenInBrowserAction: Action.OpenInBrowser,
    PasteAction: Action.Paste,
    ToastStyle,
    popToRoot: () => Promise.resolve(),
    clearSearchBar: () => Promise.resolve(),
    __esModule: true,
  };
  raycastApi.default = raycastApi;

  const reactModule = {
    createElement,
    useState,
    useEffect,
    useMemo,
    useCallback,
    useRef,
    Fragment,
    version: "18.0.0",
    __esModule: true,
  };
  reactModule.default = reactModule;

  const jsxRuntime = {
    jsx,
    jsxs: jsx,
    jsxDEV: jsx,
    Fragment,
    __esModule: true,
  };
  jsxRuntime.default = jsxRuntime;

  const modules = {
    react: reactModule,
    "react/jsx-runtime": jsxRuntime,
    "react/jsx-dev-runtime": jsxRuntime,
    "@raycast/api": raycastApi,
  };

  function loadModule(name) {
    if (Object.prototype.hasOwnProperty.call(modules, name)) return modules[name];
    throw new Error("Cannot find module '" + name + "'");
  }

  function evaluateCommonJS(code, filename, dirname) {
    const module = { exports: {} };
    const wrapper = new Function("exports", "require", "module", "__filename", "__dirname", code);
    wrapper.call(module.exports, module.exports, loadModule, module, filename || "index.js", dirname || ".");
    return module.exports;
  }

  globalThis.console = console;
  globalThis.global = globalThis;
  globalThis.process = {
    env: {},
    platform: "win32",
    cwd: () => config.environment.supportPath || ".",
  };

  globalThis.__nanocast = {
    start(configJson, code, filename, dirname) {
      try {
        config = JSON.parse(configJson);
        config.environment = config.environment || {};
        config.preferences = config.preferences || {};
        config.launchProps = config.launchProps || { launchType: "userInitiated", arguments: {} };
        for (const key of Object.keys(config.environment)) environment[key] = config.environment[key];
        loadStorage();
        const exports = evaluateCommonJS(code, filename, dirname);
        const entry = exports && exports.default !== undefined ? exports.default : exports;
        if (config.mode === "no-view") {
          if (typeof entry !== "function") throw new Error("A no-view command must default-export a function.");
          let result;
          try { result = entry(config.launchProps); }
          catch (error) { fail(error); return "ok"; }
          Promise.resolve(result).then(
            () => native.emit(JSON.stringify({ type: "done" })),
            (error) => fail(error)
          );
          return "ok";
        }
        if (typeof entry !== "function") throw new Error("A view command must default-export a React component.");
        navigationStack.length = 0;
        rootElement = createElement(entry, config.launchProps);
        navigationStack.push({ element: rootElement, instance: null });
        dirty = true;
      } catch (error) {
        fail(error);
      }
      return "ok";
    },

    search(text) {
      if (typeof searchFn === "function") {
        try { searchFn(String(text)); } catch (error) { fail(error); }
      }
      return "ok";
    },

    action(handlerId, argsJson) {
      const fn = handlers.get(handlerId);
      if (typeof fn !== "function") return "0";
      try {
        const args = JSON.parse(argsJson || "[]");
        const result = fn.apply(null, args);
        Promise.resolve(result).catch((error) => fail(error));
      } catch (error) {
        fail(error);
        return "0";
      }
      return "1";
    },

    back() {
      popScreen();
      return "ok";
    },

    flushRender() {
      return flushRender();
    },

    nextTimerDelay() {
      return nextTimerDelay();
    },

    runTimers() {
      return runTimers();
    },
  };
})();

)TCEXT"
        ;
}
