// Page proof: the built install page in an isolated headless Chrome (CDP, no npm packages), with the real release index of the
// `installer` branch (read-only) or a local snapshot (?installer=<base>, localhost only). No hardware: detection results are
// injected (the real results of the test boards, see README). Checks: no preselected variant without a board, preselection only
// for a certain detection, refusal of images that do not fit (chip, flash size, octal/quad PSRAM), legacy release, Install
// enabled only when allowed, keep-settings only with the same layout, device links, no-Web-Serial message, no layout shift,
// no horizontal overflow (desktop + 360 px), no JS errors. Screenshots of every state, light + dark + mobile.
// usage: node page_test.mjs <url of /install/> [screens dir]   (Chrome with --remote-debugging-port=9334 --user-data-dir=<tmp>)
import { writeFileSync, mkdirSync } from "fs";
const [url, shots] = process.argv.slice(2);
const PORT = process.env.CDP_PORT || 9334;
const list = await (await fetch(`http://127.0.0.1:${PORT}/json/list`)).json();
const ws = new WebSocket(list.find(t => t.type === "page").webSocketDebuggerUrl);
await new Promise(r => (ws.onopen = r));
let id = 0; const pend = {}, errors = [];
ws.onmessage = m => {
  const d = JSON.parse(m.data);
  if (d.id && pend[d.id]) { pend[d.id](d); delete pend[d.id]; }
  if (d.method === "Runtime.exceptionThrown") errors.push(d.params.exceptionDetails.exception?.description || d.params.exceptionDetails.text);
  if (d.method === "Runtime.consoleAPICalled" && d.params.type === "error") errors.push(d.params.args.map(a => a.value || a.description).join(" "));
};
const send = (method, params = {}) => new Promise((ok, ko) => { const i = ++id; pend[i] = ok; ws.send(JSON.stringify({ id: i, method, params })); setTimeout(() => ko(new Error("timeout " + method)), 30000); });
const ev = async e => { const r = await send("Runtime.evaluate", { expression: e, awaitPromise: true, returnByValue: true }); if (r.result.exceptionDetails) throw new Error(JSON.stringify(r.result.exceptionDetails).slice(0, 400)); return r.result.result.value; };
const sleep = ms => new Promise(r => setTimeout(r, ms));
const until = async (e, ms = 20000) => { const t = Date.now(); while (Date.now() - t < ms) { if (await ev(e)) return; await sleep(200); } throw new Error("timeout waiting for " + e); };
let fails = 0; const check = (name, cond, got) => { console.log((cond ? "PASS " : "FAIL ") + name + (cond ? "" : " -> " + JSON.stringify(got))); if (!cond) fails++; };
const view = async (w, h, mobile) => send("Emulation.setDeviceMetricsOverride", { width: w, height: h, deviceScaleFactor: 1, mobile: !!mobile });
const shot = async (name, sel = "#xzgInstaller") => {
  if (!shots) return;
  mkdirSync(shots, { recursive: true });
  await ev(`(() => { const r = document.querySelector('${sel}').getBoundingClientRect(); scrollTo(0, scrollY + r.top - 70); })()`); await sleep(350);
  const r = await send("Page.captureScreenshot", { format: "png" });
  writeFileSync(`${shots}/${name}.png`, Buffer.from(r.result.data, "base64"));
};
const S = async () => ev("xzgInstaller.state()");
const pickV = v => ev(`(() => { const s = document.querySelector('#firmwareVariant'); s.value = ${JSON.stringify(v)}; s.dispatchEvent(new Event('change')); })()`);
const pickR = v => ev(`(() => { const s = document.querySelector('#firmwareVersion'); s.value = ${JSON.stringify(v)}; s.dispatchEvent(new Event('change')); })()`);
const det = d => ev(`xzgInstaller.setDetection(${JSON.stringify(d)})`);
const tops = () => ev(`[...document.querySelectorAll('.xi-step')].map(s => Math.round(s.getBoundingClientRect().top + scrollY))`);
const overflow = () => ev(`document.documentElement.scrollWidth - document.documentElement.clientWidth`);
// real detection results (detect_hw.mjs, 2026-12-24)
const B80 = { chipName: "ESP32-S3", chip: "esp32s3", description: "ESP32-S3 (QFN56) (revision v0.2)", flashMB: 8, psramMB: 2, psramOctal: false, psramKnown: true, tableMB: 8, mac: "44:7b:30:cd:89:f4", ethMac: "44:7b:30:cd:89:f7", deviceId: "XZG-89F7", certain: true };
const B82 = { chipName: "ESP32", chip: "esp32", description: "ESP32-D0WDR2-V3 (revision 3)", cores: 2, flashMB: 16, psramMB: 2, psramOctal: false, psramKnown: true, tableMB: 16, mac: "48:9d:31:aa:40:98", ethMac: "48:9d:31:aa:40:9b", deviceId: "XZG-409B", certain: true };
const B87 = { chipName: "ESP32", chip: "esp32", description: "ESP32-D0WD-V3 (revision 3)", cores: 2, flashMB: 4, psramMB: 0, psramOctal: false, psramKnown: true, tableMB: 4, mac: "e0:5a:1b:65:4f:14", ethMac: "e0:5a:1b:65:4f:17", deviceId: "XZG-4F17", certain: true };
const N16R8 = { chipName: "ESP32-S3", chip: "esp32s3", description: "ESP32-S3 (QFN56) (revision v0.2)", flashMB: 16, psramMB: 8, psramOctal: true, psramKnown: true, tableMB: 0, certain: true };

await send("Page.enable"); await send("Runtime.enable");
await view(1280, 1000);
await send("Page.navigate", { url });
await until("window.xzgInstaller && document.querySelector('#firmwareVersion').options.length > 1");
let s = await S(); const latest = s.ver;
const t0 = await tops();
check("release list loaded, latest selected, 8 or 9 variants", /^\d{8}/.test(latest) && s.variants.length >= 8, s);
const hasSolo = s.variants.some(x => /-solo$/.test(x.value || x));
check("no board: NO variant preselected, Install disabled", s.variant === "" && !s.install, s);
await shot("01-start-light");
await det(B80); await sleep(300); s = await S();
check(".80 (S3 8 MB, quad PSRAM) -> esp32s3-8mb, Install enabled, keep-settings allowed", s.variant === "esp32s3-8mb" && s.install && s.keep && /Matches the board/.test(s.note), s);
check("no layout shift (step positions equal before/after detection)", JSON.stringify(await tops()) === JSON.stringify(t0), [t0, await tops()]);
await shot("02-detected-s3-light");
await pickV("esp32s3-16mb"); s = await S();
check(".80 + esp32s3-16mb refused (16 MB > 8 MB), Install disabled", !s.install && /xi-err/.test(s.noteKind) && /needs 16 MB/.test(s.note), s);
await shot("03-refused-flash-light");
await pickV("esp32s3-8mb-octal"); s = await S();
check(".80 + octal build refused (quad PSRAM)", !s.install && /octal PSRAM/.test(s.note), s);
await pickV("esp32s3-4mb"); s = await S();
check(".80 + esp32s3-4mb allowed with warning, keep-settings off (other layout)", s.install && /xi-warn/.test(s.noteKind) && !s.keep, s);
await pickV("esp32-4mb"); s = await S();
check(".80 + ESP32 image refused (other chip)", !s.install && /is for ESP32/.test(s.note), s);
await det(B87); await sleep(200); s = await S();
check(".87 (ESP32 4 MB) -> esp32-4mb", s.variant === "esp32-4mb" && s.install, s);
await pickV("esp32-8mb"); s = await S();
check(".87 + esp32-8mb refused", !s.install && /needs 8 MB/.test(s.note), s);
await det({ ...B87, description: "ESP32-S0WD (revision 1)", cores: 1 }); await sleep(200); s = await S();
check("one core -> " + (hasSolo ? "esp32-4mb-solo" : "nothing (release without a -solo build)"), hasSolo ? s.variant === "esp32-4mb-solo" && s.install : s.variant === "" && !s.install, s);
await pickV("esp32-4mb"); s = await S();
check("one core + esp32-4mb refused", !s.install && /one CPU core/.test(s.note), s);
if (hasSolo) { await det(B87); await pickV("esp32-4mb-solo"); s = await S(); check(".87 (two cores) + esp32-4mb-solo refused", !s.install && /two cores/.test(s.note), s); }
await det(B82); await sleep(200); s = await S();
check(".82 (ESP32-D0WDR2-V3 16 MB) -> esp32-16mb", s.variant === "esp32-16mb" && s.install, s);
await shot("04-detected-d0wdr2-light");
await det(N16R8); await sleep(200); s = await S();
check("N16R8 (octal) -> esp32s3-16mb-octal; quad build refused", s.variant === "esp32s3-16mb-octal" && s.install, s);
await pickV("esp32s3-16mb"); s = await S();
check("N16R8 + quad esp32s3-16mb refused", !s.install && /octal PSRAM/.test(s.note), s);
await det({ ...B80, flashMB: 0, certain: false }); await sleep(200); s = await S();
check("flash size unknown -> nothing preselected, user must choose", s.variant === "" && !s.install && /Pick the variant yourself/.test(s.note), s);
await shot("05-uncertain-light");
await det({ ...B80, psramKnown: false, certain: false }); await sleep(200); s = await S();
check("S3 PSRAM type unknown -> nothing preselected", s.variant === "", s);
await det({ chipName: "ESP32-C3", chip: null, description: "ESP32-C3 (QFN32) (revision v0.4)", flashMB: 4 }); await sleep(200); s = await S();
check("unsupported chip -> no variant, every image refused", s.variant === "" && !s.install, s);
await pickV("esp32-4mb"); s = await S();
check("unsupported chip + manual choice still refused", !s.install && /not supported/.test(s.note), s);
const legacy = await ev(`[...document.querySelectorAll('#firmwareVersion optgroup:last-child option')].map(o => o.value)[0] || ""`);
if (legacy) {
  await det(B87); await pickR(legacy); await sleep(200); s = await S();
  check("legacy release on ESP32 -> the one ESP32 image", s.variant === "esp32" && s.install && !s.keep, s);
  await det(B80); await sleep(200); s = await S();
  check("legacy release on ESP32-S3 refused", s.variant === "" && !s.install, s);
  await pickR(latest);
}
// visual states that need hardware: rendered through the page's own UI functions
await det(B82); await sleep(200);
await ev(`(() => { const u = xzgInstaller.ui, r = document.querySelector('#xzgInstaller');
  u.msg(r, 'connectMsg', 'ok', 'Connected. Nothing has been written.');
  u.msg(r, 'installMsg', 'busy', 'Writing 6 files (3.8 MB). Keep the board plugged in and this tab open.');
  u.progress(r, 0.47, 'Writing esp32-16mb-20261224.bin'); u.step(r, 'install', 'active'); })()`);
check("no layout shift with messages + progress", JSON.stringify(await tops()) === JSON.stringify(t0), [t0, await tops()]);
await shot("06-installing-light", "[data-step=install]");
await ev(`(() => { const u = xzgInstaller.ui, r = document.querySelector('#xzgInstaller'); r.classList.add('is-installed');
  u.msg(r, 'installMsg', 'ok', [u.el('b', {}, 'Installed esp32-16mb 20261224. '), 'Every file was verified (MD5). The board restarts now.']);
  u.progress(r, 1, 'Written and verified'); u.step(r, 'install', 'done'); })()`);
await ev(`xzgInstaller.showDevice({deviceId: 'XZG-409B', ip: '192.0.2.82', iface: 'Ethernet', mdns: 'XZG-409B.local'})`);
const links = await ev(`[...document.querySelectorAll('#deviceLinks a')].map(a => a.href)`);
check("device links (IP + mDNS)", links.join() === "http://192.0.2.82/,http://xzg-409b.local/", links);
await shot("07-done-light", "[data-step=install]");
await ev(`(() => { const u = xzgInstaller.ui, r = document.querySelector('#xzgInstaller');
  u.msg(r, 'connectMsg', 'err', [u.el('b', {}, 'No ESP answered on this port. '), 'The port opened, but no ESP32 bootloader replied. Check that this is the gateway\\'s port (not another USB device) and that the cable carries data. Boards without auto-reset: hold BOOT, press and release RESET (or plug in while holding BOOT), release BOOT, then Try again.']); })()`);
await shot("08-no-esp-light");
await ev(`xzgInstaller.showDevice({deviceId: 'XZG-409B', ap: true, apSsid: 'XZG-409B'})`);
await shot("09-ap-light", "[data-step=device]");
check("no horizontal overflow (desktop)", (await overflow()) <= 0, await overflow());
await ev(`document.body.setAttribute('data-md-color-scheme', 'slate')`);
await shot("10-no-esp-dark");
await ev(`xzgInstaller.showDevice({deviceId: 'XZG-409B', ip: '192.0.2.82', iface: 'Ethernet', mdns: 'XZG-409B.local'})`);
await shot("11-done-dark", "[data-step=firmware]");
await view(360, 780, true); await sleep(500);
check("no horizontal overflow (360 px)", (await overflow()) <= 0, await overflow());
await shot("12-mobile-dark");
await ev(`document.body.setAttribute('data-md-color-scheme', 'default')`);
await shot("13-mobile-light", "[data-step=firmware]");
await view(1280, 1000);
// browser without Web Serial
await send("Page.addScriptToEvaluateOnNewDocument", { source: "delete Navigator.prototype.serial" });
await send("Page.navigate", { url }); await until("window.xzgInstaller && document.querySelector('#firmwareVersion').options.length > 1");
check("no Web Serial: message shown, controls disabled", await ev(`!document.querySelector('#noSerial').hidden && document.querySelector('#btnConnect').disabled`), "noSerial");
await shot("14-no-webserial-light");
check("no JS errors", errors.length === 0, errors);
console.log(fails ? `${fails} FAILED` : "ALL PASS");
process.exit(fails ? 1 : 0);
