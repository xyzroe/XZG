// autocat.js - device catalog of the automation editor: names, readable and writable properties of Zigbee / BLE / IR devices.
// Built only from the existing APIs (/api/zigbee/*, /api/ble/devices, /api/ir/*, /api/automation, /api/automation/rules) and reuses
// the helpers of zigbee.js / ble.js / ir.js / ui.js (zbModel, zbRead, zbKey, zbEnum, zbOpt, zbLim, bleTitle, bleRead, irKeyName ...).
// No DOM code. Every function is async-safe and never throws: a missing subsystem gives an empty list.
// Contract (frozen, PLAN.md §3): await aucLoad(force?) -> AUC; await aucProps(id, "read"|"write") -> [prop]; aucName(id); aucWord(id, key, value).
var AUC = { zb: [], grp: [], ble: [], irDev: [], irPre: [], irProto: [], bleProps: [], rules: [], vars: [] };
const AUCX = { at: 0, run: null, zd: new Map(), q: Promise.resolve(), blePv: new Map(), grpX: new Map() };
// ble_props.h BLE_EVENTS order: the values of an "event" property
const AUC_BLE_EV = ["press", "double_press", "triple_press", "long_press", "long_double_press", "long_triple_press", "hold_press", "hold_release",
  "rotate_left", "rotate_right", "off", "on", "toggle", "step_up", "step_down", "other"];
const aucF = (f, ...a) => { try { return typeof f === "function" ? f(...a) : undefined; } catch { return undefined; } }; // helper of a page script that may be absent
const aucGet = (u) => fetch(u, { cache: "no-store" }).then((r) => (r.ok ? r.json() : null)).catch(() => null);
const aucIsZb = (id) => /^0x[0-9a-f]{16}$/i.test(String(id));
const aucIsMac = (id) => /^([0-9a-f]{2}:){5}[0-9a-f]{2}$/i.test(String(id));
const aucHuman = (k) => aucF(typeof uiHuman !== "undefined" && uiHuman, String(k)) || String(k);

// variable names used anywhere in a rules file (do var / if var / {{var.x}} templates)
function aucVars(file) {
  const s = new Set();
  JSON.stringify(file || {}, (k, v) => {
    if (v && typeof v === "object" && (v.a === "var" || v.c === "var") && typeof v.name === "string") s.add(v.name);
    if (typeof v === "string") for (const m of v.matchAll(/\{\{\s*var\.([A-Za-z0-9_]{1,11})\s*\}\}/g)) s.add(m[1]);
    return v;
  });
  return [...s].sort();
}

async function aucLoad(force) {
  if (!force && AUCX.run && Date.now() - AUCX.at < 60000) return AUCX.run;
  AUCX.at = Date.now();
  if (force) AUCX.zd.clear();
  return (AUCX.run = aucFill().catch(() => AUC));
}

async function aucFill() {
  const st = (await aucGet("/api/automation")) || {}, b = Array.isArray(st.blocks) ? st.blocks : null, has = (x) => !b || b.includes(x);
  const [file, zd, zg, bd, il, ip, is, am] = await Promise.all([
    aucGet("/api/automation/rules"),
    has("zb") ? aucGet("/api/zigbee/devices") : null,
    has("zb") ? aucGet("/api/zigbee/groups") : null,
    has("ble") ? aucGet("/api/ble/devices") : null,
    has("ir") ? aucGet("/api/ir/devices") : null,
    has("ir") ? aucGet("/api/ir/presets") : null,
    has("ir") ? aucGet("/api/ir/status") : null,
    has("ir") ? aucGet("/api/ir/ac_models") : null,
  ]);
  const A = { zb: [], grp: [], ble: [], irDev: [], irPre: [], irProto: [], bleProps: [], rules: [], vars: [] };
  A.bleProps = Array.isArray(st.bleProps) ? st.bleProps : [];
  A.rules = ((file && file.rules) || st.rules || []).map((r) => ({ id: r.id, name: r.name || "#" + r.id }));
  A.vars = aucVars(file);
  ((zd && zd.devices) || []).forEach((d) => {
    if (!d.ieee || d.coord || d.type === "coordinator") return;
    const man = d.manuf && !/^_/.test(d.manuf) ? d.manuf.split(/[ ,]/)[0] + " " : "";
    A.zb.push({ id: "0x" + d.ieee.replace(/^0x/i, "").toLowerCase(), name: d.name || d.model || d.ieee, sub: (man + (d.model || "")).trim(), online: d.online !== false && d.active !== false, group: false });
  });
  AUCX.grpX.clear();
  ((zg && zg.groups) || []).forEach((g) => {
    const id = "group_" + g.id, n = (g.members || []).length;
    AUCX.grpX.set(id, g);
    A.grp.push({ id, name: g.name || id, sub: aucF(typeof zbT !== "undefined" && zbT, "grp.members", { count: n, defaultValue: n + " devices" }) || n + " devices", group: true });
  });
  AUCX.blePv.clear();
  ((bd && bd.devices) || []).forEach((d) => {
    if (!d.mac || d.gone) return;
    AUCX.blePv.set(d.mac.toLowerCase(), d);
    A.ble.push({ id: d.mac, name: d.name || d.model || d.mac, sub: d.model || d.fmt || "", online: d.online !== false && d.enabled !== false });
  });
  const pre = Array.isArray(ip) ? ip : (ip && ip.presets) || [];
  A.irPre = pre.filter((p) => p && p.name).map((p) => ({ id: p.id, name: p.name }));
  const pn = new Map(A.irPre.map((p) => [p.id, p.name]));
  const s = (is && (is.status || is)) || {};
  A.irProto = [...new Set([].concat(s.protocols || [], s.dataProtocols || []))];
  const models = Array.isArray(am) ? am : [];
  for (const d0 of Array.isArray(il) ? il : (il && il.devices) || []) { // one after the other: each device is a file on the gateway
    const d = { ...d0, ...((await aucGet("/api/ir/device?id=" + d0.id)) || {}) };
    const keys = (d.keys || []).filter((k) => k && typeof k === "object" && k.k)
      .map((k) => ({ k: k.k, label: aucF(typeof irKeyName !== "undefined" && irKeyName, d, k.k) || k.name || aucHuman(k.k), preset: pn.get(k.preset) }));
    // IR command press / set (SCHEMA.md "ir" action with dev): an air conditioner offers what its model can do, a learned one what its keys hold
    let caps = null;
    if (d.kind === "ac" && d.model) caps = (models.find((m) => m.model === d.model) || {}).caps || null;
    else if (d.kind === "ac") {
      const k = keys.map((x) => x.k.split("/")), set = (i) => [...new Set(k.map((x) => x[i]).filter((x) => x && x !== "-"))];
      caps = { modes: ["off", ...set(0).filter((m) => m !== "off")], temps: set(1).map(Number).sort((a, b) => a - b), fans: set(2), swings: set(3) };
    }
    else if (d.kind === "fan") { // fan set (SCHEMA.md "ir" action): speeds s1..sN without a gap, osc when that key is learned
      let n = 0;
      while (keys.some((x) => x.k === "s" + (n + 1))) n++;
      caps = { speeds: n, osc: keys.some((x) => x.k === "osc"), power: keys.some((x) => x.k === "off" || x.k === "power") };
    }
    else if (d.kind === "lamp") { // lamp set: power, brightness and colour temperature 1..N (the fields of the device)
      const h = (k) => keys.some((x) => x.k === k);
      caps = { br: d.br || 0, ct: d.ct || 0, power: h("power") || (h("on") && h("off")) };
    }
    const ok = d.kind === "ac" ? !!(caps && caps.modes && caps.modes.length) : keys.length > 0;
    A.irDev.push({ id: d.id, name: d.name || "#" + d.id, kind: d.kind, keys: d.kind === "ac" ? [] : keys, caps, ok });
  }
  Object.assign(AUC, A);
  return AUC;
}

// ---- properties ----
const aucDev = (id) => { // zigbee device details, one request at a time, cached for the editor session
  const k = String(id).toLowerCase();
  if (!AUCX.zd.has(k)) {
    const p = (AUCX.q = AUCX.q.then(() => aucGet("/api/zigbee/device?ieee=" + k.replace(/^0x/, ""))));
    AUCX.zd.set(k, p);
    p.then((d) => { if (!d) AUCX.zd.delete(k); });
  }
  return AUCX.zd.get(k);
};
const aucDevNow = (id) => AUCX.zdv && AUCX.zdv.get(String(id).toLowerCase());

// one zigbee property: {key, ep, label, kind, unit, min, max, step, opts, words}
function aucZbProp(d, key, ep, o, w) {
  const st = d.state || {}, b = String(key).replace(/_\d+$/, ""), op = { ...(aucF(typeof zbOpt !== "undefined" && zbOpt, d, key) || {}), ...(o || {}) };
  const en = aucF(typeof zbEnum !== "undefined" && zbEnum, op.enum), v = st[key], bin = typeof ZB_BIN !== "undefined" && ZB_BIN[b];
  const p = { key, ep: ep || 1, label: aucF(typeof zbKey !== "undefined" && zbKey, key) || aucHuman(key), kind: "text" };
  if (b === "status") (p.kind = "bool"), (p.opts = w ? ["on", "off", "toggle"] : ["on", "off"]);
  else if (b === "color") p.kind = "color";
  else if (b === "cover") (p.kind = "enum"), (p.opts = w ? ["open", "close", "stop"] : en || ["open", "closed", "opening", "closing", "stopped"]);
  else if (b === "action" || b === "scene") (p.kind = "event"), (p.opts = en || []);
  else if (en && en.length) (p.kind = "enum"), (p.opts = en.map(String));
  else if (op.type === "binary" || op.type === "toggle" || bin || typeof v === "boolean") (p.kind = "bool"), (p.opts = [true, false]);
  else if (op.type === "number" || /^(level|colorTemperature|position|targetTemperature)$/.test(b) || typeof v === "number" || op.unit || op.min !== undefined) p.kind = "num";
  if (p.kind === "num") {
    const lim = { level: [0, 254], colorTemperature: [150, 500], position: [0, 100], targetTemperature: [5, 35] }[b];
    const l = lim ? aucF(typeof zbLim !== "undefined" && zbLim, d, key, lim[0], lim[1]) || { min: lim[0], max: lim[1] } : op.min !== undefined || op.max !== undefined ? { min: op.min, max: op.max } : null;
    if (l && isFinite(l.min)) p.min = +l.min;
    if (l && isFinite(l.max)) p.max = +l.max;
    if (op.step !== undefined) p.step = +op.step;
    const u = op.unit || (typeof ZB_UNITS !== "undefined" && ZB_UNITS[b]) || "";
    if (u) p.unit = u;
  }
  if (p.opts && p.kind !== "num") {
    p.words = {};
    p.opts.forEach((x) => (p.words[String(x)] = (aucF(typeof zbRead !== "undefined" && zbRead, d, key, x, op) || {}).t || aucHuman(String(x))));
  }
  return p;
}

function aucZbList(d, mode) {
  const m = aucF(typeof zbModel !== "undefined" && zbModel, d) || { ctl: [], sens: [], cfg: [] }, w = mode === "write", out = [], seen = new Set();
  const add = (k, ep, o) => { if (k && !seen.has(k) && k !== "linkQuality") { seen.add(k); out.push(aucZbProp(d, k, ep, o, w)); } };
  const ro = (k) => { const a = (aucF(typeof zbOpt !== "undefined" && zbOpt, d, k) || {}).access; return a === "r" || a === 1 || a === 5; };
  m.ctl.forEach((c) => {
    if (c.t === "thermostat") { if (!w) add(c.cur, c.ep); add(c.set, c.ep); add(c.mode, c.ep); if (!w) add(c.run, c.ep); return; }
    add(c.on && c.t !== "cover" ? c.on : null, c.ep);
    [c.lv, c.ct, c.co, c.cv, c.pos].forEach((k) => add(k, c.ep));
  });
  if (!w) m.sens.forEach((s) => add(s.k, (s.o && s.o.ep) || 1, s.o));
  m.cfg.forEach((c) => (!w || !ro(c.k)) && add(c.k, c.ep, c.o));
  if (!w) Object.keys(d.state || {}).forEach((k) => add(k, 1)); // state keys without an expose
  return out;
}

function aucBleList(id, mode) {
  const d = AUCX.blePv.get(String(id).toLowerCase());
  if (mode === "write") return d ? [{ key: "enabled", ep: 1, label: aucF(typeof bleT !== "undefined" && bleT, "enabled", { defaultValue: "Enabled" }) || "Enabled", kind: "bool", opts: [true, false], words: { true: "On", false: "Off" } }] : [];
  return ((d && d.vals) || []).map((v) => {
    const i = v.i || 1, kind = { num: "num", bin: "bool", event: "event" }[v.k] || "text";
    const p = { key: v.p + (i > 1 ? "_" + i : ""), ep: 1, label: aucF(typeof bleTitle !== "undefined" && bleTitle, v) || aucHuman(v.p) + (i > 1 ? " " + i : ""), kind, inst: i };
    const n = AUC.bleProps.indexOf(v.p);
    if (n > 0) p.prop = n;
    if (v.u) p.unit = v.u;
    if (kind === "bool") p.opts = [true, false];
    if (kind === "event") p.opts = AUC_BLE_EV.slice();
    if (p.opts) {
      p.words = {};
      p.opts.forEach((x) => (p.words[String(x)] = (aucF(typeof bleRead !== "undefined" && bleRead, { ...v, v: x }) || {}).t || aucHuman(String(x))));
    }
    return p;
  });
}

async function aucProps(id, mode) {
  try {
    mode = mode === "write" ? "write" : "read";
    if (!AUCX.run) await aucLoad();
    if (/^group_\d+$/.test(String(id))) {
      const g = AUCX.grpX.get(String(id));
      if (!g || mode === "read") return [];
      const ex = (g.exposes || []).filter((e) => e.access !== "r");
      return aucZbList({ exposes: ex, state: g.state || {}, descOptions: {}, ep: [] }, "write");
    }
    if (aucIsZb(id)) {
      const d = await aucDev(id);
      if (!d) return [];
      (AUCX.zdv = AUCX.zdv || new Map()).set(String(id).toLowerCase(), d);
      return aucZbList(d, mode);
    }
    if (aucIsMac(id)) return aucBleList(id, mode);
    return [];
  } catch {
    return [];
  }
}

function aucName(id) {
  if (id === undefined || id === null || id === "") return null;
  const s = String(id).toLowerCase();
  const f = [...AUC.zb, ...AUC.grp, ...AUC.ble].find((x) => String(x.id).toLowerCase() === s) || AUC.irDev.find((x) => String(x.id) === s) || AUC.irPre.find((x) => x.name === String(id));
  return f ? f.name : null;
}

function aucWord(id, key, value) {
  try {
    if (value === undefined || value === null) return "";
    if (aucIsZb(id) || /^group_\d+$/.test(String(id))) {
      const d = aucDevNow(id) || { state: {} };
      return (aucF(typeof zbRead !== "undefined" && zbRead, d, key, value, aucF(typeof zbOpt !== "undefined" && zbOpt, d, key) || {}) || {}).t ?? String(value);
    }
    if (aucIsMac(id)) {
      const d = AUCX.blePv.get(String(id).toLowerCase()), b = String(key).replace(/_\d+$/, ""), v = ((d && d.vals) || []).find((x) => x.p === b) || { p: b, k: typeof value === "boolean" ? "bin" : typeof value === "number" ? "num" : "text" };
      return (aucF(typeof bleRead !== "undefined" && bleRead, { ...v, v: value }) || {}).t ?? String(value);
    }
  } catch {}
  return String(value);
}
