// /zigbee: local Zigbee coordinator (docs/ZIGBEE_INTERFACES.md §4, §6). REST = /api/zigbee/*, live data = /events
// SSE (zb_status, zb_device, zb_state, zb_event, zb_permit). Called from functions.js: zigbeeInit, zigbeeStop,
// zigbeeSse. Mock without hardware: node tools/web/devserver.mjs mock-zigbee 3000  ->  http://localhost:3000/zigbee

const ZB_API = "/api/zigbee/";
const ZB_DEV_FIELDS = ["zbMode", "zbAdapter", "zbUart", "zbUrl", "zbBaud", "zbChannel", "zbLibUrl", "zbMaxDev", "zbHaDisc", "zbHomedDisc"];
const ZB_TOGGLE = ["switch", "light", "binary"];
const ZB_HYDRATE_MAX = 30; // devices whose values are fetched on load; the rest fill in from zb_state events
const ZB = { live: false, devs: new Map(), status: null, cfg: null, poll: null, tick: null, open: null, listAt: 0, hydrating: false,
  permit: { left: 0, at: 0, total: 1 } };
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
  if (!li || window.location.pathname === "/zigbee") return;
  try {
    const r = await fetch(ZB_API + "status", { cache: "no-store" });
    li.hidden = r.status === 404 || r.status === 501;
  } catch {
    /* offline */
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
  $("#zbRadio").text(s.adapter ? s.adapter + (s.fw ? " · fw " + s.fw : "") : "—");
  $("#zbIeee").text(s.ieee || "—");
  $("#zbNet").text(s.channel ? s.channel + " · PAN " + (s.panId || "—") : "—");
  $("#zbExtPan").text(s.extPanId || "—");
  const lib = s.lib || {};
  $("#zbLibInfo").text(lib.state && lib.state !== "off" ? lib.state + " · " + zbT("st.cached", { n: lib.cached || 0 }) : zbT("st.libOff"));
  $("#zbDevTotal").text((s.devices || 0) + " / " + (s.maxDevices || 0));
  $("#zbPermitBtn").prop("disabled", s.state !== "up");
}

async function zbLoadStatus() {
  try {
    ZB.status = await zbFetch("status");
    zbNotice(0);
    zbPaintStatus();
    if (ZB.status.permitJoin > 0) zbPermitSet(ZB.status.permitJoin);
  } catch (e) {
    ZB.status = null;
    if (e.status === 409) zbNotice(zbT("err.disabled"));
    else if (e.status === 404 || e.status === 501) zbNotice(zbT("err.unsupported"));
    else if (e.status === 503) zbNotice(zbT("err.notReady"));
    else zbNotice(zbT("err.unreachable"));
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

// ---- devices ----
function zbAgo(ts) {
  if (!ts) return zbT("dev.never");
  const s = Math.max(0, Math.floor(Date.now() / 1000) - ts);
  if (s < 5) return zbT("dev.now");
  const t = s < 60 ? s + " s" : s < 3600 ? Math.floor(s / 60) + " min" : s < 86400 ? Math.floor(s / 3600) + " h" : Math.floor(s / 86400) + " d";
  return zbT("dev.ago", { t });
}

function zbUnit(d, name) {
  const e = (d.exposes || []).find((x) => x.name === name);
  return e && e.unit ? " " + e.unit : "";
}

function zbVal(v) {
  return typeof v === "number" ? String(Math.round(v * 10) / 10) : v == null ? "—" : String(v);
}

async function zbLoadDevices() {
  try {
    const r = await zbFetch("devices");
    const old = ZB.devs;
    ZB.devs = new Map((r.devices || []).map((d) => [d.ieee, { ...old.get(d.ieee), ...d }]));
    ZB.listAt = Date.now();
    zbRender();
    zbHydrate();
  } catch (e) {
    if (e.status === 409) {
      ZB.devs = new Map();
      zbRender();
    }
  }
}

function zbRow(ieee, cls) {
  return document.querySelector('#zbDevList tr.' + (cls || "zb-dev") + '[data-ieee="' + ieee + '"]');
}

function zbEnsureRow(d) {
  let tr = zbRow(d.ieee);
  if (tr) return tr;
  tr = document.createElement("tr");
  tr.className = "zb-dev";
  tr.dataset.ieee = d.ieee;
  const c = [];
  for (let i = 0; i < 7; i++) c.push(tr.appendChild(document.createElement("td")));
  ["zb-name", "zb-model", "zb-type", "zb-lqi", "zb-seen", "zb-val", "zb-act text-nowrap"].forEach((k, i) => (c[i].className = k));
  c[0].innerHTML = '<button type="button" class="btn btn-sm btn-link p-0 text-start zb-expand"><span class="zb-n fw-semibold"></span><br><small class="text-body-secondary zb-sub"></small></button>';
  c[4].className = "zb-seen text-nowrap";
  c[3].innerHTML = '<span class="zb-lqi-n"></span><div class="progress mt-1 zb-lqi-bar" style="height: 5px; min-width: 56px"><div class="progress-bar"></div></div>';
  c[6].innerHTML =
    '<button type="button" class="btn btn-sm btn-outline-secondary zb-rename" title="' + zbT("dev.rename") + '">✎</button> ' +
    '<button type="button" class="btn btn-sm btn-outline-secondary zb-reinterview" title="' + zbT("dev.reinterview") + '">↻</button> ' +
    '<button type="button" class="btn btn-sm btn-outline-danger zb-remove" title="' + zbT("dev.remove") + '">✕</button>';
  return tr;
}

function zbEnsureDetail(tr) {
  const ieee = tr.dataset.ieee;
  let det = zbRow(ieee, "zb-detail");
  if (!det) {
    det = document.createElement("tr");
    det.className = "zb-detail table-light";
    det.dataset.ieee = ieee;
    const td = det.appendChild(document.createElement("td"));
    td.colSpan = 7;
    tr.after(det);
  }
  return det;
}

function zbRender() {
  const tb = document.getElementById("zbDevList");
  if (!tb) return;
  const list = [...ZB.devs.values()];
  const keep = new Set(list.map((d) => d.ieee));
  tb.querySelectorAll("tr[data-ieee]").forEach((tr) => {
    if (!keep.has(tr.dataset.ieee) || (tr.classList.contains("zb-detail") && tr.dataset.ieee !== ZB.open)) tr.remove();
  });
  const empty = tb.querySelector(".zb-empty");
  if (!list.length) {
    if (!empty) {
      const tr = document.createElement("tr");
      tr.className = "zb-empty";
      const td = tr.appendChild(document.createElement("td"));
      td.colSpan = 7;
      td.textContent = ZB.status ? zbT("dev.empty") : "—";
      tb.appendChild(tr);
    }
  } else if (empty) empty.remove();
  let anchor = null;
  list.forEach((d) => {
    const tr = zbEnsureRow(d);
    if (!tr.parentElement || tr.previousElementSibling !== anchor) anchor ? anchor.after(tr) : tb.prepend(tr); // server order
    zbPaint(d);
    anchor = tr;
    if (d.ieee === ZB.open) {
      anchor = zbEnsureDetail(tr);
      zbDetailRender(d);
    }
  });
  $("#zbDevCount").text(list.length);
  relayoutMasonry();
}

function zbPaint(d) {
  const tr = zbRow(d.ieee);
  if (!tr) return;
  const c = tr.children;
  const idle = d.interview !== "done";
  $(".zb-n", tr).text(d.name || d.model || d.ieee);
  $(".zb-sub", tr).text(d.ieee + (d.lib && d.lib !== "ok" ? " · " + zbT("dev.lib." + d.lib, { defaultValue: d.lib }) : ""));
  c[1].textContent = [d.manuf, d.model].filter(Boolean).join(" ") || "—";
  c[2].textContent = [zbT("dev." + d.type, { defaultValue: d.type }), zbT("dev." + d.power, { defaultValue: d.power })].join(" · ") + (d.active === false ? " · " + zbT("dev.inactive") : "");
  const lqi = +d.lqi || 0;
  $(".zb-lqi-n", tr).text(lqi);
  $(".progress-bar", tr).css("width", Math.min(100, (lqi / 254) * 100) + "%").attr("class", "progress-bar " + (lqi >= 150 ? "bg-success" : lqi >= 80 ? "bg-warning" : "bg-danger"));
  c[4].textContent = d.active === false ? zbT("dev.inactive") : zbAgo(d.lastSeen);
  const vals = Object.entries(d.state || {}).filter(([k]) => k !== "linkQuality").slice(0, 3).map(([k, v]) => k + ": " + zbVal(v) + zbUnit(d, k));
  c[5].textContent = idle ? zbT("dev.iv." + d.interview, { defaultValue: d.interview }) : vals.length ? vals.join(" · ") : "—";
  $(".zb-remove", tr).prop("hidden", d.type === "coord");
}

async function zbHydrate() {
  if (ZB.hydrating || !ZB.live) return;
  ZB.hydrating = true;
  try {
    let n = 0;
    for (const d of ZB.devs.values()) {
      if (!ZB.live) break;
      if (d.detail || d.interview !== "done" || n++ >= ZB_HYDRATE_MAX) continue;
      try {
        const x = await zbFetch("device?ieee=" + d.ieee);
        Object.assign(d, { exposes: x.exposes || [], state: x.state || {}, ep: x.ep || [], warnings: x.warnings || [], detail: true });
        zbPaint(d);
      } catch {
        /* stays without values until a zb_state event */
      }
    }
  } finally {
    ZB.hydrating = false;
  }
}

function zbMsg(text) {
  const el = $("#zbDevMsg").text(text || "").stop(true, true).css("opacity", 1);
  if (text) el.fadeTo(8000, 0.4);
}

let zbListPending = 0;
function zbRefreshSoon() {
  // joined / left: reload the list, but not more often than every 3 s
  const wait = Math.max(0, 3000 - (Date.now() - ZB.listAt));
  clearTimeout(zbListPending);
  zbListPending = setTimeout(zbLoadDevices, wait);
}

// ---- device detail: endpoints, exposes with controls for writable ones, warnings ----
function zbCtl(d, e) {
  const v = (d.state || {})[e.name];
  const w = e.access === "rw" || e.access === "w";
  const attrs = ' class="zb-ctl form-control form-control-sm" data-k="' + e.name + '" data-ep="' + e.ep + '"';
  if (!w) return '<span class="zb-valtext" data-k="' + e.name + '"></span>';
  if (Array.isArray(e.enum) && e.enum.length)
    return '<select' + attrs + '>' + e.enum.map((o) => '<option value="' + zbEsc(String(o)) + '">' + zbEsc(String(o)) + "</option>").join("") + "</select>";
  if (ZB_TOGGLE.includes(e.type)) return '<div class="form-check form-switch m-0"><input type="checkbox" role="switch"' + attrs + '></div>';
  if (v === true || v === false) return '<div class="form-check form-switch m-0"><input type="checkbox" role="switch"' + attrs + "></div>";
  return '<input type="number"' + attrs + (e.min != null ? ' min="' + e.min + '"' : "") + (e.max != null ? ' max="' + e.max + '"' : "") + (e.step != null ? ' step="' + e.step + '"' : "") + ">";
}

function zbEsc(s) {
  return String(s).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);
}

function zbDetailRender(d) {
  const det = zbRow(d.ieee, "zb-detail");
  if (!det || det.dataset.ready === "1") return void zbDetailValues(d);
  det.dataset.ready = "1";
  const eps = (d.ep || []).map((e) => "EP" + e.ep + " · 0x" + (e.p || 0).toString(16).padStart(4, "0") + " / 0x" + (e.d || 0).toString(16).padStart(4, "0")).join("<br>");
  const warn = (d.warnings || []).map((w) => '<div class="text-danger">' + zbEsc(w) + "</div>").join("");
  const rows = (d.exposes || []).map(
    (e) =>
      "<tr><td>" + zbEsc(e.name) + '</td><td class="text-body-secondary">' + e.ep + '</td><td class="text-body-secondary">' + zbEsc(e.type || "") + " · " + zbEsc(e.access || "") +
      '</td><td class="zb-dval">' + zbCtl(d, e) + '</td><td class="text-body-secondary">' + zbEsc([e.min != null ? e.min + "…" + e.max : "", e.unit || ""].filter(Boolean).join(" ")) + "</td></tr>"
  );
  const key = (l, v) => "<tr><td>" + l + '</td><td class="text-monospace">' + zbEsc(v) + "</td></tr>";
  $("td", det).html(
    '<div class="row"><div class="col-md-5"><table class="table table-sm mb-0"><tbody>' +
      key(zbT("det.ieee"), d.ieee) + key(zbT("det.nwk"), d.nwk || "—") + key(zbT("det.ep"), eps || "—") + key(zbT("det.lib"), zbT("dev.lib." + d.lib, { defaultValue: d.lib || "none" })) +
      "</tbody></table>" + warn + '</div><div class="col-md-7">' + (rows.length ? '<table class="table table-sm mb-0"><thead><tr><th>' + zbT("det.exp") + "<th>EP<th>" + zbT("det.acc") + "<th>" + zbT("det.val") + "<th></th></tr></thead><tbody>" + rows.join("") + "</tbody></table>" : '<span class="text-body-secondary">' + zbT("det.noExp") + "</span>") + "</div></div>"
  );
  zbDetailValues(d);
}

function zbDetailValues(d) {
  const det = zbRow(d.ieee, "zb-detail");
  if (!det || det.dataset.ready !== "1") return;
  $(det)
    .find(".zb-valtext")
    .each((_, el) => {
      const k = el.dataset.k;
      $(el).text(zbVal((d.state || {})[k]) + zbUnit(d, k));
    });
  $(det)
    .find(".zb-ctl")
    .each((_, el) => {
      if (document.activeElement === el) return; // do not fight the user
      const v = (d.state || {})[el.dataset.k];
      if (el.type === "checkbox") el.checked = v === true || v === "on" || v === 1;
      else if (v !== undefined) el.value = v;
    });
}

async function zbToggle(d, tr) {
  if (ZB.open === d.ieee) {
    zbRow(d.ieee, "zb-detail")?.remove();
    ZB.open = null;
    return;
  }
  zbRow(ZB.open || "", "zb-detail")?.remove();
  ZB.open = d.ieee;
  const det = zbEnsureDetail(tr);
  if (!d.detail) {
    try {
      Object.assign(d, (({ exposes, state, ep, options, warnings }) => ({ exposes, state, ep, options, warnings }))(await zbFetch("device?ieee=" + d.ieee)), { detail: true });
    } catch (e) {
      zbError(e);
    }
    if (ZB.open !== d.ieee) return; // closed while loading
  }
  zbDetailRender(d);
  relayoutMasonry();
}

async function zbDevAction(d, what) {
  const name = d.name || d.model || d.ieee;
  try {
    if (what === "rename") {
      const n = (prompt(zbT("dev.renameQ", { n: name }) + "\n" + zbT("dev.renameT"), d.name || "") || "").trim();
      if (!n) return;
      await zbFetch("device/rename", { ieee: d.ieee, name: n });
      d.name = n;
      zbPaint(d);
    } else if (what === "reinterview") {
      if (!confirm(zbT("dev.reinterviewQ", { n: name }))) return;
      await zbFetch("device/reinterview", { ieee: d.ieee });
      Object.assign(d, { interview: "new", lib: "pending" });
      zbPaint(d);
      zbMsg(zbT("dev.reinterviewing", { n: name }));
    } else if (what === "remove") {
      const bye = (force) => zbFetch("device/remove", { ieee: d.ieee, force });
      if (!confirm(zbT("dev.removeQ", { n: name }))) return;
      try {
        await bye(false);
      } catch (e) {
        if (e.status !== 409 && e.status !== 504) throw e;
        if (!confirm(zbT("dev.forceQ", { n: name }))) return;
        await bye(true);
      }
      if (ZB.open === d.ieee) ZB.open = null;
      ZB.devs.delete(d.ieee);
      if (ZB.status) ZB.status.devices = Math.max(0, (ZB.status.devices || 1) - 1);
      zbRender();
      zbPaintStatus();
    }
  } catch (e) {
    zbError(e);
  }
}

function zbOnListClick(e) {
  const tr = e.target.closest("tr.zb-dev");
  if (!tr) return;
  const d = ZB.devs.get(tr.dataset.ieee);
  if (!d) return;
  if (e.target.closest(".zb-expand")) return void zbToggle(d, tr);
  const b = e.target.closest(".zb-rename,.zb-reinterview,.zb-remove");
  if (b) return void zbDevAction(d, b.classList.contains("zb-rename") ? "rename" : b.classList.contains("zb-reinterview") ? "reinterview" : "remove");
}

async function zbOnCtlChange(e) {
  const det = e.target.closest("tr.zb-detail");
  const el = e.target.closest(".zb-ctl");
  if (!det || !el) return;
  const d = ZB.devs.get(det.dataset.ieee);
  const exp = d && (d.exposes || []).find((x) => x.name === el.dataset.k && x.ep === +el.dataset.ep);
  if (!exp) return;
  let v;
  if (el.type === "checkbox") v = el.checked ? "on" : "off";
  else if (el.tagName === "SELECT") v = exp.enum.includes(el.value) ? el.value : +el.value;
  else {
    v = Number(el.value);
    if (el.value === "" || !Number.isFinite(v)) return;
  }
  try {
    await zbFetch("device/set", { ieee: d.ieee, ep: +el.dataset.ep, values: { [el.dataset.k]: v } });
  } catch (err) {
    zbError(err);
  }
}

// ---- SSE (zb_* events on the existing /events stream) ----
function zbOnStatus(s) {
  if (!s || typeof s !== "object") return;
  ZB.status = s;
  zbNotice(0);
  zbPaintStatus();
  if (s.permitJoin !== undefined && Math.abs(s.permitJoin - zbPermitLeft()) > 2) zbPermitSet(s.permitJoin);
  if (ZB.status.devices !== ZB.devs.size && Date.now() - ZB.listAt > 5000) zbRefreshSoon();
}

function zbOnDevice(x) {
  if (!x || !x.ieee) return;
  const cur = ZB.devs.get(x.ieee);
  if (!cur) {
    ZB.devs.set(x.ieee, x);
    zbRefreshSoon();
  } else Object.assign(cur, x);
  zbRender();
  if (ZB.open === x.ieee) zbDetailValues(cur || x);
}

function zbOnState(x) {
  const d = x && ZB.devs.get(x.ieee);
  if (!d) return; // a device the list does not have (yet): the next list refresh brings it
  d.state = { ...(d.state || {}), ...(x.values || {}) };
  d.lastSeen = d.power === "mains" ? Math.floor(Date.now() / 1000) : d.lastSeen;
  zbPaint(d);
  if (ZB.open === d.ieee) zbDetailValues(d);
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
  }
  if (["joined", "left", "limitReached"].includes(x.event)) zbRefreshSoon();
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
  ZB.open = null;
}

function zigbeeInit() {
  zigbeeStop();
  ZB.live = true;
  ZB.open = null;
  const sel = document.getElementById("zbPermitTime");
  const ch = document.getElementById("zbChannel");
  if (ch.options.length === 1) for (let i = 11; i <= 26; i++) ch.add(new Option(i, i));
  $("#zbCfgForm").on("submit", zbSave).on("input change", zbDirty);
  $("#zbCfgForm").on("change", "#zbUart", zbFormDep);
  $("#zbPermitBtn").on("click", zbPermit);
  $("#zbDevList").on("click", zbOnListClick).on("change", zbOnCtlChange);
  zbFormDep();
  zbPaintStatus();
  zbLoadStatus().then(() => {
    if (ZB.live) zbLoadDevices();
  });
  zbFillForm({});
  zbFetch("settings").then(zbFillForm).catch((e) => e.status !== 404 && console.warn("zigbee:", e.message));
  ZB.poll = setInterval(() => {
    if (document.hidden) return;
    zbLoadStatus();
    zbLoadDevices();
  }, 20000); // fallback when SSE is not connected
  let n = 0;
  ZB.tick = setInterval(() => {
    zbPermitPaint();
    if (++n % 20 === 0) $("#zbDevList tr.zb-dev").each((_, tr) => zbPaint(ZB.devs.get(tr.dataset.ieee)));
  }, 500);
}

$(document).ready(zigbeeNavProbe);
