// Automations page (/automation): rule list, block form editor, raw JSON, live log.
// Data: /api/automation* (xzg_automation_component/SCHEMA.md §9, C5), SSE automation_log, automation_state. Every POST sends X-XZG: 1.
// Mock without hardware: node tools/web/devserver.mjs mock-full 3000 -> http://localhost:3000/automation
const AU = { live: false, st: null, file: { v: 1, rules: [] }, ed: null, pick: { zb: [], ble: [], ir: [] } };
const auT = (k, o) => i18next.t("automation." + k, o);
const auEl = (id) => document.getElementById(id);
const auLine = (l) => String(l).replace(/^(\d{9,})/, (t) => new Date(t * 1000).toLocaleTimeString()); // "<unix> r<id> <text>"
const auOnPage = () => AU.live && !!auEl("auRows");

// BLOCKS mirrors SCHEMA.md §5 + C1; the only place block fields are defined in the UI.
// Field "name:type[:a|b]": t text, n number, b bool, s select, j JSON, d days mask, c comparator, z Zigbee dev, m BLE MAC, p IR preset.
const CMP = ["c", "for:n"];
const BLOCKS = {
  when: {
    zb: ["dev:z", "key:t", ...CMP], zb_action: ["dev:z", "key:t", "eq:t"], zb_avail: ["dev:z", "state:s:online|offline|joined|left"], zb_net: [],
    ble: ["mac:m", "prop:n", "inst:n", ...CMP], ir: ["preset:p", "proto:t", "code:t"], radio: ["uart:s:0|1|2", "ev:s:info|fw"],
    mqtt: ["topic:t", "key:t", "c"], time: ["at:t", "off:n", "days:d"], every: ["s:n"], boot: [], net: ["state:s:up|down"],
    mqtt_conn: ["state:s:up|down"], heap: ["lt:n"], rule: ["id:n"],
  },
  if: {
    zb: ["dev:z", "key:t", "c"], zb_online: ["dev:z", "online:b"], ble: ["mac:m", "prop:n", "inst:n", "c", "max_age:n"],
    time: ["from:t", "from_off:n", "to:t", "to_off:n"], days: ["days:d"], var: ["name:t", "c"], rule_on: ["id:n", "on:b"],
    mqtt_up: ["up:b"], any: ["of:j"], not: ["of:j"],
  },
  do: {
    zb: ["dev:z", "ep:n", "set:j"], ir: ["preset:p", "code:j"], ble: ["cmd:t", "json:j"], mqtt: ["topic:t", "payload:t", "retain:b", "qos:s:0|1"],
    radio_reset: ["uart:s:1|2"], wait: ["s:n"], var: ["name:t", "set:t", "add:n"], rule: ["id:n", "on:s:true|false|toggle"], log: ["text:t"], restart: [],
  },
};
BLOCKS.else = BLOCKS.do;
const AU_SEC = { when: ["t", "trig"], if: ["c", "cond"], do: ["a", "act"], else: ["a", "els"] };
const AU_OPS = ["eq", "ne", "lt", "gt", "le", "ge", "cross"];
const AU_SYM = { eq: "=", ne: "≠", lt: "<", gt: ">", le: "≤", ge: "≥", cross: "↕" };
// SCHEMA C2: the "blocks" name a tag needs; null = always there
const auBit = (s, t) => (t.startsWith("zb") ? "zb" : /^mqtt/.test(t) ? "mqtt" : t === "radio_reset" ? "radio" : t === "restart" ? "sys" : ["ble", "ir", "radio"].includes(t) ? t : null);
const auHas = (s, t) => { const b = auBit(s, t); return !b || !AU.st || (AU.st.blocks || []).includes(b); };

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

async function automationInit() {
  AU.live = true;
  $("#auOn").on("change", function () { auReq("/cfg", { on: this.checked }).catch((e) => errToast(auErrText(e))).finally(auLoad); });
  $("#auSafeOff").on("click", () => auReq("/safe", { off: true }).catch((e) => errToast(auErrText(e))).finally(auLoad));
  $("#auLoc").on("click", () => auReq("/cfg", { lat: +$("#auLat").val(), lon: +$("#auLon").val() }).catch((e) => errToast(auErrText(e))).finally(auLoad));
  $("#auAdd").on("click", () => auEdit(null));
  $("#auCancel").on("click", () => auShowForm(false));
  $("#auSave").on("click", auSave);
  $("#auExport").on("click", auExport);
  $("#auImport").on("change", auImport);
  $("#auRawBtn").on("click", () => { const h = !auEl("auRaw").hidden; auEl("auRaw").hidden = h; if (!h) $("#auRawT").val(JSON.stringify(AU.file, null, 1)); });
  $("#auRawCheck").on("click", () => auRaw(false));
  $("#auRawSave").on("click", () => auRaw(true));
  $("#auRows").on("click", "button", function () {
    const id = +$(this).closest("tr").data("id"), act = $(this).data("act");
    if (act === "run") auReq("/run", { id }).then(() => auLoad()).catch((e) => errToast(auErrText(e)));
    if (act === "edit") auEdit(AU.file.rules.find((r) => r.id === id));
    if (act === "del" && confirm(auT("delQ"))) auPut({ v: 1, rules: AU.file.rules.filter((r) => r.id !== id) });
  }).on("change", "input", function () {
    auReq("/rule", { id: +$(this).closest("tr").data("id"), on: this.checked }).catch((e) => errToast(auErrText(e))).finally(auLoad);
  });
  auPickers();
  auReq("/log").then((t) => $("#auLog").text(typeof t === "string" && t ? t.split("\n").filter(Boolean).map(auLine).join("\n") + "\n" : "")).catch(() => {});
  await auLoad();
}
function automationStop() { AU.live = false; }

async function auLoad() {
  try {
    const [st, file] = await Promise.all([auReq(""), auReq("/rules")]);
    AU.st = st; AU.file = file && file.rules ? file : { v: 1, rules: [] };
  } catch (e) { return errToast(auErrText(e)); }
  if (auOnPage()) auRender();
}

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
  if (document.activeElement.id !== "auLat") $("#auLat").val(s.lat);
  if (document.activeElement.id !== "auLon") $("#auLon").val(s.lon);
  auEl("auEmpty").hidden = AU.file.rules.length > 0;
  $("#auAdd").prop("disabled", AU.file.rules.length >= ((s.limits || {}).rules || 16));
  uiSetHtml(auEl("auRows"), AU.file.rules.map((r) => {
    const x = rs.get(r.id) || {}, res = x.res || "";
    const cls = res === "ok" ? "success" : /^err/.test(res) ? "danger" : res ? "secondary" : "light";
    const last = x.last ? new Date(x.last * 1000).toLocaleString() : "—";
    return `<tr data-id="${r.id}"><td><div class="form-check form-switch mb-0"><input class="form-check-input" type="checkbox"${r.on !== false ? " checked" : ""}></div></td>
<td>${uiEsc(r.name || "#" + r.id)}</td><td><small>${uiEsc(last)}</small> ${res ? `<span class="badge text-bg-${cls}">${uiEsc(auT("res." + res.split(":")[0], { defaultValue: res }))}${res.includes(":") ? " " + uiEsc(res.split(":")[1]) : ""}</span>` : ""}</td>
<td>${x.runs || 0}</td><td class="text-end text-nowrap"><button type="button" class="btn btn-sm btn-outline-success" data-act="run">${uiEsc(auT("run"))}</button>
<button type="button" class="btn btn-sm btn-outline-primary" data-act="edit">${uiEsc(auT("edit"))}</button>
<button type="button" class="btn btn-sm btn-outline-danger" data-act="del">${uiEsc(auT("del"))}</button></td></tr>`;
  }).join(""));
}

// ---- pickers: friendly names for IEEE / MAC / preset ----
function auPickers() {
  const get = (u) => fetch(u, { cache: "no-store" }).then((r) => (r.ok ? r.json() : null)).catch(() => null);
  Promise.all([get("/api/zigbee/devices"), get("/api/ble/devices"), get("/api/ir/presets")]).then(([z, b, i]) => {
    AU.pick.zb = ((z && z.devices) || []).map((d) => [/^0x/i.test(d.ieee) ? d.ieee : "0x" + d.ieee, d.name || d.model || ""]);
    AU.pick.ble = ((b && b.devices) || []).map((d) => [d.mac, d.name || ""]);
    AU.pick.ir = (Array.isArray(i) ? i : (i && i.presets) || []).map((p) => [p.name, ""]); // GET /api/ir/presets = [{id,name,..}]
    const dl = (id, l) => `<datalist id="${id}">${l.map(([v, n]) => `<option value="${uiEsc(v)}">${uiEsc(n)}</option>`).join("")}</datalist>`;
    $("#auDl").remove();
    $("<div id='auDl' hidden>").html(dl("auDlz", AU.pick.zb) + dl("auDlm", AU.pick.ble) + dl("auDlp", AU.pick.ir)).appendTo("#main");
  });
}

// ---- form editor ----
function auShowForm(on) { auEl("auForm").hidden = !on; auEl("auList").hidden = on; if (typeof relayoutMasonry === "function") relayoutMasonry(); }
function auEdit(rule) {
  const ids = AU.file.rules.map((r) => r.id);
  AU.ed = rule ? rule.id : null;
  const r = rule || { id: [...Array(255).keys()].map((i) => i + 1).find((i) => !ids.includes(i)), name: "", on: true, mode: "restart", when: [{ t: "boot" }], do: [{ a: "log", text: "" }] };
  $("#auFormT").text(auT(rule ? "editT" : "addT"));
  $("#auMode").html(["restart", "single", "queued"].map((m) => `<option value="${m}">${uiEsc(auT("m." + m))}</option>`).join(""));
  $("#auId").val(r.id); $("#auName").val(r.name || ""); $("#auMode").val(r.mode || "restart"); $("#auROn").prop("checked", r.on !== false);
  auEl("auErr").hidden = true;
  $("#auSecs").html(Object.keys(AU_SEC).map((s) => `<div class="mb-3" data-sec="${s}"><div class="d-flex align-items-center mb-1"><b>${uiEsc(auT("sec." + s))}</b>
<button type="button" class="btn btn-sm btn-link ms-auto au-add">${uiEsc(auT("addBlk"))}</button></div><div class="au-blks"></div></div>`).join(""));
  Object.keys(AU_SEC).forEach((s) => (r[s] || []).forEach((b) => auBlock(s, b)));
  $("#auSecs").off().on("click", ".au-add", function () {
    const s = $(this).closest("[data-sec]").data("sec"), first = Object.keys(BLOCKS[s]).find((t) => auHas(s, t));
    auBlock(s, { [AU_SEC[s][0]]: first });
  }).on("click", ".au-rm", function () { $(this).closest(".au-blk").remove(); auLimits(); })
    .on("change", ".au-type", function () { const s = $(this).closest("[data-sec]").data("sec"); $(this).closest(".au-blk").replaceWith(auBlockHtml(s, { [AU_SEC[s][0]]: this.value })); })
    .on("change", ".au-op", function () { $(this).siblings(".au-dir").prop("hidden", this.value !== "cross"); });
  auShowForm(true);
}
function auLimits() {
  const L = (AU.st && AU.st.limits) || {};
  Object.entries(AU_SEC).forEach(([s, [, k]]) => {
    const n = $(`[data-sec=${s}] .au-blk`).length;
    $(`[data-sec=${s}] .au-add`).prop("disabled", n >= (L[k] || { trig: 4, cond: 4, act: 8, els: 4 }[k]));
  });
}
function auBlock(s, b) { $(`[data-sec=${s}] .au-blks`).append(auBlockHtml(s, b)); auLimits(); }
function auBlockHtml(s, b) {
  const tk = AU_SEC[s][0], tag = b[tk], opts = Object.keys(BLOCKS[s]).filter((t) => auHas(s, t) || t === tag);
  const sel = `<select class="form-select form-select-sm au-type" style="max-width:16rem">${opts.map((t) => `<option value="${t}"${t === tag ? " selected" : ""}>${uiEsc(auT("b" + tk + "." + t))}</option>`).join("")}</select>`;
  const fields = (BLOCKS[s][tag] || []).map((f) => auField(f, b)).join("");
  return $(`<div class="au-blk border rounded p-2 mb-2" data-tag="${tag}"><div class="d-flex gap-2 mb-1">${sel}<button type="button" class="btn btn-sm btn-outline-danger ms-auto au-rm">×</button></div><div class="row g-2">${fields}</div></div>`);
}
function auField(spec, b) {
  const [n, ty, o] = spec === "c" ? ["c", "c"] : spec.split(":"), lab = (k) => `<label class="form-label small mb-0">${uiEsc(auT("f." + k))}</label>`;
  const v = b[n], val = v === undefined ? "" : typeof v === "object" ? JSON.stringify(v) : String(v), inp = (t, x = "") => `<input type="${t}" class="form-control form-control-sm" data-f="${n}" data-ty="${ty}" value="${uiEsc(val)}"${x}>`;
  const col = (h, w = "col-sm-4") => `<div class="${w}">${h}</div>`;
  if (ty === "c") {
    const op = AU_OPS.find((k) => k in b) || "", cv = op ? (typeof b[op] === "string" ? b[op] : JSON.stringify(b[op])) : "";
    return col(lab("cmp") + `<div class="input-group input-group-sm"><select class="form-select au-op" data-f="op"><option value="">${uiEsc(auT("chg"))}</option>${AU_OPS.map((k) => `<option value="${k}"${k === op ? " selected" : ""}>${AU_SYM[k]}</option>`).join("")}</select>
<input type="text" class="form-control" data-f="cv" value="${uiEsc(cv)}"><select class="form-select au-dir" data-f="dir"${op === "cross" ? "" : " hidden"}>${["", "up", "down"].map((d) => `<option value="${d}"${d === (b.dir || "") ? " selected" : ""}>${uiEsc(auT("dir." + (d || "both")))}</option>`).join("")}</select></div>`, "col-sm-6");
  }
  if (ty === "s") return col(lab(n) + `<select class="form-select form-select-sm" data-f="${n}" data-ty="s"><option value=""></option>${o.split("|").map((x) => `<option value="${x}"${x === val ? " selected" : ""}>${uiEsc(auT("v." + x, { defaultValue: x }))}</option>`).join("")}</select>`, "col-sm-3");
  if (ty === "b") return col(`<div class="form-check mt-3"><input class="form-check-input" type="checkbox" data-f="${n}" data-ty="b"${v === false ? "" : v || n !== "retain" ? " checked" : ""}>${lab(n).replace("form-label small mb-0", "form-check-label small")}</div>`, "col-sm-3");
  if (ty === "d") {
    const m = v === undefined ? 127 : v;
    return col(lab("days") + `<div data-f="days" data-ty="d">${[0, 1, 2, 3, 4, 5, 6].map((i) => `<label class="me-2 small"><input type="checkbox" value="${i}"${m & (1 << i) ? " checked" : ""}> ${uiEsc(auT("wd." + i))}</label>`).join("")}</div>`, "col-12");
  }
  if (ty === "n") return col(lab(n) + inp("number"), "col-sm-3");
  const dl = { z: "auDlz", m: "auDlm", p: "auDlp" }[ty];
  return col(lab(n) + inp("text", dl ? ` list="${dl}"` : ty === "j" ? ' spellcheck="false"' : ""), ty === "j" || n === "payload" || n === "text" ? "col-12" : "col-sm-4");
}
function auLit(x) { if (x === "true" || x === "false") return x === "true"; if (x !== "" && !isNaN(+x)) return +x; return x; }
function auRead() {
  const r = { id: +$("#auId").val(), name: $("#auName").val().trim(), on: $("#auROn").prop("checked"), mode: $("#auMode").val() };
  Object.entries(AU_SEC).forEach(([s, [tk]]) => {
    const list = $(`[data-sec=${s}] .au-blk`).toArray().map((el, i) => {
      const b = { [tk]: $(el).data("tag") };
      $(el).find("[data-ty]").each(function () {
        const n = this.dataset.f, ty = this.dataset.ty;
        if (ty === "b") return void (b[n] = this.checked);
        if (ty === "d") { const m = $(this).find(":checked").toArray().reduce((a, c) => a | (1 << +c.value), 0); if (m !== 127) b.days = m; return; }
        const x = this.value.trim();
        if (x === "") return;
        if (ty === "n") b[n] = +x;
        else if (ty === "j") { try { b[n] = JSON.parse(x); } catch (e) { throw { err: "json", path: `rules[].${s}[${i}].${n}` }; } }
        else if (ty === "s") b[n] = auLit(x);
        else b[n] = x;
      });
      const op = $(el).find("[data-f=op]").val(), cv = $(el).find("[data-f=cv]").val();
      if (op) { b[op] = op === "eq" || op === "ne" ? auLit(cv) : +cv; const d = $(el).find("[data-f=dir]").val(); if (op === "cross" && d) b.dir = d; }
      return b;
    });
    if (list.length || s === "when" || s === "do") r[s] = list;
  });
  return r;
}
function auSave() {
  let r;
  try { r = auRead(); } catch (e) { return auShowErr(e); }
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
    try { const s = JSON.parse(e.data), r = (AU.st.rules || []).find((x) => x.id === s.id); if (r) { Object.assign(r, s, { runs: (r.runs || 0) + 1, last: Math.floor(Date.now() / 1000) }); auRender(); } } catch (x) {}
  });
}
