const React = require("react");
const { Form, ActionPanel, Action, showToast } = require("@raycast/api");
const { useState } = React;

module.exports.default = function FormCommand() {
  const [name, setName] = useState("start");
  const [bio, setBio] = useState("");
  const [agree, setAgree] = useState(false);
  const [color, setColor] = useState("red");
  return React.createElement(
    Form,
    {
      actions: React.createElement(
        ActionPanel,
        null,
        React.createElement(Action.SubmitForm, {
          title: "Save",
          onSubmit: (values) => {
            showToast({ title: "Saved", message: JSON.stringify(values) });
          },
        })
      ),
    },
    React.createElement(Form.TextField, { id: "name", title: "Name", value: name, onChange: setName }),
    React.createElement(Form.TextArea, { id: "bio", title: "Bio", value: bio, onChange: setBio }),
    React.createElement(Form.Checkbox, { id: "agree", title: "Agree", value: agree, onChange: setAgree }),
    React.createElement(
      Form.Dropdown,
      { id: "color", title: "Color", value: color, onChange: setColor },
      React.createElement(Form.Dropdown.Item, { value: "red", title: "Red" }),
      React.createElement(Form.Dropdown.Item, { value: "blue", title: "Blue" })
    )
  );
};
