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

function irInit() {
  if (!i18next.hasResourceBundle("en", "translation")) { // first page after a reload: the texts are not there yet
    const later = () => { i18next.off("loaded", later); if (document.getElementById("irPresets")) irInit(); };
    return i18next.on("loaded", later);
  }
  IR.live = true;
  IR.st = {};
  IR.last = null;
  $("#irCopy").on("click", function () { irCopy(JSON.stringify(irCode(IR.last)), $(this)); });
  $("#irAgain").on("click", () => irCmd("send", irCode(IR.last)).catch(irFail));
  $("#irAsPreset").on("click", () => modalConstructor("irEdit", { code: { ...IR.last, name: "" } }));
  $("#irNew").on("click", () => modalConstructor("irEdit", {}));
  $("#irImport").on("change", function () { irImport(this); });
  irGet("status").done(irOnStatus).fail((x) => $("#irOff").prop("hidden", ![200, 404].includes(x.status))).always(irLoadLast); // the protocol names come first
  irLoadPresets();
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
  IR.st = s = { protocols: old.protocols, dataProtocols: old.dataProtocols, ...s }; // only the GET answer has the lists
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

function irCopy(txt, $b) {
  const done = () => $b.text(i18next.t("c.ok")) && setTimeout(() => $b.text(irT("copy")), 1500);
  if (navigator.clipboard) return navigator.clipboard.writeText(txt).then(done, console.error);
  const $a = $("<textarea>").val(txt).insertAfter($b).trigger("select"); // plain http: no clipboard API; inside the modal because of its focus trap
  if (document.execCommand("copy")) done();
  $a.remove();
}

// ---- editor: modalConstructor("irEdit", {id, code}); without id = a new preset ----
function irEditor(p) {
  const $b = $("#modal .modal-body");
  $("#modal .modal-title").text(irT(p.id ? "ed.edit" : "ed.new"));
  // kind: shown only for raw codes / address and command / data
  const field = (key, $in, half, kind) => {
    const id = "irEd" + key;
    $("<div>", { class: "mb-2 px-1" + (half ? " d-inline-block align-bottom w-50" : ""), "data-kind": kind }).append($("<label>", { for: id, class: "form-label mb-1", text: irT(key === "name" ? "pr.name" : "ed." + key) }), $in.attr("id", id).addClass($in.is("select") ? "form-select" : "form-control")).appendTo($b);
    return $in;
  };
  const text = (o) => $("<input>", { type: "text", autocomplete: "off", spellcheck: false, ...o });
  const number = (min, max) => $("<input>", { type: "number", min, max });
  const area = (rows) => $("<textarea>", { rows, class: "font-monospace small", spellcheck: false });
  const { protocols = [], dataProtocols = [] } = IR.st;
  const $name = field("name", text({ maxlength: 64 }), true).val((p.code || {}).name || "");
  const $prot = field("prot", $("<select>").append($("<option>", { value: "", text: irT("ed.raw") }), [...protocols, ...dataProtocols].map((v) => $("<option>", { value: v, text: v }))), true);
  const $tim = field("tim", area(3).attr("placeholder", "9000,-4500,562,-562,562"), false, "raw");
  const $addr = field("addr", text({ placeholder: "0x04" }), true, "addr");
  const $cmd = field("cmd", text({ placeholder: "0x08" }), true, "addr");
  const $data = field("data", text({ class: "font-monospace" }), false, "data");
  const $hz = field("hz", number(0, 60000), true, "raw").val(38000);
  const $times = field("times", number(1, 10), true);
  const $code = field("code", area(3));
  $("<button>", { type: "button", class: "btn btn-sm btn-outline-secondary py-0 ms-2", text: irT("copy"), click() { ready() && irCopy(JSON.stringify(code), $(this)); } }).insertBefore($code);
  const $msg = $("<div>", { class: "small px-1" }).appendTo($b);
  const say = (text, bad) => $msg.text(text).toggleClass("text-danger", !!bad);
  const bad = (r) => void say(irReason(r), true);

  let code; // what is sent, saved and copied; a string = why it is not valid
  const ready = () => (typeof code === "string" ? bad(code) : { ...code });
  const show = () => {
    const kind = !$prot.val() ? "raw" : dataProtocols.includes($prot.val()) ? "data" : "addr";
    $b.children("[data-kind]").each((i, e) => $(e).toggleClass("d-none", e.dataset.kind !== kind));
  };
  const print = () => $code.val(typeof code === "string" ? "" : JSON.stringify(code));
  const fromFields = () => {
    const v = { protocol: $prot.val(), address: $addr.val(), command: $cmd.val(), data: $data.val(), modulation: +$hz.val(), times: $times.val() };
    code = irCode(v.protocol ? v : { ...v, ...irParse($tim.val()) });
    show();
    print();
    say("");
  };
  const fromCode = (v) => {
    code = irCode(v);
    if (typeof code === "string") return bad(code);
    $prot.val(code.protocol || "");
    $tim.val((v.timings || []).join(",")); // a received code has both: choose raw to keep the timings
    $hz.val(code.modulation ?? v.modulation ?? 38000);
    $addr.val(code.data || !code.protocol ? "" : irHex(code.address));
    $cmd.val(code.data || !code.protocol ? "" : irHex(code.command));
    $data.val(code.data || "");
    $times.val(code.times || "");
    show();
    say("");
  };
  $prot.add($tim).add($addr).add($cmd).add($data).add($hz).add($times).on("input", fromFields);
  $code.on("input", () => fromCode(irParse($code.val()))).on("change", () => typeof code === "string" || print());
  fromFields();
  if (p.code) fromCode(p.code), print();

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
          fromCode({ ...l, times: $times.val() });
          print();
          say(irT("s.learned"));
        });
      };
    }, bad);
  };

  _bModalBtn("btn-outline-secondary", irT("ed.cap"), capture).prop("disabled", !IR.st.rx);
  _bModalBtn("btn-outline-primary", irT("pr.send"), () => {
    const v = ready();
    if (v) irCmd("send", v).then(() => say(irT("ed.sent")), bad);
  }).prop("disabled", !IR.st.tx);
  modalAddCancel();
  _bModalBtn("btn-primary", i18next.t("c.save"), () => {
    const v = ready();
    if (!v) return;
    v.name = $name.val().trim();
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
