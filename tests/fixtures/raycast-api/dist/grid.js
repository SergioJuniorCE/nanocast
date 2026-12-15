const React = require("react");
const { Grid, ActionPanel, Action } = require("@raycast/api");

module.exports.default = function GridCommand() {
  return React.createElement(
    Grid,
    { columns: 2, aspectRatio: "16/9", fit: "fill", inset: "md" },
    React.createElement(
      Grid.Section,
      { title: "Tiles" },
      React.createElement(Grid.Item, {
        title: "First tile",
        subtitle: "One",
        content: "G",
        actions: React.createElement(
          ActionPanel,
          null,
          React.createElement(Action.CopyToClipboard, { title: "Copy", content: "grid-copy" })
        ),
      }),
      React.createElement(Grid.Item, { title: "Second tile", content: "icon.png" })
    )
  );
};
