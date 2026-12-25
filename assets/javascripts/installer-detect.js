/* XZG web installer: pure logic shared by the page (installer.js) and the hardware tests (Node + esptool-js on real boards).
 * No DOM, no network, no dependencies: board detection from an esptool-js ESPLoader, variant choice, device ID, boot log parser,
 * installer base URL handling. Nothing here sends data anywhere. */
(function (root, factory) {
  if (typeof module === "object" && module.exports) module.exports = factory();
  else root.XZGDetect = factory();
})(typeof self !== "undefined" ? self : this, function () {
  "use strict";
  var RAW_INSTALLER = "https://raw.githubusercontent.com/xyzroe/XZG/installer/";

  // "ESP32-S3 (QFN56) (revision v0.2)" / CHIP_NAME "ESP32-S3" -> "esp32s3"; null for chips XZG has no build for
  function chipKey(name) {
    var n = String(name || "").toUpperCase().replace(/\s.*$/, "").replace(/[^A-Z0-9]/g, "");
    return { ESP32: "esp32", ESP32S3: "esp32s3" }[n] || null;
  }

  // SPI flash JEDEC id (esptool readFlashId): byte 2 = log2(size); 0x16 = 4 MB, 0x17 = 8 MB, 0x18 = 16 MB, 0x19 = 32 MB ...
  function flashMBFromId(id) {
    var b = (id >> 16) & 0xff;
    if (b >= 0x12 && b <= 0x1a) return Math.pow(2, b) / 1048576;  // 0x12 = 256 KB
    if (b >= 0x32 && b <= 0x3a) return Math.pow(2, b - 0x20) / 1048576;  // some vendors (e.g. XMC/ISSI 0x39 = 32 MB)
    return 0;
  }

  // ESP-IDF partition table at 0x8000 (32-byte entries, magic 0x50AA): end of the last partition in MB (rounded up to 4/8/16)
  function tableMB(buf) {
    if (!buf || buf.length < 32) return 0;
    var end = 0;
    for (var o = 0; o + 32 <= buf.length; o += 32) {
      if (buf[o] !== 0xaa || buf[o + 1] !== 0x50) break;
      var off = buf[o + 4] | (buf[o + 5] << 8) | (buf[o + 6] << 16) | (buf[o + 7] << 24 >>> 0);
      var size = buf[o + 8] | (buf[o + 9] << 8) | (buf[o + 10] << 16) | (buf[o + 11] << 24 >>> 0);
      end = Math.max(end, (off >>> 0) + (size >>> 0));
    }
    if (!end) return 0;
    var mb = end / 1048576;
    return mb <= 4 ? 4 : mb <= 8 ? 8 : mb <= 16 ? 16 : Math.ceil(mb);
  }

  // ESP-IDF esp_read_mac(ESP_MAC_ETH) with 4 universal MACs (default on ESP32 and ESP32-S3, XZG keeps it): base MAC with the
  // last byte + 3 (uint8, no carry). The firmware names itself XZG-<mac[4]><mac[5]> of that MAC (main.c make_device_id).
  function ethMac(baseMac) {
    var b = String(baseMac || "").split(":").map(function (x) { return parseInt(x, 16); });
    if (b.length !== 6 || b.some(isNaN)) return null;
    b[5] = (b[5] + 3) & 0xff;
    return b.map(function (x) { return (x < 16 ? "0" : "") + x.toString(16); }).join(":");
  }
  function deviceId(baseMac) {
    var m = ethMac(baseMac);
    if (!m) return null;
    var p = m.split(":");
    return "XZG-" + (p[4] + p[5]).toUpperCase();
  }

  /* esptool-js (0.8.0) names ESP32 packages above 6 "Unknown ESP32" and reports no PSRAM for them. Fallback per Python esptool
   * (esp32.py): package 7 = ESP32-D0WDR2-V3 with 2 MB in-package PSRAM (e.g. SONOFF Dongle Max). word3 = eFuse BLK0 word 3. */
  function esp32Pkg(word3) {
    var pkg = ((word3 >>> 9) & 7) + (((word3 >>> 2) & 1) << 3);
    return pkg === 7 ? { pkg: 7, name: "ESP32-D0WDR2-V3", psramMB: 2 } : { pkg: pkg, name: null, psramMB: pkg === 6 ? 2 : 0 };
  }

  /* Board facts from an esptool-js ESPLoader that already ran main() (ROM or stub). readTable = also read the installed
   * partition table (0x8000, 3 KB; needs the stub). Every step is optional: a failure leaves the field empty.
   * cores = 1 for ESP32-SOLO-1 / S0WD (eFuse DISABLE_APP_CPU), 0 = could not be read.
   * certain = chip family, flash size, (ESP32) number of cores and (S3) PSRAM type were all read, so a variant may be preselected. */
  async function detect(loader, opts) {
    opts = opts || {};
    var chip = loader.chip, r = { chipName: chip.CHIP_NAME, chip: chipKey(chip.CHIP_NAME) };
    try { r.description = await chip.getChipDescription(loader); } catch (e) { /* secure download mode */ }
    try { r.features = String(await chip.getChipFeatures(loader)); } catch (e) { r.features = ""; }
    try { r.mac = await chip.readMac(loader); } catch (e) { r.mac = null; }
    try { r.flashId = await loader.readFlashId(); r.flashMB = flashMBFromId(r.flashId); } catch (e) { r.flashMB = 0; }
    r.psramMB = 0;
    r.psramOctal = false;
    r.psramKnown = r.chip === "esp32";  // ESP32: quad PSRAM only, never relevant for the variant
    r.cores = r.chip === "esp32s3" ? 2 : 0;
    if (r.chip === "esp32") {
      try {
        var w3 = (await loader.readReg(0x3ff5a000 + 12)) >>> 0;  // EFUSE_BLK0_RDATA3, bit 0 = the second core is disabled
        if (w3 !== 0xffffffff) r.cores = w3 & 1 ? 1 : 2;
      } catch (e) { /* unknown: no preselection */ }
    }
    if (r.chip === "esp32" && /unknown/i.test(r.description || "")) {
      try {
        var p = esp32Pkg((await loader.readReg(0x3ff5a000 + 12)) >>> 0);  // EFUSE_BLK0_RDATA3
        if (p.name) r.description = r.description.replace(/unknown esp32/i, p.name);
        r.psramMB = p.psramMB;
      } catch (e) { /* keep the esptool-js text */ }
    }
    if (r.chip === "esp32s3" && chip.getPsramCap) {
      try {
        var cap = await chip.getPsramCap(loader);  // eFuse PSRAM_CAP: 0 = none, 1 = 8 MB (ESP32-S3R8, octal), 2 = 2 MB (S3R2, quad)
        if (cap === 1) { r.psramMB = 8; r.psramOctal = true; } else if (cap === 2) r.psramMB = 2;
        r.psramKnown = true;
      } catch (e) { /* unknown: no preselection */ }
    }
    var m = /PSRAM\s*(\d+)\s*MB/i.exec(r.features || "");
    if (!r.psramMB && m) r.psramMB = +m[1];
    if (opts.readTable && loader.IS_STUB) {
      try { r.tableMB = tableMB(await loader.readFlash(0x8000, 0xc00)); } catch (e) { r.tableMB = 0; }
    }
    r.deviceId = deviceId(r.mac);
    r.ethMac = ethMac(r.mac);
    r.certain = !!(r.chip && r.flashMB && r.psramKnown && r.cores);
    return r;
  }

  var ORDER = function (k) {
    var m = /^(esp32s?3?)-(\d+)mb(-octal|-solo)?$/.exec(k) || [k, k, 0, ""];
    return [m[1] === "esp32" ? 0 : 1, +m[2], m[3] ? 1 : 0];
  };
  function sortVariants(keys) {
    return keys.slice().sort(function (a, b) { var x = ORDER(a), y = ORDER(b); return x[0] - y[0] || x[1] - y[1] || x[2] - y[2]; });
  }

  // "esp32s3-16mb-octal" -> {chip:"esp32s3", flashMB:16, octal:true}; "esp32-4mb-solo" -> solo:true (one CPU core); legacy "esp32" -> {chip:"esp32", flashMB:0}
  function parseVariant(k) {
    var m = /^(esp32(?:s3)?)(?:-(\d+)mb)?(-octal|-solo)?$/.exec(String(k || ""));
    return m ? { chip: m[1], flashMB: m[2] ? +m[2] : 0, octal: m[3] === "-octal", solo: m[3] === "-solo" } : null;
  }

  /* Variant for a CLEAN install: chip family + largest table that fits the flash chip (4/8/16 MB) + "-octal" for octal PSRAM
   * on ESP32-S3, "-solo" for an ESP32 with one CPU core. keys = variants of the chosen release (legacy: one image per chip family, "esp32").
   * Returns {variant, ok, reason}. ok=false: no safe choice (unsupported chip, flash < 4 MB or unknown, PSRAM type or number of cores unknown,
   * no build) -> nothing is preselected, the user must decide. */
  function pickVariant(det, keys) {
    keys = keys || [];
    if (!det || !det.chip) return { variant: null, ok: false, reason: (det && det.chipName || "This chip") + " is not supported by XZG (ESP32 and ESP32-S3 only)" };
    if (keys.indexOf(det.chip) >= 0) return { variant: det.chip, ok: true, reason: det.chipName };  // legacy: per chip only
    if (!det.flashMB) return { variant: null, ok: false, reason: "the flash size could not be read" };
    if (det.flashMB < 4) return { variant: null, ok: false, reason: det.flashMB + " MB flash is too small (4 MB minimum)" };
    if (det.chip === "esp32s3" && !det.psramKnown) return { variant: null, ok: false, reason: "the PSRAM type (quad or octal) could not be read" };
    if (det.chip === "esp32" && !det.cores) return { variant: null, ok: false, reason: "the number of CPU cores could not be read" };
    var solo = det.chip === "esp32" && det.cores === 1;
    var sizes = [16, 8, 4].filter(function (s) { return det.flashMB >= s; });
    for (var i = 0; i < sizes.length; i++) {
      var k = det.chip + "-" + sizes[i] + "mb" + (det.psramOctal ? "-octal" : solo ? "-solo" : "");
      if (keys.indexOf(k) >= 0) {
        var why = det.flashMB + " MB flash" + (det.psramMB ? ", PSRAM " + det.psramMB + " MB " + (det.psramOctal ? "octal" : "quad") : "");
        if (solo) why += ", one CPU core";
        if (det.flashMB > sizes[i]) why += " (largest build: " + sizes[i] + " MB)";
        return { variant: k, ok: true, reason: why };
      }
    }
    return { variant: null, ok: false, reason: "this release has no build for " + det.chipName + (det.psramOctal ? " with octal PSRAM" : solo ? " with one CPU core (ESP32-SOLO-1)" : "") };
  }

  /* Can image `variant` run on the detected board? {level: "ok" | "warn" | "block", msg}. block = it would not boot (other chip,
   * partition table larger than the flash, octal build without octal PSRAM, quad build on octal PSRAM, build for another number of CPU cores). Without detection: ok. */
  function checkVariant(det, variant) {
    var v = parseVariant(variant);
    if (!det || !v) return { level: "ok", msg: "" };
    if (!det.chip) return { level: "block", msg: (det.chipName || "This chip") + " is not supported by XZG." };
    if (v.chip !== det.chip) return { level: "block", msg: variant + " is for " + (v.chip === "esp32" ? "ESP32" : "ESP32-S3") + ", the board is " + det.chipName + "." };
    if (v.flashMB && det.flashMB && v.flashMB > det.flashMB) return { level: "block", msg: variant + " needs " + v.flashMB + " MB flash, the board has " + det.flashMB + " MB." };
    if (det.chip === "esp32s3" && det.psramKnown && v.flashMB) {
      if (v.octal && !det.psramOctal) return { level: "block", msg: variant + " needs octal PSRAM (N8R8/N16R8), this board has " + (det.psramMB ? "quad PSRAM" : "no PSRAM") + "." };
      if (!v.octal && det.psramOctal) return { level: "block", msg: "This board has octal PSRAM: use an -octal build (a quad build does not start)." };
    }
    if (det.chip === "esp32" && v.flashMB) {
      if (v.solo && det.cores !== 1) return { level: "block", msg: variant + (det.cores ? " is only for the single-core ESP32-SOLO-1, this board has two cores." : " is only for the single-core ESP32-SOLO-1, and the number of CPU cores could not be read.") };
      if (!v.solo && det.cores === 1) return { level: "block", msg: "This board has one CPU core (ESP32-SOLO-1): use a -solo build (others do not start)." };
      if (!v.solo && !det.cores) return { level: "warn", msg: "Number of CPU cores unknown: this build does not start on an ESP32-SOLO-1." };
    }
    if (det.chip === "esp32" && !v.flashMB && det.cores === 1) return { level: "warn", msg: "This board has one CPU core: old releases after 20240914 do not start on it." };
    if (v.flashMB && det.flashMB > v.flashMB) return { level: "warn", msg: variant + " uses only " + v.flashMB + " of " + det.flashMB + " MB flash." };
    if (v.flashMB && !det.flashMB) return { level: "warn", msg: "Flash size unknown: make sure the board has at least " + v.flashMB + " MB." };
    return { level: "ok", msg: "" };
  }

  // MD5 (hex) of a Uint8Array: esptool-js compares it with the flash after every part (stub FLASH_MD5).
  function md5(d) {
    var K = [], S = [7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21], i;
    for (i = 0; i < 64; i++) K[i] = Math.floor(Math.abs(Math.sin(i + 1)) * 4294967296) >>> 0;
    var n = d.length, words = ((n + 8) >>> 6) + 1, w = new Uint32Array(words * 16);
    for (i = 0; i < n; i++) w[i >> 2] |= d[i] << ((i % 4) * 8);
    w[n >> 2] |= 0x80 << ((n % 4) * 8);
    w[words * 16 - 2] = (n * 8) >>> 0;
    w[words * 16 - 1] = Math.floor(n / 536870912) >>> 0;
    var a0 = 0x67452301, b0 = 0xefcdab89, c0 = 0x98badcfe, d0 = 0x10325476;
    for (var o = 0; o < w.length; o += 16) {
      var A = a0, B = b0, C = c0, D = d0;
      for (i = 0; i < 64; i++) {
        var F, g, r = Math.floor(i / 16);
        if (r === 0) { F = (B & C) | (~B & D); g = i; } else if (r === 1) { F = (D & B) | (~D & C); g = (5 * i + 1) % 16; }
        else if (r === 2) { F = B ^ C ^ D; g = (3 * i + 5) % 16; } else { F = C ^ (B | ~D); g = (7 * i) % 16; }
        F = (F + A + K[i] + w[o + g]) >>> 0;
        A = D; D = C; C = B;
        var sh = S[r * 4 + (i % 4)];
        B = (B + ((F << sh) | (F >>> (32 - sh)))) >>> 0;
      }
      a0 = (a0 + A) >>> 0; b0 = (b0 + B) >>> 0; c0 = (c0 + C) >>> 0; d0 = (d0 + D) >>> 0;
    }
    return [a0, b0, c0, d0].map(function (x) { var h = ""; for (var j = 0; j < 4; j++) h += ((x >>> (j * 8)) & 255).toString(16).padStart(2, "0"); return h; }).join("");
  }

  /* Connect to the ROM bootloader through a granted Web Serial port (or the Node test shim). E = esptool-js module.
   * Tries the fast baud rate first, then 115200 (some USB-UART bridges/cables fail at 460800). The reset sequence is chosen by
   * esptool-js from the USB id: USB-Serial-JTAG (ESP32-S3 native USB, 303a:1001) or classic RTS/DTR (CH340, CP210x, FTDI).
   * o.onTry(n, baud) reports progress. Resolves {loader, transport, baud}; rejects with the last error. */
  async function connect(E, port, o) {
    o = o || {};
    var quiet = { clean: function () {}, writeLine: function () {}, write: function () {} };
    var bauds = o.bauds || [460800, 115200], last;
    for (var i = 0; i < bauds.length; i++) {
      if (o.onTry) o.onTry(i + 1, bauds[i]);
      var transport = new E.Transport(port, false);
      var loader = new E.ESPLoader({ transport: transport, baudrate: bauds[i], romBaudrate: 115200, terminal: o.terminal || quiet });
      // USB-Serial-JTAG (ESP32-S3 native USB): the stub upload in 6 KB RAM blocks stalled 30 s on the test S3; 2 KB blocks
      // (esptool's USB_RAM_BLOCK) take 1.7 s
      var info = port.getInfo ? port.getInfo() : {};
      if (info.usbVendorId === 0x303a) loader.ESP_RAM_BLOCK = 0x800;
      try {
        await loader.main(o.mode || "default_reset");
        // same on USB-Serial-JTAG for the stub's flash blocks: 16 KB blocks stalled the first write on the test S3
        if (info.usbVendorId === 0x303a) loader.FLASH_WRITE_SIZE = 0x800;
        return { loader: loader, transport: transport, baud: bauds[i] };
      } catch (e) {
        last = e;
        try { await transport.disconnect(); } catch (x) { /* already closed */ }
        if (/Failed to connect/i.test(e && e.message || "") && i === 0 && !o.retryNoAnswer) break;  // nobody answered: a slower baud will not help
      }
    }
    throw last;
  }

  /* Write a release to the board. parts = [{offset, data: Uint8Array, name}] (manifest order); o.eraseAll = clean install;
   * o.onProgress(fraction 0..1, partIndex) and o.onPhase("erase" | "write" | "verify") for the UI. Every part is verified
   * with MD5 by the stub (esptool-js calculateMD5Hash). The board is left in the stub: the caller resets it. */
  async function install(loader, parts, o) {
    o = o || {};
    var total = parts.reduce(function (a, p) { return a + p.data.length; }, 0), done = 0;
    if (o.eraseAll) { if (o.onPhase) o.onPhase("erase"); await loader.eraseFlash(); }
    if (o.onPhase) o.onPhase("write");
    var sizes = parts.map(function (p) { return p.data.length; });
    await loader.writeFlash({
      fileArray: parts.map(function (p) { return { data: p.data, address: p.offset }; }),
      flashMode: "keep", flashFreq: "keep", flashSize: "keep", eraseAll: false, compress: true,
      reportProgress: function (i, written, len) {
        var before = sizes.slice(0, i).reduce(function (a, b) { return a + b; }, 0);
        done = before + (len ? sizes[i] * written / len : 0);
        if (o.onProgress) o.onProgress(total ? done / total : 1, i);
      },
      calculateMD5Hash: md5
    });
    if (o.onProgress) o.onProgress(1, parts.length - 1);
  }

  /* The build of a manifest that matches the detected chip ("ESP32" / "ESP32-S3", ESP Web Tools chipFamily). */
  function manifestBuild(manifest, det) {
    var fam = det && det.chip === "esp32s3" ? "ESP32-S3" : "ESP32";
    return (manifest.builds || []).filter(function (b) { return b.chipFamily === fam; })[0] || null;
  }

  /* Boot log after the reset (115200 baud, ESP-IDF INFO level; ESP32: UART0 via the USB-UART chip, ESP32-S3: USB-Serial-JTAG).
   * Lines used (firmware main/, checked on real boot logs of an ESP32 and an ESP32-S3 board):
   *   W (..) main: XZG-4F17 started                   -> device ID / hostname (main.c; also when renamed by the user)
   *   I (..) got_ip_event_handler: ip 192.0.2.10 gw .. -> Ethernet IP (eth.c)
   *   I (..) wifi_event_handler: IP 192.0.2.11        -> Wi-Fi station IP (wifi.c)
   *   I (..) esp_netif_handlers: eth ip: 192.0.2.10,  -> generic ESP-IDF line (fallback; "sta ip:" for Wi-Fi)
   *   I (..) net_mdns_start: mDNS: XZG-4F17.local     -> mDNS name
   *   W (..) ...: AP 'XZG-4F17' up, 192.168.4.1       -> fallback access point (no network configured / reachable)
   *   W (..) ...: No network after 30 s               -> the AP is about to start
   * ANSI colour codes are stripped. Returns {deviceId, ip, iface, mdns, ap, apSsid, noNetwork}. */
  function parseBootLog(text) {
    var t = String(text || "").replace(/\x1b\[[0-9;]*m/g, "");
    var r = { deviceId: null, ip: null, iface: null, mdns: null, ap: false, apSsid: null, noNetwork: false };
    var IP = "((?:25[0-5]|2[0-4]\\d|1?\\d?\\d)(?:\\.(?:25[0-5]|2[0-4]\\d|1?\\d?\\d)){3})";
    var ok = function (ip) { return ip && ip !== "0.0.0.0" && !/^127\./.test(ip); };
    t.split(/\r?\n/).forEach(function (l) {
      var m;
      if ((m = /\bmain: (\S+) started\b/.exec(l))) r.deviceId = m[1];
      if ((m = new RegExp("\\bip " + IP + " gw ").exec(l)) && ok(m[1])) { r.ip = m[1]; r.iface = "Ethernet"; }
      else if ((m = new RegExp(": IP " + IP + "\\s*$").exec(l)) && ok(m[1])) { r.ip = m[1]; r.iface = "Wi-Fi"; }
      else if (!r.ip && (m = new RegExp("\\b(sta|eth) ip: " + IP).exec(l)) && ok(m[2])) { r.ip = m[2]; r.iface = m[1] === "eth" ? "Ethernet" : "Wi-Fi"; }
      if ((m = /mDNS: ([\w.-]+\.local)\b/.exec(l))) r.mdns = m[1];
      if ((m = /\bAP '([^']*)' up\b/.exec(l))) { r.ap = true; r.apSsid = m[1]; }
      if (/\bNo network after\b/.test(l)) r.noNetwork = true;
    });
    return r;
  }

  /* Installer base URL (index.json + per-variant manifests). Default: the `installer` branch on raw.githubusercontent.com.
   * Test override (?installer=<base>) is applied by the page only on localhost. rebase() maps the absolute raw URLs that
   * index.json contains onto another base so a local snapshot can be served by any static server. */
  function normBase(b) { return b ? (/\/$/.test(b) ? b : b + "/") : RAW_INSTALLER; }
  function rebase(url, base) {
    base = normBase(base);
    return base !== RAW_INSTALLER && url && url.indexOf(RAW_INSTALLER) === 0 ? base + url.slice(RAW_INSTALLER.length) : url;
  }
  function deviceUrls(info) {
    var u = [];
    if (info && info.ip) u.push({ label: info.ip, url: "http://" + info.ip + "/" });
    var host = info && (info.mdns || (info.deviceId && info.deviceId + ".local"));
    if (host) u.push({ label: host, url: "http://" + host.toLowerCase() + "/" });
    return u;
  }

  return { RAW_INSTALLER: RAW_INSTALLER, chipKey: chipKey, flashMBFromId: flashMBFromId, tableMB: tableMB, ethMac: ethMac,
           deviceId: deviceId, esp32Pkg: esp32Pkg, detect: detect, sortVariants: sortVariants, parseVariant: parseVariant,
           pickVariant: pickVariant, checkVariant: checkVariant, md5: md5, connect: connect, install: install,
           manifestBuild: manifestBuild, parseBootLog: parseBootLog,
           normBase: normBase, rebase: rebase, deviceUrls: deviceUrls };
});
