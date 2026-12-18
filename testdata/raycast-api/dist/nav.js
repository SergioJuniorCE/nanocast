const React = require("react");
const { List, ActionPanel, Action, useNavigation } = require("@raycast/api");

function Second(props) {
  const navigation = useNavigation();
  return React.createElement(
    List,
    null,
    React.createElement(List.Item, { title: "Second " + (props.label || "") }),
    React.createElement(List.Item, {
      title: "Pop via hook",
      actions: React.createElement(
        ActionPanel,
        null,
        React.createElement(Action, { title: "Pop", onAction: () => navigation.pop() })
      ),
    })
  );
}

function Home() {
  const navigation = useNavigation();
  return React.createElement(
    List,
    null,
    React.createElement(List.Item, {
      title: "Home",
      actions: React.createElement(
        ActionPanel,
        null,
        React.createElement(Action, {
          title: "Go",
          onAction: () => navigation.push(Second, { label: "pushed" }),
        })
      ),
    })
  );
}

module.exports.default = Home;
