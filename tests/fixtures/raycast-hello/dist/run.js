const { Clipboard, showToast } = require("@raycast/api");

module.exports.default = async function RunCommand() {
  showToast({ title: "Fixture", message: "running" });
  await Clipboard.copy("fixture-run");
};
