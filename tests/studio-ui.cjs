const { JSDOM, VirtualConsole } = require("jsdom");
const assert = require("node:assert/strict");
const { join } = require("node:path");
const errors = [];
const consoleEvents = new VirtualConsole();
consoleEvents.on("jsdomError", (e) => {
  console.error(e);
  errors.push(e);
});
let rx, nextWrite;
function blockNextWrite() {
  let resume;
  nextWrite = new Promise((resolve) => {
    resume = resolve;
  });
  return resume;
}
const log = [];
// 未完成的 Promise 不会阻止 Node 退出。断开后若仍在等待写入，必须让测试失败。
async function expectCancelled(send) {
  let timer;
  try {
    const deadline = new Promise((_, reject) => {
      timer = setTimeout(() => reject(Error("串口断开后发送仍未结束")), 1000);
    });
    await Promise.race([send, deadline]);
  } finally {
    clearTimeout(timer);
  }
}
const port = {
  async open(o) {
    log.push(o.baudRate);
    this.readable = new ReadableStream({
      start(ctrl) {
        rx = ctrl;
      },
    });
    this.writable = new WritableStream({
      write(b) {
        log.push(b);
        const wait = nextWrite;
        nextWrite = null;
        return wait;
      },
    });
  },
  async close() {
    assert(!this.readable.locked && !this.writable.locked);
    log.push("closed");
  },
};
(async () => {
  const dom = await JSDOM.fromFile(join(__dirname, "..", "tools/studio/index.html"), {
    resources: "usable",
    runScripts: "dangerously",
    pretendToBeVisual: true,
    virtualConsole: consoleEvents,
    beforeParse(win) {
      win.TextDecoder = TextDecoder;
      win.TextEncoder = TextEncoder;
      win.scrollTo = () => {};
      win.confirm = () => true;
      win.navigator.serial = { requestPort: async () => port };
    },
  });
  const w = dom.window;
  await new Promise((res) => w.addEventListener("load", res, { once: true }));
  const d = w.document,
    $ = (id) => d.getElementById(id),
    c = (q) => d.querySelector(q).click();
  function input(node, value, event = "input") {
    node.value = value;
    node.dispatchEvent(new w.Event(event, { bubbles: true }));
  }
  const field = (row, col) => $("fields").rows[row].cells[col].firstChild;
  assert.equal($("memory").textContent, "132 B");
  c("[data-side=b]");
  assert.equal($("memory").textContent, "163 B");
  assert(!$("retry").hidden);
  c("[data-side=a]");
  assert($("retry").hidden);
  c("#add-field");
  assert.equal($("fields").rows.length, 6);
  input(field(5, 0), 1);
  assert($("generate-code").disabled);
  assert.match($("issues").textContent, /重复/);
  input(field(5, 0), 0);
  assert(!$("generate-code").disabled);
  input(field(5, 1), "test");
  assert.equal(field(5, 1).value, "TEST");
  input(field(5, 2), "STRING");
  input(field(5, 3), "256");
  assert.equal(field(5, 3).value, "256");
  input($("profile"), "small", "change");
  assert($("generate-code").disabled);
  input($("profile"), "auto", "change");
  assert(!$("generate-code").disabled);
  input($("profile"), "custom", "change");
  input($("res-tx"), 6);
  assert($("generate-code").disabled);
  input($("profile"), "auto", "change");
  c("#generate-code");
  assert.match($("source").textContent, /SL_STRING\(FIELD_TEST, 0, 256\);/);
  c("[data-source=b]");
  assert.match($("source").textContent, /b_request_limit/);
  c("nav [data-page=debug]");
  c("#parse");
  assert.match($("history").textContent, /LEVEL.+3000/);
  assert.match($("history").textContent, /23.5/);
  input($("hex"), "aa");
  c("#parse");
  assert.match($("history").textContent, /解析失败/);
  c("#clear");
  assert.equal($("packets").textContent, "0");
  assert.match($("value-help").textContent, /65535/);
  assert.equal($("target").value, "a");
  assert($("target").options[1].disabled);
  input($("value"), "65536");
  c("#build");
  assert.match($("preview").textContent, /范围/);
  input($("value"), "123");
  c("#build");
  assert.match($("preview").textContent, /00 03 22/);
  assert($("transmit").disabled);
  assert.equal(log.length, 0);
  await $("connect").onclick();
  assert.equal(log[0], 115200);
  assert(!$("transmit").disabled);
  await $("transmit").onclick();
  assert.equal(log.length, 2);
  assert.equal(log[1][2], 34);
  assert.equal($("request").value, "2");
  rx.enqueue(Uint8Array.from([0, 3, 35, 1, 1]));
  rx.enqueue(Uint8Array.from([1, 1, 3, 169, 95, 0]));
  await new Promise((res) => setTimeout(res, 10));
  assert.match($("ack").textContent, /已写入/);
  c("#build");
  await $("transmit").onclick();
  assert.equal(log.length, 3);
  rx.error(new Error("连接测试"));
  await new Promise((res) => setTimeout(res, 10));
  assert.equal(log[3], "closed");
  assert.match($("ack").textContent, /结果未知/);
  assert($("transmit").disabled);
  assert.equal($("serial-status").textContent, "未连接");
  await $("connect").onclick();
  c("#build");
  await $("transmit").onclick();
  assert.match($("ack").textContent, /等待 ACK/);
  assert(!$("connect").disabled);
  await $("connect").onclick();
  assert.match($("ack").textContent, /已断开串口，命令结果未知/);
  assert($("ack").classList.contains("error"));
  assert.equal($("serial-status").textContent, "未连接");
  assert.equal(log.at(-1), "closed");
  const previous = $("fields").rows.length;
  const file = $("file");
  Object.defineProperty(file, "files", {
    configurable: true,
    value: [{ size: 2, text: async () => "{}" }],
  });
  await file.onchange();
  assert.equal($("fields").rows.length, previous);
  assert.match($("alert").textContent, /导入失败/);
  const first = require(join(__dirname, "..", "tools/studio/project.js")).defaults();
  Object.defineProperty(file, "files", {
    configurable: true,
    value: [{ size: 512, text: async () => JSON.stringify(first) }],
  });
  await file.onchange();
  assert.equal($("fields").rows.length, 5);
  assert($("alert").hidden);
  assert(!$("setup").hidden);
  input(field(3, 4), "editB");
  c("nav [data-page=debug]");
  assert.equal($("target").value, "b");
  c("nav [data-page=setup]");
  input($("timeout"), 10);
  c("nav [data-page=debug]");
  await $("connect").onclick();
  input($("value"), "20");
  c("#build");
  await $("transmit").onclick();
  rx.enqueue(Uint8Array.from([0, 3, 35, 1, 1, 1, 1, 3, 169, 95, 0]));
  await new Promise((res) => setTimeout(res, 40));
  assert.match($("ack").textContent, /超时/);
  assert.equal($("serial-status").textContent, "已连接");

  // 底层写入一直不返回时，写入超时必须能独立结束本次发送。
  c("#build");
  const resumeOld = blockNextWrite();
  const stalled = $("transmit").onclick();
  assert.match($("ack").textContent, /正在写入/);
  assert(!$("connect").disabled);
  await new Promise((res) => setTimeout(res, 40));
  assert.match($("ack").textContent, /写入超时.*结果未知/);
  assert.equal($("serial-status").textContent, "未连接");
  assert.equal(log.at(-1), "closed");
  assert(!$("connect").disabled && $("transmit").disabled);
  await expectCancelled(stalled);

  // 复用同一个端口时，上一轮的迟到写入不能改变新会话。用户可以主动断开。
  await $("connect").onclick();
  c("#build");
  const resumeManual = blockNextWrite();
  const manual = $("transmit").onclick();
  resumeOld();
  await Promise.resolve();
  assert.match($("ack").textContent, /正在写入/);
  assert(!$("connect").disabled);
  await $("connect").onclick();
  assert.match($("ack").textContent, /已断开串口.*结果未知/);
  assert.equal(log.at(-1), "closed");
  await expectCancelled(manual);
  resumeManual();

  // 拔出设备时也不应等待被阻塞的写入。
  await $("connect").onclick();
  c("#build");
  const resumeDetached = blockNextWrite();
  const detached = $("transmit").onclick();
  rx.error(new Error("写入期间断开"));
  await new Promise((res) => setTimeout(res, 20));
  assert.match($("ack").textContent, /连接中断.*结果未知/);
  assert.equal(log.at(-1), "closed");
  await expectCancelled(detached);
  resumeDetached();

  await $("connect").onclick();
  c("#build");
  await $("transmit").onclick();
  assert.match($("ack").textContent, /等待 ACK/);
  await $("connect").onclick();
  c("nav [data-page=setup]");
  input(field(3, 4), "ab");
  c("nav [data-page=debug]");
  assert($("build").disabled && $("transmit").disabled);
  assert.match($("value-help").textContent, /配置/);
  assert(!errors.length);
  console.log("DOM: edits, validation, budgets, codegen, parse, ACK, write timeout and reconnect passed.");
  w.close();
})().catch((e) => {
  console.error(e);
  process.exit(1);
});
