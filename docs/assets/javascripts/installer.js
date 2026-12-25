/* Web installer (docs/install.md). One serial port, chosen once: esptool-js connects, the board is detected (read-only), the
 * user confirms version + variant, the release is written with esptool-js (no ESP Web Tools, no second port picker), then the
 * same port resets the board and its boot log gives the device address. Pure logic + esptool-js glue: installer-detect.js
 * (proven on real boards by tests/installer/). Release list: index.json on the `installer` branch (tools/release/webinstall.py).
 * Nothing is sent anywhere; firmware files come from raw.githubusercontent.com. */
(function () {
  "use strict";
  var ESPTOOL = "https://unpkg.com/esptool-js@0.8.0/bundle.js";
  var LISTEN_S = 45;  // boot log: Ethernet DHCP 3-5 s, Wi-Fi up to ~15 s, AP fallback after 30 s
  var D = window.XZGDetect;
  var BASE = D.RAW_INSTALLER;
  if (/^(localhost|127\.0\.0\.1)$/.test(location.hostname)) {  // local tests only: ?installer=<base of an installer/ snapshot>
    var qs = new URLSearchParams(location.search);
    if (qs.get("installer")) sessionStorage.setItem("xzgInstallerBase", D.normBase(qs.get("installer")));
    BASE = sessionStorage.getItem("xzgInstallerBase") || BASE;
  }
  var INDEX = BASE + "index.json";

  function $(root, id) { return root.querySelector("#" + id); }
  function el(tag, attrs, text) {
    var e = document.createElement(tag);
    Object.keys(attrs || {}).forEach(function (k) { e.setAttribute(k, attrs[k]); });
    if (text != null) e.textContent = text;
    return e;
  }
  function sleep(ms) { return new Promise(function (r) { setTimeout(r, ms); }); }
  function errText(e) { return String(e && e.message || e || "unknown error").replace(/\.+$/, ""); }

  /* message box: kind = "" | info | ok | warn | err | busy; parts = strings or nodes */
  function msg(root, id, kind, parts) {
    var m = $(root, id);
    m.className = "xi-msg" + (kind ? " xi-" + kind : "");
    m.textContent = "";
    [].concat(parts || []).forEach(function (p) { m.appendChild(typeof p === "string" ? document.createTextNode(p) : p); });
  }
  function link(href, text) { return el("a", { href: href, target: "_blank", rel: "noopener" }, text); }
  function step(root, name, state) {  // state: off | active | done
    var s = root.querySelector('[data-step="' + name + '"]');
    s.classList.remove("is-off", "is-active", "is-done");
    s.classList.add("is-" + state);
  }

  var S = { conn: null, port: null, det: null, releases: null, busy: false };

  function setBusy(root, on) {
    S.busy = on;
    root.classList.toggle("is-busy", on);
    refresh(root);
  }

  /* ---------- 1. connect + detect ---------- */
  function connect(root, newPort) {
    if (S.busy) return;
    var pp = !newPort && S.port ? Promise.resolve(S.port) : navigator.serial.requestPort();
    var tries = 0;
    setBusy(root, true);
    return disconnect().then(function () { return pp; }).then(function (port) {
      S.port = port;
      S.det = null;
      showBoard(root, null);
      msg(root, "connectMsg", "busy", "Connecting to the board (it restarts into its bootloader)…");
      return import(ESPTOOL).then(function (E) {
        return D.connect(E, port, { onTry: function (n, baud) {
          tries = n;
          if (n > 1) msg(root, "connectMsg", "busy", "No reply at the fast speed, trying again at " + baud + " baud…");
        } });
      });
    }).then(function (c) {
      S.conn = c;
      msg(root, "connectMsg", "busy", "Reading chip, flash and PSRAM…");
      return D.detect(c.loader, { readTable: true });
    }).then(function (det) {
      S.det = det;
      showBoard(root, det);
      var u = S.port.getInfo ? S.port.getInfo() : {};
      msg(root, "connectMsg", "ok", "Connected" + (u.usbVendorId === 0x303a ? " (ESP32-S3 native USB)" : "") + ". Nothing has been written.");
      fillVariants(root, true);
    }).catch(function (e) {
      if (e && e.name === "NotFoundError") { msg(root, "connectMsg", "", ""); return; }  // picker cancelled
      console.error("installer: connect", e);
      var t = errText(e), parts;
      if (/Failed to connect|Wrong boot mode|no sync/i.test(t)) {
        parts = [el("b", {}, "No ESP answered on this port. "),
          "The port opened, but no ESP32 bootloader replied. Check that this is the gateway's port (not another USB device) " +
          "and that the cable carries data. Boards without auto-reset: hold BOOT, press and release RESET (or plug in while holding BOOT), " +
          "release BOOT, then Try again."];
      } else if (/open|access|busy|NetworkError|InvalidState/i.test(t)) {
        parts = [el("b", {}, "The port could not be opened. "), "Close other programs that use it (serial monitor, Home Assistant add-on, esptool), then Try again. (" + t + ")"];
      } else parts = [el("b", {}, "Connection failed: "), t + ". Try again, or hold BOOT while plugging in the board."];
      msg(root, "connectMsg", "err", parts);
      fillVariants(root, false);
    }).then(function () { setBusy(root, false); });
  }

  function disconnect() {
    var c = S.conn;
    S.conn = null;
    return c ? c.transport.disconnect().catch(function () {}) : Promise.resolve();
  }

  function showBoard(root, det) {
    var rows = { bChip: "—", bFlash: "—", bPsram: "—", bTable: "—", bId: "—" };
    if (det) {
      rows.bChip = (det.description || det.chipName || "?") + (det.cores === 1 ? ", one CPU core" : "");
      rows.bFlash = det.flashMB ? det.flashMB + " MB" : "unknown";
      rows.bPsram = !det.psramKnown && det.chip === "esp32s3" ? "unknown" : det.psramMB ? det.psramMB + " MB " + (det.psramOctal ? "octal" : "quad") : "none";
      rows.bTable = det.tableMB ? det.tableMB + " MB" : "none found";
      rows.bId = det.deviceId ? det.deviceId + " · " + (det.ethMac || det.mac) : (det.mac || "?");
    }
    Object.keys(rows).forEach(function (k) { var d = $(root, k); d.textContent = rows[k]; d.title = rows[k]; });
    $(root, "boardCard").classList.toggle("is-empty", !det);
    step(root, "board", det ? "done" : "off");
  }

  /* ---------- 2. version + variant ---------- */
  function release(root) { return S.releases && S.releases[$(root, "firmwareVersion").value]; }

  // repick = a new detection: select the detected variant (only when detection is certain), else keep the user's choice
  function fillVariants(root, repick) {
    var r = release(root), vsel = $(root, "firmwareVariant"), keep = vsel.value;
    vsel.textContent = "";
    if (!r) { refresh(root); return; }
    var keys = D.sortVariants(Object.keys(r.manifests)), pick = S.det ? D.pickVariant(S.det, keys) : null;
    vsel.appendChild(el("option", { value: "" }, keys.length > 1 ? "Choose the variant…" : "—"));
    keys.forEach(function (k) {
      var c = S.det ? D.checkVariant(S.det, k) : { level: "ok" };
      var o = el("option", { value: k }, (r.kind === "legacy" ? "ESP32 (legacy image)" : k) + (pick && pick.ok && pick.variant === k ? "  ✓ detected" : c.level === "block" ? "  ✗ does not fit" : ""));
      vsel.appendChild(o);
    });
    // a new detection replaces any earlier choice; an uncertain one clears it (the user must choose). Version change: keep the
    // user's variant when the release has it, else the detected one.
    if (repick && S.det) vsel.value = pick && pick.ok ? pick.variant : "";
    else if (keys.indexOf(keep) >= 0) vsel.value = keep;
    else vsel.value = pick && pick.ok ? pick.variant : "";
    root._pick = pick;
    refresh(root);
  }

  /* everything that depends on the state: notes, buttons, step highlighting */
  function refresh(root) {
    var r = release(root), v = $(root, "firmwareVariant").value, pick = root._pick, det = S.det, note = [], kind = "";
    var chk = det && v ? D.checkVariant(det, v) : { level: "ok", msg: "" };
    if (!r) note = ["Loading the release list…"];
    else if (!v) {
      kind = det ? "warn" : "";
      note = det ? [el("b", {}, "Pick the variant yourself: "), (pick ? pick.reason : "detection incomplete") + ". See ", link("../builds/", "Builds & variants"), "."]
        : ["Connect the board first: the variant is then chosen from its chip, flash and PSRAM. You can also pick it by hand."];
    } else if (chk.level === "block") { kind = "err"; note = [el("b", {}, "This image does not fit the board: "), chk.msg]; }
    else {
      kind = chk.level === "warn" ? "warn" : det ? "ok" : "warn";
      note = [det && pick && pick.ok && pick.variant === v ? el("b", {}, "Matches the board (" + pick.reason + "). ") : det ? el("b", {}, "Chosen by hand. ") : el("b", {}, "Not checked against a board yet. "),
        chk.msg ? chk.msg + " " : "", r.kind === "legacy" ? "Legacy Arduino firmware. " : "", link(r.release, "Release notes " + r.tag)];
    }
    msg(root, "variantMsg", kind, note);
    var keepOk = !!(det && r && r.kind === "idf" && v && det.tableMB && D.parseVariant(v).flashMB === det.tableMB);
    var keepBox = $(root, "keepSettings");
    keepBox.disabled = !keepOk || S.busy;
    if (!keepOk) keepBox.checked = false;
    $(root, "keepLabel").classList.toggle("is-disabled", !keepOk);
    var canInstall = !!(r && v && chk.level !== "block" && S.port && S.det && !S.busy);
    $(root, "btnInstall").disabled = !canInstall;
    $(root, "btnConnect").disabled = S.busy;
    $(root, "btnConnect").textContent = S.port ? (S.det ? "Reconnect" : "Try again") : "Connect board";
    $(root, "btnOtherPort").style.visibility = S.port ? "visible" : "hidden";
    $(root, "btnOtherPort").disabled = S.busy;
    $(root, "firmwareVersion").disabled = S.busy || !r;
    $(root, "firmwareVariant").disabled = S.busy || !r;
    $(root, "btnFind").disabled = S.busy || !S.port;
    step(root, "connect", S.det ? "done" : "active");
    step(root, "firmware", v && chk.level !== "block" ? "done" : S.det ? "active" : "off");
    if (!root.classList.contains("is-installing") && !root.classList.contains("is-installed")) step(root, "install", canInstall ? "active" : "off");
  }

  /* ---------- 3. install ---------- */
  function progress(root, f, text) {
    var b = $(root, "progBar");
    b.style.transform = "scaleX(" + Math.max(0, Math.min(1, f)) + ")";
    $(root, "progPct").textContent = Math.round(f * 100) + " %";
    if (text != null) $(root, "progText").textContent = text;
    $(root, "prog").setAttribute("aria-valuenow", Math.round(f * 100));
  }

  function install(root) {
    var r = release(root), v = $(root, "firmwareVariant").value, keep = $(root, "keepSettings").checked, det = S.det;
    if (!r || !v || !det) return;
    var what = (r.kind === "legacy" ? "legacy " + r.tag : v + " " + r.tag);
    if (!keep && !confirm("Install " + what + "?\n\nThe whole flash is erased first: settings and Zigbee network data on the board are lost.")) return;
    setBusy(root, true);
    root.classList.remove("is-installed");
    root.classList.add("is-installing");
    step(root, "install", "active");
    step(root, "device", "off");
    msg(root, "deviceMsg", "", "");
    $(root, "deviceLinks").textContent = "";
    msg(root, "installMsg", "busy", "Downloading " + what + "…");
    progress(root, 0, "Downloading");
    var manUrl = D.rebase(r.manifests[v].manifest, BASE), parts;
    var ensure = S.conn ? Promise.resolve() : import(ESPTOOL).then(function (E) { return D.connect(E, S.port, {}); }).then(function (c) { S.conn = c; });
    fetch(manUrl).then(function (x) { if (!x.ok) throw new Error("manifest HTTP " + x.status); return x.json(); }).then(function (m) {
      var b = D.manifestBuild(m, det);
      if (!b) throw new Error("the release has no " + det.chipName + " image");
      var n = 0;
      return Promise.all(b.parts.map(function (p) {
        var u = D.rebase(new URL(p.path, manUrl).href, BASE);
        return fetch(u).then(function (x) { if (!x.ok) throw new Error(u.split("/").pop() + ": HTTP " + x.status); return x.arrayBuffer(); })
          .then(function (buf) { progress(root, 0, "Downloading " + (++n) + " / " + b.parts.length); return { offset: p.offset, data: new Uint8Array(buf), name: u.split("/").pop() }; });
      }));
    }).then(function (p) {
      parts = p;
      return ensure;
    }).then(function () {
      var total = parts.reduce(function (a, p) { return a + p.data.length; }, 0);
      msg(root, "installMsg", "busy", "Writing " + parts.length + " files (" + (total / 1048576).toFixed(1) + " MB). Keep the board plugged in and this tab open.");
      return D.install(S.conn.loader, parts, { eraseAll: !keep,
        onPhase: function (ph) { if (ph === "erase") progress(root, 0, "Erasing the whole flash (up to a minute)…"); },
        onProgress: function (f, i) { progress(root, f, "Writing " + parts[i].name.replace(/^xzg-/, "")); } });
    }).then(function () {
      progress(root, 1, "Written and verified");
      msg(root, "installMsg", "ok", [el("b", {}, "Installed " + what + ". "), "Every file was verified (MD5). The board restarts now."]);
      root.classList.add("is-installed");
      step(root, "install", "done");
      return disconnect();
    }).then(function () {
      setBusy(root, false);
      root.classList.remove("is-installing");
      return findDevice(root);
    }).catch(function (e) {
      console.error("installer: install", e);
      root.classList.remove("is-installing");
      msg(root, "installMsg", "err", [el("b", {}, "Install failed: "), errText(e) + ". The board is not damaged: it stays in its bootloader. Press Reconnect and Install again" +
        (S.conn && S.conn.baud > 115200 ? "." : ", or try another USB cable/port.")]);
      progress(root, 0, "Stopped");
      return disconnect().then(function () { setBusy(root, false); });
    });
  }

  /* ---------- 4. device address from the boot log ---------- */
  function openPort(port) {
    return port.open({ baudRate: 115200 }).then(function () { return port; }, function (e) {
      // ESP32-S3 native USB re-enumerates after the reset: wait for it and take the re-granted port with the same USB id
      var info = port.getInfo ? port.getInfo() : {};
      return sleep(1500).then(function () { return navigator.serial.getPorts(); }).then(function (ps) {
        var p = ps.filter(function (x) { var i = x.getInfo(); return i.usbVendorId === info.usbVendorId && i.usbProductId === info.usbProductId; })[0];
        if (!p) throw e;
        return p.open({ baudRate: 115200 }).then(function () { S.port = p; return p; });
      });
    });
  }

  function findDevice(root) {
    if (!S.port || S.busy) return Promise.resolve();
    var text = "", reader = null, port, dec = new TextDecoder(), t0 = Date.now(), tick;
    setBusy(root, true);
    step(root, "device", "active");
    $(root, "deviceLinks").textContent = "";
    msg(root, "deviceMsg", "busy", "Restarting the board and reading its boot log…");
    return disconnect().then(function () { return openPort(S.port); }).then(function (p) {
      port = p;
      // RTS = EN low with IO0 high (DTR off): normal boot, same as esptool --after hard-reset
      return port.setSignals({ dataTerminalReady: false, requestToSend: true }).then(function () { return sleep(120); })
        .then(function () { return port.setSignals({ dataTerminalReady: false, requestToSend: false }); });
    }).then(function () {
      reader = port.readable.getReader();
      tick = setInterval(function () {
        var s = Math.round((Date.now() - t0) / 1000);
        msg(root, "deviceMsg", "busy", "Waiting for the board to join the network… " + s + " / " + LISTEN_S + " s");
      }, 1000);
      var stop = setTimeout(function () { reader.cancel().catch(function () {}); }, LISTEN_S * 1000), found = 0;
      function pump() {
        return reader.read().then(function (r) {
          if (r.done) return;
          text += dec.decode(r.value, { stream: true });
          var i = D.parseBootLog(text);
          if (i.ip || i.ap) { if (!found) found = Date.now(); if (Date.now() - found > 1500 || (i.ip && i.mdns && i.deviceId)) return; }
          return pump();
        });
      }
      return pump().then(function () { clearTimeout(stop); });
    }).then(function () {
      var info = D.parseBootLog(text);
      if (!info.deviceId && S.det && S.det.deviceId) info.deviceId = S.det.deviceId;
      showDevice(root, info, text.length);
    }).catch(function (e) {
      console.error("installer: boot log", e);
      msg(root, "deviceMsg", "err", [el("b", {}, "Could not read the boot log: "), errText(e) + ". Press the board's RESET button and use Find device again, or look the IP up in your router."]);
    }).then(function () {
      clearInterval(tick);
      return Promise.resolve(reader && reader.cancel().catch(function () {}))
        .then(function () { try { reader && reader.releaseLock(); } catch (x) {} return port ? port.close().catch(function () {}) : null; })
        .then(function () { setBusy(root, false); });
    });
  }

  function showDevice(root, info, bytes) {
    var links = $(root, "deviceLinks"), urls = D.deviceUrls(info);
    links.textContent = "";
    if (info.ip) msg(root, "deviceMsg", "ok", [el("b", {}, (info.deviceId || "The gateway") + " is online"), " via " + info.iface + "."]);
    else if (!bytes) msg(root, "deviceMsg", "warn", [el("b", {}, "The board printed nothing after the reset. "), "Press its RESET button and use Find device again, or look up the IP in your router."]);
    else msg(root, "deviceMsg", "warn", [el("b", {}, "No network address yet. "),
      (info.ap ? "The board opened its access point “" + (info.apSsid || info.deviceId) + "”" : "No network is configured (or Wi-Fi only without credentials)") +
      ": join the access point " + (info.apSsid || info.deviceId || "XZG-XXXX") + " and open http://192.168.4.1/. See ",
      el("a", { href: root.dataset.firstBoot || "../quick-start/#2-first-boot" }, "Quick start: first boot"), "."]);
    urls.forEach(function (u, i) {
      links.appendChild(el("a", { href: u.url, target: "_blank", rel: "noopener", class: "md-button" + (i ? "" : " md-button--primary") }, "Open " + u.label));
    });
    step(root, "device", info.ip ? "done" : "active");
  }

  /* ---------- release list ---------- */
  function fillFromIndex(root, idx) {
    var ver = $(root, "firmwareVersion");
    ver.textContent = "";
    S.releases = {};
    var groups = { idf: el("optgroup", { label: "XZG (ESP-IDF)" }), legacy: el("optgroup", { label: "Legacy (Arduino, ESP32 only)" }) };
    idx.releases.forEach(function (r) {
      if (r.tag === "nightly" || !groups[r.kind] || !Object.keys(r.manifests).length) return;
      S.releases[r.tag] = r;
      groups[r.kind].appendChild(el("option", { value: r.tag }, r.tag + (r.kind === "idf" && !ver._first ? "  (latest)" : "")));
      if (r.kind === "idf") ver._first = ver._first || r.tag;
    });
    ["idf", "legacy"].forEach(function (k) { if (groups[k].children.length) ver.appendChild(groups[k]); });
    ver.value = ver._first || (ver.options[0] && ver.options[0].value) || "";
    fillVariants(root, true);
  }

  function init() {
    var root = document.getElementById("xzgInstaller");
    if (!root || root.dataset.ready) return;
    root.dataset.ready = "1";
    S = { conn: null, port: null, det: null, releases: null, busy: false };
    var serial = "serial" in navigator;
    root.classList.toggle("no-serial", !serial);
    $(root, "noSerial").hidden = serial;
    $(root, "btnConnect").addEventListener("click", function () { connect(root, false); });
    $(root, "btnOtherPort").addEventListener("click", function () { connect(root, true); });
    $(root, "btnInstall").addEventListener("click", function () { install(root); });
    $(root, "btnFind").addEventListener("click", function () { findDevice(root); });
    $(root, "firmwareVersion").addEventListener("change", function () { fillVariants(root, false); });
    $(root, "firmwareVariant").addEventListener("change", function () { refresh(root); });
    $(root, "keepSettings").addEventListener("change", function () { refresh(root); });
    $(root, "serialHelpLink").addEventListener("click", function (e) { e.preventDefault(); var h = $(root, "serialHelp"); h.hidden = !h.hidden; });
    showBoard(root, null);
    progress(root, 0, "Waiting");
    refresh(root);
    if (!serial) { msg(root, "connectMsg", "", ""); [].forEach.call(root.querySelectorAll("button, select, input"), function (b) { b.disabled = true; }); }
    fetch(INDEX, { cache: "no-cache" }).then(function (r) { if (!r.ok) throw new Error("HTTP " + r.status); return r.json(); })
      .then(function (idx) { fillFromIndex(root, idx); if (!serial) [].forEach.call(root.querySelectorAll("button, select, input"), function (b) { b.disabled = true; }); })
      .catch(function (e) {
        console.error("installer: index", e);
        $(root, "firmwareVersion").innerHTML = "<option>not available</option>";
        msg(root, "variantMsg", "err", [el("b", {}, "The release list could not be loaded "), "(" + errText(e) + "). Reload the page, or download the files from ", link("https://github.com/xyzroe/XZG/releases", "GitHub releases"), "."]);
      });
  }

  // test hooks (tests/installer/page_test.mjs, no hardware): inject a detection / boot-log result; read the state
  window.xzgInstaller = {
    setDetection: function (det) { var r = document.getElementById("xzgInstaller"); S.det = det; S.port = S.port || { getInfo: function () { return {}; } }; showBoard(r, det); fillVariants(r, true); },
    showDevice: function (info) { showDevice(document.getElementById("xzgInstaller"), info, 1); },
    ui: { msg: msg, progress: progress, step: step, el: el },
    state: function () { var r = document.getElementById("xzgInstaller"); return { ver: $(r, "firmwareVersion").value, variant: $(r, "firmwareVariant").value,
      variants: [].map.call($(r, "firmwareVariant").options, function (o) { return o.value; }).filter(Boolean), install: !$(r, "btnInstall").disabled,
      note: $(r, "variantMsg").textContent, noteKind: $(r, "variantMsg").className, keep: !$(r, "keepSettings").disabled }; }
  };
  window.addEventListener("pagehide", function () { disconnect(); });
  if (typeof document$ !== "undefined") document$.subscribe(init); else document.addEventListener("DOMContentLoaded", init);
  if (document.readyState !== "loading") init();
})();
