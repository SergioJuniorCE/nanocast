const React = require("react");
const { List } = require("@raycast/api");
const { useState } = React;

const items = ["alpha", "beta", "gamma"];

module.exports.default = function SearchCommand() {
  const [query, setQuery] = useState("");
  return React.createElement(
    List,
    { onSearchTextChange: setQuery, filtering: false },
    items
      .filter((name) => name.indexOf(query) !== -1)
      .map((name) => React.createElement(List.Item, { key: name, title: name }))
  );
};
