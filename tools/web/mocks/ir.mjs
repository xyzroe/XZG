// Infrared without hardware: /api/ir/* and the SSE events ir_status, ir_event (contract: docs/IR_INTERFACES.md of xzg_ir_component).
// "learn" answers after 2 s, in turn: a known NEC key (matches the preset "TV power"), an unknown NEC key, a raw code, an air
// conditioner with a model, one without, a long raw code. XZG_IR_LEARN=nec|ac|data|long|raw: always this kind (nec: another key each time).
// XZG_IR_PROTOCOLS=0 = firmware built without protocols, XZG_IR_CLIMATE=0 = without models of air conditioners. XZG_IR_EMPTY=1: no devices.
const PROTOCOLS = process.env.XZG_IR_PROTOCOLS === "0" ? [] : ["NEC", "Samsung32", "Sony", "RC5"];
const DATA_PROTOCOLS = PROTOCOLS.length ? ["Coolix", "DaikinAc", "Midea", "MitsubishiAc"] : [];
const MODELS = !PROTOCOLS.length || process.env.XZG_IR_CLIMATE === "0" ? [] : [
  { model: "Coolix", protocol: "Coolix", beta: false, caps: { modes: ["off", "auto", "cool", "heat", "dry"], fans: ["auto", "low", "medium", "high"], swings: [], tmin: 17, tmax: 30, step: 1 } },
  { model: "Midea", protocol: "Midea", beta: true, caps: { modes: ["off", "auto", "cool", "heat", "dry", "fan_only"], fans: ["auto", "low", "medium", "high"], swings: ["off", "vertical"], tmin: 17, tmax: 30, step: 0.5 } }];
const FANS = ["auto", "quiet", "low", "medium_low", "medium", "medium_high", "high", "turbo"];
const nec = (a, c) => [9000, -4500, ...[a, a ^ 255, c, c ^ 255].flatMap((b) => [...Array(8).keys()].flatMap((i) => [562, (b >> i) & 1 ? -1687 : -562])), 562];
const RAW = [3400, -1700, 430, -1270, 430, -430, 430, -430, 430];
const LONG = Array.from({ length: 199 }, (x, i) => (i % 2 ? -1 : 1) * (i < 2 ? 4400 : i % 6 === 3 ? 1600 : 540));
const LEARN = { nec: (n) => ({ protocol: "NEC", address: 4, command: 16 + n }), ac: () => ({ protocol: "Coolix", data: "B21FC8" }), data: () => ({ protocol: "DaikinAc", data: "11DA2700C50000D7" }), long: () => ({ timings: LONG }), raw: (n) => ({ timings: [...RAW, -430 - 200 * n, 430] }) };
const FORM = ["timings", "modulation", "protocol", "address", "command", "data"];
export function createIrMock() {
  const presets = [{ id: 1, name: "TV power", ...(PROTOCOLS.length ? { protocol: "NEC", address: 4, command: 8 } : { timings: nec(4, 8), modulation: 38000 }), times: 1 }, { id: 2, name: "Fan speed 2", timings: RAW, modulation: 36000, times: 3 }];
  const cfg = { irDuty: 33, irIdle: 10, irJoin: 100, irMute: 50, irRxHz: 38000, irRxPub: false };
  const st = { tx: true, rx: true, state: "idle", max: 24, bytes: 1024, maxBytes: 49152, storage: true, learned: false, last: 0, sent: 41, received: 12, errors: 0, err: "" };
  if (PROTOCOLS.length) presets.push({ id: 3, name: "Air conditioner", protocol: "DaikinAc", data: "11DA2700C50000D711DA27004200005411DA27000039280000A0000006600000C1000079", times: 1 });
  const key = (k, command, o) => ({ k, ...o, ...(PROTOCOLS.length ? { code: { protocol: "NEC", address: 4, command } } : { preset: 2 }) });
  const devices = process.env.XZG_IR_EMPTY ? [] : [
    { id: 31, kind: "remote", name: "Living room TV", tpl: "tv", keys: ["power", "source", "up", "down", "left", "right", "ok", "back", "home", "menu", "vol_up", "vol_down", "mute", "ch_up", "ch_down", ..."1234567890"].map((k, i) => key(k, i + 8)).concat({ k: "c1", name: "Netflix", ic: "star", preset: 1 }) },
    { id: 36, kind: "remote", name: "Free remote", tpl: "free", keys: ["vol_up", "power", "c1", "mute", "red", "vol_down", "ok"].map((k, i) => key(k, i + 70, k === "c1" ? { name: "Netflix", ic: "star" } : {})) },
    { id: 32, kind: "ac", name: "Bedroom", model: "Coolix", base: { protocol: "Coolix", data: "B21FC8" }, roomTopic: "zigbee2mqtt/bedroom", roomTpl: "{{ value_json.temperature }}", state: { mode: "cool", last: "cool", temp: 23, fan: "auto" } },
    { id: 33, kind: "ac", name: "Office", keys: ["off", "cool/22/auto/-", "cool/24/auto/-", "cool/26/low/-", "heat/21/auto/-"].map((k) => ({ k, preset: 2 })), state: { mode: "off", last: "cool", temp: 22, fan: "auto" } },
    { id: 34, kind: "fan", name: "Pedestal fan", keys: [key("power", 60), key("s1", 61), key("s2", 62), key("s3", 63), key("osc", 64), key("c1", 65, { name: "Timer", ic: "timer" })], state: { on: true, speed: 2, osc: false } },
    { id: 35, kind: "lamp", name: "Ceiling lamp", br: 5, brDir: "up", ct: 3, keys: [key("power", 70), key("br", 71), key("ct_up", 72), key("ct_down", 73), key("c1", 74, { name: "Night", ic: "star" })], state: { on: false, br: 5, ct: 1 } }];
  const tv = devices.find((d) => d.id === 31); // a key learned as a preset: the automation editor offers keys that point to a preset
  if (tv) tv.keys = tv.keys.map((x) => (x.k === "power" ? { k: "power", preset: 1 } : x));
  let next = 40, last = null, timer, turn = 0;
  // the learned states of an air conditioner: the nearest key, or the state that a model takes (a string = refused)
  // "toggle" for on/osc flips the assumed state (docs/IR_INTERFACES.md, set); any other string is refused
  const tgl = (d, b) => {
    for (const f of ["on", "osc"]) if (typeof b[f] === "string") {
      if (b[f] !== "toggle") return "badValue";
      b = { ...b, [f]: f === "on" && d.kind === "ac" ? d.state.mode === "off" : !d.state[f] };
    }
    return b;
  };
  const acSet = (d, b) => {
    const m = MODELS.find((x) => x.model === d.model), s = { ...d.state }, was = s.mode;
    if (d.model && !m) return "noModel";
    if (b.on !== undefined) s.mode = b.on ? s.last : "off";
    for (const k of ["mode", "temp", "fan", "swing"]) if (b[k] !== undefined) {
      if (m && (k === "temp" ? b.temp < m.caps.tmin || b.temp > m.caps.tmax || b.temp % m.caps.step : !m.caps[k + "s"].includes(b[k]))) return "badValue";
      s[k] = b[k];
    }
    if (s.mode !== "off") s.last = s.mode;
    if (!m) {
      const near = d.keys.map((x) => x.k.split("/")).filter((k) => k[0] === s.mode).map((k) => [(k[2] !== s.fan) * 1e6 + ((k[3] || "-") !== (s.swing || "-")) * 1e3 + Math.abs(k[1] - s.temp), k]).sort((x, y) => x[0] - y[0])[0];
      if (!near) return "notLearned";
      if (s.mode !== "off") Object.assign(s, { temp: +near[1][1], fan: near[1][2] });
    }
    if (!b.sync && (s.mode !== "off" || was !== "off")) st.sent++;
    d.state = s;
  };
  const fanSet = (d, b) => {
    const s = { ...d.state, ...b };
    delete s.dev;
    delete s.sync;
    if (b.speed === 0) Object.assign(s, { on: false, speed: d.state.speed });
    if (!d.keys.some((k) => k.k === "s" + s.speed) || ("osc" in b && !d.keys.some((k) => k.k === "osc"))) return "notLearned";
    if (!b.sync) st.sent++; // sync: only the assumed state
    d.state = s;
  };
  // lamp: a level turns it on; off with a level is refused; "sync" stores without sending
  const lampSet = (d, b) => {
    const s = { ...d.state, ...b }, lv = ["br", "ct"].filter((f) => f in b);
    delete s.dev;
    delete s.sync;
    if (lv.length && b.on === false) return "badValue";
    if (lv.some((f) => !d[f] || !(b[f] >= 1 && b[f] <= d[f]))) return "badValue";
    if (lv.length) s.on = true;
    if (!b.sync) st.sent++;
    d.state = s;
  };
  const lampPress = (d, k) => { // the state a key moves to (docs/IR_INTERFACES.md, lamp)
    const s = { ...d.state }, f = k.split("_")[0], n = d[f];
    if (k === "power") s.on = !s.on;
    else if (k === "on" || k === "off") s.on = k === "on";
    else if (n && s.on) s[f] = k === f ? ((s[f] - 1 + (d[f + "Dir"] === "down" ? n - 1 : 1)) % n) + 1 : Math.max(1, Math.min(n, s[f] + (k.endsWith("_up") ? 1 : -1)));
    return s;
  };
  // docs/IR_INTERFACES.md, "Virtual devices"
  const badDev = (b) => {
    const keys = b.keys || [], ids = keys.map((k) => k.k);
    if (!["remote", "ac", "fan", "lamp"].includes(b.kind)) return "badValue";
    if (!b.name || [...b.name].length > 32) return "badName";
    if (keys.length > 64 || new Set(ids).size !== ids.length || (b.kind !== "ac" && ids.some((k) => !/^[a-z0-9_]{1,16}$/.test(k)))) return "badValue";
    if (b.kind === "ac" && !b.model && ids.some((k) => k !== "off" && !(/^(auto|cool|heat|dry|fan_only)\/(-|\d+(\.5)?)\/[a-z_-]+\/(-|off|vertical|horizontal|both)$/.test(k) && ["-", ...FANS].includes(k.split("/")[2])))) return "badValue";
    if (b.kind === "ac" && b.model && !MODELS.some((m) => m.model === b.model)) return "noModel";
    if (b.base && MODELS.find((m) => m.model === b.model)?.protocol !== b.base.protocol) return "badCode";
    if (b.kind === "ac" && !b.model && !ids.some((k) => k !== "off")) return "badValue";
    if (b.kind === "fan" && !(ids.includes("s1") && (ids.includes("off") || ids.includes("power")))) return "badValue";
    if (b.kind === "lamp") {
      if (!ids.includes("power") && !(ids.includes("on") && ids.includes("off"))) return "badValue";
      for (const f of ["br", "ct"]) {
        const one = ids.includes(f), two = ids.includes(f + "_up") && ids.includes(f + "_down");
        if (!b[f] !== !(one || two) || (b[f] && !(b[f] >= 2 && b[f] <= 16))) return "badValue";
        if (!!b[f + "Dir"] !== (one && !two && b[f] > 2) || (b[f + "Dir"] && !["up", "down"].includes(b[f + "Dir"]))) return "badValue";
      }
    }
    if (b.gap !== undefined && (!Number.isInteger(b.gap) || b.gap < 50 || b.gap > 5000)) return "badValue"; // ms between presses
    for (const k of keys) if (!k.code === !k.preset) return "badValue"; else if (k.code && (k.code.timings || badCode(k.code))) return badCode(k.code) || "badCode";
    return JSON.stringify(b).length > 8192 ? "tooLong" : "";
  };
  const devState = (b) => {
    const s = b.keys?.find((k) => k.k !== "off")?.k.split("/"), c = MODELS.find((m) => m.model === b.model)?.caps;
    if (b.kind === "fan") return { on: false, speed: 1, osc: false };
    if (b.kind === "lamp") return { on: false, ...(b.br && { br: b.br }), ...(b.ct && { ct: 1 }) };
    if (b.kind !== "ac") return;
    return c ? { mode: "off", last: "cool", temp: c.tmin, fan: c.fans[0], ...(c.swings[0] && { swing: c.swings[0] }) } : { mode: "off", last: s?.[0] || "cool", temp: +(s?.[1] ?? 24), fan: s?.[2] };
  };
  const badCode = (b) => (!b?.protocol ? (Array.isArray(b?.timings) && b.timings[0] > 0 ? "" : "badTimings") : !PROTOCOLS.length ? "noProtocols" : b.timings || !(DATA_PROTOCOLS.includes(b.protocol) ? b.data : PROTOCOLS.includes(b.protocol) && b.address >= 0 && b.command >= 0) ? "badCode" : "");
  const received = () => {
    const kind = process.env.XZG_IR_LEARN || (PROTOCOLS.length ? ["", "", "", "ac", "data", "long"][turn % 6] : ""), own = LEARN[kind]?.(turn);
    if (own && (own.timings || PROTOCOLS.length)) return turn++, { timings: own.timings || (own.command ? nec(4, own.command) : LONG), modulation: cfg.irRxHz, ...own };
    const key = [8, 9, 0][turn++ % (PROTOCOLS.length ? 6 : 3)], timings = (key ? nec(4, key) : RAW).map((x) => x + 20);
    const p = key ? presets.find((x) => x.protocol === "NEC" && x.address === 4 && x.command === key) : null;
    return { timings, modulation: cfg.irRxHz, ...(key && PROTOCOLS.length ? { protocol: "NEC", address: 4, command: key } : {}), ...(p ? { preset: p.id, name: p.name } : {}) };
  };
  const clients = new Set();
  const status = () => ({ ...st, count: presets.length, listen: cfg.irRxPub || st.state === "learning" });
  const sse = (ev, o) => clients.forEach((c) => c.write(`event: ${ev}\ndata: ${JSON.stringify(o)}\n\n`));
  const push = () => sse("ir_status", status());
  const find = (b) => presets.find((p) => p.id === (typeof b === "number" ? b : b && b.id));
  const CODES = { notFound: 404, noLast: 404, unknownCmd: 404, notLearned: 404, nameUsed: 409 };

  function command(cmd, b) {
    let bad;
    const fail = (reason) => { st.err = reason; st.errors++; st.state = "error"; return { event: "error", cmd, reason }; };
    const ok = (o) => { st.err = ""; if (st.state === "error") st.state = "idle"; return o; };
    const p = find(b), d = devices.find((x) => x.id === (b?.dev ?? b?.id));
    switch (cmd) {
      case "send": if ((bad = badCode(b))) return fail(bad); st.sent++; return ok({ event: "sending" });
      case "run": if (!p) return fail("notFound"); st.sent++; return ok({ event: "sending", id: p.id });
      case "learn":
        clearTimeout(timer);
        if (b === false) { st.state = "idle"; return ok({ event: "learnStopped" }); }
        st.state = "learning"; st.learned = false;
        timer = setTimeout(() => { last = received(); Object.assign(st, { state: "learned", learned: true, last: last.timings.length }); st.received++; sse("ir_event", { event: "learned", n: last.timings.length }); push(); }, 2000);
        return ok({ event: "learning" });
      case "save": {
        if (b?.id && !p) return fail("notFound");
        if (b?.name && presets.some((x) => x.name === b.name && x !== p)) return fail("nameUsed");
        if (!p && !b?.timings && !b?.protocol) return fail("noLast");
        if ((b.timings || b.protocol) && (bad = badCode(b))) return fail(bad);
        const t = p || { id: next++, times: 1 };
        if (b.timings || b.protocol) FORM.forEach((k) => delete t[k]); // the new code replaces the old one, of any type
        Object.assign(t, b, { name: b.name || t.name || "IR " + t.id });
        if (!p) presets.push(t);
        return ok({ event: "saved", id: t.id, name: t.name });
      }
      case "press": {
        const k = d && d.kind !== "ac" && d.keys.find((x) => x.k === b.k);
        if (!k) return fail("notFound");
        if (k.preset && !presets.some((x) => x.id === k.preset)) return fail("notFound");
        st.sent++;
        if (d.kind === "lamp" && /^(power|on|off|(br|ct)(_up|_down)?)$/.test(b.k)) return (d.state = lampPress(d, b.k)), ok({ event: "state", dev: d.id, state: d.state });
        if (d.kind !== "fan" || !/^(off|power|osc|s\d+)$/.test(b.k)) return ok({ event: "sending", dev: d.id, k: b.k });
        d.state = { ...d.state, ...(b.k === "osc" ? { osc: !d.state.osc } : b.k[0] === "s" ? { on: true, speed: +b.k.slice(1) } : { on: b.k === "power" && !d.state.on }) };
        return ok({ event: "state", dev: d.id, state: d.state });
      }
      case "set":
        if (!d || d.kind === "remote") return fail("notFound");
        if (typeof (b = tgl(d, b)) === "string") return fail(b);
        if ((bad = ({ ac: acSet, lamp: lampSet }[d.kind] || fanSet)(d, b))) return fail(bad);
        return ok({ event: "state", dev: d.id, state: d.state });
      case "dev_save": {
        if (b?.id && !d) return fail("notFound");
        if ((bad = badDev(b))) return fail(bad);
        const { event, state, ...v } = b, n = { ...v, id: d ? d.id : next++, state: d && d.kind === b.kind ? d.state : devState(b) };
        d ? devices.splice(devices.indexOf(d), 1, n) : devices.push(n);
        return ok({ event: "dev_saved", id: n.id });
      }
      case "dev_delete": if (!d) return fail("notFound"); devices.splice(devices.indexOf(d), 1); return ok({ event: "dev_deleted", id: d.id });
      case "ac_identify": { // reads only: no event, no change of the status
        const c = b?.last ? last : b;
        if (!c) return { event: "error", cmd, reason: "noLast" };
        if (!c.timings && (bad = badCode(c))) return { event: "error", cmd, reason: bad };
        return { event: "identified", models: MODELS.filter((m) => m.protocol === c.protocol).map((m) => ({ model: m.model, state: { mode: "cool", last: "cool", temp: 24, fan: "auto" } })) };
      }
      case "delete": if (!p) return fail("notFound"); presets.splice(presets.indexOf(p), 1); return ok({ event: "deleted", id: p.id });
    }
    return fail("unknownCmd");
  }

  return {
    cfg,
    seed(o) { Object.assign(st, o); }, // dashboard scenarios: SSE status matches the overridden /api/ir/status
    rx() { st.received++; push(); }, // mock-only: a code arrived
    attachSse(res) { clients.add(res); res.on("close", () => clients.delete(res)); res.write(`event: ir_status\ndata: ${JSON.stringify(status())}\n\n`); },
    handle(req, res, u) {
      if (!u.pathname.startsWith("/api/ir/")) return false;
      const name = u.pathname.slice(8);
      const out = (o) => { res.writeHead(o.event === "error" ? CODES[o.reason] || 400 : 200, { "Content-Type": "application/json", "Cache-Control": "no-store" }); res.end(JSON.stringify(o)); };
      if (req.method === "GET") {
        const p = presets.find((x) => x.id === +u.searchParams.get("id"));
        if (name === "preset") out(u.searchParams.has("last") ? (last ? { event: "last", ...last } : { event: "error", cmd: "get", reason: "noLast" }) : p ? { event: "preset", ...p } : { event: "error", cmd: "get", reason: "notFound" });
        else if (name === "device") { const d = devices.find((x) => x.id === +u.searchParams.get("id")); out(d || { event: "error", cmd: "http", reason: "notFound" }); }
        else out({ ac_models: MODELS, devices: devices.map(({ id, kind, name, keys, state }) => ({ id, kind, name, ...(kind !== "ac" && { keys: keys.map((k) => k.k) }), ...(state && { state }) })), status: { ...status(), protocols: PROTOCOLS, dataProtocols: DATA_PROTOCOLS }, settings: cfg, export: { presets }, presets: presets.map(({ timings, data, ...x }) => ({ modulation: 38000, ...x, n: timings ? timings.length : 67 })) }[name] || { event: "error", cmd: name, reason: "unknownCmd" });
        return true;
      }
      let body = "";
      req.on("data", (d) => (body += d)).on("end", () => {
        let b;
        try { b = JSON.parse(body); } catch { b = body; }
        const r = command(name, b);
        out(r); if (name !== "ac_identify") { sse("ir_event", r); push(); }
      });
      return true;
    },
  };
}
