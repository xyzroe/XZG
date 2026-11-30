// Local web UI dev server: serves websrc/ directly (no gulp, no flashing) and proxies the firmware API to a real device.
//   node tools/web/devserver.mjs <device-ip> [port=3000]
// Edit websrc/*, the page reloads itself. Flash the device only when C code changes.
import http from "node:http";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const [device, portArg = "3000"] = process.argv.slice(2);
if (!device) { console.error("usage: node tools/web/devserver.mjs <device-ip> [port]"); process.exit(1); }
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../../websrc");
const types = { ".html": "text/html", ".js": "application/javascript", ".css": "text/css", ".json": "application/json", ".svg": "image/svg+xml", ".png": "image/png", ".ico": "image/x-icon" };
const rd = (p) => fs.readFileSync(path.join(root, p));

// live reload
const reloaders = new Set();
let timer;
fs.watch(root, { recursive: true }, () => { clearTimeout(timer); timer = setTimeout(() => reloaders.forEach((r) => r.write("data: reload\n\n")), 150); });
const reloadSnippet = `<script>new EventSource("/__reload").onmessage=()=>location.reload()</script>`;

function local(url) {
  const p = decodeURIComponent(url.split("?")[0]);
  if (p === "/css/style.css") return [Buffer.concat([rd("css/custom.css"), Buffer.from("\n"), rd("css/bootstrap.min.css")]), ".css"];
  if (p === "/boards.json") return [rd("boards/boards.json"), ".json"];
  const m = p.match(/^\/(js|img|html|json|img\/vendors|css\/vendors)\/([\w.\-]+)$/);
  if (m) {
    const f = `${m[1]}/${m[2].replace(/\.gz$/, "")}`; // device serves *.gz, sources are plain
    if (fs.existsSync(path.join(root, f))) return [rd(f), path.extname(f)];
  }
  // page routes of the firmware (/, /general, ...) all serve the loader
  if (/^\/([a-z]+)?$/.test(p) && !["/api", "/events", "/update", "/saveParams", "/logout", "/login", "/partinfo", "/backup", "/restore"].includes(p)) {
    return [Buffer.from(rd("html/loader.html").toString().replace("</body>", reloadSnippet + "</body>")), ".html"];
  }
  return null;
}

http.createServer((req, res) => {
  if (req.url === "/__reload") {
    res.writeHead(200, { "Content-Type": "text/event-stream", "Cache-Control": "no-cache" });
    res.write(": ok\n\n"); reloaders.add(res); req.on("close", () => reloaders.delete(res)); return;
  }
  // optional mock responses: XZG_MOCK=<dir> serves <dir>/<path>.json for GET (e.g. /partinfo -> <dir>/partinfo.json)
  const mock = process.env.XZG_MOCK && req.method === "GET" && path.join(process.env.XZG_MOCK, req.url.split("?")[0] + ".json");
  if (mock && fs.existsSync(mock)) { res.writeHead(200, { "Content-Type": "application/json" }); return res.end(fs.readFileSync(mock)); }
  try {
    const hit = req.method === "GET" ? local(req.url) : null;
    if (hit) { res.writeHead(200, { "Content-Type": types[hit[1]] || "application/octet-stream", "Cache-Control": "no-store" }); return res.end(hit[0]); }
  } catch (e) { res.writeHead(500); return res.end(String(e)); }
  // everything else -> the device (streams, so SSE works)
  const up = http.request({ host: device, port: 80, path: req.url, method: req.method, headers: { ...req.headers, host: device } }, (r) => {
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
