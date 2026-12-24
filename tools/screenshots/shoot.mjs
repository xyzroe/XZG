#!/usr/bin/env node
// Screenshot driver for the wiki/README: starts the mock device (mock_device.mjs), opens every entry of the
// spec in an ISOLATED headless Chrome (Playwright, own temp profile; the normal Chrome is never touched),
// replays its machine-readable `steps`, scans the page text for real-looking addresses, crops and saves a PNG.
//
//   node tools/screenshots/shoot.mjs --spec tools/screenshots/screenshots.steps.yml --out <dir>
//        [--only a,b] [--theme light|dark] [--check] [--port 3100] [--keep-going]
//
// --spec   JSON-lines YAML like docs/screenshots.yml of the wiki (one {...} per line, # comments);
//          entries need a `steps` list (see README.md). Entries with status "static" are skipped.
// --check  only run the steps and the address scan, write no images (fails on any non-synthetic address).
// The address scan always runs; a hit fails the shot (exit code 1) and no image is written.
import fs from "node:fs";
import path from "node:path";
import { spawn, spawnSync } from "node:child_process";
import { createRequire } from "node:module";
import { fileURLToPath } from "node:url";
import os from "node:os";

const here = path.dirname(fileURLToPath(import.meta.url));
const NODE_DIR = process.env.XZG_SHOTS_NODE || path.join(process.env.HOME, ".cache/xzg-shots");
const require = createRequire(path.join(NODE_DIR, "node_modules/"));
let chromium;
try { ({ chromium } = require("playwright")); } catch {
  console.error(`playwright not found in ${NODE_DIR}. Install once:\n  npm i --prefix ${NODE_DIR} playwright`);
  process.exit(2);
}
const CHROME = process.env.XZG_SHOTS_CHROME || ["/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
  "/usr/bin/google-chrome", "/usr/bin/chromium", "/usr/bin/chromium-browser"].find((p) => fs.existsSync(p)); // undefined = Playwright's own Chromium

// ---------- arguments ----------
const args = {};
for (let i = 2; i < process.argv.length; i++) {
  const a = process.argv[i];
  if (!a.startsWith("--")) continue;
  const k = a.slice(2), v = process.argv[i + 1];
  if (v === undefined || v.startsWith("--")) args[k] = true; else (args[k] = v), i++;
}
const specPath = args.spec || path.join(here, "screenshots.steps.yml");
const outDir = path.resolve(args.out || "screens-out");
const only = args.only ? String(args.only).split(",").map((s) => s.trim()) : null;
const port = Number(args.port || 3100);
const BASE = `http://localhost:${port}`;

// ---------- spec ----------
function loadSpec(file) {
  const t = fs.readFileSync(file, "utf8");
  const out = [];
  t.split("\n").forEach((l, i) => {
    l = l.trim();
    if (!l.startsWith("{")) return;
    try { out.push(JSON.parse(l)); } catch (e) { throw new Error(`${file}:${i + 1}: ${e.message}`); }
  });
  return out;
}

// ---------- synthetic allow-list (shared with README) ----------
const ip4ok = (ip) => {
  const o = ip.split(".").map(Number);
  if (o.some((x) => x > 255)) return true; // not an address (version strings, ...)
  const s = ip;
  return /^192\.168\.1\.\d+$/.test(s) || /^10\.(0|100)\.0\.\d+$/.test(s) || /^192\.0\.2\.\d+$/.test(s) ||
    /^198\.51\.100\.\d+$/.test(s) || /^203\.0\.113\.\d+$/.test(s) || /^(0\.0\.0\.0|255\.255\.255\.\d+|1\.1\.1\.1|8\.8\.8\.8|8\.8\.4\.4|127\.0\.0\.1)$/.test(s);
};
const macOk = (m) => /^(aa[:-]bb[:-]cc|02)[:-]/i.test(m);
const ieeeOk = (m) => /^(aabbcc|00124b000102|0x?aabbcc)/i.test(m.replace(/[:-]/g, "").replace(/^0x/i, ""));
function scanText(text) {
  const bad = [];
  for (const m of text.matchAll(/(?<![\d.])(\d{1,3}(?:\.\d{1,3}){3})(?![\d.])/g)) if (!ip4ok(m[1])) bad.push("IPv4 " + m[1]);
  for (const m of text.matchAll(/\b([0-9A-Fa-f]{2}(?:[:-][0-9A-Fa-f]{2}){7})\b/g)) if (!ieeeOk(m[1])) bad.push("IEEE " + m[1]);
  const t8 = text.replace(/\b[0-9A-Fa-f]{2}(?:[:-][0-9A-Fa-f]{2}){7}\b/g, " ");
  for (const m of t8.matchAll(/\b([0-9A-Fa-f]{2}(?:[:-][0-9A-Fa-f]{2}){5})\b/g)) if (!macOk(m[1])) bad.push("MAC " + m[1]);
  for (const m of text.matchAll(/\b(?:0x)?([0-9a-f]{16})\b/g)) if (/[a-f]/.test(m[1]) && /\d/.test(m[1]) && !ieeeOk(m[1])) bad.push("IEEE " + m[1]);
  return [...new Set(bad)];
}

// ---------- mock device ----------
async function startMock() {
  try { await fetch(BASE + "/api?action=1&param=root"); console.log(`using the running mock on ${BASE}`); return null; } catch { /* start one */ }
  const p = spawn(process.execPath, [path.join(here, "mock_device.mjs"), String(port)], { stdio: ["ignore", "pipe", "inherit"] });
  await new Promise((r, j) => { p.stdout.once("data", r); p.once("exit", (c) => j(new Error("mock exited " + c))); });
  return p;
}

// ---------- steps ----------
const STABLE_CSS = `*,*::before,*::after{transition:none!important;animation-duration:0s!important;animation-delay:0s!important;caret-color:transparent!important;scroll-behavior:auto!important}
html{-webkit-font-smoothing:antialiased} .toast,.toast-container,.tooltip{display:none!important}`;
async function cardLocator(page, spec) {
  const c = typeof spec === "string" ? { card: spec } : spec;
  const esc = c.card.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
  const re = new RegExp("^\\s*" + esc + (c.prefix ? "" : "\\s*$"), "i"); // exact header text unless prefix: true
  const all = page.locator(`${c.within || "#pageContent"} .card`).filter({ visible: true }).filter({ has: page.locator(":scope > .card-header", { hasText: re }) });
  return all.nth(c.nth || 0);
}
async function target(page, s) {
  if (s.card) return cardLocator(page, s);
  if (s.text) return page.getByText(s.text, { exact: !!s.exact }).filter({ visible: true }).first();
  return page.locator(s.sel || s.selector).filter({ visible: true }).first();
}
async function settle(page) {
  await page.evaluate(() => document.fonts && document.fonts.ready);
  await page.waitForFunction(() => !document.querySelector("#xzgPreloader") || getComputedStyle(document.querySelector("#xzgPreloader")).display === "none" || document.querySelector("#xzgPreloader").classList.contains("d-none"), null, { timeout: 8000 }).catch(() => {});
  await page.waitForTimeout(400);
}
async function runStep(page, st, ctx) {
  const [op] = Object.keys(st).filter((k) => !["card", "nth", "within", "text", "sel", "exact", "value", "timeout", "on"].includes(k));
  const v = st[op];
  switch (op) {
    case "open": {
      const url = new URL(v, BASE);
      url.searchParams.set("mock", st.mock || ctx.entry.mock || "");
      await page.goto(url.toString(), { waitUntil: "load" });
      await page.addStyleTag({ content: STABLE_CSS });
      return settle(page);
    }
    case "mock": return; // consumed by open
    case "click": return (await target(page, typeof v === "object" ? v : { sel: v })).click({ timeout: st.timeout || 8000 });
    case "clickText": return (await target(page, { text: v, exact: st.exact })).click({ timeout: st.timeout || 8000 });
    case "hover": return (await target(page, typeof v === "object" ? v : { sel: v })).hover();
    case "fill": return page.locator(v).first().fill(String(st.value ?? ""));
    case "select": return page.locator(v).first().selectOption(String(st.value));
    case "check": return page.locator(v).first().evaluate((e, on) => { e.checked = on; e.dispatchEvent(new Event("change", { bubbles: true })); e.dispatchEvent(new Event("input", { bubbles: true })); }, st.on !== false);
    case "wait": return page.locator(v).filter({ visible: true }).first().waitFor({ timeout: st.timeout || 10000 });
    case "waitText": return page.getByText(v).filter({ visible: true }).first().waitFor({ timeout: st.timeout || 10000 });
    case "waitCount": return page.waitForFunction(([s, n]) => document.querySelectorAll(s).length >= n, [v, st.value], { timeout: st.timeout || 10000 });
    case "sleep": return page.waitForTimeout(Number(v));
    case "scroll": return (await target(page, typeof v === "object" ? v : { sel: v })).scrollIntoViewIfNeeded();
    case "eval": return page.evaluate(v);
    case "press": return page.keyboard.press(v);
    case "style": return page.addStyleTag({ content: v });
    case "settle": return settle(page);
    default: throw new Error("unknown step " + JSON.stringify(st));
  }
}

// ---------- PNG optimisation ----------
const PYCWD = fs.mkdtempSync(path.join(os.tmpdir(), "xzg-shots-py-"));
function optimise(file) {
  const tool = ["oxipng", "pngquant"].find((t) => spawnSync("sh", ["-c", `command -v ${t}`]).status === 0);
  if (tool === "oxipng") spawnSync("oxipng", ["-o", "4", "--strip", "safe", "-q", file]);
  else if (tool === "pngquant") spawnSync("pngquant", ["--force", "--skip-if-larger", "--quality", "70-95", "--output", file, file]);
  const before = fs.statSync(file).size;
  if (before > 120 * 1024 || !tool) { // Pillow fallback: adaptive palette (no dither = crisp UI text) if it pays off
    // try 256, then fewer colours until <= 120 KB (UI screenshots have few colours; no dither keeps text crisp)
    const py = `import sys,os\nfrom PIL import Image\np=sys.argv[1]\nim=Image.open(p).convert("RGB")\nfor n in (256,128,96,64):\n  q=im.quantize(n,method=Image.Quantize.MEDIANCUT,dither=Image.Dither.NONE)\n  q.save(p+".q.png",optimize=True)\n  if os.path.getsize(p+".q.png")<=122880: break`;
    const r = spawnSync("python3", ["-E", "-c", py, file], { cwd: PYCWD }); // empty cwd: nothing importable from it
    const q = file + ".q.png";
    if (r.status === 0 && fs.existsSync(q)) { if (fs.statSync(q).size < before) fs.renameSync(q, file); else fs.unlinkSync(q); }
  }
  return fs.statSync(file).size;
}

// ---------- main ----------
const entries = loadSpec(specPath).filter((e) => (!only || only.includes(e.name)));
if (!entries.length) { console.error("no entries"); process.exit(2); }
fs.mkdirSync(outDir, { recursive: true });
const mock = await startMock();
const browser = await chromium.launch({ headless: true, ...(CHROME ? { executablePath: CHROME } : {}), args: ["--hide-scrollbars", "--font-render-hinting=none", "--disable-lcd-text", "--force-color-profile=srgb"] });
let failed = 0;
const report = [];
for (const e of entries) {
  if (e.status === "static" || !e.steps) { console.log(`skip  ${e.name} (${e.status === "static" ? "static" : "no steps"})`); continue; }
  const theme = args.theme || e.theme || "light";
  const [w, hRaw] = String(e.viewport || "1280x900").split("x");
  const fullPage = hRaw === "full-page";
  const mobile = !!e.mobile;
  const ctx = await browser.newContext({ viewport: { width: Number(w), height: fullPage ? 900 : Number(hRaw) },
    deviceScaleFactor: e.scale || (mobile ? 2 : 1), isMobile: mobile, hasTouch: mobile, locale: "en-US", timezoneId: "Europe/Berlin",
    colorScheme: theme, reducedMotion: "reduce" });
  await ctx.addInitScript(([th]) => {
    try { localStorage.setItem("selected-theme", th); localStorage.setItem("selected-lang", "en"); localStorage.setItem("shv_sdnv_frst_t", "1"); } catch { }
    const D = Date; const fixed = new D("2026-12-24T18:16:47+01:00").getTime(), t0 = D.now(); // stable clock
    globalThis.Date = class extends D { constructor(...a) { super(...(a.length ? a : [fixed + (D.now() - t0)])); } static now() { return fixed + (D.now() - t0); } };
  }, [theme]);
  const page = await ctx.newPage();
  const errs = [];
  page.on("pageerror", (x) => errs.push(String(x).slice(0, 160)));
  const t0 = Date.now();
  try {
    for (const st of e.steps) await runStep(page, st, { entry: e });
    await page.mouse.move(0, 0);
    await page.waitForTimeout(e.settleMs || 600);
    const crop = e.shot || { full: true };
    const locs = [];
    for (const c of crop.cards || []) locs.push(await cardLocator(page, c)); // several cards: their union box
    if (crop.card) locs.push(await cardLocator(page, crop));
    else if (crop.sel) locs.push(page.locator(crop.sel).filter({ visible: true }).first());
    const loc = locs.length === 1 ? locs[0] : null;
    const text = locs.length > 1 ? (await Promise.all(locs.map((l) => l.innerText()))).join(" ") : await (loc ? loc.evaluate((n) => n.innerText + " " + [...n.querySelectorAll("input,textarea")].map((i) => i.value).join(" "))
      : page.evaluate(() => document.body.innerText + " " + [...document.querySelectorAll("input,textarea")].map((i) => i.value).join(" ")));
    const bad = scanText(text);
    if (bad.length) throw new Error("non-synthetic data on screen: " + bad.slice(0, 8).join(", "));
    if (!args.check) {
      const file = path.join(outDir, e.name + ".png");
      const pad = crop.pad || 0;
      if (locs.length) {
        // element crops: grow the window so nothing scrolls (no sticky top bar over the element), then clip
        const box = async () => { const bs = []; for (const l of locs) { const b = await l.boundingBox(); if (!b) throw new Error("crop target not visible"); bs.push(b); }
          const x = Math.min(...bs.map((b) => b.x)), y = Math.min(...bs.map((b) => b.y));
          return { x, y, width: Math.max(...bs.map((b) => b.x + b.width)) - x, height: Math.max(...bs.map((b) => b.y + b.height)) - y }; };
        const b = await box();
        if (b.y + b.height > page.viewportSize().height) {
          await page.setViewportSize({ width: Number(w), height: Math.ceil(b.y + b.height + pad + 20) });
          await page.waitForTimeout(400);
        }
        await page.evaluate(() => window.scrollTo(0, 0));
        const b2 = await box();
        await page.screenshot({ path: file, clip: { x: Math.max(0, b2.x - pad), y: Math.max(0, b2.y - pad), width: b2.width + 2 * pad, height: b2.height + 2 * pad } });
      } else await page.screenshot({ path: file, fullPage });
      const size = optimise(file);
      report.push({ name: e.name, kb: Math.round(size / 1024), s: ((Date.now() - t0) / 1000).toFixed(1) });
      console.log(`ok    ${e.name}.png  ${Math.round(size / 1024)} KB${size > 120 * 1024 ? "  (> 120 KB)" : ""}${errs.length ? "  page errors: " + errs.join(" | ") : ""}`);
    } else console.log(`check ${e.name}: clean`);
  } catch (x) {
    failed++;
    console.log(`FAIL  ${e.name}: ${String(x.message || x).split("\n")[0]}`);
    if (args.debug) await page.screenshot({ path: path.join(outDir, e.name + ".fail.png") }).catch(() => {});
  }
  await ctx.close();
  if (failed && !args["keep-going"] && !args.check) break;
}
await browser.close();
if (mock) mock.kill();
console.log(`${report.length} written, ${failed} failed -> ${outDir}`);
process.exit(failed ? 1 : 0);
