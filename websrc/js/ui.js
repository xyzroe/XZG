// Shared, protocol-neutral web UI (#274). Naming: ui* = generic helpers (escaping, icons, DOM patching),
// dev* = device UI used by every protocol page (cards, tiles, controls, climate), CSS classes dev-* (card, controls)
// and devd-* (device dialog), theme variables --ui-*. zb*/ir* names only for Zigbee-only / IR-only code.
const uiEsc = (s) => String(s ?? "").replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" })[c]);

// ---- icons (24x24, stroke) ----
const UI_ICONS = {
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
  logic: '<circle cx="6" cy="6" r="2"/><circle cx="6" cy="18" r="2"/><circle cx="18" cy="12" r="2"/><path d="M6 8v8M8 6h2a6 6 0 0 1 6 5M8 18h2a6 6 0 0 0 6-5"/>',
  clock: '<circle cx="12" cy="12" r="8"/><path d="M12 7.5V12l3 2"/>',
  other: '<rect x="5" y="5" width="14" height="14" rx="3"/><path d="M9.5 10a2.5 2.5 0 1 1 3.5 2.3c-.7.3-1 .8-1 1.5M12 16h.01"/>',
  bat: '<rect x="3" y="7" width="16" height="10" rx="2"/><path d="M21.5 11v2M6 10v4M9 10v4"/>', power: '<path d="M13 3 5 14h6l-1 7 8-11h-6z"/>', sun: '<circle cx="12" cy="12" r="4"/><path d="M12 3v2M12 19v2M3 12h2M19 12h2M5.6 5.6 7 7M17 17l1.4 1.4M5.6 18.4 7 17M17 7l1.4-1.4"/>',
  up: '<path d="m6 14 6-6 6 6"/>', down: '<path d="m6 10 6 6 6-6"/>', stop: '<rect x="7" y="7" width="10" height="10" rx="1"/>', x: '<path d="M6 6l12 12M18 6 6 18"/>', net: '<circle cx="12" cy="12" r="2.5"/><circle cx="5" cy="5" r="2"/><circle cx="19" cy="6" r="2"/><circle cx="17" cy="19" r="2"/><path d="m6.5 6.5 3.7 3.7M17.3 7.3l-3.4 3M13 14.3l3 3"/>' };
const uiIcon = (n, c = "") => '<svg class="dev-i ' + c + '" viewBox="0 0 24 24" aria-hidden="true">' + (UI_ICONS[n] || UI_ICONS.sensor) + "</svg>";

// DOM patching: only changed nodes are replaced, focus and inputs survive; true = something changed
function uiMorph(a, b) {
  if (a.nodeName !== b.nodeName) return void a.replaceWith(b);
  if (a.nodeType === 3) return void (a.data !== b.data && (a.data = b.data));
  if (a.dataset && a.dataset.keep && a.dataset.keep === b.dataset.keep) return;
  if (a.type === "range" && Date.now() - ZB.drag < 2500 && a === ZB.dragEl) return;
  for (const t of [...a.attributes]) if (!b.hasAttribute(t.name) && t.name !== "open" && t.name !== "disabled") a.removeAttribute(t.name);
  for (const t of b.attributes) if (a.getAttribute(t.name) !== t.value) a.setAttribute(t.name, t.value);
  const x = [...a.childNodes], y = [...b.childNodes];
  y.forEach((n, i) => (x[i] ? uiMorph(x[i], n) : a.appendChild(n)));
  x.slice(y.length).forEach((n) => n.remove());
  if (a.type === "checkbox") a.checked = b.checked;
  else if (/^(INPUT|SELECT)$/.test(a.nodeName) && (a !== document.activeElement || a.nodeName === "SELECT" || a.type === "range")) a.value = b.value;
}
function uiSetHtml(el, h) {
  if (!el || el._h === h) return false;
  const t = document.createElement(el.nodeName);
  t.innerHTML = h;
  const x = [...el.childNodes], y = [...t.childNodes];
  y.forEach((n, i) => (x[i] ? uiMorph(x[i], n) : el.appendChild(n)));
  x.slice(y.length).forEach((n) => n.remove());
  el._h = h;
  return true;
}

// snackbar at the bottom of the page or of the open device dialog; one per page (id), replaced by the next
const uiSnackT = {};
function uiSnack(id, dlgId, text, bad, ms) {
  const dl = document.getElementById(dlgId);
  $("#" + id).remove();
  $("<div>", { id, role: "status", class: "dev-snack" + (bad ? " bad" : ""), text }).appendTo(dl && dl.open ? dl : "#main");
  clearTimeout(uiSnackT[id]);
  uiSnackT[id] = setTimeout(() => $("#" + id).remove(), bad ? 7000 : ms);
}
// "colorTemperature", "dew_point" -> "Color temperature", "Dew point": name without a translation
const uiHuman = (k) => (k = k.replace(/([a-z\d])([A-Z])/g, "$1 $2").replace(/_/g, " ").toLowerCase()).charAt(0).toUpperCase() + k.slice(1);
// number in the language of the page, with as many decimals as the unit needs
function uiNum(v, u) {
  const dg = { "%": 0, lx: 0, ppm: 0, ppb: 0, "°C": 1, W: 1 }[u] ?? (u === "V" && v >= 50 ? 0 : 2);
  try { return v.toLocaleString(i18next.language, { maximumFractionDigits: dg }); } catch { return String(+v.toFixed(dg)); }
}
// seconds since 1970 -> "5 min ago"
function uiAgo(ts) {
  const T = (k, o) => i18next.t("p.zb." + k, o);
  if (!ts) return T("dev.never");
  const s = Math.max(0, Math.floor(Date.now() / 1000) - ts);
  if (s < 5) return T("dev.now");
  const [u, n] = s < 60 ? ["s", 1] : s < 3600 ? ["min", 60] : s < 86400 ? ["h", 3600] : ["d", 86400], t = Math.floor(s / n) + " " + T("ui.u." + u);
  return T("dev.ago", { t });
}
const uiKv = (rows) => '<table class="table table-sm mb-2 w-auto"><tbody>' + rows.map(([k, v]) => "<tr><td class='text-body-secondary pe-3'>" + uiEsc(k) + "</td><td>" + v + "</td></tr>").join("") + "</tbody></table>";
// tabs of a card: buttons [data-tab] in bar, panes .ui-pane[data-pane]
function uiTab(bar, name) {
  $(bar).find(".nav-link").removeClass("active").filter('[data-tab="' + name + '"]').addClass("active");
  $(".ui-pane").each((i, p) => void (p.hidden = p.dataset.pane !== name)); // void: false would end the loop
}
// POST with a JSON body (/api/ir/, /api/ble/). Rejects with the reason of the firmware
function uiPost(url, body) {
  return new Promise((ok, fail) => {
    $.ajax({ type: "POST", url, data: typeof body === "string" ? body : JSON.stringify(body), contentType: "application/json", dataType: "json" })
      .done((r) => (r && r.event === "error" ? fail(r.reason) : ok(r)))
      .fail((x) => fail((x.responseJSON && x.responseJSON.reason) || x.responseText || x.statusText));
  });
}
// icon of a value, by its name in camel case
const DEV_KI = { battery: "bat", batteryLow: "bat", temperature: "climate", floorTemperature: "climate", humidity: "leak", moisture: "leak", waterLeak: "leak", illuminance: "sun", occupancy: "motion", motion: "motion", contact: "door", windowOpen: "door",
  smoke: "smoke", gas: "smoke", power: "power", energy: "power", current: "power", voltage: "power", action: "remote", co2: "air", voc: "air", pm25: "air", pm10: "air", pressure: "air" };
// signal: n = 0-4 bars
const devBars = (n, text, title) => '<span class="dev-sig s' + n + '" title="' + uiEsc(title) + '"><i></i><i></i><i></i><i></i> ' + uiEsc(text) + "</span>";
// battery: n = percent or null
const devBat = (n, low, title) => '<span class="dev-bat' + (low ? " bad" : "") + '" title="' + uiEsc(title) + '"><svg viewBox="0 0 26 14"><rect x="1" y="1" width="21" height="12" rx="3"/><path d="M24.5 5v4"/>' +
  (n != null || low ? '<rect class="f" x="3.5" y="3.5" height="7" rx="1" width="' + (16 * Math.max(6, Math.min(100, n ?? 8)) / 100).toFixed(1) + '"/>' : "") + "</svg>" + (n != null ? n + "%" : "") + "</span>";
// tile with an icon, a value (+ unit) and a label (label is HTML: already escaped or a translation)
const devTile = (o) => '<div class="dev-t' + (o.bad ? " bad" : "") + '"' + (o.title ? ' title="' + uiEsc(o.title) + '"' : "") + ">" + uiIcon(o.i, "dim") + "<span><b>" + uiEsc(o.t) + (o.u ? " <small>" + uiEsc(o.u) + "</small>" : "") + "</b><em>" + o.label + "</em></span></div>";
// filter chip "label <b>count</b>" with data-cat
const devChip = (k, label, n, on, bad) => '<button type="button" class="dev-chip' + (on ? " on" : "") + (bad ? " bad" : "") + '" data-cat="' + k + '" aria-pressed="' + on + '">' + label + " <b>" + n + "</b></button>";
// tab of the device dialog (cls: devd-tab, or dev-chip for the sub tabs)
const devTab = (t, label, on, cls = "devd-tab") => '<button type="button" role="tab" class="' + cls + (on ? " on" : "") + '" data-dtab="' + t + '" aria-selected="' + on + '">' + label + "</button>";

// Device widgets: every page builds switches, selects, segments, steppers and the climate card/panel here,
// driven by data. Pages only map their device into the data and keep their own event handlers through `on(role, value)`,
// which returns { c: extra classes, a: extra attributes } for the element of that role.
const devHook = (o, role, v) => (o.on && o.on(role, v)) || {};
const devCls = (x) => (x.c ? " " + x.c : "");
const devRow = (label, body, cls) => '<div class="dev-row' + (cls ? " " + cls : "") + '">' + (label ? '<span class="dev-l">' + uiEsc(label) + "</span>" : "") + body + "</div>";
// switch: { on, label, pend, a: attributes, c: input classes }
const devSwitch = (o) => '<span class="form-check form-switch dev-sw' + (o.pend ? " dev-pend" : "") + '"><input class="form-check-input' + (o.c ? " " + o.c : "") + '" type="checkbox" role="switch" aria-label="' + uiEsc(o.label) + '"' + (o.a || "") + (o.on ? " checked" : "") + "></span>";
// select: { list, v, word(v), label, a, c }; an unknown or missing value shows "—"
const devSelect = (o) => {
  const same = (x) => String(x) === String(o.v), word = o.word || String;
  return '<select class="form-select form-select-sm w-auto' + (o.c ? " " + o.c : "") + '"' + (o.a || "") + ' aria-label="' + uiEsc(o.label) + '">' + (o.list.some(same) ? "" : '<option value="" selected disabled>—</option>') +
    o.list.map((x) => '<option value="' + uiEsc(x) + '"' + (same(x) ? " selected" : "") + ">" + uiEsc(word(x)) + "</option>").join("") + "</select>";
};
// segmented buttons: { items: [{ v, t, label, on }], on(role "seg", v) }
const devSeg = (o) => '<div class="dev-seg">' + o.items.map((x) => { const h = devHook(o, "seg", x.v); return '<button type="button" class="' + (x.on ? "on" : "") + devCls(h) + '"' + (h.a || "") + ' aria-label="' + uiEsc(x.label) + '">' + uiEsc(x.t) + "</button>"; }).join("") + "</div>";
// +/- button of a stepper
const devStep = (o, dir, ok) => { const h = devHook(o, "step", dir); return '<button type="button" class="dev-b' + devCls(h) + '"' + (h.a || "") + (ok ? "" : " disabled") + ' aria-label="' + uiEsc(o.label(dir > 0 ? "warmer" : "cooler")) + '">' + uiIcon(dir > 0 ? "plus" : "minus") + "</button>"; };

// ---- climate: Zigbee thermostat and IR air conditioner ----
// data: { cur, curT, set, setT, run, temps | min/max/step, can (sending possible), modes, mode, fans, fan, swings, swing,
//         pend: { set, mode }, word(group, v), label(key), note, on(role, v) } roles: step, mode, sel:<key>
const DEV_MODE = { off: ["pwr", "var(--ui-dim)"], auto: ["auto", "var(--ui-ac)"], heat_cool: ["auto", "var(--ui-ac)"], cool: ["cool", "#3b9cf0"], heat: ["sun", "#f97316"], emergency_heating: ["sun", "#f97316"], dry: ["leak", "#d6a106"], fan_only: ["fan", "#14a37f"] };
const devTemps = (c) => {
  if (c.temps) return c.temps;
  const st = c.step || 1;
  return c.max > c.min ? Array.from({ length: Math.round((c.max - c.min) / st) + 1 }, (x, i) => +(c.min + i * st).toFixed(2)) : [];
};
const devClimBtns = (c) => {
  const t = devTemps(c), ok = c.can !== false && typeof c.set === "number";
  return t.length ? [-1, 1].map((x) => devStep(c, x, ok && (x < 0 ? c.set > t[0] : c.set < t[t.length - 1]))) : null;
};
const wT = (v) => (v === undefined || v === null || v === "" ? "—" : v);
const devClimModeSel = (c) => { const h = devHook(c, "sel:mode"); return devSelect({ list: c.modes, v: c.mode, word: (x) => c.word("mode", x), label: c.label("mode"), a: h.a, c: h.c }); };
// card: big = current temperature (target when there is no sensor), stepper with the target, mode select
const devClimateCard = (c) => {
  const b = devClimBtns(c), hasCur = c.cur !== undefined, big = hasCur ? wT(c.curT ?? c.cur) : wT(c.setT ?? c.set);
  return (b || hasCur ? '<div class="dev-row dev-th"><span class="dev-big">' + uiEsc(big) + "<small>°C</small>" + (c.run ? '<i class="dev-heat" title="' + uiEsc(c.label("running")) + '"></i>' : "") + "</span>" +
    (b ? '<span class="dev-sp' + (c.pend && c.pend.set ? " dev-pend" : "") + '">' + b[0] + (hasCur ? "<b>" + uiEsc(wT(c.setT ?? c.set)) + "°</b>" : "") + b[1] + "</span>" : "") + "</div>" : "") +
    (c.modes.length ? devRow(c.label("mode"), devClimModeSel(c), c.pend && c.pend.mode ? "dev-pend" : "") : "");
};
// panel (detail / dialog): dial with the target, mode buttons, fan and swing rows
const devClimatePanel = (c) => {
  const t = devTemps(c), off = c.mode === "off", [ic, col] = DEV_MODE[off ? "off" : c.mode] || DEV_MODE.auto, b = devClimBtns(c), lo = t[0], hi = t[t.length - 1];
  const p = t.length && typeof c.set === "number" ? Math.max(0, Math.min(100, hi > lo ? ((c.set - lo) / (hi - lo)) * 100 : 100)) : 0, arc = "M43.4 156.6A80 80 0 1 1 156.6 156.6";
  const row = (key, list, v) => { if (!list || !list.length) return ""; const h = devHook(c, "sel:" + key); return devRow(c.label(key), devSelect({ list, v, word: (x) => c.word(key, x), label: c.label(key), a: h.a, c: h.c })); };
  const mode = (m) => { const h = devHook(c, "mode", m), [mi, mc] = DEV_MODE[m] || DEV_MODE.auto; return '<button type="button" class="dev-mode' + (m === c.mode ? " on" : "") + devCls(h) + '" style="--c:' + mc + '"' + (h.a || "") + ' aria-pressed="' + (m === c.mode) + '">' + uiIcon(mi) + "<span>" + uiEsc(c.word("mode", m)) + "</span></button>"; };
  return '<div class="dev-ac" style="--c:' + col + '"><div class="dev-dial' + (c.pend && c.pend.set ? " dev-pend" : "") + '"><svg viewBox="0 0 200 180" aria-hidden="true"><path pathLength="100" d="' + arc + '"/>' + (t.length ? '<path pathLength="100" class="v" style="stroke-dasharray:' + Math.max(0.1, p).toFixed(1) + ' 200" d="' + arc + '"/>' : "") + "</svg><div>" +
    uiIcon(ic) + (t.length ? "<b>" + uiEsc(wT(c.setT ?? c.set)) + "°</b>" : "") + "<span>" + uiEsc(c.word("mode", c.mode || "off")) + (c.run ? '<i class="dev-heat" title="' + uiEsc(c.label("running")) + '"></i>' : "") + "</span></div>" + (b ? '<div class="dev-pm">' + b.join("") + "</div>" : "") + "</div>" +
    (c.modes.length ? '<div class="dev-modes' + (c.pend && c.pend.mode ? " dev-pend" : "") + '">' + c.modes.map(mode).join("") + "</div>" : "") +
    ((r) => (r ? '<div class="devd-ctl">' + r + "</div>" : ""))(row("fan", c.fans, c.fan) + row("swing", c.swings, c.swing)) + (c.note ? '<p class="dev-note">' + uiEsc(c.note) + "</p>" : "") + "</div>";
};
