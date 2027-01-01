// Bluetooth page (/ble). One mode (bleRole): 0 off, 1 proxy for Home Assistant, 2 the gateway reads the sensors itself.
// Proxy: status from /api?action=1&param=ble. Parser: /api/ble/* and the SSE events ble_status, ble_dev (contract: docs/BLE_INTERFACES.md of
// xzg_ble_component). Look and helpers: ui.js. The settings are a plain form.saveParams (page 12).
const BLE = { live: false, role: 0, devs: new Map(), st: {}, near: new Map(), open: null, tab: "state", pane: "" };
const bleT = (k, o) => i18next.t("p.ble." + k, o);
const bleEl = (id) => document.getElementById(id);
const bleGet = (name) => $.ajax({ url: "/api/ble/" + name, dataType: "json", cache: false });
const bleReason = (r) => bleT("err." + r, { defaultValue: r || i18next.t("c.err") });
const bleMsg = (text, bad) => uiSnack("bleSnack", "bleDlg", text, bad, 4000);
const bleUi = (k, o) => i18next.t("p.zb.ui." + k, o); // words shared with the Zigbee page
const bleOnPage = () => BLE.live && !!bleEl("bleGrid");

// ---- values ----
Object.assign(UI_ICONS, { scale: '<rect x="3" y="4" width="18" height="16" rx="3"/><path d="M7.5 12a4.5 4.5 0 0 1 9 0zM12 12l1.5-2.5"/>', clock: '<circle cx="12" cy="12" r="8.5"/><path d="M12 7v5l3 2"/>' });
// icons that DEV_KI does not know under the same name
const BLE_KI = { door: "door", window: "door", opening: "door", garage_door: "door", moving: "motion", presence: "motion", button: "remote", dimmer: "remote", command: "remote", gas_detected: "smoke", carbon_monoxide: "smoke",
  dew_point: "climate", heat: "climate", cold: "climate", light: "sun", light_level: "sun", uv_index: "sun", tvoc: "air", formaldehyde: "air", weight: "scale", impedance: "scale", body_fat: "scale", power_on: "power", plug: "plug", battery_charging: "power",
  unlocked: "lock", water: "leak", volume: "leak", volume_storage: "leak", volume_flow_rate: "leak", precipitation: "leak", conductivity: "leak", duration: "clock", uptime: "clock", timestamp: "clock" };
const bleCamel = (p) => p.replace(/_(\w)/g, (m, c) => c.toUpperCase());
const bleIcon = (p) => BLE_KI[p] || DEV_KI[bleCamel(p)] || "sensor";
// words for true / false (p.zb.ui.v.*, unlocked and presence have their own), 1 = alarm when true
const BLE_BIN = { door: ["open", "closed"], window: ["open", "closed"], opening: ["open", "closed"], garage_door: ["open", "closed"], motion: ["motion", "clear"], water_leak: ["leak", "dry", 1], smoke: ["detected", "clear", 1], gas_detected: ["detected", "clear", 1],
  carbon_monoxide: ["detected", "clear", 1], tamper: ["detected", "clear", 1], vibration: ["detected", "clear"], sound: ["detected", "clear"], occupancy: ["detected", "clear"], heat: ["yes", "no", 1], cold: ["yes", "no", 1], problem: ["yes", "no", 1], safety: ["yes", "no", 1],
  battery_low: ["yes", "no", 1], generic: ["on", "off"], power_on: ["on", "off"] };
// shown last: they say something about the device, not about the room
const BLE_DIAG = ["battery_charging", "connectivity", "tamper", "consumable", "channel", "settings_revision", "device_type_id", "major", "minor", "uuid", "tx_power", "uptime", "adv_count", "firmware", "raw"];
const BLE_KINDS = ["bin", "event", "num", "time", "text", "ver"];
const bleRank = (v) => (BLE_DIAG.includes(v.p) ? 10 : BLE_KINDS.indexOf(v.k));
const bleTitle = (v) => i18next.t(["p.ble.v." + v.p, "p.zb.k." + bleCamel(v.p)], { defaultValue: uiHuman(v.p) }) + (v.i > 1 ? " " + v.i : "");
const bleSlot = (v) => v.p + "_" + v.i;
const bleEvent = (e) => bleT("e." + e, { defaultValue: uiHuman(String(e)) });
// value as the user reads it, {t: text, u: unit, a: alarm}
function bleRead(v) {
  if (v.v === null || v.v === undefined) return { t: "—", u: "" };
  if (v.k === "event") return { t: bleEvent(v.v), u: "" };
  if (v.k === "bin") {
    const w = BLE_BIN[v.p] || ["yes", "no"], own = { unlocked: ["unlocked", "locked"], presence: ["here", "away"] }[v.p];
    return { t: own ? bleT("w." + own[v.v ? 0 : 1]) : bleUi("v." + w[v.v ? 0 : 1]), u: "", a: !!v.v && !!w[2] };
  }
  if (v.k === "time") {
    const t = new Date(v.v);
    return { t: isNaN(t) ? String(v.v) : t.toLocaleString(i18next.language), u: "" };
  }
  if (v.k !== "num" || (!v.u && Number.isInteger(v.v))) return { t: String(v.v), u: v.u || "" }; // numbers without a unit are often ids: no separators
  if (v.p === "body_fat") return { t: v.v.toLocaleString(i18next.language), u: v.u };
  return { t: uiNum(v.v, v.u), u: v.u || "" };
}
// an event is shown by the firmware for one second only: the page keeps the last one with its time
function bleTile(d, v) {
  const last = v.k === "event" && d.ev && d.ev[bleSlot(v)], r = bleRead(last ? { ...v, v: last.v } : v), title = bleTitle(v);
  const label = title + (last ? " · " + uiAgo(last.ts) : "");
  return devTile({ i: bleIcon(v.p), t: r.t, u: r.u, label: uiEsc(label), title: label, bad: r.a });
}
const bleVals = (d) => [...(d.vals || [])].sort((a, b) => bleRank(a) - bleRank(b));
const bleVal = (d, p) => ((d.vals || []).find((v) => v.p === p) || {}).v;
const bleBat = (d) => {
  const n = bleVal(d, "battery"), low = !!bleVal(d, "battery_low") || (n != null && n < 15);
  return n == null && !low ? "" : devBat(n == null ? null : Math.round(n), low, bleTitle({ p: "battery", i: 1 }) + (n == null ? "" : " " + Math.round(n) + " %"));
};
const bleSig = (r) => devBars(r == null ? 0 : r >= -60 ? 4 : r >= -70 ? 3 : r >= -80 ? 2 : 1, r ?? "—", "RSSI " + (r == null ? "—" : r + " dBm"));
const BLE_FMT = { generic: "", bthome: "BTHome", bthome1: "BTHome v1", mibeacon: "Xiaomi MiBeacon", atc: "ATC1441", pvvx: "pvvx", scale: "Mi Scale", scale2: "Mi Scale 2", ibeacon: "iBeacon", eddystone: "Eddystone", itag: "iTAG", espruino: "Espruino" };
const bleFmt = (d) => (d.fmt in BLE_FMT ? BLE_FMT[d.fmt] || bleT("fmts.generic") : bleT("fmts." + d.fmt, { defaultValue: d.fmt || "—" }));
const bleSub = (d) => [d.model, bleFmt(d)].filter((x, i, a) => x && a.indexOf(x) === i).join(" · ");
const bleSeen = (d) => '<span class="dev-seen" data-ts="' + (d.ts || 0) + '">' + uiAgo(d.ts) + "</span>";
// pictures: branch `images` of the component repository, zigbee2mqtt format, loaded by the browser (never through the gateway)
const BLE_PIC = "https://raw.githubusercontent.com/xyzroe/xzg_ble_component/images/devices/";
const BLE_NOPIC = new Set(); // no such picture or no internet, until the next reload
const blePicsOn = () => { try { return localStorage.getItem("blePics") !== "0"; } catch { return true; } };
const blePicName = (d) => {
  const n = blePicsOn() && d.model ? d.model.replace(/[^\w.-]+/g, "-") : "";
  return BLE_NOPIC.has(n) ? "" : n;
};
function blePicFill(root) {
  root.querySelectorAll(".dev-pic[data-img]:not([data-done])").forEach((el) => {
    el.dataset.done = 1;
    const n = el.dataset.img;
    if (!n) return;
    const im = new Image();
    im.alt = "";
    im.decoding = "async";
    im.loading = "lazy";
    im.referrerPolicy = "no-referrer";
    im.onload = () => el.classList.add("ok");
    im.onerror = () => (BLE_NOPIC.add(n), im.remove());
    im.src = ghUrl(BLE_PIC + encodeURIComponent(n) + ".png");
    el.appendChild(im);
  });
}
const bleSetHtml = (el, h) => uiSetHtml(el, h) && blePicFill(el);
const blePic = (d) => {
  const v = bleVals(d).find((x) => x.p !== "presence" && !BLE_DIAG.includes(x.p) && !/^battery/.test(x.p));
  const n = blePicName(d);
  return '<span class="dev-pic" data-keep="ble|' + uiEsc(n) + '" data-img="' + uiEsc(n) + '">' + uiIcon(/^scale/.test(d.fmt) ? "scale" : v && !/^(ibeacon|eddystone|itag|generic)$/.test(d.fmt) ? (/^(temperature|humidity)$/.test(v.p) ? "climateS" : bleIcon(v.p)) : "sensor") + "</span>";
};
const bleBadge = (d) => (!d.enabled ? '<span class="badge rounded-pill text-bg-secondary">' + i18next.t("c.dis") + "</span>" : d.online ? "" : '<span class="badge rounded-pill text-bg-danger">' + i18next.t("p.zb.av.offline") + "</span>");
const bleEnc = (d) => (d.enc === "need" || d.enc === "bad" ? '<div class="dev-note bad">' + bleT("enc." + d.enc) + "</div>" : "");

// ---- cards ----
function bleCard(d, near) {
  const s = bleVals(d).filter((v) => v.p !== "battery" && v.p !== "battery_low" && (v.v !== null || v.k === "event")), main = s.filter((v) => !BLE_DIAG.includes(v.p)), show = main.slice(0, main.length === 5 ? 5 : 4);
  const enc = near ? (d.enc === "need" ? '<div class="dev-note">' + bleT("enc.yes") + "</div>" : "") : bleEnc(d);
  return '<div class="dev' + (near || (d.online && d.enabled) ? "" : " off") + '" data-mac="' + uiEsc(d.mac) + '"><div class="dev-h">' + blePic(d) + '<div class="dev-n"><button type="button" class="dev-name">' + uiEsc(d.name || d.mac) + '</button><div class="dev-sub">' + uiEsc(bleSub(d)) + "</div>" + (near && d.name ? '<div class="dev-sub">' + uiEsc(d.mac) + "</div>" : "") + "</div>" + (near ? "" : bleBadge(d)) +
    '</div><div class="dev-body">' + enc + (show.length ? '<div class="dev-ts">' + show.map((v) => bleTile(d, v)).join("") + "</div>" : !near && d.enabled && !enc ? '<div class="dev-note">' + bleUi("wait") + "</div>" : "") + (s.length > show.length ? '<div class="dev-more">' + bleUi("more", { n: s.length - show.length }) + "</div>" : "") +
    '</div><div class="dev-f">' + (near ? '<span class="btn btn-sm btn-outline-primary me-auto">' + bleT("add") + "</span>" : bleSeen(d)) + bleBat(d) + bleSig(d.rssi) + "</div></div>";
}
function bleRender() {
  if (!bleOnPage() || BLE.role !== 2) return;
  const all = [...BLE.devs.values()].sort((a, b) => a.name.localeCompare(b.name, undefined, { numeric: true }));
  bleSetHtml(bleEl("bleGrid"), all.map((d) => '<div class="dev-w">' + bleCard(d) + "</div>").join(""));
  $("#bleEmpty").prop("hidden", !BLE.ready || all.length > 0);
  bleHead();
}
// #371 (also the Modules card, functions.js) no PSRAM: BLE and Zigbee together are best effort (warn only, never block); below 12 KB the real lowest free heap is added
function bleZbWarn(v, ble, zb) {
  if (!v || v.espPsramHeapSize === undefined || +v.espPsramHeapSize > 0 || !ble || !zb) return "";
  const m = v.espHeapMin === undefined ? NaN : +v.espHeapMin;
  return i18next.t("p.ge.mod.bleZb") + (m < 12 ? " " + i18next.t("p.ge.mod.heapLow", { kb: m }) : "");
}
const bleZbMod = (v, ble, zb) => { const w = bleZbWarn(v, ble, zb); $("#modBleW").prop("hidden", !w).text(w); }; // Modules card
// badge and summary in the header, message above the card
function bleHead() {
  const s = BLE.st, [text, cls] = !BLE.role ? [bleT("role.0"), "secondary"] : BLE.role === 1 ? (s.err ? [bleT("s.stop"), "danger"] : [bleT("role.1"), "primary"]) : s.running === undefined ? ["-", "secondary"] : s.err || !s.running ? [bleT("s.stop"), "danger"] : [bleT(s.nearby ? "s.search" : "s.scan"), "primary"];
  $("#bleState").text(text).attr("class", "badge text-bg-" + cls);
  const hint = (s.err ? bleReason(BLE.role === 1 && s.err === "noMem" ? "noMemProxy" : s.err) : BLE.role === 2 && s.running === false ? bleT("restart") : "") || bleZbWarn(updateValues, BLE.role > 0, (updateValues || {}).zbOn == 1); // #371 no-PSRAM notice when nothing else is to say
  $("#bleHint").prop("hidden", !hint).children().text(hint);
  if (BLE.role !== 2) return;
  const all = [...BLE.devs.values()];
  $("#bleSummary").text(bleT("sum", { n: all.length, o: all.filter((d) => d.enabled && d.online).length, r: s.rate || 0 }));
}

// ---- devices: first load, then ble_dev ----
function bleTake(x) {
  if (!x || !x.mac) return;
  const old = BLE.devs.get(x.mac);
  if (x.gone) {
    BLE.devs.delete(x.mac);
    if (BLE.open === x.mac) bleClose();
    return;
  }
  const now = Math.floor(Date.now() / 1000), d = { ...x, ts: x.age == null ? 0 : now - x.age, ev: (old && old.ev) || {} };
  (d.vals || []).forEach((v) => {
    if (v.k === "event" && v.v !== null) d.ev[bleSlot(v)] = { v: v.v, ts: now };
  });
  BLE.devs.set(d.mac, d);
  BLE.near.delete(d.mac);
}
async function bleLoad() {
  if (BLE.role !== 2) return;
  try {
    const [st, list] = await Promise.all([bleGet("status"), bleGet("devices")]);
    if (!bleOnPage()) return;
    BLE.st = st;
    const have = new Set((list.devices || []).map((d) => d.mac));
    [...BLE.devs.keys()].forEach((m) => have.has(m) || bleTake({ mac: m, gone: true }));
    (list.devices || []).forEach(bleTake);
    BLE.ready = true;
  } catch (x) {
    if (!bleOnPage() || !x || (x.status !== 409 && x.status !== 404)) return; // gateway not reachable: the next round
    BLE.st = { running: false, err: null }; // the mode is saved, the parser starts with the next boot
  }
  bleRender();
}
function bleSse(es) {
  const on = (ev, fn) => es.addEventListener(ev, (e) => {
    if (!bleOnPage() || BLE.role !== 2) return;
    try {
      fn(JSON.parse(e.data));
    } catch (err) {
      console.warn("ble:", ev, err);
    }
  });
  on("ble_status", (s) => {
    const more = s.devices !== BLE.devs.size && BLE.ready;
    BLE.st = s;
    bleHead();
    if (more) bleLoad();
  });
  on("ble_dev", (x) => {
    bleTake(x);
    bleRender();
    if (BLE.open === x.mac) bleDlgLive();
  });
}

// ---- nearby: every request keeps the search running ----
function bleNearRender() {
  bleSetHtml(bleEl("bleNear"), [...BLE.near.values()].map((d) => '<div class="dev-w">' + bleCard(d, true) + "</div>").join("") || '<p class="dev-note">' + bleT(BLE.st.running ? "searching" : "noSearch") + "</p>");
}
async function bleNearPoll() {
  clearTimeout(BLE.nearT);
  if (!bleOnPage() || BLE.pane !== "nearby") return;
  if (!document.hidden) {
    try {
      const r = await bleGet("nearby"), now = new Map((r.devices || []).map((d) => [d.mac, d]));
      // the cards keep their places, new ones come last
      BLE.near = new Map([...[...BLE.near.keys()].filter((m) => now.has(m)).map((m) => [m, now.get(m)]), ...now]);
    } catch (x) { /* the hint above the card says why */ }
    if (!bleOnPage()) return;
    bleNearRender();
  }
  clearTimeout(BLE.nearT);
  BLE.nearT = setTimeout(bleNearPoll, 2000);
}

// ---- dialog: a device (state, settings) or a new one ----
const bleDev = () => (BLE.add ? BLE.add : BLE.devs.get(BLE.open));
function bleOpen(mac, add) {
  Object.assign(BLE, { open: mac, add: add || null, tab: add ? "device" : "state" });
  const dl = bleEl("bleDlg");
  bleDlgDraw();
  if (!dl.open) dl.showModal();
  document.body.style.overflow = "hidden";
}
function bleClose() {
  const dl = bleEl("bleDlg");
  BLE.open = BLE.add = null;
  document.body.style.overflow = "";
  if (dl && dl.open) dl.close();
}
function bleDlgHead() {
  const d = bleDev(), tab = (t) => devTab(t, bleUi("tab." + t), BLE.tab === t);
  bleSetHtml(bleEl("bleDlgHead"), '<div class="devd-h">' + blePic(d) + '<div class="dev-n"><h5>' + uiEsc(BLE.add ? bleT("addT") : d.name) + '</h5><div class="dev-sub">' + uiEsc(BLE.add && !d.fmt ? bleT("addH") : bleSub(d)) + "</div>" +
    (BLE.add ? "" : '<div class="dev-f">' + bleSeen(d) + bleBadge(d) + bleBat(d) + bleSig(d.rssi) + "</div>") + '</div><button type="button" class="dev-b devd-x" data-x="1" aria-label="' + i18next.t("c.cl") + '">' + uiIcon("x") + "</button></div>" +
    (BLE.add ? "" : '<div class="devd-tabs" role="tablist">' + tab("state") + tab("device") + "</div>"));
}
function bleDlgState(d) {
  const url = (d.vals || []).find((v) => v.p === "url" && /^https?:\/\//.test(v.v || ""));
  return bleEnc(d) + ((d.vals || []).length ? '<div class="dev-ts devd-ts">' + bleVals(d).map((v) => bleTile(d, v)).join("") + "</div>" : '<p class="dev-note">' + bleUi("wait") + "</p>") +
    (url ? '<p class="text-break"><a href="' + uiEsc(url.v) + '" target="_blank" rel="noopener noreferrer">' + uiEsc(url.v) + "</a></p>" : "");
}
function bleDlgForm(d) {
  const b = d.body || {}, row = (id, label, html) => '<div class="ir-f"><label for="' + id + '">' + label + "</label>" + html + "</div>";
  const inp = (id, attr, v) => '<input class="form-control" id="' + id + '" ' + attr + ' value="' + uiEsc(v ?? "") + '">';
  const key = BLE.add ? !d.fmt || d.enc !== "none" : d.enc !== "none" || d.key;
  return '<form id="bleForm" novalidate>' +
    (BLE.add && !d.mac ? row("bleFMac", "MAC", inp("bleFMac", 'maxlength="17" autocomplete="off" spellcheck="false" placeholder="A4:C1:38:01:02:03"')) : "") +
    row("bleFName", bleT("dev.name"), inp("bleFName", 'maxlength="63" autocomplete="off"' + (BLE.add ? ' placeholder="' + uiEsc(d.name || d.model || bleT("nameH")) + '"' : ""), BLE.add ? "" : d.name)) +
    (BLE.add ? "" : row("bleFOn", i18next.t("c.en"), '<span class="form-check form-switch dev-sw"><input class="form-check-input" type="checkbox" role="switch" id="bleFOn"' + (d.enabled ? " checked" : "") + "></span>")) +
    (key ? row("bleFKey", bleT("bkey"), inp("bleFKey", 'maxlength="47" autocomplete="off" spellcheck="false" placeholder="' + bleT(d.key ? "keySet" : "keyH") + '"') + (d.key ? '<button type="button" class="btn btn-outline-secondary" data-nokey="1">' + bleT("keyDel") + "</button>" : "")) : "") +
    (d.fmt === "scale2" ? '<p class="dev-note mb-2">' + bleT("body.h") + "</p>" + row("bleFHeight", bleT("body.height"), inp("bleFHeight", 'type="number" min="100" max="220"', b.height)) + row("bleFBorn", bleT("body.born"), inp("bleFBorn", 'type="number" min="1900" max="' + new Date().getFullYear() + '"', b.born)) +
      row("bleFSex", bleT("body.sex"), '<select class="form-select" id="bleFSex">' + ["", "m", "f"].map((x) => '<option value="' + x + '"' + (x === (b.sex || "") ? " selected" : "") + ">" + (x ? bleT("body." + x) : "—") + "</option>").join("") + "</select>") : "") +
    '<div class="d-flex gap-2 my-3"><button type="submit" class="btn btn-outline-primary flex-grow-1">' + (BLE.add ? bleT("add") : i18next.t("c.save")) + "</button>" + (BLE.add ? "" : '<button type="button" class="btn btn-outline-danger" data-del="1">' + bleT("del") + "</button>") + "</div></form>" +
    (d.mac ? uiKv([["MAC", "<code>" + uiEsc(d.mac) + "</code>"], [bleT("fmt"), uiEsc(bleFmt(d))], ...(d.model ? [[bleT("model"), uiEsc(d.model)]] : [])]) : "");
}
function bleDlgDraw() {
  const d = bleDev(), el = bleEl("bleDlgBody");
  if (!d) return bleClose();
  bleDlgHead();
  el._h = null;
  $(el).html(BLE.tab === "state" ? bleDlgState(d) : bleDlgForm(d));
}
// new values: the form stays as it is
function bleDlgLive() {
  const d = bleDev();
  if (!d) return;
  bleDlgHead();
  if (BLE.tab === "state") uiSetHtml(bleEl("bleDlgBody"), bleDlgState(d));
}
function bleSave() {
  const d = bleDev(), val = (id) => ($("#" + id).val() || "").trim(), has = (id) => !!bleEl(id), q = {};
  const bad = (r, id) => (bleMsg(bleReason(r), true), id && bleEl(id).focus());
  q.mac = d.mac || val("bleFMac").toUpperCase().replace(/[^0-9A-F]/g, "").replace(/(..)(?=.)/g, "$1:");
  if (!/^([0-9A-F]{2}:){5}[0-9A-F]{2}$/.test(q.mac)) return bad("badMac", "bleFMac");
  const name = val("bleFName"), key = val("bleFKey").replace(/[\s:-]/g, "");
  if ((!name && !BLE.add) || new TextEncoder().encode(name).length > 63) return bad("badName", "bleFName");
  if (name && (BLE.add || name !== d.name)) q.name = name;
  if (key && !/^([0-9a-f]{24}|[0-9a-f]{32})$/i.test(key)) return bad("badKey", "bleFKey");
  if (key) q.key = key;
  if (has("bleFOn") && bleEl("bleFOn").checked !== d.enabled) q.enabled = !d.enabled;
  if (has("bleFSex")) {
    const b = { height: +val("bleFHeight"), born: +val("bleFBorn"), sex: val("bleFSex") }, n = [b.height, b.born, b.sex].filter(Boolean).length;
    if (n && (n < 3 || !["bleFHeight", "bleFBorn"].every((x) => bleEl(x).checkValidity()))) return bad("badBody", "bleFHeight");
    if (n ? JSON.stringify(b) !== JSON.stringify(d.body) : d.body) q.body = n ? b : null;
  }
  if (!BLE.add && Object.keys(q).length === 1) return bleClose(); // nothing changed
  bleSend(BLE.add ? "add" : "set", q, bleT("saved"));
}
function bleSend(cmd, q, text) {
  $("#bleForm button").prop("disabled", true);
  return uiPost("/api/ble/" + cmd, q).then((r) => {
    bleTake(cmd === "delete" ? { mac: q.mac, gone: true } : r);
    bleRender();
    bleNearRender();
    if (cmd === "set" && q.key === "") bleDlgDraw();
    else bleClose();
    bleMsg(text);
  }, (r) => {
    $("#bleForm button").prop("disabled", false);
    bleMsg(bleReason(r), true);
  });
}
function bleDlgClick(e) {
  const t = e.target.closest("button"), d = t && bleDev(), x = t ? t.dataset : {};
  if (x.x) bleClose();
  else if (x.dtab) (BLE.tab = x.dtab), bleDlgDraw();
  else if (x.nokey && confirm(bleT("keyDelQ"))) bleSend("set", { mac: d.mac, key: "" }, bleT("saved"));
  else if (x.del && confirm(bleT("delQ", { n: d.name, interpolation: { escapeValue: false } }))) bleSend("delete", { mac: d.mac }, bleT("deleted"));
}

// ---- proxy ----
function blePoll() {
  clearTimeout(BLE.pollT);
  if (!bleOnPage() || BLE.role !== 1) return;
  if (!document.hidden) fetch(apiParamUrl + "ble").then((r) => r.json()).then((p) => {
    if (!bleOnPage()) return;
    BLE.st = { err: p.err };
    bleHead();
    const tile = (i, t, k) => devTile({ i, t: t ?? "—", label: uiEsc(bleT("st." + k)) });
    $("#bleSummary").text(bleT("st.clients") + ": " + (p.clients ?? 0));
    uiSetHtml(bleEl("bleTiles"), tile("sensor", p.advRate, "advRate") + tile("x", p.advDropped, "advDropped") + tile("net", p.clients, "clients") + tile("plug", (p.connUsed ?? 0) + " / " + (p.connMax ?? 0), "connUsed") + tile("other", p.heapMin === undefined ? "—" : fbSize(p.heapMin), "heapMin"));
    uiSetHtml(bleEl("bleSeen"), (p.devices || []).map((v) => "<tr><td><code>" + uiEsc(v.mac) + "</code></td><td>" + uiEsc(v.name) + "</td><td>" + bleSig(v.rssi) + "</td><td>" + uiEsc(v.age) + " " + bleUi("u.s") + "</td></tr>").join("") || '<tr><td colspan="4" class="dev-dim">' + bleT("dev.none") + "</td></tr>");
  }).catch(() => {});
  BLE.pollT = setTimeout(blePoll, 2000);
}

// ---- page ----
function bleTab(name) {
  BLE.pane = name;
  uiTab("#bleTabs", name);
  if (name === "nearby") bleNearRender(), bleNearPoll();
}
// only the fields of the chosen mode; the others are disabled = not sent, the gateway keeps them
function bleFields() {
  const role = String(BLE.role); // the mode is chosen in Settings > Modules
  $("#bleCfg tr[data-role]").each((i, tr) => {
    tr.hidden = !tr.dataset.role.split(" ").includes(role);
    $(tr).find("input,select,textarea").prop("disabled", tr.hidden);
  });
  $("#bleRoleH").text(bleT("roleH." + role));
  $("#blePics").closest("label").prop("hidden", role !== "2");
}
// the settings have come (functions.js): the saved mode decides what the page shows
function blePage(cfg) {
  if (!i18nLoaded) { // first page after a reload: the texts are not there yet
    const later = () => { i18next.off("loaded", later); if (bleOnPage()) blePage(cfg); };
    return i18next.on("loaded", later);
  }
  if (!bleOnPage()) return;
  BLE.role = +cfg.bleRole || 0;
  $("#bleCfg").prop("hidden", !BLE.role);
  bleFields();
  $("#bleTabs li[data-role]").each((i, li) => void (li.hidden = +li.dataset.role !== BLE.role));
  $("#bleTabs").prop("hidden", !BLE.role);
  bleTab({ 1: "status", 2: "devices" }[BLE.role] || "settings");
  bleHead();
  bleLoad();
  blePoll();
}
function bleInit() {
  Object.assign(BLE, { live: true, ready: false, role: 0, st: {}, pane: "", open: null, add: null, devs: new Map(), near: new Map() });
  $("#bleTabs").on("click", "[data-tab]", (e) => bleTab(e.currentTarget.dataset.tab));
  $("#blePics").prop("checked", blePicsOn()).on("change", (e) => {
    try { localStorage.setItem("blePics", e.target.checked ? "1" : "0"); } catch { /* private mode: stays on */ }
    BLE_NOPIC.clear();
    bleRender();
    bleNearRender();
  });
  $("#bleFind").on("click", () => bleTab("nearby"));
  $("#bleByMac").on("click", () => bleOpen(null, {}));
  $("#bleNear").on("click", ".dev", (e) => { const d = BLE.near.get(e.currentTarget.dataset.mac); if (d) bleOpen(null, d); });
  $("#bleGrid").on("click", (e) => { const c = e.target.closest(".dev"); if (c) bleOpen(c.dataset.mac); });
  $("#bleDlg").on("click", bleDlgClick).on("submit", (e) => (e.preventDefault(), bleSave())).on("close", bleClose);
  let n = 0;
  BLE.tick = setInterval(() => {
    if (document.hidden || BLE.role !== 2) return;
    if (++n % 30 === 0) bleLoad(); // rssi and age alone come with no event; also when SSE is not connected
    bleRender(); // times
    if (BLE.open) bleDlgLive();
  }, 1000);
}
function bleStop() {
  if (!BLE.live) return;
  bleClose();
  clearInterval(BLE.tick);
  clearTimeout(BLE.nearT);
  clearTimeout(BLE.pollT);
  BLE.live = false;
}
i18next.on("languageChanged", () => {
  if (!bleOnPage() || !BLE.pane) return;
  bleFields();
  bleHead();
  bleRender();
  bleNearRender();
});
