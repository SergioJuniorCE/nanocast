const React = require("react");
const { List, getPreferenceValues, LocalStorage } = require("@raycast/api");
const { useState, useEffect } = React;

module.exports.default = function PreferencesCommand() {
  const preferences = getPreferenceValues();
  const [counter, setCounter] = useState("loading");
  useEffect(() => {
    (async () => {
      const stored = await LocalStorage.getItem("counter");
      const next = (Number(stored) || 0) + 1;
      await LocalStorage.setItem("counter", next);
      setCounter(String(next));
    })();
  }, []);
  return React.createElement(
    List,
    null,
    React.createElement(List.Item, { title: "saved:" + preferences.saved }),
    React.createElement(List.Item, { title: "enabled:" + preferences.enabled }),
    React.createElement(List.Item, { title: "mode:" + preferences.mode }),
    React.createElement(List.Item, { title: "counter:" + counter })
  );
};
