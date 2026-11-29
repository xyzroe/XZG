// Screenshot + console errors of a gateway page through Chrome DevTools (real time, works with SSE).
// usage: node tools/test/shot.mjs <url> <out.png> [wait_s=7] [width=1200] [height=900]
// SHOT_EVAL2="js" (optional): second step after the wait (sync, value printed).
// SHOT_EVAL="js" (optional): evaluated in the page after the wait (UI interaction), then SHOT_EVAL_WAIT s (default 5) before the shot.
import { spawn } from "node:child_process";
import { writeFileSync, mkdtempSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
const [url, out, wait = "7", w = "1200", h = "900"] = process.argv.slice(2);
const chrome = process.env.CHROME || "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome";
const dir = mkdtempSync(join(tmpdir(), "shot-"));
const port = 9300 + Math.floor(Math.random() * 500);
const p = spawn(chrome, ["--headless=new", "--disable-gpu", "--hide-scrollbars", `--remote-debugging-port=${port}`, `--user-data-dir=${dir}`, `--window-size=${w},${h}`, "about:blank"], { stdio: "ignore" });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
let tabs;
for (let i = 0; i < 40; i++) { try { tabs = await (await fetch(`http://127.0.0.1:${port}/json`)).json(); if (tabs.length) break; } catch {} await sleep(250); }
const ws = new WebSocket(tabs.find((t) => t.type === "page").webSocketDebuggerUrl);
await new Promise((r) => (ws.onopen = r));
let id = 0; const pend = {}; const logs = [];
ws.onmessage = (m) => { const d = JSON.parse(m.data);
  if (d.id && pend[d.id]) pend[d.id](d.result);
  if (d.method === "Runtime.exceptionThrown") logs.push("EXC " + d.params.exceptionDetails.exception?.description?.split("\n")[0]);
  if (d.method === "Runtime.consoleAPICalled" && d.params.type === "error") logs.push("console.error " + d.params.args.map((a) => a.value ?? a.description).join(" ")); };
const send = (method, params = {}) => new Promise((r) => { pend[++id] = r; ws.send(JSON.stringify({ id, method, params })); });
await send("Runtime.enable"); await send("Page.enable");
await send("Emulation.setDeviceMetricsOverride", { width: +w, height: +h, deviceScaleFactor: 1, mobile: false });
await send("Page.navigate", { url });
await sleep(+wait * 1000);
if (process.env.SHOT_EVAL) {
  const r = await send("Runtime.evaluate", { expression: process.env.SHOT_EVAL, returnByValue: true, awaitPromise: true });
  if (r?.result?.value !== undefined) logs.push("EVAL => " + JSON.stringify(r.result.value));
  if (r?.exceptionDetails) logs.push("EVAL " + (r.exceptionDetails.exception?.description || r.exceptionDetails.text));
  await sleep(+(process.env.SHOT_EVAL_WAIT || 5) * 1000);
}
if (process.env.SHOT_EVAL2) { // second (sync) step after SHOT_EVAL_WAIT, e.g. read what SHOT_EVAL recorded
  const r2 = await send("Runtime.evaluate", { expression: process.env.SHOT_EVAL2, returnByValue: true });
  if (r2?.result?.value !== undefined) logs.push("EVAL2 => " + JSON.stringify(r2.result.value));
}
const shot = await send("Page.captureScreenshot", { format: "png" });
writeFileSync(out, Buffer.from(shot.data, "base64"));
console.log("saved", out, logs.length ? "\n" + logs.join("\n") : "(no JS errors)"); // EVAL => lines are SHOT_EVAL results, not errors
ws.close(); p.kill(); process.exit(0);
