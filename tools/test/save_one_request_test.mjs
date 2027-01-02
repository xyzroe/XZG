// Settings saves against the mock (tools/web/devserver.mjs mock-full) in headless Chrome with a throw-away profile (#430):
// every settings page saves with exactly ONE request; the General page sends its Modules card in the same POST (only changed
// fields); answers: "ok" -> saveOk, "restart" -> restartWait, 500 "saveFailed:<keys>" -> error toast with the keys, no reboot.
// The /saveParams and /api/automation/cfg calls are caught by CDP Fetch and answered here.
// usage: node tools/test/save_one_request_test.mjs [shots_dir]   CHROME=<path>; without Chrome and XZG_TEST_ALLOW_SKIP=1: SKIP.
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
const dir = mkdtempSync(join(tmpdir(), "savetest-"));
const br = spawn(chrome, [...(process.env.CI ? ["--no-sandbox"] : []), "--headless=new", "--disable-gpu", "--hide-scrollbars", `--remote-debugging-port=${cdpPort}`, `--user-data-dir=${dir}`, "about:blank"], { stdio: "ignore", detached: true });
const done = (code) => { try { process.kill(-br.pid); } catch { br.kill(); } srv.kill(); setTimeout(() => { try { rmSync(dir, { recursive: true, force: true }); } catch {} process.exit(code); }, 300); };
process.on("uncaughtException", (e) => { console.error("FAIL:", e.message); done(1); });
process.on("unhandledRejection", (e) => { console.error("FAIL:", e && e.message); done(1); });
const base = `http://127.0.0.1:${webPort}`;
for (let i = 0; i < 40; i++) { try { await fetch(base + "/api?action=0&page=0"); break; } catch {} await sleep(250); }
let tabs;
for (let i = 0; i < 40; i++) { try { tabs = await (await fetch(`http://127.0.0.1:${cdpPort}/json`)).json(); if (tabs.length) break; } catch {} await sleep(250); }
const ws = new WebSocket(tabs.find((t) => t.type === "page").webSocketDebuggerUrl);
await new Promise((res) => (ws.onopen = res));
let id = 0; const pend = {};
let answer = { status: 200, body: "ok" }; // what the caught save requests get
const saves = []; // caught save requests: { url, body }
const send = (method, params = {}) => new Promise((res) => { pend[++id] = res; ws.send(JSON.stringify({ id, method, params })); });
ws.onmessage = (m) => {
  const d = JSON.parse(m.data);
  if (d.id && pend[d.id]) pend[d.id](d.result);
  if (d.method === "Fetch.requestPaused") {
    const r = d.params.request;
    if (r.method !== "POST") { send("Fetch.continueRequest", { requestId: d.params.requestId }); return; }
    saves.push({ url: new URL(r.url).pathname, body: r.postData || "" });
    send("Fetch.fulfillRequest", { requestId: d.params.requestId, responseCode: answer.status, responseHeaders: [{ name: "Content-Type", value: "text/plain" }], body: Buffer.from(answer.body).toString("base64") });
  }
};
const ev = async (expression) => { const x = await send("Runtime.evaluate", { expression, returnByValue: true, awaitPromise: true }); if (x.exceptionDetails) throw new Error(expression + ": " + x.exceptionDetails.exception?.description); return x.result.value; };
await send("Runtime.enable"); await send("Page.enable");
await send("Fetch.enable", { patterns: [{ urlPattern: "*saveParams*" }, { urlPattern: "*/api/automation/cfg*" }] });
await send("Emulation.setDeviceMetricsOverride", { width: 1200, height: 900, deviceScaleFactor: 1, mobile: false });
const form = (p) => `$("form.saveParams").first()`;
async function open(path) {
  await send("Page.navigate", { url: base + path });
  let ok = false;
  for (let i = 0; i < 60 && !ok; i++) { await sleep(250); ok = await ev(`typeof $ === "function" && ${form()}.length > 0 && !$("#pageContent").is(":animated")`); }
  assert.ok(ok, path + " loaded");
  await sleep(500);
}
// submit, wait for the outcome; returns the save POSTs of this submit and what the page showed
async function submit(setup = "") {
  saves.length = 0;
  await ev(`(() => { window.__t = []; window.__m = []; const et = errToast, mc = modalConstructor; errToast = (m) => (window.__t.push(String(m)), et(m)); modalConstructor = (n, ...a) => (window.__m.push(n), mc(n, ...a)); ${setup}; ${form()}.trigger("submit"); return 1; })()`);
  await sleep(2600); if (process.env.DBG) console.log(await ev(`JSON.stringify({f: ${form()}.attr("id"), t: window.__t, m: window.__m, ev: Object.keys($._data(${form()}[0], "events") || {}) })`)); // restartWait is shown 2 s after the answer
  const post = saves.filter((s) => !/(^|&)check=/.test(s.body));
  return { post, checks: saves.length - post.length, toasts: await ev("window.__t"), modals: await ev("window.__m") };
}
const q = (b) => Object.fromEntries(new URLSearchParams(b));

// 1. each settings page: exactly one save request
for (const [path, num] of [["/network", 2], ["/uarts", 3], ["/mqtt", 7], ["/vpn", 8], ["/hardware", 9], ["/logs", 10], ["/ble", 12], ["/zigbee", 13], ["/ir", 14]]) {
  await open(path);
  if (!(await ev(`${form()}.length`))) { console.log("  (no form on " + path + " in this mock)"); continue; }
  const setup = path === "/network" ? `$("#wifiEnbl").prop("checked", true); $("[data-v6]").prop("disabled", true)` : path === "/uarts" ? `$("#uart1TcpPort").val(6638); $("#uart2TcpPort").val(6639)` : path === "/zigbee" ? "zbNetAsk = () => 0" : "";
  const r = await submit(setup);
  assert.equal(r.post.length, 1, path + ": one save request, got " + JSON.stringify(r.post.map((s) => s.url)));
  assert.equal(r.post[0].url, "/saveParams", path);
  assert.equal(q(r.post[0].body).pageId, String(num), path + " pageId");
  console.log(`  ${path}: 1 request${r.checks ? ` (+${r.checks} check=1)` : ""}`);
}

// 2. General + Modules card: one request with the changed module fields
await open("/general");
let ok = false;
for (let i = 0; i < 40 && !ok; i++) { await sleep(250); ok = await ev("typeof MOD === \"object\" && !!MOD.base"); }
assert.ok(ok, "Modules card loaded");
let r = await submit(""); // nothing changed in the card: no module fields
assert.equal(r.post.length, 1);
let b = q(r.post[0].body);
assert.equal(b.pageId, "1");
for (const k of ["bleRole", "zbPort", "zbUrl", "zbAdapter", "auOn"]) assert.ok(!(k in b), "unchanged card sends no " + k);
const opts = await ev(`({ ble: [...$("#modBle option")].filter((o) => !o.hidden && !o.disabled).map((o) => o.value), zb: $("#modZbRow").prop("hidden") ? [] : [...$("#modZb option")].filter((o) => !o.hidden).map((o) => o.value), au: !$("#modAuRow").prop("hidden"), s: modState() })`);
const ble = opts.ble.find((v) => v !== opts.s.ble);
const setup = [`$("#deviceId").val("xzg-save-test")`,
  ble !== undefined ? `$("#modBle").val("${ble}").trigger("change")` : "",
  opts.zb.includes("3") && opts.s.zb !== "3" ? `$("#modZb").val("3").trigger("change"); $("#modZbUrl").val("tcp://192.168.1.10:6638").trigger("input")` : "",
  opts.au ? `$("#modAu").prop("checked", ${!opts.s.au}).trigger("change")` : ""].filter(Boolean).join("; ");
answer = { status: 200, body: "restart" };
r = await submit(setup);
assert.equal(r.post.length, 1, "General + Modules: one request, got " + JSON.stringify(r.post));
assert.equal(r.post[0].url, "/saveParams");
b = q(r.post[0].body);
assert.equal(b.pageId, "1");
if (ble !== undefined) assert.equal(b.bleRole, ble, "bleRole in the General POST");
if (opts.zb.includes("3") && opts.s.zb !== "3") assert.ok(b.zbPort === "3" && b.zbUrl === "tcp://192.168.1.10:6638" && "zbAdapter" in b, "Zigbee line in the General POST");
if (opts.au) assert.equal(b.auOn, opts.s.au ? "0" : "1", "auOn in the General POST");
assert.ok(r.modals.includes("restartWait"), "restart -> restartWait");
console.log(`  /general + Modules: 1 request with ${["bleRole", "zbPort", "auOn"].filter((k) => k in b).join(", ")}`);

// 3. answers: 500 saveFailed -> toast with the keys, no reboot; "ok" on a live page -> saveOk
await open("/logs");
answer = { status: 500, body: "saveFailed:logCfg,bleCfg" };
r = await submit("");
assert.equal(r.post.length, 1);
assert.ok(r.toasts.some((t) => t.includes("logCfg,bleCfg")), "saveFailed toast with the keys: " + JSON.stringify(r.toasts));
assert.ok(!r.modals.includes("restartWait") && !r.modals.includes("saveOk"), "no reboot wait on a failed save");
if (shots) { const s = await send("Page.captureScreenshot", { format: "png" }); writeFileSync(join(shots, "save-failed-toast.png"), Buffer.from(s.data, "base64")); }
answer = { status: 200, body: "ok" };
r = await submit("");
assert.ok(r.modals.includes("saveOk") && !r.modals.includes("restartWait"), "ok -> saveOk");
answer = { status: 400, body: "uartBusy" };
await open("/general");
r = await submit("");
assert.ok(r.toasts.some((t) => t.includes(": ")), "a Zigbee check text of the General POST is shown: " + JSON.stringify(r.toasts));
console.log("save_one_request_test: ok");
done(0);
