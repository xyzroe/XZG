// Offline test of installer-detect.js (no hardware): boot logs captured from the test boards (IPs mapped to 192.0.2.x) and
// synthetic Wi-Fi / AP lines in the firmware's format, variant choice, device ID from the base MAC. usage: node parse_test.mjs
import { createRequire } from "module";
import { readFileSync } from "fs";
import assert from "assert/strict";
const D = createRequire(import.meta.url)("../../docs/assets/javascripts/installer-detect.js");
const f = n => readFileSync(new URL("fixtures/" + n, import.meta.url), "latin1");
let r = D.parseBootLog(f("boot-87.log"));  // ESP32 Olizig, UART0 via CH340, Ethernet DHCP
assert.deepEqual([r.deviceId, r.ip, r.iface, r.mdns, r.ap], ["XZG-4F17", "192.0.2.87", "Ethernet", "XZG-4F17.local", false]);
r = D.parseBootLog(f("boot-80.log"));  // ESP32-S3, USB-Serial-JTAG console, W5500 Ethernet
assert.deepEqual([r.deviceId, r.ip, r.iface, r.mdns], ["XZG-89F7", "192.0.2.80", "Ethernet", "XZG-89F7.local"]);
r = D.parseBootLog("\x1b[0;33mW (2779) main: XZG-AB12 started\x1b[0m\nI (5000) wifi_event_handler: IP 192.0.2.11\nI (5001) print_routing_table: Interface: lo0, IP: 127.0.0.1, GW: 127.0.0.1\n");
assert.deepEqual([r.deviceId, r.ip, r.iface], ["XZG-AB12", "192.0.2.11", "Wi-Fi"]);
r = D.parseBootLog("W (30000) wifi_ap_fallback: No network after 30 s\nW (30100) start_ap: AP 'XZG-AB12' up, 192.168.4.1\n");
assert.deepEqual([r.ip, r.ap, r.apSsid, r.noNetwork], [null, true, "XZG-AB12", true]);
assert.equal(D.deviceId("e0:5a:1b:65:4f:14"), "XZG-4F17");  // base MAC (eFuse) -> ETH MAC +3, as the firmware names itself
assert.equal(D.deviceId("44:7b:30:cd:89:fe"), "XZG-8901");  // last byte wraps without carry (esp_read_mac)
assert.equal(D.flashMBFromId(0x16405e), 4); assert.equal(D.flashMBFromId(0x174068), 8); assert.equal(D.flashMBFromId(0x184068), 16);
const K = ["esp32-4mb", "esp32-8mb", "esp32-16mb", "esp32s3-4mb", "esp32s3-8mb", "esp32s3-16mb", "esp32s3-8mb-octal", "esp32s3-16mb-octal"];
const v = d => D.pickVariant(d, K).variant;
assert.equal(v({ chip: "esp32", chipName: "ESP32", flashMB: 4 }), "esp32-4mb");
assert.equal(v({ chip: "esp32s3", chipName: "ESP32-S3", flashMB: 8, psramMB: 2, psramKnown: true }), "esp32s3-8mb");
assert.equal(v({ chip: "esp32s3", chipName: "ESP32-S3", flashMB: 16, psramMB: 8, psramOctal: true, psramKnown: true }), "esp32s3-16mb-octal");
assert.equal(v({ chip: "esp32", chipName: "ESP32", flashMB: 32 }), "esp32-16mb");
assert.equal(D.pickVariant({ chip: "esp32", chipName: "ESP32", flashMB: 2 }, K).ok, false);
assert.equal(D.pickVariant({ chip: null, chipName: "ESP32-C3" }, K).ok, false);
assert.equal(D.pickVariant({ chip: "esp32", chipName: "ESP32", flashMB: 4 }, ["esp32"]).variant, "esp32");  // legacy release
assert.equal(v({ chip: "esp32s3", chipName: "ESP32-S3", flashMB: 8 }), null);  // PSRAM type unknown: the user must choose
assert.equal(v({ chip: "esp32", chipName: "ESP32", flashMB: 0 }), null);  // flash size unknown: the user must choose
assert.equal(D.checkVariant({ chip: "esp32", chipName: "ESP32", flashMB: 4 }, "esp32-8mb").level, "block");
assert.equal(D.checkVariant({ chip: "esp32", chipName: "ESP32", flashMB: 4 }, "esp32s3-4mb").level, "block");
assert.equal(D.checkVariant({ chip: "esp32s3", chipName: "ESP32-S3", flashMB: 8, psramKnown: true }, "esp32s3-8mb-octal").level, "block");
assert.equal(D.checkVariant({ chip: "esp32s3", chipName: "ESP32-S3", flashMB: 16, psramKnown: true, psramOctal: true }, "esp32s3-16mb").level, "block");
assert.equal(D.checkVariant({ chip: "esp32", chipName: "ESP32", flashMB: 16 }, "esp32-4mb").level, "warn");
assert.deepEqual(D.esp32Pkg(7 << 9), { pkg: 7, name: "ESP32-D0WDR2-V3", psramMB: 2 });  // SONOFF Dongle Max eFuse
assert.equal(D.md5(new TextEncoder().encode("The quick brown fox jumps over the lazy dog")), "9e107d9d372bb6826bd81d3542a419d6");
assert.equal(D.rebase(D.RAW_INSTALLER + "x/m.json", "http://localhost:1/i"), "http://localhost:1/i/x/m.json");
console.log("parse_test: all pass");
