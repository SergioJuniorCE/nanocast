const React = require("react");
const { List, environment } = require("@raycast/api");
const crypto = require("node:crypto");
const crypto2 = require("crypto");
const path = require("node:path");
const fs = require("node:fs");
const { URL, URLSearchParams } = require("node:url");
const events = require("events");
const util = require("node:util");
const os = require("node:os");

module.exports.default = function CompatCommand() {
  const rows = [];
  const row = (title) => rows.push(React.createElement(List.Item, { key: String(rows.length), title }));
  const check = (name, fn) => {
    try {
      row(name + ":" + fn());
    } catch (error) {
      row(name + ":ERR:" + (error && error.message ? error.message : error));
    }
  };

  check("url", () => {
    const u = new URL("https://user:pw@example.test:8080/a/../b?x=1#h");
    return u.protocol + "|" + u.host + "|" + u.pathname + "|" + u.search + "|" + u.hash;
  });
  check("urlparams", () => {
    const p = new URLSearchParams({ a: "b c", n: "1" });
    p.append("n", "2");
    p.delete("x");
    return p.toString() + "|" + p.get("n") + "|" + p.getAll("n").join(",") + "|" + p.has("a");
  });
  check("buffer", () => {
    return (
      Buffer.from("hi", "utf8").toString("base64") +
      "|" +
      Buffer.from("aGk=", "base64").toString() +
      "|" +
      Buffer.from("ab", "utf16le").toString("base64") +
      "|" +
      Buffer.from("616263", "hex").toString() +
      "|" +
      Buffer.isBuffer(Buffer.alloc(2))
    );
  });
  check("cryptorand", () => {
    const uuid = crypto.randomUUID();
    const fill = new Uint8Array(16);
    crypto.randomFillSync(fill);
    let nonzero = 0;
    for (const b of fill) if (b) nonzero++;
    const valid = /^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/.test(uuid);
    return valid + "|" + (crypto2.randomUUID === crypto.randomUUID) + "|" + (nonzero > 0) + "|" + crypto.randomInt(5, 6);
  });
  check("sha1", () => {
    return (
      crypto.createHash("sha1").update("abc").digest("hex") +
      "|" +
      crypto.createHash("sha1").update("a").update("bc").digest("hex")
    );
  });
  check("text", () => {
    const bytes = new TextEncoder().encode("héllo 😀");
    return new TextDecoder().decode(bytes) + "|" + bytes.length;
  });
  check("clone", () => {
    const src = { a: [1, 2], d: new Date(0) };
    const copy = structuredClone(src);
    copy.a.push(3);
    return src.a.length + "|" + copy.a.length + "|" + (copy.d instanceof Date) + "|" + copy.d.toISOString();
  });
  check("path", () => {
    return (
      path.join("C:\\ext", "assets", "test.txt") +
      "|" +
      path.basename("a/b/c.txt", ".txt") +
      "|" +
      path.extname("a/b/c.txt")
    );
  });
  check("fs", () => fs.readFileSync(path.join(environment.assetsPath, "test.txt"), "utf8").trim());
  check("outside", () => {
    try {
      fs.readFileSync("C:\\Windows\\win.ini", "utf8");
      return "LEAK";
    } catch (error) {
      return error.code || "blocked";
    }
  });
  check("events", () => {
    const emitter = new events();
    let got = "";
    emitter.on("x", (value) => {
      got += value;
    });
    emitter.emit("x", "a");
    emitter.emit("x", "b");
    return typeof events.EventEmitter + "|" + got;
  });
  check("promisify", () => typeof util.promisify((value, callback) => callback(null, value + 1)));
  check("os", () => os.type() + "|" + os.platform());

  return React.createElement(List, null, rows);
};
