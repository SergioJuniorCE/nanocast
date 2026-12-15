// Minimal React + @raycast/api shim evaluated by nanocast-ext.exe inside QuickJS.
// AGPL-3.0, as Tinycast. Renders function components to the JSON tree extensions.h maps to rows.
#pragma once

inline const char* extensionRuntimeJs() {
    return
        R"TCEXT((function () {
  const native = globalThis.__native;
  const Fragment = Symbol.for("react.fragment");
  const ToastStyle = { Success: "SUCCESS", Failure: "FAILURE", Animated: "ANIMATED" };
  const ActionStyle = { Standard: "standard", Regular: "regular", Destructive: "destructive" };
  const MEMO_TYPE = Symbol.for("react.memo");
  const FORWARD_REF_TYPE = Symbol.for("react.forward_ref");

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
  let nextHookId = 1;
  const contextStack = [];
  let dirty = false;
  let rendering = false;
  let nextNodeId = 1;
  let nextTimerId = 1;
  const timers = new Map();
  let formValues = {};
  let activeFormFields = null;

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
    if (inst.kind === "class") {
      if (inst.instance && typeof inst.instance.componentWillUnmount === "function") {
        try { inst.instance.componentWillUnmount(); } catch (error) { fail(error); }
      }
      unmount(inst.child);
    } else if (inst.kind === "component") {
      for (const hook of inst.hooks) {
        if (!hook) continue;
        if (typeof hook.cleanup === "function") {
          const cleanup = hook.cleanup;
          hook.cleanup = null;
          try { cleanup(); } catch (error) { fail(error); }
        }
        if (hook.kind === "external" && typeof hook.unsubscribe === "function") {
          const unsubscribe = hook.unsubscribe;
          hook.unsubscribe = null;
          try { unsubscribe(); } catch (error) { fail(error); }
        }
      }
      unmount(inst.child);
    } else if (inst.kind === "host" || inst.kind === "fragment" || inst.kind === "provider") {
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
    if (typeof type === "function" && type.__context) {
      const same = oldInst && oldInst.kind === "provider" && oldInst.type === type && oldInst.key === key;
      if (!same) unmount(oldInst);
      const inst = same ? oldInst : { kind: "provider", type, key, children: [], parent };
      inst.props = element.props || {};
      inst.parent = parent;
      contextStack.push({ context: type.__context, value: inst.props.value });
      try {
        inst.children = reconcileChildren(inst.children, childrenOf(inst.props), inst);
      } finally {
        contextStack.pop();
      }
      return inst;
    }
    let innerType = type;
    if (type && type.$$typeof === MEMO_TYPE) innerType = type.type;
    const isForwardRef = innerType && innerType.$$typeof === FORWARD_REF_TYPE;
    const render = isForwardRef ? innerType.render : innerType;
    const isClass = typeof render === "function" && render.prototype && render.prototype.isReactComponent;
    if (isClass) {
      const same = oldInst && oldInst.kind === "class" && oldInst.type === type && oldInst.key === key;
      if (!same) unmount(oldInst);
      const inst = same ? oldInst : {
        kind: "class", type, key, props: null, parent, instance: null, child: null,
        mounted: false, callbacks: [], rendered: false, prevProps: null, prevState: null,
      };
      const prevProps = inst.props;
      const prevState = inst.instance ? inst.instance.state : null;
      inst.props = element.props || {};
)TCEXT"
        R"TCEXT(      inst.parent = parent;
      if (!inst.instance) {
        const instance = new render(inst.props, {});
        instance.props = inst.props;
        if (instance.state === undefined) instance.state = null;
        instance.__updater = function (target, partial, callback) {
          if (typeof partial === "function") partial = partial.call(instance, inst.props, instance.state);
          if (partial !== null && partial !== undefined) instance.state = Object.assign({}, instance.state || {}, partial);
          if (typeof callback === "function") inst.callbacks.push(callback);
          dirty = true;
        };
        inst.instance = instance;
        if (typeof render.getDerivedStateFromProps === "function") {
          const derived = render.getDerivedStateFromProps(inst.props, instance.state);
          if (derived !== null && derived !== undefined) instance.state = Object.assign({}, instance.state || {}, derived);
        }
      } else {
        inst.instance.props = inst.props;
        if (typeof render.getDerivedStateFromProps === "function") {
          const derived = render.getDerivedStateFromProps(inst.props, inst.instance.state);
          if (derived !== null && derived !== undefined) inst.instance.state = Object.assign({}, inst.instance.state || {}, derived);
        }
      }
      let shouldUpdate = true;
      if (same && inst.mounted && typeof inst.instance.shouldComponentUpdate === "function") {
        shouldUpdate = inst.instance.shouldComponentUpdate(inst.props, inst.instance.state) !== false;
      }
      if (shouldUpdate) {
        inst.prevProps = prevProps;
        inst.prevState = prevState;
        const out = inst.instance.render();
        try {
          inst.child = reconcile(inst.child, out, inst);
        } catch (error) {
          const staticDerived = typeof render.getDerivedStateFromError === "function";
          const didCatch = typeof inst.instance.componentDidCatch === "function";
          if (!staticDerived && !didCatch) throw error;
          if (staticDerived) {
            const partial = render.getDerivedStateFromError(error);
            if (partial !== null && partial !== undefined) inst.instance.state = Object.assign({}, inst.instance.state || {}, partial);
          }
          if (didCatch) inst.instance.componentDidCatch(error, { componentStack: "" });
          inst.child = reconcile(inst.child, inst.instance.render(), inst);
        }
        inst.rendered = true;
      } else {
        inst.rendered = false;
      }
      return inst;
    }
    if (typeof render === "function") {
      const same = oldInst && oldInst.kind === "component" && oldInst.type === type && oldInst.key === key;
      if (!same) unmount(oldInst);
      const inst = same ? oldInst : { kind: "component", type, key, hooks: [], child: null, parent };
      inst.props = element.props || {};
      if (render.defaultProps) inst.props = Object.assign({}, render.defaultProps, inst.props);
      inst.parent = parent;
      const prevInst = currentInstance, prevIndex = hookIndex;
      currentInstance = inst;
      hookIndex = 0;
      let out;
      try {
        out = isForwardRef ? render(inst.props, inst.props.ref === undefined ? null : inst.props.ref) : render(inst.props);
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
      hook = hooks[index] = { kind: "state", value, setState: null };
      hook.setState = (update) => {
        const next = typeof update === "function" ? update(hook.value) : update;
        if (Object.is(hook.value, next)) return;
        hook.value = next;
        dirty = true;
      };
    }
    return [hook.value, hook.setState];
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

  function useReducer(reducer, initialArg, init) {
    const hooks = hookList();
    const index = hookIndex++;
    let hook = hooks[index];
    if (!hook) {
      const value = typeof init === "function" ? init(initialArg) : initialArg;
      hook = hooks[index] = { kind: "reducer", value, reducer, dispatch: null };
      hook.dispatch = (action) => {
        const next = hook.reducer(hook.value, action);
        if (Object.is(hook.value, next)) return;
        hook.value = next;
        dirty = true;
      };
    }
    hook.reducer = reducer;
    return [hook.value, hook.dispatch];
  }

  function useId() {
    const hooks = hookList();
    const index = hookIndex++;
    if (!hooks[index]) hooks[index] = { kind: "id", value: ":r" + (nextHookId++) + ":" };
    return hooks[index].value;
  }

  function createContext(defaultValue) {
    const context = { _defaultValue: defaultValue };
    context.Provider = function ContextProvider(props) {
      return props.children === undefined ? null : props.children;
    };
    context.Provider.__context = context;
    context.Consumer = function ContextConsumer(props) {
      const value = useContext(context);
      return typeof props.children === "function" ? props.children(value) : props.children;
    };
    return context;
  }

  function useContext(context) {
    for (let i = contextStack.length - 1; i >= 0; i--) {
      if (contextStack[i].context === context) return contextStack[i].value;
    }
    return context && context._defaultValue;
  }

  function useSyncExternalStore(subscribe, getSnapshot) {
    const hooks = hookList();
    const index = hookIndex++;
    let hook = hooks[index];
    if (!hook) hook = hooks[index] = { kind: "external", subscribe: null, getSnapshot, value: undefined, unsubscribe: null, subscribedTo: null, notify: null };
    hook.subscribe = subscribe;
    hook.getSnapshot = getSnapshot;
    const snapshot = getSnapshot();
    hook.value = snapshot;
    return snapshot;
  }

  function useLayoutEffect(effect, deps) {
    return useEffect(effect, deps);
  }

)TCEXT"
        R"TCEXT(  function useDebugValue() {}

  class Component {
    constructor(props, context) { this.props = props; this.context = context; this.refs = {}; }
    setState(partial, callback) {
      if (typeof this.__updater === "function") this.__updater(this, partial, callback);
    }
    forceUpdate(callback) {
      if (typeof this.__updater === "function") this.__updater(this, null, callback);
    }
  }
  Component.prototype.isReactComponent = {};
  class PureComponent extends Component {
    shouldComponentUpdate(nextProps, nextState) {
      if (nextProps !== this.props) {
        const a = this.props || {}, b = nextProps || {};
        const keys = new Set([...Object.keys(a), ...Object.keys(b)]);
        for (const key of keys) if (!Object.is(a[key], b[key])) return true;
      }
      if (nextState !== this.state) {
        const a = this.state || {}, b = nextState || {};
        const keys = new Set([...Object.keys(a), ...Object.keys(b)]);
        for (const key of keys) if (!Object.is(a[key], b[key])) return true;
      }
      return false;
    }
  }
  function createRef() { return { current: null }; }
  function forwardRef(render) { return { $$typeof: FORWARD_REF_TYPE, render }; }
  function memo(type, compare) { return { $$typeof: MEMO_TYPE, type, compare: compare || null }; }
  function isValidElement(value) { return Boolean(value && typeof value === "object" && value.__el === true); }
  function cloneElement(element, config, ...children) {
    if (!isValidElement(element)) throw new Error("React.cloneElement expects a React element");
    const props = Object.assign({}, element.props, config || {});
    if (children.length > 0) props.children = children.length === 1 ? children[0] : children;
    const key = config && config.key !== undefined ? config.key : element.key;
    return { __el: true, type: element.type, props, key };
  }
  const Children = {
    map(children, fn, thisArg) {
      if (children === null || children === undefined) return children;
      const out = [];
      let index = 0;
      const walk = (value) => {
        if (Array.isArray(value)) { for (const item of value) walk(item); return; }
        if (value === null || value === undefined || typeof value === "boolean") return;
        out.push(fn.call(thisArg, value, index++));
      };
      walk(children);
      return out;
    },
    forEach(children, fn, thisArg) { Children.map(children, fn, thisArg); },
    count(children) { let count = 0; Children.map(children, () => { count++; return null; }); return count; },
    toArray(children) { const out = []; Children.map(children, (child) => { out.push(child); return null; }); return out; },
    only(children) {
      const arr = Children.toArray(children);
      if (arr.length !== 1) throw new Error("React.Children.only expected to receive a single React element child.");
      return arr[0];
    },
  };

  function runEffects(inst) {
    if (!inst) return;
    if (inst.kind === "class") {
      runEffects(inst.child);
      if (inst.rendered) {
        inst.rendered = false;
        const instance = inst.instance;
        try {
          if (!inst.mounted) {
            inst.mounted = true;
            if (typeof instance.componentDidMount === "function") instance.componentDidMount();
          } else if (typeof instance.componentDidUpdate === "function") {
            instance.componentDidUpdate(inst.prevProps, inst.prevState);
          }
        } catch (error) {
          fail(error);
        }
        for (const callback of inst.callbacks.splice(0)) {
          try { callback.call(instance); } catch (error) { fail(error); }
        }
      }
    } else if (inst.kind === "component") {
      for (const hook of inst.hooks) {
        if (!hook) continue;
        if (hook.kind === "external") {
          if (!hook.notify) hook.notify = () => { dirty = true; };
          if (hook.subscribedTo !== hook.subscribe) {
            if (typeof hook.unsubscribe === "function") {
              const unsubscribe = hook.unsubscribe;
              hook.unsubscribe = null;
              try { unsubscribe(); } catch (error) { fail(error); }
            }
            hook.subscribedTo = hook.subscribe;
            try {
              const unsubscribe = hook.subscribe(hook.notify);
              if (typeof unsubscribe === "function") hook.unsubscribe = unsubscribe;
            } catch (error) {
              fail(error);
            }
          }
          continue;
        }
        if (hook.kind === "effect" && hook.pending) {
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
    } else if (inst.kind === "host" || inst.kind === "fragment" || inst.kind === "provider") {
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
    if (inst.kind === "component" || inst.kind === "class") {
      serializeInto(inst.child, out);
      return;
    }
    if (inst.kind === "fragment" || inst.kind === "provider") {
      for (const child of inst.children) serializeInto(child, out);
      return;
    }
    if (inst.kind === "text") {
      out.push({ type: "#text", text: String(inst.text) });
      return;
    }
    const isFormField = inst.type === "Form.TextField" || inst.type === "Form.TextArea" ||
      inst.type === "Form.Checkbox" || inst.type === "Form.Dropdown";
    let fieldId = null;
    if (isFormField) {
      fieldId = inst.props.id !== undefined ? String(inst.props.id)
        : inst.props.title !== undefined ? String(inst.props.title) : "";
      if (activeFormFields) activeFormFields.add(fieldId);
      const hasValue = inst.props.value !== undefined;
      if (inst.type === "Form.Checkbox") {
        if (hasValue) formValues[fieldId] = Boolean(inst.props.value);
        else if (!Object.prototype.hasOwnProperty.call(formValues, fieldId))
          formValues[fieldId] = Boolean(inst.props.defaultValue);
      } else {
        if (hasValue) formValues[fieldId] = inst.props.value;
        else if (!Object.prototype.hasOwnProperty.call(formValues, fieldId)) {
          let value = inst.props.defaultValue;
          if (value === undefined && inst.type === "Form.Dropdown") {
            const item = inst.children.find((child) => child.kind === "host" && child.type === "Form.Dropdown.Item");
            if (item) value = item.props.value !== undefined ? item.props.value : item.props.title;
          }
          if (value === undefined || value === null) value = "";
          formValues[fieldId] = value;
        }
      }
    }
)TCEXT"
        R"TCEXT(    const props = {};
    const node = { id: inst.id, type: inst.type, props, children: [] };
    if ((inst.type === "List" || inst.type === "Grid") && typeof inst.props.onSearchTextChange === "function")
      searchFn = inst.props.onSearchTextChange;
    for (const key of Object.keys(inst.props)) {
      if (key === "children") continue;
      if (key === "onChange" && isFormField) continue;
      const encoded = encodeProp(inst.props[key], inst.id, key);
      if (encoded !== undefined) props[key] = encoded;
    }
    if (isFormField) {
      const originalOnChange = inst.props.onChange;
      const id = fieldId;
      const fieldType = inst.type;
      const handler = (value) => {
        if (fieldType === "Form.Checkbox") formValues[id] = Boolean(value);
        else formValues[id] = value === undefined || value === null ? "" : value;
        dirty = true;
        if (typeof originalOnChange === "function") return originalOnChange(value);
      };
      props.onChange = encodeProp(handler, inst.id, "onChange");
      if (inst.props.value === undefined) {
        props.value = inst.type === "Form.Checkbox" ? Boolean(formValues[fieldId]) : formValues[fieldId];
      }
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
            const allSame = contents.every((entry) => entry.type === first.type);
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
    activeFormFields = new Set();
    const roots = [];
    serializeInto(rootInstance, roots);
    for (const key of Object.keys(formValues)) if (!activeFormFields.has(key)) delete formValues[key];
    activeFormFields = null;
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

  function popToRoot() {
    while (navigationStack.length > 1) popScreen();
    dirty = true;
    return Promise.resolve();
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
      popToRoot();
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

  function Dropdown(type) {
    return function DropdownComponent(props) {
      const defaultValue = props.defaultValue;
      useEffect(() => {
        if (defaultValue !== undefined && typeof props.onChange === "function") props.onChange(defaultValue);
      }, []);
      return createElement(type, omit(props, ["children"]), props.children);
    };
  }
  function DropdownItem(type) {
    return function DropdownItemComponent(props) {
)TCEXT"
        R"TCEXT(      return createElement(type, omit(props, ["children"]), props.children);
    };
  }
  List.Item = ListItem;
  List.Section = Section("List.Section");
  function EmptyView(type) {
    return function EmptyViewComponent(props) {
      return createElement(type, omit(props, ["children", "actions"]), slot("actions", props.actions), props.children);
    };
  }
  List.EmptyView = EmptyView("List.EmptyView");
  List.Dropdown = Dropdown("List.Dropdown");
  List.Dropdown.Item = DropdownItem("List.Dropdown.Item");
  List.Dropdown.Section = Section("List.Dropdown.Section");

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
  Grid.EmptyView = EmptyView("Grid.EmptyView");
  Grid.Dropdown = Dropdown("Grid.Dropdown");
  Grid.Dropdown.Item = DropdownItem("Grid.Dropdown.Item");
  Grid.Dropdown.Section = Section("Grid.Dropdown.Section");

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
          if (typeof bodyValue === "string") body = bodyValue;
          else if (bodyValue instanceof URLSearchParams) body = bodyValue.toString();
          else if (bodyValue instanceof Uint8Array) body = decodeBytesToString(bodyValue, "utf8");
          else body = JSON.stringify(bodyValue);
        }
        let timeout = 30000;
        const signal = options.signal || (input && input.signal);
        if (signal && signal.aborted) throw (signal.reason || new Error("The operation was aborted"));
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
)TCEXT"
        R"TCEXT(          text: () => Promise.resolve(data.body || ""),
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

  class AbortController {
    constructor() {
      this.signal = new AbortSignal();
    }
    abort(reason) {
      if (this.signal.aborted) return;
      this.signal.aborted = true;
      this.signal.reason = reason === undefined ? new Error("Aborted") : reason;
      for (const listener of this.signal._listeners.slice()) {
        try { listener({ type: "abort", target: this.signal }); } catch (ignored) {}
      }
    }
  }
  globalThis.AbortController = AbortController;

  // ---- URL / URLSearchParams ----

  function encodeQueryComponent(value) {
    return encodeURIComponent(String(value)).replace(/%20/g, "+").replace(/[!'()*]/g, (c) => "%" + c.charCodeAt(0).toString(16).toUpperCase());
  }
  function decodeQueryComponent(value) {
    const text = String(value).replace(/\+/g, " ");
    try { return decodeURIComponent(text); } catch (ignored) { return text; }
  }

  class URLSearchParams {
    constructor(init) {
      this._pairs = [];
      if (init instanceof URLSearchParams) {
        for (const pair of init._pairs) this._pairs.push([pair[0], pair[1]]);
      } else if (typeof init === "string") {
        const text = init.startsWith("?") ? init.slice(1) : init;
        if (text) {
          for (const part of text.split("&")) {
            if (!part) continue;
            const eq = part.indexOf("=");
            const name = eq < 0 ? part : part.slice(0, eq);
            const value = eq < 0 ? "" : part.slice(eq + 1);
            this._pairs.push([decodeQueryComponent(name), decodeQueryComponent(value)]);
          }
        }
      } else if (Array.isArray(init)) {
        for (const pair of init) {
          if (pair && pair.length >= 2) this._pairs.push([String(pair[0]), String(pair[1])]);
        }
      } else if (init && typeof init === "object") {
        if (typeof init[Symbol.iterator] === "function") {
          for (const pair of init) {
            if (pair && pair.length >= 2) this._pairs.push([String(pair[0]), String(pair[1])]);
          }
        } else {
          for (const key of Object.keys(init)) this._pairs.push([String(key), String(init[key] === undefined ? "" : init[key])]);
        }
      }
    }
    get size() { return this._pairs.length; }
    append(name, value) { this._pairs.push([String(name), String(value)]); }
    delete(name, value) {
      const n = String(name);
      const v = value === undefined ? undefined : String(value);
      this._pairs = this._pairs.filter((pair) => pair[0] !== n || (v !== undefined && pair[1] !== v));
    }
    get(name) {
      const n = String(name);
      for (const pair of this._pairs) if (pair[0] === n) return pair[1];
      return null;
    }
    getAll(name) {
      const n = String(name);
      const out = [];
      for (const pair of this._pairs) if (pair[0] === n) out.push(pair[1]);
      return out;
    }
    has(name, value) {
      const n = String(name);
      const v = value === undefined ? undefined : String(value);
      return this._pairs.some((pair) => pair[0] === n && (v === undefined || pair[1] === v));
    }
    set(name, value) {
      const n = String(name);
      const v = String(value);
      let found = false;
      const out = [];
      for (const pair of this._pairs) {
        if (pair[0] !== n) out.push(pair);
        else if (!found) { out.push([n, v]); found = true; }
      }
      if (!found) out.push([n, v]);
      this._pairs = out;
    }
    sort() {
      this._pairs.sort((a, b) => (a[0] < b[0] ? -1 : a[0] > b[0] ? 1 : 0));
    }
    forEach(callback, thisArg) {
      for (const pair of this._pairs.slice()) callback.call(thisArg, pair[1], pair[0], this);
    }
    entries() { return this._pairs[Symbol.iterator](); }
    keys() { return this._pairs.map((pair) => pair[0])[Symbol.iterator](); }
    values() { return this._pairs.map((pair) => pair[1])[Symbol.iterator](); }
    [Symbol.iterator]() { return this.entries(); }
    toString() {
      return this._pairs.map((pair) => encodeQueryComponent(pair[0]) + "=" + encodeQueryComponent(pair[1])).join("&");
    }
  }

  function normalizeUrlPath(pathname) {
    if (!pathname) return "";
    const input = pathname.startsWith("/") ? pathname : "/" + pathname;
    const segments = input.split("/");
    const out = [];
    for (let i = 0; i < segments.length; i++) {
      const seg = segments[i];
      if (seg === ".") {
        if (i === segments.length - 1) out.push("");
      } else if (seg === "..") {
        if (out.length > 1) out.pop();
        if (i === segments.length - 1) out.push("");
      } else {
        out.push(seg);
      }
    }
    let result = out.join("/");
    if (!result.startsWith("/")) result = "/" + result;
    return result;
  }

  class URL {
    constructor(input, base) {
      let text = String(input === undefined ? "" : input).trim();
      if (base !== undefined && base !== null) {
        const b = base instanceof URL ? base : new URL(base);
        if (!/^[a-zA-Z][a-zA-Z0-9+.-]*:/.test(text)) {
          if (text.startsWith("//")) text = b.protocol + text;
          else if (text.startsWith("/")) text = b.protocol + "//" + b.host + text;
          else if (text.startsWith("?")) text = b.protocol + "//" + b.host + b.pathname + text;
          else if (text.startsWith("#")) text = b.protocol + "//" + b.host + b.pathname + b.search + text;
          else if (text === "") text = b.href;
          else {
            const dir = b.pathname.slice(0, b.pathname.lastIndexOf("/") + 1);
            text = b.protocol + "//" + b.host + dir + text;
          }
        }
      }
      const match = /^([a-zA-Z][a-zA-Z0-9+.-]*):(?:\/\/([^/?#]*))?([^?#]*)(\?[^#]*)?(#.*)?$/.exec(text);
      if (!match) throw new TypeError("Invalid URL: " + text);
      this.protocol = match[1].toLowerCase() + ":";
      const authority = match[2];
      this._hasAuthority = authority !== undefined;
      this.username = "";
      this.password = "";
      this.hostname = "";
      this.port = "";
      if (this._hasAuthority) {
        let hostPort = authority;
        const at = authority.lastIndexOf("@");
        if (at >= 0) {
          const userinfo = authority.slice(0, at);
          hostPort = authority.slice(at + 1);
          const colon = userinfo.indexOf(":");
          if (colon >= 0) {
            this.username = userinfo.slice(0, colon);
            this.password = userinfo.slice(colon + 1);
          } else {
            this.username = userinfo;
          }
        }
        if (hostPort.startsWith("[")) {
          const close = hostPort.indexOf("]");
          if (close < 0) throw new TypeError("Invalid URL: " + text);
          this.hostname = hostPort.slice(0, close + 1).toLowerCase();
          if (hostPort.charAt(close + 1) === ":") this.port = hostPort.slice(close + 2);
        } else {
          const colon = hostPort.lastIndexOf(":");
          if (colon >= 0) {
            this.hostname = hostPort.slice(0, colon).toLowerCase();
            this.port = hostPort.slice(colon + 1);
          } else {
            this.hostname = hostPort.toLowerCase();
          }
        }
        if ((this.protocol === "http:" && this.port === "80") || (this.protocol === "https:" && this.port === "443")) this.port = "";
      }
      const special = this.protocol === "http:" || this.protocol === "https:" || this.protocol === "ws:" || this.protocol === "wss:" || this.protocol === "ftp:";
      let pathname = match[3] || "";
      if (this._hasAuthority || special) {
        if (!pathname) pathname = "/";
        this.pathname = normalizeUrlPath(pathname);
      } else {
        this.pathname = pathname;
      }
      this.search = match[4] || "";
)TCEXT"
        R"TCEXT(      this.hash = match[5] || "";
      this._searchParams = null;
    }
    get host() { return this.hostname + (this.port ? ":" + this.port : ""); }
    set host(value) {
      const text = String(value);
      const colon = text.lastIndexOf(":");
      if (colon >= 0 && !text.startsWith("[")) { this.hostname = text.slice(0, colon).toLowerCase(); this.port = text.slice(colon + 1); }
      else { this.hostname = text.toLowerCase(); this.port = ""; }
    }
    get origin() {
      if (this.protocol === "blob:") { try { return new URL(this.pathname.split("/").slice(0, 3).join("/")).origin; } catch (ignored) { return "null"; } }
      if (this.protocol === "http:" || this.protocol === "https:" || this.protocol === "ws:" || this.protocol === "wss:" || this.protocol === "ftp:") {
        return this.protocol + "//" + this.host;
      }
      return "null";
    }
    get href() { return this.toString(); }
    set href(value) {
      const next = new URL(String(value));
      Object.assign(this, {
        protocol: next.protocol, username: next.username, password: next.password, hostname: next.hostname,
        port: next.port, pathname: next.pathname, search: next.search, hash: next.hash,
        _hasAuthority: next._hasAuthority, _searchParams: null,
      });
    }
    get searchParams() {
      if (!this._searchParams) this._searchParams = new URLSearchParams(this.search);
      return this._searchParams;
    }
    toString() {
      let out = this.protocol;
      if (this._hasAuthority) {
        out += "//";
        if (this.username || this.password) out += this.username + (this.password ? ":" + this.password : "") + "@";
        out += this.host;
      }
      out += this.pathname + this.search + this.hash;
      return out;
    }
    toJSON() { return this.toString(); }
    static canParse(input, base) {
      try { new URL(input, base); return true; } catch (ignored) { return false; }
    }
  }

  globalThis.URL = URL;
  globalThis.URLSearchParams = URLSearchParams;

  // ---- UTF-8, Buffer, TextEncoder/TextDecoder ----

  function utf8Encode(str) {
    const bytes = [];
    const text = String(str);
    for (let i = 0; i < text.length; i++) {
      let code = text.charCodeAt(i);
      if (code >= 0xd800 && code <= 0xdbff && i + 1 < text.length) {
        const next = text.charCodeAt(i + 1);
        if (next >= 0xdc00 && next <= 0xdfff) {
          code = 0x10000 + ((code - 0xd800) << 10) + (next - 0xdc00);
          i++;
        }
      }
      if (code < 0x80) bytes.push(code);
      else if (code < 0x800) bytes.push(0xc0 | (code >> 6), 0x80 | (code & 63));
      else if (code < 0x10000) bytes.push(0xe0 | (code >> 12), 0x80 | ((code >> 6) & 63), 0x80 | (code & 63));
      else bytes.push(0xf0 | (code >> 18), 0x80 | ((code >> 12) & 63), 0x80 | ((code >> 6) & 63), 0x80 | (code & 63));
    }
    return bytes;
  }

  function utf8Decode(bytes) {
    let out = "";
    let i = 0;
    while (i < bytes.length) {
      const b = bytes[i++];
      if (b < 0x80) { out += String.fromCharCode(b); continue; }
      let need = 0;
      let code = 0;
      if ((b & 0xe0) === 0xc0) { need = 1; code = b & 0x1f; }
      else if ((b & 0xf0) === 0xe0) { need = 2; code = b & 0x0f; }
      else if ((b & 0xf8) === 0xf0) { need = 3; code = b & 0x07; }
      else { out += "\ufffd"; continue; }
      if (i + need > bytes.length) { out += "\ufffd"; break; }
      let valid = true;
      for (let k = 0; k < need; k++) {
        const c = bytes[i + k];
        if ((c & 0xc0) !== 0x80) { valid = false; break; }
        code = (code << 6) | (c & 0x3f);
      }
      if (!valid) { out += "\ufffd"; continue; }
      i += need;
      if (code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) { out += "\ufffd"; continue; }
      if (code < 0x10000) out += String.fromCharCode(code);
      else {
        code -= 0x10000;
        out += String.fromCharCode(0xd800 + (code >> 10), 0xdc00 + (code & 0x3ff));
      }
    }
    return out;
  }

  function bytesToBinaryString(bytes) {
    let out = "";
    for (let i = 0; i < bytes.length; i += 0x8000) {
      const end = Math.min(bytes.length, i + 0x8000);
      const chunk = [];
      for (let j = i; j < end; j++) chunk.push(bytes[j] & 255);
      out += String.fromCharCode.apply(null, chunk);
    }
    return out;
  }

  function binaryStringToBytes(binary) {
    const bytes = new Uint8Array(binary.length);
    for (let i = 0; i < binary.length; i++) bytes[i] = binary.charCodeAt(i) & 255;
    return bytes;
  }

  function normalizeEncoding(encoding) {
    const name = String(encoding === undefined || encoding === null ? "utf8" : encoding).toLowerCase().replace(/-/g, "");
    if (name === "utf8" || name === "") return "utf8";
    if (name === "base64") return "base64";
    if (name === "base64url") return "base64url";
    if (name === "hex") return "hex";
    if (name === "utf16le" || name === "ucs2" || name === "ucs2le") return "utf16le";
    if (name === "latin1" || name === "binary") return "latin1";
    if (name === "ascii") return "ascii";
    return "utf8";
  }

  function encodeStringBytes(text, encoding) {
    const value = String(text);
    const enc = normalizeEncoding(encoding);
    if (enc === "utf8") return utf8Encode(value);
    if (enc === "latin1" || enc === "ascii") {
      const bytes = new Uint8Array(value.length);
      for (let i = 0; i < value.length; i++) bytes[i] = value.charCodeAt(i) & 255;
      return Array.from(bytes);
    }
    if (enc === "utf16le") {
      const bytes = new Uint8Array(value.length * 2);
      for (let i = 0; i < value.length; i++) {
        const code = value.charCodeAt(i);
        bytes[i * 2] = code & 255;
        bytes[i * 2 + 1] = (code >> 8) & 255;
      }
      return Array.from(bytes);
    }
    if (enc === "base64" || enc === "base64url") {
      let cleaned = value.replace(/\s+/g, "").replace(/-/g, "+").replace(/_/g, "/");
      const binary = atob(cleaned);
      return Array.from(binaryStringToBytes(binary));
    }
    if (enc === "hex") {
      const bytes = [];
      for (let i = 0; i + 1 < value.length; i += 2) {
        const byte = parseInt(value.slice(i, i + 2), 16);
        bytes.push(isNaN(byte) ? 0 : byte & 255);
      }
      return bytes;
    }
    return utf8Encode(value);
  }

  function decodeBytesToString(bytes, encoding) {
    const enc = normalizeEncoding(encoding);
    if (enc === "utf8") return utf8Decode(bytes);
    if (enc === "latin1" || enc === "ascii") {
      let out = "";
      for (let i = 0; i < bytes.length; i++) out += String.fromCharCode(enc === "ascii" ? bytes[i] & 127 : bytes[i]);
      return out;
    }
    if (enc === "utf16le") {
      let out = "";
      for (let i = 0; i + 1 < bytes.length; i += 2) out += String.fromCharCode(bytes[i] | (bytes[i + 1] << 8));
      return out;
    }
    if (enc === "base64" || enc === "base64url") {
      let out = btoa(bytesToBinaryString(bytes));
      if (enc === "base64url") out = out.replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
      return out;
    }
    if (enc === "hex") {
      let out = "";
      for (let i = 0; i < bytes.length; i++) out += (bytes[i] < 16 ? "0" : "") + bytes[i].toString(16);
      return out;
    }
    return utf8Decode(bytes);
  }

  class Buffer extends Uint8Array {
    constructor(...args) { super(...args); }
    static isBuffer(value) { return value instanceof Buffer; }
    static isEncoding(encoding) {
      return ["utf8", "utf-8", "base64", "base64url", "hex", "utf16le", "ucs2", "ucs-2", "latin1", "binary", "ascii"].includes(String(encoding).toLowerCase());
    }
    static from(value, encoding, length) {
      if (typeof value === "string") {
        const bytes = encodeStringBytes(value, encoding);
        const out = new Buffer(bytes.length);
        out.set(bytes);
        return out;
      }
      if (value instanceof ArrayBuffer) {
)TCEXT"
        R"TCEXT(        const view = new Uint8Array(value, encoding || 0, length === undefined ? value.byteLength - (encoding || 0) : length);
        const out = new Buffer(view.length);
        out.set(view);
        return out;
      }
      if (ArrayBuffer.isView(value)) {
        const view = new Uint8Array(value.buffer, value.byteOffset, value.byteLength);
        const out = new Buffer(view.length);
        out.set(view);
        return out;
      }
      if (Array.isArray(value) || (value && typeof value.length === "number")) {
        const out = new Buffer(value.length);
        for (let i = 0; i < value.length; i++) out[i] = Number(value[i]) & 255;
        return out;
      }
      if (value && typeof value === "object" && value.type === "Buffer" && Array.isArray(value.data)) return Buffer.from(value.data);
      throw new TypeError("Buffer.from: unsupported value");
    }
    static alloc(size, fill, encoding) {
      const out = new Buffer(Number(size) || 0);
      if (fill !== undefined) out.fill(fill, 0, out.length, encoding);
      return out;
    }
    static allocUnsafe(size) { return new Buffer(Number(size) || 0); }
    static allocUnsafeSlow(size) { return new Buffer(Number(size) || 0); }
    static concat(list, totalLength) {
      const arrays = (list || []).map((item) => (item instanceof Uint8Array ? item : Buffer.from(item)));
      let length = totalLength;
      if (length === undefined) {
        length = 0;
        for (const item of arrays) length += item.length;
      }
      const out = new Buffer(length);
      let offset = 0;
      for (const item of arrays) {
        if (offset >= out.length) break;
        const copy = Math.min(item.length, out.length - offset);
        out.set(item.subarray(0, copy), offset);
        offset += copy;
      }
      return out;
    }
    static byteLength(value, encoding) {
      if (typeof value === "string") return encodeStringBytes(value, encoding).length;
      if (value && typeof value.byteLength === "number") return value.byteLength;
      return 0;
    }
    fill(value, start, end, encoding) {
      const from = start === undefined ? 0 : start;
      const to = end === undefined ? this.length : end;
      if (typeof value === "string") {
        const bytes = encodeStringBytes(value, encoding);
        for (let i = from; i < to; i++) this[i] = bytes.length ? bytes[(i - from) % bytes.length] : 0;
      } else {
        for (let i = from; i < to; i++) this[i] = Number(value) & 255;
      }
      return this;
    }
    slice(start, end) {
      const from = start === undefined ? 0 : start < 0 ? Math.max(this.length + start, 0) : Math.min(start, this.length);
      const to = end === undefined ? this.length : end < 0 ? Math.max(this.length + end, 0) : Math.min(end, this.length);
      const out = new Buffer(Math.max(0, to - from));
      if (to > from) out.set(this.subarray(from, to));
      return out;
    }
    toString(encoding, start, end) {
      const from = start === undefined ? 0 : start;
      const to = end === undefined ? this.length : end;
      return decodeBytesToString(this.subarray(from, to), encoding);
    }
    toJSON() { return { type: "Buffer", data: Array.from(this) }; }
    copy(target, targetStart, start, end) {
      const ts = targetStart || 0;
      const s = start || 0;
      const e = end === undefined ? this.length : end;
      for (let i = s; i < e && ts + (i - s) < target.length; i++) target[ts + (i - s)] = this[i];
      return Math.max(0, Math.min(e, this.length) - s);
    }
  }
  globalThis.Buffer = Buffer;

  class TextEncoder {
    get encoding() { return "utf-8"; }
    encode(input) {
      const bytes = utf8Encode(input === undefined ? "" : String(input));
      const out = new Uint8Array(bytes.length);
      out.set(bytes);
      return out;
    }
    encodeInto(input, destination) {
      const bytes = utf8Encode(input === undefined ? "" : String(input));
      const written = Math.min(bytes.length, destination.length);
      destination.set(bytes.slice(0, written));
      return { read: String(input).length, written };
    }
  }
  class TextDecoder {
    constructor(encoding) { this.encoding = normalizeEncoding(encoding); }
    decode(input) {
      if (input === undefined || input === null) return "";
      let bytes;
      if (input instanceof ArrayBuffer) bytes = new Uint8Array(input);
      else if (ArrayBuffer.isView(input)) bytes = new Uint8Array(input.buffer, input.byteOffset, input.byteLength);
      else bytes = input;
      return decodeBytesToString(bytes, this.encoding);
    }
  }
  globalThis.TextEncoder = TextEncoder;
  globalThis.TextDecoder = TextDecoder;

  // ---- node:crypto ----

  function randomBytesBuffer(count) {
    const n = Number(count);
    if (!Number.isInteger(n) || n < 0) throw new RangeError("randomBytes size must be a non-negative integer");
    if (n === 0) return new Buffer(0);
    const hex = native.randomBytes(n);
    if (typeof hex !== "string" || hex.length !== n * 2) throw new Error("Secure random number generator failed.");
    const out = new Buffer(n);
    for (let i = 0; i < n; i++) out[i] = parseInt(hex.substr(i * 2, 2), 16);
    return out;
  }
  function randomFillInto(buffer, offset, size, callback) {
    const start = offset === undefined ? 0 : Number(offset) || 0;
    const length = size === undefined ? buffer.length - start : Number(size) || 0;
    if (start < 0 || length < 0 || start + length > buffer.length) throw new RangeError("randomFill: out of range");
    const bytes = randomBytesBuffer(length);
    for (let i = 0; i < length; i++) buffer[start + i] = bytes[i];
    if (typeof callback === "function") { queueMicrotask(() => callback(null, buffer)); return undefined; }
    return buffer;
  }
  function cryptoRandomBytes(size, callback) {
    const out = randomBytesBuffer(size);
    if (typeof callback === "function") { queueMicrotask(() => callback(null, out)); return undefined; }
    return out;
  }
  function cryptoRandomFill(buffer, offset, size, callback) {
    if (typeof offset === "function") return randomFillInto(buffer, 0, buffer.length - 0, offset);
    if (typeof size === "function") return randomFillInto(buffer, offset, buffer.length - (Number(offset) || 0), size);
    return randomFillInto(buffer, offset, size, callback);
  }
  function cryptoRandomFillSync(buffer, offset, size) {
    return randomFillInto(buffer, offset, size, null);
  }
  function cryptoRandomInt(minOrMax, maxOrCallback, maybeCallback) {
    let min = 0, max = minOrMax, callback = null;
    if (typeof maxOrCallback === "number") { min = minOrMax; max = maxOrCallback; callback = typeof maybeCallback === "function" ? maybeCallback : null; }
    else if (typeof maxOrCallback === "function") callback = maxOrCallback;
    if (!Number.isInteger(min) || !Number.isInteger(max)) throw new TypeError("randomInt bounds must be integers");
    if (min >= max) throw new RangeError("randomInt: max must be greater than min");
    const range = max - min;
    if (range > 0xffffffff) throw new RangeError("randomInt: range too large");
    const limit = Math.floor(0x100000000 / range) * range;
    let value;
    do {
      const b = randomBytesBuffer(4);
      value = ((b[0] << 24) | (b[1] << 16) | (b[2] << 8) | b[3]) >>> 0;
    } while (value >= limit);
    const result = min + (value % range);
    if (callback) { queueMicrotask(() => callback(null, result)); return undefined; }
    return result;
  }
  function cryptoRandomUUID() {
    const b = randomBytesBuffer(16);
    b[6] = (b[6] & 0x0f) | 0x40;
    b[8] = (b[8] & 0x3f) | 0x80;
    let hex = "";
    for (let i = 0; i < 16; i++) hex += (b[i] < 16 ? "0" : "") + b[i].toString(16);
    return hex.slice(0, 8) + "-" + hex.slice(8, 12) + "-" + hex.slice(12, 16) + "-" + hex.slice(16, 20) + "-" + hex.slice(20);
  }
  function cryptoGetRandomValues(array) {
    if (!array || !ArrayBuffer.isView(array)) throw new TypeError("Expected an ArrayBufferView");
)TCEXT"
        R"TCEXT(    const bytes = new Uint8Array(array.buffer, array.byteOffset, array.byteLength);
    const limit = Math.min(bytes.length, 65536);
    if (bytes.length > 65536) throw new RangeError("QuotaExceededError");
    const random = randomBytesBuffer(limit);
    bytes.set(random, 0);
    return array;
  }
  function sha1Hex(bytes) {
    let h0 = 0x67452301, h1 = 0xefcdab89, h2 = 0x98badcfe, h3 = 0x10325476, h4 = 0xc3d2e1f0;
    const bitLen = bytes.length * 8;
    const paddedLength = ((bytes.length + 9 + 63) >> 6) << 6;
    const padded = new Uint8Array(paddedLength);
    padded.set(bytes);
    padded[bytes.length] = 0x80;
    const lenPos = paddedLength - 8;
    const hi = Math.floor(bitLen / 0x100000000);
    const lo = bitLen >>> 0;
    padded[lenPos] = (hi >>> 24) & 255; padded[lenPos + 1] = (hi >>> 16) & 255;
    padded[lenPos + 2] = (hi >>> 8) & 255; padded[lenPos + 3] = hi & 255;
    padded[lenPos + 4] = (lo >>> 24) & 255; padded[lenPos + 5] = (lo >>> 16) & 255;
    padded[lenPos + 6] = (lo >>> 8) & 255; padded[lenPos + 7] = lo & 255;
    const w = new Uint32Array(80);
    for (let offset = 0; offset < paddedLength; offset += 64) {
      for (let i = 0; i < 16; i++) {
        w[i] = ((padded[offset + i * 4] << 24) | (padded[offset + i * 4 + 1] << 16) | (padded[offset + i * 4 + 2] << 8) | padded[offset + i * 4 + 3]) >>> 0;
      }
      for (let i = 16; i < 80; i++) {
        const x = w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16];
        w[i] = ((x << 1) | (x >>> 31)) >>> 0;
      }
      let a = h0, b = h1, c = h2, d = h3, e = h4;
      for (let i = 0; i < 80; i++) {
        let f, k;
        if (i < 20) { f = (b & c) | (~b & d); k = 0x5a827999; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ed9eba1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8f1bbcdc; }
        else { f = b ^ c ^ d; k = 0xca62c1d6; }
        const temp = ((((a << 5) | (a >>> 27)) >>> 0) + ((f >>> 0)) + e + k + w[i]) >>> 0;
        e = d; d = c; c = ((b << 30) | (b >>> 2)) >>> 0; b = a; a = temp;
      }
      h0 = (h0 + a) >>> 0; h1 = (h1 + b) >>> 0; h2 = (h2 + c) >>> 0; h3 = (h3 + d) >>> 0; h4 = (h4 + e) >>> 0;
    }
    let out = "";
    for (const value of [h0, h1, h2, h3, h4]) out += ("00000000" + value.toString(16)).slice(-8);
    return out;
  }
  function cryptoCreateHash(algorithm) {
    const name = String(algorithm).toLowerCase().replace(/-/g, "");
    if (name !== "sha1") throw new Error("Unsupported hash algorithm: " + algorithm);
    const chunks = [];
    const hash = {
      update(data, encoding) {
        if (typeof data === "string") chunks.push(encodeStringBytes(data, encoding));
        else if (data instanceof Uint8Array) chunks.push(Array.from(data));
        else chunks.push(Array.from(Buffer.from(data)));
        return hash;
      },
      write(data, encoding) { hash.update(data, encoding); return true; },
      end(data, encoding) { if (data !== undefined) hash.update(data, encoding); },
      digest(encoding) {
        let total = 0;
        for (const chunk of chunks) total += chunk.length;
        const bytes = new Uint8Array(total);
        let offset = 0;
        for (const chunk of chunks) { bytes.set(chunk, offset); offset += chunk.length; }
        chunks.length = 0;
        const hex = sha1Hex(bytes);
        if (!encoding) return Buffer.from(hex, "hex");
        if (String(encoding).toLowerCase() === "hex") return hex;
        return Buffer.from(hex, "hex").toString(encoding);
      },
    };
    return hash;
  }
  const cryptoModule = {
    randomBytes: cryptoRandomBytes,
    randomFill: cryptoRandomFill,
    randomFillSync: cryptoRandomFillSync,
    randomInt: cryptoRandomInt,
    randomUUID: cryptoRandomUUID,
    getRandomValues: cryptoGetRandomValues,
    createHash: cryptoCreateHash,
    webcrypto: { getRandomValues: cryptoGetRandomValues, randomUUID: cryptoRandomUUID },
    __esModule: true,
  };
  cryptoModule.default = cryptoModule;
  globalThis.crypto = cryptoModule.webcrypto;

  // ---- EventEmitter, streams, node:util, node:path, node:os, node:fs ----

  class EventEmitter {
    constructor() { this._events = Object.create(null); }
    on(type, listener) {
      if (typeof listener !== "function") return this;
      (this._events[type] || (this._events[type] = [])).push(listener);
      if (type === "newListener") {}
      return this;
    }
    addListener(type, listener) { return this.on(type, listener); }
    prependListener(type, listener) {
      if (typeof listener !== "function") return this;
      (this._events[type] || (this._events[type] = [])).unshift(listener);
      return this;
    }
    once(type, listener) {
      if (typeof listener !== "function") return this;
      const self = this;
      const wrapper = function (...args) {
        self.removeListener(type, wrapper);
        return listener.apply(this, args);
      };
      wrapper.listener = listener;
      return this.on(type, wrapper);
    }
    removeListener(type, listener) {
      const list = this._events[type];
      if (!list) return this;
      this._events[type] = list.filter((item) => item !== listener && item.listener !== listener);
      return this;
    }
    off(type, listener) { return this.removeListener(type, listener); }
    removeAllListeners(type) {
      if (type === undefined) this._events = Object.create(null);
      else delete this._events[type];
      return this;
    }
    emit(type, ...args) {
      const list = this._events[type];
      if (!list || !list.length) return false;
      for (const listener of list.slice()) {
        try { listener.apply(this, args); } catch (error) { fail(error); }
      }
      return true;
    }
    listeners(type) { return (this._events[type] || []).slice(); }
    rawListeners(type) { return (this._events[type] || []).slice(); }
    listenerCount(type) { return (this._events[type] || []).length; }
    eventNames() { return Object.keys(this._events); }
    setMaxListeners() { return this; }
    getMaxListeners() { return 10; }
  }

  class Stream extends EventEmitter {
    pipe(destination) {
      const dest = destination;
      this.on("data", (chunk) => { if (dest && typeof dest.write === "function") dest.write(chunk); });
      this.on("end", () => { if (dest && typeof dest.end === "function") dest.end(); });
      this.on("error", (error) => { if (dest && typeof dest.emit === "function") dest.emit("error", error); });
      return dest;
    }
  }

  class PassThrough extends Stream {
    constructor(options) {
      super();
      this._buffer = [];
      this._ended = false;
      this._endEmitted = false;
      this._flushing = false;
      this._encoding = null;
      this._destroyed = false;
      this._options = options || {};
    }
    write(chunk, encoding, callback) {
      if (typeof encoding === "function") callback = encoding;
      if (this._destroyed) return false;
      if (chunk !== null && chunk !== undefined) {
        if (typeof chunk === "string") this._buffer.push(chunk);
        else if (chunk instanceof Uint8Array) this._buffer.push(this._encoding && this._encoding !== "buffer" ? chunk.toString(this._encoding) : chunk);
        else this._buffer.push(chunk);
      }
      this._flush();
      if (typeof callback === "function") queueMicrotask(() => callback());
      return true;
    }
    end(chunk, encoding, callback) {
      if (typeof chunk === "function") { callback = chunk; chunk = undefined; encoding = undefined; }
      if (typeof encoding === "function") { callback = encoding; encoding = undefined; }
      if (arguments.length > 0 && chunk !== undefined) this.write(chunk, encoding);
      this._ended = true;
      this._flush();
      if (typeof callback === "function") queueMicrotask(() => callback());
      this.emit("finish");
      return this;
    }
    on(type, listener) {
      super.on(type, listener);
      if (type === "data" || type === "end") queueMicrotask(() => this._flush());
      return this;
    }
)TCEXT"
        R"TCEXT(    addListener(type, listener) { return this.on(type, listener); }
    _flush() {
      if (this._flushing) return;
      this._flushing = true;
      try {
        for (;;) {
          const dataListeners = this._events.data;
          if (!this._buffer.length || !dataListeners || !dataListeners.length) break;
          const chunk = this._buffer.shift();
          super.emit("data", chunk);
        }
        const endListeners = this._events.end;
        if (this._ended && !this._buffer.length && !this._endEmitted && endListeners && endListeners.length) {
          this._endEmitted = true;
          super.emit("end");
        }
      } finally {
        this._flushing = false;
      }
    }
    setEncoding(encoding) { this._encoding = normalizeEncoding(encoding); return this; }
    pause() { return this; }
    resume() { return this; }
    destroy(error) {
      this._destroyed = true;
      this._buffer = [];
      if (error) this.emit("error", error);
      this.emit("close");
      return this;
    }
    getBufferedLength() { return this._buffer.reduce((total, chunk) => total + (chunk && chunk.length ? chunk.length : 0), 0); }
    getBufferedValue() { return this._buffer.length ? this._buffer.join("") : ""; }
  }

  class Readable extends PassThrough {
    constructor(options) {
      super(options);
      this._read = function () {};
    }
    push(chunk) {
      if (chunk === null || chunk === undefined) { this._ended = true; this._flush(); return false; }
      this._buffer.push(chunk);
      this._flush();
      return true;
    }
  }

  class Writable extends Stream {
    constructor(options) { super(); this._options = options || {}; }
    write(chunk) { return true; }
    end() { this.emit("finish"); return this; }
    destroy(error) { if (error) this.emit("error", error); this.emit("close"); return this; }
  }

  function streamPipeline(...args) {
    let callback = null;
    if (args.length && typeof args[args.length - 1] === "function") callback = args.pop();
    const streams = args;
    let done = false;
    const finish = (error) => {
      if (done) return;
      done = true;
      if (callback) callback(error || null);
    };
    if (!streams.length) { finish(new Error("pipeline requires streams")); return; }
    for (let i = 0; i < streams.length; i++) {
      if (streams[i] && typeof streams[i].on === "function") streams[i].on("error", finish);
      if (i + 1 < streams.length && streams[i] && typeof streams[i].pipe === "function") streams[i].pipe(streams[i + 1]);
    }
    const last = streams[streams.length - 1];
    if (last && typeof last.on === "function") {
      last.on("finish", () => finish());
      last.on("end", () => finish());
      if (last._ended) queueMicrotask(() => finish());
    } else {
      finish();
    }
    return last;
  }

  function utilPromisify(fn) {
    if (typeof fn !== "function") throw new TypeError("The original argument must be of type function");
    if (fn.__promisifyCustom) return fn.__promisifyCustom;
    return function (...args) {
      const self = this;
      return new Promise((resolve, reject) => {
        fn.call(self, ...args, (error, ...values) => {
          if (error) reject(error);
          else resolve(values.length > 1 ? values : values[0]);
        });
      });
    };
  }
  function utilInherits(ctor, superCtor) {
    ctor.super_ = superCtor;
    ctor.prototype = Object.create(superCtor.prototype, {
      constructor: { value: ctor, enumerable: false, writable: true, configurable: true },
    });
  }
  function utilFormat(...args) {
    return args.map((value) => (typeof value === "string" ? value : (() => { try { return JSON.stringify(value); } catch (ignored) { return String(value); } })())).join(" ");
  }
  const utilModule = {
    promisify: utilPromisify,
    inherits: utilInherits,
    format: utilFormat,
    inspect: (value) => { try { return JSON.stringify(value, null, 2); } catch (ignored) { return String(value); } },
    deprecate: (fn) => fn,
    types: { isDate: (v) => v instanceof Date, isRegExp: (v) => v instanceof RegExp },
    TextEncoder, TextDecoder,
    __esModule: true,
  };
  utilModule.promisify.custom = Symbol.for("nodejs.util.promisify.custom");
  utilModule.default = utilModule;

  const streamModule = {
    Stream,
    Readable,
    Writable,
    Duplex: PassThrough,
    Transform: PassThrough,
    PassThrough,
    pipeline: streamPipeline,
    finished: (stream, callback) => { if (callback) { stream.on("finish", () => callback()); stream.on("end", () => callback()); stream.on("error", (error) => callback(error)); } return () => {}; },
    __esModule: true,
  };
  streamModule.default = streamModule;

  EventEmitter.EventEmitter = EventEmitter;
  EventEmitter.once = (emitter, name) => new Promise((resolve) => emitter.once(name, (...args) => resolve(args)));
  EventEmitter.default = EventEmitter;
  EventEmitter.__esModule = true;
  const eventsModule = EventEmitter;

  function pathJoin(...parts) {
    let out = "";
    for (const part of parts) {
      if (part === undefined || part === null || part === "") continue;
      const text = String(part);
      if (!out) out = text;
      else if (treatedAbsolutePath(text)) out = text;
      else out = out.replace(/[\\/]+$/, "") + "\\" + text.replace(/^[\\/]+/, "");
    }
    return out;
  }
  function treatedAbsolutePath(value) {
    return /^([a-zA-Z]:[\\/]|[\\/])/.test(String(value));
  }
  function pathDirname(value) {
    const text = String(value);
    const idx = Math.max(text.lastIndexOf("/"), text.lastIndexOf("\\"));
    if (idx < 0) return ".";
    if (idx === 0) return text[0];
    return text.slice(0, idx);
  }
  function pathBasename(value, suffix) {
    let text = String(value).replace(/[\\/]+$/, "");
    const idx = Math.max(text.lastIndexOf("/"), text.lastIndexOf("\\"));
    if (idx >= 0) text = text.slice(idx + 1);
    if (suffix && text.endsWith(String(suffix))) text = text.slice(0, text.length - String(suffix).length);
    return text;
  }
  function pathExtname(value) {
    const base = pathBasename(value);
    const idx = base.lastIndexOf(".");
    return idx <= 0 ? "" : base.slice(idx);
  }
  function pathNormalize(value) {
    const text = String(value).replace(/\//g, "\\");
    const absolute = treatedAbsolutePath(text);
    const prefix = /^[a-zA-Z]:/.test(text) ? text.slice(0, 2) : "";
    const rest = prefix ? text.slice(2) : text;
    const parts = rest.split("\\");
    const out = [];
    for (const part of parts) {
      if (!part || part === ".") continue;
      if (part === "..") {
        if (out.length && out[out.length - 1] !== "..") out.pop();
        else if (!absolute) out.push("..");
      } else out.push(part);
    }
    let result = prefix + (absolute ? "\\" : "") + out.join("\\");
    if (!result) result = ".";
    return result;
  }
  function pathResolve(...parts) {
    let resolved = process.cwd ? String(process.cwd()) : ".";
    for (let i = parts.length - 1; i >= 0; i--) {
      if (parts[i] === undefined || parts[i] === null || parts[i] === "") continue;
      const text = String(parts[i]);
      resolved = treatedAbsolutePath(text) ? text : pathJoin(resolved, text);
      if (treatedAbsolutePath(text)) break;
    }
    return pathNormalize(resolved);
  }
  const pathModule = {
    sep: "\\",
    delimiter: ";",
    join: pathJoin,
    resolve: pathResolve,
    dirname: pathDirname,
    basename: pathBasename,
    extname: pathExtname,
    normalize: pathNormalize,
    isAbsolute: treatedAbsolutePath,
    relative: (from, to) => to,
    parse: (value) => { const base = pathBasename(value); const ext = pathExtname(value); return { root: "", dir: pathDirname(value), base, ext, name: ext ? base.slice(0, base.length - ext.length) : base }; },
    __esModule: true,
  };
)TCEXT"
        R"TCEXT(  pathModule.posix = Object.assign({}, pathModule, { sep: "/", delimiter: ":", join: (...parts) => pathJoin(...parts).replace(/\\/g, "/"), dirname: (v) => pathDirname(String(v).replace(/\\/g, "/")) });
  pathModule.win32 = pathModule;
  pathModule.default = pathModule;

  const osModule = {
    EOL: "\r\n",
    type: () => "Windows_NT",
    release: () => "10.0",
    version: () => "Windows 10",
    platform: () => "win32",
    arch: () => "x64",
    homedir: () => config.environment.supportPath || ".",
    tmpdir: () => config.environment.supportPath || ".",
    cpus: () => [],
    totalmem: () => 0,
    freemem: () => 0,
    constants: { signals: {}, errno: {} },
    __esModule: true,
  };
  osModule.default = osModule;

  const fsModule = {
    readFileSync(pathValue, options) {
      const text = native.readFile ? native.readFile(String(pathValue)) : null;
      if (text === null || text === undefined) {
        const error = new Error("ENOENT: no such file or directory, open '" + String(pathValue) + "'");
        error.code = "ENOENT";
        throw error;
      }
      let encoding = undefined;
      if (typeof options === "string") encoding = options;
      else if (options && typeof options === "object" && options.encoding) encoding = options.encoding;
      if (encoding === undefined || encoding === null) return Buffer.from(text, "utf8");
      if (normalizeEncoding(encoding) === "buffer") return Buffer.from(text, "utf8");
      return text;
    },
    existsSync(pathValue) {
      return native.fileExists ? Boolean(native.fileExists(String(pathValue))) : false;
    },
    unlinkSync() { throw new Error("fs.unlinkSync is not supported in Tinycast extensions."); },
    writeFileSync() { throw new Error("fs.writeFileSync is not supported in Tinycast extensions."); },
    statSync(pathValue) {
      if (native.fileExists && native.fileExists(String(pathValue))) {
        return { isFile: () => true, isDirectory: () => false, isSymbolicLink: () => false, size: 0, mtimeMs: 0 };
      }
      throw new Error("ENOENT: no such file or directory, stat '" + String(pathValue) + "'");
    },
    __esModule: true,
  };
  fsModule.promises = {
    readFile: async (pathValue, options) => fsModule.readFileSync(pathValue, options),
    access: async () => { throw new Error("EACCES: fs.promises.access is not supported in Tinycast extensions."); },
  };
  fsModule.default = fsModule;

  // ---- child_process stubs (native app launching is not supported) ----

  function unsupportedChildProcess() {
    return new Error("child_process is not supported in Tinycast extensions.");
  }
  function childProcessExecFile(command, args, options, callback) {
    if (typeof args === "function") { callback = args; args = []; options = {}; }
    else if (typeof options === "function") { callback = options; options = {}; }
    const error = unsupportedChildProcess();
    if (typeof callback === "function") queueMicrotask(() => callback(error));
    const emitter = new EventEmitter();
    emitter.pid = undefined;
    emitter.stdin = null;
    emitter.stdout = new EventEmitter();
    emitter.stderr = new EventEmitter();
    emitter.kill = () => {};
    queueMicrotask(() => emitter.emit("error", error));
    return emitter;
  }
  const childProcessModule = {
    execFile: childProcessExecFile,
    exec: (command, options, callback) => childProcessExecFile(command, [], options, callback),
    spawn: (command, args, options) => childProcessExecFile(command, args, options, null),
    spawnSync: () => { throw unsupportedChildProcess(); },
    execSync: () => { throw unsupportedChildProcess(); },
    execFileSync: () => { throw unsupportedChildProcess(); },
    __esModule: true,
  };
  childProcessModule.default = childProcessModule;

  const zlibModule = {
    Z_SYNC_FLUSH: 2,
    Z_FINISH: 4,
    createGunzip: (options) => new PassThrough(options),
    createInflate: (options) => new PassThrough(options),
    createInflateRaw: (options) => new PassThrough(options),
    createBrotliDecompress: (options) => new PassThrough(options),
    gzipSync: (buffer) => Buffer.from(buffer),
    __esModule: true,
  };
  zlibModule.default = zlibModule;

  function assertOk(value, message) {
    if (!value) throw new Error(message === undefined ? "Assertion failed" : String(message));
  }
  assertOk.ok = assertOk;
  assertOk.equal = (a, b, message) => assertOk(a == b, message);
  assertOk.strictEqual = (a, b, message) => assertOk(a === b, message);
  assertOk.deepStrictEqual = (a, b, message) => assertOk(JSON.stringify(a) === JSON.stringify(b), message);
  assertOk.throws = (fn) => { let threw = false; try { fn(); } catch (ignored) { threw = true; } assertOk(threw, "Expected function to throw"); };
  assertOk.__esModule = true;
  assertOk.default = assertOk;

  const bufferModule = {
    Buffer,
    constants: { MAX_LENGTH: 0x7fffffff, MAX_STRING_LENGTH: 0x1fffffff },
    __esModule: true,
  };
  bufferModule.default = bufferModule;

  const timersModule = {
    setTimeout, clearTimeout, setInterval, clearInterval,
    setImmediate: (fn, ...args) => setTimeout(fn, 0, ...args),
    clearImmediate: (id) => clearTimeout(id),
    __esModule: true,
  };
  timersModule.default = timersModule;

  const stringDecoderModule = {
    StringDecoder: class StringDecoder {
      constructor(encoding) { this.encoding = normalizeEncoding(encoding); }
      write(buffer) { return buffer instanceof Uint8Array ? buffer.toString(this.encoding) : String(buffer); }
      end(buffer) { return buffer === undefined ? "" : this.write(buffer); }
    },
    __esModule: true,
  };
  stringDecoderModule.default = stringDecoderModule;

  const punycodeModule = {
    toASCII: (value) => String(value),
    toUnicode: (value) => String(value),
    encode: (value) => String(value),
    decode: (value) => String(value),
    ucs2: { encode: (value) => encodeStringBytes(String(value), "utf16le"), decode: (bytes) => decodeBytesToString(bytes, "utf16le") },
    __esModule: true,
  };
  punycodeModule.default = punycodeModule;

  // ---- node:http / node:https / node:url ----

  const urlModule = {
    URL,
    URLSearchParams,
    parse(input, parseQueryString) {
      const text = String(input);
      try {
        const u = new URL(text);
        const auth = u.username ? (u.username + (u.password ? ":" + u.password : "")) : null;
        let query = null;
        if (u.search) {
          if (parseQueryString) {
            query = {};
            const params = new URLSearchParams(u.search);
            for (const pair of params._pairs) query[pair[0]] = pair[1];
          } else query = u.search.slice(1);
        }
        return {
          protocol: u.protocol,
          slashes: u._hasAuthority,
          auth,
          host: u.host || null,
          port: u.port || null,
          hostname: u.hostname || null,
          hash: u.hash || null,
          search: u.search || null,
          query,
          pathname: u.pathname || null,
          path: (u.pathname || "/") + (u.search || ""),
          href: u.href,
        };
      } catch (ignored) {
        return { protocol: null, slashes: null, auth: null, host: null, port: null, hostname: null, hash: null, search: null, query: null, pathname: text, path: text, href: text };
      }
    },
    resolve(base, relative) {
      try { return new URL(String(relative), String(base)).href; } catch (ignored) { return String(relative); }
    },
    format(obj) {
      if (typeof obj === "string") return obj;
      if (obj && obj.href) return obj.href;
      if (!obj || !obj.protocol) return String(obj && obj.path || "");
      return String(obj.protocol) + "//" + (obj.host || obj.hostname || "") + (obj.path || obj.pathname || "/");
    },
    __esModule: true,
  };
  urlModule.default = urlModule;

  class IncomingMessage extends Readable {
    constructor() {
      super();
      this.statusCode = 0;
      this.statusMessage = "";
      this.headers = {};
)TCEXT"
        R"TCEXT(      this.rawHeaders = [];
      this.httpVersion = "1.1";
      this.complete = false;
    }
    setEncoding(encoding) { this._encoding = normalizeEncoding(encoding); return this; }
    setTimeout() { return this; }
    destroy(error) { super.destroy(error); return this; }
  }

  class ClientRequest extends EventEmitter {
    constructor(method, urlString, headers, callback) {
      super();
      this.method = method || "GET";
      this._url = urlString;
      this._headers = plainRequestHeaders(headers);
      this._chunks = [];
      this._aborted = false;
      this._ended = false;
      this._timeout = 0;
      this._socket = new EventEmitter();
      if (typeof callback === "function") this.once("response", callback);
    }
    setHeader(name, value) { this._headers[String(name)] = String(value); return this; }
    getHeader(name) {
      const wanted = String(name).toLowerCase();
      for (const key of Object.keys(this._headers)) if (key.toLowerCase() === wanted) return this._headers[key];
      return undefined;
    }
    removeHeader(name) {
      const wanted = String(name).toLowerCase();
      for (const key of Object.keys(this._headers)) if (key.toLowerCase() === wanted) delete this._headers[key];
    }
    write(chunk) {
      if (chunk === undefined || chunk === null) return true;
      if (typeof chunk === "string") this._chunks.push(chunk);
      else if (chunk instanceof Uint8Array) this._chunks.push(decodeBytesToString(chunk, "utf8"));
      else this._chunks.push(String(chunk));
      return true;
    }
    end(chunk, encoding, callback) {
      if (typeof chunk === "function") { callback = chunk; chunk = undefined; }
      if (typeof encoding === "function") callback = encoding;
      if (chunk !== undefined && chunk !== null) this.write(chunk);
      if (this._ended) return this;
      this._ended = true;
      if (typeof callback === "function") this.once("finish", callback);
      this.emit("finish");
      this._start();
      return this;
    }
    setTimeout(timeout, callback) {
      this._timeout = Number(timeout) || 0;
      if (typeof callback === "function") this.once("timeout", callback);
      return this;
    }
    abort() {
      if (this._aborted) return;
      this._aborted = true;
      this.emit("abort");
      this.emit("close");
    }
    destroy(error) {
      this._aborted = true;
      if (error) this.emit("error", error);
      this.emit("close");
      return this;
    }
    _start() {
      const self = this;
      Promise.resolve().then(() => {
        if (self._aborted) return;
        const body = self._chunks.join("");
        const init = { method: self.method, headers: self._headers };
        if (body) init.body = body;
        if (self._timeout > 0) init.timeout = self._timeout;
        return fetch(self._url, init);
      }).then((response) => {
        if (self._aborted) return;
        const res = new IncomingMessage();
        res.statusCode = response.status;
        res.statusMessage = response.statusText || "";
        const headers = {};
        for (const pair of response.headers._pairs) {
          if (headers[pair[0]] !== undefined) headers[pair[0]] += ", " + pair[1];
          else headers[pair[0]] = pair[1];
        }
        res.headers = headers;
        res.rawHeaders = [];
        self.emit("response", res);
        return response.text().then((text) => {
          if (self._aborted) return;
          res.push(text);
          res.push(null);
          res.complete = true;
        });
      }).catch((error) => {
        if (!self._aborted) self.emit("error", error);
      });
    }
  }

  function plainRequestHeaders(headers) {
    const out = {};
    if (!headers) return out;
    if (headers instanceof Headers) {
      for (const pair of headers._pairs) {
        const lower = pair[0].toLowerCase();
        if (lower === "accept-encoding" || lower === "content-length") continue;
        out[pair[0]] = pair[1];
      }
      return out;
    }
    for (const key of Object.keys(headers)) {
      const lower = key.toLowerCase();
      if (lower === "accept-encoding" || lower === "content-length") continue;
      const value = headers[key];
      if (value === undefined || value === null) continue;
      out[key] = Array.isArray(value) ? value.join(", ") : String(value);
    }
    return out;
  }

  function requestUrlFromOptions(options) {
    if (typeof options === "string" || options instanceof URL) return String(options);
    if (options.href) return String(options.href);
    const protocol = options.protocol || "https:";
    const host = options.host || (options.hostname ? options.hostname + (options.port ? ":" + options.port : "") : "");
    const path = options.path || ((options.pathname || "/") + (options.search || ""));
    return protocol + "//" + host + path;
  }

  function httpRequest(options, callback) {
    if (typeof options === "string" || options instanceof URL) {
      return new ClientRequest("GET", String(options), {}, typeof callback === "function" ? callback : undefined);
    }
    const opts = options || {};
    return new ClientRequest(opts.method || "GET", requestUrlFromOptions(opts), opts.headers || {}, typeof callback === "function" ? callback : undefined);
  }
  function httpGet(options, callback) {
    const req = httpRequest(options, callback);
    req.end();
    return req;
  }
  function makeHttpModule(name) {
    const mod = {
      request: httpRequest,
      get: httpGet,
      Agent: class Agent {},
      globalAgent: {},
      IncomingMessage,
      ClientRequest,
      METHODS: ["GET", "POST", "PUT", "DELETE", "PATCH", "HEAD", "OPTIONS"],
      STATUS_CODES: {},
      __esModule: true,
    };
    mod.default = mod;
    return mod;
  }
  const httpModule = makeHttpModule("http");
  const httpsModule = makeHttpModule("https");

  function structuredClone(value) {
    if (value === null || typeof value !== "object") return value;
    if (value instanceof Date) return new Date(value.getTime());
    if (value instanceof RegExp) return new RegExp(value.source, value.flags);
    if (value instanceof Map) { const out = new Map(); for (const pair of value) out.set(structuredClone(pair[0]), structuredClone(pair[1])); return out; }
    if (value instanceof Set) { const out = new Set(); for (const item of value) out.add(structuredClone(item)); return out; }
    if (value instanceof ArrayBuffer) return value.slice(0);
    if (ArrayBuffer.isView(value)) return new value.constructor(value);
    if (Array.isArray(value)) return value.map((item) => structuredClone(item));
    const out = {};
    for (const key of Object.keys(value)) out[key] = structuredClone(value[key]);
    return out;
  }
  globalThis.structuredClone = structuredClone;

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

)TCEXT"
        R"TCEXT(  Action.OpenInBrowser = function OpenInBrowser(props) {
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

  Action.Push = function Push(props) {
    const action = () => {
      const target = props.target;
      if (target && typeof target === "object" && target.__el) pushScreen(target);
      else if (typeof target === "function") pushScreen(createElement(target, props.props || {}));
    };
    return createElement(Action, {
      title: props.title === undefined ? "Open" : props.title,
      icon: props.icon,
      shortcut: props.shortcut,
      style: props.style,
      autoFocus: props.autoFocus,
      onAction: action,
    });
  };

  function unsupportedAction(defaultTitle, message) {
    return function UnsupportedAction(props) {
      const action = async () => {
        await showToast(Toast.Style.Failure, message);
      };
      return createElement(Action, {
        title: props.title === undefined ? defaultTitle : props.title,
        icon: props.icon,
        shortcut: props.shortcut,
        style: props.style,
        autoFocus: props.autoFocus,
        onAction: action,
      });
    };
  }
  Action.ShowInFinder = unsupportedAction("Show in Finder", "Show in Finder is not available in Tinycast extensions.");
  Action.ToggleQuickLook = unsupportedAction("Quick Look", "Quick Look is not available in Tinycast extensions.");
  Action.OpenWith = unsupportedAction("Open With...", "Open With is not available in Tinycast extensions.");

  ActionPanel.Item = Action;

  function emitToast(options) {
    const opts = options || {};
    native.emit(JSON.stringify({
      type: "toast",
      style: opts.style === undefined ? ToastStyle.Success : String(opts.style),
      title: opts.title === undefined ? "" : String(opts.title),
      message: opts.message === undefined ? "" : String(opts.message),
    }));
  }

  class Toast {
    constructor(options) {
      const opts = options && typeof options === "object" ? options : {};
      this.style = opts.style === undefined ? ToastStyle.Success : opts.style;
      this.title = opts.title === undefined ? "" : opts.title;
      this.message = opts.message === undefined ? "" : opts.message;
      this.primaryAction = opts.primaryAction;
      this.secondaryAction = opts.secondaryAction;
    }
    async show() {
      emitToast({ style: this.style, title: this.title, message: this.message });
      return this;
    }
    async hide() { return this; }
  }
  Toast.Style = ToastStyle;

  function showToast(optionsOrStyle, title, message) {
    const options = optionsOrStyle && typeof optionsOrStyle === "object"
      ? optionsOrStyle
      : { style: optionsOrStyle, title, message };
    const toast = new Toast(options);
    emitToast(toast);
    return Promise.resolve(toast);
  }

  function showHUD(title, options) {
    emitToast({ style: ToastStyle.Success, title: String(title === undefined ? "" : title), message: "" });
    return Promise.resolve();
  }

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
  const PopToRootType = { Default: "default", Immediate: "immediate", Suspended: "suspended" };
  const Image = {
    Mask: { RoundedRectangle: "roundedRectangle", Circle: "circle", Ellipse: "ellipse", RoundedRectangleTop: "roundedRectangleTop", RoundedRectangleBottom: "roundedRectangleBottom" },
  };
  const commonShortcuts = new Proxy({}, {
    get(target, key) {
      if (typeof key !== "string") return undefined;
      if (!target[key]) {
        target[key] = { macOS: { modifiers: ["cmd"], key: "o" }, Windows: { modifiers: ["ctrl"], key: "o" } };
      }
      return target[key];
    },
  });
  const Keyboard = {
    Shortcut: { Common: commonShortcuts },
    Key: new Proxy({}, { get: (_target, key) => (typeof key === "string" ? key : undefined) }),
  };

  const OAuth = {
    RedirectMethod: { Web: "web", AppScheme: "appScheme", Device: "device" },
    PKCEClient: class PKCEClient {
      constructor(options) {
        this.options = options || {};
        this._key = "__oauth_" + String(this.options.providerName || "token");
      }
      async getTokens() {
        let raw;
        try { raw = await LocalStorage.getItem(this._key); } catch (ignored) { raw = undefined; }
        if (typeof raw !== "string") return undefined;
        try {
          const tokens = JSON.parse(raw);
          if (!tokens || typeof tokens !== "object") return undefined;
          const obtainedAt = typeof tokens.obtainedAt === "number" ? tokens.obtainedAt : 0;
          const expiresIn = typeof tokens.expiresIn === "number" ? tokens.expiresIn : typeof tokens.expires_in === "number" ? tokens.expires_in : 0;
          tokens.isExpired = () => expiresIn > 0 && obtainedAt + expiresIn * 1000 <= Date.now();
          return tokens;
        } catch (ignored) {
          return undefined;
        }
      }
      async setTokens(tokens) {
        const record = Object.assign({}, tokens || {}, { obtainedAt: Date.now() });
        await LocalStorage.setItem(this._key, JSON.stringify(record));
      }
      async authorizationRequest() {
        throw new Error("OAuth sign-in is not supported in Tinycast extensions yet.");
      }
      async authorize() {
        throw new Error("OAuth sign-in is not supported in Tinycast extensions yet.");
      }
    },
  };

  let cacheStore = null;
  function loadCacheStore() {
    if (cacheStore) return cacheStore;
    try {
      const raw = native.cacheLoad ? native.cacheLoad() : "";
      const parsed = raw ? JSON.parse(raw) : {};
      cacheStore = parsed && typeof parsed === "object" && !Array.isArray(parsed) ? parsed : {};
    } catch (ignored) {
      cacheStore = {};
    }
    return cacheStore;
  }
  function saveCacheStore() {
    try { if (native.cacheSave) native.cacheSave(JSON.stringify(cacheStore || {})); } catch (ignored) {}
  }
  class Cache {
    constructor(options) {
      const opts = options && typeof options === "object" ? options : {};
)TCEXT"
        R"TCEXT(      this._namespace = opts.namespace === undefined ? "__default" : String(opts.namespace);
      this._capacity = Number(opts.capacity) > 0 ? Math.floor(Number(opts.capacity)) : 0;
      this._maxAge = Number(opts.maxAge) > 0 ? Number(opts.maxAge) : 0;
      this._listeners = new Set();
      this.get = this.get.bind(this);
      this.set = this.set.bind(this);
      this.remove = this.remove.bind(this);
      this.clear = this.clear.bind(this);
      this.subscribe = this.subscribe.bind(this);
    }
    _bucket(create) {
      const store = loadCacheStore();
      let bucket = store[this._namespace];
      if ((!bucket || typeof bucket !== "object") && create) bucket = store[this._namespace] = {};
      return bucket && typeof bucket === "object" ? bucket : {};
    }
    _notify() {
      for (const listener of Array.from(this._listeners)) {
        try { listener(); } catch (error) { fail(error); }
      }
    }
    _prune(bucket) {
      const now = Date.now();
      for (const key of Object.keys(bucket)) {
        const entry = bucket[key];
        if (!entry || typeof entry !== "object") { delete bucket[key]; continue; }
        if (typeof entry.expiresAt === "number" && entry.expiresAt <= now) delete bucket[key];
      }
      const keys = Object.keys(bucket);
      while (this._capacity > 0 && keys.length > this._capacity) delete bucket[keys.shift()];
    }
    get(key) {
      const bucket = this._bucket(false);
      const k = String(key);
      const entry = bucket[k];
      if (!entry || typeof entry !== "object") return undefined;
      if (typeof entry.expiresAt === "number" && entry.expiresAt <= Date.now()) {
        delete bucket[k];
        saveCacheStore();
        return undefined;
      }
      return entry.value;
    }
    set(key, value) {
      const bucket = this._bucket(true);
      const k = String(key);
      const entry = { value: String(value) };
      if (this._maxAge > 0) entry.expiresAt = Date.now() + this._maxAge * 1000;
      delete bucket[k];
      bucket[k] = entry;
      this._prune(bucket);
      saveCacheStore();
      this._notify();
    }
    remove(key) {
      const bucket = this._bucket(false);
      const k = String(key);
      if (Object.prototype.hasOwnProperty.call(bucket, k)) {
        delete bucket[k];
        saveCacheStore();
        this._notify();
      }
    }
    clear() {
      const store = loadCacheStore();
      delete store[this._namespace];
      saveCacheStore();
      this._notify();
    }
    subscribe(listener) {
      if (typeof listener !== "function") return () => {};
      this._listeners.add(listener);
      return () => { this._listeners.delete(listener); };
    }
  }

  const AI = {
    Model: new Proxy({}, { get: (_target, key) => (typeof key === "string" ? key : undefined) }),
    ask: () => Promise.reject(new Error("AI is not available in Tinycast extensions.")),
  };

  function confirmAlert(options) {
    // No modal confirm primitive in the extension protocol yet; refuse destructive actions safely.
    return Promise.resolve(false);
  }
  const Alert = { Style: { Primary: "primary", Destructive: "destructive" } };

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
    Cache,
    getPreferenceValues,
    environment,
    fetch,
    Headers,
    AbortSignal,
    showToast,
    showHUD,
    closeMainWindow,
    open,
    openCommand: () => Promise.resolve(),
    Icon,
    Color,
    Image,
    Keyboard,
    LaunchType,
    PopToRootType,
    OAuth,
    AI,
    Alert,
    confirmAlert,
    getApplications: () => Promise.resolve([]),
    getDefaultApplication: () => Promise.reject(new Error("getDefaultApplication is not supported in Tinycast extensions.")),
    ActionPanelItem: Action,
    ActionPanelSection: ActionPanel.Section,
    CopyToClipboardAction: Action.CopyToClipboard,
    OpenInBrowserAction: Action.OpenInBrowser,
    PasteAction: Action.Paste,
    ToastStyle,
    popToRoot,
    clearSearchBar: () => Promise.resolve(),
    __esModule: true,
  };
  raycastApi.default = raycastApi;

  const reactModule = {
    createElement,
    useState,
    useEffect,
    useLayoutEffect,
    useMemo,
    useCallback,
    useRef,
    useReducer,
    useId,
    useContext,
    createContext,
    useSyncExternalStore,
    useDebugValue,
    Fragment,
    Component,
    PureComponent,
    createRef,
    forwardRef,
    memo,
    isValidElement,
    cloneElement,
    Children,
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

  const nodeModules = {
    crypto: cryptoModule,
    "node:crypto": cryptoModule,
    fs: fsModule,
    "node:fs": fsModule,
    path: pathModule,
    "node:path": pathModule,
    os: osModule,
    "node:os": osModule,
    util: utilModule,
    "node:util": utilModule,
    stream: streamModule,
    "node:stream": streamModule,
    events: eventsModule,
    "node:events": eventsModule,
    buffer: bufferModule,
    "node:buffer": bufferModule,
    child_process: childProcessModule,
    "node:child_process": childProcessModule,
    http: httpModule,
    "node:http": httpModule,
    https: httpsModule,
    "node:https": httpsModule,
    url: urlModule,
    "node:url": urlModule,
    zlib: zlibModule,
    "node:zlib": zlibModule,
    assert: assertOk,
    "node:assert": assertOk,
    timers: timersModule,
    "node:timers": timersModule,
    string_decoder: stringDecoderModule,
    "node:string_decoder": stringDecoderModule,
    punycode: punycodeModule,
    "node:punycode": punycodeModule,
  };
  for (const key of Object.keys(nodeModules)) modules[key] = nodeModules[key];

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
  globalThis.require = loadModule;
  globalThis.process = {
    env: {},
    platform: "win32",
    version: "v20.0.0",
    versions: { node: "20.0.0" },
    argv: ["tinycast-ext", "index.js"],
    cwd: () => config.environment.supportPath || ".",
    nextTick: (fn, ...args) => { queueMicrotask(() => { try { fn(...args); } catch (error) { fail(error); } }); },
  };

  globalThis.__nanocast = {
    start(configJson, code, filename, dirname) {
      try {
        config = JSON.parse(configJson);
        config.environment = config.environment || {};
        config.preferences = config.preferences || {};
        config.launchProps = config.launchProps || { launchType: "userInitiated", arguments: {} };
        for (const key of Object.keys(config.environment)) environment[key] = config.environment[key];
        environment.launchType = config.launchProps.launchType || environment.launchType || "userInitiated";
        environment.canAccess = () => false;
        loadStorage();
        const exports = evaluateCommonJS(code, filename, dirname);
        const entry = exports && exports.default !== undefined ? exports.default : exports;
        if (config.mode === "no-view") {
          if (typeof entry !== "function") throw new Error("A no-view command must default-export a function.");
          let result;
          try { result = entry(config.launchProps); }
)TCEXT"
        R"TCEXT(          catch (error) { fail(error); return "ok"; }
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
