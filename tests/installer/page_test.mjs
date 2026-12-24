// Page proof (c): the built install page in an isolated headless Chrome (CDP, no npm packages) against a local installer/
// fixture (make_fixture.py). Checks: release list, default + detected variant (real detection results of the two test boards),
// manual override, manifest URL + blob manifest with rebased parts, legacy release, "Open device page" links, AP message,
// no-Web-Serial message, no JS errors; screenshots light/dark/mobile.
// usage: node page_test.mjs <page url ...?installer=<fixture base>> [screens dir]   (Chrome with --remote-debugging-port=9333)
import { writeFileSync, mkdirSync } from "fs";
const [url, shots] = process.argv.slice(2);
const list = await (await fetch("http://127.0.0.1:9333/json/list")).json();
const ws = new WebSocket(list.find(t => t.type === "page").webSocketDebuggerUrl);
await new Promise(r => (ws.onopen = r));
let id = 0; const pend = {}, errors = [];
ws.onmessage = m => {
  const d = JSON.parse(m.data);
  if (d.id && pend[d.id]) { pend[d.id](d); delete pend[d.id]; }
  if (d.method === "Runtime.exceptionThrown") errors.push(d.params.exceptionDetails.exception?.description || d.params.exceptionDetails.text);
  if (d.method === "Runtime.consoleAPICalled" && d.params.type === "error") errors.push(d.params.args.map(a => a.value || a.description).join(" "));
};
const send = (method, params = {}) => new Promise((ok, ko) => { const i = ++id; pend[i] = ok; ws.send(JSON.stringify({ id: i, method, params })); setTimeout(() => ko(new Error("timeout " + method)), 20000); });
const ev = async e => { const r = await send("Runtime.evaluate", { expression: e, awaitPromise: true, returnByValue: true }); if (r.result.exceptionDetails) throw new Error(JSON.stringify(r.result.exceptionDetails)); return r.result.result.value; };
const sleep = ms => new Promise(r => setTimeout(r, ms));
const until = async (e, ms = 15000) => { const t = Date.now(); while (Date.now() - t < ms) { if (await ev(e)) return; await sleep(200); } throw new Error("timeout waiting for " + e); };
let fails = 0; const check = (name, cond, got) => { console.log((cond ? "PASS " : "FAIL ") + name + (cond ? "" : " -> " + JSON.stringify(got))); if (!cond) fails++; };
const shot = async name => { if (!shots) return; await ev("document.querySelector('#xzgInstaller').scrollIntoView()"); await sleep(200); mkdirSync(shots, { recursive: true }); const r = await send("Page.captureScreenshot", { format: "png" }); writeFileSync(`${shots}/${name}.png`, Buffer.from(r.result.data, "base64")); };
await send("Page.enable"); await send("Runtime.enable");
const state = `JSON.stringify({ver: document.querySelector('#firmwareVersion').value, variant: document.querySelector('#firmwareVariant').value,
  variants: [...document.querySelectorAll('#firmwareVariant option')].map(o => o.value), manifest: document.querySelector('#xzgInstaller').dataset.manifest,
  btn: document.querySelector('esp-web-install-button').getAttribute('manifest'), info: document.querySelector('#installInfo').textContent,
  varHidden: document.querySelector('#variantWrap').style.display === 'none'})`;
const S = async () => JSON.parse(await ev(state));
const settle = async () => { await sleep(600); };
async function load(u, noSerial) {
  if (noSerial) await send("Page.addScriptToEvaluateOnNewDocument", { source: "delete Navigator.prototype.serial" });
  await send("Page.navigate", { url: u });
  await until("document.querySelector('#firmwareVersion') && document.querySelector('#firmwareVersion').options.length > 1 && !!document.querySelector('#xzgInstaller').dataset.manifest");
}
await send("Emulation.setDeviceMetricsOverride", { width: 1280, height: 1100, deviceScaleFactor: 1, mobile: false });
await load(url);
let s = await S();
check("release list from fixture index.json (idf + legacy)", s.ver === "20261228" && s.variants.length === 8, s);
check("no detection: esp32-4mb first", s.variant === "esp32-4mb" && /\/installer\/20261228\/manifest-esp32-4mb\.json$/.test(s.manifest) && s.manifest.startsWith("http://"), s);
check("test base -> blob: manifest for ESP Web Tools", s.btn.startsWith("blob:"), s.btn);
const parts = JSON.parse(await ev(`fetch(document.querySelector('esp-web-install-button').getAttribute('manifest')).then(r => r.text())`));
check("blob manifest parts rebased onto the fixture and reachable", parts.builds[0].parts.length === 6 && parts.builds[0].parts.every(p => p.path.startsWith(new URL(url).origin)), parts.builds[0].parts.map(p => p.path));
check("parts served", await ev(`Promise.all(${JSON.stringify(parts.builds[0].parts.map(p => p.path))}.map(u => fetch(u, {method:'HEAD'}).then(r => r.ok))).then(a => a.every(Boolean))`), "HEAD");
// real detection results (tests/installer/detect_hw.mjs on the test boards)
const B87 = { chipName: "ESP32", chip: "esp32", flashMB: 4, psramMB: 0, psramOctal: false, tableMB: 4, mac: "e0:5a:1b:65:4f:14", deviceId: "XZG-4F17" };
const B80 = { chipName: "ESP32-S3", chip: "esp32s3", flashMB: 8, psramMB: 2, psramOctal: false, tableMB: 8, mac: "44:7b:30:cd:89:f4", deviceId: "XZG-89F7" };
const N16R8 = { chipName: "ESP32-S3", chip: "esp32s3", flashMB: 16, psramMB: 8, psramOctal: true };
await ev(`xzgInstaller.setDetection(${JSON.stringify(B80)})`); await settle(); s = await S();
check(".80 detection -> esp32s3-8mb + manifest", s.variant === "esp32s3-8mb" && /manifest-esp32s3-8mb\.json$/.test(s.manifest) && /Detected: esp32s3-8mb/.test(s.info), s);
await shot("detected-esp32s3-light");
await ev(`xzgInstaller.setDetection(${JSON.stringify(N16R8)})`); await settle(); s = await S();
check("N16R8 (octal PSRAM) -> esp32s3-16mb-octal", s.variant === "esp32s3-16mb-octal" && /manifest-esp32s3-16mb-octal\.json$/.test(s.manifest), s);
await ev(`xzgInstaller.setDetection(${JSON.stringify(B87)})`); await settle(); s = await S();
check(".87 detection -> esp32-4mb", s.variant === "esp32-4mb" && /manifest-esp32-4mb\.json$/.test(s.manifest), s);
await ev(`(() => { const v = document.querySelector('#firmwareVariant'); v.value = 'esp32-16mb'; v.dispatchEvent(new Event('change')); })()`); await settle(); s = await S();
check("manual override wins", s.variant === "esp32-16mb" && /manifest-esp32-16mb\.json$/.test(s.manifest) && /you chose esp32-16mb/.test(s.info), s);
await ev(`(() => { const v = document.querySelector('#firmwareVersion'); v.value = '20250101'; v.dispatchEvent(new Event('change')); })()`); await settle(); s = await S();
check("legacy release: one manifest, variant hidden", s.varHidden && s.manifest === "https://raw.githubusercontent.com/xyzroe/XZG/releases/20250101/manifest.json", s);
await ev(`xzgInstaller.setDetection(${JSON.stringify(B80)})`); await settle(); s = await S();
check("legacy + ESP32-S3 board: warning", /no build for ESP32-S3/.test(s.info), s);
await ev(`(() => { const v = document.querySelector('#firmwareVersion'); v.value = '20261228'; v.dispatchEvent(new Event('change')); })()`); await settle();
await ev(`xzgInstaller.showDevice({deviceId: 'XZG-4F17', ip: '192.0.2.10', iface: 'Ethernet', mdns: 'XZG-4F17.local'})`);
const links = await ev(`JSON.stringify([...document.querySelectorAll('#deviceLinks a')].map(a => [a.textContent, a.href]))`);
check("open device links (IP + mDNS)", links === JSON.stringify([["Open device page (192.0.2.10)", "http://192.0.2.10/"], ["Open device page (XZG-4F17.local)", "http://xzg-4f17.local/"]]), links);
await shot("device-found-light");
await ev(`document.body.setAttribute('data-md-color-scheme', 'slate')`); await sleep(300); await shot("device-found-dark");
await ev(`xzgInstaller.showDevice({deviceId: 'XZG-4F17', ip: null, ap: true, apSsid: 'XZG-4F17', noNetwork: true})`);
const ap = await ev(`document.querySelector('#deviceInfo').textContent + ' | ' + document.querySelector('#deviceInfo a').getAttribute('href')`);
check("no IP: AP + captive portal instructions", /access point “XZG-4F17”/.test(ap) && /192\.168\.4\.1/.test(ap) && /quick-start\/#2-first-boot/.test(ap), ap);
const apLink = await ev(`fetch(document.querySelector('#deviceInfo a').href).then(r => r.status)`);
check("quick-start link resolves", apLink === 200, apLink);
await send("Emulation.setDeviceMetricsOverride", { width: 390, height: 1400, deviceScaleFactor: 2, mobile: true }); await sleep(400);
const overflow = await ev(`document.documentElement.scrollWidth <= window.innerWidth + 1`);
check("mobile: no horizontal overflow", overflow, await ev("[document.documentElement.scrollWidth, window.innerWidth]"));
await shot("mobile-dark");
check("Web Serial present: Detect/Find visible", await ev(`getComputedStyle(document.querySelector('#detectBoard')).display !== 'none' && document.querySelector('#noSerial').style.display === 'none'`), "");
await send("Emulation.setDeviceMetricsOverride", { width: 1280, height: 1100, deviceScaleFactor: 1, mobile: false });
await load(url, true);
check("no Web Serial: message + esptool fallback link, smart buttons hidden", await ev(`document.querySelector('#noSerial').style.display === '' && document.querySelector('#smartTools').style.display === 'none' && document.querySelector('#findDevice').style.display === 'none' && !!document.querySelector('#flashing-a-device-over-usb')`), "");
await ev(`document.body.setAttribute('data-md-color-scheme', 'default')`); await shot("no-webserial-light");
const real = errors.filter(e => !/favicon|google|translate|gtag/i.test(e));
check("no JS errors", real.length === 0, real);
console.log(fails ? `${fails} FAILED` : "ALL PASS");
process.exit(fails ? 1 : 0);
