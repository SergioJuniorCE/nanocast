const React = require("react");
const { List } = require("@raycast/api");
const { useState, useEffect } = React;

module.exports.default = function FetchCommand() {
  const [lines, setLines] = useState(["loading"]);
  useEffect(() => {
    (async () => {
      const base = "http://127.0.0.1:47321";
      const parts = [];
      try {
        const get = await fetch(base + "/get", { headers: { "X-Test": "yes" } });
        parts.push("get:" + get.status + ":" + get.headers.get("x-reply") + ":" + (await get.text()));
        const post = await fetch(base + "/post", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ a: 1 }),
        });
        const data = await post.json();
        parts.push("post:" + post.status + ":" + JSON.stringify(data));
        const missing = await fetch(base + "/missing");
        parts.push("missing:" + missing.status + ":" + missing.ok + ":" + (await missing.text()));
        let timedOut = false;
        try {
          await fetch(base + "/slow", { timeout: 200 });
        } catch (error) {
          timedOut = true;
        }
        parts.push("timeout:" + timedOut);
      } catch (error) {
        parts.push("ERR:" + (error && error.message ? error.message : error));
      }
      setLines(parts);
    })();
  }, []);
  return React.createElement(
    List,
    null,
    lines.map((line, index) => React.createElement(List.Item, { key: String(index), title: line }))
  );
};
