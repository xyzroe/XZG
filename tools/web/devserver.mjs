// Local web UI dev server: serves websrc/ directly (no gulp, no flashing) and proxies the firmware API to a real device.
//   node tools/web/devserver.mjs <device-ip> [port=3000]
// Edit websrc/*, the page reloads itself. Flash the device only when C code changes.
// Without hardware: "mock-<name>" instead of the IP (mock-full, mock-zigbee, ...) serves fixtures/mocks only.
// Translations (docs/I18N.md): fetched from GitHub main like a dev build; XZG_I18N=local serves websrc/json/<lang>.json
// in their place (/__raw/), XZG_I18N=offline makes that fetch fail (English + notice).
import http from "node:http";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { createZigbeeMock } from "./mocks/zigbee.mjs";
import { createIrMock } from "./mocks/ir.mjs";
import { createBleMock } from "./mocks/ble.mjs";
import { createRadioFwMock } from "./mocks/radiofw.mjs";
import { createAutomationMock } from "./mocks/automation.mjs";
import { createGhMirrorMock } from "./mocks/ghmirror.mjs";
import { createRadioScanMock } from "./mocks/radioscan.mjs";
import { createRadioOpsMock } from "./mocks/radioops.mjs";

// Zigbee coordinator without hardware: /api/zigbee/* + zb_* events from mocks/zigbee.mjs (mock name "zigbee")
const zigbeeMock = createZigbeeMock();
const irMock = createIrMock(); // /api/ir/* + ir_* events (every mock)
const bleMock = createBleMock(); // the /ble page: /api/ble/*, ble_* events, settings (every mock)
const automationMock = createAutomationMock(); // the /automation page: /api/automation*, automation_* events (every mock)
const ghMirrorMock = createGhMirrorMock(); // General page ghMirror (docs/GITHUB_MIRROR.md)
const radioOpsMock = createRadioOpsMock(); // radio tools card: /api/radioops/*, radioops events (every mock)
const radioScanMock = createRadioScanMock(); // channel scan card: /api/radioscan/*, radioscan events (every mock)
const radioFwMock = createRadioFwMock(); // radio firmware card: /api/radiofw/*, radio_fw events (every mock), radioInfo of mock-full

const [device, portArg = "3000"] = process.argv.slice(2);
if (!device) { console.error("usage: node tools/web/devserver.mjs <device-ip> [port]"); process.exit(1); }
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../../websrc");
const types = { ".html": "text/html", ".js": "application/javascript", ".css": "text/css", ".json": "application/json", ".svg": "image/svg+xml", ".png": "image/png", ".ico": "image/x-icon" };
const rd = (p) => fs.readFileSync(path.join(root, p));

// device switcher (dev only): any gateway by alias/IP, or virtual data from tools/web/mock-fixtures.json
//   http://localhost:3000/?dev=89 | ?dev=192.168.168.5 | ?dev=mock-full (full|minimal|degraded|s3)  - sticky via the dxdev cookie
const ALIAS = { 82: "192.168.168.82", 86: "192.168.168.86", 87: "192.168.168.87", 88: "192.168.168.88", 89: "192.168.168.89" };
// a fixture with "extends" = another fixture whose root is overridden by "root" (keys set to null are removed)
const fixtures = () => {
  const all = JSON.parse(fs.readFileSync(path.resolve(path.dirname(fileURLToPath(import.meta.url)), "mock-fixtures.json")));
  for (const [k, f] of Object.entries(all)) if (f.extends && all[f.extends]) {
    const root = Object.assign({}, all[f.extends].root, f.root);
    for (const n in root) if (root[n] === null) delete root[n];
    all[k] = Object.assign({}, all[f.extends], { root });
  }
  return all;
};
function pick(req) {
  const m = /(?:^|; )dxdev=([^;]+)/.exec(req.headers.cookie || ""), v = m ? decodeURIComponent(m[1]) : "";
  if (v.startsWith("mock-")) return { mock: v.slice(5), host: device };
  if (device.startsWith("mock-")) return { mock: device.slice(5), host: device }; // "node devserver.mjs mock-zigbee": no device at all
  return { host: ALIAS[v] || (/^\d+(\.\d+){3}$/.test(v) ? v : device) };
}
function mockSse(res, name) {
  res.writeHead(200, { "Content-Type": "text/event-stream", "Cache-Control": "no-cache" });
  res.write("retry: 2000\n: connected\n\n");
  irMock.attachSse(res);
  bleMock.attachSse(res);
  radioFwMock.attachSse(res);
  automationMock.attachSse(res);
  radioScanMock.attachSse(res);
  radioOpsMock.attachSse(res);
  if (name.startsWith("zigbee")) zigbeeMock.attachSse(res); // + zb_status/zb_device/zb_state/zb_event/zb_permit
  const t = setInterval(() => res.write(`event: root_update\ndata: ${JSON.stringify({ ...(fixtures()[name]?.root || {}), ...bleMock.root(), uptime: (fixtures()[name]?.root.uptime || 0) + (Date.now() - t0), localTime: (d => `${d.toDateString().slice(0, 10)} ${d.toTimeString().slice(0, 8)} ${d.getFullYear()}`)(new Date()) })}\n\nevent: root_update\ndata: finish\n\n`), 1000);
  const t0 = Date.now(); res.on("close", () => clearInterval(t));
}
const devSnippet = `<script>fetch("/__devices").then(r=>r.json()).then(d=>{const c=/(?:^|; )dxdev=([^;]+)/.exec(document.cookie),s=document.createElement("select");s.style.cssText="position:fixed;left:6px;bottom:6px;z-index:99999;opacity:.75;font-size:11px";s.innerHTML=d.map(x=>'<option value="'+x.id+'">'+x.id+' '+x.name+'</option>').join("");s.value=c?decodeURIComponent(c[1]):"";s.onchange=()=>{location.href="/?dev="+s.value};document.body.appendChild(s)})</script>`;

// live reload
const reloaders = new Set();
let timer;
fs.watch(root, { recursive: true }, () => { clearTimeout(timer); timer = setTimeout(() => reloaders.forEach((r) => r.write("data: reload\n\n")), 150); });
const reloadSnippet = `<script>new EventSource("/__reload").onmessage=()=>location.reload()</script>` + devSnippet;

const i18nMode = process.env.XZG_I18N || "github";
const i18nSnippet = i18nMode === "github" ? "" : '<script>var xzgI18nRaw="/__raw/";</script>';
function local(url) {
  const p = decodeURIComponent(url.split("?")[0]);
  const raw = p.match(/^\/__raw\/[\w.\-]+\/websrc\/json\/([a-z]{2})\.json$/);
  if (raw && i18nMode === "local" && fs.existsSync(path.join(root, "json", raw[1] + ".json"))) return [rd("json/" + raw[1] + ".json"), ".json"];
  if (p === "/css/style.css") return [Buffer.concat([rd("css/custom.css"), Buffer.from("\n"), rd("css/bootstrap.min.css")]), ".css"];
  if (p === "/boards.json") return [rd("boards/boards.json"), ".json"];
  const m = p.match(/^\/(js|img|html|json|img\/vendors|css\/vendors)\/([\w.\-]+)$/);
  if (m) {
    const f = `${m[1]}/${m[2].replace(/\.gz$/, "")}`; // device serves *.gz, sources are plain
    if (fs.existsSync(path.join(root, f))) return [rd(f), path.extname(f)];
  }
  // page routes of the firmware (/, /general, ...) all serve the loader
  if (/^\/([a-z]+)?$/.test(p) && !["/api", "/events", "/update", "/saveParams", "/logout", "/login", "/partinfo", "/backup", "/restore"].includes(p)) {
    return [Buffer.from(rd("html/loader.html").toString().replace("</body>", i18nSnippet + reloadSnippet + "</body>")), ".html"];
  }
  return null;
}

http.createServer((req, res) => {
  if (req.url === "/__reload") {
    res.writeHead(200, { "Content-Type": "text/event-stream", "Cache-Control": "no-cache" });
    res.write(": ok\n\n"); reloaders.add(res); req.on("close", () => reloaders.delete(res)); return;
  }
  const u = new URL(req.url, "http://x");
  if (u.pathname === "/__devices") {
    res.writeHead(200, { "Content-Type": "application/json" });
    return res.end(JSON.stringify([...(Object.values(ALIAS).includes(device) ? [] : [{ id: "", name: "default " + device }]), ...Object.keys(ALIAS).map((k) => ({ id: k, name: ALIAS[k] })), ...Object.keys(fixtures()).map((k) => ({ id: "mock-" + k, name: "virtual data" }))]));
  }
  if (u.searchParams.has("dev")) { // /?dev=89 -> sticky cookie, then back to the clean URL
    u.searchParams.delete("dev");
    res.writeHead(302, { "Set-Cookie": `dxdev=${encodeURIComponent(new URL(req.url, "http://x").searchParams.get("dev"))}; Path=/; SameSite=Lax`, Location: u.pathname + u.search });
    return res.end();
  }
  const sel = pick(req);
  if (ghMirrorMock.handle(req, res, u, sel.mock)) return;
  if (sel.mock && irMock.handle(req, res, u)) return;
  if (sel.mock && bleMock.handle(req, res, u)) return;
  if (sel.mock && automationMock.handle(req, res, u)) return;
  if (sel.mock && radioScanMock.handle(req, res, u)) return;
  if (sel.mock && radioOpsMock.handle(req, res, u)) return;
  if (sel.mock && radioFwMock.handle(req, res, u, sel.mock)) return;
  if (sel.mock && zigbeeMock.handle(req, res, u)) return; // /api/zigbee/* is served by the mock, GET and POST
  if (sel.mock && req.method === "GET" && !local(req.url)) {
    const fx = fixtures()[sel.mock] || (fixtures()["full"] && sel.mock.startsWith("zigbee") ? fixtures()["full"] : undefined), q = u.searchParams; // zigbee: only /api/zigbee/* is its own, the rest = mock-full
    if (u.pathname === "/events") return mockSse(res, sel.mock);
    let body = u.pathname === "/api" && q.get("action") === "0" && q.get("page") === "14" ? irMock.cfg
      : u.pathname === "/api" && ((q.get("action") === "0" && q.get("page") === "0") || (q.get("action") === "1" && q.get("param") === "root")) ? fx?.root && { ...fx.root, ...bleMock.root(), ...ghMirrorMock.root() }
      : u.pathname === "/api" && q.get("action") === "1" && ["radioInfo", "chip"].includes(q.get("param")) ? fx[q.get("param")] === undefined ? undefined : fx[q.get("param") === "radioInfo" ? "radioInfo" : q.get("param")] : undefined;
    if (body === undefined && sel.mock.startsWith("zigbee") && u.pathname === "/api" && q.get("action") === "1" && q.get("param") === "hwState") body = { status: 0, attention: false, board: "", vendor: "", logo: "", css: "" }; // no device behind this mock
    if (body !== undefined) { res.writeHead(200, { "Content-Type": "application/json", "Cache-Control": "no-store" }); return res.end(JSON.stringify(body)); }
  }
  // optional mock responses: XZG_MOCK=<dir> serves <dir>/<path>.json for GET (e.g. /partinfo -> <dir>/partinfo.json)
  const mock = process.env.XZG_MOCK && req.method === "GET" && path.join(process.env.XZG_MOCK, req.url.split("?")[0] + ".json");
  if (mock && fs.existsSync(mock)) { res.writeHead(200, { "Content-Type": "application/json" }); return res.end(fs.readFileSync(mock)); }
  try {
    const hit = req.method === "GET" ? local(req.url) : null;
    if (hit) { res.writeHead(200, { "Content-Type": types[hit[1]] || "application/octet-stream", "Cache-Control": "no-store" }); return res.end(hit[0]); }
  } catch (e) { res.writeHead(500); return res.end(String(e)); }
  // everything else -> the device (streams, so SSE works)
  const up = http.request({ host: sel.host, port: 80, path: req.url, method: req.method, headers: { ...req.headers, host: sel.host, ...(req.headers.origin === "http://" + req.headers.host && { origin: "http://" + sel.host }) } }, (r) => {
    res.writeHead(r.statusCode, { ...r.headers, "Cache-Control": "no-store" }); r.pipe(res);
  });
  up.on("error", (e) => {
    if (res.headersSent) {
      res.destroy(); // device dropped mid-stream (reboot, flash)
    } else {
      res.writeHead(502);
      res.end("device unreachable: " + e.message);
    }
    up.destroy();
  });
  res.on("close", () => up.destroy());
  req.pipe(up);
}).listen(+portArg, () => console.log(`web UI dev server: http://localhost:${portArg}  (device ${device})`));
