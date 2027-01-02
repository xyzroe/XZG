// IR page against the mock (tools/web/mocks/ir.mjs) in headless Chrome with a throw-away profile:
// saved-code dropdown (in the row Learn | saved code | Send, also at 390 px; picking a code shows its protocol, not "Raw"),
// mock "toggle" for on/osc and the device "gap" field. usage: node tools/test/ir_web_test.mjs [shots_dir]
// CHROME=<path> (default: Google Chrome). Without Chrome and XZG_TEST_ALLOW_SKIP=1: SKIP.
import { spawn } from "node:child_process";
import { mkdtempSync, existsSync, writeFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve, dirname } from "node:path";
import assert from "node:assert/strict";
const root = resolve(dirname(new URL(import.meta.url).pathname), "../..");
const shots = process.argv[2];
const chrome = process.env.CHROME || "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome";
if (!existsSync(chrome)) { if (process.env.XZG_TEST_ALLOW_SKIP === "1") { console.log("SKIP: no Chrome"); process.exit(0); } console.error("FAIL: no Chrome at " + chrome); process.exit(1); }
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const webPort = 3400 + Math.floor(Math.random() * 400), cdpPort = 9800 + Math.floor(Math.random() * 150);
const srv = spawn(process.execPath, [join(root, "tools/web/devserver.mjs"), "mock-full", String(webPort)], { stdio: "ignore" });
const dir = mkdtempSync(join(tmpdir(), "irtest-"));
const br = spawn(chrome, [...(process.env.CI ? ["--no-sandbox"] : []), "--headless=new", "--disable-gpu", "--hide-scrollbars", `--remote-debugging-port=${cdpPort}`, `--user-data-dir=${dir}`, "about:blank"], { stdio: "ignore", detached: true });
const done = (code) => { try { process.kill(-br.pid); } catch { br.kill(); } srv.kill(); setTimeout(() => { try { rmSync(dir, { recursive: true, force: true }); } catch {} process.exit(code); }, 300); };
process.on("uncaughtException", (e) => { console.error("FAIL:", e.message); done(1); });
process.on("unhandledRejection", (e) => { console.error("FAIL:", e && e.message); done(1); });
const base = `http://127.0.0.1:${webPort}`;
for (let i = 0; i < 40; i++) { try { await fetch(base + "/api/ir/status"); break; } catch {} await sleep(250); }
// mock API: toggle and gap
const post = async (c, b) => (await fetch(`${base}/api/ir/${c}`, { method: "POST", body: JSON.stringify(b) })).json();
const st = async (d) => (await (await fetch(`${base}/api/ir/devices`)).json()).find((x) => x.id === d).state;
const fan = await st(34);
let r = await post("set", { dev: 34, on: "toggle" }); assert.equal(r.state.on, !fan.on, "fan toggle");
r = await post("set", { dev: 34, on: "toggle" }); assert.equal(r.state.on, fan.on, "fan toggle back");
r = await post("set", { dev: 34, osc: "toggle" }); assert.equal(r.state.osc, !fan.osc, "fan osc toggle");
r = await post("set", { dev: 34, on: "flip" }); assert.equal(r.reason, "badValue");
const l0 = await st(35), a0 = await st(32);
r = await post("set", { dev: 35, on: "toggle", sync: true }); assert.equal(r.state.on, !l0.on, "lamp toggle with sync");
r = await post("set", { dev: 32, on: "toggle" }); assert.equal(r.state.mode === "off", a0.mode !== "off", "ac toggle");
const lamp = await (await fetch(`${base}/api/ir/device?id=35`)).json();
const { state, ...body } = lamp;
for (const g of [49, 5001, 1.5]) assert.equal((await post("dev_save", { ...body, gap: g })).reason, "badValue", "gap " + g);
assert.equal((await post("dev_save", { ...body, gap: 800 })).event, "dev_saved");
assert.equal((await (await fetch(`${base}/api/ir/device?id=35`)).json()).gap, 800, "gap stored");
// the page
let tabs;
for (let i = 0; i < 40; i++) { try { tabs = await (await fetch(`http://127.0.0.1:${cdpPort}/json`)).json(); if (tabs.length) break; } catch {} await sleep(250); }
const ws = new WebSocket(tabs.find((t) => t.type === "page").webSocketDebuggerUrl);
await new Promise((res) => (ws.onopen = res));
let id = 0; const pend = {}, errs = [];
ws.onmessage = (m) => { const d = JSON.parse(m.data); if (d.id && pend[d.id]) pend[d.id](d.result); if (d.method === "Runtime.exceptionThrown") errs.push(d.params.exceptionDetails.exception?.description?.split("\n")[0]); };
const send = (method, params = {}) => new Promise((res) => { pend[++id] = res; ws.send(JSON.stringify({ id, method, params })); });
const ev = async (expression) => { const x = await send("Runtime.evaluate", { expression, returnByValue: true, awaitPromise: true }); if (x.exceptionDetails) throw new Error(expression + ": " + x.exceptionDetails.exception?.description); return x.result.value; };
await send("Runtime.enable"); await send("Page.enable");
for (const [w, h, tag] of [[1200, 900, "desktop"], [390, 844, "390"]]) {
  await send("Emulation.setDeviceMetricsOverride", { width: w, height: h, deviceScaleFactor: w < 500 ? 2 : 1, mobile: w < 500 });
  await send("Page.navigate", { url: base + "/ir" });
  let ok = false;
  for (let i = 0; i < 40 && !ok; i++) { await sleep(250); ok = await ev("typeof irStart === 'function' && typeof IR === 'object' && (IR.presets || []).length > 0"); }
  assert.ok(ok, "ir page loaded");
  await ev("irStart('remote'), 1"); await sleep(600);
  const row = await ev(`(() => { const s = document.getElementById("irEdsavedCode"); if (!s) return null; const p = s.parentElement, b = [...p.children].map((e) => e.getBoundingClientRect());
    return { n: p.children.length, first: p.children[0].classList.contains("ir-learn"), top: b.map((x) => Math.round(x.top)), right: Math.round(Math.max(...b.map((x) => x.right))), vw: document.documentElement.clientWidth,
      order: [...p.children].map((e) => e.tagName) }; })()`);
  assert.ok(row, "saved-code dropdown exists (" + tag + ")");
  assert.deepEqual(row.order, ["BUTTON", "SELECT", "BUTTON"], "Learn | saved code | Send (" + tag + ")");
  assert.ok(row.first, "Learn first");
  assert.ok(Math.max(...row.top) - Math.min(...row.top) < 8, "one row (" + tag + "): " + row.top);
  assert.ok(row.right <= row.vw, "fits the width (" + tag + "): " + row.right + " > " + row.vw);
  // pick the saved NEC code: the type shows NEC, not "Raw (timings)"
  await ev(`(() => { const s = document.getElementById("irEdsavedCode"); s.value = "1"; s.dispatchEvent(new Event("change", { bubbles: true })); })()`); await sleep(500);
  assert.equal(await ev(`document.getElementById("irEdprot").value`), "NEC", "type of the saved code (" + tag + ")");
  assert.equal(await ev(`document.getElementById("irEdsavedCode").value`), "1");
  if (shots) { await ev(`document.getElementById("irEdsavedCode").scrollIntoView({ block: "center" }), 1`); await sleep(300); const s = await send("Page.captureScreenshot", { format: "png" }); writeFileSync(join(shots, `real-saved-code-row-${tag}.png`), Buffer.from(s.data, "base64")); }
  // choosing a protocol drops the saved code
  await ev(`(() => { const p = document.getElementById("irEdprot"); p.value = "Sony"; p.dispatchEvent(new Event("input", { bubbles: true })); })()`); await sleep(200);
  assert.equal(await ev(`document.getElementById("irEdsavedCode").value`), "", "protocol resets the saved code");
}
assert.deepEqual(errs, [], "no page exceptions");
console.log("ir_web_test: ok");
done(0);
