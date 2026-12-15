const React = require("react");
const { Fragment } = require("react/jsx-runtime");
const rt = require("react/jsx-runtime");
const { List, Cache } = require("@raycast/api");
const {
  useState,
  useEffect,
  useMemo,
  useCallback,
  useReducer,
  useId,
  createContext,
  useContext,
  useSyncExternalStore,
  forwardRef,
  memo,
  Component,
  Children,
  createRef,
  cloneElement,
  isValidElement,
} = React;
const { jsx, jsxs } = rt;

const Ctx = createContext("default");

function Reader() {
  return jsx(List.Item, { title: "ctx:" + useContext(Ctx) });
}

class Boundary extends Component {
  constructor(props) {
    super(props);
    this.state = { error: null };
  }
  static getDerivedStateFromError(error) {
    return { error: String(error.message || error) };
  }
  componentDidCatch() {
    this.caught = true;
  }
  render() {
    if (this.state.error) return jsx(List.Item, { title: "boundary:" + this.state.error });
    return this.props.children;
  }
}

function Bomb() {
  throw new Error("boom");
}

const Forwarded = forwardRef((props, ref) =>
  jsx(List.Item, { title: "fwd:" + props.label + ":" + (ref && ref.current) }),
);

const Memoed = memo(function Memoed(props) {
  return jsx(List.Item, { title: "memo:" + props.value });
});

class ClassCounter extends Component {
  constructor(props) {
    super(props);
    this.state = { count: 0 };
  }
  componentDidMount() {
    this.setState({ count: 1 });
  }
  render() {
    return jsx(List.Item, { title: "class:" + this.state.count + ":" + this.props.label });
  }
}

const externalStore = {
  value: "s0",
  listeners: new Set(),
  set(value) {
    this.value = value;
    for (const listener of this.listeners) listener();
  },
};
const subscribe = (listener) => {
  externalStore.listeners.add(listener);
  return () => externalStore.listeners.delete(listener);
};
const getSnapshot = () => externalStore.value;

function App() {
  const [effects, setEffects] = useState(0);
  const [reduced, dispatch] = useReducer((state, action) => state + action, 0);
  const id = useId();
  const store = useSyncExternalStore(subscribe, getSnapshot);
  const cache = useMemo(() => new Cache(), []);
  const cached = useSyncExternalStore(cache.subscribe, () => cache.get("k"));
  const callback = useCallback(() => "cb", []);
  const memoValue = useMemo(() => 42, []);
  const ref = createRef();
  ref.current = "r1";
  useEffect(() => {
    setEffects((count) => count + 1);
    dispatch(2);
    externalStore.set("s1");
    cache.set("k", "cached");
  }, [setEffects]);
  return jsx(List, {
    children: jsxs(Fragment, {
      children: [
      jsx(List.Item, { title: "id:" + id }),
      jsx(List.Item, { title: "hook:" + effects }),
      jsx(List.Item, { title: "reducer:" + reduced }),
      jsx(List.Item, { title: "sync:" + store + ":" + cached }),
      jsx(List.Item, { title: "memocb:" + memoValue + ":" + callback() }),
      jsx(Reader, {}),
      jsx(Ctx.Provider, { value: "provided", children: jsx(Reader, {}) }),
      jsx(Forwarded, { label: "x", ref }),
      jsx(Memoed, { value: 7 }),
      jsx(ClassCounter, { label: "c" }),
      jsx(Boundary, { children: jsx(Bomb, {}) }),
      jsx(List.Item, {
        title:
          "children:" +
          Children.count([null, jsx(List.Item, { title: "x" }), [jsx(List.Item, { title: "y" })]]) +
          ":" +
          isValidElement(jsx(List.Item, {})) +
          ":" +
          cloneElement(jsx(List.Item, { title: "a" }), { title: "b" }).props.title,
      }),
      ],
    }),
  });
}

module.exports.default = App;
