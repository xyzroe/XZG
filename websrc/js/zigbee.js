// /zigbee: local Zigbee coordinator (docs/ZIGBEE_INTERFACES.md §4, §6). REST = /api/zigbee/*, live data = /events
// SSE (zb_status, zb_device, zb_state, zb_event, zb_permit). Called from functions.js: zigbeeInit, zigbeeStop,
// zigbeeSse. Mock without hardware: node tools/web/devserver.mjs mock-zigbee 3000  ->  http://localhost:3000/zigbee

const ZB_API = "/api/zigbee/";
const ZB_DEV_FIELDS = ["zbMode", "zbAdapter", "zbUart", "zbUrl", "zbBaud", "zbChannel", "zbLibUrl", "zbMaxDev", "zbHaDisc", "zbHaPrefix", "zbHomedDisc", "zbHomedPrefix"];
const ZB_TOGGLE = ["switch", "light", "binary"];
const ZB_HYDRATE_MAX = 30; // devices whose values are fetched on load; the rest fill in from zb_state events
const ZB = { live: false, devs: new Map(), status: null, cfg: null, poll: null, tick: null, open: null, tab: "data", listAt: 0,
  permit: { left: 0, at: 0, total: 1 }, sort: { k: "type", dir: 1 }, map: null, mapPos: {} };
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
  alert(zbT("err." + e.message, { defaultValue: e.message || zbT("err.failed") }));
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


function zbPaintStatus() {
  const s = ZB.status;
  if (!s) return;
  const cls = { up: "success", starting: "warning", down: "danger", error: "danger" }[s.state] || "secondary";
  $("#zbState").text(zbT("st.s." + s.state, { defaultValue: s.state || "—" })).attr("class", "badge text-bg-" + cls);
  const lib = s.lib || {};
  $("#zbSummary").text([s.adapter && s.adapter + (s.fw ? " " + s.fw : ""), s.channel && zbT("st.ch", { c: s.channel, p: s.panId }),
    zbT("st.devs") + " " + (s.devices || 0) + "/" + (s.maxDevices || 0),
    zbT("st.lib") + ": " + (lib.state && lib.state !== "off" ? lib.state : zbT("st.libOff"))].filter(Boolean).join(" · "));
  $("#zbPermitBtn").prop("disabled", s.state !== "up");
  if (ZB.live) zbRender();
}

async function zbLoadStatus() {
  try {
    ZB.status = await zbFetch("status");
    zbNotice(0);
    zbPaintStatus();
    if (ZB.status.permitJoin > 0) zbPermitSet(ZB.status.permitJoin);
  } catch (e) {
    ZB.status = null;
    zbNotice(zbT({ 409: "err.disabled", 404: "err.unsupported", 501: "err.unsupported", 503: "err.notReady" }[e.status] || "err.unreachable"));
    $("#zbPermitBtn").prop("disabled", true);
    $("#zbState").attr("class", "badge text-bg-secondary").text("—");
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
  $("#zbPermitTime").prop("disabled", open);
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


// ---- device table: one table, the coordinator is its first row ----
function zbAgo(ts) {
  if (!ts) return zbT("dev.never");
  const s = Math.max(0, Math.floor(Date.now() / 1000) - ts);
  if (s < 5) return zbT("dev.now");
  const t = s < 60 ? s + " s" : s < 3600 ? Math.floor(s / 60) + " min" : s < 86400 ? Math.floor(s / 3600) + " h" : Math.floor(s / 86400) + " d";
  return zbT("dev.ago", { t });
}
const zbEsc = (s) => String(s ?? "").replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);
const zbHex = (n, w = 4) => "0x" + Number(n).toString(16).padStart(w, "0");
const ZB_CL = { 0: "Basic", 1: "Power", 3: "Identify", 4: "Groups", 5: "Scenes", 6: "On/Off", 8: "Level", 10: "Time", 25: "OTA", 33: "GreenPower",
  0x101: "DoorLock", 0x102: "Cover", 0x201: "Thermostat", 0x300: "Color", 0x400: "Illuminance", 0x402: "Temperature", 0x403: "Pressure",
  0x405: "Humidity", 0x406: "Occupancy", 0x500: "IAS Zone", 0x702: "Metering", 0xb04: "Electrical", 0xef00: "Tuya", 0xfcc0: "Lumi" };
const zbCl = (c) => (ZB_CL[c] ? ZB_CL[c] + " " : "") + "(" + zbHex(c) + ")";
const zbVal = (v) => (typeof v === "number" ? String(Math.round(v * 100) / 100) : v == null ? "—" : typeof v === "object" ? JSON.stringify(v) : String(v));

function zbCoordRow() {
  const s = ZB.status || {};
  return { ieee: s.ieee || "", nwk: "0000", name: zbT("dev.coordName"), type: "coordinator", manuf: s.adapter || "", model: s.fw || "", lqi: null,
    lastSeen: null, online: s.state === "up", coord: true, interview: "done" };
}

function zbRows() {
  const q = ($("#zbSearch").val() || "").toLowerCase(), ft = $("#zbFType").val(), fa = $("#zbFAvail").val();
  const rows = [zbCoordRow(), ...ZB.devs.values()].filter((d) => {
    if (ft && d.type !== ft && !(ft === "coordinator" && d.coord)) return false;
    const on = d.online !== false;
    if (fa && (fa === "online") !== on) return false;
    return !q || [d.name, d.ieee, d.nwk, d.manuf, d.model].some((x) => String(x || "").toLowerCase().includes(q));
  });
  const { k, dir } = ZB.sort, ord = { coordinator: 0, router: 1, end: 2 };
  rows.sort((a, b) => {
    if (a.coord) return -1;
    if (b.coord) return 1;
    let x = a[k], y = b[k];
    if (k === "type") (x = ord[x] ?? 3), (y = ord[y] ?? 3);
    if (k === "model") (x = (a.manuf || "") + a.model), (y = (b.manuf || "") + b.model);
    if (k === "online") (x = a.online !== false ? 1 : 0), (y = b.online !== false ? 1 : 0);
    if (x == null) return 1;
    if (y == null) return -1;
    return (typeof x === "number" ? x - y : String(x).localeCompare(String(y))) * dir || String(a.name).localeCompare(String(b.name));
  });
  return rows;
}

// fallback units by state key (base without "_<ep>"), used when the device has no expose for the key
const ZB_UNITS = { temperature: "°C", humidity: "%", moisture: "%", pressure: "kPa", illuminance: "lx", co2: "ppm", battery: "%", voltage: "V",
  current: "A", power: "W", energy: "kWh", pm1: "µg/m³", pm10: "µg/m³", pm25: "µg/m³", voc: "ppb", formaldehyde: "mg/m³" };
const ZB_PRIO = ["status", "temperature", "humidity", "co2", "pressure", "illuminance", "occupancy", "contact", "power", "battery", "level", "action"];
const zbBase = (k) => k.replace(/_\d+$/, "");
function zbUnit(d, k) {
  const e = (d.exposes || []).find((x) => (x.key || x.name) === k);
  return (e && e.unit) || ZB_UNITS[zbBase(k)] || "";
}
function zbFmt(d, k, v) {
  const u = zbUnit(d, k);
  return zbVal(v) + (u ? " " + u : "");
}

function zbKeyVals(d) {
  if (d.coord) return "";
  const st = d.state || {}, all = Object.keys(st).filter((k) => k !== "linkQuality");
  const ks = [];
  ZB_PRIO.forEach((p) => all.forEach((k) => zbBase(k) === p && !ks.includes(k) && ks.push(k)));
  all.forEach((k) => !ks.includes(k) && ks.push(k));
  return ks.slice(0, 4).map((k) => '<span class="badge text-bg-light border me-1">' + zbEsc(k) + ": " + zbEsc(zbFmt(d, k, st[k])) + "</span>").join("");
}

// power icon from API "power" (Basic 0x0007, homed rules): mains = plug, battery = battery with %, unknown = nothing
const ZB_SVG_PLUG = '<path d="M5 1v4M11 1v4M3 5h10v3a5 5 0 0 1-10 0zM8 13v2" fill="none" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"/>';
const ZB_SVG_BAT = '<rect x="1" y="4.5" width="12" height="7" rx="1.5" fill="none" stroke="currentColor" stroke-width="1.3"/><rect x="13.5" y="6.5" width="1.5" height="3" rx=".5"/>';
function zbPwrIcon(d) {
  const p = d.power;
  if (p !== "mains" && p !== "battery") return "";
  const b = (d.state || {}).battery, has = typeof b === "number";
  const tip = p === "mains" ? zbT("dev.pwrMains") : has ? zbT("dev.pwrBattery", { n: Math.round(b) }) : zbT("dev.battery");
  const lvl = p === "battery" && has ? '<rect x="2.5" y="6" height="4" width="' + (9 * Math.max(0, Math.min(100, b)) / 100).toFixed(1) + '"/>' : "";
  const cls = p === "mains" ? "text-primary" : has && b < 20 ? "text-danger" : "text-success";
  return ' <span class="zb-pwr ' + cls + '" title="' + zbEsc(tip) + '"><svg width="16" height="16" viewBox="0 0 16 16" fill="currentColor" style="vertical-align:-3px">' +
    (p === "mains" ? ZB_SVG_PLUG : ZB_SVG_BAT + lvl) + "</svg></span>";
}

function zbRowHtml(d) {
  const typ = zbT("dev." + (d.coord ? "coord" : d.type === "router" ? "router" : "end"));
  const on = d.online !== false;
  const lib = d.coord ? "" : ' <span class="badge text-bg-' + (d.lib === "ok" ? "info" : "secondary") + '">' + zbEsc(zbT("dev.lib." + (d.lib || "none"))) + "</span>";
  const iv = d.coord || d.interview === "done" ? "" : ' <span class="badge text-bg-warning">' + zbEsc(zbT("dev.iv." + d.interview, { defaultValue: d.interview })) + "</span>";
  return '<tr class="zb-dev' + (ZB.open === d.ieee ? " table-active" : "") + '" data-ieee="' + zbEsc(d.ieee) + '" role="button">' +
    "<td><b>" + zbEsc(d.name || d.model || d.ieee) + "</b>" + iv + "</td>" +
    '<td class="font-monospace small">' + zbEsc(d.ieee) + "<br>" + zbEsc(d.nwk) + "</td>" +
    "<td>" + typ + zbPwrIcon(d) + "</td>" +
    "<td>" + zbEsc(d.manuf || "") + "<br><small>" + zbEsc(d.model || "") + "</small>" + lib + "</td>" +
    "<td>" + (d.lqi == null ? "—" : d.lqi) + "</td>" +
    '<td class="zb-seen" data-ts="' + (d.lastSeen || 0) + '">' + (d.coord ? "—" : zbAgo(d.lastSeen)) + "</td>" +
    '<td><span class="badge text-bg-' + (on ? "success" : "danger") + '">' + zbT("av." + (on ? "online" : "offline")) + "</span></td>" +
    "<td>" + zbKeyVals(d) + "</td></tr>";
}

function zbRender() {
  const tb = document.getElementById("zbDevList");
  if (!tb) return;
  const sp = zbT("f.search");
  if (sp !== "f.search" && !sp.startsWith("p.zb")) $("#zbSearch").attr("placeholder", sp); // after i18next is ready
  const rows = zbRows();
  let h = rows.map(zbRowHtml).join("");
  if (!ZB.devs.size) h += '<tr><td colspan="8" class="text-body-secondary">' + zbT("dev.empty") + "</td></tr>";
  const keep = ZB.open && rows.some((r) => r.ieee === ZB.open) ? document.getElementById("zbDetail") : null;
  tb.innerHTML = h;
  $(".zb-devs th[data-sort]").each((_, th) => $(th).toggleClass("zb-sorted", th.dataset.sort === ZB.sort.k).attr("data-dir", ZB.sort.dir));
  if (keep) $(tb).find('tr[data-ieee="' + ZB.open + '"]').after(keep);
  else if (ZB.open) zbDetailOpen(ZB.open);
}

async function zbLoadDevices() {
  try {
    const r = await zbFetch("devices");
    const seen = new Set();
    (r.devices || []).forEach((d) => {
      seen.add(d.ieee);
      ZB.devs.set(d.ieee, { ...(ZB.devs.get(d.ieee) || {}), ...d });
    });
    [...ZB.devs.keys()].forEach((k) => !seen.has(k) && ZB.devs.delete(k));
    ZB.listAt = Date.now();
    zbRender();
    // values for the "key values" column: device details of the first devices, the rest by SSE
    for (const d of [...ZB.devs.values()].filter((x) => !x.state).slice(0, 30)) {
      if (!ZB.live) break;
      try {
        Object.assign(d, await zbFetch("device?ieee=" + d.ieee));
      } catch {
        /* next time */
      }
    }
    zbRender();
  } catch (e) {
    if (e.status !== 409) console.warn("zigbee:", e.message);
  }
}

function zbMsg(text) {
  $("#zbDevMsg").text(text);
}

// ---- expanded row: tabs Data / Binds / Reporting / Endpoints / Actions / Diagnostics ----
const ZB_DTABS = ["data", "attrs", "binds", "reporting", "endpoints", "options", "actions", "diag"];

function zbDetailOpen(ieee) {
  $("#zbDetail").remove();
  ZB.open = ieee;
  const tr = $('#zbDevList tr[data-ieee="' + ieee + '"]');
  if (!tr.length) return;
  $("#zbDevList tr").removeClass("table-active");
  tr.addClass("table-active");
  const d = ieee === (ZB.status || {}).ieee ? zbCoordRow() : ZB.devs.get(ieee);
  const tabs = d.coord ? ["data", "diag"] : ZB_DTABS;
  if (!tabs.includes(ZB.tab)) ZB.tab = "data";
  tr.after('<tr id="zbDetail"><td colspan="8" class="bg-body-tertiary"><ul class="nav nav-pills nav-sm mb-2">' +
    tabs.map((t) => '<li class="nav-item"><button class="nav-link py-1' + (t === ZB.tab ? " active" : "") + '" data-dtab="' + t + '">' + zbT("d.tab." + t) + "</button></li>").join("") +
    '</ul><div id="zbDetailBody"></div></td></tr>');
  zbDetailTab(d);
}

async function zbDetailTab(d) {
  const body = $("#zbDetailBody").html('<div class="text-body-secondary">…</div>');
  const t = ZB.tab;
  try {
    if (d.coord) return body.html(t === "data" ? zbCoordHtml() : "<pre class='small mb-0'>" + zbEsc(JSON.stringify(ZB.status, null, 1)) + "</pre>");
    const full = await zbFetch("device?ieee=" + d.ieee);
    Object.assign(d, full);
    if (t === "data") body.html(zbDataHtml(d));
    else if (t === "endpoints") body.html(zbEpHtml(d));
    else if (t === "actions") body.html(zbActionsHtml(d));
    else if (t === "options") body.html(zbOptionsHtml(d));
    else {
      const g = await zbFetch("diag?ieee=" + d.ieee);
      if (t === "binds") body.html(zbBindsHtml(d, g));
      else if (t === "reporting") body.html(zbRepHtml(d, g));
      else if (t === "attrs") body.html(zbAttrsHtml(d, g));
      else body.html("<pre class='small mb-0' style='max-height:400px'>" + zbEsc(JSON.stringify({ device: full, diag: g }, null, 1)) + "</pre>");
    }
  } catch (e) {
    body.html('<div class="text-danger">' + zbEsc(e.message) + "</div>");
  }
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

function zbCtl(d, key, e) {
  const v = (d.state || {})[key];
  const acc = e && e.type;
  if (key === "status" || /^status_\d+$/.test(key))
    return '<div class="form-check form-switch m-0"><input class="form-check-input zb-set" type="checkbox" data-key="' + key + '"' + (v === "on" ? " checked" : "") + "></div>";
  if (e && Array.isArray(e.enum))
    return '<select class="form-select form-select-sm w-auto zb-set" data-key="' + key + '">' + e.enum.map((o) => "<option" + (o === v ? " selected" : "") + ">" + zbEsc(o) + "</option>").join("") + "</select>";
  if (acc === "number" || /level|colorTemperature/.test(key))
    return '<input class="form-control form-control-sm w-auto zb-set" type="number" data-key="' + key + '" value="' + zbEsc(v ?? "") + '"' + (e && e.min != null ? ' min="' + e.min + '"' : "") + (e && e.max != null ? ' max="' + e.max + '"' : "") + ">";
  return "";
}

function zbDataHtml(d) {
  const st = d.state || {}, ex = d.exposes || [];
  // composite exposes (light/cover/thermostat) live in their sub-keys (status_1, level, ...): no own row
  const keys = [...new Set([...ex.filter((e) => st[e.key || e.name] !== undefined || !/^(light|cover|thermostat)$/.test(e.type)).map((e) => e.key || e.name), ...Object.keys(st)])];
  const rows = keys.map((k) => {
    const e = ex.find((x) => (x.key || x.name) === k);
    return "<tr><td>" + zbEsc(k) + "</td><td class='zb-v' data-key='" + zbEsc(k) + "'>" + zbEsc(zbFmt(d, k, st[k])) + "</td><td>" + zbCtl(d, k, e) + "</td></tr>";
  });
  const info = zbKv([[zbT("d.interview"), zbEsc(zbT("dev.iv." + d.interview, { defaultValue: d.interview }))],
    [zbT("d.lib"), zbEsc(zbT("dev.lib." + (d.lib || "none"))) + (d.desc ? " · " + zbEsc(d.desc.vendor + " · " + d.desc.text) + " <code>" + zbEsc(d.desc.hash) + "</code>" : "")],
    [zbT("d.power"), zbEsc(d.power)], ["FW", zbEsc(d.fw || "—")], [zbT("d.options"), "<code>" + zbEsc(JSON.stringify(d.options || {})) + "</code>"]]);
  return '<div class="row"><div class="col-lg-7"><table class="table table-sm mb-2"><thead><tr><th>' + zbT("det.exp") + "</th><th>" + zbT("det.val") +
    "</th><th></th></tr></thead><tbody>" + (rows.join("") || "<tr><td colspan=3>" + zbT("det.noExp") + "</td></tr>") + "</tbody></table></div><div class='col-lg-5'>" + info + "</div></div>";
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
  return "<span class='badge text-bg-" + (ZB_AST[st] || "light") + "' title='" + zbEsc(zbT("d.ast." + st + "H")) + "'>" + zbEsc(zbT("d.ast." + st)) +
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

function zbActionsHtml(d) {
  return "<div class='d-flex flex-wrap gap-2 align-items-center'><input class='form-control form-control-sm w-auto' id='zbRename' maxlength='47' value='" + zbEsc(d.name) + "'>" +
    "<button class='btn btn-sm btn-outline-primary zb-act' data-act='rename'>" + zbT("dev.rename") + "</button>" +
    "<button class='btn btn-sm btn-outline-secondary zb-act' data-act='reinterview'>" + zbT("dev.reinterview") + "</button>" +
    "<button class='btn btn-sm btn-outline-danger zb-act' data-act='remove'>" + zbT("dev.remove") + "</button>" +
    "<button class='btn btn-sm btn-danger zb-act' data-act='force'>" + zbT("d.forceRemove") + "</button></div>" +
    "<div class='small text-body-secondary mt-2'>" + zbT("d.actHint") + "</div>";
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
  const t = $(e.target).closest("button");
  if (!t.length) return;
  const d = ZB.devs.get(ZB.open);
  if (t.data("dtab")) {
    ZB.tab = t.data("dtab");
    $("#zbDetail .nav-link").removeClass("active");
    t.addClass("active");
    return zbDetailTab(d || zbCoordRow());
  }
  if (!d) return;
  try {
    if (t.hasClass("zb-aread")) {
      const b = { ieee: d.ieee, op: "attrs" };
      if (t.data("ep") != null) (b.ep = +t.data("ep")), (b.cluster = +t.data("cluster"));
      await zbFetch("device/diag", b);
      t.prop("disabled", true).text("…");
      setTimeout(() => ZB.open === d.ieee && zbDetailTab(d), 3500);
    } else if (t.hasClass("zb-diag")) {
      await zbFetch("device/diag", { ieee: d.ieee, op: t.data("op") });
      t.prop("disabled", true).text("…");
      setTimeout(() => ZB.open === d.ieee && zbDetailTab(d), 3500);
    } else if (t.hasClass("zb-bind") || t.hasClass("zb-unbind")) {
      const un = t.hasClass("zb-unbind");
      const dstSel = un ? t.data("dst") : $("#zbBDst").val();
      const grp = un ? t.data("group") : dstSel === "group" ? +$("#zbBDstEp").val() : "";
      const body = { ieee: d.ieee, op: un ? "unbind" : "bind", ep: +(un ? t.data("ep") : $("#zbBEp").val()), cluster: +(un ? t.data("cluster") : $("#zbBCl").val()) };
      if (grp !== "" && grp != null) body.group = +grp;
      else (body.dst = dstSel), (body.dstEp = +(un ? t.data("dstep") : $("#zbBDstEp").val()));
      await zbFetch("device/diag", body);
      setTimeout(() => ZB.open === d.ieee && zbDetailTab(d), 3500);
    } else if (t.hasClass("zb-report")) {
      const tr = t.closest("tr");
      await zbFetch("device/diag", { ieee: d.ieee, op: "report", ep: +tr.data("ep"), cluster: +tr.data("cluster"), attr: +tr.data("attr"), type: +tr.data("type"),
        min: +tr.find(".zb-rmin").val(), max: +tr.find(".zb-rmax").val(), change: +tr.find(".zb-rch").val() });
      setTimeout(() => zbFetch("device/diag", { ieee: d.ieee, op: "reporting" }).then(() => setTimeout(() => zbDetailTab(d), 2500)), 1500);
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
  } else if (what === "reinterview") {
    if (!confirm(zbT("dev.reinterviewQ", { n }))) return;
    await zbFetch("device/reinterview", { ieee: d.ieee });
    zbMsg(zbT("dev.reinterviewing", { n }));
  } else if (what === "remove" || what === "force") {
    if (!confirm(zbT(what === "force" ? "dev.forceQ" : "dev.removeQ", { n }))) return;
    await zbFetch("device/remove", { ieee: d.ieee, force: what === "force" });
    ZB.devs.delete(d.ieee);
    ZB.open = null;
    zbRender();
  }
}

async function zbSetChange(e) {
  const el = e.target;
  if (!el.classList.contains("zb-set")) return;
  const d = ZB.devs.get(ZB.open);
  if (!d) return;
  const k = el.dataset.key;
  const v = el.type === "checkbox" ? (el.checked ? "on" : "off") : el.type === "number" ? +el.value : el.value;
  const m = /_(\d+)$/.exec(k);
  try {
    await zbFetch("device/set", { ieee: d.ieee, ep: m ? +m[1] : (d.ep && d.ep[0] && d.ep[0].ep) || 1, values: { [m ? k.replace(/_\d+$/, "") : k]: v } });
  } catch (err) {
    zbError(err);
  }
}

// ---- map: SVG, own force layout, drag, filters ----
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

function zbMapLayout(nodes, links, W, H) {
  const P = ZB.mapPos;
  nodes.forEach((n, i) => {
    if (!P[n.ieee]) {
      const r = n.type === "coordinator" ? 0 : n.type === "router" ? 0.25 : 0.4, a = (i / nodes.length) * 2 * Math.PI;
      P[n.ieee] = { x: W / 2 + Math.cos(a) * r * W, y: H / 2 + Math.sin(a) * r * H, fixed: n.type === "coordinator" }; // coordinator stays in the centre
    }
  });
  for (let it = 0; it < 200; it++) { // springs on links, repulsion between all nodes
    nodes.forEach((a) => {
      const pa = P[a.ieee];
      if (pa.fixed) return;
      let fx = (W / 2 - pa.x) * 0.002, fy = (H / 2 - pa.y) * 0.002;
      nodes.forEach((b) => {
        if (a === b) return;
        const pb = P[b.ieee], dx = pa.x - pb.x, dy = pa.y - pb.y, d2 = dx * dx + dy * dy + 1;
        fx += (dx / d2) * 1500;
        fy += (dy / d2) * 1500;
      });
      links.forEach((l) => {
        if (l.a !== a && l.b !== a) return;
        const pb = P[(l.a === a ? l.b : l.a).ieee], dx = pb.x - pa.x, dy = pb.y - pa.y, d = Math.sqrt(dx * dx + dy * dy) + 0.1;
        fx += (dx / d) * (d - 120) * 0.02;
        fy += (dy / d) * (d - 120) * 0.02;
      });
      pa.x = Math.min(W - 30, Math.max(30, pa.x + Math.max(-10, Math.min(10, fx))));
      pa.y = Math.min(H - 20, Math.max(20, pa.y + Math.max(-10, Math.min(10, fy))));
    });
  }
}

function zbMapDraw(relayout = true) {
  const svg = document.getElementById("zbMap"), m = ZB.map;
  if (!svg || !m) return;
  const W = svg.clientWidth || 800, H = svg.clientHeight || 520;
  svg.setAttribute("viewBox", "0 0 " + W + " " + H);
  const links = zbMapLinks(), P = ZB.mapPos, lbl = document.getElementById("zbMapLbl").checked, lq = document.getElementById("zbMapLqi").checked;
  if (relayout) zbMapLayout(m.nodes, links, W, H);
  const col = (q) => (q >= 150 ? "#198754" : q >= 80 ? "#fd7e14" : "#dc3545");
  let h = "";
  links.forEach((l) => {
    const a = P[l.a.ieee], b = P[l.b.ieee];
    const bind = l.kind === "bind";
    const stroke = bind ? "#6f42c1" : lq ? col(l.lqi) : "#6c757d", w = bind ? 1.5 : lq ? 1 + (l.lqi / 255) * 4 : 1.5;
    h += '<line x1="' + a.x + '" y1="' + a.y + '" x2="' + b.x + '" y2="' + b.y + '" stroke="' + stroke + '" stroke-width="' + w + '"' + (bind || l.kind === "re" ? ' stroke-dasharray="5 4"' : "") + "><title>" +
      zbEsc(l.a.name + " ↔ " + l.b.name + (bind ? " bind " + zbCl(l.cluster) : " LQI " + l.lqi + " (" + l.rel + ")")) + "</title></line>";
    if (lbl && !bind) h += '<text x="' + (a.x + b.x) / 2 + '" y="' + (a.y + b.y) / 2 + '" font-size="10" fill="' + stroke + '">' + l.lqi + "</text>";
  });
  m.nodes.forEach((n) => {
    const p = P[n.ieee], r = n.type === "coordinator" ? 14 : n.type === "router" ? 10 : 7;
    const fill = n.type === "coordinator" ? "#0d6efd" : n.type === "router" ? "#20c997" : "#adb5bd";
    h += '<g class="zb-node" data-ieee="' + n.ieee + '" style="cursor:grab"><circle cx="' + p.x + '" cy="' + p.y + '" r="' + r + '" fill="' + fill + '" stroke="' + (n.online === false ? "#dc3545" : "#fff") +
      '" stroke-width="2"><title>' + zbEsc(n.name + " · " + n.type + " · " + n.nwk + " · " + n.ieee) + "</title></circle>" +
      (lbl ? '<text x="' + (p.x + r + 3) + '" y="' + (p.y + 4) + '" font-size="12" fill="currentColor">' + zbEsc(n.name || n.ieee) + "</text>" : "") + "</g>";
  });
  svg.innerHTML = h;
  $("#zbMapInfo").text(zbT("map.info", { n: m.nodes.length, l: links.length, t: m.ts ? new Date(m.ts * 1000).toLocaleTimeString() : "—" }));
}

function zbMapDrag(svg) {
  let drag = null;
  const pt = (e) => {
    const r = svg.getBoundingClientRect(), vb = svg.viewBox.baseVal;
    return { x: ((e.clientX - r.left) / r.width) * vb.width, y: ((e.clientY - r.top) / r.height) * vb.height };
  };
  svg.addEventListener("pointerdown", (e) => {
    const g = e.target.closest(".zb-node");
    if (!g) return;
    drag = ZB.mapPos[g.dataset.ieee];
    svg.setPointerCapture(e.pointerId);
  });
  svg.addEventListener("pointermove", (e) => {
    if (!drag) return;
    Object.assign(drag, pt(e), { fixed: true });
    zbMapDraw(false);
  });
  svg.addEventListener("pointerup", () => (drag = null));
}

function zbTab(name) {
  $("#zbTabs .nav-link").removeClass("active").filter('[data-zbtab="' + name + '"]').addClass("active");
  $("#zbPaneDevices").prop("hidden", name !== "devices");
  $("#zbPaneMap").prop("hidden", name !== "map");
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
  const cur = ZB.devs.get(x.ieee);
  if (!cur) ZB.devs.set(x.ieee, x);
  else Object.assign(cur, x);
  zbRender();
}

function zbOnState(x) {
  const d = x && ZB.devs.get(x.ieee);
  if (!d) return;
  d.state = { ...(d.state || {}), ...(x.values || {}) };
  if (x.values && x.values.linkQuality != null) d.lqi = x.values.linkQuality;
  d.lastSeen = Math.floor(Date.now() / 1000);
  d.online = true;
  const tr = $('#zbDevList tr.zb-dev[data-ieee="' + d.ieee + '"]');
  if (tr.length) tr.replaceWith(zbRowHtml(d));
  if (ZB.open === d.ieee && ZB.tab === "data")
    Object.entries(x.values || {}).forEach(([k, v]) => {
      const td = $('#zbDetail td.zb-v[data-key="' + k + '"]');
      td.text(zbFmt(d, k, v));
      $('#zbDetail .zb-set[data-key="' + k + '"][type=checkbox]').prop("checked", v === "on");
    });
}

function zbOnEvent(x) {
  if (!x || !x.event) return;
  const d = x.ieee ? ZB.devs.get(x.ieee) : null;
  const n = (d && (d.name || d.model)) || x.ieee || "";
  const t = { joined: "ev.joined", interviewFinished: "ev.interviewFinished", left: "ev.left", libraryMissing: "ev.libraryMissing", limitReached: "ev.limitReached" }[x.event];
  if (t) zbMsg(zbT(t, { n }));
  if (x.event === "left" && x.ieee) {
    if (ZB.open === x.ieee) ZB.open = null;
    ZB.devs.delete(x.ieee);
    zbRender();
  }
  if (["joined", "interviewFinished", "limitReached"].includes(x.event)) setTimeout(zbLoadDevices, 1000);
}

function zigbeeSse(es) {
  [["zb_status", zbOnStatus], ["zb_device", zbOnDevice], ["zb_state", zbOnState], ["zb_event", zbOnEvent], ["zb_permit", (x) => x && typeof x.permitJoin === "number" && zbPermitSet(x.permitJoin)]].forEach(([ev, fn]) =>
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

// ---- settings (ZCFG of §6): /api/zigbee/settings, partial POST of the changed keys only ----
function zbReadForm() {
  const o = {};
  ZB_DEV_FIELDS.forEach((k) => {
    const el = document.getElementById(k);
    const v = String($(el).val() ?? "").trim(); // .val(): "" for a select without a matching option
    o[k] = el.id === "zbMode" ? (el.checked ? 1 : 0) : el.type === "checkbox" ? el.checked : el.type === "number" || (el.tagName === "SELECT" && /^\d+$/.test(v)) ? +v : v; // zbMode: 0/1 like the config
  });
  return o;
}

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
  zbDirty();
}

function zbDirty() {
  const now = zbReadForm();
  const changed = Object.keys(now).some((k) => String(now[k]) !== String(ZB.cfg ? ZB.cfg[k] : null));
  $("#zbCfgSave").prop("disabled", !ZB.cfg || !changed);
}

function zbFormDep() {
  const uart = +document.getElementById("zbUart").value;
  $(".zb-dep-url").toggle(uart === 0);
  $(".zb-dep-uart").toggle(uart !== 0);
}

async function zbSave(e) {
  e.preventDefault();
  const now = zbReadForm();
  const patch = {};
  Object.keys(now).forEach((k) => {
    if (String(now[k]) !== String(ZB.cfg[k])) patch[k] = now[k];
  });
  if (!Object.keys(patch).length) return;
  if ((patch.zbMode ?? ZB.cfg.zbMode) === 1 && (patch.zbUart ?? ZB.cfg.zbUart) === 0 && !/^tcp:\/\/\S+/.test(patch.zbUrl ?? ZB.cfg.zbUrl)) return alert(zbT("cf.urlBad"));
  const btn = $("#zbCfgSave").prop("disabled", true);
  const label = btn.text();
  btn.text("…");
  try {
    const r = await zbFetch("settings", patch);
    zbFillForm(r);
    if (r.restart) {
      clearInterval(ZB.poll);
      setTimeout(() => modalConstructor("restartWait"), 2000);
    } else {
      modalConstructor("saveOk");
      zbLoadStatus();
    }
  } catch (err) {
    zbError(err);
    zbDirty();
  }
  btn.text(label);
}


// ---- page life cycle ----
function zigbeeStop() {
  ZB.live = false;
  clearInterval(ZB.poll);
  clearInterval(ZB.tick);
}

function zigbeeInit() {
  zigbeeStop();
  ZB.live = true;
  const ch = document.getElementById("zbChannel");
  if (ch.options.length === 1) for (let i = 11; i <= 26; i++) ch.add(new Option(i, i));
  $("#zbCfgForm").on("submit", zbSave).on("input change", zbDirty);
  $("#zbCfgForm").on("change", "#zbUart", zbFormDep);
  $("#zbPermitBtn").on("click", zbPermit);
  $("#zbTabs").on("click", "[data-zbtab]", (e) => zbTab(e.currentTarget.dataset.zbtab));
  $("#zbSearch, #zbFType, #zbFAvail").on("input change", zbRender);
  $(".zb-devs thead").on("click", "th[data-sort]", (e) => {
    const k = e.currentTarget.dataset.sort;
    ZB.sort = { k, dir: ZB.sort.k === k ? -ZB.sort.dir : 1 };
    zbRender();
  });
  $("#zbDevList").on("click", "tr.zb-dev", (e) => {
    const ieee = e.currentTarget.dataset.ieee;
    if (ZB.open === ieee) {
      ZB.open = null;
      $("#zbDetail").remove();
      $(e.currentTarget).removeClass("table-active");
    } else zbDetailOpen(ieee);
  });
  $("#zbDevList").on("click", "#zbDetail", zbDetailClick).on("change", "#zbDetail", zbSetChange);
  $(".zb-mapopt").on("change", () => zbMapDraw(false));
  $("#zbMapScan").on("click", () => zbMapLoad(true));
  zbMapDrag(document.getElementById("zbMap"));
  $("#zbSearch").attr("placeholder", zbT("f.search"));
  zbFormDep();
  zbLoadStatus().then(() => ZB.live && zbLoadDevices());
  zbFillForm({});
  zbFetch("settings").then(zbFillForm).catch((e) => e.status !== 404 && console.warn("zigbee:", e.message));
  ZB.poll = setInterval(() => {
    if (document.hidden) return;
    zbLoadStatus();
  }, 30000); // fallback when SSE is not connected
  ZB.tick = setInterval(() => {
    zbPermitPaint();
    $("#zbDevList td.zb-seen").each((_, td) => +td.dataset.ts && (td.textContent = zbAgo(+td.dataset.ts)));
  }, 1000);
}

$(document).ready(zigbeeNavProbe);
