"use strict";
(() => {
  const $ = (id) => document.getElementById(id);
  const all = (query) => document.querySelectorAll(query);
  const el = (tag, text = "", css = "") => {
    const node = document.createElement(tag);
    node.textContent = text;
    node.className = css;
    return node;
  };
  const icon = (name) => {
    const svg = document.createElementNS("http://www.w3.org/2000/svg", "svg");
    const ref = document.createElementNS(svg.namespaceURI, "use");
    ref.setAttribute("href", "#" + name);
    svg.append(ref);
    return svg;
  };
  const choices = (options, value) => {
    const menu = el("select");
    for (const [id, label] of options) menu.add(new Option(label, id));
    menu.value = value;
    return menu;
  };
  const number = (n, min, max) => {
    const input = el("input");
    Object.assign(input, { type: "number", min, max, value: n ?? "" });
    return input;
  };
  function activate(query, target) {
    for (const btn of all(query)) {
      btn.classList.toggle("active", btn === target);
      btn.setAttribute("aria-pressed", String(btn === target));
    }
  }
  let timer;
  function notify(msg) {
    $("toast").textContent = msg;
    $("toast").hidden = false;
    clearTimeout(timer);
    timer = setTimeout(() => {
      $("toast").hidden = true;
    }, 3500);
  }
  function report(message) {
    $("alert").textContent = message;
    $("alert").hidden = !message;
  }
  function save(name, text) {
    const url = URL.createObjectURL(new Blob([text], { type: "text/plain;charset=utf-8" }));
    const a = el("a");
    a.href = url;
    a.download = name;
    a.click();
    setTimeout(() => URL.revokeObjectURL(url), 3000);
  }

  let project = Project.defaults(),
    side = "a",
    page = "setup",
    source = "header";
  const resources = [
    ["tx", "TX 正文", 0, 65273, " B"],
    ["rx", "RX 正文", 0, 65273, " B"],
    ["value", "单值上限", 8, 255, " B"],
    ["slots", "在途命令", 0, 255, ""],
    ["window", "去重窗口", 0, 255, ""],
  ];
  function drawFields() {
    $("fields").replaceChildren();
    const fields = project.fields;
    $("total").textContent = fields.length;
    $("add-field").disabled = fields.length >= 256;
    fields.forEach((f, index) => {
      const tr = el("tr");
      function cell(node, description, field, transform) {
        const td = el("td");
        if (description) node.setAttribute("aria-label", "第 " + (index + 1) + " 行" + description);
        if (field) {
          node.addEventListener("input", () => {
            f[field] = transform(node);
            if (field === "type") {
              if (!Project.types[f.type]) f.size = f.size || 16;
              else delete f.size;
              drawFields();
              $("fields").rows[index].cells[2].firstChild.focus();
            }
            refresh();
          });
        }
        td.append(node);
        tr.append(td);
      }
      cell(number(f.id, 0, 255), "字段 ID", "id", (n) => n.valueAsNumber);
      const name = el("input");
      Object.assign(name, { type: "text", value: f.key, maxLength: 40, spellcheck: false });
      cell(name, "字段名", "key", (n) => {
        const pos = n.selectionStart;
        n.value = n.value.toUpperCase();
        n.setSelectionRange(pos, pos);
        return n.value;
      });
      const type = choices(
        Object.keys(Project.types).map((t) => [t, t]),
        f.type,
      );
      type.className = "tag " + f.type;
      cell(type, "类型", "type", (n) => n.value);
      if (Project.types[f.type]) cell(el("span", Project.types[f.type], "fixed"), "固定字节数");
      else {
        const size = number(f.size, 1, f.type === "STRING" ? 256 : 255);
        size.className = "size";
        cell(size, "容量（字节）", "size", (n) => n.valueAsNumber);
      }
      cell(
        choices(
          Object.entries(Project.modes).map(([k, m]) => [k, m[0]]),
          f.mode,
        ),
        "传输与权限",
        "mode",
        (n) => n.value,
      );
      const remove = el("button");
      remove.append(icon("remove"));
      remove.title = "删除 " + f.key;
      remove.disabled = fields.length === 1;
      remove.onclick = () => {
        fields.splice(index, 1);
        drawFields();
        refresh();
      };
      cell(remove, "删除字段");
      $("fields").append(tr);
    });
  }

  function drawResources() {
    const c = project.sides[side];
    $("profile").value = c.profile;
    $("resources").replaceChildren();
    for (const [id, label, min, max] of resources) {
      const row = el("label", label, "row");
      const node = c.profile === "custom" ? number(c[id], min, max) : el("b");
      node.id = "res-" + id;
      node.oninput = () => {
        c[id] = node.valueAsNumber;
        refresh();
      };
      row.append(node);
      $("resources").append(row);
    }
    for (const id of ["timeout", "attempts"]) {
      $(id).value = c[id] ?? "";
      $(id).oninput = () => {
        c[id] = $(id).valueAsNumber;
        refresh();
      };
    }
  }

  function drawBudget(plan) {
    const current = plan[side];
    const actual = current?.actual;
    const manual = project.sides[side].profile === "custom";
    const pure = actual && !(actual.slots || actual.window);
    $("retry").hidden = !current?.need.slots;
    for (const [id, , , , unit] of resources) {
      const node = $("res-" + id);
      if (!manual) node.textContent = actual ? actual[id] + unit : "—";
      node.parentNode.hidden = id === "value" && pure;
      node.parentNode.classList.toggle(
        "insufficient",
        !!actual && actual[id] < (id === "window" ? Number(!!current.need.window) : current.need[id]),
      );
    }
    $("segments").replaceChildren();
    $("legend").replaceChildren();
    $("memory").replaceChildren();
    if (!actual || !Number.isFinite(current.ram) || plan.errors.length) {
      $("memory").textContent = "—";
      return;
    }
    $("memory").append(el("strong", current.ram), " B");
    const tx = actual.tx ? Project.frame(actual.tx) : 0;
    const rx = actual.rx ? Project.frame(actual.rx) - 2 : 0;
    const items = [
      ["发送", tx, "#00897a"],
      ["接收", rx, "#5e7ccb"],
      ["命令", current.ram - tx - rx - 44, "#dc9b39"],
      ["句柄", 44, "#8496aa"],
    ];
    for (const [label, bytes, color] of items) {
      if (!bytes) continue;
      const part = el("i"),
        swatch = el("i"),
        caption = el("span");
      part.style.flexGrow = String(bytes);
      part.style.backgroundColor = swatch.style.backgroundColor = color;
      $("segments").append(part);
      caption.append(swatch, label + " " + bytes + " B");
      $("legend").append(caption);
    }
  }

  function refresh() {
    const plan = Project.analyze(project),
      ok = !plan.errors.length;
    drawBudget(plan);
    $("flow").hidden = !ok;
    $("valid").replaceChildren(...(ok ? [icon("tick"), "配置通过"] : ["请检查配置"]));
    $("valid").classList.toggle("bad", !ok);
    $("issues").hidden = ok;
    $("issues").replaceChildren(...plan.errors.slice(0, 8).map((e) => el("li", e)));
    $("generate-code").disabled = !ok;
    $("export").disabled = !ok;
    if (ok) {
      report("");
      for (const s of ["a", "b"]) {
        const { need, ram } = plan[s],
          dir = $(s === "a" ? "ab" : "ba");
        const messages = [];
        $("ram-" + s).textContent = ram + " B";
        if (need.tx) messages.push("DATA " + need.tx + " B");
        if (need.slots) messages.push("CMD");
        if (need.window) messages.push("ACK");
        dir.textContent = messages.join("　·　") || "无发送";
        dir.classList.toggle("idle", !messages.length);
      }
    }
    resetCommand();
  }

  $("add-field").onclick = () => {
    let id = 1;
    while (project.fields.some((f) => f.id === id)) id++;
    if (id === 256) id = 0;
    let index = id;
    while (project.fields.some((f) => f.key === "VALUE_" + index)) index++;
    project.fields.push({ id, key: "VALUE_" + index, type: "U16", mode: "ab" });
    drawFields();
    refresh();
    const input = $("fields").lastChild.cells[1].firstChild;
    input.focus();
    input.select();
  };
  for (const b of all("[data-side]"))
    b.onclick = () => {
      side = b.dataset.side;
      activate("[data-side]", b);
      drawResources();
      drawBudget(Project.analyze(project));
    };
  $("profile").onchange = () => {
    const c = project.sides[side],
      live = Project.analyze(project)[side]?.actual;
    if ($("profile").value === "custom" && live) {
      for (const [id] of resources) c[id] = live[id];
    }
    c.profile = $("profile").value;
    drawResources();
    refresh();
  };
  $("export").onclick = () => save("synclink.json", JSON.stringify(project, null, 2) + "\n");
  $("import").onclick = () => $("file").click();
  $("file").onchange = async () => {
    const file = $("file").files[0];
    $("file").value = "";
    if (!file) return;
    try {
      if (file.size > 262144) throw Error("配置文件超过 256 KiB");
      const next = JSON.parse(await file.text());
      const { errors } = Project.analyze(next);
      if (errors.length) throw Error(errors.slice(0, 6).join("\n"));
      if (!confirm("用导入的配置替换当前字段与链路设置？")) return;
      project = next;
      drawFields();
      drawResources();
      refresh();
      navigate("setup");
      notify("配置已导入");
    } catch (e) {
      report("导入失败，当前配置已保留。\n" + e.message);
    }
  };

  function drawSource() {
    const header = source === "header";
    const text = header ? Project.header(project) : Project.example(project, source);
    $("filename").textContent = header ? "synclink_project.h" : "endpoint_" + source + ".c";
    const fragment = document.createDocumentFragment();
    for (const line of text.split("\n")) {
      const style = line.includes("/*")
        ? "comment"
        : line.startsWith("#")
          ? "directive"
          : line.startsWith("SL_") || line.startsWith("SYNCLINK_")
            ? "keyword"
            : "";
      fragment.append(el("span", line, style), "\n");
    }
    $("source").replaceChildren(fragment);
    $("source").scrollTop = 0;
  }
  for (const b of all("[data-source]"))
    b.onclick = () => {
      source = b.dataset.source;
      activate("[data-source]", b);
      drawSource();
    };
  $("download").onclick = () => save($("filename").textContent, $("source").textContent);
  $("copy-source").onclick = async () => {
    try {
      await navigator.clipboard.writeText($("source").textContent);
      notify("代码已复制");
    } catch {
      const range = document.createRange();
      range.selectNodeContents($("source"));
      const selection = getSelection();
      selection.removeAllRanges();
      selection.addRange(range);
      notify("已选中代码，按 Ctrl+C 或 ⌘C 复制");
    }
  };

  function navigate(next) {
    report("");
    if (next === "generate" && Project.analyze(project).errors.length) {
      next = "setup";
      report("先修正配置中的问题，再生成接入代码。");
    }
    page = next;
    for (const b of all("nav button")) {
      const selected = b.dataset.page === page;
      b.classList.toggle("active", selected);
      if (selected) {
        b.setAttribute("aria-current", "page");
        document.title = "SyncLink Studio · " + b.textContent;
      } else b.removeAttribute("aria-current");
    }
    for (const id of ["setup", "generate", "debug"]) $(id).hidden = id !== page;
    if (page === "generate") drawSource();
    if (page === "debug") updateCommands();
    window.scrollTo(0, 0);
  }
  for (const b of all("[data-page]")) b.onclick = () => navigate(b.dataset.page);
  $("generate-code").onclick = () => navigate("generate");

  let count = 0,
    preview = null,
    serial = null,
    pending = null,
    changingPort = false;
  function log(label, lines, bad = false) {
    const article = el("article", "", bad ? "bad" : "");
    article.append(el("b", label), el("small", new Date().toLocaleTimeString("zh-CN")));
    for (const line of lines) article.append(el("div", line));
    $("history").prepend(article);
    if ($("history").childElementCount > 50) $("history").lastChild.remove();
    $("packets").textContent = ++count;
  }
  function packet(bytes, origin) {
    try {
      const result = Wire.decode(bytes, project.fields);
      const name = result.kind + (result.request ? " #" + result.request : "");
      const lines = result.fields.map((f) => `${f.key}  ·  ${f.type}  =  ${f.value}`);
      if (result.kind === "ACK") {
        lines.push("状态 " + result.status + " · " + result.message);
        if (origin === "接收" && pending?.request === result.request)
          finish(`#${result.request}　${result.message}`, !!result.status);
      } else if (!lines.length) lines.push("心跳");
      log(
        `${origin}　${name}　·　${bytes.length} B　·　CRC 通过`,
        [...lines, ...result.warnings],
        !!result.warnings.length,
      );
    } catch (e) {
      log(origin + "　解析失败", [e.message], true);
    }
  }
  const sample = "00 06 21 01 54 B8 0B 01 03 02 94 01 05 BC 41 CB 23 00";
  $("hex").value = sample;
  $("sample").onclick = () => {
    $("hex").value = sample;
  };
  $("parse").onclick = () => {
    try {
      packet(Wire.fromHex($("hex").value), "离线");
    } catch (e) {
      log("输入无效", [e.message], true);
    }
  };
  $("clear").onclick = () => {
    count = 0;
    $("packets").textContent = "0";
    $("history").replaceChildren();
  };

  function updateCommands() {
    const menu = $("command-field"),
      preferred = menu.value;
    const valid = !Project.analyze(project).errors.length;
    const writable = (s) =>
      valid ? project.fields.filter((f) => ["both", "rx"].includes(Project.role(f, s))) : [];
    const target = $("target");
    const other = target.value === "a" ? "b" : "a";
    for (const option of target.options) option.disabled = !writable(option.value).length;
    if (!writable(target.value).length && writable(other).length) target.value = other;
    const candidates = writable(target.value);
    target.disabled = !candidates.length;
    menu.replaceChildren();
    for (const f of candidates) menu.add(new Option(f.key + " · " + f.type, f.id));
    if (candidates.some((f) => String(f.id) === preferred)) menu.value = preferred;
    if (!candidates.length) menu.add(new Option(valid ? "无可写字段" : "请修正配置", ""));
    menu.disabled = $("build").disabled = !candidates.length;
    $("value").disabled = $("request").disabled = !candidates.length;
    describeValue();
  }

  function describeValue() {
    resetCommand();
    const id = $("command-field").value;
    const field = id && project.fields.find((f) => f.id === Number(id));
    let hint;
    if (!field) hint = "请在链路配置中选择允许设置或仅命令的字段。";
    else if (field.type === "STRING") hint = `UTF-8 文本，最多 ${field.size - 1} 字节。`;
    else if (field.type === "BYTES") hint = `输入 ${field.size} 个十六进制字节，可用空格分隔。`;
    else if (field.type === "BOOL") hint = "可输入 0、1、true 或 false。";
    else if (field.type.startsWith("F")) hint = "请输入有限浮点数，支持科学计数法。";
    else {
      const signed = field.type.startsWith("I");
      const boundary = 1n << BigInt(Project.types[field.type] * 8 - Number(signed));
      hint = `十进制整数，范围 ${signed ? -boundary : 0} 至 ${boundary - 1n}。`;
    }
    $("value-help").textContent = hint;
  }

  function resetCommand() {
    preview = null;
    $("preview").textContent = "";
    $("transmit").disabled = true;
  }
  function canTransmit() {
    return !changingPort && serial?.port.writable && !serial.cancelWrite && preview && !pending;
  }
  function syncSend() {
    $("transmit").disabled = !canTransmit();
    $("connect").disabled = changingPort || !navigator.serial;
  }
  $("target").onchange = updateCommands;
  $("command-field").oninput = describeValue;
  for (const key of ["request", "value"]) $(key).oninput = resetCommand;
  $("build").onclick = () => {
    resetCommand();
    try {
      const field = project.fields.find((f) => f.id === Number($("command-field").value));
      const request = $("request").valueAsNumber;
      const bytes = Wire.encode(field, $("value").value, request);
      preview = { bytes, request, target: $("target").value };
      $("preview").className = "";
      $("preview").textContent = Wire.hex(bytes);
      $("hex").value = $("preview").textContent;
      packet(bytes, "预览");
      syncSend();
    } catch (e) {
      $("preview").className = "bad";
      $("preview").textContent = e.message;
    }
  };

  function finish(text, error) {
    if (pending) clearTimeout(pending.timer);
    pending = null;
    $("ack").textContent = text;
    $("ack").classList.toggle("error", error);
    syncSend();
  }
  function closePort(port) {
    port.close().catch((e) => log("关闭串口失败", [e.message], true));
  }
  function disconnect(message) {
    const { port, reader, cancelWrite } = serial;
    serial = null;
    if (pending) finish(message, true);
    cancelWrite?.();
    // 驱动阻塞时 abort 和 close 也可能迟迟不完成。先释放流锁，允许重新选择端口。
    reader.cancel().catch(() => {}); // 拔出设备时读取流可能已出错。
    reader.releaseLock();
    connected(false);
    closePort(port);
  }
  async function listen(session) {
    const feed = Wire.stream(
      (bytes) => packet(bytes, "接收"),
      (msg) => log("接收错误", [msg], true),
    );
    try {
      while (serial === session) {
        const { done, value } = await session.reader.read();
        if (done || serial !== session) break;
        feed(value);
      }
    } catch (e) {
      if (serial === session) log("串口中断", [e.message], true);
    } finally {
      if (serial === session) disconnect("连接中断，命令结果未知");
    }
  }
  function connected(state) {
    $("connect").textContent = state ? "断开串口" : "连接串口";
    $("serial-status").textContent = state ? "已连接" : "未连接";
    $("baud").disabled = $("import").disabled = state;
    syncSend();
  }
  $("connect").onclick = async () => {
    if (changingPort) return;
    if (serial) return disconnect("已断开串口，命令结果未知");
    changingPort = true;
    syncSend();
    try {
      const baudRate = $("baud").valueAsNumber;
      if (!Number.isInteger(baudRate) || baudRate < 1) throw Error("请填写有效波特率");
      const port = await navigator.serial.requestPort();
      await port.open({ baudRate });
      try {
        if (!port.readable || !port.writable) throw Error("串口无法读写");
        serial = { port, reader: port.readable.getReader(), cancelWrite: null };
      } catch (e) {
        closePort(port);
        throw e;
      }
      listen(serial);
    } catch (e) {
      if (e.name !== "NotFoundError") log("串口错误", [e.message], true);
    } finally {
      changingPort = false;
      connected(!!serial);
    }
  };

  $("transmit").onclick = async () => {
    if (!canTransmit()) return;
    const session = serial;
    const { bytes, request, target } = preview;
    const timeout = project.sides[target === "a" ? "b" : "a"].timeout;
    const action = { request, timer: null };
    pending = action;
    resetCommand();
    syncSend();
    $("request").value = request === 0xffffffff ? 1 : request + 1;
    $("ack").textContent = "正在写入 #" + request;
    $("ack").className = "";
    let writer, writeTimer;
    try {
      writer = session.port.writable.getWriter();
      const cancelled = new Promise((resolve) => {
        session.cancelWrite = () => {
          writer.abort().catch(() => {});
          writer.releaseLock();
          writer = null;
          resolve();
        };
      });
      writeTimer = setTimeout(() => {
        if (serial !== session) return;
        log("写入超时", ["已断开串口"], true);
        disconnect("写入超时，命令结果未知");
      }, timeout);
      await Promise.race([writer.write(bytes), cancelled]);
      if (serial !== session) return;
      packet(bytes, "发送");
      if (pending === action) {
        $("ack").textContent = "等待 ACK #" + request;
        action.timer = setTimeout(() => finish("ACK 超时，执行结果未知", true), timeout);
      }
    } catch (e) {
      if (serial !== session) return;
      if (pending === action) finish("写入失败，执行结果未知", true);
      log("发送错误", [e.message], true);
    } finally {
      clearTimeout(writeTimer);
      writer?.releaseLock();
      session.cancelWrite = null;
      syncSend();
    }
  };

  $("serial-help").textContent = navigator.serial
    ? "仅访问你选择的端口。切换页面时仍会接收，最多保留 50 条记录。"
    : "当前浏览器不支持 Web Serial。仍可离线解析和生成命令帧。";
  connected(false);
  drawFields();
  drawResources();
  refresh();
})();
