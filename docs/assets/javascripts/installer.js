/* Web installer (docs/install.md). Release list from index.json on the `installer` branch (snapshot of every stable release,
 * rebuilt by the release workflow, tools/release/webinstall.py; legacy entries point at the `releases` branch): no GitHub API
 * (30-item page, 60 req/h limit). Fallback without index.json: the old API listing, legacy manifests only.
 *
 * Smart parts (pure logic in installer-detect.js, proven on real boards by tests/installer/):
 *  1. "Detect board": Web Serial + esptool-js (ROM bootloader, read-only: chip, eFuse PSRAM, MAC, flash id, partition table),
 *     port closed again, then the matching variant is pre-selected for <esp-web-install-button> (ESP Web Tools does the
 *     flashing). The user can still change version/variant.
 *  2. After a finished install (or "Find my device"): the same port is reset and the boot log is read in the browser; the
 *     IP, device ID and mDNS name are shown as "Open device page" links. Nothing is sent anywhere.
 * Runs on direct loads and after MkDocs instant navigation (document$), once per page. */
(function () {
  var RAW = "https://raw.githubusercontent.com/xyzroe/XZG/releases/";
  var EWT = "https://unpkg.com/esp-web-tools@10.5.2/dist/web/install-button.js?module";
  var ESPTOOL = "https://unpkg.com/esptool-js@0.7.1/bundle.js";
  var LISTEN_S = 45;  // boot log: Ethernet DHCP takes 3-5 s, Wi-Fi up to ~15 s, AP fallback after 30 s
  var D = window.XZGDetect;
  var BASE = D.RAW_INSTALLER;
  // local tests only: ?installer=<base url of an installer/ snapshot> (or the old ?index=<url>), honoured on localhost only
  if (/^(localhost|127\.0\.0\.1)$/.test(location.hostname)) {
    var qs = new URLSearchParams(location.search);
    if (qs.get("installer")) sessionStorage.setItem("xzgInstallerBase", D.normBase(qs.get("installer")));
    if (qs.get("index")) sessionStorage.setItem("xzgInstallerIndex", qs.get("index"));
    BASE = sessionStorage.getItem("xzgInstallerBase") || BASE;
  }
  var INDEX = sessionStorage.getItem("xzgInstallerIndex") && BASE === D.RAW_INSTALLER ? sessionStorage.getItem("xzgInstallerIndex")
    : BASE + "index.json";
  var blobs = {};

  function el(tag, attrs, text) {
    var e = document.createElement(tag);
    Object.keys(attrs || {}).forEach(function (k) { e.setAttribute(k, attrs[k]); });
    if (text) e.textContent = text;
    return e;
  }
  function $(root, id) { return root.querySelector("#" + id); }

  /* Manifest URL for ESP Web Tools. Public site: the raw URL from index.json. Test base: the manifest is fetched, its part URLs
   * are mapped onto the base too, and a blob: URL is used (ESP Web Tools resolves parts against the manifest URL). */
  function manifestUrl(url) {
    var u = D.rebase(url, BASE);
    if (u === url || !u) return Promise.resolve(u);
    if (blobs[u]) return Promise.resolve(blobs[u]);
    return fetch(u).then(function (r) { return r.json(); }).then(function (m) {
      (m.builds || []).forEach(function (b) { (b.parts || []).forEach(function (p) { p.path = D.rebase(new URL(p.path, u).href, BASE); }); });
      return (blobs[u] = URL.createObjectURL(new Blob([JSON.stringify(m)], { type: "application/json" })));
    });
  }
  function setBtn(root, url) {
    var btn = root.querySelector("esp-web-install-button"), seq = (root._seq = (root._seq || 0) + 1);
    if (!url) { btn.setAttribute("manifest", ""); root.dataset.manifest = ""; return; }
    manifestUrl(url).then(function (m) {
      if (seq !== root._seq) return;  // a newer choice won
      btn.setAttribute("manifest", m);
      btn.manifest = m;
      root.dataset.manifest = D.rebase(url, BASE);  // the real manifest URL (tests read it)
    }).catch(function (e) { console.error("installer: manifest", e); });
  }

  function setManifest(root) {
    var ver = $(root, "firmwareVersion"), vsel = $(root, "firmwareVariant"), info = $(root, "installInfo"), det = root._det;
    var r = root._releases && root._releases[ver.value];
    if (!r) { setBtn(root, ver.value || ""); return; }  // fallback mode: value is the manifest URL
    var keys = D.sortVariants(Object.keys(r.manifests)), wrap = $(root, "variantWrap");
    var pick = det ? D.pickVariant(det, keys) : null;
    info.textContent = "";
    if (r.kind === "legacy") {
      wrap.style.display = "none";
      setBtn(root, keys.length ? r.manifests[keys[0]].manifest : "");
      info.textContent = "Legacy Arduino firmware, ESP32 only. ";
      if (pick && !pick.ok) info.appendChild(el("b", {}, "Detected board: " + pick.reason + ". "));
      return;
    }
    wrap.style.display = "";
    var keep = vsel.value;
    vsel.innerHTML = "";
    keys.forEach(function (k) { vsel.appendChild(el("option", { value: k }, k + (pick && pick.variant === k ? " (detected)" : ""))); });
    if (root._userVariant && keys.indexOf(root._userVariant) >= 0) vsel.value = root._userVariant;  // explicit choice wins
    else if (pick && pick.ok) vsel.value = pick.variant;
    else if (keys.indexOf(keep) >= 0) vsel.value = keep;
    setBtn(root, keys.length ? r.manifests[vsel.value].manifest : "");
    if (pick) {
      var line = el("b", {}, pick.ok ? (vsel.value === pick.variant ? "Detected: " + vsel.value + " (" + pick.reason + "). "
        : "Detected " + pick.variant + ", you chose " + vsel.value + ". ") : "Board not matched: " + pick.reason + ". ");
      info.appendChild(line);
    }
    info.appendChild(document.createTextNode("Clean install of " + vsel.value + ": the whole flash is erased first (settings and Zigbee data are lost). "));
    info.appendChild(el("a", { href: r.release, target: "_blank" }, "Release " + r.tag));
  }

  function fillFromIndex(root, idx) {
    var ver = $(root, "firmwareVersion");
    ver.innerHTML = "";
    root._releases = {};
    var groups = { idf: el("optgroup", { label: "New firmware (ESP-IDF)" }), legacy: el("optgroup", { label: "Legacy (Arduino, ESP32 only)" }) };
    idx.releases.forEach(function (r) {
      if (r.tag === "nightly" || !groups[r.kind]) return;
      root._releases[r.tag] = r;
      if (!Object.keys(r.manifests).length) return;
      groups[r.kind].appendChild(el("option", { value: r.tag }, r.tag));
    });
    ["idf", "legacy"].forEach(function (k) { if (groups[k].children.length) ver.appendChild(groups[k]); });
    var first = idx.releases.filter(function (r) { return root._releases[r.tag] && Object.keys(r.manifests).length; })[0];
    if (first) ver.value = first.tag;
    setManifest(root);
  }

  function fillFromApi(root) {  // no index.json yet: legacy releases that have releases/<tag>/manifest.json
    var ver = $(root, "firmwareVersion");
    $(root, "installNotice").style.display = "";
    $(root, "variantWrap").style.display = "none";
    fetch("https://api.github.com/repos/xyzroe/XZG/releases?per_page=100").then(function (r) {
      if (!r.ok) throw new Error("GitHub API HTTP " + r.status + (r.status === 403 ? " (rate limit, try again later)" : ""));
      return r.json();
    }).then(function (data) {
      ver.innerHTML = "";
      return Promise.all(data.filter(function (rel) { return rel.tag_name !== "nightly"; }).map(function (rel) {
        var url = RAW + rel.tag_name + "/manifest.json";
        return fetch(url, { method: "HEAD" }).then(function (h) { return h.ok ? [rel.tag_name, url] : null; }).catch(function () { return null; });
      }));
    }).then(function (list) {
      (list || []).filter(Boolean).forEach(function (x) { ver.appendChild(el("option", { value: x[1] }, x[0] + " (legacy)")); });
      $(root, "variantWrap").style.display = "none";
      setManifest(root);
    }).catch(function (e) {
      console.error("installer: releases", e);
      ver.innerHTML = "";
      ver.appendChild(el("option", { value: "" }, "release list not available"));
      $(root, "installInfo").textContent = "Could not load the release list: " + e.message;
    });
  }

  function status(root, id, text, cls) { var s = $(root, id); s.textContent = text || ""; s.className = "xzg-status " + (cls || ""); s.style.display = text ? "" : "none"; return s; }
  function busy(root, on) { ["detectBoard", "findDevice"].forEach(function (i) { var b = $(root, i); if (b) b.disabled = on; }); }

  /* 1. Board detection (read-only). The port is closed afterwards so ESP Web Tools can open it. */
  function detectBoard(root) {
    var transport, port;
    busy(root, true);
    status(root, "detectInfo", "Select the serial port of the board…");
    navigator.serial.requestPort().then(function (p) {
      port = p;
      status(root, "detectInfo", "Connecting to the ROM bootloader (the board resets)…");
      return import(ESPTOOL);
    }).then(function (E) {
      transport = new E.Transport(port, false);
      var quiet = { clean: function () {}, writeLine: function () {}, write: function () {} };
      var loader = new E.ESPLoader({ transport: transport, baudrate: 115200, romBaudrate: 115200, terminal: quiet });
      return loader.main().then(function () { return D.detect(loader, { readTable: true }); })
        .then(function (det) { return loader.after("hard_reset").catch(function () {}).then(function () { return det; }); });
    }).then(function (det) {
      root._det = det;
      root._port = port;
      root._userVariant = null;
      var t = det.description || det.chipName;
      t += " · flash " + (det.flashMB ? det.flashMB + " MB" : "?") + (det.psramMB ? " · PSRAM " + det.psramMB + " MB" + (det.psramOctal ? " octal" : "") : "");
      if (det.tableMB) t += " · installed partition table " + det.tableMB + " MB";
      if (det.deviceId) t += " · device " + det.deviceId;
      status(root, "detectInfo", t, "ok");
      setManifest(root);
    }).catch(function (e) {
      if (e && e.name === "NotFoundError") { status(root, "detectInfo", ""); return; }  // picker cancelled
      console.error("installer: detect", e);
      status(root, "detectInfo", "Detection failed: " + (e && e.message || e) + ". Hold BOOT while plugging in the board and try again, or pick the variant by hand.", "err");
    }).then(function () {
      var done = function () { busy(root, false); };
      return (transport ? transport.disconnect().catch(function () {}) : Promise.resolve()).then(done, done);
    });
  }

  /* 2. Boot log after a reset: IP / device ID / mDNS. port: a granted SerialPort (the one ESP Web Tools or detection used). */
  function findDevice(root, port) {
    var out = $(root, "deviceInfo"), links = $(root, "deviceLinks"), text = "", reader, timer, dec = new TextDecoder();
    var pp = port ? Promise.resolve(port) : navigator.serial.getPorts().then(function (ps) { return ps.length === 1 ? ps[0] : navigator.serial.requestPort(); });
    busy(root, true);
    links.innerHTML = "";
    return pp.then(function (p) {
      port = p;
      root._port = p;
      return port.open({ baudRate: 115200 });
    }).then(function () {
      status(root, "deviceInfo", "Restarting the board and reading its boot log (up to " + LISTEN_S + " s)…");
      // RTS = EN low with IO0 high (DTR off): normal boot, same as esptool --after hard-reset
      return port.setSignals({ dataTerminalReady: false, requestToSend: true })
        .then(function () { return new Promise(function (ok) { setTimeout(ok, 120); }); })
        .then(function () { return port.setSignals({ dataTerminalReady: false, requestToSend: false }); });
    }).then(function () {
      reader = port.readable.getReader();
      var end = Date.now() + LISTEN_S * 1000, found = 0;
      timer = setTimeout(function () { reader.cancel().catch(function () {}); }, LISTEN_S * 1000);
      function pump() {
        return reader.read().then(function (r) {
          if (r.done) return;
          text += dec.decode(r.value, { stream: true });
          var i = D.parseBootLog(text);
          if (i.ip || i.ap) { if (!found) found = Date.now(); if (Date.now() - found > 1500 || (i.ip && i.mdns && i.deviceId)) return; }
          if (Date.now() < end) return pump();
        });
      }
      return pump();
    }).then(function () { return D.parseBootLog(text); }, function (e) {
      if (e && e.name === "NotFoundError") return null;
      throw e;
    }).then(function (info) {
      if (!info) { status(root, "deviceInfo", ""); return; }
      if (!info.deviceId && root._det && root._det.deviceId) info.deviceId = root._det.deviceId;  // fallback: derived from the MAC
      showDevice(root, info, text.length);
    }).catch(function (e) {
      console.error("installer: boot log", e);
      status(root, "deviceInfo", "Could not read the boot log: " + (e && e.message || e) + ". Close other serial monitors and try again.", "err");
    }).then(function () {
      clearTimeout(timer);
      var rel = function () { try { reader && reader.releaseLock(); } catch (e) {} return port ? port.close().catch(function () {}) : null; };
      return Promise.resolve(reader && reader.cancel().catch(function () {})).then(rel).then(function () { busy(root, false); });
    });
  }

  function showDevice(root, info, bytes) {
    var links = $(root, "deviceLinks"), urls = D.deviceUrls(info);
    root._device = info;
    if (info.ip) status(root, "deviceInfo", (info.deviceId ? info.deviceId + " is up" : "Device is up") + " via " + info.iface + ".", "ok");
    else if (!bytes) status(root, "deviceInfo", "The board printed nothing after the reset. Press its RESET button and use \"Find my device\" again, or look up the IP in your router.", "err");
    else {
      var s = status(root, "deviceInfo", "No IP address yet" + (info.ap ? ": the board opened its access point" + (info.apSsid ? " “" + info.apSsid + "”" : "") : " (no network configured, or a Wi-Fi-only board without credentials)") + ". ", "warn");
      s.appendChild(document.createTextNode("Join the access point " + (info.apSsid || (info.deviceId || "XZG-XXXX")) + " and open http://192.168.4.1/ (captive portal), see "));
      s.appendChild(el("a", { href: root.dataset.firstBoot || "../quick-start/#2-first-boot" }, "Quick start: first boot"));
      s.appendChild(document.createTextNode("."));
    }
    urls.forEach(function (u, i) {
      var a = el("a", { href: u.url, target: "_blank", rel: "noopener", class: "md-button" + (i ? "" : " md-button--primary") }, "Open device page (" + u.label + ")");
      links.appendChild(a);
    });
  }

  /* ESP Web Tools appends <ewt-install-dialog> to <body>; when it closes after state "finished", look for the device. */
  function watchDialog(root) {
    if (window._xzgDlgObs) return;
    window._xzgDlgObs = new MutationObserver(function (ms) {
      ms.forEach(function (m) {
        m.addedNodes.forEach(function (n) {
          if (n.localName !== "ewt-install-dialog") return;
          n.addEventListener("closed", function () {
            var r = document.getElementById("xzgInstaller"), st = n._installState && n._installState.state;
            if (!r || st !== "finished") return;
            setTimeout(function () { findDevice(r, n.port); }, 300);  // ESP Web Tools closes the port on "closed" first
          }, { once: true });
        });
      });
    });
    window._xzgDlgObs.observe(document.body, { childList: true });
  }

  function init() {
    var root = document.getElementById("xzgInstaller");
    if (!root || root.dataset.ready) return;  // other page, or already initialised (instant navigation)
    root.dataset.ready = "1";
    window.xzgInstallerIndexUrl = INDEX;
    var serial = "serial" in navigator;
    $(root, "noSerial").style.display = serial ? "none" : "";
    $(root, "smartTools").style.display = serial ? "" : "none";
    $(root, "findDevice").style.display = serial ? "" : "none";
    if (!customElements.get("esp-web-install-button")) import(EWT).catch(function (e) { console.error("installer: esp-web-tools", e); });
    $(root, "firmwareVersion").addEventListener("change", function () { setManifest(root); });
    $(root, "firmwareVariant").addEventListener("change", function () { root._userVariant = $(root, "firmwareVariant").value; setManifest(root); });
    if (serial) {
      $(root, "detectBoard").addEventListener("click", function () { detectBoard(root); });
      $(root, "findDevice").addEventListener("click", function () { findDevice(root, root._port); });
      watchDialog(root);
    }
    var help = $(root, "serialHelpLink");
    if (help) help.addEventListener("click", function () { $(root, "serialHelp").style.display = ""; });
    fetch(INDEX, { cache: "no-cache" }).then(function (r) { if (!r.ok) throw new Error("HTTP " + r.status); return r.json(); })
      .then(function (idx) { fillFromIndex(root, idx); })
      .catch(function () { fillFromApi(root); });
  }

  // test hook (headless page tests): pure functions + a way to inject detection/boot-log results without hardware
  window.xzgInstaller = { setDetection: function (det) { var r = document.getElementById("xzgInstaller"); r._det = det; r._userVariant = null; setManifest(r); },
                          showDevice: function (info) { showDevice(document.getElementById("xzgInstaller"), info, 1); } };
  if (typeof document$ !== "undefined") document$.subscribe(init); else document.addEventListener("DOMContentLoaded", init);
  if (document.readyState !== "loading") init();
})();
