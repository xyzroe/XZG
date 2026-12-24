// /zigbee: local Zigbee coordinator (https://github.com/xyzroe/xzg_zigbee_coordinator/blob/main/docs/ZIGBEE_INTERFACES.md §4, §6). REST = /api/zigbee/*, live data = /events
// SSE (zb_status, zb_device, zb_state, zb_event, zb_permit). Called from functions.js: zigbeeInit, zigbeeStop,
// zigbeeSse. Mock without hardware: node tools/web/devserver.mjs mock-zigbee 3000  ->  http://localhost:3000/zigbee

const ZB_API = "/api/zigbee/";
const ZB_DEV_FIELDS = ["zbPort", "zbAdapter", "zbUrl", "zbBaud", "zbChannel", "zbLibUrl", "zbMaxDev"];
const ZB = { live: false, devs: new Map(), status: null, cfg: null, poll: null, tick: null, open: null, tab: "state", cat: "", listAt: 0, vis: new Set(), drag: 0,
  permit: { left: 0, at: 0, total: 1 }, map: null, mapPos: {}, mapSim: null };
const zbT = (k, opt) => i18next.t("p.zb." + k, opt);

async function zbFetch(path, body) {
  const init = body === undefined ? { cache: "no-store" } : { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) };
  const r = await fetch(ZB_API + path, init);
  let data = null;
  try {
    data = await r.json();
  } catch {
    /* not JSON */
  }
  if (!r.ok) {
    const e = new Error((data && data.error) || r.statusText || "failed");
    e.status = r.status;
    throw e;
  }
  return data;
}

function zbError(e) {
  if (!e || e.status === 401) return; // 401: the global fetch wrapper goes to the login page
  zbMsg(zbT("err." + e.message, { defaultValue: e.message || zbT("err.failed") }), true);
}

// ---- menu entry: only firmware that serves /api/zigbee gets the tab (404 = old image / not built in) ----
async function zigbeeNavProbe() {
  const li = document.getElementById("navZigbee");
  if (!li) return; // probe on /zigbee too: client-side navigation never re-runs this, the tab must not stay hidden
  try {
    const r = await fetch(ZB_API + "status", { cache: "no-store" });
    li.hidden = r.status === 404 || r.status === 501;
  } catch {
    setTimeout(zigbeeNavProbe, 5000); // device rebooting / briefly unreachable: retry instead of leaving the tab hidden
  }
}

// ---- status card ----
function zbNotice(text) {
  $("#zbNotice").prop("hidden", !text);
  if (text) $("#zbNoticeText").text(text);
}

// library URL without a usable index.json (twice or more in a row): say so and offer the default library
function zbLibNotice(lib) {
  if (!(lib.fails > 1)) return;
  const def = (ZB.cfg || {}).zbLibDef, url = lib.url || (ZB.cfg || {}).zbLibUrl || "";
  zbNotice(zbT("st.libBad", { u: url, e: lib.http ? "HTTP " + lib.http : zbT("st.libNoAnswer"), interpolation: { escapeValue: false } })); // set as text
  if (!def || def === url) return;
  $("<button type='button' class='btn btn-sm btn-warning ms-2'></button>").text(zbT("st.libUseDef")).on("click", () => {
    $("#zbLibUrl").val(def);
    $("#zbCfgForm").trigger("submit");
  }).appendTo("#zbNoticeText");
}

function zbPaintStatus() {
  const s = ZB.status;
  if (!s) return;
  const cls = { up: "success", starting: "warning", down: "danger", error: "danger" }[s.state] || "secondary";
  $("#zbState").text(zbT("st.s." + s.state, { defaultValue: s.state || "—" })).attr("class", "badge rounded-pill text-bg-" + cls);
  zbNotice(s.storage === "full" || s.storage === "noCache" ? zbT("st.fs." + s.storage) : 0);
  if (s.storage !== "full") zbLibNotice(s.lib || {});
  $("#zbPermitBtn").prop("disabled", s.state !== "up");
  if (ZB.live) (zbRender(), ZB.open === "coord" && ZB.tab === "coord" && zbSetHtml(document.getElementById("zbDetailBody"), zbCoordHtml()));
}

async function zbLoadStatus() {
  try {
    ZB.status = await zbFetch("status");
    zbLoadClusterNames();
    zbNotice(0);
    zbPaintStatus();
    if (ZB.status.permitJoin > 0) zbPermitSet(ZB.status.permitJoin);
  } catch (e) {
    ZB.status = null;
    zbNotice(zbT({ 409: "err.disabled", 404: "err.unsupported", 501: "err.unsupported", 503: "err.notReady" }[e.status] || "err.unreachable"));
    $("#zbPermitBtn").prop("disabled", true);
    $("#zbState").attr("class", "badge rounded-pill text-bg-secondary").text("—");
  }
}

// ---- permit join: seconds left, counted locally between the zb_permit events ----
function zbPermitSet(left) {
  if (left > ZB.permit.left) ZB.permit.total = left || 1;
  ZB.permit.left = left;
  ZB.permit.at = Date.now();
  zbPermitPaint();
}

function zbPermitLeft() {
  return Math.max(0, Math.round(ZB.permit.left - (Date.now() - ZB.permit.at) / 1000));
}

function zbPermitPaint() {
  const left = zbPermitLeft();
  if (ZB.permit.left > 0 && left === 0) ZB.permit.left = 0;
  const open = left > 0;
  $(".zb-permit").prop("hidden", !open);
  $("#zbPermitBar").css("width", Math.min(100, (left / (ZB.permit.total || 1)) * 100) + "%");
  $("#zbPermitLeft").text(open ? zbT("pj.left", { n: left }) : zbT("pj.closed"));
  $("#zbPermitBtn").text(open ? zbT("pj.stop") : zbT("pj.btn"));
  $("#zbPermitTime").prop("hidden", open);
  $("#zbPermitBtn").toggleClass("btn-primary", open).toggleClass("btn-outline-primary", !open);
  $("#zbEmptyPj").text(open ? zbT("pj.stop") : zbT("pj.btn"));
}

async function zbPermit() {
  const open = ZB.permit.left > 0;
  const btn = $("#zbPermitBtn").prop("disabled", true);
  try {
    const r = await zbFetch("permit_join", { time: open ? 0 : +$("#zbPermitTime").val(), ieee: null });
    zbPermitSet(open ? 0 : r.permitJoin ?? +$("#zbPermitTime").val());
  } catch (e) {
    zbError(e);
  }
  btn.prop("disabled", !(ZB.status && ZB.status.state === "up"));
}


// ---- device model: what a device can do, from its exposes, state and description options ----
const zbEsc = (s) => String(s ?? "").replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);
const zbHex = (n, w = 4) => "0x" + Number(n).toString(16).padStart(w, "0");
let ZB_CL = { 0: "Basic", 1: "Power", 3: "Identify", 4: "Groups", 5: "Scenes", 6: "On/Off", 8: "Level", 10: "Time", 25: "OTA", 33: "GreenPower",
  0x101: "DoorLock", 0x102: "Cover", 0x201: "Thermostat", 0x300: "Color", 0x400: "Illuminance", 0x402: "Temperature", 0x403: "Pressure",
  0x405: "Humidity", 0x406: "Occupancy", 0x500: "IAS Zone", 0x702: "Metering", 0xb04: "Electrical", 0xef00: "Tuya", 0xfcc0: "Lumi" };
// Full name catalog comes from the component (GET lib without a query); the map above stays as the fallback until it arrives.
let zbClLoaded = false;
async function zbLoadClusterNames() {
  if (zbClLoaded) return;
  try {
    const j = await zbFetch("lib");
    if (j && j.clusters) {
      ZB_CL = Object.assign({}, ZB_CL, j.clusters);
      zbClLoaded = true;
    }
  } catch {
    /* older component without the catalog: keep the built-in names */
  }
}
const zbCl = (c) => (ZB_CL[c] ? ZB_CL[c] + " " : "") + "(" + zbHex(c) + ")";
const zbVal = (v) => (typeof v === "number" ? String(Math.round(v * 100) / 100) : v == null ? "—" : typeof v === "object" ? JSON.stringify(v) : String(v));

function zbAgo(ts) {
  if (!ts) return zbT("dev.never");
  const s = Math.max(0, Math.floor(Date.now() / 1000) - ts);
  if (s < 5) return zbT("dev.now");
  const [u, n] = s < 60 ? ["s", 1] : s < 3600 ? ["min", 60] : s < 86400 ? ["h", 3600] : ["d", 86400], t = Math.floor(s / n) + " " + zbT("ui.u." + u);
  return zbT("dev.ago", { t });
}

function zbCoordRow() {
  const s = ZB.status || {};
  return { ieee: s.ieee || "", nwk: "0000", name: zbT("dev.coordName"), type: "coordinator", manuf: s.adapter || "", model: s.fw || "", online: s.state === "up", coord: true };
}

// fallback units by state key (base without "_<ep>"), used when the device has no expose for the key
const ZB_UNITS = { temperature: "°C", targetTemperature: "°C", humidity: "%", moisture: "%", pressure: "kPa", illuminance: "lx", co2: "ppm", battery: "%", voltage: "V",
  current: "A", power: "W", energy: "kWh", pm1: "µg/m³", pm10: "µg/m³", pm25: "µg/m³", voc: "ppb", formaldehyde: "mg/m³", position: "%" };
const ZB_PRIO = ["waterLeak", "smoke", "gas", "carbonMonoxide", "alarm", "sos", "action", "contact", "occupancy", "motion", "presenceStatus", "temperature", "humidity", "co2", "pm25", "voc",
  "moisture", "pressure", "illuminance", "power", "energy", "current", "voltage"];
// true / false text (p.zb.ui.v.*), 1 = alarm when true
const ZB_BIN = { contact: ["open", "closed"], windowOpen: ["open", "closed"], occupancy: ["motion", "clear"], motion: ["motion", "clear"], vibration: ["detected", "clear"],
  waterLeak: ["leak", "dry", 1], smoke: ["detected", "clear", 1], gas: ["detected", "clear", 1], carbonMonoxide: ["detected", "clear", 1], alarm: ["alarm", "clear", 1],
  sos: ["alarm", "clear", 1], tamper: ["detected", "clear", 1], fault: ["yes", "no", 1], batteryLow: ["yes", "no", 1] };
const ZB_COMP = ["switch", "light", "cover", "lock", "thermostat"];
const zbBase = (k) => k.replace(/_\d+$/, "");
const zbSuf = (k) => (/_(\d+)$/.exec(k) || [])[1] || "";
const zbOn = (v) => v === "on" || v === true || v === 1;
const zbHas = (o, k) => o[k] !== undefined && o[k] !== null;
const zbUi = (k, o) => zbT("ui." + k, o);
const zbHuman = (k) => (k = k.replace(/([a-z\d])([A-Z])/g, "$1 $2").replace(/_/g, " ").toLowerCase()).charAt(0).toUpperCase() + k.slice(1);
const zbKey = (k) => zbT("k." + zbBase(k), { defaultValue: zbHuman(zbBase(k)) }) + (zbSuf(k) ? " " + zbSuf(k) : "");

function zbOpt(d, k) {
  const o = d.descOptions || {}, v = o[k] ?? o[zbBase(k)];
  return v && typeof v === "object" && !Array.isArray(v) ? v : {};
}
const zbEnum = (e) => (Array.isArray(e) ? e : e && typeof e === "object" ? Object.values(e) : null); // the library has lists and {"0":"off"} maps

function zbModel(d) {
  const st = d.state || {}, dop = d.descOptions || {}, ctl = [], sens = [], cfg = [];
  let ex = d.exposes || [];
  const has = (ep, c) => (d.ep || []).some((e) => e.ep === ep && (e.in || []).includes(c));
  if (!ex.length) // no description: the state keys tell what there is
    ex = Object.keys(st).map((k) => {
      const b = zbBase(k), n = zbSuf(k), t = { status: "switch", cover: "cover", targetTemperature: "thermostat" }[b];
      return /^(level|color|colorTemperature|position|systemMode|running)$/.test(b) ? null : { name: b, key: k, ep: +n || ((d.ep || [])[0] || {}).ep || 1, type: t && b === "status" && zbHas(st, k.replace("status", "level")) ? "light" : t };
    }).filter(Boolean);
  ex.forEach((e) => {
    const key = e.key || e.name, b = zbBase(e.name), n = zbSuf(key), o = { ...zbOpt(d, key), ...e };
    const t = ZB_COMP.includes(b) ? b : ZB_COMP.includes(o.type) ? o.type : "";
    const sk = (x) => (n && (zbHas(st, x + "_" + n) || !zbHas(st, x)) ? x + "_" + n : x);
    if (key === "linkQuality" || b === "thermostatProgram") return;
    if (t) {
      const c = { t, ep: e.ep || 1, n, on: sk("status") };
      if (t === "light") {
        const lo = [].concat(Array.isArray(dop["light_" + n]) ? dop["light_" + n] : Array.isArray(dop.light) ? dop.light : []);
        if (zbHas(st, sk("level")) || lo.includes("level") || has(c.ep, 8)) c.lv = sk("level");
        if (zbHas(st, sk("colorTemperature")) || lo.includes("colorTemperature") || dop["colorTemperature" + (n && "_" + n)]) c.ct = sk("colorTemperature");
        if (zbHas(st, sk("color")) || lo.includes("color")) c.co = sk("color");
      } else if (t === "cover") (c.cv = sk("cover")), (c.pos = sk("position"));
      else if (t === "thermostat") (c.cur = sk("temperature")), (c.set = sk("targetTemperature")), (c.mode = sk("systemMode")), (c.run = sk("running"));
      else if (t === "lock") c.valve = dop[b] === "valve" || /valve/i.test((d.desc || {}).text || "");
      if (!ctl.some((x) => x.t === t && x.on === c.on && x.ep === c.ep)) ctl.push(c);
    } else if (/^(toggle|number|select|button|time)$/.test(o.type)) {
      if (!/^(level|colorTemperature)$/.test(b) || !(d.exposes || []).some((x) => x.type === "light" || zbBase(x.name) === "light")) cfg.push({ k: key, ep: e.ep || 1, o });
    } else if (!(ctl.some((c) => c.cur === key))) sens.push({ k: key, o });
  });
  const pr = (s) => ((s = ZB_PRIO.indexOf(zbBase(s.k))) < 0 ? 99 : s);
  sens.sort((a, b) => pr(a) - pr(b));
  return { ctl, sens: sens.filter((s) => !ctl.some((c) => c.cur === s.k || c.pos === s.k)), cfg, kind: zbKind(d, ctl, sens) };
}

function zbKind(d, ctl, sens) {
  const h = (...k) => k.some((x) => sens.some((s) => zbBase(s.k) === x)), c = (t) => ctl.some((x) => x.t === t), txt = ((d.desc || {}).text || "") + " " + (d.model || "");
  if (c("light")) return "light";
  if (c("cover")) return "cover";
  if (c("thermostat")) return "climate";
  if (c("lock")) return ctl.some((x) => x.valve) ? "valve" : "lock";
  if (c("switch")) return h("power", "energy") || (d.descOptions || {}).switch === "outlet" || /plug|outlet|socket/i.test(txt) ? "plug" : "switch";
  if (h("waterLeak")) return "leak";
  if (h("smoke", "gas", "carbonMonoxide")) return "smoke";
  if (h("contact")) return "door";
  if (h("occupancy", "motion", "presenceStatus")) return "motion";
  if (h("action", "scene")) return "remote";
  if (h("co2", "voc", "pm25", "pm10", "formaldehyde")) return "air";
  if (h("temperature", "humidity", "pressure")) return "climateS";
  return sens.length ? "sensor" : d.type === "router" ? "router" : "other";
}
// filter chips: kind -> group
const ZB_CAT = { light: "light", switch: "power", plug: "power", valve: "power", lock: "power", cover: "cover", climate: "climate", remote: "remote", router: "other", other: "other" };
const zbCat = (k) => ZB_CAT[k] || "sensor";

// value as the user reads it: {t: text, u: unit, a: alarm}
function zbRead(d, k, v, o = {}) {
  const b = zbBase(k), bin = ZB_BIN[b];
  if (v == null || v === "") return { t: "—", u: "" };
  if (typeof v === "boolean" || (bin && (v === "on" || v === "off"))) {
    const y = zbOn(v), w = bin || ["yes", "no"];
    return { t: zbUi("v." + w[y ? 0 : 1]), u: "", a: y && !!w[2] };
  }
  if (typeof v === "number") {
    const u = o.unit || ZB_UNITS[b] || "", dg = { "%": 0, lx: 0, ppm: 0, ppb: 0, "°C": 1, W: 1 }[u] ?? (u === "V" && v >= 50 ? 0 : 2);
    let t = v.toFixed(dg).replace(/(\.\d*?)0+$/, "$1").replace(/\.$/, "");
    try { t = v.toLocaleString(i18next.language, { maximumFractionDigits: dg }); } catch { /* keep t */ }
    return { t, u };
  }
  if (typeof v === "object") return { t: JSON.stringify(v), u: "" };
  return { t: /^\w+$/.test(v) ? zbUi("v." + v, { defaultValue: zbHuman(v) }) : String(v), u: "" };
}

// ---- icons (24x24, stroke) ----
const ZB_I = {
  light: '<path d="M9 18h6M10 21h4M8.5 15c-1.8-1.3-3-3.2-3-5.5a6.5 6.5 0 0 1 13 0c0 2.3-1.2 4.2-3 5.5z"/>',
  switch: '<rect x="4" y="3" width="16" height="18" rx="3"/><path d="M12 7v10M9 7h6v10H9z"/>',
  plug: '<path d="M9 3v5M15 3v5M6 8h12v3a6 6 0 0 1-12 0zM12 17v4"/>',
  cover: '<path d="M3 4h18M5 4v13M19 4v13M5 8h14M5 12h14M5 16h14M12 16v4"/>',
  climate: '<path d="M10 13.5V5a2 2 0 0 1 4 0v8.5a4 4 0 1 1-4 0zM12 9v7M18 5h3M18 9h2"/>',
  lock: '<rect x="5" y="11" width="14" height="10" rx="2"/><path d="M8 11V7a4 4 0 0 1 8 0v4M12 15v2"/>',
  valve: '<path d="M3 13h18v5H3zM12 13V7M8 7h8M12 7V4"/>',
  leak: '<path d="M12 3c3.5 4.5 6 7.3 6 11a6 6 0 0 1-12 0c0-3.7 2.5-6.5 6-11zM9 15a3 3 0 0 0 3 3"/>',
  smoke: '<path d="M4 9a8 3 0 0 1 16 0v2H4zM7 15c2-1.5 3 1.5 5 0s3 1.5 5 0M7 19c2-1.5 3 1.5 5 0s3 1.5 5 0"/>',
  door: '<path d="M4 21h16M6 21V4l9-1v18M15 5h3v16M12 12v1"/>',
  motion: '<circle cx="12" cy="5" r="2"/><path d="M12 8v6M12 10l4 2M12 10l-4 2M12 14l3 6M12 14l-3 6M20 7a8 8 0 0 1 0 8M4 7a8 8 0 0 0 0 8"/>',
  remote: '<rect x="7" y="2.5" width="10" height="19" rx="3"/><circle cx="12" cy="8" r="2"/><path d="M11 14h2M11 17h2"/>',
  air: '<path d="M3 9h11a3 3 0 1 0-3-3M3 13h15a3 3 0 1 1-3 3M3 17h7a2 2 0 1 1-2 2"/>',
  climateS: '<path d="M8 13.5V5a2 2 0 0 1 4 0v8.5a4 4 0 1 1-4 0zM10 9v7M18 6c1.5 2 2.5 3.2 2.5 4.7a2.5 2.5 0 0 1-5 0C15.5 9.2 16.5 8 18 6z"/>',
  sensor: '<circle cx="12" cy="12" r="3"/><path d="M7 7a7 7 0 0 0 0 10M17 7a7 7 0 0 1 0 10M4 4a11 11 0 0 0 0 16M20 4a11 11 0 0 1 0 16"/>',
  router: '<rect x="3" y="14" width="18" height="6" rx="2"/><path d="M7 17h.01M11 17h.01M12 14v-4M9 7.5a4 4 0 0 1 6 0M6.5 5a8 8 0 0 1 11 0"/>',
  other: '<rect x="5" y="5" width="14" height="14" rx="3"/><path d="M9.5 10a2.5 2.5 0 1 1 3.5 2.3c-.7.3-1 .8-1 1.5M12 16h.01"/>',
  bat: '<rect x="3" y="7" width="16" height="10" rx="2"/><path d="M21.5 11v2M6 10v4M9 10v4"/>', power: '<path d="M13 3 5 14h6l-1 7 8-11h-6z"/>', sun: '<circle cx="12" cy="12" r="4"/><path d="M12 3v2M12 19v2M3 12h2M19 12h2M5.6 5.6 7 7M17 17l1.4 1.4M5.6 18.4 7 17M17 7l1.4-1.4"/>',
  up: '<path d="m6 14 6-6 6 6"/>', down: '<path d="m6 10 6 6 6-6"/>', stop: '<rect x="7" y="7" width="10" height="10" rx="1"/>', x: '<path d="M6 6l12 12M18 6 6 18"/>', net: '<circle cx="12" cy="12" r="2.5"/><circle cx="5" cy="5" r="2"/><circle cx="19" cy="6" r="2"/><circle cx="17" cy="19" r="2"/><path d="m6.5 6.5 3.7 3.7M17.3 7.3l-3.4 3M13 14.3l3 3"/>' };
const zbI = (n, c = "") => '<svg class="zc-i ' + c + '" viewBox="0 0 24 24" aria-hidden="true">' + (ZB_I[n] || ZB_I.sensor) + "</svg>";
const ZB_KI = { battery: "bat", batteryLow: "bat", temperature: "climate", floorTemperature: "climate", humidity: "leak", moisture: "leak", waterLeak: "leak", illuminance: "sun", occupancy: "motion", motion: "motion", contact: "door", windowOpen: "door",
  smoke: "smoke", gas: "smoke", power: "power", energy: "power", current: "power", voltage: "power", action: "remote", co2: "air", voc: "air", pm25: "air", pm10: "air", pressure: "air" };

// ---- pictures: zigbee2mqtt.io, loaded by the browser (never through the gateway); js/zbimg.js maps library models to their names ----
const ZB_PIC = "https://www.zigbee2mqtt.io/images/devices/";
const ZP = { map: null, net: 0, fail: 0, wait: [], busy: false, bad: null }; // net: 0 unknown, 1 reachable, -1 not reachable (10 min)
const zbStore = (s, k, v) => { try { return v === undefined ? s.getItem(k) : s.setItem(k, v); } catch { return null; } };
const zbPicsOn = () => zbStore(localStorage, "zbPics") !== "0";
function zbPicLoad() {
  if (ZP.map || !zbPicsOn()) return;
  ZP.map = {};
  try { ZP.bad = JSON.parse(zbStore(localStorage, "zbNoPic") || "{}"); } catch { ZP.bad = {}; }
  if (Date.now() - (+zbStore(sessionStorage, "zbNoNet") || 0) < 6e5) ZP.net = -1;
  const s = document.createElement("script");
  s.src = "/js/zbimg.js";
  s.onload = () => {
    (window.ZB_IMG || "").split(";").forEach((l) => { const i = l.indexOf(":"); l.slice(i + 1).split(",").forEach((k) => (ZP.map[k] = l.slice(0, i))); });
    ZP.ok = true;
    if (ZB.live) zbRender(), ZB.open && zbDlgHead();
  };
  document.head.appendChild(s);
}
function zbPicName(d) {
  if (!ZP.ok || !zbPicsOn() || d.coord || !d.model) return "";
  let n = ZP.map[d.manuf];
  if (!/^_T/.test(d.manuf || "") || n === undefined) n = ZP.map[d.model];
  if (n === undefined) n = /^[\w.-]*\d[\w.-]*$/.test(d.model) && !/^TS0/.test(d.model) ? d.model : ""; // the usual case: the model id is the picture name
  return n && Date.now() - (ZP.bad[n] || 0) > 7 * 864e5 ? n : "";
}
function zbPicFill(root) {
  root.querySelectorAll(".zc-pic[data-img]:not([data-done])").forEach((el) => {
    el.dataset.done = 1;
    if (el.dataset.img) ZP.wait.push(el);
  });
  zbPicNext();
}
function zbPicNext() {
  if (ZP.net < 0) return void (ZP.wait = []);
  if (!ZP.net && ZP.busy) return; // the first picture finds out whether there is internet
  const el = ZP.wait.shift();
  if (!el) return;
  if (!el.isConnected) return zbPicNext();
  const n = el.dataset.img, im = new Image();
  im.alt = "";
  im.decoding = "async";
  im.referrerPolicy = "no-referrer";
  if (ZP.net) im.loading = "lazy";
  ZP.busy = true;
  im.onload = () => { el.classList.add("ok"); ZP.net = 1; ZP.busy = false; zbPicNext(); };
  im.onerror = () => {
    im.remove();
    ZP.busy = false;
    if (ZP.net) (ZP.bad[n] = Date.now()), zbStore(localStorage, "zbNoPic", JSON.stringify(ZP.bad));
    else if (++ZP.fail > 1) (ZP.net = -1), zbStore(sessionStorage, "zbNoNet", Date.now());
    zbPicNext();
  };
  im.src = ZB_PIC + encodeURIComponent(n) + ".png";
  el.appendChild(im);
  if (ZP.net) zbPicNext();
}

// ---- controls (cards and detail): every input carries the full state key and the endpoint of its expose ----
const zbPend = (d, ...k) => (k.some((x) => x && d.pend && d.pend[x]) ? " zc-pend" : "");
const zbAt = (c, k) => ' data-key="' + zbEsc(k) + '" data-ep="' + c.ep + '"';
function zbSwitch(d, c, k, label) {
  return '<span class="form-check form-switch zc-sw' + zbPend(d, k) + '"><input class="form-check-input zb-set" type="checkbox" role="switch" aria-label="' + zbEsc(label) + '"' + zbAt(c, k) + (zbOn((d.state || {})[k]) ? " checked" : "") + "></span>";
}
function zbRange(d, c, k, o) {
  const v = Math.max(o.min, Math.min(o.max, +(d.state || {})[k] || o.min));
  return '<div class="zc-row' + zbPend(d, k) + '">' + zbI(o.i, "dim") + '<input type="range" class="zb-set zc-r ' + (o.c || "") + '" aria-label="' + zbEsc(zbKey(k)) + '"' + zbAt(c, k) + ' min="' + o.min + '" max="' + o.max + '" data-u="' + o.u +
    '" value="' + v + '" style="--p:' + (((v - o.min) / (o.max - o.min || 1)) * 100).toFixed(1) + '%"><output>' + zbRangeText(o.u, v, o.max) + "</output></div>";
}
const zbRangeText = (u, v, max) => (u === "K" ? Math.round(1e4 / v) * 100 + " K" : u === "l" ? Math.max(1, Math.round((v / max) * 100)) + " %" : v + " %");
const zbChan = (d, c) => (c.n ? zbKey(c.t + "_" + c.n) : zbKey(c.t));
const zbLim = (d, k, a, b) => { const o = zbOpt(d, k); return { min: +(o.min ?? a), max: +(o.max ?? b) }; };

function zbCtlHtml(d, c, quick) {
  const st = d.state || {}, on = zbOn(st[c.on]);
  let h = "";
  if (/switch|light|lock/.test(c.t) && !quick)
    h += '<div class="zc-row"><span class="zc-l">' + zbEsc(zbChan(d, c)) + "</span>" + (zbHas(st, c.on) ? '<span class="zc-dim">' + zbUi("v." + (c.t === "lock" ? (on ? "open" : "closed") : on ? "on" : "off")) + "</span>" : "") + zbSwitch(d, c, c.on, zbChan(d, c)) + "</div>";
  if (c.lv) h += zbRange(d, c, c.lv, { ...zbLim(d, c.lv, 1, 254), i: "sun", u: "l" });
  if (c.ct) h += zbRange(d, c, c.ct, { ...zbLim(d, c.ct, 153, 500), i: "climate", u: "K", c: "zc-ct" });
  if (c.co) {
    const v = Array.isArray(st[c.co]) ? st[c.co] : [255, 255, 255];
    h += '<div class="zc-row' + zbPend(d, c.co) + '"><span class="zc-l">' + zbKey("color") + '</span><input type="color" class="zb-set zc-co" aria-label="' + zbKey("color") + '"' + zbAt(c, c.co) + ' value="#' + v.map((x) => Math.round(x).toString(16).padStart(2, "0")).join("") + '"></div>';
  }
  if (c.t === "cover") {
    const b = (v, i) => '<button type="button" class="zc-b zb-cmd" data-v="' + v + '"' + zbAt(c, c.cv) + ' title="' + zbUi("c." + v) + '" aria-label="' + zbUi("c." + v) + '">' + zbI(i) + "</button>";
    h += '<div class="zc-row zc-bs' + zbPend(d, c.cv) + '">' + (c.n ? '<span class="zc-l">' + zbEsc(zbChan(d, c)) + "</span>" : "") + b("open", "up") + b("stop", "stop") + b("close", "down") + "</div>";
    if (zbHas(st, c.pos)) h += zbRange(d, c, c.pos, { min: 0, max: 100, i: "cover", u: "%" });
  }
  if (c.t === "thermostat") {
    const sp = st[c.set], b = (s, t) => '<button type="button" class="zc-b zb-step" data-v="' + s + '"' + zbAt(c, c.set) + ' aria-label="' + zbUi("c." + (s > 0 ? "warmer" : "cooler")) + '">' + t + "</button>";
    const en = zbEnum(zbOpt(d, c.mode).enum) || ["off", "heat", "cool", "auto"], m = st[c.mode];
    h += '<div class="zc-row zc-th"><span class="zc-big">' + zbRead(d, "temperature", st[c.cur]).t + "<small>°C</small>" + (st[c.run] ? '<i class="zc-heat" title="' + zbUi("c.running") + '"></i>' : "") + '</span><span class="zc-sp' + zbPend(d, c.set) + '">' +
      b(-0.5, "−") + "<b>" + zbRead(d, "temperature", sp).t + "°</b>" + b(0.5, "+") + "</span></div>";
    if (zbHas(st, c.mode) || zbOpt(d, c.mode).enum) h += '<div class="zc-row' + zbPend(d, c.mode) + '"><span class="zc-l">' + zbKey("systemMode") + "</span>" + zbSelect(d, c, c.mode, m && !en.includes(m) ? [m, ...en] : en) + "</div>";
  }
  return h;
}
function zbSelect(d, c, k, en) {
  const v = (d.state || {})[k];
  return '<select class="form-select form-select-sm w-auto zb-set"' + zbAt(c, k) + ' aria-label="' + zbEsc(zbKey(k)) + '">' + (en.some((o) => String(o) === String(v)) ? "" : '<option value="" selected disabled>—</option>') +
    en.map((o) => '<option value="' + zbEsc(o) + '"' + (String(o) === String(v) ? " selected" : "") + ">" + zbEsc(zbRead(d, "", String(o)).t) + "</option>").join("") + "</select>";
}
function zbTile(d, s) {
  const r = zbRead(d, s.k, (d.state || {})[s.k], s.o);
  return '<div class="zc-t' + (r.a ? " bad" : "") + '" title="' + zbEsc(zbKey(s.k)) + '">' + zbI(ZB_KI[zbBase(s.k)] || "sensor", "dim") + "<span><b>" + zbEsc(r.t) + (r.u ? " <small>" + zbEsc(r.u) + "</small>" : "") + "</b><em>" + zbEsc(zbKey(s.k)) + "</em></span></div>";
}

// ---- cards ----
function zbBat(d) {
  const st = d.state || {}, b = st.battery, low = st.batteryLow === true || (typeof b === "number" && b < 15);
  // battery icon: battery powered (Basic 0x0007 = 3), battery backup (bit7) or power not known yet but battery values. A mains/DC
  // device (ZigUSB C6: DC, IAS batteryLow=false) does not get it just because it has battery attributes; only a warning shows.
  const bat = d.power === "battery" || d.batteryBackup === true || ((!d.power || d.power === "unknown") && (zbHas(st, "battery") || zbHas(st, "batteryLow")));
  if (!bat && !low) return "";
  const n = typeof b === "number" ? Math.round(b) : null;
  return '<span class="zc-bat' + (low ? " bad" : "") + '" title="' + zbEsc(n != null ? zbT("dev.pwrBattery", { n }) : zbT("dev.battery")) + '"><svg viewBox="0 0 26 14"><rect x="1" y="1" width="21" height="12" rx="3"/><path d="M24.5 5v4"/>' +
    (n != null || low ? '<rect class="f" x="3.5" y="3.5" height="7" rx="1" width="' + (16 * Math.max(6, Math.min(100, n ?? 8)) / 100).toFixed(1) + '"/>' : "") + "</svg>" + (n != null ? n + "%" : "") + "</span>";
}
function zbSig(d) {
  const q = d.lqi || 0, n = q >= 150 ? 4 : q >= 100 ? 3 : q >= 50 ? 2 : q > 0 ? 1 : 0;
  return '<span class="zc-sig s' + n + '" title="LQI ' + q + ' / 255"><i></i><i></i><i></i><i></i> ' + (q || "—") + "</span>";
}
const zbName = (d) => d.name || d.model || d.ieee;
const zbSub = (d) => (d.desc && d.desc.text) || [/^_T/.test(d.manuf || "") ? "Tuya" : d.manuf, d.model].filter(Boolean).join(" ") || zbUi("unknown");
const zbPicHtml = (d, k) => { const n = zbPicName(d); return '<span class="zc-pic" data-keep="' + k + "|" + zbEsc(n) + '" data-img="' + zbEsc(n) + '">' + zbI(k) + "</span>"; };
const ZB_IV = ["new", "nodeDesc", "activeEp", "simpleDesc", "basic", "library", "bindReport", "done"];

// zb_ota: per-card progress ring (wait_query/transfer/verify), tick/cross for 5 s after done/failed
const zbRg = new Map();
const zbRingHtml = (k) => { const r = zbRg.get(k); return '<span class="zc-ota' + (r ? "" : " d-none") + (r && r.e ? (r.bad ? " bad" : " ok") : "") + '"' + (r ? ' role="img" title="' + zbEsc(zbOtaT(r.e ? (r.bad ? "state.failed" : "state.done") : "ring")) + '" aria-label="' + zbEsc(zbOtaT(r.e ? (r.bad ? "state.failed" : "state.done") : "ring")) + '"' : "") + '>' + (r ? (r.e || '<svg viewBox="0 0 36 36"><circle r="16" cx="18" cy="18" pathLength="100"/><circle r="16" cx="18" cy="18" pathLength="100" stroke-dasharray="' + r.p + ' 100"/></svg>') : "") + "</span>"; };
function zbRing(x) {
  if (!x || !x.ieee) return;
  const k = x.ieee, st = x.state, e = st === "done" ? "\u2713" : st === "failed" ? "\u2715" : "";
  if (/^(wait_query|transfer|verify)$/.test(st)) zbRg.set(k, { p: Math.max(0, Math.min(100, x.pct | 0)) });
  else if (e) { const r = { e, bad: st === "failed", t: setTimeout(() => (zbRg.get(k) === r && zbRg.delete(k), zbRingPut(k)), 5000) }; clearTimeout((zbRg.get(k) || {}).t); zbRg.set(k, r); }
  else zbRg.delete(k);
  zbRingPut(k);
}
function zbRingPut(k) {
  const c = document.querySelector('.zc[data-ieee="' + k + '"] .zc-ota'), t = document.createElement("div");
  if (!c) return;
  t.innerHTML = zbRingHtml(k);
  zbMorph(c, t.firstChild);
}
function zbCardHtml(d) {
  const m = (d.m = zbModel(d)), off = d.online === false, one = m.ctl.filter((c) => /switch|light|lock/.test(c.t)), q = one.length === 1 ? one[0] : null;
  const isOn = m.ctl.some((c) => /switch|light/.test(c.t) && zbOn((d.state || {})[c.on])), iv = d.interview && d.interview !== "done";
  let b = "";
  if (d.interview === "failed") b = '<div class="zc-note bad">' + zbUi("ivFail") + '</div><button type="button" class="btn btn-sm btn-outline-primary zb-retry">' + zbUi("retry") + "</button>";
  else if (iv) {
    const i = Math.max(0, ZB_IV.indexOf(d.interview)) + 1;
    b = '<div class="zc-note">' + zbUi("iv", { n: i, t: ZB_IV.length }) + '</div><div class="progress zb-prog"><div class="progress-bar" style="width:' + (i / ZB_IV.length) * 100 + '%"></div></div>';
  } else if (!d.hyd && !d.state && (d.try || 0) < 3) b = '<div class="zc-sk"></div><div class="zc-sk w"></div>';
  else {
    b = m.ctl.map((c) => zbCtlHtml(d, c, c === q)).join("");
    const st = d.state || {}, s = m.sens.filter((x) => !/^battery/.test(x.k) && zbHas(st, x.k) && !(d.power === "battery" && zbBase(x.k) === "voltage") && !(/^(tamper|fault|alarm|sos)/.test(x.k) && !zbOn(st[x.k])));
    const n = m.ctl.length ? 3 : 4, show = s.slice(0, s.length === n + 1 ? n + 1 : n);
    if (show.length) b += '<div class="zc-ts">' + show.map((x) => zbTile(d, x)).join("") + "</div>";
    if (s.length > show.length) b += '<div class="zc-more">' + zbUi("more", { n: s.length - show.length }) + "</div>";
    if (!b && !q) b = '<div class="zc-note">' + zbUi(m.sens.length ? "wait" : m.kind === "router" ? "repeater" : "noVal") + "</div>";
  }
  return '<div class="zc' + (off ? " off" : "") + (isOn ? " on" : "") + '" data-ieee="' + zbEsc(d.ieee) + '"><div class="zc-h">' + zbPicHtml(d, m.kind) + '<div class="zc-n"><button type="button" class="zc-name zb-open">' + zbEsc(zbName(d)) +
    '</button><div class="zc-sub">' + zbEsc(zbSub(d)) + "</div></div>" + zbRingHtml(d.ieee) + (off ? '<span class="badge rounded-pill text-bg-danger">' + zbT("av.offline") + "</span>" : "") + (q && !iv && d.state ? zbSwitch(d, q, q.on, zbName(d)) : "") + '</div><div class="zc-body">' + b +
    '</div><div class="zc-f"><span class="zc-seen" data-ts="' + (d.lastSeen || 0) + '">' + zbAgo(d.lastSeen) + "</span>" + zbBat(d) + zbSig(d) + "</div></div>";
}

// new HTML into the existing nodes: keeps focus, running animations, pictures and the slider under the finger
function zbMorph(a, b) {
  if (a.nodeName !== b.nodeName) return void a.replaceWith(b);
  if (a.nodeType === 3) return void (a.data !== b.data && (a.data = b.data));
  if (a.dataset && a.dataset.keep && a.dataset.keep === b.dataset.keep) return;
  if (a.type === "range" && Date.now() - ZB.drag < 2500 && a === ZB.dragEl) return;
  for (const t of [...a.attributes]) if (!b.hasAttribute(t.name) && t.name !== "open" && t.name !== "disabled") a.removeAttribute(t.name);
  for (const t of b.attributes) if (a.getAttribute(t.name) !== t.value) a.setAttribute(t.name, t.value);
  const x = [...a.childNodes], y = [...b.childNodes];
  y.forEach((n, i) => (x[i] ? zbMorph(x[i], n) : a.appendChild(n)));
  x.slice(y.length).forEach((n) => n.remove());
  if (a.type === "checkbox") a.checked = b.checked;
  else if (/^(INPUT|SELECT)$/.test(a.nodeName) && (a !== document.activeElement || a.nodeName === "SELECT" || a.type === "range")) a.value = b.value;
}
function zbSetHtml(el, h) {
  if (!el || el._h === h) return;
  const t = document.createElement(el.nodeName);
  t.innerHTML = h;
  const x = [...el.childNodes], y = [...t.childNodes];
  y.forEach((n, i) => (x[i] ? zbMorph(x[i], n) : el.appendChild(n)));
  x.slice(y.length).forEach((n) => n.remove());
  el._h = h;
  zbPicFill(el);
}

function zbRows() {
  const q = ($("#zbSearch").val() || "").trim().toLowerCase(), f = ZB.cat, s = $("#zbSort").val() || "name", n = (d) => zbName(d);
  return [...ZB.devs.values()].filter((d) => (!f || (f === "offline" ? d.online === false : f === "battery" ? zbLow(d) : zbCat((d.m || (d.m = zbModel(d))).kind) === f)) &&
    (!q || [d.name, d.ieee, d.nwk, d.manuf, d.model, d.type, (d.desc || {}).text].some((x) => String(x || "").toLowerCase().includes(q))))
    .sort((a, b) => (s === "seen" ? (b.lastSeen || 0) - (a.lastSeen || 0) : s === "lqi" ? (a.lqi || 0) - (b.lqi || 0) : s === "kind" ? (a.m || zbModel(a)).kind.localeCompare((b.m || zbModel(b)).kind) : 0) ||
      n(a).localeCompare(n(b), undefined, { numeric: true }));
}
const zbLow = (d) => { const s = d.state || {}; return s.batteryLow === true || (typeof s.battery === "number" && s.battery < 15); };

function zbChips() {
  const c = {}, add = (k) => (c[k] = (c[k] || 0) + 1);
  ZB.devs.forEach((d) => {
    if (d.hyd || d.state) add(zbCat((d.m || zbModel(d)).kind));
    if (d.online === false) add("offline");
    if (zbLow(d)) add("battery");
  });
  if (ZB.cat && !c[ZB.cat]) ZB.cat = "";
  zbSetHtml(document.getElementById("zbChips"), [""].concat(["light", "power", "cover", "climate", "sensor", "remote", "other", "offline", "battery"].filter((k) => c[k]))
    .map((k) => '<button type="button" class="zc-chip' + (k === ZB.cat ? " on" : "") + (k === "offline" || k === "battery" ? " bad" : "") + '" data-cat="' + k + '" aria-pressed="' + (k === ZB.cat) + '">' + zbUi("cat." + (k || "all")) + " <b>" + (k ? c[k] : ZB.devs.size) + "</b></button>").join(""));
  const off = c.offline || 0;
  $("#zbSummary").text(zbUi("sum", { n: ZB.devs.size }) + (off ? " · " + zbUi("sumOff", { n: off }) : ""));
}

function zbRender() {
  const g = document.getElementById("zbGrid");
  if (!g) return;
  zbChips();
  $("#zbSearch").attr("placeholder", zbT("f.search"));
  const st = (ZB.status || {}).state, rows = zbRows(), msg = document.getElementById("zbEmpty");
  const h = ZB.devs.size ? (rows.length ? "" : "<p>" + zbUi("noMatch") + "</p>") : !ZB.listAt ? "" :
    zbI("net") + "<h5>" + zbUi("empty") + "</h5><p>" + zbUi("emptyT") + '</p><button type="button" class="btn btn-primary" id="zbEmptyPj"' + (st === "up" ? "" : " disabled") + ">" + zbT(zbPermitLeft() ? "pj.stop" : "pj.btn") + "</button>";
  zbSetHtml(msg, h);
  msg.hidden = !h;
  $(".zc-tools").prop("hidden", !ZB.devs.size);
  if (!ZB.listAt && !ZB.devs.size) return void (g.innerHTML = ZB.status ? '<div class="zc"><div class="zc-sk"></div><div class="zc-sk w"></div><div class="zc-sk"></div></div>'.repeat(3) : "");
  const old = {};
  [...g.children].forEach((e) => (e.dataset.ieee ? (old[e.dataset.ieee] = e) : e.remove()));
  let at = g.firstElementChild;
  rows.forEach((d) => {
    let e = old[d.ieee];
    delete old[d.ieee];
    if (!e) {
      e = document.createElement("div");
      e.className = "zc-w";
      e.dataset.ieee = d.ieee;
      if (ZB.io) ZB.io.observe(e);
    }
    if (e === at) at = at.nextElementSibling;
    else g.insertBefore(e, at);
    zbSetHtml(e, zbCardHtml(d));
  });
  Object.values(old).forEach((e) => (ZB.io && ZB.io.unobserve(e), e.remove()));
}

function zbUpdate(d) {
  const e = [...(document.getElementById("zbGrid") || { children: [] }).children].find((x) => x.dataset.ieee === d.ieee);
  if (e) zbSetHtml(e, zbCardHtml(d));
  else d.m = zbModel(d);
  if (ZB.open === d.ieee) zbDlgLive(d);
  clearTimeout(ZB.chipT);
  ZB.chipT = setTimeout(() => ZB.live && zbChips(), 300);
}

async function zbLoadDevices() {
  try {
    const r = await zbFetch("devices"), seen = new Set();
    (r.devices || []).forEach((d) => {
      seen.add(d.ieee);
      const c = ZB.devs.get(d.ieee);
      ZB.devs.set(d.ieee, Object.assign(c || {}, d, { hyd: c && c.hyd && c.lib === d.lib && c.interview === d.interview }));
    });
    [...ZB.devs.keys()].forEach((k) => !seen.has(k) && ZB.devs.delete(k));
    ZB.listAt = Date.now();
    zbRender();
    zbHydrate();
  } catch (e) {
    if (e.status !== 409 && e.status !== 404 && ZB.live) (clearTimeout(ZB.lt), (ZB.lt = setTimeout(() => ZB.live && zbLoadDevices(), 5000)));
  }
}

// exposes and values: one request at a time (small gateways), cards in view first
async function zbHydrate() {
  if (ZB.hy) return;
  ZB.hy = true;
  for (let fails = 0; ZB.live && fails < 3; ) {
    const todo = [...ZB.devs.values()].filter((d) => !d.hyd && (d.interview === "done" || d.interview === "failed" || !d.interview) && (d.try || 0) < 3);
    const d = todo.find((x) => ZB.vis.has(x.ieee)) || todo[0];
    if (!d) break;
    try {
      d.try = (d.try || 0) + 1;
      zbTake(d, await zbFetch("device?ieee=" + d.ieee));
      fails = 0;
      zbUpdate(d);
    } catch {
      fails++;
    }
    await new Promise((r) => setTimeout(r, fails ? 2000 : ZB.vis.has(d.ieee) ? 0 : 120));
  }
  ZB.hy = false;
  if (ZB.live) zbChips();
}
// device answer -> list entry; values just sent and not confirmed yet stay
function zbTake(d, full) {
  Object.assign(d, full, { hyd: true, try: 0 });
  d.state = d.state || {};
  for (const k in d.pend || {}) if (d.pend[k].want !== undefined) d.state[k] = d.pend[k].want;
}

function zbMsg(text, bad) {
  const dl = document.getElementById("zbDlg"), old = document.getElementById("zbSnack");
  if (old) old.remove();
  $('<div id="zbSnack" role="status" class="zc-snack' + (bad ? " bad" : "") + '"></div>').text(text).appendTo(dl && dl.open ? dl : "#main");
  clearTimeout(ZB.snT);
  ZB.snT = setTimeout(() => $("#zbSnack").remove(), bad ? 7000 : 4000);
}

// ---- commands: shown at once, confirmed by zb_state; without a report the state of the gateway is read back ----
// the endpoint of a command: a key without "_<ep>" goes to the endpoint that has its cluster (the API needs an endpoint, and an
// expose of the library without one says 1), as MQTT does. No such cluster (Tuya and other own clusters) = the endpoint of the expose
const ZB_KEY_CL = { status: 6, powerOnStatus: 6, switchType: 7, level: 8, cover: 258, position: 258, targetTemperature: 513, systemMode: 513, color: 768, colorTemperature: 768, occupancyTimeout: 1030 };
function zbCmdEp(d, k, ep) {
  if (zbSuf(k)) return +ep || 1; // the gateway takes the endpoint from the key; a Tuya "status_2" stays on the endpoint of the expose
  const eps = d.ep || [], c = ZB_KEY_CL[k], own = eps.find((e) => e.ep === +ep), has = (e) => (e.in || []).includes(c);
  return ((own && has(own) ? own : eps.find(has)) || own || eps[0] || { ep: +ep || 1 }).ep;
}
async function zbSend(d, ep, k, v, show = true) {
  const old = (d.state = d.state || {})[k], p = { want: show ? v : undefined };
  (d.pend = d.pend || {})[k] = p;
  if (show) d.state[k] = v;
  zbUpdate(d);
  try {
    await zbFetch("device/set", { ieee: d.ieee, ep: zbCmdEp(d, k, ep), values: { [k]: v } });
    setTimeout(() => zbConfirm(d, k, p), 7000); // the gateway repeats the command after 3 s
  } catch (e) {
    if (d.pend[k] === p) {
      delete d.pend[k];
      if (show) old === undefined ? delete d.state[k] : (d.state[k] = old);
    }
    zbUpdate(d);
    zbError(e);
  }
}
async function zbConfirm(d, k, p) {
  if (!ZB.live || !d.pend || d.pend[k] !== p) return;
  try {
    const f = await zbFetch("device?ieee=" + d.ieee), g = (f.state || {})[k];
    if (d.pend[k] !== p) return;
    delete d.pend[k];
    zbTake(d, f);
    const same = p.want === undefined || Array.isArray(p.want) || (typeof g === "number" ? Math.abs(g - p.want) <= Math.max(1, Math.abs(p.want) * 0.03) : String(g) === String(p.want));
    if (!same) zbMsg(zbUi("noAck", { n: zbName(d) }), true);
  } catch {
    delete d.pend[k];
  }
  zbUpdate(d);
}
const zbDevOf = (el) => ZB.devs.get((el.closest("[data-ieee]") || { dataset: {} }).dataset.ieee);

// value of a changed control in the type of the state key; undefined = not valid
function zbInVal(el, k, cur) {
  if (el.type === "checkbox") return typeof cur === "boolean" || (cur === undefined && zbBase(k) !== "status") ? el.checked : el.checked ? "on" : "off";
  if (el.type === "color") return [1, 3, 5].map((i) => parseInt(el.value.slice(i, i + 2), 16));
  if (el.type !== "range" && el.type !== "number") return el.value;
  if (el.value !== "" && el.checkValidity()) return +el.value;
  el.reportValidity();
}
function zbSetChange(e) {
  const el = e.target;
  if (!el.classList.contains("zb-set")) return;
  const d = zbDevOf(el), k = el.dataset.key;
  if (!d) return;
  ZB.dragEl = null;
  const v = zbInVal(el, k, (d.state || {})[k]);
  if (v !== undefined) zbSend(d, el.dataset.ep, k, v);
}
function zbInput(e) {
  const el = e.target;
  if (el.type !== "range" || !el.classList.contains("zb-set")) return;
  ZB.drag = Date.now();
  ZB.dragEl = el;
  el.style.setProperty("--p", ((el.value - el.min) / (el.max - el.min || 1)) * 100 + "%");
  el.nextElementSibling.textContent = zbRangeText(el.dataset.u, +el.value, +el.max);
}
// buttons of a card or of the detail; true = handled
function zbCmdClick(e) {
  const t = e.target.closest("button"), d = t && zbDevOf(t);
  if (!d) return false;
  const k = t.dataset.key;
  if (t.classList.contains("zb-cmd")) zbSend(d, t.dataset.ep, k, t.dataset.v, false);
  else if (t.classList.contains("zb-step")) {
    const o = zbLim(d, k, 5, 35), v = Math.max(o.min, Math.min(o.max, (+(d.state || {})[k] || 20) + +t.dataset.v)), ep = t.dataset.ep;
    (d.pend = d.pend || {})[k] = { want: v };
    (d.state = d.state || {})[k] = v;
    zbUpdate(d);
    clearTimeout(d.spT);
    d.spT = setTimeout(() => zbSend(d, ep, k, v), 700); // several taps = one command
  } else if (t.classList.contains("zb-retry")) zbFetch("device/reinterview", { ieee: d.ieee }).then(() => zbMsg(zbT("dev.reinterviewing", { n: zbName(d) }))).catch(zbError);
  else return false;
  return true;
}

// ---- device detail: <dialog>, tabs State / Settings / Device / Advanced (the expert tabs) ----
const ZB_ADV = ["groups", "binds", "reporting", "endpoints", "attrs", "options", "diag"];
function zbDetailOpen(ieee) {
  const dl = document.getElementById("zbDlg"), coord = ieee === "coord";
  if (!coord && !ZB.devs.has(ieee)) return;
  ZB.open = ieee;
  ZB.tab = coord ? "coord" : "state";
  dl.dataset.ieee = coord ? "" : ieee;
  zbDlgHead();
  if (!dl.open) dl.showModal();
  document.body.style.overflow = "hidden";
  zbDetailTab(coord ? zbCoordRow() : ZB.devs.get(ieee));
}
function zbDetailClose() {
  const dl = document.getElementById("zbDlg");
  ZB.open = null;
  document.body.style.overflow = "";
  if (dl && dl.open) dl.close();
}
function zbDlgHead() {
  const c = ZB.open === "coord", d = c ? zbCoordRow() : ZB.devs.get(ZB.open);
  if (!d) return;
  const adv = ZB_ADV.includes(ZB.tab), b = (t, on, x = "") => '<button type="button" class="' + (x || "zd-tab") + (on ? " on" : "") + '" data-dtab="' + t + '" aria-selected="' + on + '" role="tab">' + zbT("d.tab." + t, { defaultValue: "" }) + "</button>";
  const u = (t, on) => '<button type="button" class="zd-tab' + (on ? " on" : "") + '" data-dtab="' + t + '" aria-selected="' + on + '" role="tab">' + zbUi("tab." + t) + "</button>";
  zbSetHtml(document.getElementById("zbDlgHead"), '<div class="zd-h">' + zbPicHtml(d, c ? "net" : (d.m || zbModel(d)).kind) + '<div class="zc-n"><h5>' + zbEsc(zbName(d)) + '</h5><div class="zc-sub">' + zbEsc(zbSub(d)) + "</div>" +
    (c ? "" : '<div class="zc-f"><span class="zc-seen" data-ts="' + (d.lastSeen || 0) + '">' + zbAgo(d.lastSeen) + "</span>" + (d.online === false ? '<span class="badge rounded-pill text-bg-danger">' + zbT("av.offline") + "</span>" : "") + zbBat(d) + zbSig(d) + "</div>") +
    '</div><button type="button" class="zc-b zd-x" aria-label="' + zbUi("close") + '">' + zbI("x") + '</button></div><div class="zd-tabs" role="tablist">' + (c ? u("coord", ZB.tab === "coord") + u("raw", ZB.tab === "raw") :
      u("state", ZB.tab === "state") + ((d.m || {}).cfg || []).slice(0, 1).map(() => u("config", ZB.tab === "config")).join("") + u("device", ZB.tab === "device") + u("adv", adv)) + "</div>" +
    (adv ? '<div class="zd-tabs zd-sub" role="tablist">' + ZB_ADV.map((t) => b(t, t === ZB.tab, "zc-chip")).join("") + "</div>" : ""));
}

// tabs that follow the live state
function zbDlgLive(d) {
  zbDlgHead();
  const f = { state: zbStateHtml, config: zbConfigHtml }[ZB.tab];
  if (f) zbSetHtml(document.getElementById("zbDetailBody"), f(d));
}
function zbStateHtml(d) {
  const m = d.m || zbModel(d), st = d.state || {}, all = m.sens.filter((s) => zbHas(st, s.k) || (d.exposes || []).length);
  const keys = [...new Set([...(d.exposes || []).map((e) => e.key || e.name).filter((k) => zbHas(st, k)), ...Object.keys(st)])];
  return (m.ctl.length ? '<div class="zd-ctl">' + m.ctl.map((c) => zbCtlHtml(d, c)).join("") + "</div>" : "") +
    (all.length ? '<div class="zc-ts zd-ts">' + all.map((s) => zbTile(d, s)).join("") + "</div>" : m.ctl.length ? "" : '<p class="zc-note">' + zbT("det.noExp") + "</p>") +
    (keys.length ? "<details><summary>" + zbUi("raw") + '</summary><table class="table table-sm mb-0"><tbody>' + keys.map((k) => "<tr><td>" + zbEsc(k) + "</td><td>" + zbEsc(zbVal(st[k])) + "</td></tr>").join("") + "</tbody></table></details>" : "");
}
function zbCfgRow(d, c) {
  const o = c.o, k = c.k, v = (d.state || {})[k], en = zbEnum(o.enum);
  let h;
  if (o.type === "button") h = '<button type="button" class="btn btn-sm btn-outline-primary zb-cmd" data-v="' + zbEsc((en || [true])[0]) + '"' + zbAt(c, k) + ">" + zbUi("run") + "</button>";
  else if (en && o.type !== "toggle") h = zbSelect(d, c, k, en);
  else if (o.type === "toggle") h = zbSwitch(d, c, k, zbKey(k));
  else if (o.type === "number") h = '<input class="form-control form-control-sm zb-set" type="number" step="' + zbEsc(o.step ?? "any") + '"' + zbAt(c, k) + (zbHas(o, "min") ? ' min="' + zbEsc(o.min) + '"' : "") + (zbHas(o, "max") ? ' max="' + zbEsc(o.max) + '"' : "") + ' value="' + zbEsc(v ?? "") + '" aria-label="' + zbEsc(zbKey(k)) + '"><small>' + zbEsc(o.unit || "") + "</small>";
  else h = '<input class="form-control form-control-sm zb-set" type="text"' + zbAt(c, k) + ' value="' + zbEsc(v ?? "") + '" aria-label="' + zbEsc(zbKey(k)) + '">';
  const lim = o.type === "number" && zbHas(o, "min") && zbHas(o, "max") ? "<em>" + zbEsc(o.min + " … " + o.max) + "</em>" : "";
  return '<div class="zc-row' + zbPend(d, k) + '"><span class="zc-l">' + zbEsc(zbKey(k)) + lim + "</span>" + h + "</div>";
}
function zbConfigHtml(d) {
  return '<div class="zd-cfg">' + (d.m || zbModel(d)).cfg.map((c) => zbCfgRow(d, c)).join("") + '</div><p class="zc-note">' + zbUi(d.power === "battery" ? "cfgSleep" : "cfgNote") + "</p>";
}
function zbDeviceHtml(d) {
  return '<label class="form-label small mb-1" for="zbRename">' + zbT("dev.name") + '</label><div class="d-flex gap-2 mb-3"><input class="form-control" id="zbRename" maxlength="47" value="' + zbEsc(d.name) + '"><button type="button" class="btn btn-outline-primary zb-act" data-act="rename">' + zbT("dev.rename") + "</button></div>" +
    zbKv([[zbT("d.lib"), zbEsc(zbT("dev.lib." + (d.lib || "none"))) + (d.desc ? "<br>" + zbEsc(d.desc.text) + " <code>" + zbEsc(d.desc.hash) + "</code>" : "")], [zbUi("maker"), zbEsc(d.manuf || "—")], [zbT("dev.model"), zbEsc(d.model || "—")],
      ["IEEE", "<code>" + zbEsc(d.ieee) + "</code>"], ["NWK", "<code>" + zbEsc(d.nwk) + "</code>"], [zbT("dev.type"), zbEsc(zbT("dev." + (d.type === "router" ? "router" : "end")))], [zbT("d.power"), zbEsc(zbT("dev." + d.power, { defaultValue: d.power || "—" }))],
      ["FW", zbEsc(d.fw || "—")], [zbT("d.interview"), zbEsc(zbT("dev.iv." + d.interview, { defaultValue: d.interview }))], ...(d.warnings || []).map((w) => ["⚠", zbEsc(w)])]) +
    '<div class="d-flex flex-wrap gap-2"><button type="button" class="btn btn-sm btn-outline-secondary zb-act" data-act="reinterview">' + zbT("dev.reinterview") + '</button><button type="button" class="btn btn-sm btn-outline-danger zb-act" data-act="remove">' + zbT("dev.remove") +
    '</button><button type="button" class="btn btn-sm btn-danger zb-act" data-act="force">' + zbT("d.forceRemove") + '</button></div><p class="zc-note mt-2">' + zbT("d.actHint") + "</p>";
}

async function zbDetailTab(d) {
  const t = ZB.tab, el = document.getElementById("zbDetailBody"), key = ZB.open + t, put = (h) => ZB.live && ZB.open + ZB.tab === key && ((el._h = null), $(el).html(h));
  zbDlgHead();
  try {
    if (d.coord) return put(t === "coord" ? zbCoordHtml() : "<pre class='small mb-0'>" + zbEsc(JSON.stringify(ZB.status, null, 1)) + "</pre>");
    if (t === "state" || t === "config") {
      put("");
      zbDlgLive(d);
    } else put('<div class="zc-sk"></div><div class="zc-sk w"></div>');
    const full = await zbFetch("device?ieee=" + d.ieee);
    zbTake(d, full);
    zbUpdate(d);
    if (t === "device") (put(zbDeviceHtml(d) + zbOtaBox(d)), zbOtaInit(d));
    else if (t === "endpoints") put(zbEpHtml(d));
    else if (t === "options") put(zbOptionsHtml(d));
    else if (t === "groups") put(zbDevGroupsHtml(d, await zbGroupsLoad()));
    else if (t !== "state" && t !== "config") {
      const g = await zbFetch("diag?ieee=" + d.ieee);
      put(t === "binds" ? zbBindsHtml(d, g) : t === "reporting" ? zbRepHtml(d, g) : t === "attrs" ? zbAttrsHtml(d, g) : "<pre class='small mb-0'>" + zbEsc(JSON.stringify({ device: full, diag: g }, null, 1)) + "</pre>");
    }
  } catch (e) {
    if (t !== "state" && t !== "config") put('<div class="text-danger">' + zbEsc(zbT("err." + e.message, { defaultValue: e.message })) + "</div>");
  }
}

// ---- device firmware (OTA, cluster 0x0019 server on the coordinator): section of the Device tab, API /api/zbota/* ----
const ZB_OTA_RUN = ["wait_query", "transfer", "verify"], ZB_OTA_CHUNK = 32768;
const zbOtaT = (k, o) => zbT("ota." + k, o);
async function zbOtaApi(path, method, body) {
  const r = await fetch("/api/zbota/" + path, { method: method || "GET", cache: "no-store", ...(body ? { body, headers: { "Content-Type": "application/octet-stream" } } : {}) });
  let j = null;
  try { j = await r.json(); } catch { /* not JSON */ }
  if (!r.ok) { const e = new Error((j && j.error) || zbOtaT("err." + r.status, { defaultValue: r.statusText })); e.status = r.status; throw e; }
  return j;
}
const zbOtaHas = (d) => (d.ep || []).some((e) => (e.out || []).includes(0x19));
const zbOtaVer = (v) => "0x" + (v >>> 0).toString(16).padStart(8, "0") + " (" + (v >>> 24) + "." + ((v >>> 16) & 255) + "." + (v & 65535) + ")";
const zbOtaHex = (v) => "0x" + (v >>> 0).toString(16).toUpperCase().padStart(4, "0");
function zbOtaBox(d) {
  return zbOtaHas(d) ? '<hr><div id="zbOta" data-ieee="' + d.ieee + '">' + zbOtaHtml(ZB.ota && ZB.ota.ieee === d.ieee ? ZB.ota : { ieee: d.ieee, state: "querying" }) + "</div>" : "";
}
function zbOtaTune(o) {
  const b = o.block_size || 64, pr = o.block_period_ms || 0;
  return '<details class="small mb-2"><summary>' + zbOtaT("tune") + " (" + b + " B / " + pr + ' ms)</summary><div class="row g-2 mt-0 zb-tune"><div class="col-6"><label class="form-label mb-0" for="zbOtaBlk">' + zbOtaT("block") + '</label><select class="form-select form-select-sm" id="zbOtaBlk">' +
    [8, 16, 24, 32, 40, 48, 56, 64].map((v) => "<option" + (v === b ? " selected" : "") + ">" + v + "</option>").join("") + '</select></div><div class="col-6"><label class="form-label mb-0" for="zbOtaPer">' + zbOtaT("period") + '</label><input class="form-control form-control-sm" type="number" id="zbOtaPer" min="0" max="5000" step="10" value="' + pr + '"></div></div></details>';
}
function zbOtaHtml(o) {
  const dv = o.dev || {}, f = o.file || {}, st = o.state || "idle", run = ZB_OTA_RUN.includes(st), up = o.up;
  const bar = (p) => '<div class="progress zb-prog mb-2"><div class="progress-bar" role="progressbar" style="width:' + (p || 0) + '%" aria-valuenow="' + (p || 0) + '" aria-valuemin="0" aria-valuemax="100">' + (p || 0) + "%</div></div>";
  let h = "<h6>" + zbOtaT("h") + "</h6>" + zbKv([[zbOtaT("cur"), dv.known ? "<code>" + zbEsc(zbOtaVer(dv.ver)) + "</code>" : '<span class="text-body-secondary">' + zbOtaT(st === "querying" ? "state.querying" : "unknown") + "</span>"],
    ...(dv.known ? [[zbOtaT("manuf"), "<code>" + zbOtaHex(dv.manuf) + "</code>"], [zbOtaT("type"), "<code>" + zbOtaHex(dv.type) + "</code>"]] : [])]);
  if (up != null) h += "<div class='small mb-1'>" + zbOtaT("uploading") + "</div>" + bar(up);
  else if (run) h += "<div class='small mb-1'>" + zbOtaT("state." + st) + "</div>" + bar(o.pct) + (o.state === "transfer" && o.bytes_per_s != null ? "<div class='small mb-1'>" + zbOtaT("speed", { bps: o.bytes_per_s, eta: o.eta_s > 0 ? (o.eta_s >= 60 ? Math.floor(o.eta_s / 60) + " min " : "") + (o.eta_s % 60) + " s" : "—" }) + "</div>" : "") + zbOtaTune(o) + '<button type="button" class="btn btn-sm btn-outline-danger zb-ota" data-ota="cancel">' + zbOtaT("cancel") + "</button>";
  else if (st === "done") {
    h += '<div class="alert alert-success py-2 small">' + zbEsc(zbOtaT("done", { from: o.before != null ? zbOtaVer(o.before) : "?", to: f.present ? zbOtaVer(f.ver) : "?" })) + "</div>";
    h += f.present && o.keep == null ? '<div class="small mb-1">' + zbOtaT("keepAsk") + '</div><div class="d-flex gap-2"><button type="button" class="btn btn-sm btn-outline-secondary zb-ota" data-ota="keep">' + zbOtaT("keep") + '</button><button type="button" class="btn btn-sm btn-outline-danger zb-ota" data-ota="delete">' + zbOtaT("del") + "</button></div>"
      : '<div class="small text-body-secondary">' + zbOtaT(o.keep ? "kept" : "deleted") + "</div>";
  } else {
    if (st === "failed" || st === "cancelled") h += '<div class="alert alert-danger py-2 small">' + zbEsc(st === "failed" ? zbOtaT("failed", { zcl: o.zcl ? zbOtaT("zcl.x" + o.zcl.toString(16), { defaultValue: "0x" + o.zcl.toString(16) }) : "?" }) : zbOtaT("state.cancelled")) + "</div>";
    if (f.present) {
      h += zbKv([[zbOtaT("manuf"), "<code>" + zbOtaHex(f.manuf) + "</code>"], [zbOtaT("type"), "<code>" + zbOtaHex(f.type) + "</code>"], [zbOtaT("fver"), "<code>" + zbEsc(zbOtaVer(f.ver)) + "</code>"],
        [zbOtaT("size"), f.size + " B"], [zbOtaT("stack"), f.stack], [zbOtaT("str"), zbEsc(f.str || "—")]]);
      h += f.match ? '<div class="alert alert-success py-2 small">' + zbOtaT("match") + (f.why === "same_ver" ? " (" + zbOtaT("why.same_ver") + ")" : "") + "</div>"
        : '<div class="alert alert-danger py-2 small">' + zbEsc(zbOtaT("mismatch", { why: zbOtaT("why." + f.why, { defaultValue: f.why || "?" }) })) + '<div class="form-check mt-2"><input class="form-check-input" type="checkbox" id="zbOtaForce"' + (o.force ? " checked" : "") + '><label class="form-check-label" for="zbOtaForce">' + zbOtaT("understand") + "</label></div></div>";
      h += zbOtaTune(o) + '<div class="d-flex gap-2"><button type="button" class="btn btn-sm btn-primary zb-ota" data-ota="start"' + (f.match || o.force ? "" : " disabled") + ">" + zbOtaT("start") + '</button><button type="button" class="btn btn-sm btn-outline-danger zb-ota" data-ota="delete">' + zbOtaT("del") + "</button></div>";
    }
    if (st === "failed" && f.present === false) h += "";
    h += '<div class="mt-2"><label class="form-label small mb-1" for="zbOtaFile">' + zbOtaT("file") + '</label><input class="form-control form-control-sm" type="file" id="zbOtaFile" accept=".ota,.zigbee,.bin"></div>' +
      '<button type="button" class="btn btn-sm btn-outline-secondary zb-ota mt-2" data-ota="query">' + zbOtaT("query") + "</button>";
  }
  if (o.err) h += '<div class="text-danger small mt-2">' + zbEsc(o.err) + "</div>";
  return h;
}
function zbOtaDraw() {
  const el = document.getElementById("zbOta");
  if (!el || !ZB.ota || el.dataset.ieee !== ZB.ota.ieee) return;
  const a = document.activeElement, keep = el.contains(a) && a.closest(".zb-tune") ? a.closest("details") : null;
  if (!keep) $(el).html(zbOtaHtml(ZB.ota));
  else {
    // focus is inside the tune box: repaint everything else, leave the focused <details> alone (was: whole draw skipped -> frozen card)
    const t = document.createElement("div");
    t.innerHTML = zbOtaHtml(ZB.ota);
    const o = [...el.children], n = [...t.children];
    if (o.length !== n.length) return $(el).html(zbOtaHtml(ZB.ota)), void 0;
    o.forEach((c, i) => c !== keep && c.outerHTML !== n[i].outerHTML && c.replaceWith(n[i]));
  }
  zbOtaPoll();
}
// fallback: while an OTA runs and the card is open, poll status every 3 s (no overlap)
function zbOtaPoll() {
  const o = ZB.ota, run = o && ZB_OTA_RUN.includes(o.state) && document.getElementById("zbOta");
  if (!run) return clearTimeout(ZB.otaPt), (ZB.otaPt = null);
  if (ZB.otaPt || ZB.otaBusy) return;
  ZB.otaPt = setTimeout(async () => {
    ZB.otaPt = null;
    const el = document.getElementById("zbOta"), c = ZB.ota;
    if (!ZB.live || !el || !c || !ZB_OTA_RUN.includes(c.state)) return;
    ZB.otaBusy = true;
    try { zbOtaTake(await zbOtaApi("status?ieee=" + c.ieee)); } catch (e) { /* ignore */ }
    ZB.otaBusy = false;
    zbOtaPoll();
  }, 3000);
}
function zbOtaTake(x) {
  if (!x || !ZB.ota || x.ieee !== ZB.ota.ieee) return;
  const prev = ZB.ota;
  ZB.ota = { ...prev, ...x, up: prev.up, err: x.state === "failed" ? "" : prev.err, force: prev.force, before: prev.before };
  if (x.state === "transfer" && prev.before == null && x.dev && x.dev.known) ZB.ota.before = x.dev.ver;
  zbOtaDraw();
}
async function zbOtaInit(d) {
  if (!zbOtaHas(d)) return;
  ZB.ota = { ieee: d.ieee, state: "querying" };
  zbOtaDraw();
  const q = "?ieee=" + d.ieee, cur = ZB.ota;
  try {
    await zbOtaApi("query" + q, "POST");
    for (const w of [800, 2500]) {
      await new Promise((r) => setTimeout(r, w));
      if (ZB.ota !== cur && !(ZB.ota && ZB.ota.ieee === d.ieee)) return;
      const s = await zbOtaApi("status" + q);
      zbOtaTake(s);
      if (s.dev && s.dev.known) break;
    }
    if (ZB.ota.state === "querying") (ZB.ota.state = "idle"), zbOtaDraw();
  } catch (e) {
    if (ZB.ota) (ZB.ota.state = "idle"), (ZB.ota.err = e.message), zbOtaDraw();
  }
}
async function zbOtaUpload(file) {
  const o = ZB.ota, q = "?ieee=" + o.ieee + "&total=" + file.size;
  o.err = "";
  try {
    for (let off = 0; off < file.size; off += ZB_OTA_CHUNK) {
      o.up = Math.round((off * 100) / file.size);
      zbOtaDraw();
      await zbOtaApi("upload" + q + "&off=" + off, "POST", file.slice(off, off + ZB_OTA_CHUNK));
    }
    o.up = null;
    zbOtaTake(await zbOtaApi("status?ieee=" + o.ieee));
  } catch (e) {
    o.up = null;
    o.err = e.message;
  }
  zbOtaDraw();
}
async function zbOtaTuneSet() {
  const o = ZB.ota, b = +document.getElementById("zbOtaBlk").value, p = Math.max(0, Math.min(5000, +document.getElementById("zbOtaPer").value || 0));
  try { await zbOtaApi("tune?block=" + b + "&period=" + p, "POST"); o.block_size = b; o.block_period_ms = p; o.err = ""; } catch (e) { o.err = e.message; }
  zbOtaDraw();
}
async function zbOtaClick(t) {
  const o = ZB.ota, a = t[0].dataset.ota;
  if (!o) return;
  const q = "?ieee=" + o.ieee;
  try {
    o.err = "";
    if (a === "query") { zbOtaInit(ZB.devs.get(o.ieee)); return; }
    if (a === "start") {
      o.before = o.dev && o.dev.known ? o.dev.ver : null;
      await zbOtaApi("start" + q + "&force=" + (o.file && o.file.match ? 0 : 1), "POST");
    } else if (a === "cancel") await zbOtaApi("cancel", "POST");
    else if (a === "delete" || a === "keep") {
      await zbOtaApi(a + q, "POST");
      if (a === "keep") o.keep = true;
      else (o.keep = false), (o.file = { present: false });
    }
    if (a !== "keep" && a !== "delete") zbOtaTake(await zbOtaApi("status" + q));
  } catch (e) {
    o.err = e.message;
  }
  zbOtaDraw();
}

function zbKv(rows) {
  return '<table class="table table-sm mb-2 w-auto"><tbody>' + rows.map(([k, v]) => "<tr><td class='text-body-secondary pe-3'>" + zbEsc(k) + "</td><td>" + v + "</td></tr>").join("") + "</tbody></table>";
}

function zbCoordHtml() {
  const s = ZB.status || {};
  const tr = s.transport || {};
  const kb = (n) => (typeof n === "number" ? (n / 1024).toFixed(1) : "—");
  return zbKv([[zbT("st.state"), zbEsc(s.state)], [zbT("st.adapter"), zbEsc((s.adapter || "") + " " + (s.fw || ""))], ["IEEE", zbEsc(s.ieee)],
    [zbT("st.net"), zbEsc(s.channel + " / " + s.panId)], [zbT("st.extPan"), zbEsc(s.extPanId)], [zbT("st.lib"), zbEsc(JSON.stringify(s.lib || {}))],
    [zbT("st.tr"), zbEsc(tr.type || "—")], [zbT("st.trb"), "↓ " + kb(tr.rx) + " kB · ↑ " + kb(tr.tx) + " kB"],
    [zbT("st.trc"), zbT("st.trcn", { n: tr.connects ?? "—" }) + " · " + zbT("st.tren", { n: tr.errors ?? "—" })]]);
}

function zbEpHtml(d) {
  const eps = d.ep || [];
  return '<table class="table table-sm mb-0"><thead><tr><th>EP</th><th>Profile</th><th>Device</th><th>' + zbT("d.in") + "</th><th>" + zbT("d.out") +
    "</th></tr></thead><tbody>" + eps.map((e) => "<tr><td>" + e.ep + "</td><td>" + zbHex(e.p) + "</td><td>" + zbHex(e.d) + "</td><td class='small'>" +
    (e.in || []).map(zbCl).join("<br>") + "</td><td class='small'>" + (e.out || []).map(zbCl).join("<br>") + "</td></tr>").join("") + "</tbody></table>" +
    zbKv([["IEEE", zbEsc(d.ieee)], ["NWK", zbEsc(d.nwk)], [zbT("d.manufCode"), zbEsc(zbHex(d.manufCode || 0))], [zbT("dev.type"), zbEsc(d.type)]]);
}

function zbTs(t) {
  return t ? new Date(t * 1000).toLocaleTimeString() : zbT("d.notRead");
}

function zbBindsHtml(d, g) {
  const eps = (d.ep || []).filter((e) => e.p === 260);
  const rows = (g.binds || []).map((b) => "<tr><td>" + b.ep + "</td><td>" + zbCl(b.cluster) + "</td><td class='font-monospace small'>" +
    zbEsc(b.dst ? b.dst + " / ep " + b.dstEp : "group " + b.group) + "</td><td><button class='btn btn-sm btn-outline-danger zb-unbind' data-ep='" + b.ep +
    "' data-cluster='" + b.cluster + "' data-dst='" + zbEsc(b.dst || "") + "' data-dstep='" + (b.dstEp || 1) + "' data-group='" + (b.group ?? "") + "'>✕</button></td></tr>");
  const devOpts = [zbCoordRow(), ...ZB.devs.values()].filter((x) => x.ieee !== d.ieee).map((x) => "<option value='" + x.ieee + "'>" + zbEsc(x.name) + "</option>").join("");
  const cls = [...new Set(eps.flatMap((e) => [...(e.in || []), ...(e.out || [])]))];
  return "<div class='mb-2 small text-body-secondary'>" + zbT("d.readAt") + " " + zbTs(g.ts.binds) +
    " <button class='btn btn-sm btn-outline-secondary ms-2 zb-diag' data-op='binds'>" + zbT("d.read") + "</button></div>" +
    "<table class='table table-sm mb-2'><thead><tr><th>EP</th><th>" + zbT("d.cluster") + "</th><th>" + zbT("d.target") + "</th><th></th></tr></thead><tbody>" +
    (rows.join("") || "<tr><td colspan=4>—</td></tr>") + "</tbody></table>" +
    "<div class='d-flex flex-wrap gap-2 align-items-center'><select class='form-select form-select-sm w-auto' id='zbBEp'>" + eps.map((e) => "<option>" + e.ep + "</option>").join("") +
    "</select><select class='form-select form-select-sm w-auto' id='zbBCl'>" + cls.map((c) => "<option value='" + c + "'>" + zbCl(c) + "</option>").join("") +
    "</select><select class='form-select form-select-sm w-auto' id='zbBDst'>" + devOpts + "<option value='group'>" + zbT("d.group") + "</option></select>" +
    "<input class='form-control form-control-sm w-auto' id='zbBDstEp' type='number' min='1' max='240' value='1' title='dst ep / group'>" +
    "<button class='btn btn-sm btn-outline-primary zb-bind'>" + zbT("d.bind") + "</button></div>" +
    (g.libBinds && g.libBinds.length ? "<div class='small text-body-secondary mt-2'>" + zbT("d.libBinds") + ": " + g.libBinds.map((b) => b.ep + "/" + zbCl(b.cluster)).join(", ") + "</div>" : "");
}

const ZB_ST = { 0x86: "unsupported attribute", 0x8c: "not reportable", 0x8b: "not found", 0xff: "client side", "-1": "pending" };
function zbRepHtml(d, g) {
  const rows = (g.reporting || []).map((r) =>
    "<tr data-ep='" + r.ep + "' data-cluster='" + r.cluster + "' data-attr='" + r.attr + "' data-type='" + (r.type ?? (g.libReporting.find((x) => x.cluster === r.cluster && x.attr === r.attr) || {}).type ?? 0x21) + "'>" +
    "<td>" + r.ep + "</td><td>" + zbCl(r.cluster) + "</td><td>" + zbHex(r.attr) + " " + zbAttrBadge((g.attrs || []).find((a) => a.ep === r.ep && a.cluster === r.cluster && a.attr === r.attr)) + "</td><td>" + (r.status === 0 ? zbHex(r.type, 2) : '<span class="text-danger">' + zbEsc(ZB_ST[r.status] || zbHex(r.status, 2)) + "</span>") +
    "</td><td><input class='form-control form-control-sm zb-rmin' style='width:6em' type='number' value='" + (r.min ?? "") + "'></td>" +
    "<td><input class='form-control form-control-sm zb-rmax' style='width:6em' type='number' value='" + (r.max ?? "") + "'></td>" +
    "<td><input class='form-control form-control-sm zb-rch' style='width:6em' type='number' value='" + (r.change ?? "") + "'></td>" +
    "<td><button class='btn btn-sm btn-outline-primary zb-report'>" + zbT("d.apply") + "</button></td></tr>");
  return "<div class='mb-2 small text-body-secondary'>" + zbT("d.readAt") + " " + zbTs(g.ts.reporting) +
    " <button class='btn btn-sm btn-outline-secondary ms-2 zb-diag' data-op='reporting'>" + zbT("d.read") + "</button></div>" +
    "<table class='table table-sm mb-0'><thead><tr><th>EP</th><th>" + zbT("d.cluster") + "</th><th>" + zbT("d.attr") + "</th><th>" + zbT("d.typeSt") +
    "</th><th>min s</th><th>max s</th><th>" + zbT("d.change") + "</th><th></th></tr></thead><tbody>" + (rows.join("") || "<tr><td colspan=8>" + zbT("d.notRead") + "</td></tr>") + "</tbody></table>";
}

// per-attribute read status (ok / unsupported / error / timeout / pending / notRead), see src/zb_attrs.h
const ZB_AST = { ok: "success", unsupported: "secondary", error: "danger", timeout: "warning", pending: "info", notRead: "light" };
function zbAttrBadge(a) {
  const st = (a && a.st) || "notRead";
  return "<span class='badge rounded-pill text-bg-" + (ZB_AST[st] || "light") + "' title='" + zbEsc(zbT("d.ast." + st + "H")) + "'>" + zbEsc(zbT("d.ast." + st)) +
    (a && a.status != null ? " " + zbHex(a.status, 2) : "") + "</span>";
}
function zbAttrsHtml(d, g) {
  const list = (g.attrs || []).slice().sort((x, y) => x.ep - y.ep || x.cluster - y.cluster || x.attr - y.attr);
  const cnt = {};
  list.forEach((a) => (cnt[a.st] = (cnt[a.st] || 0) + 1));
  let last = "";
  const rows = list.map((a) => {
    const k = a.ep + "/" + a.cluster, head = k !== last;
    last = k;
    return (head ? "<tr class='table-group-divider'><td colspan=5><b>EP " + a.ep + " · " + zbCl(a.cluster) + "</b> <button class='btn btn-sm btn-outline-secondary py-0 ms-2 zb-aread' data-ep='" +
      a.ep + "' data-cluster='" + a.cluster + "'>" + zbT("d.reread") + "</button></td></tr>" : "") +
      "<tr><td class='font-monospace'>" + zbHex(a.attr) + "</td><td>" + zbAttrBadge(a) + "</td><td class='font-monospace small'>" + (a.st === "ok" ? zbEsc(zbVal(a.value)) : "—") +
      "</td><td class='small text-body-secondary'>" + (a.st === "ok" ? zbHex(a.type, 2) + " · " : "") + (a.ts ? zbTs(a.ts) : "") + "</td><td><button class='btn btn-sm btn-link py-0 zb-aread' data-ep='" +
      a.ep + "' data-cluster='" + a.cluster + "' title='" + zbT("d.reread") + "'>↻</button></td></tr>";
  });
  return "<div class='mb-2 small text-body-secondary'>" + Object.keys(ZB_AST).filter((k) => cnt[k]).map((k) => zbAttrBadge({ st: k }) + " " + cnt[k]).join(" &nbsp; ") +
    " <button class='btn btn-sm btn-outline-secondary ms-2 zb-aread'>" + zbT("d.readAll") + "</button></div><div class='small text-body-secondary mb-2'>" + zbT("d.astHint") + "</div>" +
    "<table class='table table-sm mb-0'><thead><tr><th>" + zbT("d.attr") + "</th><th>" + zbT("d.astCol") + "</th><th>" + zbT("det.val") + "</th><th></th><th></th></tr></thead><tbody>" +
    (rows.join("") || "<tr><td colspan=5>" + zbT("d.notRead") + "</td></tr>") + "</tbody></table>";
}

// ---- Options tab: user device options (homed options.json), merged on the device; removed keys are sent as null ----
function zbOptionsHtml(d) {
  const o = d.options || {};
  return "<div class='small text-body-secondary mb-2'>" + zbEsc(zbT("d.optHint")) + "</div>" +
    "<label class='form-label small mb-1'>" + zbT("d.optUser") + "</label>" +
    "<textarea id='zbOptText' class='form-control form-control-sm font-monospace' rows='8' spellcheck='false'>" + zbEsc(JSON.stringify(o, null, 1)) + "</textarea>" +
    "<div class='mt-2 mb-3'><button class='btn btn-sm btn-primary zb-optsave'>" + zbT("d.optSave") + "</button> <span id='zbOptMsg' class='small ms-2'></span></div>" +
    (d.descOptions ? "<details><summary class='small'>" + zbT("d.optDesc") + "</summary><pre class='small mb-0' style='max-height:300px'>" +
      zbEsc(JSON.stringify(d.descOptions, null, 1)) + "</pre></details>" : "");
}

async function zbOptionsSave(d) {
  let o;
  try {
    o = JSON.parse($("#zbOptText").val() || "{}");
  } catch {
    o = null;
  }
  if (!o || typeof o !== "object" || Array.isArray(o)) return $("#zbOptMsg").attr("class", "small ms-2 text-danger").text(zbT("d.optBad"));
  const send = Object.assign({}, o);
  for (const k of Object.keys(d.options || {})) if (!(k in o)) send[k] = null;
  await zbFetch("device/options", { ieee: d.ieee, options: send });
  $("#zbOptMsg").attr("class", "small ms-2 text-success").text(zbT("d.optOk"));
  setTimeout(() => ZB.open === d.ieee && ZB.tab === "options" && zbDetailTab(d), 1500);
}

async function zbDetailClick(e) {
  if (e.target.id === "zbDlg") return zbDetailClose(); // backdrop
  const t = $(e.target).closest("button");
  if (!t.length) return;
  if (t.hasClass("zd-x")) return zbDetailClose();
  const d = ZB.devs.get(ZB.open);
  const tab = t[0].dataset.dtab; // not .data(): jQuery caches it and the tab buttons are reused
  if (tab) {
    ZB.tab = tab === "adv" ? ZB.adv || ZB_ADV[0] : tab;
    if (ZB_ADV.includes(ZB.tab)) ZB.adv = ZB.tab;
    return zbDetailTab(d || zbCoordRow());
  }
  if (t.hasClass("zb-ota")) return zbOtaClick(t);
  if (!d || zbCmdClick(e)) return;
  const at = ZB.tab;
  try {
    if (t.hasClass("zb-aread")) {
      const b = { ieee: d.ieee, op: "attrs" };
      if (t.data("ep") != null) (b.ep = +t.data("ep")), (b.cluster = +t.data("cluster"));
      await zbFetch("device/diag", b);
      t.prop("disabled", true).text("…");
      setTimeout(() => ZB.open === d.ieee && ZB.tab === at && zbDetailTab(d), 3500);
    } else if (t.hasClass("zb-diag")) {
      await zbFetch("device/diag", { ieee: d.ieee, op: t.data("op") });
      t.prop("disabled", true).text("…");
      setTimeout(() => ZB.open === d.ieee && ZB.tab === at && zbDetailTab(d), 3500);
    } else if (t.hasClass("zb-bind") || t.hasClass("zb-unbind")) {
      const un = t.hasClass("zb-unbind");
      const dstSel = un ? t.data("dst") : $("#zbBDst").val();
      const grp = un ? t.data("group") : dstSel === "group" ? +$("#zbBDstEp").val() : "";
      const body = { ieee: d.ieee, op: un ? "unbind" : "bind", ep: +(un ? t.data("ep") : $("#zbBEp").val()), cluster: +(un ? t.data("cluster") : $("#zbBCl").val()) };
      if (grp !== "" && grp != null) body.group = +grp;
      else (body.dst = dstSel), (body.dstEp = +(un ? t.data("dstep") : $("#zbBDstEp").val()));
      await zbFetch("device/diag", body);
      setTimeout(() => ZB.open === d.ieee && ZB.tab === at && zbDetailTab(d), 3500);
    } else if (t.hasClass("zb-report")) {
      const tr = t.closest("tr");
      await zbFetch("device/diag", { ieee: d.ieee, op: "report", ep: +tr.data("ep"), cluster: +tr.data("cluster"), attr: +tr.data("attr"), type: +tr.data("type"),
        min: +tr.find(".zb-rmin").val(), max: +tr.find(".zb-rmax").val(), change: +tr.find(".zb-rch").val() });
      setTimeout(() => zbFetch("device/diag", { ieee: d.ieee, op: "reporting" }).then(() => setTimeout(() => ZB.open === d.ieee && ZB.tab === "reporting" && zbDetailTab(d), 2500)), 1500);
    } else if (t.hasClass("zb-gact")) {
      await zbGroupAct(t, d);
      zbDetailTab(d);
    } else if (t.hasClass("zb-optsave")) await zbOptionsSave(d);
    else if (t.hasClass("zb-act")) await zbDevAction(d, t.data("act"));
  } catch (err) {
    zbError(err);
  }
}

async function zbDevAction(d, what) {
  const n = d.name || d.ieee;
  if (what === "rename") {
    const name = ($("#zbRename").val() || "").trim();
    if (!name) return;
    await zbFetch("device/rename", { ieee: d.ieee, name });
    d.name = name;
    zbRender();
    zbDlgHead();
    zbMsg(zbUi("renamed"));
  } else if (what === "reinterview") {
    if (!confirm(zbT("dev.reinterviewQ", { n }))) return;
    await zbFetch("device/reinterview", { ieee: d.ieee });
    zbMsg(zbT("dev.reinterviewing", { n }));
  } else if (what === "remove" || what === "force") {
    if (!confirm(zbT(what === "force" ? "dev.forceQ" : "dev.removeQ", { n }))) return;
    await zbFetch("device/remove", { ieee: d.ieee, force: what === "force" });
    ZB.devs.delete(d.ieee);
    zbDetailClose();
    zbRender();
  }
}


// ---- map: d3-force (as homed-web), drag, filters ----
async function zbMapLoad(scan) {
  try {
    if (scan) {
      await zbFetch("map", {});
      $("#zbMapInfo").text(zbT("map.scanning"));
      let n = 0;
      const wait = async () => {
        const m = await zbFetch("map");
        if ((m.busy || !m.ts) && ++n < 20) return setTimeout(wait, 1500);
        ZB.map = m;
        zbMapDraw();
      };
      return setTimeout(wait, 1500);
    }
    ZB.map = await zbFetch("map");
    if (!ZB.map.ts) return zbMapLoad(true);
    zbMapDraw();
  } catch (e) {
    zbError(e);
  }
}

function zbMapLinks() {
  const m = ZB.map, nodes = m.nodes, byNwk = new Map();
  nodes.forEach((n) => !byNwk.has(n.nwk) && byNwk.set(n.nwk, n)); // coordinator first: never shadowed
  m.links.forEach((l) => { // neighbors that are not in the device DB: shown as unknown nodes
    if (l.kind !== "lqi" || byNwk.has(l.to) || !l.toIeee) return;
    const n = { ieee: l.toIeee, nwk: l.to, type: l.toType === "router" ? "router" : "end", name: "? " + l.to, unknown: true };
    nodes.push(n);
    byNwk.set(l.to, n);
  });
  const o = (id) => document.getElementById(id).checked;
  const seen = new Map();
  m.links.forEach((l) => {
    const a = byNwk.get(l.from), b = byNwk.get(l.to);
    if (!a || !b) return;
    if (l.kind === "bind") return o("zbMapBind") && seen.set("b" + l.from + l.to + l.cluster, { a, b, kind: "bind", cluster: l.cluster });
    const kind = a.type === "coordinator" || b.type === "coordinator" ? "co" : a.type === "end" || b.type === "end" ? "re" : "rr";
    if (!o({ co: "zbMapCo", re: "zbMapRE", rr: "zbMapRR" }[kind])) return;
    const key = [l.from, l.to].sort().join("-"), cur = seen.get(key);
    if (!cur) seen.set(key, { a, b, kind, lqi: l.lqi, rel: l.rel });
    else cur.lqi = Math.max(cur.lqi, l.lqi); // both directions: best link quality
  });
  return [...seen.values()];
}

let zbD3 = null; // d3 subset (js/d3.min.js, same library as homed-web), loaded only when the map tab opens
function zbMapLib() {
  return (zbD3 ||= new Promise((ok, fail) => {
    const sc = document.createElement("script");
    sc.src = "/js/d3.min.js";
    sc.onload = ok;
    sc.onerror = () => { zbD3 = null; fail(new Error("d3.min.js")); };
    document.head.appendChild(sc);
  }));
}

async function zbMapDraw() {
  const svg = document.getElementById("zbMap"), m = ZB.map;
  if (!svg || !m) return;
  try { await zbMapLib(); } catch (e) { return zbError(e); }
  const W = svg.clientWidth || 800, H = svg.clientHeight || 520, P = ZB.mapPos;
  svg.setAttribute("viewBox", "0 0 " + W + " " + H);
  const links = zbMapLinks(), lbl = document.getElementById("zbMapLbl").checked, lq = document.getElementById("zbMapLqi").checked;
  const col = (q) => (q >= 150 ? "#198754" : q >= 80 ? "#fd7e14" : "#dc3545");
  const nodes = m.nodes.map((n) => Object.assign(P[n.ieee] ||= n.type === "coordinator" ? { fx: W / 2, fy: H / 2 } : {}, { n })); // positions survive redraws
  const byIeee = new Map(nodes.map((x) => [x.n.ieee, x]));
  links.forEach((l) => { l.source = byIeee.get(l.a.ieee); l.target = byIeee.get(l.b.ieee); });
  const root = d3.select(svg);
  root.selectAll("*").remove();
  if (ZB.mapSim) ZB.mapSim.stop();
  const ln = root.append("g").selectAll("line").data(links).join("line")
    .attr("stroke", (l) => (l.kind === "bind" ? "#6f42c1" : lq ? col(l.lqi) : "#6c757d"))
    .attr("stroke-width", (l) => (l.kind !== "bind" && lq ? 1 + (l.lqi / 255) * 4 : 1.5))
    .attr("stroke-dasharray", (l) => (l.kind === "bind" || l.kind === "re" ? "5 4" : null));
  ln.append("title").text((l) => l.a.name + " ↔ " + l.b.name + (l.kind === "bind" ? " bind " + zbCl(l.cluster) : " LQI " + l.lqi + " (" + l.rel + ")"));
  const lt = root.append("g").selectAll("text").data(lbl ? links.filter((l) => l.kind !== "bind") : []).join("text")
    .attr("font-size", 10).attr("fill", (l) => (lq ? col(l.lqi) : "#6c757d")).text((l) => l.lqi);
  const g = root.append("g").selectAll("g").data(nodes).join("g").attr("class", "zb-node").style("cursor", "grab");
  const r = (x) => (x.n.type === "coordinator" ? 14 : x.n.type === "router" ? 10 : 7);
  g.append("circle").attr("r", r).attr("fill", (x) => (x.n.type === "coordinator" ? "#0d6efd" : x.n.type === "router" ? "#20c997" : "#adb5bd"))
    .attr("stroke", (x) => (x.n.online === false ? "#dc3545" : "#fff")).attr("stroke-width", 2)
    .append("title").text((x) => x.n.name + " · " + x.n.type + " · " + x.n.nwk + " · " + x.n.ieee);
  if (lbl) g.append("text").attr("x", (x) => r(x) + 3).attr("y", 4).attr("font-size", 12).attr("fill", "currentColor").text((x) => x.n.name || x.n.ieee);
  const sim = (ZB.mapSim = d3.forceSimulation(nodes)
    .force("link", d3.forceLink(links.filter((l) => l.kind !== "bind")).distance(120))
    .force("charge", d3.forceManyBody().strength(-300))
    .force("x", d3.forceX(W / 2).strength(0.03)).force("y", d3.forceY(H / 2).strength(0.03))
    .on("tick", () => {
      nodes.forEach((x) => { x.x = Math.min(W - 30, Math.max(30, x.x)); x.y = Math.min(H - 20, Math.max(20, x.y)); });
      ln.attr("x1", (l) => l.source.x).attr("y1", (l) => l.source.y).attr("x2", (l) => l.target.x).attr("y2", (l) => l.target.y);
      lt.attr("x", (l) => (l.source.x + l.target.x) / 2).attr("y", (l) => (l.source.y + l.target.y) / 2);
      g.attr("transform", (x) => "translate(" + x.x + "," + x.y + ")");
    }));
  g.call(d3.drag()
    .on("start", (e, x) => { if (!e.active) sim.alphaTarget(0.3).restart(); x.fx = x.x; x.fy = x.y; })
    .on("drag", (e, x) => { x.fx = e.x; x.fy = e.y; })
    .on("end", (e) => { if (!e.active) sim.alphaTarget(0); })); // dragged node stays pinned
  if (nodes.every((x) => x.x != null && x.placed)) sim.alpha(0.1);
  nodes.forEach((x) => (x.placed = true));
  $("#zbMapInfo").text(zbT("map.info", { n: m.nodes.length, l: links.length, t: m.ts ? new Date(m.ts * 1000).toLocaleTimeString() : "—" }));
}

// ---- groups (https://github.com/xyzroe/xzg_zigbee_coordinator/blob/main/docs/ZIGBEE_INTERFACES.md §9): GET/POST /api/zigbee/groups {action: create|delete|member|set} ----
async function zbGroupsLoad() {
  ZB.groups = ((await zbFetch("groups")) || {}).groups || [];
  return ZB.groups;
}

function zbGrpBtn(act, text, data, cls) {
  return '<button type="button" class="btn btn-sm ' + (cls || "btn-outline-secondary") + ' zb-gact" data-act="' + act + '"' +
    Object.entries(data || {}).map(([k, v]) => " data-" + k + '="' + zbEsc(v) + '"').join("") + ">" + zbEsc(text) + "</button>";
}

// a group is controlled as a device with one endpoint: the clusters all members have (known after their details are loaded)
function zbGrpCtl(g) {
  const eps = (g.members || []).map((m) => (((ZB.devs.get(m.ieee) || {}).ep || []).find((e) => e.ep === m.ep) || {}).in || []);
  const d = { ieee: "", state: g.state || {}, exposes: (g.exposes || []).filter((e) => e.access !== "r"), ep: [{ ep: 1, in: (eps[0] || []).filter((c) => eps.every((l) => l.includes(c))) }] };
  if (!d.exposes.length) return "";
  const m = zbModel(d);
  return m.ctl.map((c) => zbCtlHtml(d, c)).join("") + m.cfg.map((c) => zbCfgRow(d, c)).join("");
}

function zbGroupHtml(g) {
  const ctl = zbGrpCtl(g);
  const mem = (g.members || []).map((m) => "<li>" + zbEsc(m.name || m.ieee) + " <code>" + zbEsc(m.ieee) + "</code> EP " + m.ep + " " +
    zbGrpBtn("member", zbT("dev.remove"), { id: g.id, ieee: m.ieee, ep: m.ep, cmd: "remove" }) + "</li>").join("");
  const devs = [...ZB.devs.values()].filter((d) => d.type !== "coordinator");
  return '<div class="card mb-2" data-gid="' + g.id + '"><div class="card-body p-2"><div class="d-flex align-items-center gap-2 mb-1"><b>' + zbEsc(g.name) + "</b> <span class='text-body-secondary'>#" + g.id +
    "</span> <span class='badge rounded-pill " + (g.online ? "text-bg-success" : "text-bg-secondary") + "'>" + zbT("av." + (g.online ? "online" : "offline")) + "</span><span class='ms-auto'>" +
    zbGrpBtn("delete", zbT("g.del"), { id: g.id }, "btn-outline-danger") + "</span></div>" +
    (ctl ? '<div class="zb-gctl mb-2">' + ctl + "</div>" : "") +
    '<ul class="small mb-1">' + (mem || "<li class='text-body-secondary'>" + zbT("g.noMembers") + "</li>") + "</ul>" +
    '<div class="d-flex gap-1"><select class="form-select form-select-sm w-auto zb-gdev">' + devs.map((d) => '<option value="' + d.ieee + '">' + zbEsc(d.name || d.ieee) + "</option>").join("") +
    '</select><input class="form-control form-control-sm zb-gep" type="number" min="1" max="240" value="1" style="width:5em">' + zbGrpBtn("member", zbT("g.add"), { id: g.id, cmd: "add" }) + "</div></div></div>";
}

async function zbGroupsRender() {
  try {
    const gs = await zbGroupsLoad();
    $("#zbGrpList").html(gs.map(zbGroupHtml).join("") || '<div class="text-body-secondary">' + zbT("g.none") + "</div>");
  } catch (e) {
    $("#zbGrpList").html('<div class="text-danger">' + zbEsc(e.message) + "</div>");
  }
}

function zbDevGroupsHtml(d, gs) {
  const rows = [];
  gs.forEach((g) => (g.members || []).filter((m) => m.ieee === d.ieee).forEach((m) =>
    rows.push("<tr><td>" + zbEsc(g.name) + " #" + g.id + "</td><td>" + m.ep + "</td><td>" + zbGrpBtn("member", zbT("dev.remove"), { id: g.id, ieee: d.ieee, ep: m.ep, cmd: "remove" }) + "</td></tr>")));
  const eps = (d.ep || []).map((e) => e.ep);
  return '<table class="table table-sm mb-2 w-auto"><thead><tr><th>' + zbT("d.group") + "</th><th>EP</th><th></th></tr></thead><tbody>" +
    (rows.join("") || "<tr><td colspan=3 class='text-body-secondary'>" + zbT("g.none") + "</td></tr>") + "</tbody></table>" +
    (gs.length ? '<div class="d-flex gap-1"><select class="form-select form-select-sm w-auto zb-gsel">' + gs.map((g) => '<option value="' + g.id + '">' + zbEsc(g.name) + " #" + g.id + "</option>").join("") +
      '</select><select class="form-select form-select-sm w-auto zb-gep">' + eps.map((e) => "<option>" + e + "</option>").join("") + "</select>" +
      zbGrpBtn("member", zbT("g.add"), { ieee: d.ieee, cmd: "add" }) + "</div>" : "");
}

// one click handler for the Groups tab and the Groups tab of the device card (button data-* = the request)
async function zbGroupAct(t, d) {
  const box = t.closest(".card, #zbDetailBody, #zbPaneGroups");
  const a = t.data("act");
  if (a === "create") {
    const id = +$("#zbGrpId").val();
    const b = { action: "create", id };
    const name = ($("#zbGrpName").val() || "").trim();
    if (name) b.name = name;
    await zbFetch("groups", b);
    $("#zbGrpId, #zbGrpName").val("");
  } else if (a === "delete") {
    if (!confirm(zbT("g.delQ", { n: t.data("id") }))) return;
    await zbFetch("groups", { action: "delete", id: +t.data("id") });
  } else {
    const b = { action: "member", cmd: t.data("cmd"), id: +(t.data("id") || box.find(".zb-gsel").val()), ieee: t.data("ieee") || box.find(".zb-gdev").val(),
      ep: +(t.data("ep") || box.find(".zb-gep").val()) };
    t.prop("disabled", true).text("…");
    try {
      await zbFetch("groups", b);
    } catch (e) {
      // the device did not answer (asleep / gone): offer to drop the membership without it (homed removeGroup force)
      if (b.cmd !== "remove" || !confirm(zbT("g.forceQ"))) throw e;
      await zbFetch("groups", { ...b, force: true });
    }
  }
  if (!d) zbGroupsRender();
}

const zbGrpOf = (el) => (ZB.groups || []).find((g) => g.id === +(el.closest("[data-gid]") || { dataset: {} }).dataset.gid);
async function zbGroupSend(el, g, k, v, show = true) {
  const box = el.closest(".zb-gctl"), st = (g.state = g.state || {}), old = st[k], draw = () => zbSetHtml(box, zbGrpCtl(g));
  if (show) st[k] = v;
  draw();
  try {
    await zbFetch("groups", { action: "set", id: g.id, values: { [k]: v } });
  } catch (err) {
    if (show && st[k] === v) old === undefined ? delete st[k] : (st[k] = old);
    box._h = null; // the control itself was changed by the user
    draw();
    zbError(err);
  }
}
function zbGroupSet(e) {
  const el = e.target, g = el.classList.contains("zb-set") && zbGrpOf(el), k = el.dataset.key;
  if (!g) return;
  ZB.dragEl = null;
  const v = zbInVal(el, k, (g.state || {})[k]);
  if (v !== undefined) zbGroupSend(el, g, k, v);
}
function zbGroupBtn(e) {
  const t = e.currentTarget, g = zbGrpOf(t), k = t.dataset.key;
  if (!g) return;
  if (t.classList.contains("zb-cmd")) return void zbGroupSend(t, g, k, t.dataset.v, false);
  const o = zbLim(g, k, 5, 35);
  zbGroupSend(t, g, k, Math.max(o.min, Math.min(o.max, (+(g.state || {})[k] || 20) + +t.dataset.v)));
}

function zbTab(name) {
  $("#zbTabs .nav-link").removeClass("active").filter('[data-zbtab="' + name + '"]').addClass("active");
  $("#zbPaneDevices").prop("hidden", name !== "devices");
  $("#zbPaneMap").prop("hidden", name !== "map");
  $("#zbPaneGroups").prop("hidden", name !== "groups");
  if (name === "groups") zbGroupsRender();
  $("#zbPaneSettings").prop("hidden", name !== "settings");
  if (name === "map") (ZB.map ? zbMapDraw : zbMapLoad)();
}

// ---- SSE (zb_* events on the existing /events stream) ----
function zbOnStatus(s) {
  if (!s || typeof s !== "object") return;
  ZB.status = s;
  zbNotice(0);
  zbPaintStatus();
  if (s.permitJoin !== undefined && Math.abs(s.permitJoin - zbPermitLeft()) > 2) zbPermitSet(s.permitJoin);
}

function zbOnDevice(x) {
  if (!x || !x.ieee) return;
  const d = ZB.devs.get(x.ieee);
  if (!d) {
    ZB.devs.set(x.ieee, x);
    zbRender();
  } else {
    if (d.lib !== x.lib || d.interview !== x.interview) (d.hyd = false), (d.try = 0); // new exposes
    Object.assign(d, x);
    zbUpdate(d);
  }
  zbHydrate();
}

function zbOnState(x) {
  const d = x && ZB.devs.get(x.ieee);
  if (!d) return;
  const v = x.values || {};
  d.state = { ...(d.state || {}), ...v };
  for (const k in d.pend || {}) if (k in v || (zbBase(k) === "cover" && Object.keys(v).some((y) => zbBase(y) === "position"))) delete d.pend[k];
  if (v.linkQuality != null) d.lqi = v.linkQuality;
  d.lastSeen = Math.floor(Date.now() / 1000);
  d.online = true;
  zbUpdate(d);
}

function zbOnEvent(x) {
  if (!x || !x.event) return;
  const d = x.ieee ? ZB.devs.get(x.ieee) : null;
  const n = (d && (d.name || d.model)) || x.ieee || "";
  const t = { joined: "ev.joined", interviewFinished: "ev.interviewFinished", left: "ev.left", libraryMissing: "ev.libraryMissing", limitReached: "ev.limitReached" }[x.event];
  if (t) zbMsg(zbT(t, { n }));
  if (x.event === "left" && x.ieee) {
    if (ZB.open === x.ieee) zbDetailClose();
    ZB.devs.delete(x.ieee);
    zbRender();
  }
  if (["joined", "interviewFinished", "limitReached"].includes(x.event)) setTimeout(zbLoadDevices, 1000);
}

function zigbeeSse(es) {
  [["zb_status", zbOnStatus], ["zb_device", zbOnDevice], ["zb_state", zbOnState], ["zb_event", zbOnEvent], ["zb_ota", (x) => (zbRing(x), zbOtaTake(x))], ["zb_permit", (x) => x && typeof x.permitJoin === "number" && zbPermitSet(x.permitJoin)]].forEach(([ev, fn]) =>
    es.addEventListener(ev, (e) => {
      if (!ZB.live) return;
      try {
        fn(JSON.parse(e.data));
      } catch (err) {
        console.warn("zigbee:", ev, err);
      }
    })
  );
}

// ---- settings (ZCFG of §6): read from GET /api/zigbee/settings, saved by the common form.saveParams (/saveParams) ----
function zbFillForm(cfg) {
  ZB.cfg = { ...ZB.cfg, ...cfg };
  ZB_DEV_FIELDS.forEach((k) => {
    if (ZB.cfg[k] === undefined) return; // a partial answer leaves the field as it is
    const el = document.getElementById(k);
    if (el.type === "checkbox") el.checked = !!ZB.cfg[k];
    else {
      if (el.tagName === "SELECT" && !$(el).find("option[value='" + ZB.cfg[k] + "']").length) el.add(new Option(ZB.cfg[k], ZB.cfg[k])); // non-default baud
      el.value = ZB.cfg[k];
    }
  });
  zbFormDep();
  if (typeof dirtyInit === "function") dirtyInit(); // shared unsaved marker: baseline = the loaded values
  if (ZB.cfg.zbLibDef) zbPaintStatus(); // the library warning needs the default URL
}

// zbPort: 0 off, 1|2 = that UART in local mode (its radio type follows the UART role, Hardware page), 3 = remote TCP
function zbFormDep() {
  const port = +document.getElementById("zbPort").value, uart = port === 1 || port === 2;
  $("#zbUrl").prop("disabled", port !== 3);
  $("#zbAdapter").prop("disabled", port !== 3);
  if (uart && ZB.cfg && ZB.cfg["zbAdp" + port] >= 0) $("#zbAdapter").val(ZB.cfg["zbAdp" + port]);
  if (!uart && ZB.cfg) $("#zbAdapter").val(ZB.cfg.zbAdapter);
  $(".zb-dep-uart").toggle(uart);
}

// ---- network parameters: the saved ones (read-only) and those for a new network ("" = generated) ----
// the same rules as zb_net_req_parse() of the component
function zbNetCheck(id, v) {
  const x = v.trim().replace(/^0x/i, "").replace(/[:\- ]/g, ""), len = { zbPanId: 4, zbExtPanId: 16, zbNetKey: 32 }[id];
  if (!x) return true;
  if (!/^[0-9a-f]+$/i.test(x) || x.length > len || (id !== "zbPanId" && x.length !== len) || /^(0+|f+)$/i.test(id === "zbPanId" ? x.padStart(4, "0") : x)) return false;
  return id !== "zbPanId" || parseInt(x, 16) < 0xfffe;
}

function zbNetValid(e) {
  const el = e.target;
  el.setCustomValidity(zbNetCheck(el.id, el.value) ? "" : zbT("net.bad." + el.id));
  el.classList.toggle("is-invalid", !el.checkValidity());
}

async function zbNetLoad() {
  let n = {};
  try {
    n = await zbFetch("network");
  } catch {
    /* coordinator off or an older firmware */
  }
  ZB.net = n;
  if (!ZB.live) return;
  $("#zbNetNow").prop("hidden", !n.exists);
  if (!n.exists) return;
  $("#zbNowCh").text(n.channel);
  $("#zbNowPan").text(n.panId);
  $("#zbNowExt").text(n.extPanId);
  $("#zbNowKey").text(n.keyKnown ? "\u2022".repeat(16) : zbT("net.keyNo"));
  $("#zbKeyShow").text(zbT("net.show"));
  $("#zbKeyShow, #zbKeyCopy").prop("hidden", !n.keyKnown);
}

const zbNetKey = () => zbFetch("network?key=1").then((n) => n.key || "");

async function zbKeyShow() {
  if (ZB.keyOn) return (ZB.keyOn = false), zbNetLoad();
  try {
    $("#zbNowKey").text(await zbNetKey());
    $("#zbKeyShow").text(zbT("net.hide"));
    ZB.keyOn = true;
  } catch (e) {
    zbError(e);
  }
}

async function zbKeyCopy() {
  try {
    const key = await zbNetKey();
    if (navigator.clipboard) await navigator.clipboard.writeText(key);
    else { // plain http
      const t = $("<textarea>").val(key).appendTo("body").trigger("select");
      document.execCommand("copy");
      t.remove();
    }
    $("#zbKeyCopy").text(zbT("net.copied"));
    setTimeout(() => $("#zbKeyCopy").text(zbT("net.copy")), 2000);
  } catch (e) {
    zbError(e);
  }
}

// "Overwrite the network": the common submit with ZB.over set
function zbNetOver() {
  const f = document.getElementById("zbCfgForm");
  if (!+document.getElementById("zbPort").value) return zbMsg(zbT("err.disabled"), true);
  if (!f.reportValidity()) return;
  ZB.over = true;
  f.requestSubmit(document.getElementById("zbCfgSave"));
  ZB.over = false;
}

// Submit of the settings: 0 = the network of the radio stays, 1 = the user confirmed to overwrite it, -1 = cancelled
function zbNetAsk() {
  const c = ZB.cfg || {}, el = document.getElementById("zbChannel"), port = +document.getElementById("zbPort").value;
  const own = $(".zb-net").toArray().some((x) => x.value.trim());
  const same = port && port === +c.zbPort && (port !== 3 || document.getElementById("zbUrl").value === c.zbUrl); // else: another radio, adopted
  if (!ZB.over && !(same && ZB.net && ZB.net.exists && (own || (+el.value || 11) !== (+c.zbChannel || 11)))) return 0;
  if (confirm(zbT("net.overQ", { ch: +el.value || 11 }))) return 1;
  return -1;
}

// ---- page life cycle ----
function zigbeeStop() {
  ZB.live = false;
  clearInterval(ZB.poll);
  clearInterval(ZB.tick);
  if (ZB.io) ZB.io.disconnect();
  ZB.vis.clear();
  zbDetailClose();
}

function zigbeeInit() {
  zigbeeStop();
  ZB.live = true;
  const ch = document.getElementById("zbChannel");
  if (ch.options.length === 1) for (let i = 11; i <= 26; i++) ch.add(new Option(i, i));
  $("#zbCfgForm").on("change", "#zbPort", zbFormDep).on("input", ".zb-net", zbNetValid);
  $("#zbKeyShow").on("click", zbKeyShow);
  $("#zbKeyCopy").on("click", zbKeyCopy);
  $("#zbNetOver").on("click", zbNetOver);
  ZB.keyOn = false;
  zbNetLoad();
  $("#zbPermitBtn").on("click", zbPermit);
  $("#zbTabs").on("click", "[data-zbtab]", (e) => zbTab(e.currentTarget.dataset.zbtab));
  ZB.io = window.IntersectionObserver && new IntersectionObserver((l) => l.forEach((x) => ZB.vis[x.isIntersecting ? "add" : "delete"](x.target.dataset.ieee)), { rootMargin: "300px" });
  $("#zbSearch, #zbSort").on("input change", zbRender);
  $("#zbSort").val(zbStore(localStorage, "zbSort") || "name").on("change", (e) => zbStore(localStorage, "zbSort", e.target.value));
  $("#zbChips").on("click", "[data-cat]", (e) => ((ZB.cat = e.currentTarget.dataset.cat), zbRender()));
  $("#zbEmpty").on("click", "#zbEmptyPj", zbPermit);
  $("#zbCoordBtn").on("click", () => zbDetailOpen("coord"));
  $("#zbGrid").on("click", (e) => {
    if (zbCmdClick(e) || e.target.closest("input,select,label,.zc-row,.form-switch")) return;
    const c = e.target.closest(".zc-w");
    if (c) zbDetailOpen(c.dataset.ieee);
  }).on("change", zbSetChange).on("input", zbInput);
  $("#zbDlg").on("change", (e) => { const i = e.target; if (i.id === "zbOtaFile" && i.files[0]) zbOtaUpload(i.files[0]); else if ((i.id === "zbOtaBlk" || i.id === "zbOtaPer") && ZB.ota) zbOtaTuneSet(); else if (i.id === "zbOtaForce" && ZB.ota) (ZB.ota.force = i.checked), zbOtaDraw(); }).on("click", zbDetailClick).on("change", zbSetChange).on("input", zbInput).on("close", zbDetailClose);
  $("#zbPics").prop("checked", zbPicsOn()).on("change", (e) => (zbStore(localStorage, "zbPics", e.target.checked ? "1" : "0"), zbPicLoad(), zbRender()));
  zbPicLoad();
  ZB.listAt = 0;
  $("#zbPaneGroups").on("click", ".zb-gact", (e) => zbGroupAct($(e.currentTarget)).catch((err) => (zbError(err), zbGroupsRender()))).on("click", ".zb-cmd,.zb-step", zbGroupBtn).on("change", zbGroupSet).on("input", zbInput);
  $(".zb-mapopt").on("change", () => zbMapDraw());
  $("#zbMapScan").on("click", () => zbMapLoad(true));
  zbFormDep();
  if (!i18next.isInitialized) i18next.on("initialized", () => setTimeout(() => ZB.live && zbRender(), 0));
  zbLoadStatus().then(() => ZB.live && zbLoadDevices());
  zbFillForm({});
  zbFetch("settings").then(zbFillForm).catch((e) => e.status !== 404 && console.warn("zigbee:", e.message));
  ZB.poll = setInterval(() => {
    if (document.hidden) return;
    zbLoadStatus();
  }, 30000); // fallback when SSE is not connected
  ZB.tick = setInterval(() => {
    zbPermitPaint();
    document.querySelectorAll("#zbGrid .zc-seen, #zbDlg .zc-seen").forEach((x) => {
      const t = zbAgo(+x.dataset.ts);
      if (x.textContent !== t) x.textContent = t;
    });
  }, 1000);
}

$(document).ready(zigbeeNavProbe);
