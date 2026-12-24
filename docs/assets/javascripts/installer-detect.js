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

  /* Board facts from an esptool-js ESPLoader that already ran main() (ROM or stub). readTable = also read the installed
   * partition table (0x8000, 3 KB; needs the stub). Every step is optional: a failure leaves the field empty. */
  async function detect(loader, opts) {
    opts = opts || {};
    var chip = loader.chip, r = { chipName: chip.CHIP_NAME, chip: chipKey(chip.CHIP_NAME) };
    try { r.description = await chip.getChipDescription(loader); } catch (e) { /* secure download mode */ }
    try { r.features = String(await chip.getChipFeatures(loader)); } catch (e) { r.features = ""; }
    try { r.mac = await chip.readMac(loader); } catch (e) { r.mac = null; }
    try { r.flashId = await loader.readFlashId(); r.flashMB = flashMBFromId(r.flashId); } catch (e) { r.flashMB = 0; }
    r.psramMB = 0;
    r.psramOctal = false;
    if (r.chip === "esp32s3" && chip.getPsramCap) {
      try {
        var cap = await chip.getPsramCap(loader);  // eFuse PSRAM_CAP: 1 = 8 MB (ESP32-S3R8, octal), 2 = 2 MB (S3R2, quad)
        if (cap === 1) { r.psramMB = 8; r.psramOctal = true; } else if (cap === 2) r.psramMB = 2;
      } catch (e) { /* keep 0 = none / unknown */ }
    }
    var m = /PSRAM\s*(\d+)\s*MB/i.exec(r.features || "");  // ESP32-D0WDR2 / PICO-V3-02 etc.: in-package quad PSRAM
    if (!r.psramMB && m) r.psramMB = +m[1];
    if (opts.readTable && loader.IS_STUB) {
      try { r.tableMB = tableMB(await loader.readFlash(0x8000, 0xc00)); } catch (e) { r.tableMB = 0; }
    }
    r.deviceId = deviceId(r.mac);
    r.ethMac = ethMac(r.mac);
    return r;
  }

  var ORDER = function (k) {
    var m = /^(esp32s?3?)-(\d+)mb(-octal)?$/.exec(k) || [k, k, 0, ""];
    return [m[1] === "esp32" ? 0 : 1, +m[2], m[3] ? 1 : 0];
  };
  function sortVariants(keys) {
    return keys.slice().sort(function (a, b) { var x = ORDER(a), y = ORDER(b); return x[0] - y[0] || x[1] - y[1] || x[2] - y[2]; });
  }

  /* Variant for a CLEAN install (the web installer erases the whole flash, so the new partition table is the variant's):
   * chip family + the flash chip size (largest table that fits: 4/8/16 MB) + "-octal" for octal PSRAM on ESP32-S3.
   * keys = variants of the chosen release. Legacy releases: one image per chip family ("esp32").
   * Returns {variant, reason, ok}; ok=false = nothing fits (wrong chip, flash < 4 MB) -> the user must decide. */
  function pickVariant(det, keys) {
    keys = keys || [];
    if (!det || !det.chip) return { variant: null, ok: false, reason: "chip " + (det && det.chipName || "?") + " is not supported by XZG" };
    if (keys.indexOf(det.chip) >= 0) return { variant: det.chip, ok: true, reason: det.chipName };  // legacy: per chip only
    var sizes = [16, 8, 4].filter(function (s) { return !det.flashMB || det.flashMB >= s; });
    if (det.flashMB && det.flashMB < 4) return { variant: null, ok: false, reason: det.flashMB + " MB flash is too small (4 MB minimum)" };
    for (var i = 0; i < sizes.length; i++) {
      var base = det.chip + "-" + sizes[i] + "mb";
      var cand = det.chip === "esp32s3" && det.psramOctal ? [base + "-octal", base] : [base];
      for (var j = 0; j < cand.length; j++) {
        if (keys.indexOf(cand[j]) >= 0) {
          var why = det.chipName + ", " + (det.flashMB ? det.flashMB + " MB flash" : "flash size unknown") +
            (det.psramMB ? ", PSRAM " + det.psramMB + " MB" + (det.psramOctal ? " octal" : "") : "");
          if (det.psramOctal && !/-octal$/.test(cand[j])) why += " (no octal build in this release)";
          if (det.flashMB > sizes[i]) why += " (largest build: " + sizes[i] + " MB)";
          return { variant: cand[j], ok: true, reason: why };
        }
      }
    }
    return { variant: null, ok: false, reason: "this release has no build for " + det.chipName };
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
           deviceId: deviceId, detect: detect, sortVariants: sortVariants, pickVariant: pickVariant, parseBootLog: parseBootLog,
           normBase: normBase, rebase: rebase, deviceUrls: deviceUrls };
});
