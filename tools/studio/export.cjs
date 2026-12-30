/* 可选构建工具，只依赖 Node 标准库。网页和固件均可独立运行。 */
"use strict";
const fs = require("node:fs");
const path = require("node:path");
const { createHash } = require("node:crypto");
const project = require("./project.js");

function standalone() {
  const read = (name) => fs.readFileSync(path.join(__dirname, name), "utf8").replace(/\r\n/g, "\n");
  const scripts = [],
    hashes = [];
  const html = read("index.html").replace(/<script src="([\w.]+)" defer><\/script>/g, (_, name) => {
    const code = read(name);
    if (/<\/script/i.test(code)) throw Error(`无法内联 ${name}`);
    hashes.push(`'sha256-${createHash("sha256").update(code).digest("base64")}'`);
    scripts.push(`<script>${code}</script>`);
    return "";
  });
  if (scripts.length !== 3) throw Error("请检查入口 HTML 的脚本路径");
  return html
    .replace("script-src 'self'", "script-src " + hashes.join(" "))
    .replace('<link rel="stylesheet" href="studio.css">', () => `<style>${read("studio.css")}</style>`)
    .replace("</body>", () => scripts.join("\n") + "\n</body>")
    .concat(`\n<!--\n${read("../../LICENSE")}\n-->\n`);
}

function generate(input, output) {
  const config = JSON.parse(fs.readFileSync(input, "utf8"));
  const files = {
    "synclink_project.h": project.header(config),
    "endpoint_a.c": project.example(config, "a"),
    "endpoint_b.c": project.example(config, "b"),
  };
  fs.mkdirSync(output, { recursive: true });
  for (const [name, text] of Object.entries(files)) fs.writeFileSync(path.join(output, name), text);
}

try {
  const [input, output] = process.argv.slice(2);
  if (process.argv.length !== 4)
    throw Error("用法  node tools/studio/export.cjs <synclink.json> <目录>  或  --standalone <文件.html>");
  if (input === "--standalone") fs.writeFileSync(output, standalone());
  else generate(input, output);
} catch (error) {
  console.error(error.message);
  process.exitCode = 1;
}
