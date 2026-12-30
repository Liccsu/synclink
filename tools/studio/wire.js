/* SyncLink 线上协议第 2 版。帧解析只校验线上数据，不代表应用已接受写入。 */
"use strict";
const Wire = ((P) => {
  const tags = ["", ...Object.keys(P.types)];
  const status = ["已写入", "未知字段", "类型不匹配", "无写权限", "业务拒绝", "过期或冲突", "超出范围"];
  const hex = (bytes) => Array.from(bytes, (n) => n.toString(16).padStart(2, "0").toUpperCase()).join(" ");
  function fromHex(text) {
    const compact = text.replace(/0x/gi, "").replace(/[\s,]/g, "");
    if (!/^(?:[a-f0-9]{2})+$/i.test(compact)) throw Error("请按完整字节输入十六进制数据");
    return Uint8Array.from(compact.match(/../g), (b) => parseInt(b, 16));
  }
  function crc(data) {
    let n = 0xffff;
    for (const b of data) {
      n ^= b << 8;
      for (let i = 0; i < 8; i++) n = ((n << 1) ^ (n & 0x8000 ? 0x1021 : 0)) & 0xffff;
    }
    return n;
  }
  function frame(type, body) {
    if (body.length > 65273) throw Error("正文超过协议上限");
    const raw = [type, ...body],
      sum = crc(raw);
    raw.push(sum & 255, sum >> 8);
    const out = [0, 0];
    let pos = 1;
    for (const byte of raw) {
      if (byte) out.push(byte);
      if (!byte || out.length - pos === 255) {
        out[pos] = out.length - pos;
        pos = out.length;
        out.push(0);
      }
    }
    out[pos] = out.length - pos;
    out.push(0);
    return Uint8Array.from(out);
  }

  function bytesFor(field, input) {
    const { type, size } = field;
    const text = String(input),
      n = P.types[type];
    if (type === "STRING") {
      const bytes = new TextEncoder().encode(text);
      if (bytes.length >= size || bytes.includes(0))
        throw Error(`请使用不含 NUL、最多 ${size - 1} 字节的 UTF-8 文本`);
      return bytes;
    }
    if (type === "BYTES") {
      const bytes = fromHex(text);
      if (bytes.length !== size) throw Error(`此字段需要 ${size} 个字节`);
      return bytes;
    }
    if (type === "BOOL") {
      if (!/^(0|1|true|false)$/.test(text)) throw Error("布尔值请输入 0、1、true 或 false");
      return [Number(text === "1" || text === "true")];
    }
    if (!n || !text.trim()) throw Error("请填入要发送的值");
    const a = new Uint8Array(n),
      v = new DataView(a.buffer);
    if (type[0] === "F") {
      const num = Number(text);
      if (!Number.isFinite(n === 4 ? Math.fround(num) : num)) throw Error("浮点值无效或超出范围");
      v["setFloat" + n * 8](0, num, true);
    } else {
      if (!/^[+-]?\d{1,20}$/.test(text)) throw Error("请填入十进制整数");
      const x = BigInt(text);
      const fitted = type[0] === "U" ? BigInt.asUintN(8 * n, x) : BigInt.asIntN(8 * n, x);
      if (fitted !== x) throw Error(`数值超出 ${type} 范围`);
      for (let i = 0; i < n; i++) a[i] = Number((x >> BigInt(i * 8)) & 255n);
    }
    return a;
  }

  function encode(field, input, request = null) {
    const data = bytesFor(field, input),
      body = [];
    if (request !== null) {
      if (!Number.isInteger(request) || request < 1 || request > 0xffffffff)
        throw Error("请求号应在 1 至 4294967295 之间");
      for (let i = 0; i < 4; i++) body.push((request >>> (i * 8)) & 255);
    }
    body.push(field.id, (tags.indexOf(field.type) << 4) | Math.min(data.length, 15));
    if (data.length >= 15) body.push(data.length);
    body.push(...data);
    return frame(request === null ? 0x21 : 0x22, body);
  }

  function readValue(type, b) {
    const view = new DataView(b.buffer, b.byteOffset, b.length);
    if (type === "STRING") {
      if (b.includes(0)) throw Error("字符串包含 NUL");
      try {
        return JSON.stringify(new TextDecoder("utf-8", { fatal: true }).decode(b));
      } catch {
        return hex(b) + " (非 UTF-8)";
      }
    }
    if (type === "BYTES") {
      if (!b.length) throw Error("字节数组为空");
      return hex(b);
    }
    if (!type || b.length !== P.types[type]) throw Error("未知类型或值长度不匹配");
    if (type === "BOOL") {
      if (b[0] > 1) throw Error("布尔值无效");
      return String(!!b[0]);
    }
    const bits = b.length * 8;
    const getter =
      type[0] === "F" ? "getFloat" : "get" + (bits === 64 ? "Big" : "") + (type[0] === "U" ? "Uint" : "Int");
    return String(view[getter + bits](0, true));
  }

  function decode(packet, fields = []) {
    if (packet.length > 65535 || packet.length < 6 || packet[0] || packet[packet.length - 1])
      throw Error("需要一帧首尾均为 00 的完整数据");
    const end = packet.length - 1,
      raw = [];
    for (let i = 1; i < end; ) {
      const code = packet[i++];
      if (!code || i + code - 1 > end) throw Error("COBS 长度错误");
      for (let j = 1; j < code; j++) {
        if (!packet[i]) throw Error("帧内出现分隔符");
        raw.push(packet[i++]);
      }
      if (code !== 255 && i < end) raw.push(0);
    }
    if (raw.length < 3 || raw.length > 65276) throw Error("正文长度错误");
    const checksum = (raw.pop() << 8) | raw.pop();
    if (crc(raw) !== checksum) throw Error("CRC 校验失败");
    const kind = { 33: "DATA", 34: "CMD", 35: "ACK" }[raw[0]];
    if (!kind) throw Error("未知协议版本或帧类型");
    const body = Uint8Array.from(raw.slice(1));
    const result = { kind, checksum, fields: [], warnings: [] };
    let pos = 0;
    if (kind !== "DATA") {
      if (body.length < 4) throw Error("缺少请求号");
      result.request = new DataView(body.buffer).getUint32(0, true);
      if (!result.request) throw Error("请求号不能为 0");
      pos = 4;
    }
    if (kind === "ACK") {
      if (body.length !== 5 || body[4] > 6) throw Error("无效 ACK");
      return { ...result, status: body[4], message: status[body[4]] };
    }
    const seen = new Set();
    while (pos < body.length) {
      if (body.length - pos < 2) throw Error("字段头不完整");
      const id = body[pos++],
        head = body[pos++],
        type = tags[head >> 4];
      if (seen.has(id)) throw Error(`字段 ${id} 重复`);
      seen.add(id);
      let n = head & 15;
      if (n === 15) {
        if (pos === body.length || body[pos] < 15) throw Error("扩展长度无效");
        n = body[pos++];
      }
      if (pos + n > body.length) throw Error("字段值不完整");
      const field = fields.find((f) => f.id === id);
      if (!field) result.warnings.push(`未定义 ID ${id}`);
      else if (field.type !== type) result.warnings.push(`${field.key} 应为 ${field.type}`);
      else if ((type === "BYTES" && n !== field.size) || (type === "STRING" && n >= field.size))
        result.warnings.push(`${field.key} 长度与配置不符`);
      result.fields.push({
        id,
        type,
        key: field?.key || "#" + id,
        value: readValue(type, body.subarray(pos, pos + n)),
      });
      pos += n;
    }
    if (kind === "CMD" && result.fields.length !== 1) throw Error("命令必须包含一个字段");
    return result;
  }

  /* 支持任意串口分片和共享 00 分隔符。丢弃超长包并在下一处分隔符恢复。 */
  function stream(onPacket, onError) {
    let pending = null;
    return (chunk) => {
      for (const byte of chunk) {
        if (!byte) {
          if (pending?.length > 1) {
            pending.push(0);
            onPacket(Uint8Array.from(pending));
          }
          pending = [0];
        } else if (pending) {
          if (pending.length >= 65534) {
            pending = null;
            onError("帧长超过协议上限");
          } else pending.push(byte);
        }
      }
    };
  }
  return { fromHex, hex, crc, frame, encode, decode, stream };
})(typeof module === "undefined" ? Project : require("./project.js"));
if (typeof module !== "undefined") module.exports = Wire;
