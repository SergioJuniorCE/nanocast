const React = require("react");
const { Detail, ActionPanel, Action } = require("@raycast/api");

const markdown = [
  "# Title",
  "",
  "Some **bold** and `code` and [link](https://example.test/).",
  "",
  "- item one",
  "",
  "```",
  "let x = 1;",
  "```",
].join("\n");

module.exports.default = function DetailCommand() {
  return React.createElement(Detail, {
    markdown,
    metadata: React.createElement(
      Detail.Metadata,
      null,
      React.createElement(Detail.Metadata.Label, { title: "Field", text: "Value" }),
      React.createElement(Detail.Metadata.Link, { title: "Site", text: "Example", target: "https://example.test/" }),
      React.createElement(Detail.Metadata.Separator)
    ),
    actions: React.createElement(
      ActionPanel,
      null,
      React.createElement(Action.CopyToClipboard, { title: "Copy", content: "detail-copy" })
    ),
  });
};
