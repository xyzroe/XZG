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
  $("#irAgain").on("click", () => irCmd("send", IR.last).catch(irFail));
  $("#irAsPreset").on("click", () => modalConstructor("irEdit", { code: IR.last }));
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
    IR.last = { timings: c.timings, modulation: c.modulation };
    $("#irLast").removeAttr("data-i18n").text(JSON.stringify(IR.last));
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
        $("<td>", { text: p.n }),
        $("<td>", { text: p.modulation ? p.modulation / 1000 + " kHz" : "-" }),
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
  const txt = JSON.stringify(IR.last);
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
  const field = (id, key, $in) => $("<div>", { class: "mb-2" }).append($("<label>", { for: id, class: "form-label mb-1", text: irT(key) }), $in.attr("id", id).addClass("form-control")).appendTo("#modal .modal-body");
  field("irEdName", "pr.name", $("<input>", { type: "text", maxlength: 64 })).find("input").val(c.name || "");
  field("irEdHz", "ed.hz", $("<input>", { type: "number", min: 0, max: 60000 })).find("input").val(c.modulation ?? 38000);
  field("irEdTimes", "ed.times", $("<input>", { type: "number", min: 1, max: 10 })).find("input").val(c.times || 1);
  field("irEdCode", "ed.code", $("<textarea>", { rows: 6, class: "font-monospace small", spellcheck: false, placeholder: "[9000,-4500,562,-562]" })).find("textarea").val(c.timings ? JSON.stringify(c.timings) : "");
  const $msg = $("<div>", { class: "small" }).appendTo("#modal .modal-body");
  const say = (text, bad) => $msg.text(text).toggleClass("text-danger", !!bad);
  const bad = (r) => void say(irReason(r), true);

  // a whole {"timings":[..],"modulation":..} object may be pasted: it fills the other fields
  const read = () => {
    let v;
    try {
      v = JSON.parse($("#irEdCode").val());
    } catch (e) {
      return bad("badJson");
    }
    if (!Array.isArray(v)) {
      if (!v || !Array.isArray(v.timings)) return bad("badTimings");
      if (v.modulation !== undefined) $("#irEdHz").val(v.modulation);
      if (v.times) $("#irEdTimes").val(v.times);
      v = v.timings;
      $("#irEdCode").val(JSON.stringify(v));
    }
    return { timings: v, modulation: +$("#irEdHz").val(), times: +$("#irEdTimes").val() || 1 };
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
          $("#irEdCode").val(JSON.stringify(l.timings));
          $("#irEdHz").val(l.modulation);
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

// Import: the file of Export, or any list of {"name","timings",...}. Every preset is saved as a new one.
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
