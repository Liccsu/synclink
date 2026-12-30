/* node tests/studio.cjs。只用 Node 标准库和 CC，与实际 C 实现做双向核对。 */
"use strict";
const assert = require("node:assert/strict");
const { execFileSync } = require("node:child_process");
const fs = require("node:fs");
const path = require("node:path");
const os = require("node:os");
const P = require("../tools/studio/project.js");
const W = require("../tools/studio/wire.js");
const src = path.resolve(__dirname, "../src");

const project = P.defaults();
const golden = "00 06 21 01 54 B8 0B 01 03 2E 7A 00";
assert.equal(W.hex(W.encode(project.fields[0], 3000)), golden);
assert.equal(
  W.hex(W.encode({ type: "U32", id: 4 }, 12000, 1)),
  "00 03 22 01 01 01 05 04 54 E0 2E 01 03 3B 32 00",
);
assert.equal(W.decode(W.fromHex("00 03 23 01 01 01 01 03 A9 5F 00")).status, 0);
assert.equal(W.crc(Buffer.from("123456789")), 0x29b1);
assert.throws(() => W.fromHex("AA0"));
assert.throws(() => W.decode(W.fromHex(golden.replace("2E", "2F"))), /CRC/);
assert.throws(() => W.decode(W.frame(0x21, [1, 0x11, 2, 1, 0x11, 3])), /重复/);
assert.throws(() => W.decode(W.frame(0x21, [1, 0xcf, 1, 3])), /长度/);
assert.throws(() => W.decode(W.frame(0x22, [0, 0, 0, 0])), /请求/);
assert.throws(() => W.encode({ type: "I16", id: 1 }, 32768));
assert.throws(() => W.encode({ type: "U8", id: 2 }, -1));
assert.throws(() => W.encode({ type: "F32", id: 3 }, "1e100"));
assert.throws(() => W.encode({ type: "STRING", id: 4, size: 3 }, "光"));
assert.throws(() => W.encode({ type: "BYTES", id: 5, size: 3 }, "00"));
assert.throws(() => W.encode({ type: "BOOL", id: 6 }, 2));
let seen = 0,
  errors = 0;
const input = W.stream(
  (packet) => {
    assert.equal(W.hex(packet), golden);
    ++seen;
  },
  () => ++errors,
);
input([1, 2, 0]);
input(new Uint8Array(65534).fill(1));
for (const byte of W.fromHex(golden)) input([byte]);
input(W.fromHex(golden).slice(1));
assert.deepEqual([seen, errors], [2, 1]);

const values = [
  "255",
  "-128",
  "65535",
  "-32768",
  "4294967295",
  "-2147483648",
  "18446744073709551615",
  "-9223372036854775808",
  "-0.125",
  "1.5",
  "true",
  "中文",
  "AB".repeat(255),
];
const suite = P.defaults();
const packets = [];
suite.fields = Object.keys(P.types).map((type, i) => {
  const f = {
    id: i === 12 ? 255 : i,
    key: "V" + i,
    type,
    mode: "ab",
    size: type === "STRING" ? 256 : 255,
  };
  const pkt = W.encode(f, values[i]);
  const {
    fields: [got],
    warnings,
  } = W.decode(pkt, [f]);
  assert.equal(
    got.value,
    type === "BYTES" ? "AB ".repeat(255).trim() : type === "STRING" ? JSON.stringify(values[i]) : values[i],
  );
  assert.equal(warnings.length, 0);
  packets.push({ packet: pkt, field: f });
  return f;
});
for (const n of [0, 1, 14, 15, 16, 250, 251, 252, 253, 254, 255]) {
  const f = suite.fields[11],
    value = "a".repeat(n);
  const packet = W.encode(f, value);
  assert.equal(W.decode(packet, [f]).fields[0].value, JSON.stringify(value));
  packets.push({ packet, field: f });
}
const only = (mode, type = "U32") => ({
  ...P.defaults(),
  fields: [{ id: 0, key: "FIELDS", mode, type, size: 4 }],
});
assert.equal(P.analyze(only("ab")).a.ram, 56);
assert.equal(P.analyze(only("ba")).a.ram, 54);
assert.equal(P.analyze(project).a.ram, 132);
assert.equal(P.analyze(project).b.ram, 163);
assert.equal(P.analyze({ ...project, fields: [] }).errors.length, 1);
for (const invalid of [
  { id: 255, type: "__proto__" },
  { id: 256 },
  { key: "NON-ID" },
  { key: "A\n#define BAD" },
  { key: "A__B" },
  { type: "STRING", size: 257 },
  { mode: "toString" },
  { type: "BYTES", size: 0 },
  { id: 2 },
]) {
  const obj = P.defaults();
  Object.assign(obj.fields[0], invalid);
  assert.throws(() => P.header(obj));
}
const limited = P.defaults();
limited.sides.a = { ...limited.sides.a, profile: "custom", tx: 41, rx: 7, value: 16, window: 0 };
assert.ok(P.analyze(limited).errors.length >= 4);
assert.throws(() => P.example(limited, "b"));

const dir = fs.mkdtempSync(path.join(os.tmpdir(), "synclink-studio-"));
function compile(...args) {
  execFileSync(
    process.env.CC || "cc",
    ["-std=c99", "-Wall", "-Wextra", "-Werror", "-Wpedantic", "-Wconversion", "-Os", "-I", src, ...args],
    { cwd: dir },
  );
}
function build(obj) {
  fs.writeFileSync(path.join(dir, "synclink_project.h"), P.header(obj));
  for (const side of ["a", "b"]) fs.writeFileSync(path.join(dir, side + ".c"), P.example(obj, side));
  compile("-c", "a.c", "b.c");
}
try {
  const config = path.join(dir, "synclink.json");
  const cli = path.resolve(__dirname, "../tools/studio/export.cjs");
  fs.writeFileSync(config, JSON.stringify(project));
  execFileSync(process.execPath, [cli, config, dir]);
  assert.equal(fs.readFileSync(path.join(dir, "synclink_project.h"), "utf8"), P.header(project));
  for (const side of ["a", "b"]) {
    const name = path.join(dir, "endpoint_" + side + ".c");
    assert.equal(fs.readFileSync(name, "utf8"), P.example(project, side));
  }
  const single = path.join(dir, "offline.html");
  execFileSync(process.execPath, [cli, "--standalone", single]);
  const html = fs.readFileSync(single, "utf8");
  assert.ok(html.includes("MITNC-1.0") && !html.includes("<script src="));
  const scripts = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)];
  assert.equal(scripts.length, 3);
  for (const [, text] of scripts) {
    const hash = require("node:crypto").createHash("sha256").update(text).digest("base64");
    assert.ok(html.includes("'sha256-" + hash + "'"));
  }
  build(project);
  const sources = fs
    .readdirSync(src)
    .filter((f) => f.endsWith(".c"))
    .map((f) => path.join(src, f));
  // 只包含公共头文件的业务代码。独立链接两个生成的端点，核对数据和带确认的命令。
  fs.writeFileSync(
    path.join(dir, "app.c"),
    `
#include "synclink_project.h"
#include <string.h>
static int status = 999;
static unsigned results;
static size_t to_a(void *user, const uint8_t *bytes, size_t n) {
    (void)user;
    return a_receive(bytes, n) ? 0 : n;
}
static size_t to_b(void *user, const uint8_t *bytes, size_t n) {
    (void)user;
    return b_receive(bytes, n) ? 0 : n;
}
static uint32_t now(void *user) { (void)user; return 0; }
static bool allow(void *user, const synclink_value_t *cmd) {
    (void)user;
    return cmd->id == FIELD_LIMIT && cmd->value.u16 < 100;
}
static void result(void *user, uint32_t request, uint8_t id, int rc) {
    (void)user;
    if (id == FIELD_LIMIT && request == ++results) status = rc;
}
int main(void) {
    if (a_start(to_b, NULL, allow) || b_start(to_a, NULL, now, result)) return 1;
    a_value_level = 42;
    a_value_ratio = -1.5f;
    memset(a_value_label, 'Z', sizeof(a_value_label) - 1);
    if (a_publish() || b_value_level != 42 || b_value_ratio != -1.5f) return 2;
    if (strcmp(a_value_label, b_value_label)) return 3;
    b_value_enabled = true;
    if (b_publish() || !a_value_enabled) return 4;
    if (b_request_limit(90, NULL) || status || a_value_limit != 90) return 5;
    if (b_request_limit(101, NULL) || status != SYNCLINK_ERR_REJECTED || a_value_limit != 90) return 6;
    if (b_poll() || results != 2 || a_publish() || b_value_limit != 90) return 7;
    return 0;
}
`,
  );
  compile("app.c", "a.c", "b.c", ...sources, "-o", "app");
  execFileSync(path.join(dir, "app"));

  // 仅命令的发送端没有字段表。无效长度不能写串口、分配请求号或占用唯一的槽。
  build({
    ...P.defaults(),
    fields: [
      { id: 1, key: "LABEL", type: "STRING", size: 4, mode: "cmdA" },
      { id: 2, key: "PAIR", type: "BYTES", size: 2, mode: "cmdA" },
    ],
  });
  fs.writeFileSync(
    path.join(dir, "lengths.c"),
    `
#include "synclink_project.h"
#include <string.h>
static unsigned writes;
static uint32_t now(void *user) { (void)user; return 0; }
static size_t send(void *user, const uint8_t *data, size_t n) {
    (void)user;
    ++writes;
    return b_receive(data, n) ? 0 : n;
}
static size_t ack(void *user, const uint8_t *data, size_t n) {
    (void)user;
    return a_receive(data, n) ? 0 : n;
}
int main(void) {
    uint32_t request = 99;
    const uint8_t bytes[] = {0, 42, 3};
    if (a_start(send, NULL, now, NULL) || b_start(ack, NULL, NULL)) return 1;
    if (a_request_label("1234", &request) != SYNCLINK_ERR_RANGE) return 2;
    if (a_request_label(NULL, &request) != SYNCLINK_ERR_ARGUMENT) return 3;
    if (a_request_pair(bytes, 1, &request) != SYNCLINK_ERR_TYPE) return 4;
    if (a_request_pair(bytes, 3, &request) != SYNCLINK_ERR_TYPE) return 5;
    if (a_request_pair(NULL, 2, &request) != SYNCLINK_ERR_ARGUMENT) return 6;
    if (writes || request != 99) return 7;
    if (a_request_label("123", &request) || request != 1 || strcmp(b_value_label, "123")) return 8;
    if (a_request_label("", &request) || request != 2 || b_value_label[0]) return 9;
    if (a_request_pair(bytes, 2, &request) || request != 3 || memcmp(b_value_pair, bytes, 2)) return 10;
    return writes != 3;
}
`,
  );
  compile("lengths.c", "a.c", "b.c", ...sources, "-o", "lengths");
  execFileSync(path.join(dir, "lengths"));

  for (const mode of Object.keys(P.modes)) build(only(mode));
  for (const type of ["BYTES", "STRING", "BOOL", "U64"]) build(only("editB", type));
  for (const profile of ["normal", "small", "custom"]) {
    const obj = only("editA");
    obj.sides.a.profile = obj.sides.b.profile = profile;
    build(obj);
  }
  build(suite);
  // 浏览器编码 → C 接收 → C 重新发布同一字段 → 核对完整帧。
  const body = packets
    .map(
      ({ packet, field }) => `
    { const uint8_t packet[] = {${Array.from(packet)}};
      expected = packet; length = sizeof packet;
      if (synclink_feed(&link_b, packet, length)) return 2;
      if (synclink_send(&link_a, FIELD_${field.key}, b_value_${field.key.toLowerCase()}${field.type === "BYTES" ? ", " + field.size : ""})) return 3;
      if (synclink_send_field(&link_a, ${field.id})) return 4;
    }`,
    )
    .join("\n");
  fs.writeFileSync(
    path.join(dir, "compare.c"),
    `
#include "a.c"
#include "b.c"
#include <string.h>
static const uint8_t *expected;
static size_t length;
static size_t compare(void *ctx, const uint8_t *bytes, size_t n) {
    (void)ctx;
    return length == n && !memcmp(expected,bytes,n) ? n : 0;
}
int main(void) {
    if (a_start(compare, NULL) || b_start()) return 1;
    ${body}
    return 0;
}
`,
  );
  compile("compare.c", ...sources, "-o", "compare");
  execFileSync(path.join(dir, "compare"));
  console.log("Studio and C99 agree on all 13 types and length boundaries.");
} finally {
  fs.rmSync(dir, { recursive: true, force: true });
}
