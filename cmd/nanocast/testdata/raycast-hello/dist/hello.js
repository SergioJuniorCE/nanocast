const React = require("react");
const { List, ActionPanel, Action, getPreferenceValues, environment, LocalStorage } = require("@raycast/api");
const { useState, useMemo, useEffect } = React;

module.exports.default = function HelloCommand() {
  const preferences = getPreferenceValues();
  const [count, setCount] = useState(0);
  const heading = useMemo(() => String(preferences.greeting) + (preferences.loud ? "!" : ""), []);
  useEffect(() => {
    LocalStorage.setItem("firstRun", "yes");
  }, []);
  return React.createElement(
    List,
    { searchBarPlaceholder: "Search fixture" },
    React.createElement(
      List.Section,
      { title: "Greetings" },
      React.createElement(List.Item, {
        title: heading + " " + count,
        subtitle: environment.commandName + "@" + environment.extensionName,
        icon: "H",
        accessories: [{ text: String(count) }],
        actions: React.createElement(
          ActionPanel,
          null,
          React.createElement(Action.CopyToClipboard, {
            title: "Copy Greeting",
            content: heading,
          }),
          React.createElement(Action, {
            title: "Increment",
            onAction: () => setCount((value) => value + 1),
          })
        ),
      }),
      React.createElement(List.Item, {
        title: "Second item",
        subtitle: "Subtitle",
        icon: "S",
        accessories: [{ text: "two" }],
      })
    )
  );
};
