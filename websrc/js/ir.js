// Infrared page (/ir): status, last received code, presets and their editor. Data: /api/ir/* and the SSE events ir_status, ir_event.
// The settings card is a plain form.saveParams (page 14).
const IR = { live: false, st: {}, presets: [], last: null, capture: null };
const irT = (k, o) => i18next.t("p.ir." + k, o);
const irReason = (r) => i18next.t("p.ir.err." + r, { defaultValue: r || i18next.t("c.err") });
const irGet = (path) => $.ajax({ url: "/api/ir/" + path, dataType: "json", cache: false });
const irText = ($e, key) => $e.attr("data-i18n", "p.ir." + key).text(irT(key)); // follows a language change
const irOnPage = () => IR.live && !!document.getElementById("irPresets");

// Same commands as on MQTT (<topic>/ir/send, <topic>/ir/cmd/<name>). Rejects with the reason of the firmware.
function irCmd(cmd, body) {
  return new Promise((ok, fail) => {
    $.ajax({ type: "POST", url: "/api/ir/" + cmd, data: typeof body === "string" ? body : JSON.stringify(body), contentType: "application/json", dataType: "json" })
      .done((r) => (r && r.event === "error" ? fail(r.reason) : ok(r)))
      .fail((x) => fail((x.responseJSON && x.responseJSON.reason) || x.responseText || x.statusText));
  });
}
const irFail = (r) => errToast(irReason(r));
// a code is {"timings",..} (raw) or {"protocol","address","command"|"data",..}, never both; a repeat frame has no code of its own, so it stays raw
const irIsProto = (c) => !!(c && c.protocol && !c.repeat);
const irCode = (c) => (irIsProto(c) ? { protocol: c.protocol, ...(c.data ? { data: c.data } : { address: c.address, command: c.command }) } : { timings: c.timings, modulation: c.modulation });
const irHex = (v) => "0x" + (+v || 0).toString(16).toUpperCase().padStart(2, "0");
const irProtoText = (c) => c.protocol + (c.data ? " " + c.data : c.command === undefined ? "" : " " + irHex(c.address) + "/" + irHex(c.command));
const irNameOk = (n) => [...n].length <= 32; // characters, not UTF-16 units

function irInit() {
  if (!i18next.hasResourceBundle("en", "translation")) { // first page after a reload: the texts are not there yet
    const later = () => { i18next.off("loaded", later); if (document.getElementById("irPresets")) irInit(); };
    return i18next.on("loaded", later);
  }
  IR.live = true;
  IR.st = {};
  IR.last = null;
  $("#irCopy").on("click", irCopy);
  $("#irAgain").on("click", () => irCmd("send", irCode(IR.last)).catch(irFail));
  $("#irAsPreset").on("click", () => modalConstructor("irEdit", { code: { ...IR.last, name: "" } }));
  $("#irNew").on("click", () => modalConstructor("irEdit", {}));
  $("#irImport").on("change", function () { irImport(this); });
  irGet("status").done(irOnStatus).fail((x) => $("#irOff").prop("hidden", ![200, 404].includes(x.status)));
  irLoadPresets();
  irLoadLast();
}

function irStop() {
  IR.live = false;
  IR.capture = null;
}

function irSse(es) {
  [["ir_status", irOnStatus], ["ir_event", irOnEvent]].forEach(([ev, fn]) =>
    es.addEventListener(ev, (e) => {
      if (!irOnPage()) return;
      try {
        fn(JSON.parse(e.data));
      } catch (err) {
        console.warn("ir:", ev, err);
      }
    })
  );
}

function irOnStatus(s) {
  if (!irOnPage()) return;
  const old = IR.st;
  IR.st = s;
  [["#irTxSt", s.tx], ["#irRxSt", s.rx]].forEach(([id, on]) => irText($(id), on ? "yes" : "no").toggleClass("text-success", !!on));
  if (s.rx) irText($("#irRxSt"), s.listen ? "listen" : "rxoff").toggleClass("text-success", !!s.listen);
  $("#irNoPin").prop("hidden", !!(s.tx || s.rx));
  irText($("#irState"), "s." + s.state);
  $("#irCnt").text([s.sent, s.received, s.errors].join(" / "));
  $("#irPrCnt").text(s.storage ? s.count + " / " + s.max + ", " + fbSize(s.bytes) + " / " + fbSize(s.maxBytes) : irReason("noStorage"));
  $("#irErr").text(s.err ? irReason(s.err) : "");
  $("#irErrRow").prop("hidden", !s.err);
  if (old.received !== undefined && (old.received !== s.received || (s.learned && !old.learned))) irLoadLast();
  if (old.count !== undefined && old.count !== s.count) irLoadPresets();
  if (IR.capture) IR.capture(s);
  relayoutMasonry();
}

function irOnEvent(e) {
  if (["saved", "renamed", "deleted"].includes(e.event)) irLoadPresets();
}

function irLoadLast() {
  return irGet("preset?last=1").done((c) => {
    if (!irOnPage() || !c || !c.timings) return;
    IR.last = c;
    $("#irLast").removeAttr("data-i18n").text(JSON.stringify(irCode(c)));
    const info = [c.protocol && irProtoText(c) + (c.repeat ? " (" + irT("st.rep") + ")" : ""), c.name].filter(Boolean).join(" → ");
    $("#irDec").text(info).prop("hidden", !info);
    $(".ir-last").prop("disabled", false);
    $("#irAgain").prop("disabled", !IR.st.tx);
    relayoutMasonry();
  });
}

function irLoadPresets() {
  irGet("presets").done((list) => {
    if (!irOnPage()) return;
    IR.presets = Array.isArray(list) ? list : [];
    const $t = $("#irPresets").empty();
    if (!IR.presets.length) $("<tr>").append(irText($("<td>", { colspan: 4 }), "pr.none")).appendTo($t);
    IR.presets.forEach((p) => {
      const btn = (cls, key, click) => irText($("<button>", { type: "button", class: "btn btn-sm me-1 btn-outline-" + cls, click }), "pr." + key);
      $("<tr>").append(
        $("<td>", { text: p.name, class: "text-break" }),
        $("<td>", { text: p.n || "-" }),
        $("<td>", { class: "text-break", text: p.protocol ? irProtoText(p) : p.modulation ? p.modulation / 1000 + " kHz" : "-" }),
        $("<td>", { class: "text-end" }).append(
          btn("primary", "send", () => irCmd("run", { id: p.id }).catch(irFail)),
          btn("secondary", "edit", () => irGet("preset?id=" + p.id).done((c) => modalConstructor("irEdit", { id: p.id, code: c })).fail((x) => irFail(x.responseJSON && x.responseJSON.reason))),
          btn("danger", "del", () => confirm(irT("pr.delq", { n: p.name, interpolation: { escapeValue: false } })) && irCmd("delete", { id: p.id }).then(irLoadPresets, irFail))
        )
      ).appendTo($t);
    });
    relayoutMasonry();
  });
}

function irCopy() {
  const txt = JSON.stringify(irCode(IR.last));
  const done = () => $("#irCopy").text(i18next.t("c.ok")) && setTimeout(() => $("#irCopy").text(irT("copy")), 1500);
  if (navigator.clipboard) return navigator.clipboard.writeText(txt).then(done, console.error);
  const $a = $("<textarea>").val(txt).appendTo("body").trigger("select"); // plain http: no clipboard API
  if (document.execCommand("copy")) done();
  $a.remove();
}

// ---- editor: modalConstructor("irEdit", {id, code}); without id = a new preset ----
function irEditor(p) {
  const c = p.code || {};
  $("#modal .modal-title").text(irT(p.id ? "ed.edit" : "ed.new"));
  const protos = IR.st.protocols || []; // empty: firmware built without protocols, only raw codes
  const field = (id, key, $in, cls) => $("<div>", { class: "mb-2 px-1 " + (cls || "") }).append($("<label>", { for: id, class: "form-label mb-1", text: irT(key) }), $in.attr("id", id).addClass($in.is("select") ? "form-select" : "form-control")).appendTo("#modal .modal-body");
  const text = (o) => $("<input>", { type: "text", autocomplete: "off", spellcheck: false, ...o });
  const half = "d-inline-block align-bottom w-50";
  field("irEdName", "pr.name", text({ maxlength: 64 }), protos.length ? half : "");
  field("irEdType", "ed.type", $("<select>").append(["raw", "proto"].map((v) => $("<option>", { value: v, text: irT("ed." + v) }))), protos.length ? half : "d-none");
  field("irEdProto", "ed.prot", $("<select>").append(protos.map((v) => $("<option>", { value: v, text: v }))), "ir-proto");
  field("irEdAddr", "ed.addr", text({ placeholder: "0x04" }), "ir-proto " + half);
  field("irEdCmd", "ed.cmd", text({ placeholder: "0x08" }), "ir-proto " + half);
  field("irEdData", "ed.data", text({ class: "font-monospace", placeholder: "11DA2700C5" }), "ir-proto");
  field("irEdCode", "ed.code", $("<textarea>", { rows: 6, class: "font-monospace small", spellcheck: false, placeholder: "[9000,-4500,562,-562]" }), "ir-raw");
  field("irEdHz", "ed.hz", $("<input>", { type: "number", min: 0, max: 60000 }), "ir-raw " + half);
  field("irEdTimes", "ed.times", $("<input>", { type: "number", min: 1, max: 10 }), half);
  const isProto = () => $("#irEdType").val() === "proto";
  const showType = () => {
    $("#modal .ir-proto").toggleClass("d-none", !isProto());
    $("#modal .ir-raw").toggleClass("d-none", isProto());
  };
  $("#irEdType").on("change", showType);
  // a received code has both forms: the protocol is selected, the timings are one click away
  const fill = (v) => {
    if (v.timings) $("#irEdCode").val(JSON.stringify(v.timings));
    if (v.modulation !== undefined) $("#irEdHz").val(v.modulation);
    if (v.times) $("#irEdTimes").val(v.times);
    const known = irIsProto(v) && protos.includes(v.protocol);
    if (known) {
      $("#irEdProto").val(v.protocol);
      $("#irEdAddr").val(v.data ? "" : irHex(v.address));
      $("#irEdCmd").val(v.data ? "" : irHex(v.command));
      $("#irEdData").val(v.data || "");
    }
    $("#irEdType").val(known ? "proto" : "raw");
    showType();
  };
  $("#irEdName").val(c.name || "");
  fill({ modulation: 38000, ...c });
  const $msg = $("<div>", { class: "small" }).appendTo("#modal .modal-body");
  const say = (text, bad) => $msg.text(text).toggleClass("text-danger", !!bad);
  const bad = (r) => void say(irReason(r), true);

  // a whole code object, raw or protocol, may be pasted into the timings: it fills the other fields
  const read = () => {
    const times = () => (+$("#irEdTimes").val() ? { times: +$("#irEdTimes").val() } : {}); // empty: default of the protocol
    if (!isProto()) {
      let v;
      try {
        v = JSON.parse($("#irEdCode").val());
      } catch (e) {
        return bad("badJson");
      }
      if (Array.isArray(v)) return { timings: v, modulation: +$("#irEdHz").val(), ...times() };
      if (!v || (!v.protocol && !Array.isArray(v.timings))) return bad("badTimings");
      if (irIsProto(v) && !protos.includes(v.protocol)) return bad(protos.length ? "badCode" : "noProtocols");
      if (v.protocol) $("#irEdCode").val("");
      fill(v);
      return isProto() || v.timings ? read() : bad("badCode");
    }
    const protocol = $("#irEdProto").val();
    const data = $("#irEdData").val().replace(/\s/g, "");
    if (data) return /^([0-9a-f]{2})+$/i.test(data) ? { protocol, data: data.toUpperCase(), ...times() } : bad("badCode");
    const [address, command] = ["#irEdAddr", "#irEdCmd"].map((id) => Number($(id).val().trim())); // decimal or 0x..
    if (!$("#irEdCmd").val().trim() || ![address, command].every((n) => Number.isInteger(n) && n >= 0 && n <= 0xffffffff)) return bad("badCode");
    return { protocol, address, command, ...times() };
  };

  let timer = null;
  const stop = () => {
    clearInterval(timer);
    timer = null;
    IR.capture = null;
  };
  $("#modal").one("hide.bs.modal", () => {
    if (timer) irCmd("learn", false).catch(() => {});
    stop();
  });
  const capture = () => {
    if (timer) return;
    irCmd("learn", {}).then(() => {
      let left = 30;
      const tick = () => say(irT("ed.capw", { s: left }));
      tick();
      timer = setInterval(() => {
        if (left-- > 0) return tick();
        stop();
        say(irT("ed.capt"), true);
      }, 1000);
      IR.capture = (s) => {
        if (!s.learned) return;
        stop();
        irGet("preset?last=1").done((l) => {
          fill(l);
          say(irT("s.learned"));
        });
      };
    }, bad);
  };

  _bModalBtn("btn-outline-secondary", irT("ed.cap"), capture).prop("disabled", !IR.st.rx);
  _bModalBtn("btn-outline-primary", irT("pr.send"), () => {
    const v = read();
    if (v) irCmd("send", v).then(() => say(irT("ed.sent")), bad);
  }).prop("disabled", !IR.st.tx);
  modalAddCancel();
  _bModalBtn("btn-primary", i18next.t("c.save"), () => {
    const v = read();
    if (!v) return;
    v.name = $("#irEdName").val().trim();
    if (!irNameOk(v.name)) return bad("badName");
    if (!v.name) delete v.name; // the firmware takes "IR <id>", or keeps the old name
    if (p.id) v.id = p.id;
    irCmd("save", v).then(() => {
      closeModal();
      irLoadPresets();
    }, bad);
  });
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
  irLoadPresets();
  const ok = irT("pr.impok", { n: list.length - failed.length });
  if (failed.length) errToast(ok + ". " + irT("pr.impf", { list: failed.join(", "), interpolation: { escapeValue: false } }));
  else toastConstructor("irOk", ok);
}
