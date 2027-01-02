#!/usr/bin/env node
// Mock XZG device for reproducible screenshots: serves websrc/ like the firmware and answers the API with
// SYNTHETIC data from fixtures/ (no real board, no real addresses). Used by shoot.mjs, also handy by hand:
//   node tools/screenshots/mock_device.mjs [port=3100]          ->  http://localhost:3100/
// Profiles (fixtures/profiles.json) are overlays on fixtures/device.json, picked per browser with
//   http://localhost:3100/?mock=olizig,leds   (sticky through the "xzgmock" cookie; ?mock= clears it)
// Endpoints: /api?action=0|1|2|3|7|8, /saveParams, /partinfo, /fs/*, /coredump*, /events (SSE root_update +
// zb_*), /log-stream (SSE), /api/zigbee/* (tools/web/mocks/zigbee.mjs with a synthetic seed), /api/zbota/*,
// /login, /logout, /backup. Writes are accepted and ignored (state does not change), except Zigbee.
import fs from "node:fs";
import http from "node:http";
import os from "node:os";
import path from "node:path";
import { EventEmitter } from "node:events";
import { fileURLToPath } from "node:url";
import { createZigbeeMock } from "../web/mocks/zigbee.mjs";
import { createIrMock } from "../web/mocks/ir.mjs";
import { createAutomationMock } from "../web/mocks/automation.mjs";
import { createRadioScanMock } from "../web/mocks/radioscan.mjs";
import { createRadioOpsMock } from "../web/mocks/radioops.mjs";
import { createBleMock } from "../web/mocks/ble.mjs";
import { createRadioFwMock } from "../web/mocks/radiofw.mjs";
const irMock = createIrMock(), bleMock = createBleMock(), radioFwMock = createRadioFwMock();
// AU_EMPTY: do not read the component's example rules (managed_components is not in git); ours are seeded below
process.env.AU_EMPTY = "1";
const autoMock = createAutomationMock(), scanMock = createRadioScanMock(), opsMock = createRadioOpsMock();

const here = path.dirname(fileURLToPath(import.meta.url));
const repo = path.resolve(here, "../..");
const web = path.join(repo, "websrc");
const fx = (n) => JSON.parse(fs.readFileSync(path.join(here, "fixtures", n), "utf8"));
const device = fx("device.json");
const profiles = fx("profiles.json");
const types = { ".html": "text/html; charset=utf-8", ".js": "application/javascript", ".css": "text/css", ".json": "application/json",
  ".svg": "image/svg+xml", ".png": "image/png", ".ico": "image/x-icon", ".webp": "image/webp", ".woff2": "font/woff2" };

const isObj = (v) => v && typeof v === "object" && !Array.isArray(v);
const merge = (a, b) => {
  const o = { ...a };
  for (const k of Object.keys(b || {})) if (b[k] === null) delete o[k]; else o[k] = isObj(o[k]) && isObj(b[k]) ? merge(o[k], b[k]) : b[k]; // null = remove the key
  return o;
};
// device data for a list of profile names (root overlay goes into page 0/5 and param root too)
function view(names) {
  let d = device, zb = "full";
  for (const n of names) {
    const p = profiles[n];
    if (!p) continue;
    if (p.zigbee) zb = p.zigbee;
    if (p.pages) d = merge(d, { pages: p.pages });
    if (p.params) d = merge(d, { params: p.params });
    if (p.partinfo) d = merge(d, { partinfo: p.partinfo });
    if (p.root) d = merge(d, { pages: { 0: p.root, 5: p.root }, params: { root: p.root } });
    if (p.irStatus !== undefined) d = { ...d, irStatus: p.irStatus }; // dashboard tests: override of /api/ir/status (false = 404)
    if (p.radioInfo) d = { ...d, params: { ...d.params, radioInfo: p.radioInfo } }; // arrays are replaced, not merged
  }
  return { ...d, zb };
}

// Zigbee: one stateful mock per seed; "off" = coordinator disabled (zbPort 0)
function seedFile(name) {
  const s = fx(name === "one" ? "zigbee-one.json" : "zigbee.json");
  if (name === "off") s.settings.zbPort = 0;
  const f = path.join(os.tmpdir(), `xzg-shots-zigbee-${name}-${process.pid}.json`);
  fs.writeFileSync(f, JSON.stringify(s));
  return [f, s];
}
function fakeCall(mock, method, url, body, headers = {}) { // drive a mock without a socket (seed groups and rules)
  const req = new EventEmitter();
  Object.assign(req, { method, url, headers });
  const res = { writeHead() {}, end() {}, write() {}, on() {} };
  mock.handle(req, res, new URL(url, "http://x"));
  setImmediate(() => { req.emit("data", Buffer.from(JSON.stringify(body))); req.emit("end"); });
}
const zigbee = {};
for (const n of ["full", "one", "off"]) {
  const [f, s] = seedFile(n);
  zigbee[n] = createZigbeeMock(f);
  for (const g of s.groups || []) {
    fakeCall(zigbee[n], "POST", "/api/zigbee/groups", { action: "create", id: g.id, name: g.name });
    if (g.state && Object.keys(g.state).length) setTimeout(() => fakeCall(zigbee[n], "POST", "/api/zigbee/groups", { action: "set", id: g.id, values: g.state }), 50);
  }
}

fakeCall(autoMock, "POST", "/api/automation/rules", fx("automations.json"), { "x-xzg": "1" });

const zones = (() => {
  const t = fs.readFileSync(path.join(repo, "main/const/zones.h"), "utf8");
  return [...t.matchAll(/\{"([^"]+)",\s*"[^"]*"\}/g)].map((m) => m[1]);
})();

const rd = (p) => fs.readFileSync(path.join(web, p));
function local(p) {
  if (p === "/css/style.css") return [Buffer.concat([rd("css/custom.css"), Buffer.from("\n"), rd("css/bootstrap.min.css")]), ".css"];
  if (p === "/boards.json") return [rd("boards/boards.json"), ".json"];
  if (p === "/login") return [rd("html/login.html"), ".html"];
  const m = p.match(/^\/(js|img|html|json|css|img\/vendors|css\/vendors)\/([\w.\-]+)$/);
  if (m) {
    const f = `${m[1]}/${m[2].replace(/\.gz$/, "")}`; // the device serves *.gz, sources are plain
    if (fs.existsSync(path.join(web, f))) return [rd(f), path.extname(f)];
  }
  if (/^\/([a-z]+)?$/.test(p) && !["/api", "/events", "/update", "/saveParams", "/logout", "/partinfo", "/backup", "/restore"].includes(p))
    return [rd("html/loader.html"), ".html"]; // page routes (/, /general, ...) all serve the SPA shell
  return null;
}

const port = Number(process.argv[2] || process.env.PORT || 3100);
const json = (res, obj, code = 200) => { res.writeHead(code, { "Content-Type": "application/json", "Cache-Control": "no-store" }); res.end(JSON.stringify(obj)); };
const text = (res, t, code = 200) => { res.writeHead(code, { "Content-Type": "text/plain", "Cache-Control": "no-store" }); res.end(t); };
const sse = (res) => { res.writeHead(200, { "Content-Type": "text/event-stream", "Cache-Control": "no-cache", Connection: "keep-alive" }); res.write("retry: 2000\n: connected\n\n"); };
const drain = (req) => new Promise((r) => { req.on("data", () => {}); req.on("end", r); req.on("error", r); });

http.createServer(async (req, res) => {
  const u = new URL(req.url, "http://x"), q = u.searchParams, p = decodeURIComponent(u.pathname);
  // profile selection: ?mock=a,b on any page load sets the cookie
  let names = (/(?:^|; )xzgmock=([^;]*)/.exec(req.headers.cookie || "") || [])[1];
  const setCookie = [];
  if (q.has("mock") && local(p)) { names = q.get("mock"); setCookie.push(`xzgmock=${encodeURIComponent(names)}; Path=/`); }
  const list = decodeURIComponent(names || "").split(",").filter(Boolean);
  const d = view(list), zb = zigbee[d.zb] || zigbee.full;
  if (setCookie.length) res.setHeader("Set-Cookie", setCookie);

  // profile "loader": the page of the loader program (tools/bridge/web/loader.html) with a synthetic /status,
  // shape as in tools/bridge/main/loader_web.c h_status(). POSTs answer "ok" and change nothing.
  if (list.includes("loader")) {
    if (p === "/status") return json(res, { ver: "20261228", ip: "eth 192.168.1.50", mac: "AA:BB:CC:00:00:0D", app: 1, busy: 0, ph: "i", done: 0,
      total: 0, err: 0, rec: 0, fs: "ok", certs: 3, proto: 2, auth: 0, last: 1, op: 0, variant: "esp32s3-8mb", good: "20261228 (abc1234)",
      gsha: "aabbcc" + "5e".repeat(29), grel: 1, gsame: 0, crash: 0, msg: "" });
    if (req.method === "POST") { await drain(req); return text(res, "ok"); }
    if (p === "/" || p === "/index.html") {
      res.writeHead(200, { "Content-Type": "text/html", "Cache-Control": "no-store" });
      const web = path.join(repo, "tools/bridge/web"); // the CSS is put in as tools/bridge/web/pack.py does
      return res.end(fs.readFileSync(path.join(web, "loader.html"), "utf8").replace("/*page.css*/", fs.readFileSync(path.join(web, "page.css"), "utf8")));
    }
  }
  if (p === "/api/zigbee/network" && req.method === "GET") { // synthetic network info (the key itself is a made-up value)
    const st = zb.state?.status || {};
    return json(res, { exists: true, channel: 11, panId: "0x6a1e", extPanId: "aa:bb:cc:dd:ee:ff:00:11", keyKnown: true,
                       ...(q.has("key") ? { key: "00 11 22 33 44 55 66 77 88 99 aa bb cc dd ee ff" } : {}) });
  }
  // Hardware page: its pin check (saveParams with check=1) expects JSON, not "ok"
  if (p === "/saveParams" && req.method === "POST" && /\/hardware$/.test(req.headers.referer || "")) {
    await drain(req);
    return json(res, { used: [], in: [], bad: [] });
  }
  if (p.startsWith("/api/zigbee/") || (p === "/saveParams" && req.method === "POST")) {
    if (zb.handle(req, res, u)) return;
  }
  if (p.startsWith("/api/zbota/")) {
    if (req.method !== "GET") { await drain(req); return json(res, { ok: true }); }
    const ieee = q.get("ieee");
    if (!ieee) return json(res, { ok: false, error: "ieee" }, 400);
    return json(res, ieee === d.zbota.ieee ? d.zbota : { ...d.zbota, ieee, dev: { known: false } });
  }
  if (p === "/json/lang.json") { // the device serves the language file it has downloaded; here always English
    res.writeHead(200, { "Content-Type": "application/json", "X-Lang": "en", "X-Lang-Want": "en", "X-Lang-State": "ok" });
    return res.end(rd("json/en.json"));
  }
  if (autoMock.handle(req, res, u) || scanMock.handle(req, res, u) || opsMock.handle(req, res, u)) return;
  if (p === "/api/ir/_rx") { irMock.rx(); return text(res, "ok"); } // mock-only trigger for the dashboard receive flash
  if (p === "/api/ir/status" && d.irStatus !== undefined) return d.irStatus === false ? text(res, "not found", 404) : json(res, d.irStatus);
  if (irMock.handle(req, res, u) || bleMock.handle(req, res, u) || radioFwMock.handle(req, res, u, String(names || "").includes("radiofw") ? "full" : "")) return;
  if (p === "/api" && q.get("action") === "0" && q.get("page") === "14") return json(res, irMock.cfg);
  if (p === "/api") {
    const a = q.get("action");
    if (a === "0") return json(res, d.pages[q.get("page")] ?? {});
    if (a === "1") {
      const k = q.get("param");
      if (k === "timeZones") return json(res, zones);
      if (k === "radioInfo" && q.get("uart")) return json(res, d.params.radioInfo.find((r) => r.uart === Number(q.get("uart"))) || { uart: Number(q.get("uart")), ok: false, reason: "raw" });
      if (k === "hw") return json(res, d.pages[9]); // same object as the Hardware page
      if (k in d.params) return json(res, d.params[k]);
      return text(res, "Unknown param", 404);
    }
    if (a === "2") return text(res, "ok");
    if (a === "3") return json(res, d.wifiScan);
    if (a === "7") return json(res, { connected: false });
    if (a === "8") return text(res, "ok");
    return text(res, "bad action", 400);
  }
  if (p === "/events") {
    sse(res);
    if (d.irStatus) irMock.seed(d.irStatus);
    zb.attachSse(res); irMock.attachSse(res); bleMock.attachSse(res); radioFwMock.attachSse?.(res); autoMock.attachSse(res); scanMock.attachSse(res); opsMock.attachSse(res);
    const dump = () => { const r = d.pages[0]; for (const k of Object.keys(r)) res.write(`event: root_update\ndata: ${JSON.stringify({ [k]: r[k] })}\n\n`); res.write("event: root_update\ndata: finish\n\n"); };
    dump();
    const ota = () => { if (d.zbota && d.zbota.state === "transfer") res.write(`event: zb_ota\ndata: ${JSON.stringify({ ieee: d.zbota.ieee, state: "transfer", pct: d.zbota.pct })}\n\n`); };
    setTimeout(ota, 300);
    const t = setInterval(() => { dump(); ota(); }, 2000);
    return res.on("close", () => clearInterval(t));
  }
  if (p === "/log-stream") {
    sse(res);
    let i = 0;
    const next = () => { res.write(`data: ${d.logLines[i % d.logLines.length]}\n\n`); i++; };
    for (; i < d.logLines.length - 1;) next(); // the viewer starts with a filled screen
    const t = setInterval(next, 1500);
    return res.on("close", () => clearInterval(t));
  }
  if (p === "/partinfo") return json(res, d.partinfo);
  if (p === "/fs/list") {
    const fp = (q.get("path") || "/fs_data").replace(/\/+$/, "") || "/fs_data";
    return d.fs[fp] ? json(res, d.fs[fp]) : text(res, "bad path", 400);
  }
  if (p === "/fs/get") return text(res, "synthetic file content\n");
  if (p === "/coredump.bin") return text(res, "no dump", 404);
  if (p === "/backup") return json(res, { synthetic: true });
  if (p === "/logout") { res.writeHead(302, { Location: "/login" }); return res.end(); }
  if (req.method !== "GET") { await drain(req); return text(res, "ok"); }
  const hit = local(p);
  if (hit) {
    res.writeHead(200, { "Content-Type": types[hit[1]] || "application/octet-stream", "Cache-Control": "no-store" });
    return res.end(hit[0]);
  }
  text(res, "not found", 404);
}).listen(port, "127.0.0.1", () => console.log(`mock device: http://localhost:${port}/  (profiles: ${Object.keys(profiles).join(", ")})`));
