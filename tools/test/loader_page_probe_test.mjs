// Regression test for tools/bridge/web/loader.html: the /status probe loop must survive a rejected body read
// (900 ms abort while the booting app is still sending its page) and then open the app. No browser needed:
//   node tools/test/loader_page_probe_test.mjs [loader.html]
import fs from "fs";
import path from "path";
import { fileURLToPath } from "url";
const root = path.join(path.dirname(fileURLToPath(import.meta.url)), "..", "..");
const html = fs.readFileSync(process.argv[2] || path.join(root, "tools/bridge/web/loader.html"), "utf8");
const src = html.match(/var M=0;function g\(\)\{.*?\n/s)[0];
let calls = 0, nav = null, dead = null;
process.on("unhandledRejection", (e) => { dead = e; });
const ctx = {
  H: 0, S: {}, r() {}, location: { replace(u) { nav = u; } }, clearTimeout() {},
  setTimeout: (f) => { if (calls < 6) globalThis.setTimeout(f, 5); return 0; },
  AbortController: class { constructor() { this.signal = {}; } abort() {} },
  fetch() {
    calls++;
    const text = calls === 1 ? () => Promise.reject(new Error("aborted")) : () => Promise.resolve("<html>");
    return Promise.resolve({ type: "basic", status: 200, text });
  },
};
new Function(...Object.keys(ctx), src + "; g();")(...Object.values(ctx));
await new Promise((r) => globalThis.setTimeout(r, 300));
if (nav !== "/" || dead) { console.error("FAIL: probes", calls, "navigated", nav, dead ? "loop died: " + dead.message : ""); process.exit(1); }
console.log("OK: probes", calls, "navigated", nav);
