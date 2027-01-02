// Infrared page (/ir): virtual devices (remote, air conditioner, fan, lamp), the library of codes, the receiver and the settings.
// Data: /api/ir/* and the SSE events ir_status, ir_event. Look and helpers (uiEsc, uiIcon, uiSetHtml, dev-* classes) are those of zigbee.js.
// The settings are a plain form.saveParams (page 14).
const IR = { live: false, st: {}, presets: [], devs: new Map(), models: [], last: null, learn: null, cat: "", open: null, tab: "use", ed: null };
const irT = (k, o) => i18next.t("p.ir." + k, o);
const irReason = (r) => i18next.t("p.ir.err." + r, { defaultValue: r || i18next.t("c.err") });
const irGet = (path) => $.ajax({ url: "/api/ir/" + path, dataType: "json", cache: false });
const irText = ($e, key) => $e.attr("data-i18n", "p.ir." + key).text(irT(key)); // follows a language change
const irOnPage = () => IR.live && !!document.getElementById("irGrid");
const irEl = (id) => document.getElementById(id);

// Same commands as on MQTT (<topic>/ir/send, <topic>/ir/cmd/<name>). Rejects with the reason of the firmware.
const irCmd = (cmd, body) => uiPost("/api/ir/" + cmd, body);
const irFail = (r) => irMsg(irReason(r), true);
const irMsg = (text, bad) => uiSnack("irSnack", "irDlg", text, bad, 3000);
// The code as the device takes it, without the extra fields of a received code or a preset: {"protocol","address","command"},
// {"protocol","data"} or {"timings","modulation"}, each with "times" if set. A known protocol wins over timings. Returns the reason if invalid.
function irCode(v) {
  if (!v) return "badJson";
  const { protocols = [], dataProtocols = [] } = IR.st; // both empty: firmware built without protocols
  const { protocol, timings: t, modulation = 38000 } = v;
  const times = v.times ? { times: +v.times } : {}; // not set: default of the protocol
  if (v.times && !(Number.isInteger(times.times) && times.times >= 1 && times.times <= 10)) return "badValue";
  if (dataProtocols.includes(protocol)) {
    const data = String(v.data ?? "").replace(/\s/g, "").toUpperCase();
    return /^([0-9A-F]{2}){1,64}$/.test(data) ? { protocol, data, ...times } : "badCode";
  }
  if (protocols.includes(protocol)) {
    const [address, command] = [v.address, v.command].map((n) => (String(n ?? "").trim() ? Number(n) : NaN)); // decimal or 0x..
    return [address, command].every((n) => Number.isInteger(n) && n >= 0 && n <= 0xffffffff) ? { protocol, address, command, ...times } : "badCode";
  }
  if (protocol && !t) return protocols.length + dataProtocols.length ? "badCode" : "noProtocols";
  if (!Array.isArray(t) || !t.length || t.length > 1024 || !t.every((n, i) => Number.isInteger(n) && n * (i % 2 ? -1 : 1) > 0 && Math.abs(n) <= 500000)) return "badTimings";
  return modulation === 0 || (modulation >= 20000 && modulation <= 60000) ? { timings: t, modulation, ...times } : "badValue";
}
// text -> object for irCode(): a JSON object, or a list of timings with or without brackets and commas
function irParse(text) {
  try {
    const v = JSON.parse(text);
    if (v && typeof v === "object") return Array.isArray(v) ? { timings: v } : v;
  } catch (e) {}
  return /^[-+\d\s,[\]]+$/.test(text) ? { timings: text.split(/[\s,[\]]+/).filter(Boolean).map(Number) } : null;
}
const irHex = (v) => "0x" + (+v || 0).toString(16).toUpperCase().padStart(2, "0");
const irProtoText = (c) => c.protocol + (c.data ? " " + c.data : c.command === undefined ? "" : " " + irHex(c.address) + "/" + irHex(c.command));
const irNameOk = (n) => [...n].length <= 32; // characters, not UTF-16 units

// ---- keys and layouts of the remotes ----
Object.assign(UI_ICONS, {
  pwr: '<path d="M12 3v8M6.8 6.5a7.5 7.5 0 1 0 10.4 0"/>', src: '<path d="M14 4h5v16h-5M4 12h10M10 8l4 4-4 4"/>', mute: '<path d="M4 9.5v5h3.5L12 18.5V5.5L7.5 9.5zM16 9.5l5 5M21 9.5l-5 5"/>',
  vol: '<path d="M4 9.5v5h3.5L12 18.5V5.5L7.5 9.5zM15.5 9a4 4 0 0 1 0 6M18 6.5a8 8 0 0 1 0 11"/>', ch: '<rect x="3" y="7" width="18" height="12" rx="2"/><path d="m8 3 4 4 4-4"/>', zoom: '<circle cx="11" cy="11" r="6.5"/><path d="m16 16 4.5 4.5M8.5 11h5M11 8.5v5"/>',
  bass: '<circle cx="12" cy="12" r="8.5"/><circle cx="12" cy="12" r="3"/>', left: '<path d="m14 6-6 6 6 6"/>', right: '<path d="m10 6 6 6-6 6"/>', back: '<path d="M9 5 4 10l5 5M4 10h10a5 5 0 0 1 0 10h-3"/>', home: '<path d="m4 11 8-7 8 7M6 9.5V20h12V9.5"/>', menu: '<path d="M4 7h16M4 12h16M4 17h16"/>',
  info: '<circle cx="12" cy="12" r="8.5"/><path d="M12 11v5M12 8h.01"/>', guide: '<rect x="3" y="5" width="18" height="14" rx="2"/><path d="M3 10h18M9 10v9"/>', play: '<path d="M8 5v14l11-7z"/>', pause: '<path d="M9 5v14M15 5v14"/>', pp: '<path d="M4 6v12l8-6zM16 6v12M20 6v12"/>',
  prev: '<path d="M18 6v12l-9-6zM6 6v12"/>', next: '<path d="M6 6v12l9-6zM18 6v12"/>', rew: '<path d="M12 6v12l-8-6zM20 6v12l-8-6z"/>', ff: '<path d="M4 6v12l8-6zM12 6v12l8-6z"/>', rec: '<circle cx="12" cy="12" r="5" fill="currentColor"/>', minus: '<path d="M6 12h12"/>', plus: '<path d="M12 6v12M6 12h12"/>',
  osc: '<path d="M4 12h16M7 8l-4 4 4 4M17 8l4 4-4 4"/>', timer: '<circle cx="12" cy="13" r="7.5"/><path d="M12 9v4l2.5 2M9 2.5h6"/>', star: '<path d="m12 4 2.5 5.1 5.5.8-4 3.9 1 5.5-5-2.6-5 2.6 1-5.5-4-3.9 5.5-.8z"/>', heart: '<path d="M12 20C5 15.5 3.5 12 3.5 9A4.5 4.5 0 0 1 12 7a4.5 4.5 0 0 1 8.5 2c0 3-1.5 6.5-8.5 11z"/>',
  music: '<circle cx="7" cy="17.5" r="2.5"/><circle cx="17" cy="15.5" r="2.5"/><path d="M9.5 17.5V6l10-2v11.5"/>', tv: '<rect x="3" y="5" width="18" height="12" rx="2"/><path d="M8 21h8"/>', cool: '<path d="M12 3v18M4.2 7.5l15.6 9M19.8 7.5l-15.6 9M9.5 4.5 12 7l2.5-2.5M9.5 19.5 12 17l2.5 2.5"/>',
  fan: '<circle cx="12" cy="12" r="1.8"/><path d="M12 10.2C9 7 10 3 13 3s3.5 4 .7 7.5M13.6 12.9c4.3-1 7.3 1.8 5.8 4.4s-5.7 1-7.3-3.2M10.5 13c-1.3 4.2-5.2 5.5-6.7 2.9s2-5.4 6.5-4.7"/>', auto: '<path d="M20 12a8 8 0 0 1-14.5 4.6M4 12a8 8 0 0 1 14.5-4.6M18.5 3v4.4H14M5.5 21v-4.4H10"/>',
  ct: '<circle cx="12" cy="12" r="8.5"/><path d="M12 3.5v17a8.5 8.5 0 0 1 0-17z" fill="currentColor"/>',
});
const IR_KIND = { remote: "remote", ac: "climate", fan: "fan", lamp: "light" }; // -> icon
// icon of a key; the others show their text
const IR_KI = { power: "pwr", source: "src", mute: "mute", vol_up: "plus", vol_down: "minus", ch_up: "up", ch_down: "down", br: "sun", br_up: "plus", br_down: "minus", ct: "ct", ct_up: "plus", ct_down: "minus", bass_up: "plus", bass_down: "minus", zoom_up: "plus", zoom_down: "minus", up: "up", down: "down", left: "left", right: "right",
  back: "back", home: "home", menu: "menu", info: "info", guide: "guide", play: "play", pause: "pause", play_pause: "pp", stop: "stop", prev: "prev", next: "next", rew: "rew", ff: "ff", rec: "rec", osc: "osc", timer: "timer" };
const IR_ROCK = { vol: "vol", ch: "ch", br: "sun", ct: "ct", bass: "bass", zoom: "zoom" };
const IR_COLOR = { red: "#e53935", green: "#43a047", yellow: "#fdd835", blue: "#1e88e5", white: "#fff", red1: "#f4511e", green1: "#66bb6a", blue1: "#5c6bc0", red2: "#fb8c00", green2: "#26c6da", blue2: "#7e57c2", red3: "#ffb300", green3: "#00acc1", blue3: "#ab47bc", red4: "#ffee58", green4: "#00838f", blue4: "#ec407a" };
const IR_ICONS = ["star", "heart", "tv", "music", "play", "home", "sun", "light", "timer", "fan", "src", "power"]; // choice for own keys
// one text = one row; ^x = rocker x_up / x_down, @ = cursor keys, . = free place
const IR_NUM = ["1 2 3", "4 5 6", "7 8 9"];
const IR_TPL = {
  uni: ["on power off", "^vol ^ch ^br", "mute . source", ...IR_NUM, ". 0 ."],
  tv: ["power . source", "@", "back home menu", "^vol mute ^ch", ...IR_NUM, "info 0 guide", "red green yellow blue"],
  box: ["power . source", "@", "back home menu", "^vol mute ^ch", "rew play_pause ff", "prev stop next", ...IR_NUM, "info 0 guide"],
  audio: ["power . source", "^vol mute ^bass", "prev play_pause next", "rew stop ff"],
  proj: ["on power off", "@", "back menu source", "^vol mute ^zoom"],
  rgb: ["br_up br_down off on", "red green blue white", "red1 green1 blue1 flash", "red2 green2 blue2 strobe", "red3 green3 blue3 fade", "red4 green4 blue4 smooth"],
  own: [],
  free: [], // any keys in the order of keys[]
};
// to free layout: the filled keys in the order of the old layout, own keys after
function irFree(d) {
  const o = irRows(d, true).flatMap(irRowKeys), at = (x) => (o.includes(x.k) ? o.indexOf(x.k) : o.length);
  d.keys = d.keys.filter(irFilled).sort((a, b) => at(a) - at(b));
  d.tpl = "free";
}
const irCap = (s) => s.charAt(0).toUpperCase() + s.slice(1);
const irKeyName = (d, k) => {
  const own = (d.keys || []).find((x) => x.k === k);
  if (own && own.name) return own.name;
  if (d.kind === "ac") return irStateName(k);
  const s = /^s(\d+)$/.exec(k);
  return s && d.kind === "fan" ? irT("speedN", { n: s[1] }) : irT("k." + k, { defaultValue: irCap(k.replace(/_/g, " ")) });
};
const irWord = (g, v) => irT(g + "." + v, { defaultValue: irCap(v.replace(/_/g, " ")) }); // mode, fan, swing
const irStateName = (k) => {
  const [m, t, f, s] = k.split("/");
  return [irWord("mode", m), t && t !== "-" && t + "°", f && f !== "-" && irWord("fan", f), s && s !== "-" && s !== "off" && irWord("swing", s)].filter(Boolean).join(" · ");
};
const irSpeeds = (d) => (d.keys || []).filter((x) => /^s\d+$/.test(x.k) && irFilled(x)).length;
function irRows(d, edit) {
  if (d.kind === "lamp") return ["power on off", "br ^br", "ct ^ct"];
  if (d.kind !== "fan") return IR_TPL[d.tpl] || [];
  const n = Math.min(12, irSpeeds(d) + (edit ? 1 : 0)), rows = ["power off osc"];
  for (let i = 1; i <= n; i += 3) rows.push([0, 1, 2].map((j) => (i + j <= n ? "s" + (i + j) : ".")).join(" "));
  return rows;
}
const irRowKeys = (r) => (r === "@" ? ["up", "left", "ok", "right", "down"] : r.split(" ").flatMap((t) => (t[0] === "^" ? [t.slice(1) + "_up", t.slice(1) + "_down"] : t === "." ? [] : [t])));

// The remote of a device, drawn from its layout: only the keys with a code, or (edit) all keys, those without a code dashed
function irRemote(d, edit) {
  const has = new Map((d.keys || []).map((k) => [k.k, k])), rows = irRows(d, edit), used = new Set(rows.flatMap(irRowKeys)), sel = edit && IR.ed.sel;
  const key = (k, cls = "") => {
    const o = has.get(k), on = o && irFilled(o), ic = (o && o.ic) || IR_KI[k], name = irKeyName(d, k), co = IR_COLOR[k];
    if (!on && !edit) return '<span class="ir-k ' + cls + ' ir-none"></span>';
    return '<button type="button" class="ir-k ' + cls + (co ? " ir-co" : "") + (on ? "" : " ir-no") + (k === sel ? " ir-sel" + (IR.learn ? " ir-live" : "") : "") + (k === "power" ? " ir-pw" : "") + '"' + (co ? ' style="--c:' + co + '"' : "") + (edit ? " data-slot=" : " data-press=") + '"' + uiEsc(k) + '" title="' + uiEsc(name) + '" aria-label="' + uiEsc(name) + '">' +
      (co ? "" : ic ? uiIcon(ic) : "<span>" + uiEsc(name) + "</span>") + (/ir-own/.test(cls) && ic ? "<span>" + uiEsc(name) + "</span>" : "") + "</button>";
  };
  const show = (k) => edit || (has.has(k) && irFilled(has.get(k)));
  const rock = (r) => (show(r + "_up") || show(r + "_down") ? '<div class="ir-rock">' + key(r + "_up") + '<span title="' + uiEsc(irT("k." + r)) + '">' + uiIcon(IR_ROCK[r]) + "</span>" + key(r + "_down") + "</div>" : "<span></span>");
  const h = rows.filter((r) => irRowKeys(r).some(show)).map((r) => {
    if (r === "@") return '<div class="ir-pad">' + ["up", "left", "ok", "right", "down"].map((k) => key(k, "ir-p-" + k)).join("") + "</div>";
    const t = r.split(" ");
    return '<div class="ir-r" style="--n:' + t.length + '">' + t.map((x) => (x === "." ? "<span></span>" : x[0] === "^" ? rock(x.slice(1)) : key(x))).join("") + "</div>";
  }).join("");
  const own = [...has.keys()].filter((k) => !used.has(k)).map((k) => key(k, "ir-own")).join("") + (edit && has.size < 64 ? '<button type="button" class="ir-k ir-own ir-no" data-add="1">' + uiIcon("plus") + "<span>" + irT("ed.addKey") + "</span></button>" : "");
  return '<div class="ir-rc">' + h + (own ? '<div class="ir-x">' + own + "</div>" : "") + "</div>";
}

// ---- air conditioner and fan: what they can do, and their controls (card and dialog) ----
function irCaps(d) {
  if (d.model) return (IR.models.find((m) => m.model === d.model) || {}).caps;
  const st = d.state || {}, mode = st.mode === "off" || !st.mode ? st.last : st.mode, k = (d.keys || []).map((x) => x.k.split("/")), here = k.filter((x) => x[0] === mode);
  const set = (l, i) => [...new Set(l.map((x) => x[i]).filter((x) => x && x !== "-"))];
  return { modes: set(k, 0), temps: set(here, 1).map(Number).sort((a, b) => a - b), fans: set(here, 2), swings: set(here, 3) }; // of the current mode: only these have a code
}
const irTemps = (c) => devTemps({ temps: c.temps, min: c.tmin, max: c.tmax, step: c.step });
// IR air conditioner -> data of the shared climate widget (no sensor: the card shows the target)
function irClim(d, c) {
  const s = d.state || {}, at = { step: (x) => ({ a: ' data-temp="' + x + '"' }), mode: (m) => ({ a: ' data-mode="' + uiEsc(m) + '"' }) };
  return { set: s.temp, temps: irTemps(c), can: !!IR.st.tx, modes: c.modes, mode: s.mode, fans: c.fans, fan: s.fan, swings: c.swings, swing: s.swing, word: irWord, label: (k) => irT("ac." + k),
    note: irT(d.model ? "ac.assumed" : "ac.learned"), on: (r, v) => (r.startsWith("sel:") ? { a: ' data-set="' + r.slice(4) + '"' } : at[r] ? at[r](v) : {}) };
}
function irAcCard(d) {
  const c = irCaps(d);
  return c ? devClimateCard({ ...irClim(d, c), note: "" }) : '<div class="dev-note bad">' + irReason("noModel") + "</div>";
}
function irAcPanel(d) {
  const c = irCaps(d);
  return c ? devClimatePanel(irClim(d, c)) : '<div class="dev-note bad">' + irReason("noModel") + "</div>";
}
// fan and lamp: on/off state, levels 1..N; a lamp level (br, ct) has as many steps as its field says
const irOnOff = (d) => d.kind === "fan" || d.kind === "lamp";
const irLevel = (d, f, n, label) => '<div class="dev-row">' + uiIcon(f === "speed" ? "fan" : IR_ROCK[f], "dim") + devSeg({ items: Array.from({ length: n }, (x, i) => ({ v: i + 1, t: i + 1, label: label(i + 1), on: (d.state || {}).on && d.state[f] === i + 1 })), on: (r, v) => ({ a: ' data-lv="' + f + '" data-v="' + v + '"' }) }) + "</div>";
function irFanRows(d) {
  if (d.kind === "lamp") return ["br", "ct"].filter((f) => d[f] > 1).map((f) => irLevel(d, f, d[f], (n) => irT("k." + f) + " " + n)).join("");
  const s = d.state || {}, n = irSpeeds(d), k = (d.keys || []).map((x) => x.k);
  return (n > 1 ? irLevel(d, "speed", n, (i) => irT("speedN", { n: i })) : "") +
    (k.includes("osc") ? '<div class="dev-row">' + uiIcon("osc", "dim") + '<span class="dev-l">' + irT("fanc.osc") + "</span>" + devSwitch({ on: s.osc, label: irT("fanc.osc"), a: ' data-set="osc"' }) + "</div>" : "");
}
const IR_OWNX = { fan: /^(s\d+|power|off|osc)$/, lamp: /^(power|on|off|(br|ct)(_up|_down)?)$/ }; // keys drawn as controls
const irFanOwn = (d) => ({ ...d, kind: "remote", tpl: "own", keys: (d.keys || []).filter((x) => !IR_OWNX[d.kind].test(x.k)) });

// commands: shown at once, the answer has the state that was taken
function irSet(d, patch) {
  d.state = { ...d.state, ...patch };
  irPaint(d);
  return irCmd("set", { dev: d.id, ...patch, ...(IR.sync && { sync: true }) }).then((r) => irTake(r), (r) => {
    irFail(r);
    irGet("device?id=" + d.id).done((x) => irTake({ dev: d.id, state: x.state }));
  });
}
function irTake(e) {
  const d = IR.devs.get(e.dev);
  if (!d || !e.state || d.tempT) return;
  d.state = e.state;
  irPaint(d);
}
function irStep(d, dir) {
  const t = irTemps(irCaps(d)), cur = d.state.temp, v = dir > 0 ? t.find((x) => x > cur) : t.filter((x) => x < cur).pop();
  if (v === undefined) return;
  d.state.temp = v;
  clearTimeout(d.tempT);
  d.tempT = setTimeout(() => ((d.tempT = 0), irSet(d, { temp: v })), 700); // several taps = one command
  irPaint(d);
}
const irPress = (d, k) => irCmd("press", { dev: d.id, k }).then((r) => irTake(r), irFail);
const irDevOf = (el) => IR.devs.get(+(el.closest("[data-id]") || { dataset: {} }).dataset.id);
// buttons of a card or of the dialog; true = handled
function irClick(e) {
  const t = e.target.closest("button"), d = t && irDevOf(t);
  if (!d) return false;
  const x = t.dataset;
  if (x.press) {
    irPress(d, x.press);
    t.classList.remove("ir-hit");
    void t.offsetWidth; // starts the animation again
    t.classList.add("ir-hit");
  } else if (x.temp) irStep(d, +x.temp);
  else if (x.mode) irSet(d, { mode: x.mode });
  else if (x.lv) irSet(d, { on: true, [x.lv]: +x.v });
  else return false;
  return true;
}
function irChange(e) {
  const t = e.target, k = t.dataset.set, d = k && irDevOf(t);
  if (t.dataset.sync) return void (IR.sync = t.checked);
  if (d) irSet(d, { [k]: t.type === "checkbox" ? t.checked : t.value });
}

// ---- cards ----
const irDevSub = (d) => irT("kind." + d.kind) + (d.kind === "remote" ? " · " + irT("keys", { n: (d.keys || []).filter(irFilled).length }) : d.kind === "ac" ? " · " + (d.model || irT("ac.lrn")) : irSpeeds(d) ? " · " + irT("speeds", { n: irSpeeds(d) }) : "");
function irCard(d) {
  const s = d.state || {}, on = irOnOff(d) ? s.on : d.kind === "ac" && s.mode && s.mode !== "off";
  let b = "";
  if (d.kind === "ac") b = irAcCard(d);
  else if (irOnOff(d)) b = irFanRows(d);
  else {
    const k = (d.keys || []).map((x) => x.k), q = ["power", "on", "off", "vol_down", "vol_up", "mute", "play_pause", "ch_down", "ch_up", ...k].filter((x, i, a) => k.includes(x) && a.indexOf(x) === i).slice(0, 4);
    b = q.length ? '<div class="dev-row dev-bs">' + q.map((x) => {
      const o = d.keys.find((y) => y.k === x), n = irKeyName(d, x), r = /^(vol|ch)_/.test(x);
      return '<button type="button" class="dev-b ir-q" data-press="' + uiEsc(x) + '" title="' + uiEsc(n) + '" aria-label="' + uiEsc(n) + '">' + (o.ic || IR_KI[x] ? (r ? uiIcon(IR_ROCK[x.split("_")[0]], "dim") : "") + uiIcon(o.ic || IR_KI[x]) : "<span>" + uiEsc(n) + "</span>") + "</button>";
    }).join("") + "</div>" : '<div class="dev-note">' + irT("noKeys") + "</div>";
  }
  return '<div class="dev' + (on ? " on" : "") + '" data-id="' + d.id + '"><div class="dev-h"><span class="dev-pic">' + uiIcon(IR_KIND[d.kind]) + '</span><div class="dev-n"><button type="button" class="dev-name">' + uiEsc(d.name) + '</button><div class="dev-sub">' + uiEsc(irDevSub(d)) + "</div></div>" +
    (irOnOff(d) ? '<span class="form-check form-switch dev-sw"><input class="form-check-input" type="checkbox" role="switch" data-set="on" aria-label="' + uiEsc(d.name) + '"' + (s.on ? " checked" : "") + "></span>" : "") + '</div><div class="dev-body">' + b + "</div></div>";
}
function irRender() {
  if (!irOnPage()) return;
  const all = [...IR.devs.values()], n = (k) => all.filter((d) => d.kind === k).length, kinds = Object.keys(IR_KIND).filter(n);
  if (IR.cat && !n(IR.cat)) IR.cat = "";
  $("#irChips").prop("hidden", kinds.length < 2);
  uiSetHtml(irEl("irChips"), ["", ...kinds].map((k) => devChip(k, irT("cat." + (k || "all")), k ? n(k) : all.length, k === IR.cat)).join(""));
  uiSetHtml(irEl("irGrid"), all.filter((d) => !IR.cat || d.kind === IR.cat).sort((a, b) => a.name.localeCompare(b.name, undefined, { numeric: true })).map((d) => '<div class="dev-w">' + irCard(d) + "</div>").join(""));
  $("#irEmpty").prop("hidden", !IR.ready || all.length > 0);
  $("#irSummary").text(irT("sum", { d: all.length, c: IR.presets.length }));
}
function irPaint(d) {
  irRender();
  if (IR.open === d.id && IR.tab === "use") irDlgUse(d);
}

// ---- load ----
async function irLoad() {
  try {
    const [list, presets] = await Promise.all([irGet("devices"), irGet("presets")]);
    const full = new Map();
    for (const d of list) full.set(d.id, { ...d, ...(await irGet("device?id=" + d.id).catch(() => ({ keys: [] }))) }); // one after the other: each is a file
    if (!irOnPage()) return;
    IR.devs = full;
    IR.presets = Array.isArray(presets) ? presets : [];
    IR.ready = true;
  } catch (e) {
    return;
  }
  irRender();
  irLibrary();
  if (IR.open && !IR.ed) IR.devs.has(IR.open) ? irDlgDraw() : irClose(true);
}
// after a change: the answer and the SSE event come both, load once
function irReload() {
  clearTimeout(IR.loadT);
  IR.loadT = setTimeout(() => irOnPage() && irLoad(), 150);
}

function irInit() {
  if (!i18nLoaded) { // first page after a reload: the texts are not there yet
    const later = () => { i18next.off("loaded", later); if (irEl("irGrid")) irInit(); };
    return i18next.on("loaded", later);
  }
  Object.assign(IR, { live: true, ready: false, last: null, open: null, ed: null, cat: "", devs: new Map() });
  $("#irTabs").on("click", "[data-tab]", (e) => uiTab("#irTabs", e.currentTarget.dataset.tab));
  $("#irChips").on("click", "[data-cat]", (e) => ((IR.cat = e.currentTarget.dataset.cat), irRender()));
  $("#irAdd, #irEmptyAdd").on("click", () => irNewDev());
  $("#irGrid").on("click", (e) => {
    if (irClick(e) || e.target.closest("input,select,label,.dev-row")) return;
    const d = irDevOf(e.target);
    if (d) irOpen(d);
  }).on("change", irChange);
  $("#irDlg").on("click", irDlgClick).on("change", irChange).on("cancel", (e) => (e.preventDefault(), irClose())).on("close", () => irClose(true));
  $("#irLearnBtn").on("click", () => (IR.learn ? irLearnStop() : irLearn((t, bad) => $("#irLearnMsg").text(t).toggleClass("bad", !!bad), irShowLast)));
  $("#irCopy").on("click", function () { irCopy(JSON.stringify(irCode(IR.last)), $(this)); });
  $("#irAgain").on("click", () => irCmd("send", irCode(IR.last)).catch(irFail));
  $("#irAsPreset").on("click", () => irEditor({ code: { ...IR.last, name: "" } }));
  $("#irAsDev").on("click", () => irNewDev(IR.last));
  $("#irNew").on("click", () => irEditor({}));
  $("#irImport").on("change", function () { irImport(this); });
  irGet("status").done(irOnStatus).fail((x) => $("#irOff").prop("hidden", ![200, 404].includes(x.status))) // the protocol names come first
    .always(() => irGet("ac_models").done((m) => (IR.models = Array.isArray(m) ? m : [])).always(() => (irLoad(), IR.st.last && irLoadLast()))); // nothing received yet: the request would count as an error
}
function irStop() {
  if (!IR.live) return;
  irLearnStop();
  irClose(true);
  IR.live = false;
}

// ---- status and events ----
function irSse(es) {
  [["ir_status", irOnStatus], ["ir_event", irOnEvent]].forEach(([ev, fn]) =>
    es.addEventListener(ev, (e) => {
      try {
        fn(JSON.parse(e.data));
      } catch (err) {
        console.warn("ir:", ev, err);
      }
    })
  );
}
function irOnStatus(s) {
  updateValues.ir = s; // icon in the status bar (functions.js)
  if (typeof dashIr === "function") dashIr(s); // dashboard: LED / receiver activity
  sbRender(updateValues);
  if (!irOnPage()) return;
  const old = IR.st;
  IR.st = s = { protocols: old.protocols, dataProtocols: old.dataProtocols, ...s }; // only the GET answer has the lists
  $("#irNoPin").prop("hidden", !!(s.tx || s.rx));
  irText($("#irState"), "s." + s.state).attr("class", "badge text-bg-" + ({ learning: "primary", sending: "primary", error: "danger" }[s.state] || "secondary"));
  const tile = (i, t, k, bad) => devTile({ i, t, label: irT(k), bad });
  uiSetHtml(irEl("irTiles"), tile("remote", irT(s.tx ? "yes" : "no"), "st.tx", !s.tx) + tile("sensor", irT(!s.rx ? "no" : s.listen ? "listen" : "rxoff"), "st.rx", !s.rx) + tile("osc", [s.sent, s.received, s.errors].join(" / "), "st.cnt") +
    tile("guide", s.storage ? fbSize(s.bytes) + " / " + fbSize(s.maxBytes) : irReason("noStorage"), "st.pr", !s.storage || s.maxBytes - s.bytes < 8192) + (s.err ? tile("info", irReason(s.err), "st.err", true) : ""));
  $("#irLearnBtn").prop("disabled", !s.rx);
  $("#irAgain").prop("disabled", !IR.last || !s.tx);
  if (old.received !== undefined && old.received !== s.received) irLoadLast();
  if (old.count !== undefined && old.count !== s.count) irReload();
  if (old.tx !== s.tx) irRender();
}
function irOnEvent(e) {
  if (!irOnPage()) return;
  if (e.event === "state") irTake(e);
  else if (["saved", "renamed", "deleted", "dev_saved", "dev_deleted"].includes(e.event)) irReload();
  else if (IR.learn && e.event === "learned") IR.learn.end(null, true);
  else if (IR.learn && e.event === "learnStopped") IR.learn.end();
  else if (IR.learn && e.event === "error" && e.cmd === "learn") IR.learn.end(e.reason);
}
function irLoadLast() {
  return irGet("preset?last=1").done((c) => irOnPage() && irShowLast(c));
}
function irShowLast(c) {
  if (!c || !c.timings) return;
  IR.last = c;
  $("#irLast").removeAttr("data-i18n").text(JSON.stringify(irCode(c)));
  const info = [c.protocol && irProtoText(c) + (c.repeat ? " (" + irT("st.rep") + ")" : ""), c.name].filter(Boolean).join(" → ");
  $("#irDec").text(info).prop("hidden", !info);
  $(".ir-last").prop("disabled", false);
  $("#irAgain").prop("disabled", !IR.st.tx);
}

// Wait up to 30 s for a key of the remote: say(text, bad) shows the progress, done(code) gets the received code
async function irLearn(say, done) {
  await irLearnStop();
  let left = 30;
  const tick = () => (left-- > 0 ? say(irT("ed.capw", { s: left + 1 })) : l.end("timeout"));
  const l = (IR.learn = {
    timer: 0,
    end(reason, got) {
      if (IR.learn !== l) return;
      IR.learn = null;
      clearInterval(l.timer);
      irLive(false);
      say(got ? irT("s.learned") : reason ? irReason(reason) : "", !!reason);
      if (got) irGet("preset?last=1").done((c) => irOnPage() && done(c));
    },
  });
  irLive(true);
  tick();
  l.timer = setInterval(tick, 1000);
  irCmd("learn", {}).catch((r) => l.end(r));
}
function irLearnStop() {
  if (!IR.learn) return Promise.resolve();
  IR.learn.end();
  return irCmd("learn", false).catch(() => {});
}
function irLive(on) {
  $(".ir-learn").each((i, b) => void $(b).toggleClass("ir-live", on).text(irT(on ? "stop" : "ed.cap")));
  $(".ir-sel").toggleClass("ir-live", on);
}

// ---- library ----
const irUsers = (id) => [...IR.devs.values()].filter((d) => (d.keys || []).some((k) => k.preset === id));
function irLibrary() {
  if (!irOnPage()) return;
  const $t = $("#irPresets").empty();
  if (!IR.presets.length) $("<tr>").append(irText($("<td>", { colspan: 4, class: "dev-dim" }), "pr.none")).appendTo($t);
  IR.presets.forEach((p) => {
    const btn = (cls, key, click) => irText($("<button>", { type: "button", class: "btn btn-sm ms-1 btn-outline-" + cls, click }), "pr." + key);
    const used = irUsers(p.id).map((d) => d.name).join(", ");
    $("<tr>").append(
      $("<td>", { text: p.name, class: "text-break" }),
      $("<td>", { class: "text-break", text: p.protocol ? irProtoText(p) : [irT("pr.raw", { n: p.n || 0 }), p.modulation && p.modulation / 1000 + " kHz"].filter(Boolean).join(" · ") }),
      $("<td>", { class: "text-break dev-dim", text: used || "—" }),
      $("<td>", { class: "text-end" }).append(
        btn("primary", "send", () => irCmd("run", { id: p.id }).catch(irFail)).prop("disabled", !IR.st.tx),
        btn("secondary", "edit", () => irGet("preset?id=" + p.id).done((c) => irEditor({ id: p.id, code: c })).fail((x) => irFail(x.responseJSON && x.responseJSON.reason))),
        btn("danger", "del", () => confirm(irT(used ? "pr.delu" : "pr.delq", { n: p.name, d: used, interpolation: { escapeValue: false } })) && irCmd("delete", { id: p.id }).then(irReload, irFail))
      )
    ).appendTo($t);
  });
}

function irCopy(txt, $b) {
  const done = () => $b.text(i18next.t("c.ok")) && setTimeout(() => $b.text(irT("copy")), 1500);
  if (navigator.clipboard) return navigator.clipboard.writeText(txt).then(done, console.error);
  const $a = $("<textarea>").val(txt).insertAfter($b).trigger("select"); // plain http: no clipboard API; inside the modal because of its focus trap
  if (document.execCommand("copy")) done();
  $a.remove();
}

// ---- the code form: one list for the kind of code (raw, protocols, codes of the library), its fields, and "Code" with the same as JSON.
// o: {v: code or {preset: id}, lib: offer the library, change(), done(code): after learning}; returns {get, set, learn}
function irCodeForm($b, o) {
  const $f = $("<div>", { class: "ir-form" }).appendTo($b);
  const field = (key, $in, half, kind) => {
    const id = "irEd" + key;
    $("<div>", { class: half ? "ir-half" : "", "data-kind": kind }).append($("<label>", { for: id, class: "form-label mb-1", text: irT("ed." + key) }), $in.attr("id", id).addClass($in.is("select") ? "form-select" : "form-control")).appendTo($f);
    return $in;
  };
  const text = (x) => $("<input>", { type: "text", autocomplete: "off", spellcheck: false, ...x });
  const number = (min, max) => $("<input>", { type: "number", min, max });
  const area = (rows) => $("<textarea>", { rows, class: "font-monospace small", spellcheck: false });
  const { protocols = [], dataProtocols = [] } = IR.st;
  const lib = o.lib ? IR.presets : [];
  const $prot = field("prot", $("<select>").append($("<option>", { value: "", text: irT("ed.raw") }), [...protocols, ...dataProtocols].map((v) => $("<option>", { value: v, text: v }))));
  // saved codes: a list of their own, in the row of the buttons (Learn | saved code | Send)
  const $lib = lib.length ? $("<select>", { id: "irEdsavedCode", class: "form-select form-select-sm ir-lib", "aria-label": irT("ed.savedCode"), title: irT("ed.savedCode") }).append($("<option>", { value: "", text: irT("ed.savedCode") + ": -" }), lib.map((p) => $("<option>", { value: String(p.id), text: p.name }))) : $();
  const $tim = field("tim", area(3).attr("placeholder", "9000,-4500,562,-562,562"), false, "raw");
  const $addr = field("addr", text({ placeholder: "0x04" }), true, "addr");
  const $cmd = field("cmd", text({ placeholder: "0x08" }), true, "addr");
  const $data = field("data", text({ class: "font-monospace" }), false, "data");
  const $hz = field("hz", number(0, 60000), true, "raw").val(38000);
  const $times = field("times", number(1, 10), true, "raw addr data");
  const $code = field("code", area(3));
  $("<button>", { type: "button", class: "btn btn-sm btn-outline-secondary py-0 ms-2", text: irT("copy"), click() { $code.val() && irCopy($code.val(), $(this)); } }).insertBefore($code);
  const $msg = $("<div>", { class: "ir-msg", role: "status" });
  const say = (t, bad) => $msg.text(t).toggleClass("bad", !!bad);

  let code; // {..} = valid, {preset} = from the library, a string = why it is not valid
  const show = () => {
    const v = $prot.val() || "", kind = code && code.preset ? "lib" : !v ? "raw" : dataProtocols.includes(v) ? "data" : "addr";
    $f.children("[data-kind]").each((i, e) => void $(e).toggleClass("d-none", !e.dataset.kind.split(" ").includes(kind)));
  };
  const print = () => $code.val(typeof code === "string" ? "" : JSON.stringify(code));
  const changed = () => o.change && o.change(code);
  const fromPreset = (id, tell = true) => {
    code = { preset: id };
    const kind = (c) => $prot.val(c && c.protocol && $prot.find("option").is((i, e) => e.value === c.protocol) ? c.protocol : ""); // the type of the saved code, not "raw"
    kind(IR.presets.find((p) => p.id === id));
    $lib.val(String(id));
    show();
    $code.val("");
    irGet("preset?id=" + id).done((c) => code.preset === id && (kind(c), $code.val(JSON.stringify(irCode(c))))).fail(() => say(irReason("notFound"), true));
    if (tell) changed();
  };
  const fromFields = () => {
    const p = $prot.val();
    say("");
    $lib.val("");
    const v = { protocol: p, address: $addr.val(), command: $cmd.val(), data: $data.val(), modulation: +$hz.val(), times: $times.val() };
    code = irCode(p ? v : { ...v, ...irParse($tim.val()) });
    show();
    print();
    changed();
  };
  const fromCode = (v) => {
    code = irCode(v);
    if (typeof code === "string") return say($code.val().trim() ? irReason(code) : "", true);
    $prot.val(code.protocol || "");
    $lib.val("");
    $tim.val((v.timings || []).join(",")); // a received code has both: choose raw to keep the timings
    $hz.val(code.modulation ?? v.modulation ?? 38000);
    $addr.val(code.data || !code.protocol ? "" : irHex(code.address));
    $cmd.val(code.data || !code.protocol ? "" : irHex(code.command));
    $data.val(code.data || "");
    $times.val(code.times || "");
    show();
    say("");
  };
  const set = (v) => {
    if (v && v.preset && !v.timings && !v.protocol) return fromPreset(v.preset, false);
    fromCode(v);
    print();
  };
  $prot.add($tim).add($addr).add($cmd).add($data).add($hz).add($times).on("input", fromFields);
  $lib.on("change", () => ($lib.val() ? fromPreset(+$lib.val()) : fromFields()));
  $code.on("input", () => (fromCode(irParse($code.val())), changed())).on("change", () => typeof code === "string" || code.preset || print());
  code = irCode({}); // empty
  show();
  if (o.v) set(o.v);

  const learn = () => (IR.learn ? irLearnStop() : irLearn(say, (c) => {
    set({ ...c, preset: undefined });
    changed();
    say(irT("s.learned") + (c.protocol ? ": " + irProtoText(c) : ""));
    if (o.done) o.done(c);
  }));
  $("<div>", { class: "d-flex flex-wrap gap-2 align-items-center" }).append($("<div>", { class: "d-flex gap-2 align-items-center ir-btns" }).append(
    $("<button>", { type: "button", class: "btn btn-sm btn-outline-primary ir-learn", text: irT("ed.cap"), click: learn }).prop("disabled", !IR.st.rx),
    $lib,
    $("<button>", { type: "button", class: "btn btn-sm btn-outline-secondary", text: irT("pr.send"), click() {
      if (typeof code === "string") return say(irReason(code), true);
      irCmd(code.preset ? "run" : "send", code.preset ? { id: code.preset } : code).then(() => say(irT("ed.sent")), (r) => say(irReason(r), true));
    } }).prop("disabled", !IR.st.tx)), $msg).prependTo($f);
  return { get: () => code, set, learn, say };
}

// ---- editor of the library, in the dialog of the devices: {id, code}; without id = a new code ----
function irEditor(p) {
  Object.assign(IR, { open: null, tab: "edit", ed: { title: irT(p.id ? "ed.edit" : "ed.new"), sub: (p.code || {}).name, dirty: !p.id && !!p.code } });
  irDlgShow();
  const $b = $("#irDlgBody"), touch = () => (IR.ed.dirty = true);
  const $name = irField($b, "irEdname", irT("pr.name"), $("<input>", { type: "text", class: "form-control", maxlength: 64, autocomplete: "off", value: (p.code || {}).name || "" }).on("input", touch)).find("input");
  const f = irCodeForm($b, { v: p.code && { ...p.code, preset: undefined }, change: touch });
  irFoot(false, () => {
    const code = f.get(), name = $name.val().trim();
    if (typeof code === "string") return f.say(irReason(code), true);
    if (!irNameOk(name)) return f.say(irReason("badName"), true);
    irLearnStop();
    irCmd("save", { ...code, ...(name && { name }), ...(p.id && { id: p.id }) }).then(() => (irClose(true), irReload()), (r) => f.say(irReason(r), true)); // no name: the firmware takes "IR <id>", or keeps the old one
  });
}
const irField = ($b, id, label, $in) => $("<div>", { class: "ir-f" }).append($("<label>", { for: id, text: label }), $in.attr("id", id)).appendTo($b);
const irFoot = (del, save) => $("#irDlgFoot").empty().prop("hidden", false).append(
  del ? $("<button>", { type: "button", class: "btn btn-outline-danger", text: irT("pr.del"), click: del }) : "",
  $("<button>", { type: "button", class: "btn btn-outline-secondary ms-auto", text: i18next.t("c.cancel"), click: () => irClose() }),
  $("<button>", { type: "button", class: "btn btn-primary", id: "irDevSave", text: i18next.t("c.save"), click: save }));

// ---- device dialog: "Control" and "Settings" of a device, or a new one ----
function irOpen(d) {
  IR.open = d.id;
  IR.tab = "use";
  irDlgShow();
}
function irDlgShow() {
  const dl = irEl("irDlg");
  if (!dl.open) dl.showModal();
  document.body.style.overflow = "hidden";
  irDlgDraw();
}
function irClose(force) {
  const dl = irEl("irDlg");
  if (!force && !irLeave()) return;
  if (dl && dl.open) irLearnStop();
  IR.open = IR.ed = null;
  IR.sync = false;
  document.body.style.overflow = "";
  if (dl && dl.open) dl.close();
}
const irLeave = () => !(IR.ed && IR.ed.dirty) || confirm(irT("ed.leave"));
function irDlgHead() {
  const d = IR.ed ? IR.ed.dev : IR.devs.get(IR.open);
  const tab = (t) => devTab(t, irT("tab." + t), IR.tab === t);
  uiSetHtml(irEl("irDlgHead"), '<div class="devd-h"><span class="dev-pic">' + uiIcon(d ? IR_KIND[d.kind] : IR.ed ? "remote" : "sensor") + '</span><div class="dev-n"><h5>' + uiEsc((d && d.name) || (IR.ed && IR.ed.title) || irT("new.t")) + '</h5><div class="dev-sub">' + uiEsc(d ? irDevSub(d) : IR.ed ? IR.ed.sub : irT("new.sub")) + '</div></div><button type="button" class="dev-b devd-x" data-x="1" aria-label="' + i18next.t("c.cl") + '">' + uiIcon("x") + "</button></div>" +
    (IR.open ? '<div class="devd-tabs" role="tablist">' + tab("use") + tab("edit") + "</div>" : ""));
}
function irDlgDraw() {
  const d = IR.devs.get(IR.open), $b = $("#irDlgBody");
  irEl("irDlgBody")._h = null;
  irEl("irDlg").dataset.id = IR.open || "";
  $("#irDlgFoot").prop("hidden", true);
  irDlgHead();
  $b.empty();
  if (IR.ed) IR.ed.dev && irEdDraw();
  else if (!IR.open) irScanDraw($b);
  else irDlgUse(d);
}
function irDlgUse(d) {
  irDlgHead();
  uiSetHtml(irEl("irDlgBody"), d.kind === "ac" ? irAcPanel(d) : irOnOff(d) ? '<div class="devd-ctl">' + '<div class="dev-row"><span class="dev-l">' + irT("fanc.on") + '</span><span class="form-check form-switch dev-sw"><input class="form-check-input" type="checkbox" role="switch" data-set="on" aria-label="' + irT("fanc.on") + '"' + ((d.state || {}).on ? " checked" : "") + "></span></div>" + irFanRows(d) + '<div class="dev-row"><span class="dev-l">' + irT("sync") + "</span>" + devSwitch({ on: IR.sync, label: irT("sync"), a: ' data-sync="1"' }) + "</div></div>" + (irFanOwn(d).keys.length ? irRemote(irFanOwn(d)) : "") + '<p class="dev-note">' + irT("ac.assumed") + "</p>"
    : (d.keys || []).length ? irRemote(d) : '<p class="dev-note">' + irT("noKeys") + "</p>");
}
function irDlgClick(e) {
  const t = e.target.closest("button");
  if (!t || IR.tab === "use" && irClick(e)) return;
  const x = t.dataset;
  if (x.x) irClose();
  else if (x.dtab && x.dtab !== IR.tab) {
    if (IR.ed && !irLeave()) return;
    irLearnStop();
    IR.tab = x.dtab;
    IR.ed = IR.tab === "edit" ? irDraft(IR.devs.get(IR.open)) : null;
    irDlgDraw();
  } else if (x.kind) IR.ed ? irKind(x.kind) : irStart(x.kind);
  else if (x.slot) irSlot(x.slot);
  else if (x.add) irAddKey();
  else if (t.id === "irWalk") irWalk();
}

// ---- new device: starts with a key of the real remote ----
function irNewDev(code) {
  Object.assign(IR, { open: 0, tab: "edit", ed: null });
  if (code) return irScanned(code);
  irDlgShow();
}
const irKinds = (on) => '<div class="ir-kinds">' + Object.keys(IR_KIND).map((k) => '<button type="button" class="dev-mode' + (k === on ? " on" : "") + '" data-kind="' + k + '" aria-pressed="' + (k === on) + '">' + uiIcon(IR_KIND[k]) + "<span>" + irT("kind." + k) + "</span></button>").join("") + "</div>";
function irScanDraw($b) {
  const $msg = $("<p>", { class: "ir-msg", role: "status" });
  const start = () => (IR.learn ? irLearnStop() : irLearn((t, bad) => $msg.text(t).toggleClass("bad", !!bad), (c) => IR.open === 0 && !IR.ed && irScanned(c)));
  if (IR.st.rx) {
    $("<div>", { class: "ir-scan" }).append(uiIcon("remote"), $("<h6>", { text: irT("new.scan") }), $("<p>", { class: "dev-note", text: irT("new.scanH") }), $msg, $("<button>", { type: "button", class: "btn btn-sm btn-outline-primary ir-learn", text: irT("ed.cap"), click: start })).appendTo($b);
    start();
  }
  $("<div>", { class: "ir-or", text: irT(IR.st.rx ? "new.or" : "new.noRx") }).appendTo($b);
  $b.append(irKinds());
}
// what was received decides: known air conditioner -> its model; other long code -> air conditioner, each state learned; else a remote
async function irScanned(c) {
  let models = [];
  if (c.protocol) await irCmd("ac_identify", irCode(c)).then((r) => (models = r.models || []), () => {});
  irStart(models.length || c.data || (!c.protocol && c.timings.length >= 100) ? "ac" : "remote", c, models);
}
function irStart(kind, scan, found = []) {
  irLearnStop();
  IR.ed = { isNew: true, scan, found, sel: null };
  irKind(kind);
}
// the device of the draft for a kind; the scanned code goes to its first place
function irKind(kind) {
  const ed = IR.ed, c = ed.scan && irCode(ed.scan), old = ed.dev || {}, was = old.name && old.name !== irT("kind." + old.kind) ? old.name : "";
  const d = (ed.dev = { kind, name: was || irT("kind." + kind), keys: [] });
  ed.sel = null;
  if (kind === "remote") d.tpl = "uni";
  if (kind === "ac" && ed.found.length) Object.assign(d, { model: ed.found[0].model, base: c, keys: [] });
  else if (kind === "ac") {
    if (c) d.keys.push({ k: "cool/24/auto/-", v: c });
    ed.sel = c ? "cool/24/auto/-" : "off";
  } else {
    if (c) d.keys.push({ k: "power", v: c });
    ed.sel = "power";
  }
  ed.dirty = !!c;
  irDlgShow();
}
// copy of a saved device to edit; v = {preset} or a code
const irDraft = (d) => ({ found: [], sel: null, dev: { ...d, keys: (d.keys || []).map(({ code, preset, ...k }) => ({ ...k, v: preset ? { preset } : code })) } });
const irFilled = (k) => !("v" in k) || (!!k.v && typeof k.v === "object");

// ---- editor of a device ----
const irKeyOf = (k) => IR.ed.dev.keys.find((x) => x.k === k);
function irTouch() {
  IR.ed.dirty = true;
}
function irEdDraw() {
  const ed = IR.ed, d = ed.dev, $b = $("#irDlgBody").empty();
  const row = (id, label, $in) => irField($b, id, label, $in);
  if (ed.isNew) $b.append(irKinds(d.kind));
  if (ed.isNew && ed.scan) $("<p>", { class: "dev-note", text: irT(d.model ? "new.model" : ed.scan.protocol ? "new.proto" : "new.raw", { p: ed.scan.protocol, m: d.model, interpolation: { escapeValue: false } }) }).appendTo($b);
  row("irDevName", irT("pr.name"), $("<input>", { type: "text", class: "form-control", maxlength: 64, autocomplete: "off", value: d.name }).on("input", function () { d.name = this.value; irTouch(); irDlgHead(); }));
  if (d.kind === "remote") row("irDevTpl", irT("ed.tpl"), $("<select>", { class: "form-select" }).append(Object.keys(IR_TPL).map((t) => $("<option>", { value: t, text: irT("tpl." + t), selected: t === (d.tpl || "own") }))).on("change", function () { this.value === "free" ? irFree(d) : (d.tpl = this.value); irTouch(); irSlots(); irKeyDraw(); }));
  if (d.kind === "lamp") ["br", "ct"].forEach((f) => row("irDev" + f, irT("k." + f), $("<select>", { class: "form-select" }).append([0, ...Array.from({ length: 15 }, (x, i) => i + 2)].map((n) => $("<option>", { value: n, text: n ? irT("ed.steps", { n }) : irT("ed.noLvl"), selected: n === (d[f] || 0) }))).on("change", function () { d[f] = +this.value || undefined; irTouch(); irLampDir(); })));
  if (d.kind === "lamp") $("<div>", { id: "irLampDir" }).appendTo($b);
  if (d.kind === "fan" || d.kind === "lamp") row("irDevgap", irT("ed.gap"), $("<input>", { type: "number", class: "form-control", min: 50, max: 5000, step: 10, placeholder: d.kind === "lamp" ? "300" : "40", value: d.gap || "" }).on("input", function () { d.gap = +this.value || undefined; irTouch(); }));
  if (d.kind === "ac") {
    const first = ed.found.map((m) => m.model), list = [...IR.models].sort((a, b) => first.includes(b.model) - first.includes(a.model));
    if (list.length || d.model) row("irDevModel", irT("ed.model"), $("<select>", { class: "form-select" }).append($("<option>", { value: "", text: irT("ac.lrnL") }), (list.some((m) => m.model === d.model) || !d.model ? list : [{ model: d.model }, ...list]).map((m) => $("<option>", { value: m.model, text: m.model + (first.includes(m.model) ? " ✓" : "") + (m.beta ? " (beta)" : ""), selected: m.model === d.model }))).on("change", function () {
      d.model = this.value || undefined;
      if (!d.model && !d.keys.length) ed.sel = "off";
      irTouch();
      irEdDraw();
    }));
  }
  if (d.kind === "ac" && d.model) irBase($b);
  else {
    $("<div>", { class: "ir-two" }).append($("<div>", { id: "irSlots" }), $("<div>", { id: "irKey" })).appendTo($b);
    irSlots();
    irKeyDraw();
  }
  if (d.kind === "ac") {
    const $d = $("<details>", { class: "mt-3", open: !!d.roomTopic }).append($("<summary>", { text: irT("ed.room") }), $("<p>", { class: "dev-note mb-2", text: irT("ed.roomH") })).appendTo($b);
    [["roomTopic", "zigbee2mqtt/bedroom"], ["roomTpl", "{{ value_json.temperature }}"]].forEach(([k, placeholder]) => row("irDev" + k, irT("ed." + k), $("<input>", { type: "text", class: "form-control font-monospace", maxlength: 128, placeholder, autocomplete: "off", spellcheck: false, value: d[k] || "" }).on("input", function () { d[k] = this.value.trim(); irTouch(); })).appendTo($d));
  }
  irDlgHead();
  irFoot(!ed.isNew && irDevDel, irDevSave);
}
// air conditioner with a model: the scanned code is optional, it chooses the model
function irBase($b) {
  const ed = IR.ed, d = ed.dev, m = IR.models.find((x) => x.model === d.model);
  if (m) $("<p>", { class: "dev-note", text: [m.caps.modes.filter((x) => x !== "off").map((x) => irWord("mode", x)).join(", "), m.caps.tmax && m.caps.tmin + "–" + m.caps.tmax + " °C", m.beta && irT("ac.beta")].filter(Boolean).join(" · ") }).appendTo($b);
  const $d = $("<details>", { class: "mt-3", open: !!ed.baseOpen }).append($("<summary>", { text: irT("ed.base") }), $("<p>", { class: "dev-note mb-2", text: irT("ed.baseH") })).appendTo($b).on("toggle", function () { ed.baseOpen = this.open; });
  const f = irCodeForm($d, { v: d.base, change: (c) => {
    irTouch();
    d.base = typeof c === "string" || !c.protocol ? undefined : c;
    if (d.base) irCmd("ac_identify", d.base).then((r) => {
      if (IR.ed !== ed || JSON.stringify(f.get()) !== JSON.stringify(d.base)) return;
      ed.found = r.models || [];
      if (!ed.found.length) return f.say(irT("ed.noModel"), true);
      if (ed.found.some((x) => x.model === d.model)) return;
      d.model = ed.found[0].model;
      irEdDraw();
    }, (r) => f.say(irReason(r), true));
  } });
}

// lamp: one cycling key with more than 2 steps needs the direction of a press; two keys or 2 steps: none
const irOneKey = (d, f, has) => d[f] > 2 && has(f) && !(has(f + "_up") && has(f + "_down"));
function irLampDir() {
  const d = IR.ed.dev, el = irEl("irLampDir"), has = (k) => irKeyOf(k) && irFilled(irKeyOf(k));
  if (!el) return;
  $(el).empty();
  ["br", "ct"].forEach((f) => {
    const k = f + "Dir";
    if (!irOneKey(d, f, has)) return delete d[k];
    d[k] = d[k] || "up";
    irField($(el), "irDev" + k, irT("ed.dir", { k: irT("k." + f) }), $("<select>", { class: "form-select" }).append(["up", "down"].map((v) => $("<option>", { value: v, text: irT("ed.dir_" + v), selected: v === d[k] }))).on("change", function () { d[k] = this.value; irTouch(); }));
  });
}
function irSlots() {
  const d = IR.ed.dev, el = irEl("irSlots");
  if (d.kind === "lamp") irLampDir();
  if (!el) return;
  if (d.kind !== "ac") {
    const miss = irMissing();
    return uiSetHtml(el, irRemote(d, true) + (IR.st.rx && miss.length && d.tpl !== "own" ? '<button type="button" class="btn btn-sm btn-outline-primary d-block mx-auto mt-3" id="irWalk">' + irT(IR.ed.walk ? "ed.walkStop" : "ed.walk", { n: miss.length }) + "</button>" : "") + '<p class="dev-note mt-2 text-center">' + irT("ed.slotH") + "</p>");
  }
  const chip = (k) => '<button type="button" class="dev-chip' + (k === IR.ed.sel ? " on ir-sel" : "") + (irKeyOf(k) && irFilled(irKeyOf(k)) ? "" : " ir-no") + '" data-slot="' + uiEsc(k) + '">' + uiEsc(irStateName(k)) + "</button>";
  const l = d.keys.map((x) => x.k);
  uiSetHtml(el, '<div class="ir-states">' + (l.includes("off") ? "" : chip("off")) + l.map(chip).join("") + (l.length < 64 ? '<button type="button" class="dev-chip ir-no" data-add="1">+ ' + irT("ed.addState") + "</button>" : "") + '</div><p class="dev-note mt-2">' + irT("ed.stateH") + "</p>");
}
const irMissing = () => irRows(IR.ed.dev, true).flatMap(irRowKeys).filter((k) => !(irKeyOf(k) && irFilled(irKeyOf(k))));
function irSlot(k) {
  IR.ed.sel = k;
  IR.ed.walk = false;
  irLearnStop();
  irSlots();
  irKeyDraw();
  if (window.innerWidth < 700) irEl("irKey").scrollIntoView({ block: "nearest", behavior: "smooth" });
}
function irAddKey() {
  const d = IR.ed.dev, l = d.keys.filter((x) => x.k !== "off");
  let k;
  if (d.kind === "ac") { // the next temperature of the last state
    const p = ((l[l.length - 1] || {}).k || "cool/23/auto/-").split("/");
    do p[1] = p[1] === "-" ? 24 : p[1] >= 40 ? 10 : +p[1] + 1; while (irKeyOf(p.join("/")));
    d.keys.push({ k: (k = p.join("/")), v: null });
  } else {
    let n = 1;
    while (irKeyOf("c" + n)) n++;
    d.keys.push({ k: (k = "c" + n), name: irT("ed.keyN", { n }), v: null });
  }
  irTouch();
  irSlot(k);
}
// the panel of the chosen key: its state (learned air conditioner) or name and icon (own key), and the code
function irKeyDraw() {
  const ed = IR.ed, d = ed.dev, k = ed.sel, $p = $("#irKey").empty();
  if (!k) return void $("<p>", { class: "dev-note", text: irT("ed.pick") }).appendTo($p);
  const key = () => irKeyOf(ed.sel) || (d.keys.push({ k: ed.sel, v: null }), irKeyOf(ed.sel)), own = d.kind !== "ac" && /^c\d+$/.test(k);
  $("<h6>", { text: irKeyName(d, k), id: "irKeyT" }).appendTo($p);
  if (d.kind === "ac" && k !== "off") {
    const v = k.split("/"), $g = $("<div>", { class: "ir-form mb-2" }).appendTo($p);
    const upd = () => {
      const n = v.join("/"), o = key();
      if (n !== ed.sel && irKeyOf(n)) return f.say(irT("ed.twice"), true);
      o.k = ed.sel = n;
      irTouch();
      $("#irKeyT").text(irStateName(n));
      irSlots();
      f.say("");
    };
    const field = (i, name, $in) => $("<div>", { class: "ir-half" }).append($("<label>", { for: "irSt" + i, class: "form-label mb-1", text: irT("ac." + name) }), $in.attr("id", "irSt" + i).on("change", function () {
      if (this.type === "number" && this.value !== "" && !this.checkValidity()) return this.reportValidity();
      v[i] = this.value === "" ? "-" : this.type === "number" ? String(+this.value) : this.value;
      upd();
    })).appendTo($g);
    const sel = (g, list, x, none) => $("<select>", { class: "form-select" }).append(none ? $("<option>", { value: "-", text: "—" }) : "", list.map((y) => $("<option>", { value: y, text: irWord(g, y), selected: y === x })));
    field(0, "mode", sel("mode", ["auto", "cool", "heat", "dry", "fan_only"], v[0]));
    field(1, "temp", $("<input>", { type: "number", class: "form-control", min: 5, max: 40, step: 0.5, value: v[1] === "-" ? "" : v[1] }));
    field(2, "fan", sel("fan", ["auto", "quiet", "low", "medium_low", "medium", "medium_high", "high", "turbo"], v[2], true));
    field(3, "swing", sel("swing", ["off", "vertical", "horizontal", "both"], v[3], true));
  }
  if (own) {
    const o = key();
    $("<input>", { type: "text", class: "form-control mb-2", id: "irKeyName", maxlength: 64, "aria-label": irT("pr.name"), value: o.name || "" }).on("input", function () { o.name = this.value; irTouch(); $("#irKeyT").text(o.name); irSlots(); }).appendTo($p);
    const $i = $("<div>", { class: "ir-icons mb-2" }).appendTo($p);
    ["", ...IR_ICONS].forEach((n) => $("<button>", { type: "button", class: "dev-b" + ((o.ic || "") === n ? " on" : ""), html: n ? uiIcon(n) : "<small>Aa</small>", "aria-label": n || irT("ed.noIcon"), click() { o.ic = n || undefined; irTouch(); $i.children().removeClass("on"); $(this).addClass("on"); irSlots(); } }).appendTo($i));
  }
  const cur = irKeyOf(k), free = d.tpl === "free" && d.kind === "remote", i = d.keys.indexOf(cur);
  if (free && own && cur && cur.v == null) { // a new key of a free remote: own or one of the template keys
    const ids = [...new Set(Object.values(IR_TPL).flat().flatMap(irRowKeys))].filter((x) => !irKeyOf(x));
    $("<select>", { class: "form-select mb-2", "aria-label": irT("ed.addKey") }).append($("<option>", { value: "", text: irKeyName(d, k) }), ids.map((x) => $("<option>", { value: x, text: irKeyName(d, x) }))).on("change", function () {
      if (!this.value) return;
      Object.assign(cur, { k: (ed.sel = this.value), name: undefined });
      irSlots();
      irKeyDraw();
    }).insertAfter("#irKeyT");
  }
  if (free && i >= 0) [[-1, "\u25C0"], [1, "\u25B6"]].forEach(([s, t]) => $("<button>", { type: "button", class: "btn btn-sm btn-outline-secondary me-2 mb-2", text: t, title: irT("ed.move"), "aria-label": irT("ed.move"), disabled: !d.keys[i + s], click() {
    [d.keys[i], d.keys[i + s]] = [d.keys[i + s], d.keys[i]];
    irTouch();
    irSlots();
    irKeyDraw();
  } }).insertAfter($p.children().last()));
  const f = (ed.form = irCodeForm($p, { v: cur && cur.v, lib: true, change: (c) => {
    key().v = c;
    irTouch();
    irSlots();
  }, done: (c) => ed.walk && irNext(c) }));
  if (cur && !(own && cur.v == null)) $("<button>", { type: "button", class: "btn btn-sm btn-link text-danger px-0", text: irT(own || free || d.kind === "ac" ? "ed.rm" : "ed.clear"), click: irDrop }).appendTo($p);
  else if (own) $("<button>", { type: "button", class: "btn btn-sm btn-link text-danger px-0", text: irT("ed.rm"), click: irDrop }).appendTo($p);
  if (ed.walk) $("<button>", { type: "button", class: "btn btn-sm btn-link", text: irT("ed.skip"), click: () => irLearnStop().then(() => irNext()) }).appendTo($p);
}
function irDrop() {
  const ed = IR.ed;
  irLearnStop();
  ed.dev.keys = ed.dev.keys.filter((x) => x.k !== ed.sel);
  ed.walk = false;
  if (/^c\d+$/.test(ed.sel) || ed.dev.kind === "ac" || ed.dev.tpl === "free") ed.sel = null;
  irTouch();
  irSlots();
  irKeyDraw();
}
// "Learn all": one missing key after the other
function irWalk() {
  const ed = IR.ed;
  if (ed.walk) {
    ed.walk = false;
    irLearnStop();
    irSlots();
    return irKeyDraw();
  }
  Object.assign(ed, { walk: true, lastCode: null, sel: null });
  irNext();
}
function irNext(c) {
  const ed = IR.ed, id = c && JSON.stringify(c.protocol ? irCode({ ...c, times: undefined }) : "");
  if (!ed || !ed.walk) return;
  if (c && c.protocol && id === ed.lastCode) { // the key before is still held
    irKeyOf(ed.sel).v = null;
    irSlots();
    irKeyDraw();
    ed.form.learn();
    return;
  }
  if (c) ed.lastCode = id;
  const all = irRows(ed.dev, true).flatMap(irRowKeys), miss = irMissing(), k = all.slice(all.indexOf(ed.sel) + 1).find((x) => miss.includes(x));
  if (!k) {
    ed.walk = false;
    irSlots();
    return irKeyDraw();
  }
  ed.sel = k;
  irSlots();
  irKeyDraw();
  ed.form.learn();
}

// save: raw codes go to the library first, the keys of a device hold only protocol codes and ids
async function irDevSave() {
  const ed = IR.ed, d = ed.dev, name = d.name.trim(), stop = (t) => irMsg(t, true);
  if (!name || !irNameOk(name)) return stop(irReason("badName"));
  irLearnStop();
  const out = { ...(IR.open && { id: IR.open }), kind: d.kind, name };
  if (d.kind === "remote" && d.tpl) out.tpl = d.tpl;
  if (d.kind === "ac") ["model", "base", "roomTopic", "roomTpl"].forEach((k) => d[k] && (out[k] = d[k]));
  if (!d.model) delete out.base;
  if ((d.kind === "fan" || d.kind === "lamp") && d.gap) {
    if (d.gap < 50 || d.gap > 5000) return stop(irT("ed.gapBad"));
    out.gap = d.gap;
  }
  const bad = d.model ? null : d.keys.find((k) => typeof k.v === "string");
  if (bad) return irSlot(bad.k), stop(irKeyName(d, bad.k) + ": " + irReason(bad.v));
  const keys = d.model ? [] : d.keys.filter(irFilled);
  if (!d.model && !keys.length) return stop(irT("ed.noKeys"));
  if (d.kind === "ac" && !d.model && !keys.some((k) => k.k !== "off")) return stop(irT("ed.acNeed"));
  if (d.kind === "fan") { // speeds without gaps
    keys.filter((k) => /^s\d+$/.test(k.k)).sort((a, b) => a.k.slice(1) - b.k.slice(1)).forEach((k, i) => (k.k = "s" + (i + 1)));
    if (!keys.some((k) => k.k === "s1") || !keys.some((k) => /^(off|power)$/.test(k.k))) return stop(irT("ed.fanNeed"));
  }
  if (d.kind === "lamp") { // power or on+off; a level field and its keys go together
    const has = (k) => keys.some((x) => x.k === k);
    if (!has("power") && !(has("on") && has("off"))) return stop(irT("ed.lampNeed"));
    for (const f of ["br", "ct"]) {
      if (!d[f] !== !(has(f) || (has(f + "_up") && has(f + "_down")))) return stop(irT("ed.lampLvl", { k: irT("k." + f) }));
      if (d[f]) out[f] = d[f];
      if (irOneKey(d, f, has)) out[f + "Dir"] = d[f + "Dir"] || "up";
    }
  }
  $("#irDevSave").prop("disabled", true);
  try {
    if (out.base) await irCmd("ac_identify", out.base).then((r) => (r.models || []).some((m) => m.model === d.model) || delete out.base); // of another model: refused by the firmware
    for (const k of keys) if (k.v.timings) k.v = { preset: await irSaveRaw(k, d, name) };
    if (!d.model) out.keys = keys.map(({ k, name: n, ic, v }) => ({ k, ...(n && n.trim() && { name: n.trim() }), ...(ic && { ic }), ...(v.preset ? { preset: v.preset } : { code: v }) }));
    const r = await irCmd("dev_save", out);
    Object.assign(IR, { ed: null, tab: "use" });
    await irLoad();
    irMsg(irT("ed.saved"));
    IR.open = r.id;
    IR.devs.has(r.id) ? irDlgDraw() : irClose(true);
  } catch (r) {
    $("#irDevSave").prop("disabled", false);
    irFail(r);
  }
}
// the code of a key in the library: "<device> <key>"; an older one that only this key used is replaced
async function irSaveRaw(k, d, dev) {
  const old = IR.open && ((IR.devs.get(IR.open) || {}).keys || []).find((x) => x.k === k.k && x.preset), uses = old && [...IR.devs.values()].reduce((n, x) => n + (x.keys || []).filter((y) => y.preset === old.preset).length, 0);
  const name = (dev + " " + irKeyName(d, k.k)).replace(/ · /g, " "), cut = (n) => [...name].slice(0, 32 - n.length).join("").trim() + n;
  if (old && uses === 1 && (IR.presets.find((p) => p.id === old.preset) || {}).name === cut("")) return (await irCmd("save", { ...k.v, id: old.preset })).id;
  for (let i = 1; ; i++)
    try {
      return (await irCmd("save", { ...k.v, name: cut(i > 1 ? " " + i : "") })).id;
    } catch (r) {
      if (r !== "nameUsed" || i > 20) throw r;
    }
}
async function irDevDel() {
  const d = IR.devs.get(IR.open), esc = { interpolation: { escapeValue: false } };
  if (!confirm(irT("ed.delq", { n: d.name, ...esc }))) return;
  const ids = [...new Set((d.keys || []).map((k) => k.preset).filter((p) => p && irUsers(p).length === 1))];
  try {
    await irCmd("dev_delete", { id: d.id });
    if (ids.length && confirm(irT("ed.delc", { n: ids.length }))) for (const id of ids) await irCmd("delete", { id });
  } catch (r) {
    irFail(r);
  }
  irClose(true);
  irReload();
}

// Import: the file of Export, or any list of {"name", <code>}. Every preset is saved as a new one.
async function irImport(input) {
  const f = input.files[0];
  input.value = "";
  if (!f) return;
  let list;
  try {
    const d = JSON.parse(await f.text());
    list = Array.isArray(d) ? d : d.presets;
  } catch (e) {}
  if (!Array.isArray(list)) return errToast(irT("pr.impb"));
  const failed = [];
  for (const { id, ...p } of list) {
    try {
      await irCmd("save", p);
    } catch (r) {
      failed.push((p.name || "?") + " (" + irReason(r) + ")");
    }
  }
  irReload();
  const ok = irT("pr.impok", { n: list.length - failed.length });
  if (failed.length) errToast(ok + ". " + irT("pr.impf", { list: failed.join(", "), interpolation: { escapeValue: false } }));
  else toastConstructor("irOk", ok);
}
