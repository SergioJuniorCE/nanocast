const React = require("react");
const { jsx } = require("react/jsx-runtime");
const { Form, ActionPanel, Action, showToast } = require("@raycast/api");

function App() {
  return jsx(Form, {
    navigationTitle: "Uncontrolled Form",
    actions: jsx(ActionPanel, {
      children: jsx(Action.SubmitForm, {
        title: "Submit",
        onSubmit: (values) => showToast({ title: "Submitted", message: JSON.stringify(values) }),
      }),
    }),
    children: [
      jsx(Form.TextField, { key: "a", id: "name", title: "Name", defaultValue: "start" }),
      jsx(Form.TextField, { key: "b", id: "note", title: "Note", onChange: () => {} }),
      jsx(Form.TextArea, { key: "c", id: "bio", title: "Bio" }),
      jsx(Form.Checkbox, { key: "d", id: "agree", title: "Agree", defaultValue: true }),
      jsx(Form.Dropdown, {
        key: "e",
        id: "color",
        title: "Color",
        defaultValue: "red",
        children: [
          jsx(Form.Dropdown.Item, { key: "r", value: "red", title: "Red" }),
          jsx(Form.Dropdown.Item, { key: "b", value: "blue", title: "Blue" }),
        ],
      }),
    ],
  });
}

module.exports.default = App;
