// UARTs page: "Radio firmware" card per UART (repository / URL / file, browser pre-check, flash job progress).
// API contract: /api/radiofw/* (PLAN §7). The pre-check is a hint; the device checks again and is authoritative.

// ---- pure helpers (also used by the Node test) ----
const RFW_BASE = "https://raw.githubusercontent.com/xyzroe/XZG-MT/fw_files/";
const RFW_SL_TYPE = { zigbee_ncp: "coordinator", zb_router: "router", openthread_rcp: "thread", multipan: "multipan" };
let rfwCrcT;
function rfwCrc32(b, end) {
  if (!rfwCrcT) {
    rfwCrcT = new Uint32Array(256);
    for (let i = 0; i < 256; i++) {
      let c = i;
      for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
      rfwCrcT[i] = c;
    }
  }
  let c = -1;
  for (let i = 0; i < end; i++) c = rfwCrcT[(c ^ b[i]) & 255] ^ (c >>> 8);
  return (c ^ -1) >>> 0;
}
// newest first: a date (20yymmdd) inside the version wins (XZG-MT Kr), else dotted numbers (XZG-MT vA)
function rfwVer(a, b) {
  const p = (v) => { const m = String(v).match(/(20\d{6})/); return m ? [+m[1]] : String(v).split(/\D+/).filter(Boolean).map(Number); }, x = p(a), y = p(b);
  for (let i = 0; i < Math.max(x.length, y.length); i++) if ((x[i] || 0) !== (y[i] || 0)) return (y[i] || 0) - (x[i] || 0);
  return 0;
}
function rfwKind(name) {
  const m = /\.(hex|gbl|bin)$/i.exec((name || "").split("?")[0]);
  return m ? m[1].toLowerCase() : "";
}
function rfwBaudOf(name) {
  const m = /[-_](115200|230400|460800|921600)(?=[-_.])/.exec(name || "");
  return m ? +m[1] : 0;
}
// TI flash size class of a chip name: CCFG BL_CONFIG address (flash end - 0x28), 0x27FFD4 = CC2538 CCA backdoor byte
function rfwTiCls(model) {
  return /CC2538/.test(model) ? 0x27ffd4 : /CC2674/.test(model) ? 0xfffd8 : /P7|R7/.test(model) ? 0xaffd8 : /CC(26|13)/.test(model) ? 0x57fd8 : 0;
}
// returns { lvl: 0 ok | 1 warn | 2 refuse unless force | 3 refuse, msg: [], kind }
function rfwCheck(b, kind, ctx) {
  const r = { lvl: 0, msg: [], kind: kind }, say = (l, m) => { r.lvl = Math.max(r.lvl, l); r.msg.push(m); };
  const dv = new DataView(b.buffer, b.byteOffset, b.byteLength), u32 = (o) => dv.getUint32(o, true);
  if (kind === "hex") {
    const t = new TextDecoder().decode(b), at = [0x57fd8, 0xaffd8, 0xfffd8, 0x27ffd4], mem = {};
    let base = 0, last = -1, max = 0, bad = 0, sorted = 1, end = 0;
    for (const ln of t.split(/\r?\n/)) {
      const l = ln.trim();
      if (!l) continue;
      if (l[0] !== ":" || l.length < 11 || l.length % 2 === 0) { bad++; break; }
      const by = [];
      let s = 0;
      for (let i = 1; i < l.length; i += 2) { const v = parseInt(l.substr(i, 2), 16); by.push(v); s += v; }
      if (by.some(isNaN) || s & 255 || by.length !== by[0] + 5) { bad++; break; }
      const ty = by[3], off = (by[1] << 8) | by[2];
      if (ty === 0) {
        const a = base + off;
        if (a < last) sorted = 0;
        last = a + by[0];
        if (last > max) max = last;
        for (const x of at) for (let k = 0; k < 4; k++) if (x + k >= a && x + k < last) mem[x + k] = by[4 + x + k - a];
      } else if (ty === 4) base = ((by[4] << 8) | by[5]) * 65536;
      else if (ty === 2) base = ((by[4] << 8) | by[5]) * 16;
      else if (ty === 1) { end = 1; break; }
    }
    if (bad || !end) return say(3, "p.uart.fw.ck.syn"), r;
    if (!sorted) say(3, "p.uart.fw.ck.ord");
    const cls = at.find((x) => mem[x] !== undefined && max <= (x === 0x27ffd4 ? 0x280000 : x + 0x28));
    r.size = max;
    if (!cls) return say(3, "p.uart.fw.ck.noccfg"), r;
    r.cls = cls;
    if (cls === 0x27ffd4) {
      r.family = "CC2538";
      if (!(mem[cls] & 0x10)) say(3, "p.uart.fw.ck.bloff");
    } else {
      r.family = cls === 0xaffd8 ? "704K" : cls === 0xfffd8 ? "1M" : "352K";
      r.blPin = mem[cls + 1];
      r.blLevel = mem[cls + 2] & 1;
      if (mem[cls] !== 0xc5 || mem[cls + 3] !== 0xc5) say(3, "p.uart.fw.ck.bloff");
      else if (r.blPin !== 15) say(3, "p.uart.fw.ck.pin");
      else if (r.blLevel) say(1, "p.uart.fw.ck.lvl");
    }
    const want = rfwTiCls(ctx.model || "");
    if (want && want !== cls) say(2, "p.uart.fw.ck.cls");
  } else if (kind === "gbl") {
    if (b.length < 16 || u32(0) !== 0x03a617eb) return say(3, "p.uart.fw.ck.ngbl"), r;
    let o = 0, prog;
    for (;;) {
      if (o + 8 > b.length) return say(3, "p.uart.fw.ck.syn"), r;
      const id = u32(o), len = u32(o + 4);
      if (o + 8 + len > b.length) return say(3, "p.uart.fw.ck.syn"), r;
      if (id === 0x03a617eb && u32(o + 12) & 1) r.encrypted = true;
      if (id === 0x03a617eb && u32(o + 12) & 0x100) r.signed = true;
      if (id === 0xfa0606fa || id === 0xf90707f9) r.encrypted = true;
      if (id === 0xf70a0af7) r.signed = true;
      if (id === 0xf50909f5) r.blTag = true;
      if (prog === undefined && (id === 0xfe0101fe || id === 0xfd0303fd || id === 0xfd0505fd || id === 0xfd0707fd) && len >= 4) prog = u32(o + 8);
      if (id === 0xfc0404fc) {
        if (len < 4 || rfwCrc32(b, o + 8) !== u32(o + 8)) say(3, "p.uart.fw.ck.crc");
        break;
      }
      o += 8 + len;
    }
    if (r.encrypted) say(3, "p.uart.fw.ck.enc");
    if (r.blTag) say(2, "p.uart.fw.ck.bltag");
    r.prog = prog;
    r.family = prog === undefined ? "" : prog >= 0x08000000 ? "MG24" : "MG21";
    const ser = ctx.series || "";
    if (!/G2\d/.test(ser)) say(1, "p.uart.fw.ck.nser");
    else if (r.family && /G21/.test(ser) !== (r.family === "MG21")) say(3, "p.uart.fw.ck.ser"); // never forced (device refuses too)
    if (r.signed) say(1, "p.uart.fw.ck.sig");
  } else if (kind === "bin") {
    if (b.length < 24 || b[0] !== 0xe9) return say(3, "p.uart.fw.ck.magic"), r;
    r.espChip = dv.getUint16(12, true);
    const want = /H2/.test(ctx.model || "") ? 0x10 : /C6/.test(ctx.model || "") ? 0x0d : -1;
    if (want >= 0 && want !== r.espChip) say(3, "p.uart.fw.ck.esp"); // never forced (device refuses too)
    if (!(b.length > 0x8002 && b[0x8000] === 0xaa && b[0x8001] === 0x50)) say(2, "p.uart.fw.ck.app");
  } else say(3, "p.uart.fw.ck.kind");
  if (ctx.fwType && ctx.type && ctx.fwType !== "unknown" && ctx.fwType !== ctx.type) say(1, "p.uart.fw.ck.type");
  return r;
}
// manifest entries for a chip: [{type, board, file, ver, link, baud, notes}], newest first
function rfwList(man, fam, chip, board) {
  const out = [];
  for (const ty of Object.keys(man || {}))
    for (const c of Object.keys(man[ty])) {
      if (fam === "ti" ? c !== chip : chip && c !== chip) continue;
      const add = (bd, fs) => Object.keys(fs).forEach((f) => {
        const e = fs[f];
        if (rfwKind(f) === (fam === "ti" ? "hex" : "gbl") && !e.signed && !/nvm3/i.test(f)) out.push({ type: RFW_SL_TYPE[ty] || ty, board: bd, file: f, ver: e.ver, link: e.link, baud: +e.baud || rfwBaudOf(f) || 115200, notes: e.notes });
      });
      if (fam === "ti") add("", man[ty][c]);
      else Object.keys(man[ty][c]).forEach((bd) => add(bd, man[ty][c][bd]));
    }
  const pref = (e) => (board && /ZB-GW03/i.test(board) ? /SM-011/.test(e.board) : board && e.board.toLowerCase().includes(board.toLowerCase())) ? 0 : 1;
  return out.sort((a, b) => pref(a) - pref(b) || (a.board > b.board) - (a.board < b.board) || rfwVer(a.ver, b.ver));
}
if (typeof module !== "undefined") module.exports = { rfwCheck, rfwList, rfwVer, rfwKind, rfwBaudOf, rfwCrc32 };

// ---- UI ----
const rfwS = { 1: {}, 2: {} };
let rfwJob = 0, rfwTmr, rfwUp;
const rfwX4 = (d) => /CC2674|CC1354|CC2654|CC26x4/.test((d && d.model) || "");
const rfwT = (k, o) => i18next.t(k, o);
const rfwApi = (p) => deviceIp + "/api/radiofw/" + p;
const rfwE = (n, id) => $("#rfw" + n + id);
function rfwFam(d) {
  const m = d.model || "";
  return /^CC/.test(m) || d.role === "zstack" ? "ti" : /EFR32/.test(m + (d.series || "")) || d.role === "ezsp" ? "sl" : /ESP32/.test(m) || d.role === "zboss" ? "esp" : "";
}
function rfwChip(n) {
  const d = rfwS[n].d, m = (d.model || "").replace("CC1352P7", "CC2652P7");
  if (rfwS[n].fam === "sl") return /EFR32[A-Z]G2\d/.test(d.series || "") ? d.series : "";
  return /P2$/.test(m) ? "CC2652P2_" + rfwE(n, "P2").val() : m;
}
function rfwOpt(a) {
  return a.map((x) => '<option value="' + x[0] + '">' + x[1] + "</option>").join("");
}
function radioFwRender(n, d) {
  const s = rfwS[n], $c = $("#radioFwCard" + n);
  if (!$c.length || !d) return;
  const fam = rfwFam(d), show = !!fam && (!!d.model || d.role !== "raw");
  if (rfwJob === n && rfwE(n, "H").length) return; // a running job owns the card: radioInfo answers mid-flash are transient
  $c.prop("hidden", !show);
  if (!show) return;
  s.d = d;
  const lang = i18next.language + fam;
  if (s.lang !== lang || !rfwE(n, "H").length) {
    const keep = s.fam === fam;
    s.lang = lang;
    s.fam = fam;
    rfwBuild(n, keep);
  }
  const bits = [d.series || d.model, d.fwType, d.fwVer || d.fw, d.bootloader && "BL " + d.bootloader].filter((x) => x && x !== "unknown");
  if (rfwX4(d)) bits.push(rfwT("p.uart.fw.x4"));
  if (d.local) bits.push(rfwT("p.uart.fw.loc"));
  if (d.fwSrc === "flashed") bits.push(rfwT("p.uart.fw.fl"));
  rfwE(n, "H").text(bits.join(" · ") || rfwT("p.uart.rc.unk"));
}
function rfwBuild(n, keep) {
  const old = keep && rfwE(n, "H").length && { tab: rfwS[n].tab, v: ["P2", "Rt", "Rb", "Rv", "U", "T", "Bd"].map((k) => rfwE(n, k).val()), f: rfwE(n, "F")[0].files };
  const s = rfwS[n], ty = rfwOpt([["coordinator", "Coordinator"], ["router", "Router"], ["thread", "OpenThread RCP"], ["multipan", "MultiPAN"]]);
  const sel = (id, h, x) => '<select class="form-select form-select-sm mb-2" id="rfw' + n + id + '"' + (x || "") + ">" + (h || "") + "</select>";
  const tab = (t, k) => '<li class="nav-item"><button type="button" class="nav-link py-1 px-2' + (t === "r" ? " active" : "") + '" data-t="' + t + '">' + rfwT(k) + "</button></li>";
  $("#rfw" + n + "B").html(
    '<div class="small text-muted mb-2" id="rfw' + n + 'H"></div><ul class="nav nav-pills flex-row flex-nowrap gap-1 mb-2">' + tab("r", "p.uart.fw.repo") + tab("u", "p.uart.fw.url") + tab("f", "p.uart.fw.file") + "</ul>" +
    '<div data-p="r"><div id="rfw' + n + 'Rh" class="small text-warning mb-1"></div>' +
    sel("P2", rfwOpt([["other", rfwT("p.uart.fw.p2o")], ["launchpad", "LaunchPad"]]), " hidden") + sel("Rt", "") + sel("Rb", "", " hidden") + sel("Rv", "") + '<div class="small mb-2" id="rfw' + n + 'Ri"></div></div>' +
    '<div data-p="u" hidden><input class="form-control form-control-sm mb-2" id="rfw' + n + 'U" type="url" placeholder="https://..."></div>' +
    '<div data-p="f" hidden><input class="form-control form-control-sm mb-2" id="rfw' + n + 'F" type="file" accept=".hex,.gbl,.bin"></div>' +
    '<div data-p="uf" class="row g-2 mb-2" hidden><div class="col">' + sel("T", ty) + '</div><div class="col"><input class="form-control form-control-sm" id="rfw' + n + 'Bd" type="number" min="9600" value="115200" title="' + rfwT("p.uart.baud") + '"></div></div>' +
    '<div id="rfw' + n + 'C" class="small mb-2"></div><div class="form-check mb-2" hidden><input class="form-check-input" type="checkbox" id="rfw' + n + 'X"><label class="form-check-label small" for="rfw' + n + 'X">' + rfwT("p.uart.fw.force") + "</label></div>" +
    '<div class="d-flex gap-2"><button type="button" class="btn btn-sm btn-outline-danger rfw-go" id="rfw' + n + 'G">' + rfwT("p.uart.fw.flash") + '</button><button type="button" class="btn btn-sm btn-outline-secondary" id="rfw' + n + 'A" hidden>' + rfwT("p.uart.fw.abort") + "</button></div>" +
    '<div class="progress mt-2" id="rfw' + n + 'Pb" hidden><div class="progress-bar" style="width:0"></div></div><div class="small mt-1" id="rfw' + n + 'M"></div>'
  );
  const $b = $("#rfw" + n + "B");
  $b.find("[data-t]").on("click", function () {
    s.tab = this.dataset.t;
    $b.find("[data-t]").removeClass("active");
    $(this).addClass("active");
    $b.find("[data-p]").each(function () { this.hidden = !this.dataset.p.includes(s.tab); });
    rfwSrc(n);
  });
  s.tab = "r";
  rfwE(n, "P2").on("change", () => rfwRepo(n)).prop("hidden", !/P2$/.test(s.d.model || ""));
  rfwE(n, "Rt").on("change", () => rfwFill(n, 1));
  rfwE(n, "Rb").on("change", () => rfwFill(n, 2));
  rfwE(n, "Rv").on("change", () => rfwSrc(n));
  rfwE(n, "U").on("change", () => { const u = rfwE(n, "U").val(); rfwE(n, "Bd").val(rfwBaudOf(u) || 115200); rfwSrc(n); });
  rfwE(n, "F").on("change", () => { const f = rfwE(n, "F")[0].files[0]; f && rfwE(n, "Bd").val(rfwBaudOf(f.name) || 115200); rfwSrc(n); });
  rfwE(n, "T").on("change", () => rfwSrc(n));
  rfwE(n, "X").on("change", () => rfwBtn());
  rfwE(n, "G").on("click", () => rfwGo(n));
  rfwE(n, "A").on("click", () => (rfwUp && rfwUp.abort(), rfwPost("abort", "")));
  if (old) {
    // rebuilt for a language switch: same tab, file and choices (the repository lists refill from the cache)
    ["P2", "U", "T", "Bd"].forEach((k, i) => rfwE(n, k).val(old.v[[0, 4, 5, 6][i]]));
    if (old.f && old.f.length) rfwE(n, "F")[0].files = old.f;
    rfwRepo(n, () => { rfwE(n, "Rt").val(old.v[1]); rfwFill(n, 1); rfwE(n, "Rb").val(old.v[2]); rfwFill(n, 2); rfwE(n, "Rv").val(old.v[3]); });
    $b.find('[data-t="' + old.tab + '"]').trigger("click");
  } else rfwRepo(n);
  radioFwInit();
}

function rfwRepo(n, then) {
  const s = rfwS[n], fam = s.fam, $h = rfwE(n, "Rh");
  if (fam === "esp") return $h.text(rfwT("p.uart.fw.noesp")), rfwE(n, "Rt").prop("hidden", true), rfwE(n, "Rv").prop("hidden", true);
  const key = "rfwMan" + fam, go = (m) => {
    s.chip = rfwChip(n);
    s.list = rfwList(m, fam, s.chip, s.d.board || s.d.radio);
    $h.text(fam === "sl" && !s.chip ? rfwT("p.uart.fw.nser") : s.list.length ? "" : rfwT("p.uart.fw.none"));
    const tys = [...new Set(s.list.map((e) => e.type))];
    rfwE(n, "Rt").html(rfwOpt(tys.map((t) => [t, t])));
    rfwFill(n, 1);
    if (then) then();
  };
  const c = sessionStorage.getItem(key);
  if (c) return go(JSON.parse(c));
  $h.text(rfwT("p.uart.rc.wait"));
  fetch(ghUrl(RFW_BASE + fam + "/manifest.json")).then((r) => r.json()).then((m) => {
    sessionStorage.setItem(key, JSON.stringify(m));
    go(m);
  }).catch(() => $h.text(rfwT("c.err")));
}
function rfwFill(n, lvl) {
  const s = rfwS[n], t = rfwE(n, "Rt").val(), l = (s.list || []).filter((e) => e.type === t);
  if (lvl < 2) {
    const bds = [...new Set(l.map((e) => e.board))];
    rfwE(n, "Rb").html(rfwOpt(bds.map((b) => [b, b]))).prop("hidden", s.fam !== "sl");
  }
  const b = rfwE(n, "Rb").val() || "";
  s.vers = l.filter((e) => s.fam !== "sl" || e.board === b);
  rfwE(n, "Rv").html(rfwOpt(s.vers.map((e, i) => [i, e.ver + " — " + e.file])));
  rfwSrc(n);
}
// the selected source -> {url|file, name, kind, type, baud}, then the pre-check
function rfwSrc(n) {
  const s = rfwS[n];
  let src = null;
  if (s.tab === "r") {
    const e = (s.vers || [])[rfwE(n, "Rv").val()];
    rfwE(n, "Ri").html(e ? rfwT("p.uart.baud") + ": " + e.baud + (e.notes ? ' · <a target="_blank" rel="noopener" href="' + encodeURI(e.notes) + '">' + rfwT("p.uart.fw.notes") + "</a>" : "") : "");
    if (e) src = { url: e.link, name: e.file, type: e.type, baud: e.baud, ver: e.ver };
  } else {
    const f = s.tab === "f" ? rfwE(n, "F")[0].files[0] : null, u = rfwE(n, "U").val().trim();
    if (f) src = { file: f, name: f.name };
    else if (s.tab === "u" && /^https:\/\/[^\s]+$/.test(u)) src = { url: u, name: u };
    if (src) Object.assign(src, { type: rfwE(n, "T").val(), baud: +rfwE(n, "Bd").val() || 115200 });
  }
  if (src) {
    src.kind = rfwKind(src.name);
    // version the device remembers (a TI router image is silent on the UART): manifest, else a date / x.y.z in the name
    const b = src.name.split("/").pop();
    src.ver = String(src.ver || (b.match(/20\d{6}/) || [])[0] || (b.match(/\d+\.\d+\.\d+(\.\d+)?/g) || []).pop() || "").replace(/[^\w.-]/g, "").slice(0, 23);
  }
  s.src = src;
  s.chk = null;
  rfwE(n, "X").prop("checked", false).parent().prop("hidden", true);
  const $c = rfwE(n, "C");
  if (!src) return $c.text(s.tab === "u" ? rfwT("p.uart.fw.https") : ""), rfwBtn();
  if (!src.kind) return $c.html('<span class="text-danger">' + rfwT("p.uart.fw.ck.kind") + "</span>"), rfwBtn();
  $c.text(rfwT("p.uart.rc.wait"));
  rfwBtn();
  const got = (ab) => {
    if (s.src !== src) return;
    if (src.url) src.blob = new Blob([ab]); // the browser has the file: it goes up like a local file (no HTTPS job on the gateway)
    s.chk = rfwCheck(new Uint8Array(ab), src.kind, { model: s.d.model, series: s.d.series, fwType: s.d.fwType, type: src.type });
    const k = s.chk, cl = ["text-success", "text-warning", "text-warning", "text-danger"][k.lvl];
    const info = [src.kind.toUpperCase(), k.family, k.blPin !== undefined && "BSL DIO" + k.blPin, (ab.byteLength / 1024).toFixed(0) + " KB"].filter(Boolean).join(" · ");
    $c.html('<span class="' + cl + '">' + (k.lvl ? "⚠ " : "✓ ") + info + "</span>" + k.msg.map((m) => "<br>" + rfwT(m)).join(""));
    rfwE(n, "X").parent().prop("hidden", k.lvl !== 2);
    rfwBtn();
  };
  if (src.file) return src.file.arrayBuffer().then(got);
  fetch(ghUrl(src.url)).then((r) => (r.ok ? r.arrayBuffer() : Promise.reject())).then(got).catch(() => {
    if (s.src === src) $c.text(rfwT("p.uart.fw.nochk")), rfwBtn();
  });
}
function rfwBtn() {
  [1, 2].forEach((n) => {
    const s = rfwS[n], k = s.chk, ok = !rfwX4(s.d) && s.src && s.src.kind && (!k || k.lvl < 2 || (k.lvl === 2 && rfwE(n, "X").prop("checked")));
    rfwE(n, "G").prop("disabled", !!rfwJob || !ok);
  });
}
function rfwPost(p, q, body, hdr) {
  return $.ajax({ url: rfwApi(p) + q, method: "POST", data: body, processData: false, contentType: hdr || "application/json", headers: { "X-Confirm": "radio" } });
}
function rfwGo(n) {
  const s = rfwS[n], src = s.src, force = s.chk && s.chk.lvl === 2 ? 1 : 0;
  if (!src || !confirm(rfwT("p.uart.fw.conf", { chip: s.d.series || s.d.model || "?", file: src.name.split("/").pop(), type: src.type, baud: src.baud }))) return;
  rfwJob = n;
  rfwBtn();
  rfwState(n, { state: "check", pct: 0 });
  const fail = (x) => rfwState(n, { state: "error", msg: (x && x.responseJSON && (x.responseJSON.error || x.responseJSON.msg)) || (x && x.status === 409 ? "busy" : rfwT("c.err")) });
  const data = src.file || src.blob;
  if (!data) {
    rfwPost("start", "?uart=" + n, JSON.stringify({ url: src.url, kind: src.kind, type: src.type, baud: src.baud, force: !!force, ver: src.ver })).done(() => rfwPoll(n)).fail(fail);
    return;
  }
  const q = (pass, crc) => "?uart=" + n + "&pass=" + pass + "&kind=" + src.kind + "&type=" + src.type + "&baud=" + src.baud + "&force=" + force + "&ver=" + encodeURIComponent(src.ver) + (crc ? "&crc=" + crc : "");
  const up = (pass, crc) => (rfwUp = $.ajax({
    url: rfwApi("upload") + q(pass, crc), method: "POST", data, processData: false, contentType: "application/octet-stream", headers: { "X-Confirm": "radio" },
    xhr: () => { const x = new XMLHttpRequest(); if (pass === "check") if (pass === "check") x.upload.onprogress = (e) => e.total && rfwBar(n, (e.loaded / e.total) * 100, pass); return x; },
  }));
  rfwBar(n, 0, src.kind === "hex" ? "check" : "write"); // feedback at once
  const t0 = Date.now();
  setTimeout(() => { // no radio_fw events (no SSE slot) and the device is busy with the upload: an indeterminate bar until the answer
    if (rfwJob === n && !(rfwS.ev > t0)) rfwE(n, "Pb").children().css("width", "100%").text("").addClass("progress-bar-striped progress-bar-animated");
  }, 4000);
  rfwPoll(n);
  const wr = (crc) => up("write", crc).done((r) => rfwState(n, typeof r === "string" ? JSON.parse(r) : r)).fail(fail);
  if (src.kind !== "hex") return wr();
  up("check").done((r) => {
    r = typeof r === "string" ? JSON.parse(r) : r;
    if (r.check && r.check.err) return rfwState(n, Object.assign(r, { state: "error", msg: r.check.err }));
    wr(r.check && r.check.crc32);
  }).fail(fail);
}
function rfwBar(n, pct, txt) {
  rfwE(n, "Pb").prop("hidden", false).children().removeClass("progress-bar-striped progress-bar-animated").css("width", Math.round(pct) + "%").text(Math.round(pct) + "%");
  if (txt) rfwE(n, "M").removeClass("text-danger text-success").text(txt);
}
function rfwPoll(n) {
  clearTimeout(rfwTmr);
  rfwTmr = setTimeout(() => {
    if (!$("#radioFwCard" + n).length || !rfwJob) return;
    $.get(rfwApi("status")).done((r) => rfwState(n, typeof r === "string" ? JSON.parse(r) : r)).always(() => rfwJob && rfwPoll(n));
  }, 2000);
}
// device / transport error -> an actionable text
function rfwErr(m) {
  const k = { "no bootloader": "p.uart.fw.e.nobl", "low memory for HTTPS": "p.uart.fw.e.mem", "transfer failed": "p.uart.fw.e.xfer", "truncated transfer": "p.uart.fw.e.xfer", busy: "p.uart.fw.e.busy" }[m];
  return k ? rfwT(k) : (m || rfwT("c.err")) + (/bootloader, flash again|first$/.test(m) ? "" : ". " + rfwT("p.uart.fw.retry"));
}
function rfwState(n, st) {
  n = st.uart || n;
  if (!$("#rfw" + n + "M").length) return;
  if (st.state === "done" && st.pass === "check" && rfwJob === n) return; // TI: the write pass follows the check pass
  const run = !/^(idle|done|error)$/.test(st.state);
  if (run) {
    rfwJob = n;
    rfwE(n, "A").prop("hidden", false);
    if (st.state !== "check" || st.src === "url") rfwBar(n, st.pct || 0, st.state + (st.msg ? ": " + st.msg : ""));
  } else if (rfwJob === n || st.state !== "idle") {
    rfwJob = 0;
    clearTimeout(rfwTmr);
    rfwE(n, "A").prop("hidden", true);
    if (st.state === "done") {
      rfwBar(n, 100);
      const a = st.after || {};
      rfwE(n, "M").addClass("text-success").text(rfwT("p.uart.fw.ok") + (a.role ? " " + rfwT("p.uart.fw.after", { role: a.role, baud: a.baud }) : ""));
      if (typeof radioLoad === "function") setTimeout(() => radioLoad(n), 3000);
    } else if (st.state === "error") {
      const m = st.msg || (st.check && st.check.err) || "";
      rfwE(n, "M").addClass("text-danger").text(rfwT("c.err") + ": " + rfwErr(m));
    }
  }
  rfwBtn();
}
function radioFwSse(es) {
  es.addEventListener("radio_fw", (e) => {
    rfwS.ev = Date.now(); // device progress arrives: the browser upload bar steps aside
    try { rfwState(0, JSON.parse(e.data)); } catch (x) {}
  });
}
function radioFwInit() {
  if (Date.now() - (rfwS.t || 0) > 3000) (rfwS.t = Date.now()), $.get(rfwApi("status")).done((r) => { r = typeof r === "string" ? JSON.parse(r) : r; if (r.uart && !/^(idle|done|error)$/.test(r.state)) setTimeout(() => (rfwState(r.uart, r), rfwPoll(r.uart)), 1500); });
}
