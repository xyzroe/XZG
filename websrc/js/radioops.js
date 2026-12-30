// UARTs page: "Radio tools" card per UART: NV erase (network reset) and IEEE address (read / change).
// Backup (download, zigpy/open-coordinator-backup JSON) and restore (upload + typed RESTORE); erase and restore are
// gated on a backup downloaded in this page session (PLAN2 §10 rule 4).
// API: /api/radioops/caps|status|erase|ieee|backup|backup/file|restore + SSE "radioops" (radio-scan PLAN2 §8). Page UART 1/2 = API uart 0/1.
// Destructive actions need a typed word (ERASE / IEEE, write-once and CCFG also the address again + PERMANENT / CCFG).
const rotS = { 1: {}, 2: {} };
const rotT = (k, o) => i18next.t("radioops." + k, o);
const rotApi = (p) => deviceIp + "/api/radioops/" + p;
const rotJ = (r) => (typeof r === "string" ? JSON.parse(r) : r);
const rotE = (n, k) => $("#rot" + n + k);
const rotPost = (p, body) => $.ajax({ url: rotApi(p), method: "POST", data: JSON.stringify(body), contentType: "application/json" });

function radioOpsRender(n) {
  const s = rotS[n], $c = $("#rotCard" + n);
  if (!$c.length || s.run || Date.now() - (s.t || 0) < 5000) return;
  s.t = Date.now();
  $.get(rotApi("caps") + "?uart=" + (n - 1)).done((r) => rotCaps(n, rotJ(r))).fail(() => $c.prop("hidden", true)); // old firmware
}

function rotCaps(n, c) {
  const s = rotS[n];
  s.caps = c;
  $("#rotCard" + n).prop("hidden", !c.supported);
  if (!c.supported) return;
  if (!rotE(n, "Er").length) rotBuild(n);
  rotE(n, "Cd").prop("hidden", c.mode !== "local");
  rotE(n, "Loc").prop("hidden", c.mode !== "local");
  rotE(n, "EI").prop("hidden", c.mode !== "local"); // local: a new address only together with the erase (the coordinator forms at once)
  rotE(n, "B").prop("hidden", !c.busy).text(c.busy ? rotT("busy." + c.busy, { defaultValue: c.busyReason || "" }) : "");
  rotE(n, "Er").prop("disabled", !!c.busy);
  rotE(n, "BkS").prop("hidden", !c.backup && !c.restore);
  rotE(n, "Bk").prop("disabled", !!c.busy).prop("hidden", !c.backup);
  rotE(n, "RsW").prop("hidden", !c.restore);
  rotE(n, "RsL").text(c.proto === "zstack" ? rotT("rs.limTi") : c.proto === "ezsp" ? rotT("rs.limEzsp") : ""); // per chip, xzg_radio_component docs/BACKUP.md
  rotGate(n);
  rotE(n, "Rd").prop("disabled", !!c.busy);
  rotE(n, "RdC").prop("hidden", !(c.ieee && c.ieee.ccfg));
  if (!s.polled) (s.polled = 1), rotPoll(n);
}

function rotBuild(n) {
  const sel = (id, o) => '<select class="form-select form-select-sm w-auto" id="rot' + n + id + '">' + o.map((x) => '<option value="' + x + '">' + rotT(id + "." + x) + "</option>").join("") + "</select>";
  $("#rot" + n + "Body").html(
    '<div class="small text-warning mb-2" id="rot' + n + 'Loc" hidden>' + rotT("local") + "</div>" +
    '<div class="small text-danger mb-2" id="rot' + n + 'B" hidden></div>' +
    '<div id="rot' + n + 'BkS" hidden><h6 class="mb-1">' + rotT("bk.t") + "</h6>" +
    '<div class="small text-muted mb-1">' + rotT("bk.hint") + "</div>" +
    '<div class="small text-warning mb-1">' + rotT("bk.secret") + "</div>" +
    '<button type="button" class="btn btn-outline-primary btn-sm mb-2" id="rot' + n + 'Bk">' + rotT("bk.go") + "</button>" +
    '<div class="small mb-2" id="rot' + n + 'BkOk"></div>' +
    '<div id="rot' + n + 'RsW"><div class="d-flex flex-wrap gap-2 align-items-center mb-1">' +
      '<input type="file" class="form-control form-control-sm w-auto" id="rot' + n + 'RsF" accept=".json,application/json">' +
      '<button type="button" class="btn btn-outline-danger btn-sm" id="rot' + n + 'RsG">' + rotT("rs.go") + "</button></div>" +
      '<div class="small text-muted">' + rotT("rs.hint") + "</div>" +
      '<div class="small text-muted mb-2" id="rot' + n + 'RsL"></div></div></div>' +
    '<h6 class="mb-1 mt-3">' + rotT("er.t") + "</h6>" +
    '<div class="small text-muted mb-1">' + rotT("er.hint") + "</div>" +
    '<div class="d-flex flex-wrap gap-2 align-items-center mb-1">' + sel("Lv", ["full", "quick"]) +
      '<button type="button" class="btn btn-outline-danger btn-sm" id="rot' + n + 'Er">' + rotT("er.go") + "</button></div>" +
    '<div class="form-check small mb-2" id="rot' + n + 'Cd" hidden><input class="form-check-input" type="checkbox" id="rot' + n + 'CdX">' +
      '<label class="form-check-label" for="rot' + n + 'CdX">' + rotT("er.devs") + "</label></div>" +
    '<div class="mb-2" id="rot' + n + 'EI" hidden><label class="form-label small mb-0" for="rot' + n + 'EIX">' + rotT("er.ieee") + "</label>" +
      '<input class="form-control form-control-sm w-auto font-monospace" id="rot' + n + 'EIX" maxlength="23" placeholder="00124b0012345678">' +
      '<div class="small text-muted">' + rotT("er.ieeeHint") + "</div></div>" +
    '<h6 class="mb-1 mt-3">' + rotT("ie.t") + "</h6>" +
    '<div class="d-flex flex-wrap gap-2 mb-1"><button type="button" class="btn btn-outline-primary btn-sm" id="rot' + n + 'Rd">' + rotT("ie.read") + "</button>" +
      '<button type="button" class="btn btn-outline-secondary btn-sm" id="rot' + n + 'RdC" hidden title="' + rotT("ie.ccfgtt") + '">' + rotT("ie.readc") + "</button></div>" +
    '<div class="small" id="rot' + n + 'Inf"></div>' +
    '<div id="rot' + n + 'W" hidden><div class="d-flex flex-wrap gap-2 align-items-center mt-1">' +
      '<input class="form-control form-control-sm w-auto font-monospace" id="rot' + n + 'Ad" maxlength="23" placeholder="00124b0012345678">' +
      '<select class="form-select form-select-sm w-auto" id="rot' + n + 'Me"></select>' +
      '<button type="button" class="btn btn-outline-danger btn-sm" id="rot' + n + 'Wr">' + rotT("ie.write") + "</button>" +
      '<button type="button" class="btn btn-outline-secondary btn-sm" id="rot' + n + 'Cl" hidden>' + rotT("ie.clear") + "</button></div>" +
      '<div class="small text-danger mt-1" id="rot' + n + 'Wx"></div></div>' +
    '<div class="progress mt-2" id="rot' + n + 'P" hidden><div class="progress-bar" role="progressbar" style="width:0%"></div></div>' +
    '<div class="small mt-1" id="rot' + n + 'M"></div>'
  );
  rotE(n, "Er").on("click", () => rotErase(n));
  rotE(n, "Bk").on("click", () => rotStart(n, "backup", null));
  rotE(n, "RsG").on("click", () => rotRestore(n));
  rotE(n, "Rd").on("click", () => rotRead(n, false));
  rotE(n, "RdC").on("click", () => rotRead(n, true));
  rotE(n, "Wr").on("click", () => rotWrite(n, rotE(n, "Me").val()));
  rotE(n, "Cl").on("click", () => rotWrite(n, "clear"));
  rotE(n, "Me").on("change", () => rotE(n, "Wx").text(rotT("ie.warn." + rotE(n, "Me").val(), { defaultValue: "" })));
}

function rotMsg(n, t, cl) {
  rotE(n, "M").attr("class", "small mt-1 " + (cl || "")).html(t);
}

function rotFail(n, x) {
  const j = (x && x.responseJSON) || {};
  const why = j.error === "busy" ? rotT("busy." + (j.reason || "op"), { defaultValue: j.reason }) : j.error === "unsupported" ? rotT("unsup", { r: j.reason || "" })
    : rotT("err." + j.error, { defaultValue: (j.error || "") + (j.field ? " (" + j.field + ")" : "") });
  rotMsg(n, i18next.t("c.err") + ": " + uiEsc(why), "text-danger");
}

function rotType(word, text) { // typed confirmation: the word must be entered exactly
  const v = prompt(text + "\n\n" + rotT("type", { w: word }));
  if (v === null) return false;
  if (v.trim() !== word) return alert(rotT("mism")), false;
  return true;
}

function rotErase(n) {
  const s = rotS[n], c = s.caps || {}, lv = rotE(n, "Lv").val(), devs = c.mode === "local" && rotE(n, "CdX").prop("checked");
  const ad = c.mode === "local" ? (rotE(n, "EIX").val() || "").replace(/:/g, "").trim().toLowerCase() : "";
  if (ad && !/^[0-9a-f]{16}$/.test(ad)) return rotMsg(n, rotT("ie.bad"), "text-danger");
  const txt = rotT("er.conf." + lv) + (c.mode === "local" ? "\n\n" + rotT(devs ? "er.confDevs" : "er.confKeep") : "") + (ad ? "\n\n" + rotT("er.confIeee", { a: ad }) : "");
  if (!rotS[n].bk && rotS[n].caps.backup && !confirm(rotT("bk.first"))) return;
  if (!rotType("ERASE", txt)) return;
  const body = { uart: n - 1, level: lv, confirm: "ERASE", clearDevices: devs };
  if (ad) body.ieee = ad;
  rotStart(n, "erase", body);
}

// restore / erase only after a backup was downloaded here (or the chip had no network to back up)
function rotGate(n) {
  const s = rotS[n];
  rotE(n, "RsG").prop("disabled", !!(s.caps && s.caps.busy) || s.run || !s.bk);
  rotE(n, "BkOk").attr("class", "small mb-2 " + (s.bk ? "text-success" : "text-muted")).text(s.bk ? rotT(s.bk === "none" ? "bk.none" : "bk.ok") : rotT("bk.need"));
}

function rotRestore(n) {
  const f = (rotE(n, "RsF")[0].files || [])[0];
  if (!f) return rotMsg(n, rotT("rs.nofile"), "text-danger");
  if (f.size > 65536) return rotMsg(n, rotT("rs.big"), "text-danger");
  f.text().then((t) => {
    let j;
    try { j = JSON.parse(t); } catch (x) { return rotMsg(n, rotT("rs.bad"), "text-danger"); }
    const m = (j && j.metadata) || {};
    if (m.format !== "zigpy/open-coordinator-backup") return rotMsg(n, rotT("rs.bad"), "text-danger");
    const txt = rotT("rs.conf", { pan: j.pan_id || "?", ch: j.channel || "?", d: (j.devices || []).length });
    if (!rotType("RESTORE", txt)) return;
    rotMsg(n, "");
    $.ajax({ url: rotApi("restore") + "?uart=" + (n - 1) + "&confirm=RESTORE", method: "POST", data: t, contentType: "application/json", processData: false })
      .done((r) => { rotS[n].id = rotJ(r).id; rotRun(n, true, 0, rotT("run")); })
      .fail((x) => rotFail(n, x));
  });
}

function rotStart(n, p, body) {
  rotMsg(n, "");
  (body ? rotPost(p, body) : $.get(rotApi(p) + "?uart=" + (n - 1))).done((r) => {
    rotS[n].id = rotJ(r).id;
    rotRun(n, true, 0, rotT("run"));
  }).fail((x) => rotFail(n, x));
}

function rotRun(n, on, pct, step) {
  const s = rotS[n];
  s.run = on;
  rotE(n, "P").prop("hidden", !on).find(".progress-bar").css("width", (pct || 0) + "%");
  ["Er", "Rd", "RdC", "Wr", "Cl", "Bk", "RsG"].forEach((k) => rotE(n, k).prop("disabled", on));
  if (!on) rotGate(n);
  if (on) rotMsg(n, uiEsc(rotT("step." + step, { defaultValue: step || "" })) + (pct ? " " + pct + "%" : ""));
}

function rotEnd(n, st) {
  rotRun(n, false);
  rotS[n].t = 0;
  if (st.op === "backup" && st.state === "done") {
    rotS[n].bk = true;
    rotDownload(st.id);
  } else if (st.op === "backup" && st.error === "no_network") {
    rotS[n].bk = "none"; // nothing to lose: restore onto an empty chip is allowed
  }
  rotGate(n);
  if (st.state === "done") {
    rotMsg(n, rotT("done." + st.op) + (st.restart ? ' <button type="button" class="btn btn-warning btn-sm ms-2" id="rot' + n + 'Rs">' + rotT("restart") + "</button>" : ""), "text-success");
    rotE(n, "Rs").on("click", () => $.get(apiCmdUrl + api.commands.CMD_ESP_RES, restartWait));
    if (st.op === "ieee") rotRead(n, false);
  } else {
    // a chip with a network refuses a plain IEEE change: it only works together with the erase (erase + new address)
    const k = st.op === "ieee" && st.error === "has_network" ? "err.ieeeNet" : "err." + st.error;
    rotMsg(n, i18next.t("c.err") + ": " + uiEsc(rotT(k, { defaultValue: st.error || "" })), "text-danger");
  }
  if (st.state === "done" && st.op === "erase") rotE(n, "EIX").val("");
  radioOpsRender(n);
}

function rotDownload(id) { // the file is held in the gateway's RAM until this download (nothing is stored on its flash)
  const a = document.createElement("a");
  a.href = rotApi("backup/file") + "?id=" + id;
  a.download = "";
  document.body.appendChild(a);
  a.click();
  a.remove();
}

function rotPoll(n) { // after a reload: a running op of this UART shows its progress again
  $.get(rotApi("status")).done((r) => {
    const st = rotJ(r);
    if (st.uart !== n - 1 || !st.id) return;
    rotS[n].id = st.id;
    if (st.state === "running") rotRun(n, true, st.progress, st.step);
  });
}

function rotHex(v) { return v ? '<span class="font-monospace">' + uiEsc(v) + "</span>" : "—"; }

function rotRead(n, ccfg) {
  rotMsg(n, rotT("reading"));
  rotE(n, "Rd").prop("disabled", true);
  $.get(rotApi("ieee") + "?uart=" + (n - 1) + (ccfg ? "&ccfg=1" : "")).done((r) => {
    const d = rotJ(r), s = rotS[n];
    s.ieee = d;
    rotMsg(n, "");
    let h = rotT("ie.active") + ": " + rotHex(d.active) + " (" + rotT("src." + d.source, { defaultValue: d.source }) + ")";
    if (d.nv) h += "<br>" + rotT("ie.nv") + ": " + rotHex(d.nv);
    if (d.mfg) h += "<br>" + rotT("ie.mfg") + ": " + rotHex(d.mfg);
    if ("factory" in d) h += "<br>" + rotT("ie.factory") + ": " + rotHex(d.factory) + "<br>" + rotT("ie.ccfg") + ": " + rotHex(d.ccfg);
    if (d.ccfgError) h += "<br><span class='text-danger'>" + rotT("ie.ccfg") + ": " + uiEsc(d.ccfgError) + "</span>";
    if (d.mfgUsed) h += "<br><span class='text-muted'>" + rotT("ie.mfgUsed") + "</span>";
    rotE(n, "Inf").html(h);
    const m = (d.canNv ? ["nv"] : []).concat(d.canMfg && !d.mfgUsed ? ["mfg"] : [], d.canCcfg ? ["ccfg"] : []); // only what the chip supports
    rotE(n, "Me").html(m.map((x) => '<option value="' + x + '">' + rotT("ie.m." + x) + "</option>").join(""));
    rotE(n, "W").prop("hidden", !m.length);
    rotE(n, "Cl").prop("hidden", !d.nv);
    rotE(n, "Me").trigger("change");
  }).fail((x) => rotFail(n, x)).always(() => rotE(n, "Rd").prop("disabled", false));
}

function rotWrite(n, method) {
  const ad = (rotE(n, "Ad").val() || "").replace(/:/g, "").trim().toLowerCase();
  if (method !== "clear" && !/^[0-9a-f]{16}$/.test(ad)) return rotMsg(n, rotT("ie.bad"), "text-danger");
  const body = { uart: n - 1, method: method, ieee: ad, confirm: "IEEE" };
  if (!rotType("IEEE", rotT("ie.conf." + method, { a: ad }) + "\n\n" + rotT("ie.confNet"))) return;
  if (method === "mfg" || method === "ccfg") { // write-once / CCFG page: address typed again + second word
    const again = prompt(rotT("ie.again"));
    if (again === null) return;
    if (again.replace(/:/g, "").trim().toLowerCase() !== ad) return alert(rotT("mism"));
    const w = method === "mfg" ? "PERMANENT" : "CCFG";
    if (!rotType(w, rotT("ie.warn." + method))) return;
    body.again = ad;
    body.confirm2 = w;
  }
  rotStart(n, "ieee", body);
}

function radioOpsSse(es) {
  es.addEventListener("radioops", (e) => {
    let m;
    try { m = JSON.parse(e.data); } catch (x) { return; }
    const n = [1, 2].find((k) => rotS[k].id === m.id);
    if (!n) return;
    if (m.t === "progress") rotRun(n, true, m.progress, m.step);
    else $.get(rotApi("status")).done((r) => rotEnd(n, rotJ(r))).fail(() => rotEnd(n, { state: m.t, op: m.op, error: m.error }));
  });
}
