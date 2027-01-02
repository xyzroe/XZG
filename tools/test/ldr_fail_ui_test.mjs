// #442: failed loader run toast + loader link after the restart timeout. Pure node: the real code is taken from
// websrc/js/functions.js and run against small stubs (no browser).   node tools/test/ldr_fail_ui_test.mjs
import fs from "node:fs";
const src = fs.readFileSync(new URL("../../websrc/js/functions.js", import.meta.url), "utf8");
const en = JSON.parse(fs.readFileSync(new URL("../../websrc/json/en.json", import.meta.url), "utf8"));
let fails = 0; const ck = (n, c) => { console.log((c ? "PASS " : "FAIL ") + n); if (!c) fails++; };
const fn = src.match(/function ldrFailCheck\(\) \{[\s\S]*?\n\}\n/);
ck("ldrFailCheck found", !!fn);
ck("called on page load", /handleMsg\(\);\s*\n\s*ldrFailCheck\(\);/.test(src));
ck("TOASTS.ldrFail", /ldrFail: \{ tt: "ts\.ldr\.fail\.tt"/.test(src));
ck("timeout branch links to /", /href: "\/", text: i18next\.t\("md\.esp\.rst\.ldr"\)/.test(src));
ck("en.json keys", en.ts.ldr.fail.tt && en.ts.ldr.fail.msg.includes("{{msg}}") && en.md.esp.rst.ldr || en.sb?.esp?.rst?.ldr || JSON.stringify(en).includes('"ldr": "Device did not come back'));
const api = "/api/loader/status";
async function run(status, store = {}) {
  const shown = [];
  const ctx = { onLogin: false, $: () => ({ length: 1 }), localStorage: { getItem: (k) => store[k] ?? null, setItem: (k, v) => (store[k] = String(v)) },
    fetch: async (u) => { if (u !== api) throw new Error(u); return status === null ? { ok: false } : { ok: true, json: async () => status }; },
    i18next: { t: (k, o) => k + (o ? JSON.stringify(o) : "") }, toastConstructor: (n, t) => shown.push([n, t]) };
  await new Function(...Object.keys(ctx), fn[0] + "; return ldrFailCheck();")(...Object.values(ctx));
  await new Promise((r) => setTimeout(r, 20));
  return shown;
}
ck("failed run -> one toast with msg and version", await (async () => { const s = await run({ err: -1, msg: "bad sha", seq: 5, loader_ver: "1.4" }); return s.length === 1 && s[0][0] === "ldrFail" && s[0][1].includes("bad sha") && s[0][1].includes("1.4"); })());
ck("success (err 0) -> nothing", (await run({ err: 0, seq: 5 })).length === 0);
ck("no answer -> nothing", (await run(null)).length === 0);
const st = {};
await run({ err: 3, msg: "x", seq: 7 }, st);
ck("same result is shown once", (await run({ err: 3, msg: "x", seq: 7 }, st)).length === 0);
ck("a newer result is shown again", (await run({ err: 3, msg: "y", seq: 8 }, st)).length === 1);
process.exit(fails ? 1 : 0);
