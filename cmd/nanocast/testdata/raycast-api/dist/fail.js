const React = require("react");

module.exports.default = function FailCommand() {
  throw new Error("sync-fail");
};
