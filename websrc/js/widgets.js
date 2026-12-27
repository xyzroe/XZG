// Shared web widgets (#274): every page builds switches, selects, segments, steppers and the climate card/panel here,
// driven by data. Pages only map their device into the data and keep their own event handlers through `on(role, value)`,
// which returns { c: extra classes, a: extra attributes } for the element of that role.
const W = {};
W.esc = (s) => zbEsc(s);
W.i = (n, c) => zbI(n, c);
W.on = (o, role, v) => (o.on && o.on(role, v)) || {};
W.cls = (x) => (x.c ? " " + x.c : "");
W.row = (label, body, cls) => '<div class="zc-row' + (cls ? " " + cls : "") + '">' + (label ? '<span class="zc-l">' + W.esc(label) + "</span>" : "") + body + "</div>";
// switch: { on, label, pend, a: attributes, c: input classes }
W.sw = (o) => '<span class="form-check form-switch zc-sw' + (o.pend ? " zc-pend" : "") + '"><input class="form-check-input' + (o.c ? " " + o.c : "") + '" type="checkbox" role="switch" aria-label="' + W.esc(o.label) + '"' + (o.a || "") + (o.on ? " checked" : "") + "></span>";
// select: { list, v, word(v), label, a, c }; an unknown or missing value shows "—"
W.sel = (o) => {
  const same = (x) => String(x) === String(o.v), word = o.word || String;
  return '<select class="form-select form-select-sm w-auto' + (o.c ? " " + o.c : "") + '"' + (o.a || "") + ' aria-label="' + W.esc(o.label) + '">' + (o.list.some(same) ? "" : '<option value="" selected disabled>—</option>') +
    o.list.map((x) => '<option value="' + W.esc(x) + '"' + (same(x) ? " selected" : "") + ">" + W.esc(word(x)) + "</option>").join("") + "</select>";
};
// segmented buttons: { items: [{ v, t, label, on }], on(role "seg", v) }
W.seg = (o) => '<div class="zc-seg">' + o.items.map((x) => { const h = W.on(o, "seg", x.v); return '<button type="button" class="' + (x.on ? "on" : "") + W.cls(h) + '"' + (h.a || "") + ' aria-label="' + W.esc(x.label) + '">' + W.esc(x.t) + "</button>"; }).join("") + "</div>";
// +/- button of a stepper
W.step = (o, dir, ok) => { const h = W.on(o, "step", dir); return '<button type="button" class="zc-b' + W.cls(h) + '"' + (h.a || "") + (ok ? "" : " disabled") + ' aria-label="' + W.esc(o.label(dir > 0 ? "warmer" : "cooler")) + '">' + W.i(dir > 0 ? "plus" : "minus") + "</button>"; };

// ---- climate: Zigbee thermostat and IR air conditioner ----
// data: { cur, curT, set, setT, run, temps | min/max/step, can (sending possible), modes, mode, fans, fan, swings, swing,
//         pend: { set, mode }, word(group, v), label(key), note, on(role, v) } roles: step, mode, sel:<key>
W.MODE = { off: ["pwr", "var(--zc-dim)"], auto: ["auto", "var(--zc-ac)"], heat_cool: ["auto", "var(--zc-ac)"], cool: ["cool", "#3b9cf0"], heat: ["sun", "#f97316"], emergency_heating: ["sun", "#f97316"], dry: ["leak", "#d6a106"], fan_only: ["fan", "#14a37f"] };
W.temps = (c) => {
  if (c.temps) return c.temps;
  const st = c.step || 1;
  return c.max > c.min ? Array.from({ length: Math.round((c.max - c.min) / st) + 1 }, (x, i) => +(c.min + i * st).toFixed(2)) : [];
};
W.climBtns = (c) => {
  const t = W.temps(c), ok = c.can !== false && typeof c.set === "number";
  return t.length ? [-1, 1].map((x) => W.step(c, x, ok && (x < 0 ? c.set > t[0] : c.set < t[t.length - 1]))) : null;
};
const wT = (v) => (v === undefined || v === null || v === "" ? "—" : v);
W.climModeSel = (c) => { const h = W.on(c, "sel:mode"); return W.sel({ list: c.modes, v: c.mode, word: (x) => c.word("mode", x), label: c.label("mode"), a: h.a, c: h.c }); };
// card: big = current temperature (target when there is no sensor), stepper with the target, mode select
W.climateCard = (c) => {
  const b = W.climBtns(c), hasCur = c.cur !== undefined, big = hasCur ? wT(c.curT ?? c.cur) : wT(c.setT ?? c.set);
  return (b || hasCur ? '<div class="zc-row zc-th"><span class="zc-big">' + W.esc(big) + "<small>°C</small>" + (c.run ? '<i class="zc-heat" title="' + W.esc(c.label("running")) + '"></i>' : "") + "</span>" +
    (b ? '<span class="zc-sp' + (c.pend && c.pend.set ? " zc-pend" : "") + '">' + b[0] + (hasCur ? "<b>" + W.esc(wT(c.setT ?? c.set)) + "°</b>" : "") + b[1] + "</span>" : "") + "</div>" : "") +
    (c.modes.length ? W.row(c.label("mode"), W.climModeSel(c), c.pend && c.pend.mode ? "zc-pend" : "") : "");
};
// panel (detail / dialog): dial with the target, mode buttons, fan and swing rows
W.climatePanel = (c) => {
  const t = W.temps(c), off = c.mode === "off", [ic, col] = W.MODE[off ? "off" : c.mode] || W.MODE.auto, b = W.climBtns(c), lo = t[0], hi = t[t.length - 1];
  const p = t.length && typeof c.set === "number" ? Math.max(0, Math.min(100, hi > lo ? ((c.set - lo) / (hi - lo)) * 100 : 100)) : 0, arc = "M43.4 156.6A80 80 0 1 1 156.6 156.6";
  const row = (key, list, v) => { if (!list || !list.length) return ""; const h = W.on(c, "sel:" + key); return W.row(c.label(key), W.sel({ list, v, word: (x) => c.word(key, x), label: c.label(key), a: h.a, c: h.c })); };
  const mode = (m) => { const h = W.on(c, "mode", m), [mi, mc] = W.MODE[m] || W.MODE.auto; return '<button type="button" class="zc-mode' + (m === c.mode ? " on" : "") + W.cls(h) + '" style="--c:' + mc + '"' + (h.a || "") + ' aria-pressed="' + (m === c.mode) + '">' + W.i(mi) + "<span>" + W.esc(c.word("mode", m)) + "</span></button>"; };
  return '<div class="zc-ac" style="--c:' + col + '"><div class="zc-dial' + (c.pend && c.pend.set ? " zc-pend" : "") + '"><svg viewBox="0 0 200 180" aria-hidden="true"><path pathLength="100" d="' + arc + '"/>' + (t.length ? '<path pathLength="100" class="v" style="stroke-dasharray:' + Math.max(0.1, p).toFixed(1) + ' 200" d="' + arc + '"/>' : "") + "</svg><div>" +
    W.i(ic) + (t.length ? "<b>" + W.esc(wT(c.setT ?? c.set)) + "°</b>" : "") + "<span>" + W.esc(c.word("mode", c.mode || "off")) + (c.run ? '<i class="zc-heat" title="' + W.esc(c.label("running")) + '"></i>' : "") + "</span></div>" + (b ? '<div class="zc-pm">' + b.join("") + "</div>" : "") + "</div>" +
    (c.modes.length ? '<div class="zc-modes' + (c.pend && c.pend.mode ? " zc-pend" : "") + '">' + c.modes.map(mode).join("") + "</div>" : "") +
    ((r) => (r ? '<div class="zd-ctl">' + r + "</div>" : ""))(row("fan", c.fans, c.fan) + row("swing", c.swings, c.swing)) + (c.note ? '<p class="zc-note">' + W.esc(c.note) + "</p>" : "") + "</div>";
};
