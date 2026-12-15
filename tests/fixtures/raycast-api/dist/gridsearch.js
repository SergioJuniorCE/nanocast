const React = require("react");
const { jsx } = require("react/jsx-runtime");
const { Grid } = require("@raycast/api");
const { useState } = React;

module.exports.default = function GridSearch() {
  const [query, setQuery] = useState("");
  const items = ["alpha", "beta", "gamma"].filter((name) => !query || name.includes(query));
  return jsx(Grid, {
    columns: 2,
    onSearchTextChange: setQuery,
    children: items.map((name) => jsx(Grid.Item, { key: name, title: name, content: "G" })),
  });
};
