/* 纯数据模型。浏览器和命令行共用同一套校验、容量计算和 C99 生成逻辑。 */
"use strict";
const Project = (() => {
  const types = {
    U8: 1,
    I8: 1,
    U16: 2,
    I16: 2,
    U32: 4,
    I32: 4,
    U64: 8,
    I64: 8,
    F32: 4,
    F64: 8,
    BOOL: 1,
    STRING: 0,
    BYTES: 0,
  };
  const modes = {
    ab: ["A → B  发布", "pub", "sub"],
    ba: ["B → A  发布", "sub", "pub"],
    editA: ["A 发布，B 可设置", "both", "client"],
    editB: ["B 发布，A 可设置", "client", "both"],
    cmdA: ["A → B  仅命令", "tx", "rx"],
    cmdB: ["B → A  仅命令", "rx", "tx"],
  };
  const rights = {
    pub: "SYNCLINK_PUBLISH",
    sub: "SYNCLINK_SUBSCRIBE",
    client: "SYNCLINK_SUBSCRIBE",
    tx: "",
    rx: "SYNCLINK_WRITABLE",
    both: "SYNCLINK_PUBLISH | SYNCLINK_WRITABLE",
  };
  const presets = {
    normal: { tx: 128, rx: 128, value: 32, slots: 2, window: 8 },
    small: { tx: 64, rx: 64, value: 16, slots: 1, window: 4 },
  };
  const sides = ["a", "b"];
  const peer = (s) => (s === "a" ? "b" : "a");
  const role = (field, side) => modes[field.mode][side === "a" ? 1 : 2];
  const size = (f) => types[f.type] || (f.type === "STRING" ? f.size - 1 : f.size);
  const tlv = (n) => n + (n < 15 ? 2 : 3);
  const frame = (n) => n + 6 + Math.floor((n + 3) / 254);
  const own = (obj, key) => typeof key === "string" && Object.hasOwn(obj, key);
  const inRange = (n, low, high) => Number.isInteger(n) && n >= low && n <= high;

  function defaults() {
    const side = () => ({ profile: "auto", ...presets.normal, timeout: 200, attempts: 4 });
    return {
      version: 1,
      sides: { a: side(), b: side() },
      fields: [
        { id: 1, key: "LEVEL", type: "U32", mode: "ab" },
        { id: 2, key: "RATIO", type: "F32", mode: "ab" },
        { id: 3, key: "ENABLED", type: "BOOL", mode: "ba" },
        { id: 4, key: "LIMIT", type: "U16", mode: "editA" },
        { id: 5, key: "LABEL", type: "STRING", size: 24, mode: "ab" },
      ],
    };
  }

  function checkFields(fields) {
    const issues = [],
      ids = new Set(),
      keys = new Set();
    if (!Array.isArray(fields) || !inRange(fields.length, 1, 256)) return ["请保留 1 至 256 个字段"];
    fields.forEach((f, i) => {
      const error = (msg) => issues.push(`第 ${i + 1} 行，${msg}`);
      if (!f || typeof f !== "object") return error("缺少字段定义");
      if (!inRange(f.id, 0, 255)) error("ID 必须是 0 至 255 的整数");
      else if (ids.has(f.id)) error(`ID ${f.id} 重复`);
      if (
        typeof f.key !== "string" ||
        !/^[A-Z][A-Z0-9_]{0,39}$/.test(f.key) ||
        f.key.includes("__") ||
        f.key.endsWith("_")
      )
        error("名称应为大写英文开头的标识符，最多 40 个字符");
      else if (keys.has(f.key)) error(`名称 ${f.key} 重复`);
      if (!own(types, f.type)) error("类型无效");
      if (!own(modes, f.mode)) error("方向无效");
      if (f.type === "STRING" && !inRange(f.size, 1, 256)) error("字符串容量含结尾 NUL，范围为 1 至 256");
      if (f.type === "BYTES" && !inRange(f.size, 1, 255)) error("字节数组长度范围为 1 至 255");
      keys.add(f.key);
      ids.add(f.id);
    });
    return issues;
  }

  function requirements(fields, side) {
    let tx = 0,
      rx = 0,
      value = 8,
      slots = 0,
      window = 0,
      cmd = 0,
      count = 0;
    for (const f of fields) {
      const r = role(f, side),
        n = size(f),
        bytes = tlv(n);
      if (r === "pub" || r === "both") tx += bytes;
      if (r === "sub" || r === "client") rx += bytes;
      if (r === "client" || r === "tx") slots = 1;
      if (r === "rx" || r === "both") {
        window = 4;
        cmd = Math.max(cmd, bytes + 4);
      }
      if (rights[r]) count++;
      value = Math.max(value, n);
    }
    return { tx, rx: Math.max(rx, cmd, slots ? 5 : 0), value, slots, window, count };
  }

  /* GCC 32 位常用布局，管理支持已编译。与 synclink_ram_size 一致，
     不包含字段表、变量、常量描述符、队列和链接对齐。 */
  function ram(c) {
    return (
      44 +
      (c.tx ? frame(c.tx) : 0) +
      (c.rx ? frame(c.rx) - 2 : 0) +
      (c.slots ? 16 + c.slots * (12 + frame(7 + c.value)) : 0) +
      (c.window ? 12 + 4 * c.window : 0)
    );
  }

  function analyze(project) {
    const result = { errors: [], a: null, b: null };
    const { errors } = result;
    if (!project || project.version !== 1 || !project.sides)
      return { ...result, errors: ["需要版本 1 的 Studio 配置"] };
    errors.push(...checkFields(project.fields));
    if (errors.length) return result;
    for (const s of sides) {
      const conf = project.sides[s],
        need = requirements(project.fields, s);
      const problem = (msg) => errors.push(s.toUpperCase() + " 端，" + msg);
      if (!conf || !["auto", "normal", "small", "custom"].includes(conf.profile)) {
        problem("请选择容量预设");
        continue;
      }
      const c = conf.profile === "custom" ? conf : conf.profile === "auto" ? need : presets[conf.profile];
      const { tx, rx, slots, window } = c;
      const value = !slots && !window ? 255 : c.value;
      const { timeout, attempts } = conf;
      const limits = [
        [tx, "TX", 0, 65273],
        [rx, "RX", 0, 65273],
        [slots, "在途数", 0, 255],
        [window, "接收窗口", 0, 255],
        [value, "单值容量", 8, 255],
      ];
      if (need.slots) limits.push([timeout, "ACK 等待时间", 1, 2147483647], [attempts, "发送次数", 1, 256]);
      for (const [n, label, min, max] of limits) {
        if (!inRange(n, min, max)) problem(`${label} 应为 ${min} 至 ${max} 的整数`);
      }
      if (tx < need.tx) problem(`全量单帧需要 TX ≥ ${need.tx} B，当前为 ${tx} B`);
      const rxMin = Math.max(need.rx, slots ? 5 : window ? 1 : 0);
      if (rx < rxMin) problem(`接收需要 RX ≥ ${rxMin} B，当前为 ${rx} B`);
      if (value < need.value) problem(`单个值至少需要 ${need.value} B`);
      if (need.slots && !slots) problem("需要至少一个在途命令槽");
      if (need.window && !window) problem("需要接收命令，请启用去重窗口");
      if (!need.slots && slots > (window || 8)) problem("闲置的命令槽数量超出默认窗口，请调小或关闭");
      const actual = { tx, rx, value, slots, window, timeout, attempts, profile: conf.profile };
      result[s] = { need, actual, ram: ram(actual) };
    }
    for (const s of sides) {
      const local = result[s],
        remote = result[peer(s)];
      if (local?.need.slots && remote && local.actual.slots > remote.actual.window)
        errors.push(`${s.toUpperCase()} 端在途数超过对端去重窗口 ${remote.actual.window}`);
    }
    return result;
  }

  function declaration(s, c) {
    const name = "link_" + s;
    if (c.profile === "normal") return `SYNCLINK_DEFINE(${name});`;
    if (c.profile === "small") return `SYNCLINK_DEFINE_SMALL(${name});`;
    if (!c.slots && !c.window) {
      if (!c.rx) return `SYNCLINK_DEFINE_PUBLISHER(${name}, ${c.tx});`;
      if (!c.tx) return `SYNCLINK_DEFINE_SUBSCRIBER(${name}, ${c.rx});`;
      return `SYNCLINK_DEFINE_DATA(${name}, ${c.tx}, ${c.rx});`;
    }
    return `SYNCLINK_DEFINE_CUSTOM(${name}, ${c.tx}, ${c.rx}, ${c.value}, ${c.slots}, ${c.window});`;
  }

  // 从同一组签名生成声明和实现，业务文件只需包含共享头文件。
  function endpoint(project, plan, side) {
    const { actual, need } = plan[side],
      name = "link_" + side;
    const bound = project.fields.filter((f) => rights[role(f, side)]);
    const variable = (f) => side + "_value_" + f.key.toLowerCase();
    const variables = bound.map((f) => `FIELD_${f.key}_t ${variable(f)};`);
    const functions = [],
      config = [],
      params = [];
    function method(signature, body, description) {
      functions.push({ signature: "int " + side + "_" + signature, body, description });
    }
    if (need.tx || need.slots || need.window) {
      params.push("synclink_write_fn write", "void *user");
      config.push(".write = write", ".user = user");
    }
    if (need.slots) {
      params.push("synclink_now_ms_fn now_ms", "void (*result)(void *, uint32_t, uint8_t, int)");
      config.push(
        ".now_ms = now_ms",
        ".on_result = result",
        ".send_commands = true",
        `.peer_window = ${plan[peer(side)].actual.window}`,
        `.ack_timeout_ms = ${actual.timeout}u`,
        `.max_attempts = ${actual.attempts}`,
      );
    }
    if (need.window) {
      params.push("bool (*accept)(void *, const synclink_value_t *)");
      config.push(".accept_command = accept");
    }
    if (bound.length) config.push(`SYNCLINK_FIELDS(${side}_fields)`);
    method(
      `start(${params.join(",\n            ") || "void"})`,
      [
        "    synclink_config_t io = {",
        ...config.map((entry) => "        " + entry + ","),
        "    };",
        `    return synclink_init(&${name}, &io);`,
      ],
      "使用前调用一次。",
    );
    if (need.rx)
      method(
        "receive(const uint8_t *bytes, size_t n)",
        [`    return synclink_feed(&${name}, bytes, n);`],
        "支持任意分片和连续多帧。",
      );
    if (need.tx)
      method("publish(void)", [`    return synclink_send_all(&${name});`], "更新本端发布变量后调用。");
    if (need.slots) {
      method("poll(void)", [`    return synclink_poll(&${name});`], "先处理已到达的 ACK，再定期调用。");
      for (const f of project.fields.filter((f) => ["tx", "client"].includes(role(f, side)))) {
        const arg =
          f.type === "STRING"
            ? "const char *value"
            : f.type === "BYTES"
              ? "const void *value, size_t len"
              : `FIELD_${f.key}_t value`;
        const body = [];
        let value = `SL_VALUE(FIELD_${f.key}, value${f.type === "BYTES" ? ", len" : ""})`;
        // 命令发送端可能没有本地绑定，实例的单值上限也可能大于该字段。
        if (f.type === "STRING") {
          body.push(
            `    const synclink_value_t cmd = ${value};`,
            `    if (cmd.value.bytes.len >= sizeof(FIELD_${f.key}_t)) return SYNCLINK_ERR_RANGE;`,
          );
          value = "cmd";
        } else if (f.type === "BYTES") {
          body.push(
            "    if (!value) return SYNCLINK_ERR_ARGUMENT;",
            `    if (len != sizeof(FIELD_${f.key}_t)) return SYNCLINK_ERR_TYPE;`,
          );
        }
        body.push(`    return synclink_send_command(&${name}, ${value}, request);`);
        method(`request_${f.key.toLowerCase()}(${arg}, uint32_t *request)`, body);
      }
    }
    const bindings = [];
    if (bound.length) {
      bindings.push(`static const synclink_field_t ${side}_fields[] = {`);
      for (const f of bound)
        bindings.push(`    SL_BIND(FIELD_${f.key}, ${variable(f)}, ${rights[role(f, side)]}),`);
      bindings.push("};");
    }
    return { variables, bindings, functions, instance: declaration(side, actual) };
  }

  function header(project) {
    const plan = analyze(project);
    if (plan.errors.length) throw Error(plan.errors.join("\n"));
    const lines = [
      "/* SyncLink 4 · C99 · 由 SyncLink Studio 生成。两端共用，重新生成时请一起更新。 */",
      "#ifndef SYNCLINK_PROJECT_H",
      "#define SYNCLINK_PROJECT_H",
      "",
      '#include "synclink_schema.h"',
      "",
    ];
    for (const f of project.fields) {
      lines.push(
        types[f.type]
          ? `SL_FIELD(FIELD_${f.key}, ${f.id}, ${f.type});`
          : `SL_${f.type}(FIELD_${f.key}, ${f.id}, ${f.size});`,
      );
    }
    lines.push("", "#ifdef __cplusplus", 'extern "C" {', "#endif");
    for (const side of sides) {
      const { variables, functions } = endpoint(project, plan, side);
      lines.push("", `/* ${side.toUpperCase()} 端 · endpoint_${side}.c */`);
      for (const v of variables) lines.push("extern " + v);
      for (const fn of functions) lines.push(fn.signature + ";");
    }
    return lines.concat("", "#ifdef __cplusplus", "}", "#endif", "#endif", "").join("\n");
  }

  function example(project, side) {
    const plan = analyze(project);
    if (plan.errors.length) throw Error(plan.errors.join("\n"));
    const { variables, bindings, functions, instance } = endpoint(project, plan, side);
    const lines = ['#include "synclink_project.h"', "", instance, ...variables, ...bindings];
    for (const fn of functions) {
      lines.push("");
      if (fn.description) lines.push("/* " + fn.description + " */");
      lines.push(fn.signature, "{", ...fn.body, "}");
    }
    return lines.join("\n") + "\n";
  }
  return { types, modes, defaults, analyze, header, example, role, frame, size, tlv, ram };
})();
if (typeof module !== "undefined") module.exports = Project;
