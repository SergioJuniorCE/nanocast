const React = require("react");
const { List } = require("@raycast/api");
const http = require("http");
const url = require("url");
const { useState, useEffect } = React;

module.exports.default = function HttpCommand() {
  const [line, setLine] = useState("loading");
  useEffect(() => {
    const target = "http://127.0.0.1:47321/get";
    const parsed = url.parse(target);
    const req = http.get(
      {
        headers: { "X-From": "bridge" },
        href: parsed.href,
        protocol: parsed.protocol,
        host: parsed.host,
        path: parsed.path,
      },
      (res) => {
        let body = "";
        res.setEncoding("utf8");
        res.on("data", (chunk) => {
          body += chunk;
        });
        res.on("end", () => {
          setLine("http:" + res.statusCode + ":" + res.headers["x-reply"] + ":" + body);
        });
      },
    );
    req.on("error", (error) => setLine("error:" + error.message));
  }, []);
  return React.createElement(List, null, React.createElement(List.Item, { title: line }));
};
