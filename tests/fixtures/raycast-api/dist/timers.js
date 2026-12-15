const React = require("react");
const { List } = require("@raycast/api");
const { useState, useEffect } = React;

module.exports.default = function TimersCommand() {
  const [ticks, setTicks] = useState(0);
  const [log, setLog] = useState("");
  useEffect(() => {
    const cancelled = setTimeout(() => setLog((value) => value + " cancelled"), 10);
    clearTimeout(cancelled);
    setTimeout(() => setLog((value) => value + " timeout"), 20);
    const interval = setInterval(() => setTicks((value) => value + 1), 40);
    return () => clearInterval(interval);
  }, []);
  return React.createElement(
    List,
    null,
    React.createElement(List.Item, { title: "ticks:" + ticks }),
    React.createElement(List.Item, { title: "log:" + log })
  );
};
