const React = require("react");
const { List } = require("@raycast/api");

module.exports.default = function IconCommand() {
  return React.createElement(
    List,
    null,
    React.createElement(List.Item, { title: "Asset icon", icon: "icon.png" }),
    React.createElement(List.Item, { title: "Glyph icon", icon: "G" })
  );
};
