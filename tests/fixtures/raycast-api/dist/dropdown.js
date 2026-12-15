const React = require("react");
const { jsx } = require("react/jsx-runtime");
const { List, Detail, ActionPanel, Action, useNavigation } = require("@raycast/api");
const { useState } = React;

function Details(props) {
  const navigation = useNavigation();
  return jsx(Detail, {
    markdown: "# " + props.name,
    actions: jsx(ActionPanel, {
      children: jsx(Action, { title: "Pop Detail", onAction: () => navigation.pop() }),
    }),
  });
}

function App() {
  const [topic, setTopic] = useState(null);
  const [search, setSearch] = useState("");
  if (topic === null) {
    return jsx(List, {
      searchBarAccessory: jsx(List.Dropdown, {
        tooltip: "Pick topic",
        defaultValue: "front",
        onChange: setTopic,
        children: [
          jsx(List.Dropdown.Item, { key: "front", title: "Front", value: "front" }),
          jsx(List.Dropdown.Item, { key: "new", title: "New", value: "new" }),
        ],
      }),
      children: jsx(List.Item, { title: "waiting" }),
    });
  }
  const rows =
    search === "hidden"
      ? jsx(List.EmptyView, {
          title: "Nothing here",
          description: "Try again",
          actions: jsx(ActionPanel, {
            children: jsx(Action, { title: "Reset", onAction: () => setSearch("") }),
          }),
        })
      : jsx(List.Section, {
          title: "Results",
          children: [
            jsx(List.Item, {
              key: "a",
              title: "topic:" + topic + ":search:" + search,
              actions: jsx(ActionPanel, {
                children: jsx(Action.Push, { title: "Open Details", target: jsx(Details, { name: topic }) }),
              }),
            }),
            jsx(List.Item, { key: "b", title: "second" }),
          ],
        });
  return jsx(List, {
    filtering: false,
    onSearchTextChange: setSearch,
    searchBarAccessory: jsx(List.Dropdown, {
      tooltip: "Pick topic",
      defaultValue: topic,
      onChange: setTopic,
      children: [
        jsx(List.Dropdown.Item, { key: "front", title: "Front", value: "front" }),
        jsx(List.Dropdown.Item, { key: "new", title: "New", value: "new" }),
      ],
    }),
    children: rows,
  });
}

module.exports.default = App;
