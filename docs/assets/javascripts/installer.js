/* Web installer (docs/install.md). Release list from index.json on the `installer` branch (snapshot of every stable release,
 * rebuilt by the release workflow, tools/release/webinstall.py; legacy entries point at the `releases` branch): no GitHub API
 * (30-item page, 60 req/h limit). Fallback without index.json: the old API
 * listing, legacy manifests only. Runs on direct loads and after MkDocs instant navigation (document$), once per page. */
(function () {
  var RAW = "https://raw.githubusercontent.com/xyzroe/XZG/releases/";
  var EWT = "https://unpkg.com/esp-web-tools@10.5.2/dist/web/install-button.js?module";
  var INDEX = "https://raw.githubusercontent.com/xyzroe/XZG/installer/index.json";
  // local tests only (mkdocs serve): ?index=<url> is honoured on localhost, never on the public site
  if (/^(localhost|127\.0\.0\.1)$/.test(location.hostname)) {
    var q = new URLSearchParams(location.search).get("index");
    if (q) sessionStorage.setItem("xzgInstallerIndex", q);  // survives instant navigation in the test
    INDEX = sessionStorage.getItem("xzgInstallerIndex") || INDEX;
  }

  function el(tag, attrs, text) {
    var e = document.createElement(tag);
    Object.keys(attrs || {}).forEach(function (k) { e.setAttribute(k, attrs[k]); });
    if (text) e.textContent = text;
    return e;
  }

  function setManifest(root) {
    var ver = root.querySelector("#firmwareVersion"), vsel = root.querySelector("#firmwareVariant");
    var btn = root.querySelector("esp-web-install-button"), info = root.querySelector("#installInfo");
    var r = root._releases && root._releases[ver.value];
    if (!r) { btn.setAttribute("manifest", ver.value || ""); return; }  // fallback mode: value is the manifest URL
    var order = function (k) { var m = /^(esp32s?3?)-(\d+)mb(-octal)?$/.exec(k) || [k, k, 0, ""]; return [m[1] === "esp32" ? 0 : 1, +m[2], m[3] ? 1 : 0]; };
    var keys = Object.keys(r.manifests).sort(function (a, b) {  // esp32-4mb (most boards) first
      var x = order(a), y = order(b); return x[0] - y[0] || x[1] - y[1] || x[2] - y[2];
    });
    var wrap = root.querySelector("#variantWrap");
    if (r.kind === "legacy") {
      wrap.style.display = "none";
      btn.setAttribute("manifest", keys.length ? r.manifests[keys[0]].manifest : "");
      info.textContent = "Legacy Arduino firmware, ESP32 only.";
      return;
    }
    wrap.style.display = "";
    var keep = vsel.value;
    vsel.innerHTML = "";
    keys.forEach(function (k) { vsel.appendChild(el("option", { value: k }, k)); });
    if (keys.indexOf(keep) >= 0) vsel.value = keep;
    btn.setAttribute("manifest", keys.length ? r.manifests[vsel.value].manifest : "");
    info.textContent = "Clean install of " + vsel.value + ": the whole flash is erased first (settings and Zigbee data are lost). ";
    info.appendChild(el("a", { href: r.release, target: "_blank" }, "Release " + r.tag));
  }

  function fillFromIndex(root, idx) {
    var ver = root.querySelector("#firmwareVersion");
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
    var ver = root.querySelector("#firmwareVersion");
    root.querySelector("#installNotice").style.display = "";
    root.querySelector("#variantWrap").style.display = "none";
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
      root.querySelector("#variantWrap").style.display = "none";
      setManifest(root);
    }).catch(function (e) {
      console.error("installer: releases", e);
      ver.innerHTML = "";
      ver.appendChild(el("option", { value: "" }, "release list not available"));
      root.querySelector("#installInfo").textContent = "Could not load the release list: " + e.message;
    });
  }

  function init() {
    var root = document.getElementById("xzgInstaller");
    if (!root || root.dataset.ready) return;  // other page, or already initialised (instant navigation)
    root.dataset.ready = "1";
    if (!customElements.get("esp-web-install-button")) import(EWT).catch(function (e) { console.error("installer: esp-web-tools", e); });
    root.querySelector("#firmwareVersion").addEventListener("change", function () { setManifest(root); });
    root.querySelector("#firmwareVariant").addEventListener("change", function () { setManifest(root); });
    var help = root.querySelector("#serialHelpLink");
    if (help) help.addEventListener("click", function () { root.querySelector("#serialHelp").style.display = ""; });
    fetch(INDEX, { cache: "no-cache" }).then(function (r) { if (!r.ok) throw new Error("HTTP " + r.status); return r.json(); })
      .then(function (idx) { fillFromIndex(root, idx); })
      .catch(function () { fillFromApi(root); });
  }

  window.xzgInstallerIndexUrl = INDEX;
  if (typeof document$ !== "undefined") document$.subscribe(init); else document.addEventListener("DOMContentLoaded", init);
  if (document.readyState !== "loading") init();
})();
