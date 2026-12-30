// UARTs page: "Channel scan" card per UART (802.15.4 energy scan of channels 11-26).
// API contract: /api/radioscan/* + SSE "radioscan" (radio-scan PLAN §4). The page uses UART 1/2, the API uart 0/1.
// Chart helpers are ported from XZG-MT web-page/src/utils/energy.ts (PR #112).

// ---- pure helpers (also used by tools/test/radioscan_web_test.mjs) ----
const RSC_CH = Array.from({ length: 16 }, (_, i) => 11 + i);
const RSC_MIN = -100, RSC_MAX = -20; // typical RSSI span of an 802.15.4 energy detect
const RSC_GOOD = [15, 20, 25]; // between Wi-Fi 1/6/11
const RSC_PREF = [11, 15, 20, 25]; // ZLL / most stacks' preferred list: no penalty
const RSC_WIFI = [1, 6, 11, 13]; // the usual non-overlapping Wi-Fi plans (EU adds 13)
function rscPct(dbm) {
  return Math.min(100, Math.max(0, ((dbm - RSC_MIN) / (RSC_MAX - RSC_MIN)) * 100));
}
function rscColor(pct) { // green = quiet, red = busy
  return "hsl(" + Math.round(120 - Math.min(100, Math.max(0, pct)) * 1.2) + ", 70%, 45%)";
}
const rscZbMhz = (ch) => 2405 + 5 * (ch - 11);
const rscWifiMhz = (n) => (n === 14 ? 2484 : 2407 + 5 * n);
// Wi-Fi channel n (20 MHz wide) covers this Zigbee channel (2 MHz wide)
function rscOverlap(zb, wifi) {
  return Math.abs(rscZbMhz(zb) - rscWifiMhz(wifi)) < 11;
}
// x position (0..100 %) of a frequency on the chart: column i is centred at (i + 0.5) / 16
function rscX(mhz) {
  return Math.min(100, Math.max(0, (((mhz - 2405) / 5 + 0.5) / 16) * 100));
}
// score per channel (lower = better): peak dBm + 6 dB off the preferred list + Wi-Fi overlap
// (own Wi-Fi channel of the gateway known: +10 dB inside its band; else +3 dB inside any of 1/6/11)
function rscScore(ch, peak, wifiCh) {
  let s = peak + (RSC_PREF.includes(ch) ? 0 : 6);
  if (wifiCh) s += rscOverlap(ch, wifiCh) ? 10 : 0;
  else s += [1, 6, 11].some((w) => rscOverlap(ch, w)) ? 3 : 0;
  return s;
}
// channels: [{ch, dbm, peak}] -> {ch, dbm} of the best channel or null (no data); ties prefer 15/20/25
function rscBest(channels, wifiCh) {
  let best = null;
  for (const c of channels || []) {
    const p = c.peak !== null && c.peak !== undefined ? c.peak : c.dbm;
    if (p === null || p === undefined || !RSC_CH.includes(c.ch)) continue;
    const sc = rscScore(c.ch, p, wifiCh), g = RSC_GOOD.includes(c.ch);
    if (!best || sc < best.sc || (sc === best.sc && g && !best.g)) best = { ch: c.ch, dbm: p, sc, g };
  }
  return best && { ch: best.ch, dbm: best.dbm };
}

// ---- page part ----
const rscS = { 1: {}, 2: {} };
let rscTmr;
const rscT = (k, o) => i18next.t(k, o);
const rscApi = (p) => deviceIp + "/api/radioscan/" + p;
const rscE = (n, id) => $("#rsc" + n + id);
const rscJ = (r) => (typeof r === "string" ? JSON.parse(r) : r);
// the gateway's own Wi-Fi channel (root field wifiCh, only when Wi-Fi is connected)
function rscWifiCh() {
  const u = typeof updateValues === "object" ? updateValues : {};
  const c = +(u.wifiCh || 0);
  return u.wifiConn && c >= 1 && c <= 14 ? c : 0;
}
// called from radioRender (functions.js) on every radioInfo answer: refresh caps at most every 5 s
function radioScanRender(n) {
  const s = rscS[n], $c = $("#rscCard" + n);
  if (!$c.length || s.run) return;
  if (Date.now() - (s.t || 0) < 5000) return;
  s.t = Date.now();
  $.get(rscApi("caps") + "?uart=" + (n - 1)).done((r) => rscCaps(n, rscJ(r))).fail(() => $c.prop("hidden", true)); // no /api/radioscan: old firmware
}
function rscCaps(n, c) {
  const s = rscS[n], $c = $("#rscCard" + n);
  s.caps = c;
  $c.prop("hidden", false);
  if (!rscE(n, "Ch").length) rscBuild(n);
  const ok = !!c.supported;
  rscE(n, "K").prop("hidden", !(c.proto === "zstack" && c.mode === "bridge")); // TI chip without a network: temporary network for the scan
  ["Ctl", "Ch", "W", "H", "Rec", "M"].forEach((k) => rscE(n, k).prop("hidden", !ok)); // unsupported: only the reason
  rscE(n, "Why").prop("hidden", ok).text(ok ? "" : rscT("radioscan.why." + (c.reason || "no_radio")));
  if (ok) {
    const d = c.duration || { min: 0, max: 6, default: 3 }, $d = rscE(n, "D"), v = $d.val();
    $d.html(Array.from({ length: d.max - d.min + 1 }, (_, i) => d.min + i).map((x) => '<option value="' + x + '">' + x + " (≈" + rscDurS(x) + " s)</option>").join(""));
    $d.val(v !== null && +v >= d.min && +v <= d.max ? v : d.default);
  }
  s.cur = c.currentChannel || s.cur || null;
  rscBusy(n, c.busy ? c.busyReason : null);
  rscDraw(n);
  if (!s.st) $.get(rscApi("status")).done((r) => rscStatus(rscJ(r), n));
}
// total time of one pass: 16 x (2^d + 1) x 15.36 ms
const rscDurS = (d) => Math.max(1, Math.round((16 * (Math.pow(2, d) + 1) * 15.36) / 1000));
function rscBusy(n, why) {
  const s = rscS[n];
  s.busy = why && why !== "scan" ? why : null;
  rscE(n, "B").prop("hidden", !s.busy).text(s.busy ? rscT("radioscan.busy." + s.busy) : "");
  rscBtn(n);
}
function rscBtn(n) {
  const s = rscS[n], other = rscS[3 - n].run;
  rscE(n, "G").prop("disabled", !!s.run || !!other || !!s.busy);
  rscE(n, "A").prop("hidden", !s.run);
}
function rscBuild(n) {
  const $b = $("#rsc" + n + "Body");
  const opt = (a) => a.map((x) => '<option value="' + x + '">' + x + "</option>").join("");
  $b.html(
    '<div id="rsc' + n + 'Why" class="text-muted" hidden></div>' +
    '<div id="rsc' + n + 'Ctl">' +
      '<div class="d-flex flex-wrap gap-2 align-items-end mb-2">' +
        '<div><label class="form-label small mb-0" for="rsc' + n + 'D">' + rscT("radioscan.dur") + '</label><select class="form-select form-select-sm" id="rsc' + n + 'D" title="' + rscT("radioscan.durtt") + '"></select></div>' +
        '<div><label class="form-label small mb-0" for="rsc' + n + 'R">' + rscT("radioscan.rep") + '</label><select class="form-select form-select-sm" id="rsc' + n + 'R">' + opt([1, 3, 5]) + "</select></div>" +
        '<div class="form-check small mb-1" id="rsc' + n + 'K" hidden title="' + rscT("radioscan.blanktt") + '"><input class="form-check-input" type="checkbox" id="rsc' + n + 'KX">' +
          '<label class="form-check-label" for="rsc' + n + 'KX">' + rscT("radioscan.blank") + "</label></div>" +
        '<button type="button" class="btn btn-outline-primary btn-sm" id="rsc' + n + 'G">' + rscT("radioscan.start") + "</button>" +
        '<button type="button" class="btn btn-outline-danger btn-sm" id="rsc' + n + 'A" hidden>' + rscT("radioscan.abort") + "</button>" +
      "</div>" +
      '<div class="text-warning small" id="rsc' + n + 'B" hidden></div>' +
      '<div class="progress my-2" id="rsc' + n + 'P" hidden><div class="progress-bar" role="progressbar" style="width:0%"></div></div>' +
    "</div>" +
    '<div class="rsc-chart" id="rsc' + n + 'Ch">' +
      RSC_CH.map((c) => '<div class="rsc-col" data-ch="' + c + '"><div class="rsc-val">&nbsp;</div><div class="rsc-wrap"><div class="rsc-bar"></div><div class="rsc-peak"></div></div><div class="rsc-ch">' + c + "</div></div>").join("") +
    "</div>" +
    '<div class="rsc-wifi" id="rsc' + n + 'W"></div>' +
    '<div class="small text-muted mt-1" id="rsc' + n + 'H">' + rscT("radioscan.hint") + ' <span id="rsc' + n + 'U"></span></div>' +
    '<div class="mt-2" id="rsc' + n + 'Rec"></div>' +
    '<div class="small" id="rsc' + n + 'M"></div>'
  );
  rscE(n, "G").on("click", () => rscGo(n));
  rscE(n, "A").on("click", () => $.ajax({ url: rscApi("abort"), method: "POST", data: "{}", contentType: "application/json" }));
}
function rscConf(c, n) { // bridge Z-Stack: a saved network may be resumed for the scan (blank chip: a temporary one)
  const zs = c.proto === "zstack" && c.mode === "bridge";
  return rscT(zs ? "radioscan.confzs" : "radioscan.conf") + (zs && n && rscE(n, "KX").prop("checked") ? "\n\n" + rscT("radioscan.confblank") : "");
}
function rscGo(n, conf) {
  const s = rscS[n], c = s.caps || {};
  if (!conf && c.needsConfirm) {
    if (!confirm(rscConf(c, n))) return;
    conf = true;
  }
  const body = { uart: n - 1, mask: 0x07fff800, duration: +rscE(n, "D").val(), repeat: +rscE(n, "R").val(), confirm: !!conf, blank: !!rscE(n, "KX").prop("checked") };
  s.chan = {};
  s.st = null;
  rscMsg(n, "");
  rscDraw(n);
  $.ajax({ url: rscApi("start"), method: "POST", data: JSON.stringify(body), contentType: "application/json" })
    .done((r) => {
      r = rscJ(r);
      s.id = r.id;
      rscRun(n, true);
      rscPoll(n);
    })
    .fail((x) => {
      const j = (x && x.responseJSON) || {};
      if (x.status === 428 || j.error === "confirm_required") return confirm(rscConf(rscS[n].caps || {}, n)) && rscGo(n, true);
      if (x.status === 409) return rscBusy(n, j.reason || "scan"), rscMsg(n, rscT("radioscan.busy." + (j.reason || "scan")), "text-danger");
      if (x.status === 501) return rscMsg(n, rscT("radioscan.why." + (j.reason || "no_radio")), "text-danger");
      rscMsg(n, rscT("c.err") + (j.error ? ": " + j.error + (j.field ? " (" + j.field + ")" : "") : ""), "text-danger");
    });
}
function rscRun(n, on) {
  rscS[n].run = on;
  rscE(n, "P").prop("hidden", !on && !rscS[n].st);
  rscBtn(n);
  rscBtn(3 - n);
}
function rscMsg(n, t, cl) {
  rscE(n, "M").removeClass("text-danger text-success text-muted").addClass(cl || "text-muted").text(t);
}
// status polling is the fallback when SSE drops (1 s)
function rscPoll(n) {
  clearTimeout(rscTmr);
  rscTmr = setTimeout(() => {
    if (!$("#rscCard" + n).length || !rscS[n].run) return;
    $.get(rscApi("status")).done((r) => rscStatus(rscJ(r), n)).always(() => rscS[n].run && rscPoll(n));
  }, 1000);
}
function rscStatus(st, n) {
  if (!st || st.uart === undefined || st.uart === null) return;
  n = st.uart + 1;
  const s = rscS[n];
  if (!s || !$("#rscCard" + n).length) return;
  s.st = st;
  s.id = st.id;
  s.unit = st.unit;
  s.chan = s.chan || {};
  (st.channels || []).forEach((c) => {
    if (c.dbm === null || c.dbm === undefined) return;
    const o = s.chan[c.ch] || {};
    s.chan[c.ch] = { dbm: c.dbm, peak: Math.max(c.peak !== null && c.peak !== undefined ? c.peak : c.dbm, o.peak !== undefined ? o.peak : -999), raw: c.raw };
  });
  if (st.currentChannel) s.cur = st.currentChannel;
  rscProg(n, st.progress || 0, st.pass, st.repeat);
  rscEnd(n, st.state, st.error);
  rscDraw(n);
}
function rscProg(n, pct, pass, rep) {
  const $p = rscE(n, "P");
  $p.prop("hidden", false).children().css("width", Math.round(pct) + "%").text(Math.round(pct) + "%" + (rep > 1 && pass ? " · " + pass + "/" + rep : ""));
}
function rscEnd(n, state, err) {
  const s = rscS[n];
  if (state === "running") {
    if (!s.run) rscRun(n, true), rscPoll(n);
    return rscMsg(n, rscT("radioscan.run"));
  }
  if (s.run) rscRun(n, false);
  if (state === "done") rscProg(n, 100, s.st && s.st.repeat, s.st && s.st.repeat), rscMsg(n, rscT("radioscan.done"), "text-success");
  else if (state === "aborted") rscMsg(n, rscT("radioscan.aborted"));
  else if (state === "error") rscMsg(n, rscT("c.err") + ": " + (err === "timeout" ? rscT("radioscan.tmo") : err === "no_network" ? rscT("radioscan.nonet") : err || ""), "text-danger");
  s.t = 0; // caps again (busy state may have changed)
}
function radioScanSse(es) {
  es.addEventListener("root_update", () => setTimeout(() => { const w = rscWifiCh(); if (w !== rscS.w) (rscS.w = w), [1, 2].forEach(rscDraw); })); // own Wi-Fi channel in the strip
  es.addEventListener("radioscan", (e) => {
    let m;
    try { m = JSON.parse(e.data); } catch (x) { return; }
    const n = [1, 2].find((k) => rscS[k].id === m.id && rscS[k].run);
    if (!n) return; // another tab's scan: the status poll of that tab picks it up
    const s = rscS[n];
    if (m.t === "ch") {
      const o = s.chan[m.ch] || {};
      s.chan[m.ch] = { dbm: m.dbm, peak: Math.max(m.peak !== undefined && m.peak !== null ? m.peak : m.dbm, o.peak !== undefined ? o.peak : -999) };
      rscDraw(n);
    } else if (m.t === "progress") rscProg(n, m.progress, m.pass || (s.st && s.st.pass), s.st && s.st.repeat);
    else if (m.t === "done" || m.t === "aborted" || m.t === "error") $.get(rscApi("status")).done((r) => rscStatus(rscJ(r), n)).fail(() => rscEnd(n, m.t, m.error));
  });
}
function rscDraw(n) {
  const s = rscS[n], $ch = rscE(n, "Ch");
  if (!$ch.length) return;
  const chan = s.chan || {}, rel = s.unit === "relative";
  $ch.children().each(function () {
    const c = +this.dataset.ch, v = chan[c], d = v ? v.dbm : null, p = v ? v.peak : null;
    const pct = d === null ? 0 : rscPct(d);
    this.classList.toggle("rsc-cur", c === s.cur);
    this.title = d === null ? rscT("radioscan.nod", { ch: c }) : rscT("radioscan.lbl", { ch: c, dbm: d }) + (p !== null && p > d ? " " + rscT("radioscan.pk", { dbm: p }) : "") + (rel && v.raw !== null && v.raw !== undefined ? " · raw " + v.raw : "");
    $(this).find(".rsc-val").html(d === null ? "&nbsp;" : String(d));
    $(this).find(".rsc-bar").css({ height: pct + "%", background: rscColor(pct) });
    $(this).find(".rsc-peak").css({ display: p === null ? "none" : "block", bottom: p === null ? 0 : rscPct(p) + "%" });
  });
  // Wi-Fi strip: the usual channels as bands, the gateway's own channel highlighted
  const own = rscWifiCh(), list = RSC_WIFI.concat(own && !RSC_WIFI.includes(own) ? [own] : []);
  rscE(n, "W").html(list.map((w, i) => {
    const l = rscX(rscWifiMhz(w) - 10), r = rscX(rscWifiMhz(w) + 10);
    return '<div class="rsc-wf' + (w === own ? " rsc-own" : "") + '" style="left:' + l + "%;width:" + (r - l) + "%;top:" + (i % 2) * 13 + 'px" title="' + rscT("radioscan.wf", { ch: w }) + (w === own ? " · " + rscT("radioscan.own") : "") + '">Wi-Fi ' + w + "</div>";
  }).join(""));
  rscE(n, "U").text(rel ? rscT("radioscan.rel") : "");
  const b = rscBest(RSC_CH.map((c) => ({ ch: c, dbm: chan[c] ? chan[c].dbm : null, peak: chan[c] ? chan[c].peak : null })), own);
  rscE(n, "Rec").html(b ? "<b>" + rscT("radioscan.best", { ch: b.ch, dbm: b.dbm }) + "</b>" + (s.cur ? " " + rscT("radioscan.cur", { ch: s.cur }) : "") + '<div class="small text-muted">' + rscT("radioscan.how") + "</div>" : "");
}
// language switch: rebuild the card texts
if (typeof i18next !== "undefined" && typeof i18next.on === "function") i18next.on("languageChanged", () => [1, 2].forEach((n) => { if (rscE(n, "Ch").length) { const v = [rscE(n, "D").html(), rscE(n, "D").val(), rscE(n, "R").val()]; rscBuild(n); rscE(n, "D").html(v[0]).val(v[1]); rscE(n, "R").val(v[2]); rscS[n].caps && rscCaps(n, rscS[n].caps); rscBtn(n); } }));
if (typeof module !== "undefined") module.exports = { rscPct, rscColor, rscOverlap, rscX, rscScore, rscBest, rscDurS, rscWifiMhz, rscZbMhz };
