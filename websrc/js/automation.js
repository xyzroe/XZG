// Automations page (/automation): rule list, click-only block editor, raw JSON, live log.
// Data: /api/automation* (xzg_automation_component/SCHEMA.md §9, C5), SSE automation_log, automation_state. Every POST sends X-XZG: 1.
// Names, properties and values come from the catalog of autocat.js (AUC, aucLoad, aucProps, aucName, aucWord).
// The editor works on a copy of the rule (AU.r): every control changes only the keys it owns, all other keys stay (round trip).
// Mock without hardware: node tools/web/devserver.mjs mock-full 3000 -> http://localhost:3000/automation
const AU = { live: false, st: null, file: { v: 1, rules: [] }, ed: null, r: null, pk: null, cu: {}, u: {}, P: {}, ck: null };
const auT = (k, o) => i18next.t("automation." + k, o);
const auEl = (id) => document.getElementById(id);
const auLine = (l) => String(l).replace(/^(\d{9,})/, (t) => new Date(t * 1000).toLocaleTimeString()); // "<unix> r<id> <text>"
const auOnPage = () => AU.live && !!auEl("auRows");
const auCat = () => (typeof AUC === "object" && AUC) || {};

// SCHEMA.md §5 + C1: tags per section (order = picker order inside a group)
const BLOCKS = {
  when: "zb zb_action zb_avail zb_net ble ir radio mqtt time every boot net mqtt_conn heap rule button temp link",
  if: "zb zb_online ble ir time days var rule_on mqtt_up temp any not",
  do: "zb ir ble mqtt radio_reset wait var rule log restart led night mqtt_reconnect",
};
BLOCKS.else = BLOCKS.do;
const AU_SEC = { when: ["t", "trig"], if: ["c", "cond"], do: ["a", "act"], else: ["a", "els"] };
const AU_GRP = { dev: "zb zb_action zb_avail zb_net zb_online ble ir radio radio_reset", gw: "button temp led night", time: "time every days wait", sys: "boot net link mqtt mqtt_conn mqtt_up mqtt_reconnect heap restart log", logic: "var rule rule_on any not" };
const AU_ICO = { dev: "net", gw: "router", time: "clock", sun: "sun", sys: "power", logic: "logic", ble: "sensor", ir: "remote", radio: "router", radio_reset: "router", button: "remote", temp: "climateS", led: "light", night: "light", link: "net", mqtt_reconnect: "net" };
const AU_OPS = ["eq", "ne", "lt", "gt", "le", "ge", "cross"];
const AU_SYM = { "": "~", eq: "=", ne: "≠", lt: "<", gt: ">", le: "≤", ge: "≥", cross: "↕" };
const AU_SUBC = "zb zb_online ble ir time days var rule_on mqtt_up temp"; // conditions allowed inside any/not
// defaults of a new block (the engine needs these keys)
const AU_DEF = { "if:time": { from: "22:00", to: "06:00" }, every: { s: 60 }, wait: { s: 5 }, time: { at: "07:00" }, heap: { lt: 20480 }, net: { state: "up" }, mqtt_conn: { state: "up" }, radio_reset: { uart: 1 }, zb_avail: { state: "offline" },
  zb_online: { online: true }, rule_on: { on: true }, mqtt_up: { up: true }, days: { days: 31 }, radio: { uart: 0, ev: "fw" }, any: { of: [] }, log: { text: "" }, mqtt: { topic: "" },
  button: { press: "click" }, "when:temp": { src: "board", gt: 60, hyst: 1 }, "if:temp": { src: "board", gt: 30 }, link: { to: "wifi" }, led: { led: "all", on: "toggle" }, night: { on: true } };
const AU_TPL = ["{{val}}", "{{old}}", "{{dev}}", "{{key}}", "{{var.}}"];
// SCHEMA C2: the "blocks" name a tag needs; null = always there
const auBit = (t) => (t.startsWith("zb") ? "zb" : /^mqtt/.test(t) ? "mqtt" : t === "radio_reset" ? "radio" : t === "restart" ? "sys" : ["button", "temp", "led", "night"].includes(t) ? "hw" : ["ble", "ir", "radio"].includes(t) ? t : null);
const auHas = (s, t) => { const b = auBit(t); return !b || !AU.st || (AU.st.blocks || []).includes(b); };
// GET /api/automation "hw": what this board has. Absent (older firmware) = all there. A block without its hardware stays pickable but greyed
const auHw = (k) => { const h = AU.st && AU.st.hw; return !h || h[k] !== false; };
const auNoHw = (t) => (t === "button" ? !auHw("btn") : t === "temp" ? !auHw("tBoard") && !auHw("t1w") : t === "led" || t === "night" ? !auHw("ledPwr") && !auHw("ledMode") : false);
const auTags = (s) => BLOCKS[s].split(" ").filter((t) => auHas(s, t));
const auGrpOf = (t) => Object.keys(AU_GRP).find((g) => AU_GRP[g].split(" ").includes(t)) || "logic";

function auReq(path, body) {
  const o = body === undefined ? { cache: "no-store" } : { method: "POST", headers: { "Content-Type": "application/json", "X-XZG": "1" }, body: JSON.stringify(body) };
  return fetch("/api/automation" + path, o).then(async (r) => {
    const txt = await r.text();
    let j = null;
    try { j = JSON.parse(txt); } catch (e) { j = r.ok ? txt : { err: "json" }; }
    if (!r.ok) throw j || { err: String(r.status) };
    return j;
  });
}
const auErrText = (e) => auT("err." + (e && e.err), { defaultValue: (e && e.err) || i18next.t("c.err") }) + (e && e.path ? " — " + e.path : "") + (e && e.msg ? " (" + e.msg + ")" : "");
const auCatLoad = () => (typeof aucLoad === "function" ? aucLoad().catch(() => null) : Promise.resolve(null));

async function automationInit() {
  Object.assign(AU, { live: true, r: null, P: {} });
  $("#auOn").on("change", function () { auReq("/cfg", { on: this.checked }).catch((e) => errToast(auErrText(e))).finally(auLoad); });
  $("#auSafeOff").on("click", () => auReq("/safe", { off: true }).catch((e) => errToast(auErrText(e))).finally(auLoad));
  $("#auTabs").on("click", "[data-tab]", (e) => uiTab("#auTabs", e.currentTarget.dataset.tab));
  $("#auLoc").on("click", auSaveCfg);
  $("#auTuneDef").on("click", () => { Object.entries(AU_TUNE_DEF).forEach(([k, v]) => $(`[data-tk=${k}]`).val(v)); });
  $("#auAdd").on("click", () => auEdit(null));
  $("#auCancel").on("click", () => auShowForm(false));
  $("#auSave").on("click", auSave);
  $("#auExport").on("click", auExport);
  $("#auImport").on("change", auImport);
  $("#auRawBtn").on("click", () => { const h = !auEl("auRaw").hidden; auEl("auRaw").hidden = h; if (!h) $("#auRawT").val(JSON.stringify(AU.file, null, 1)); });
  $("#auRawCheck").on("click", () => auRaw(false));
  $("#auRawSave").on("click", () => auRaw(true));
  $("#auRows").on("click", "button", function () {
    const id = +$(this).closest("[data-id]").data("id"), act = $(this).data("act");
    if (act === "run") auReq("/run", { id }).then(() => auLoad()).catch((e) => errToast(auErrText(e)));
    if (act === "edit") auEdit(AU.file.rules.find((r) => r.id === id));
    if (act === "del" && confirm(auT("delQ"))) auPut({ v: 1, rules: AU.file.rules.filter((r) => r.id !== id) });
  }).on("change", "input", function () {
    auReq("/rule", { id: +$(this).closest("[data-id]").data("id"), on: this.checked }).catch((e) => errToast(auErrText(e))).finally(auLoad);
  });
  auEdBind();
  auReq("/log").then((t) => $("#auLog").text(typeof t === "string" && t ? t.split("\n").filter(Boolean).map(auLine).join("\n") + "\n" : "")).catch(() => {});
  auCatLoad().then(() => auOnPage() && AU.st && auRender());
  await auLoad();
}
const AU_TUNE_DEF = { rateN: 10, rateWin: 10, rateOff: 60, cap: 20, delay: 60 };
function auSaveCfg() {
  const b = { lat: +$("#auLat").val(), lon: +$("#auLon").val() };
  let bad = null;
  $("[data-tk]").each(function () { const v = +this.value; if (this.value === "" || !Number.isInteger(v) || v < +this.min || v > +this.max) { bad = bad || this; this.classList.add("is-invalid"); } else { this.classList.remove("is-invalid"); b[this.dataset.tk] = v; } });
  if (bad || !(b.lat >= -90 && b.lat <= 90 && b.lon >= -180 && b.lon <= 180)) return errToast(auT("set.bad"));
  auReq("/cfg", b).then(() => uiSnack("auSnack", "", auT("set.saved"), false, 3000)).catch((e) => errToast(auErrText(e))).finally(auLoad);
}
function automationStop() { AU.live = false; }

async function auLoad() {
  try {
    const [st, file] = await Promise.all([auReq(""), auReq("/rules")]);
    AU.st = st; AU.file = file && file.rules ? file : { v: 1, rules: [] };
  } catch (e) { return errToast(auErrText(e)); }
  if (auOnPage()) auRender();
}

// ---- list ----
function auRender() {
  const s = AU.st, rs = new Map((s.rules || []).map((r) => [r.id, r]));
  $("#auOn").prop("checked", !!s.on);
  auEl("auSafe").hidden = !s.safe;
  auEl("auSuspect").hidden = !(s.suspect > 0) || s.safe;
  $("#auSuspectT").text(auT("suspect", { n: s.suspect }));
  auEl("auClock").hidden = !!s.clock;
  auEl("auZb").hidden = !!s.zbActive || !(s.blocks || []).includes("zb");
  auEl("auRunning").hidden = !s.running;
  $("#auDrops").text(auT("drops", { n: s.drops || 0 }));
  const known = !!(s.lat || s.lon); // 0/0 = unknown: empty fields, not "0"
  if (document.activeElement.id !== "auLat") $("#auLat").val(known ? s.lat : "");
  if (document.activeElement.id !== "auLon") $("#auLon").val(known ? s.lon : "");
  const tu = Object.assign({}, AU_TUNE_DEF, s.tune || {});
  $("[data-tk]").each(function () { if (document.activeElement !== this) this.value = tu[this.dataset.tk]; });
  auEl("auEmpty").hidden = AU.file.rules.length > 0;
  $("#auAdd").prop("disabled", AU.file.rules.length >= ((s.limits || {}).rules || 16));
  const btn = (a, i, t) => `<button type="button" class="dev-b" data-act="${a}" title="${uiEsc(t)}" aria-label="${uiEsc(t)}">${i}</button>`;
  uiSetHtml(auEl("auRows"), AU.file.rules.map((r) => {
    const x = rs.get(r.id) || {}, res = x.res || "", cls = res === "ok" ? "success" : /^err/.test(res) ? "danger" : "secondary";
    const last = x.last ? new Date(x.last * 1000).toLocaleString() : "—", sum = [((r.when || [])[0] && auSum("when", r.when[0])), ((r.do || [])[0] && auSum("do", r.do[0]))].filter(Boolean).join(" → ");
    return `<div class="dev-row au-rule" data-id="${r.id}">${devSwitch({ on: r.on !== false, label: r.name || "#" + r.id })}<span class="dev-l">${uiEsc(r.name || "#" + r.id)}<em>${uiEsc(sum)}</em>
<em>${uiEsc(last)} · ${x.runs || 0}× ${res ? `<span class="badge text-bg-${cls}">${uiEsc(auT("res." + res.split(":")[0], { defaultValue: res }))}${res.includes(":") ? " " + uiEsc(res.split(":")[1]) : ""}</span>` : ""}${auTrace(r, x)}</em></span>
${btn("run", "▶", auT("run"))}${btn("edit", "✎", auT("edit"))}${btn("del", uiIcon("x"), auT("del"))}</div>`;
  }).join(""));
}
// trace of the last run (SCHEMA C6): tt = trigger that started it, tc = first false condition; both absent when unset
function auTrace(r, x) {
  const b = (s, i, cls, ico) => { const k = (r[s] || [])[i]; return k ? ` <span class="badge au-tr au-tr-${cls}" title="${uiEsc(auSum(s, k))}">${ico} ${uiEsc(auT("tr." + cls, { n: i + 1 }))}</span>` : ""; };
  return (Number.isInteger(x.tt) ? b("when", x.tt, "t", "⚡") : "") + (Number.isInteger(x.tc) ? b("if", x.tc, "c", "✗") : "");
}
// one-line text of a block: "Zigbee value · Kitchen plug status = on"
function auSum(s, b) {
  const tk = AU_SEC[s][0], tag = b[tk], op = AU_OPS.find((k) => k in b), d = b.dev || b.mac;
  const val = (v) => (typeof v === "object" ? JSON.stringify(v) : String(v));
  if (tag === "ir" && b.dev !== undefined) { // IR virtual device: key label, or the air conditioner fields in the words of the IR page
    const c = (auCat().irDev || []).find((x) => String(x.id) === String(b.dev)), w = (g, v) => (typeof irWord === "function" ? irWord(g, String(v)) : String(v));
    const key = b.k !== undefined ? ((c && c.keys.find((x) => x.k === b.k)) || {}).label || b.k : "";
    const one = (k, v) => k === "on" ? auT(v ? "on" : "off") : k === "temp" ? v + "°" : ["mode", "fan", "swing"].includes(k) ? w(k, v) : k === "speed" ? auT("f.speed") + " " + v : k === "osc" ? auIrL("osc") + " " + auT(v ? "on" : "off") : k + " " + val(v);
    const set = b.set && typeof b.set === "object" ? Object.entries(b.set).map(([k, v]) => one(k, v)).join(" · ") : "";
    const cond = s === "if" && b.key ? auIrL(b.key) + (op ? " " + AU_SYM[op] + " " + (b.key === "on" || b.key === "osc" ? auT(b[op] ? "on" : "off") : ["mode", "fan", "swing"].includes(b.key) ? w(b.key, b[op]) : val(b[op])) : "") : "";
    return [auT("b" + tk + ".ir", { defaultValue: "ir" }), c ? c.name : "#" + b.dev, key, set, cond].filter(Boolean).join(" ");
  }
  if (tag === "temp") return [auT("b" + tk + ".temp"), auT("src." + (b.src || "board")), op ? AU_SYM[op] + " " + b[op] + "°C" : "", b.for ? auT("f.for") + " " + b.for + auT("u.1") : ""].filter(Boolean).join(" ");
  if (tag === "button") return auT("bt.button") + " · " + auT("pr." + (b.press || "click"));
  if (tag === "link") return auT("bt.link") + " → " + auT("ln." + b.to, { defaultValue: b.to || "" });
  if (tag === "led") return auT("ba.led") + " " + auT("led." + (b.led || "all")) + " · " + auT("v." + b.on, { defaultValue: String(b.on) });
  if (tag === "night") return auT("ba.night") + " · " + auT("v." + b.on, { defaultValue: String(b.on) });
  const parts = [auT("b" + tk + "." + tag, { defaultValue: tag }), d ? auDevName(d) : "", b.key || "", b.preset || b.topic || b.at || b.name || "",
    op ? AU_SYM[op] + " " + val(b[op]) : "", b.set && typeof b.set === "object" ? Object.entries(b.set).map(([k, v]) => k + " " + val(v)).join(", ") : b.state || b.text || ""];
  return parts.filter((x) => x !== "").join(" ");
}
const auDevName = (d) => (typeof aucName === "function" && aucName(d)) || d;

// ---- editor: state ----
function auShowForm(on) { auEl("auForm").hidden = !on; auEl("auList").hidden = on; if (!on) AU.r = null; if (typeof relayoutMasonry === "function") relayoutMasonry(); }
async function auEdit(rule) {
  const ids = AU.file.rules.map((r) => r.id);
  AU.ed = rule ? rule.id : null;
  AU.r = JSON.parse(JSON.stringify(rule || { id: [...Array(255).keys()].map((i) => i + 1).find((i) => !ids.includes(i)), name: "", on: true, mode: "restart", when: [], do: [] }));
  Object.assign(AU, { pk: null, cu: {}, u: {}, ck: null });
  $("#auFormT").text(auT(rule ? "editT" : "addT"));
  auEl("auErr").hidden = true; auEl("auJ").hidden = true;
  auShowForm(true);
  auDraw();
  await auCatLoad();
  if (AU.r) auDraw();
}
// path "when.0", "if.1.of.0" (any), "if.2.of" (not) -> [parent, index]
function auRef(p) {
  const k = p.split("."), last = k.pop();
  let o = AU.r;
  k.forEach((x) => (o = o[x]));
  return [o, /^\d+$/.test(last) ? +last : last];
}
const auGet = (p) => { const [o, i] = auRef(p); return o && o[i]; };
const auSec = (p) => p.split(".")[0];
const auLit = (x) => (x === "true" || x === "false" ? x === "true" : x !== "" && !isNaN(+x) && !/^0x/i.test(x) ? +x : x);
// IR air conditioner action: the controls of the IR page (words, temperature steps) built from the caps of the device. "" = unchanged
function auIrAc(c, set) {
  const w = (g, v) => (typeof irWord === "function" ? irWord(g, v) : v), t = (k) => (typeof irT === "function" ? irT(k) : k), keep = ["", auT("irkeep")];
  const temps = c.temps && c.temps.length ? c.temps : typeof devTemps === "function" && c.tmax > 0 ? devTemps({ min: c.tmin, max: c.tmax, step: c.step }) : [];
  const sel = (k, list, v) => auSel(k, [keep, ...list], v === undefined ? "" : v);
  let h = auRow(t("fanc.on"), auSeg("iap", [["", auT("irkeep")], [true, auT("on")], [false, auT("off")]], set.on === undefined ? "" : set.on));
  h += auRow(t("ac.mode"), sel("iam", (c.modes || []).map((x) => [x, w("mode", x)]), set.mode));
  if (temps.length) h += auRow(t("ac.temp"), sel("iat", temps.map((x) => [x, x + "°"]), set.temp));
  if (c.fans && c.fans.length) h += auRow(t("ac.fan"), sel("iaf", c.fans.map((x) => [x, w("fan", x)]), set.fan));
  if (c.swings && c.swings.length) h += auRow(t("ac.swing"), sel("ias", c.swings.map((x) => [x, w("swing", x)]), set.swing));
  return h;
}
// label of an IR state field in the words of the IR page
const auIrL = (k) => { const t = (x) => (typeof irT === "function" ? irT(x) : x); return k === "on" ? t("fanc.on") : k === "osc" ? t("fanc.osc") : k === "speed" ? auT("f.speed") : k === "br" || k === "ct" ? t("k." + k) : t("ac." + k); };
// IR fan action: power, speed 1..N, oscillation (what the learned keys allow). "" = unchanged
function auIrFan(c, set) {
  const seg = (k, f) => auSeg(k, [["", auT("irkeep")], [true, auT("on")], [false, auT("off")]], set[f] === undefined ? "" : set[f]);
  let h = auRow(auIrL("on"), seg("ifp", "on"));
  [["speeds", "speed", "ifs"], ["br", "br", "ifb"], ["ct", "ct", "ifc"]].forEach(([n, f, id]) => { // fan speed, lamp brightness and colour temperature: 1..N
    if (c[n]) h += auRow(auIrL(f), auSel(id, [["", auT("irkeep")], ...[...Array(c[n]).keys()].map((i) => [i + 1, String(i + 1)])], set[f] === undefined ? "" : set[f], "n"));
  });
  if (c.osc) h += auRow(auIrL("osc"), seg("ifo", "osc"));
  return h;
}
// IR state condition: fields of an air conditioner / fan and the value control of each
function auIrFields(d) {
  const c = d.caps || {}, w = (g) => (x) => (typeof irWord === "function" ? irWord(g, x) : x), bool = { kind: "bool", opts: [true, false], words: { true: auT("on"), false: auT("off") } };
  const lvl = (f, n) => (c[n] ? { [f]: { kind: "num", min: 1, max: c[n], step: 1 } } : {});
  if (d.kind === "fan" || d.kind === "lamp") return { on: bool, ...lvl("speed", "speeds"), ...(c.osc ? { osc: bool } : {}), ...lvl("br", "br"), ...lvl("ct", "ct") };
  const en = (g, l) => ({ kind: "enum", opts: l, words: Object.fromEntries(l.map((x) => [x, w(g)(x)])) });
  const temps = c.temps && c.temps.length ? c.temps : c.tmax > 0 ? [c.tmin, c.tmax] : [];
  return { on: bool, ...(c.modes && c.modes.length ? { mode: en("mode", c.modes) } : {}), ...(temps.length ? { temp: { kind: "num", min: Math.min(...temps), max: Math.max(...temps), step: c.step || 0.5, unit: "°C" } } : {}),
    ...(c.fans && c.fans.length ? { fan: en("fan", c.fans) } : {}), ...(c.swings && c.swings.length ? { swing: en("swing", c.swings) } : {}) };
}
// set one key of the block at p; v undefined/"" = remove the key. Pseudo keys do the work of compound controls
function auSet(p, k, v) {
  const b = auGet(p);
  if (!b) return;
  const op = AU_OPS.find((x) => x in b);
  if (k === "op") {
    const old = op ? b[op] : undefined;
    AU_OPS.forEach((x) => delete b[x]); delete b.dir;
    if (v) b[v] = old !== undefined && (v === "eq" || v === "ne" || typeof old === "number") ? old : v === "eq" || v === "ne" ? "" : 0;
  } else if (k === "cv") { if (op) b[op] = v === undefined ? "" : v; }
  else if (k === "dev" || k === "mac") { if (v === "__c") AU.cu[p] = 1; else { delete AU.cu[p]; b[k] = v || ""; } }
  else if (k === "bp") { const [pr, ins] = String(v).split(":"); if (v === "__c") AU.cu[p + "p"] = 1; else { b.prop = +pr; b.inst = +ins || 1; } }
  else if (k === "pk") {
    if (v === "__c") AU.cu[p + "p"] = 1;
    else {
      b.key = v;
      const sp = (AU.P[b.dev + "|read"] || []).find((x) => x.key === v);
      if (sp && sp.opts && sp.opts.length && (b.c !== undefined || sp.kind === "bool" || sp.kind === "event")) {
        AU_OPS.forEach((x) => delete b[x]); delete b.dir; b.eq = sp.opts[0]; // "Presence = Motion" instead of "any change"
      }
    }
  }
  else if (k === "days") b.days = ((b.days === undefined ? 127 : b.days) ^ (1 << v)) || (1 << v);
  else if (k === "sk") { // set rows: [old key, new key]
    const [o, n] = v, set = {}, spec = (auProps(b.dev, "write") || []).find((x) => x.key === n), d = spec ? (spec.opts ? spec.opts[0] : spec.min ?? (spec.kind === "num" ? 0 : "")) : "";
    Object.entries(b.set || {}).forEach(([x, y]) => { if (x !== o) set[x] = y; else if (n !== null) set[n] = d; });
    if (o === null) set[n] = d;
    b.set = set;
    if (spec && spec.ep > 1 && !/^group_/.test(b.dev)) b.ep = spec.ep;
  } else if (k === "sv") { if (Array.isArray(v) && v.length === 2) b.set = Object.assign({}, b.set, { [v[0]]: v[1] }); }
  else if (k === "irm") { AU.cu[p + "m"] = v; if (v !== "code") { delete b.proto; delete b.code; } if (v !== "preset") delete b.preset; if (v !== "dev") { delete b.dev; delete b.k; delete b.set; } }
  else if (k === "irDev") { // IR virtual device: remote/fan -> press a key (k), air conditioner -> set (SCHEMA.md "ir" action)
    delete b.k; delete b.set; delete b.preset; delete b.code;
    const d = (auCat().irDev || []).find((x) => String(x.id) === String(v));
    if (!d) { delete b.dev; return; }
    b.dev = d.id;
    if (d.kind === "ac") b.set = { on: true };
  }
  else if (k === "irk") { if (v) b.k = v; else delete b.k; }
  else if (k === "irfm") { AU.cu[p + "f"] = v; if (v === "set") { delete b.k; b.set = { on: true }; } else delete b.set; } // fan: press a key / control
  else if (/^if[psobc]$/.test(k)) { // fan and lamp fields; "" = leave unchanged
    const f = { ifp: "on", ifs: "speed", ifo: "osc", ifb: "br", ifc: "ct" }[k], set = Object.assign({}, b.set);
    if (v === "" || v === undefined || v === null) delete set[f]; else set[f] = /^if[sbc]$/.test(k) ? +v : v;
    b.set = set;
  }
  else if (k === "icDev") { // IR state condition: device, then a field with its comparator
    AU_OPS.forEach((x) => delete b[x]);
    const d = (auCat().irDev || []).find((x) => String(x.id) === String(v) && (x.kind === "ac" || x.kind === "fan" || x.kind === "lamp"));
    if (!d) { delete b.dev; delete b.key; return; }
    b.dev = d.id; b.key = "on"; b.eq = true;
  }
  else if (k === "icKey") {
    const d = (auCat().irDev || []).find((x) => String(x.id) === String(b.dev)), sp = d && auIrFields(d)[v];
    AU_OPS.forEach((x) => delete b[x]);
    b.key = v;
    if (sp) b.eq = sp.opts ? sp.opts[0] : sp.min;
  }
  else if (/^ia[pmtfs]$/.test(k)) { // air conditioner fields; "" = leave unchanged
    const f = { iap: "on", iam: "mode", iat: "temp", iaf: "fan", ias: "swing" }[k], set = Object.assign({}, b.set);
    if (v === "" || v === undefined || v === null) delete set[f]; else set[f] = k === "iat" ? +v : v;
    if (f === "mode" && set.mode !== undefined) delete set.on; // a mode is sent as a whole state, "on" would repeat it
    if (f === "on" && set.on !== undefined) delete set.mode;
    b.set = set;
  }
  else if (k === "vm") { const x = b.set !== undefined ? b.set : b.add; delete b.set; delete b.add; b[v] = v === "add" ? +x || 1 : String(x ?? ""); }
  else if (k === "bon") { b.json = Object.assign({}, typeof b.json === "object" && b.json ? b.json : {}, { mac: b.mac, enabled: v }); b.cmd = "set"; }
  else if (k === "at" || k === "from" || k === "to") { b[k] = v === "t" ? (/^\d/.test(b[k]) ? b[k] : "12:00") : v; if (v === "t") delete b[k === "at" ? "off" : k + "_off"]; }
  else if (v === undefined || v === "" || (typeof v === "number" && isNaN(v))) delete b[k];
  else b[k] = v;
  if (k === "mac" && b.a === "ble" && b.cmd === "set" && b.json) b.json = Object.assign({}, b.json, { mac: b.mac });
}
// catalog properties of a device; null while loading (redraws when ready)
function auProps(id, mode) {
  if (!id || typeof aucProps !== "function") return id ? [] : null;
  const k = id + "|" + mode;
  if (!(k in AU.P)) { AU.P[k] = null; aucProps(id, mode).then((l) => { AU.P[k] = l || []; }, () => { AU.P[k] = []; }).then(() => { if (AU.r) auDraw(); }).catch((e) => console.error(e)); } // a redraw error must not wipe the loaded list
  return AU.P[k];
}

// "lumi.sensor_motion · LUMI lumi.sensor_motion" -> "LUMI lumi.sensor_motion": the subtitle only when it adds something
const auDevLabel = (d) => (d.sub && d.sub !== d.name ? (d.sub.includes(d.name) ? d.sub : d.name + " · " + d.sub) : d.name);
// ---- editor: controls (HTML) ----
const auA = (k, ty, x = "") => ` data-k="${k}"${ty ? ` data-ty="${ty}"` : ""}${x}`;
const auRow = (l, h) => devRow(l, `<span class="au-c">${h}</span>`);
const auOpt = (v, t, sel, x = "") => `<option value="${uiEsc(v)}"${sel ? " selected" : ""}${x}>${uiEsc(t)}</option>`;
const auSel = (k, list, v, ty = "s", lab = "") => `<select class="form-select form-select-sm"${auA(k, ty)} aria-label="${uiEsc(lab || k)}">` +
  (list.some(([x]) => String(x) === String(v ?? "")) ? "" : auOpt(v ?? "", v === undefined || v === "" ? auT("pick") : "⚠ " + v + " (" + auT("unk") + ")", true)) +
  list.map(([x, t, dis]) => auOpt(x, t, String(x) === String(v), dis ? " disabled" : "")).join("") + "</select>";
// segmented buttons, value = JSON in data-v
const auSeg = (k, items, v) => devSeg({ items: items.map(([x, t]) => ({ v: x, t, label: t, on: JSON.stringify(x) === JSON.stringify(v) })), on: (r, x) => ({ a: ` data-k="${k}" data-v="${uiEsc(JSON.stringify(x))}"` }) });
const auIn = (k, ty, v, x = "") => `<input type="${/^(n|kb|dur)$/.test(ty) ? "number" : ty === "color" ? "color" : ty === "time" ? "time" : "text"}" class="form-control form-control-sm"${auA(k, ty)} value="${uiEsc(v ?? "")}"${x}>`;
const auSw = (k, v, lab) => devSwitch({ on: v !== false, label: lab, a: auA(k, "b") });
// duration in s / min / h, stored as seconds
function auDur(p, k, v) {
  const m = AU.u[p + k] || (v && v % 3600 === 0 ? 3600 : v && v % 60 === 0 ? 60 : 1);
  return `<span class="input-group input-group-sm au-dur">${auIn(k, "dur", v === undefined ? "" : +(v / m).toFixed(2), ` min="0" step="any" data-m="${m}"`)}<select class="form-select"${auA("_u", "", ` data-f="${k}"`)}>${[1, 60, 3600].map((x) => auOpt(x, auT("u." + x), x === m)).join("")}</select></span>`;
}
function auDev(p, k, b, kinds) {
  const C = auCat(), v = b[k] || "", lc = String(v).toLowerCase(), gl = { zb: "zb", grp: "grp", ble: "ble" };
  let hit = false, h = "";
  kinds.forEach((g) => {
    const l = C[g] || [];
    if (!l.length) return;
    h += `<optgroup label="${uiEsc(auT("g." + gl[g]))}">` + l.map((d) => { const on = String(d.id).toLowerCase() === lc; hit = hit || on; return auOpt(on ? v : d.id, auDevLabel(d) + (d.online === false ? " (" + auT("v.offline") + ")" : ""), on); }).join("") + "</optgroup>";
  });
  const cust = AU.cu[p] || (v && !hit && !kinds.some((g) => (C[g] || []).length));
  return `<select class="form-select form-select-sm au-dev"${auA(k, "s")} aria-label="${uiEsc(auT("f.dev"))}">${hit ? "" : auOpt(v, v ? "⚠ " + v + " (" + auT("unk") + ")" : auT("pick"), true)}${h}${auOpt("__c", auT("cust"), false)}</select>` + (cust ? auIn(k, "s", v, ' placeholder="0x… / AA:BB:…"') : "");
}
// value control for a catalog property
function auVal(k, spec, v, ty = "l") {
  const o = spec && spec.opts, w = (x) => (spec.words && spec.words[x]) || (typeof aucWord === "function" && spec.id ? aucWord(spec.id, spec.key, x) : null) || auT("v." + x, { defaultValue: String(x) });
  if (o && o.length && o.length <= 4 && (spec.kind === "bool" || o.length <= 3)) return auSeg(k, o.map((x) => [x, w(x)]), v) + (o.some((x) => x === v) || v === undefined || v === "" ? "" : auIn(k, ty, v));
  if (o && o.length) return auSel(k, o.map((x) => [x, w(x)]), v, "l");
  if (spec && spec.kind === "num") return auIn(k, ty, v, `${spec.min !== undefined ? ` min="${spec.min}"` : ""}${spec.max !== undefined ? ` max="${spec.max}"` : ""} step="${spec.step || "any"}" inputmode="decimal"`) + (spec.unit ? `<span class="dev-dim">${uiEsc(spec.unit)}</span>` : "");
  if (spec && spec.kind === "color") return auIn(k, "s", /^#/.test(v) ? v : "#ffffff", ' style="max-width:4rem"');
  return auIn(k, ty, v);
}
// property picker: zb key or BLE prop:inst
function auProp(p, b, mode) {
  const id = b.dev || b.mac, l = auProps(id, mode), ble = !!b.mac, cur = ble ? (b.prop !== undefined ? b.prop + ":" + (b.inst || 1) : "") : b.key;
  if (!id) return ["", null];
  if (l === null) return [`<span class="dev-dim">${uiEsc(auT("load"))}</span>`, null];
  const f = l.find((x) => (ble ? x.prop + ":" + (x.inst || 1) : x.key) === cur), spec = f ? Object.assign({ id }, f) : null,  cust = AU.cu[p + "p"] || (!l.length && cur === undefined);
  const h = auSel(ble ? "bp" : "pk", [...l.map((x) => [ble ? x.prop + ":" + (x.inst || 1) : x.key, (x.label || x.key) + (x.unit ? ", " + x.unit : ""), ble && !(x.prop > 0)]), ["__c", auT("cust")]], cur, "s", auT("f.prop"));
  return [h + (cust ? (ble ? auIn("prop", "n", b.prop, ' placeholder="id" style="max-width:5rem"') + auIn("inst", "n", b.inst, ' style="max-width:4rem"') : auIn("key", "s", b.key)) : ""), spec];
}
// comparator + value (+ direction for "crosses"); chg = "any change" allowed (triggers)
function auCmp(p, b, spec, chg, w) {
  const op = AU_OPS.find((k) => k in b) || "", txt = spec && spec.kind !== "num", ops = ["", ...AU_OPS].filter((o) => (o || chg) && (o !== "cross" || chg) && (!txt || /^(|eq|ne)$/.test(o)));
  let h = auRow(auT("f.cmp"), auSeg("op", ops.map((o) => [o, o ? AU_SYM[o] : auT("chg")]), op));
  if (op) h += auRow(auT("f.val"), auVal("cv", spec || { kind: "text" }, b[op], op === "eq" || op === "ne" ? "l" : "n"));
  if (op === "cross") h += auRow(auT("f.dir"), auSeg("dir", [["", auT("dir.both")], ["up", auT("dir.up")], ["down", auT("dir.down")]], b.dir || ""));
  if (w) h += auRow(auT("f.for"), auDur(p, "for", b.for));
  return h;
}
function auTime(k, b, ok) {
  const v = b[k], sun = /^sun/.test(v || "");
  return auRow(auT("f." + k), auSeg(k, [["t", auT("tm.t")], ["sunrise", auT("tm.sunrise")], ["sunset", auT("tm.sunset")]], sun ? v : v === undefined ? "" : "t")) +
    (v === undefined ? "" : sun ? auRow(auT("f.off"), auIn(ok, "n", b[ok], ' step="1"')) : auRow("", auIn(k, "time", v)));
}
const auDays = (b) => auRow(auT("f.days"), `<span class="dev-chips au-days">${[0, 1, 2, 3, 4, 5, 6].map((i) => `<button type="button" class="dev-chip${(b.days === undefined ? 127 : b.days) & (1 << i) ? " on" : ""}" data-k="days" data-v="${i}">${uiEsc(auT("wd." + i))}</button>`).join("")}</span>`);
const auRules = (k, v, self) => auSel(k, AU.file.rules.filter((r) => r.id !== self).map((r) => [r.id, r.name || "#" + r.id]), v, "n", auT("f.id"));
function auVars(p, v) {
  const s = new Set(auCat().vars || []);
  JSON.stringify(AU.file.rules.concat(AU.r || [])).replace(/"name":"([A-Za-z0-9_]{1,11})","(?:set|add|eq|ne|lt|gt|le|ge)"/g, (m, n) => s.add(n)).replace(/\{\{var\.(\w+)\}\}/g, (m, n) => s.add(n));
  if (v) s.add(v);
  const neu = AU.cu[p + "v"];
  return auSel("name", [...[...s].sort().map((x) => [x, x]), ["__n", auT("new")]], neu ? "__n" : v, "s", auT("f.name")) + (neu ? auIn("name", "s", v, ' pattern="[A-Za-z0-9_]{1,11}" maxlength="11"') : "");
}
// template chips: human label + the code, a tooltip and one hint line (what is inserted, when)
const auChip = (t, f) => { const n = /^\{\{(\w+)/.exec(t)[1]; return `<button type="button" class="dev-chip" data-tpl="${uiEsc(t)}" data-f="${f}" title="${uiEsc(auT("tpl." + n + "H"))}">${uiEsc(auT("tpl." + n))} <b>${uiEsc(t === "{{var.}}" ? "{{var.NAME}}" : t)}</b></button>`; };
const auTpl = (k) => `<span class="dev-chips au-tpl">${AU_TPL.map((t) => auChip(t, k)).join("")}</span><small class="dev-dim d-block w-100">${uiEsc(auT("tpl.hint"))}</small>`;

// body of one block
function auBody(p, b, s) {
  const tk = AU_SEC[s][0], tag = b[tk], W = s === "when", R = auRow, C = auCat();
  const devp = (kinds, mode, w, chg) => { let h = R(auT("f.dev"), auDev(p, b.mac !== undefined || tag === "ble" ? "mac" : "dev", b, kinds)); const [ph, spec] = auProp(p, b, mode); if (ph) h += R(auT("f.prop"), ph); return h + ((b.dev || b.mac) ? auCmp(p, b, spec, chg, w) : ""); };
  switch (s + ":" + tag) {
    case "when:zb": return devp(["zb"], "read", true, true);
    case "if:zb": return devp(["zb"], "read", false, false);
    case "when:ble": return devp(["ble"], "read", true, true);
    case "if:ble": return devp(["ble"], "read", false, false) + R(auT("f.max_age"), auDur(p, "max_age", b.max_age));
    case "when:zb_action": {
      let h = R(auT("f.dev"), auDev(p, "dev", b, ["zb"]));
      const l = auProps(b.dev, "read") || [], spec = l.find((x) => x.key === (b.key || "action")) || l.find((x) => x.kind === "event") || { kind: "text" };
      return h + (b.dev ? R(auT("f.eq"), auVal("eq", spec, b.eq)) : "");
    }
    case "when:zb_avail": return R(auT("f.dev"), auDev(p, "dev", b, ["zb"])) + R(auT("f.state"), auSeg("state", "online offline joined left".split(" ").map((x) => [x, auT("v." + x)]), b.state));
    case "if:zb_online": return R(auT("f.dev"), auDev(p, "dev", b, ["zb"])) + R(auT("f.online"), auSw("online", b.online, auT("f.online")));
    case "when:ir": {
      const m = AU.cu[p + "m"] || (b.proto || b.code ? "code" : "preset");
      let h = R(auT("f.type"), auSeg("irm", [["preset", auT("irm.pre")], ["code", auT("irm.code")]], m));
      if (m === "preset") return h + R(auT("f.preset"), auSel("preset", (C.irPre || []).map((x) => [x.name, x.name]), b.preset));
      return h + R(auT("f.proto"), auSel("proto", (C.irProto || []).map((x) => [x, x]), b.proto)) + R(auT("f.code"), auIn("code", "s", b.code, ' spellcheck="false"') + `<button type="button" class="btn btn-sm btn-outline-secondary au-last">${uiEsc(auT("lastIr"))}</button>`);
    }
    case "when:radio": return R(auT("f.uart"), auSeg("uart", [[0, auT("any")], [1, "Radio 1"], [2, "Radio 2"]], b.uart ?? 0)) + R(auT("f.ev"), auSeg("ev", [["info", auT("v.info")], ["fw", auT("v.fw")]], b.ev));
    case "when:mqtt": return R(auT("f.topic"), auIn("topic", "s", b.topic, ' placeholder="home/+/mode"')) + R(auT("f.key"), auIn("key", "s", b.key, ' placeholder="json key"')) + auCmp(p, b, null, true, false);
    case "when:time": return auTime("at", b, "off") + auDays(b);
    case "when:every": return R(auT("f.int"), auDur(p, "s", b.s));
    case "when:net": case "when:mqtt_conn": return R(auT("f.state"), auSeg("state", [["up", auT("v.up")], ["down", auT("v.down")]], b.state));
    case "when:heap": return R(auT("f.lt"), auIn("lt", "kb", b.lt === undefined ? "" : Math.round(b.lt / 1024), ' min="1"') + '<span class="dev-dim">KB</span>');
    case "when:rule": return R(auT("f.id"), auRules("id", b.id, AU.r.id));
    case "if:time": return auTime("from", b, "from_off") + auTime("to", b, "to_off");
    case "if:days": return auDays(b);
    case "if:var": return R(auT("f.name"), auVars(p, b.name)) + auCmp(p, b, null, false, false);
    case "if:rule_on": return R(auT("f.id"), auRules("id", b.id)) + R(auT("f.on"), auSw("on", b.on, auT("f.on")));
    case "if:mqtt_up": return R(auT("f.up"), auSw("up", b.up, auT("f.up")));
    case "if:any": case "if:not": {
      const l = tag === "any" ? (Array.isArray(b.of) ? b.of : []) : b.of && typeof b.of === "object" ? [b.of] : [];
      const sub = l.map((x, i) => auBlk(p + ".of" + (tag === "any" ? "." + i : ""), x, "if", true)).join("");
      return `<div class="au-sub">${sub}${tag === "not" && l.length ? "" : auAddBtn(p)}${AU.pk === p ? auPicker(p, AU_SUBC.split(" ").filter((t) => auHas("if", t))) : ""}</div>`;
    }
    case "do:zb": case "else:zb": {
      let h = R(auT("f.dev"), auDev(p, "dev", b, ["zb", "grp"]));
      if (!b.dev) return h;
      const l = auProps(b.dev, "write");
      if (l === null) return h + R("", `<span class="dev-dim">${uiEsc(auT("load"))}</span>`);
      const set = b.set && typeof b.set === "object" ? b.set : {};
      Object.entries(set).forEach(([k, v]) => {
        const spec = l.find((x) => x.key === k);
        h += `<div class="dev-row au-set" data-sk="${uiEsc(k)}"><span class="dev-l">${uiEsc(auT("f.prop"))}</span><span class="au-c">${auSel("sk", l.map((x) => [x.key, (x.label || x.key) + (x.unit ? ", " + x.unit : "")]), k, "s", auT("f.prop"))}${auVal("sv", spec || { kind: "text" }, v)}${auChip("{{val}}", "sv")}</span><button type="button" class="dev-b" data-k="srm" aria-label="${uiEsc(auT("del"))}">${uiIcon("x")}</button></div>`;
      });
      const free = l.filter((x) => !(x.key in set));
      return h + (free.length ? R("", `<button type="button" class="btn btn-sm btn-link p-0" data-k="sadd" data-v="${uiEsc(JSON.stringify(free[0].key))}">${uiEsc(auT("addv"))}</button>`) : "");
    }
    case "if:ir": { // assumed state of an air conditioner / fan (condition only: no state trigger)
      const kinds = (x) => (typeof irT === "function" ? irT("kind." + x.kind) : x.kind), l = (C.irDev || []).filter((x) => x.kind === "ac" || x.kind === "fan" || x.kind === "lamp");
      const d = l.find((x) => String(x.id) === String(b.dev));
      let h = R(auT("f.dev"), auSel("icDev", l.map((x) => [x.id, x.name + " · " + kinds(x)]), b.dev, "s"));
      if (d) {
        const fl = auIrFields(d), sp = fl[b.key];
        h += R(auT("f.prop"), auSel("icKey", Object.keys(fl).map((k) => [k, auIrL(k)]), b.key, "s"));
        if (sp) h += auCmp(p, b, sp, false, false);
      }
      return h + `<div class="form-text au-irnote" role="note">${uiEsc(auT("irNote"))}</div>`;
    }
    case "do:ir": case "else:ir": {
      if (b.code && !b.preset && b.dev === undefined) return R("", `<span class="dev-dim">${uiEsc(auT("rawonly"))}</span>`);
      const m = AU.cu[p + "m"] || (b.dev !== undefined ? "dev" : "preset"), d = (C.irDev || []).find((x) => String(x.id) === String(b.dev));
      let h = R(auT("f.type"), auSeg("irm", [["dev", auT("irm.key")], ["preset", auT("irm.pre")]], m));
      if (m === "preset") return h + R(auT("f.preset"), auSel("preset", (C.irPre || []).map((x) => [x.name, x.name]), b.preset));
      const kinds = (x) => (typeof irT === "function" ? irT("kind." + x.kind) : x.kind);
      h += R(auT("f.dev"), auSel("irDev", (C.irDev || []).map((x) => [x.id, x.name + " · " + kinds(x) + (x.ok === false ? " (" + auT("irna") + ")" : ""), x.ok === false]), b.dev, "s"));
      if (!d) return h;
      if (d.kind === "lamp" || d.kind === "fan" && d.caps && (d.caps.speeds || d.caps.osc)) {
        const fm = AU.cu[p + "f"] || (b.set ? "set" : "k");
        h += R(auT("f.type"), auSeg("irfm", [["k", auT("irfm.k")], ["set", auT("irfm.set")]], fm));
        if (fm === "set") return h + auIrFan(d.caps, b.set && typeof b.set === "object" ? b.set : {});
      }
      if (d.kind !== "ac") return h + R(auT("f.key"), auSel("irk", d.keys.map((x) => [x.k, x.label || x.k]), b.k));
      return h + auIrAc(d.caps || {}, b.set && typeof b.set === "object" ? b.set : {});
    }
    case "do:ble": case "else:ble": {
      let h = R(auT("f.dev"), auDev(p, "mac", b, ["ble"]));
      if (b.cmd && b.cmd !== "set") return h + R(auT("f.cmd"), auIn("cmd", "s", b.cmd)) + R(auT("f.json"), auIn("json", "j", b.json === undefined ? "" : JSON.stringify(b.json), ' spellcheck="false"'));
      return h + R(auT("f.state"), auSeg("bon", [[true, auT("en")], [false, auT("dis")]], b.json && b.json.enabled));
    }
    case "do:mqtt": case "else:mqtt": return R(auT("f.topic"), auIn("topic", "s", b.topic)) + R(auT("f.payload"), auIn("payload", "s", b.payload)) + R(" ", auTpl("payload")) +
      R(auT("f.retain"), auSw("retain", !!b.retain, auT("f.retain"))) + R(auT("f.qos"), auSeg("qos", [[0, "0"], [1, "1"]], b.qos ?? 0));
    case "do:radio_reset": case "else:radio_reset": return R(auT("f.uart"), auSeg("uart", [[1, "Radio 1"], [2, "Radio 2"]], b.uart));
    case "do:wait": case "else:wait": return R(auT("f.s"), auDur(p, "s", b.s));
    case "do:var": case "else:var": {
      const m = "add" in b ? "add" : "set";
      return R(auT("f.name"), auVars(p, b.name)) + R(auT("f.type"), auSeg("vm", [["set", auT("vm.set")], ["add", auT("vm.add")]], m)) + R(auT("f.val"), auIn(m, m === "add" ? "n" : "s", b[m])) + (m === "set" ? R(" ", auTpl("set")) : "");
    }
    case "do:rule": case "else:rule": return R(auT("f.id"), auRules("id", b.id)) + R(auT("f.on"), auSeg("on", [[true, auT("v.true")], [false, auT("v.false")], ["toggle", auT("v.toggle")]], b.on));
    case "when:button": return R(auT("f.press"), auSeg("press", ["click", "double", "long"].map((x) => [x, auT("pr." + x)]), b.press || "click")) +
      (auHw("btn") ? "" : auNote("noBtn")) + ((b.press || "click") !== "double" ? auNote("btnLeds") : "");
    case "when:temp": case "if:temp": {
      const op = ["gt", "lt", "ge", "le"].find((k) => k in b) || "", ops = W ? ["gt", "lt"] : ["gt", "lt", "ge", "le"], src = b.src || "board";
      let h = R(auT("f.src"), auSeg("src", [["board", auT("src.board")], ["1w", auT("src.1w")]], src)) + (auHw(src === "1w" ? "t1w" : "tBoard") ? "" : auNote("noTemp"));
      h += R(auT("f.cmp"), auSeg("op", ops.map((o) => [o, AU_SYM[o]]), op)) + (op ? R(auT("f.val"), auIn("cv", "n", b[op], ' min="-100" max="200" step="0.5" inputmode="decimal"') + '<span class="dev-dim">°C</span>') : "");
      return W ? h + R(auT("f.hyst"), auIn("hyst", "n", b.hyst, ' min="0.1" max="10" step="0.1" placeholder="1" inputmode="decimal"') + '<span class="dev-dim">°C</span>') + R(auT("f.for"), auDur(p, "for", b.for)) : h;
    }
    case "when:link": return R(auT("f.lto"), auSeg("to", [["eth", auT("ln.eth")], ["wifi", auT("ln.wifi")]], b.to));
    case "do:led": case "else:led": {
      const has = { all: auHw("ledPwr") || auHw("ledMode"), pwr: auHw("ledPwr"), mode: auHw("ledMode") }, l = b.led || "all";
      return R(auT("f.led"), auSeg("led", ["all", "pwr", "mode"].map((x) => [x, auT("led." + x) + (has[x] ? "" : " ⚠")]), l)) + (has[l] ? "" : auNote("noLed")) +
        R(auT("f.state"), auSeg("on", [[true, auT("v.true")], [false, auT("v.false")], ["toggle", auT("v.toggle")]], b.on));
    }
    case "do:night": case "else:night": return R(auT("f.night"), auSeg("on", [[true, auT("v.true")], [false, auT("v.false")]], b.on)) + (auHw("ledPwr") || auHw("ledMode") ? "" : auNote("noLed")) + auNote("nightH");
    case "do:mqtt_reconnect": case "else:mqtt_reconnect": return auNote("mqrH");
    case "do:log": case "else:log": return R(auT("f.text"), auIn("text", "s", b.text)) + R(" ", auTpl("text"));
  }
  return "";
}
function auBlk(p, b, s, sub) {
  const tk = AU_SEC[s][0], tag = b[tk], g = auGrpOf(tag), act = s === "do" || s === "else", i = +p.split(".").pop();
  const mv = (d, ok) => `<button type="button" class="dev-b" data-k="mv" data-v="${d}"${ok ? "" : " disabled"} aria-label="${d < 0 ? "up" : "down"}">${uiIcon(d < 0 ? "up" : "down")}</button>`;
  const n = (auRef(p)[0] || []).length, x = (AU.st && AU.ed !== null && (AU.st.rules || []).find((y) => y.id === AU.ed)) || {};
  const tr = !sub && ((s === "when" && x.tt === i) ? " au-tt" : (s === "if" && x.tc === i) ? " au-tc" : "");
  return `<div class="au-blk${tr}${auNoHw(tag) ? " au-nohw" : ""}" data-p="${p}"><div class="dev-row au-h">${uiIcon(AU_ICO[tag] || AU_ICO[g], "dim")}<span class="dev-l"><b>${uiEsc(auT("b" + tk + "." + tag, { defaultValue: tag }))}</b>${s === "if" ? auCk(p) : ""}</span>` +
    (act && !sub ? mv(-1, i > 0) + mv(1, i < n - 1) : "") + `<button type="button" class="dev-b" data-k="rm" aria-label="${uiEsc(auT("del"))}">${uiIcon("x")}</button></div>${auBody(p, b, s)}</div>`;
}
const auNote = (k) => `<div class="form-text au-note" role="note">${uiEsc(auT("hw." + k))}</div>`;
// result of GET /api/automation/check for the condition at p ("if.1", "if.2.of.0", "if.3.of" for not)
function auCkGet(p) {
  if (!AU.ck || AU.ck.id !== AU.ed) return null;
  const k = p.split(".").slice(1);
  let o = AU.ck.c.find((c) => c.i === +k[0]);
  for (let j = 1; o && j < k.length; j++) if (k[j] !== "of") o = (o.of || [])[0]; else if (/^\d+$/.test(k[j + 1] || "")) o = (o.of || [])[+k[++j]]; else o = (o.of || [])[0];
  return o || null;
}
function auCk(p) {
  const c = auCkGet(p);
  return c ? ` <span class="badge au-ck text-bg-${c.ok ? "success" : "danger"}">${c.ok ? "✓" : "✗"}${c.v !== undefined ? " " + uiEsc(c.v) : ""}</span>` : "";
}
const auAddBtn = (p) => `<button type="button" class="btn btn-sm btn-link p-0 au-add" data-add="${p}">${uiEsc(auT("addBlk"))}</button>`;
function auPicker(p, tags) {
  return `<div class="au-pick" data-pp="${p}">` + Object.keys(AU_GRP).map((g) => {
    const l = AU_GRP[g].split(" ").filter((t) => tags.includes(t));
    return l.length ? `<div class="dev-row"><span class="dev-dim au-pg">${uiEsc(auT("pg." + g))}</span><span class="dev-chips">${l.map((t) => `<button type="button" class="dev-chip${auNoHw(t) ? " au-nohw" : ""}" data-new="${t}"${auNoHw(t) ? ` title="${uiEsc(auT("hw.none"))}"` : ""}>${uiIcon(AU_ICO[t] || AU_ICO[g], "dim")} ${uiEsc(auT("b" + AU_SEC[auSec(p)][0] + "." + t, { defaultValue: t }))}</button>`).join("")}</span></div>` : "";
  }).join("") + "</div>";
}
function auDraw() {
  const r = AU.r, L = (AU.st && AU.st.limits) || {};
  if (!r) return;
  $("#auIdT").text("#" + r.id);
  if (document.activeElement.id !== "auName") $("#auName").val(r.name || "");
  $("#auROn").prop("checked", r.on !== false);
  uiSetHtml(auEl("auModeSeg"), auSeg("mode", ["restart", "single", "queued"].map((m) => [m, auT("m." + m)]), r.mode || "restart"));
  uiSetHtml(auEl("auSecs"), Object.keys(AU_SEC).map((s) => {
    const l = Array.isArray(r[s]) ? r[s] : [], full = l.length >= (L[AU_SEC[s][1]] || { trig: 4, cond: 4, act: 8, els: 4 }[AU_SEC[s][1]]);
    return `<div class="card au-sec au-${s} mb-3"><div class="card-header d-flex align-items-center gap-2 py-1"><b>${uiEsc(auT("sec." + s))}</b><span class="ms-auto d-flex gap-2 align-items-center">${s === "if" && l.length && AU.ed !== null ? `<button type="button" class="btn btn-sm btn-link p-0" id="auCkBtn">${uiEsc(auT("ck.btn"))}</button>` : ""}${full ? "" : auAddBtn(s)}</span></div>` +
      (s === "if" && AU.ck && AU.ck.id === AU.ed && AU.ck.stale ? `<div class="form-text px-3">${uiEsc(auT("ck.stale"))}</div>` : "") +
      (l.length || AU.pk === s ? `<div class="card-body py-2">${AU.pk === s ? auPicker(s, auTags(s)) : ""}${l.map((b, i) => auBlk(s + "." + i, b, s)).join("")}</div>` : "") + "</div>";
  }).join(""));
  if (!auEl("auJ").hidden && document.activeElement.id !== "auJT") $("#auJT").val(JSON.stringify(r, null, 1));
}
// ---- editor: events (bound once) ----
// one click on a segmented button / link with data-v; sk = key of the enclosing set row (zb action), if any
function auClick(p, k, v, sk) {
  if (k === "mode") AU.r.mode = v;
  else if (k === "mv") { const [o, i] = auRef(p); if (o[i + v]) [o[i], o[i + v]] = [o[i + v], o[i]]; }
  else if (k === "sadd") auSet(p, "sk", [null, v]);
  else if (k === "sv") { if (sk !== undefined) auSet(p, "sv", [sk, v]); } // the value of ONE set row, never [v[0], v[1]] of a string
  else auSet(p, k, v);
}
function auEdBind() {
  const blk = (el) => $(el).closest("[data-p]").attr("data-p"), redraw = () => auDraw();
  $("#auForm").on("click", "[data-v]", function (e) {
    auClick(blk(this), this.dataset.k, JSON.parse(this.dataset.v), $(this).closest("[data-sk]").attr("data-sk"));
    e.preventDefault(); redraw();
  }).on("click", "[data-k=rm]", function () {
    const [o, i] = auRef(blk(this));
    if (Array.isArray(o)) o.splice(i, 1); else delete o[i];
    redraw();
  }).on("click", "[data-k=srm]", function () { auSet(blk(this), "sk", [$(this).closest("[data-sk]").attr("data-sk"), null]); redraw(); })
    .on("click", ".au-add", function () { AU.pk = AU.pk === this.dataset.add ? null : this.dataset.add; redraw(); })
    .on("click", "[data-new]", function () {
      const p = $(this).closest("[data-pp]").attr("data-pp"), s = auSec(p), t = this.dataset.new, nb = Object.assign({ [AU_SEC[s][0]]: t }, JSON.parse(JSON.stringify(AU_DEF[s + ":" + t] || AU_DEF[t] || {})));
      if (t === "not") nb.of = undefined, delete nb.of;
      if (p === s) (AU.r[s] = Array.isArray(AU.r[s]) ? AU.r[s] : []).push(nb);
      else { const b = auGet(p); if (b.c === "any") (b.of = Array.isArray(b.of) ? b.of : []).push(nb); else b.of = nb; }
      AU.pk = null; redraw();
    })
    .on("click", "[data-tpl]", function () {
      const f = this.dataset.f, $b = $(this).closest(f === "sv" ? ".au-set" : "[data-p]"), $i = $b.find(`input[data-k=${f}]`).first();
      if (f === "sv") { auSet(blk(this), "sv", [$b.attr("data-sk"), this.dataset.tpl]); return redraw(); }
      $i.val($i.val() + this.dataset.tpl).trigger("change");
    })
    .on("click", ".au-last", function () {
      const p = blk(this);
      // SCHEMA §ir: byte protocols "0x" + data hex, address/command protocols "0x" + hex(address << 16 | command)
      fetch("/api/ir/preset?last=1", { cache: "no-store" }).then((r) => r.json()).then((c) => {
        if (!c || !c.protocol) throw 0;
        auSet(p, "proto", c.protocol); auSet(p, "code", "0x" + (c.data ? String(c.data) : ((c.address || 0) * 65536 + (c.command || 0)).toString(16)).toUpperCase()); redraw();
      }).catch(() => uiSnack("auSnack", "", auT("nolast"), true));
    })
    .on("input change", "input[data-k], select[data-k]", function (e) {
      const p = blk(this), k = this.dataset.k, ty = this.dataset.ty, x = this.type === "checkbox" ? this.checked : this.value.trim();
      if (!p || (e.type === "input" && (this.nodeName === "SELECT" || this.type === "checkbox"))) return;
      let v = x;
      if (k === "_u") { AU.u[p + this.dataset.f] = +x; return redraw(); }
      if (k === "name" && x === "__n") { AU.cu[p + "v"] = 1; return redraw(); }
      if (k === "name" && this.nodeName === "INPUT" && x && !/^[A-Za-z0-9_]{1,11}$/.test(x)) return void this.classList.add("is-invalid");
      this.classList.remove("is-invalid");
      if (ty === "n") v = x === "" ? undefined : +x;
      else if (ty === "dur") v = x === "" ? undefined : Math.round(+x * +this.dataset.m);
      else if (ty === "kb") v = x === "" ? undefined : Math.round(+x * 1024);
      else if (ty === "l") v = auLit(x);
      else if (ty === "j") { try { v = x === "" ? undefined : JSON.parse(x); } catch (er) { return void this.classList.add("is-invalid"); } }
      if (k === "sk") v = [$(this).closest("[data-sk]").attr("data-sk"), x];
      if (k === "sv") v = [$(this).closest("[data-sk]").attr("data-sk"), this.type === "color" ? x : auLit(x)];
      if (k === "cv" && ty === "n" && /\{\{/.test(x)) v = x;
      auSet(p, k, v);
      if (e.type === "change") redraw(); else if (!auEl("auJ").hidden) $("#auJT").val(JSON.stringify(AU.r, null, 1));
    })
    .on("input", "#auName", function () { AU.r.name = this.value.trim(); })
    .on("change", "#auROn", function () { AU.r.on = this.checked; })
    .on("click", "#auCkBtn", auCheck)
    .on("click", "#auJBtn", () => { auEl("auJ").hidden = !auEl("auJ").hidden; auEl("auJT").classList.remove("is-invalid"); redraw(); })
    .on("input", "#auJT", function () { try { const j = JSON.parse(this.value); if (j && typeof j === "object" && !Array.isArray(j)) { AU.r = j; this.classList.remove("is-invalid"); redraw(); } } catch (e) { this.classList.add("is-invalid"); } });
}
// conditions of the SAVED rule evaluated now on the gateway (nothing runs); badges per condition
function auCheck() {
  const id = AU.ed, saved = AU.file.rules.find((x) => x.id === id);
  if (id === null) return;
  fetch("/api/automation/check?id=" + id, { cache: "no-store" }).then(async (r) => {
    const j = await r.json().catch(() => ({ err: String(r.status) }));
    if (!r.ok) throw r.status === 404 ? { err: "nosave" } : r.status === 409 && !j.err ? { err: "off" } : j;
    AU.ck = { id, c: Array.isArray(j.c) ? j.c : [], stale: JSON.stringify((saved || {}).if || []) !== JSON.stringify(AU.r.if || []) };
    if (AU.r) auDraw();
  }).catch((e) => uiSnack("auSnack", "", e && e.err === "nosave" ? auT("ck.nosave") : auErrText(e), true));
}
function auSave() {
  const r = JSON.parse(JSON.stringify(AU.r)), old = AU.file.rules.find((x) => x.id === AU.ed);
  ["if", "else"].forEach((s) => { if (Array.isArray(r[s]) && !r[s].length && !(old && s in old)) delete r[s]; });
  const rules = AU.file.rules.filter((x) => x.id !== AU.ed), at = AU.file.rules.findIndex((x) => x.id === AU.ed);
  rules.splice(at < 0 ? rules.length : at, 0, r);
  auPut({ v: 1, rules }, true);
}
function auShowErr(e) { $("#auErr").text(auErrText(e)).prop("hidden", false); }
function auPut(file, fromForm) {
  return auReq("/rules", file).then(() => { if (fromForm) auShowForm(false); auEl("auRaw").hidden = true; return auLoad(); })
    .catch((e) => (fromForm ? auShowErr(e) : errToast(auErrText(e))));
}
function auRaw(save) {
  let f;
  try { f = JSON.parse($("#auRawT").val()); } catch (e) { return errToast(auErrText({ err: "json", path: "" })); }
  if (save) return auPut(f);
  auReq("/check", f).then(() => uiSnack("auSnack", "", auT("valid"), false, 3000)).catch((e) => errToast(auErrText(e)));
}
function auExport() {
  const a = document.createElement("a");
  a.href = URL.createObjectURL(new Blob([JSON.stringify(AU.file, null, 1)], { type: "application/json" }));
  a.download = "automation.json"; a.click(); setTimeout(() => URL.revokeObjectURL(a.href), 1000);
}
function auImport() {
  const f = this.files[0]; this.value = "";
  if (f) f.text().then((t) => { let j; try { j = JSON.parse(t); } catch (e) { return errToast(auErrText({ err: "json", path: "" })); } auPut(j); });
}

// editor open on the rule that just ran: move the outlines without redrawing the controls (focus, typing)
function auTraceEd() {
  const x = (AU.st.rules || []).find((y) => y.id === AU.ed) || {};
  document.querySelectorAll("#auSecs .au-blk").forEach((el) => {
    const k = el.dataset.p.split(".");
    if (k.length !== 2) return;
    el.classList.toggle("au-tt", k[0] === "when" && x.tt === +k[1]);
    el.classList.toggle("au-tc", k[0] === "if" && x.tc === +k[1]);
  });
}
// ---- SSE ----
function automationSse(es) {
  es.addEventListener("automation_log", (e) => {
    if (!auOnPage()) return;
    const p = auEl("auLog"), line = (() => { try { return JSON.parse(e.data); } catch (x) { return e.data; } })();
    p.textContent = (p.textContent + auLine(line) + "\n").split("\n").slice(-200).join("\n");
    p.scrollTop = p.scrollHeight;
  });
  es.addEventListener("automation_state", (e) => {
    if (!auOnPage() || !AU.st) return;
    try { const s = JSON.parse(e.data), r = (AU.st.rules || []).find((x) => x.id === s.id); if (r) { delete r.tt; delete r.tc; Object.assign(r, s, { runs: (r.runs || 0) + 1, last: Math.floor(Date.now() / 1000) }); auRender(); if (AU.r && AU.ed === s.id) auTraceEd(); } } catch (x) {}
  });
}
if (typeof module === "object") module.exports = { AU, auSet, auClick, auBody, auBlk, auDraw, auSum, auRef, auGet, auTrace, auCkGet, auNoHw, auPicker, auTags, BLOCKS, AU_SEC };
