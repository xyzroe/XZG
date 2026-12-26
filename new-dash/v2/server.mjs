// Zero-dependency dev server: node server.mjs <device-ip> [port=3100]
// Serves the dashboard assembled from web/ (page.mjs; /?mock=full|minimal|degraded = fixtures) and proxies /api, /events, /log-stream (SSE streamed unbuffered) to the device. GET only.
import http from "node:http";
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { dirname, join } from "node:path";
import { page, asset } from "./page.mjs";
const [ip, port = "3100"] = process.argv.slice(2);
if (!ip) { console.error("usage: node server.mjs <device-ip> [port]"); process.exit(1); }
const dir = dirname(fileURLToPath(import.meta.url));
const FILES = { "/fixtures.json": ["fixtures.json", "application/json"] };
const PROXY = ["/api", "/events", "/log-stream"];
// FANOUT: the device allows only 3 /events clients -> one shared upstream per path, fanned out to all browsers
const FAN = {};
function fan(path, req, res) {
  let f = FAN[path];
  if (!f) {
    f = FAN[path] = { subs: new Set(), head: null, up: null, buf: "" };
    const connect = () => {
      f.up = http.request({ host: ip, port: 80, path: req.url, method: "GET", headers: { accept: "text/event-stream" } }, (r) => {
        if (r.statusCode !== 200) { r.resume(); setTimeout(connect, 3000); return; }
        r.on("data", (c) => { for (const s of f.subs) s.write(c); });
        r.on("end", () => setTimeout(connect, 2000));
      });
      f.up.on("error", () => setTimeout(connect, 3000));
      f.up.end();
    };
    connect();
  }
  res.writeHead(200, { "content-type": "text/event-stream", "cache-control": "no-cache", "x-accel-buffering": "no" });
  res.write("retry: 3000\n: connected\n\n");
  f.subs.add(res);
  req.on("close", () => f.subs.delete(res));
}
http.createServer((req, res) => {
  const path = new URL(req.url, "http://x").pathname;
  if (req.method !== "GET") { res.writeHead(405).end("read-only"); return; }
  if (path === "/" || path === "/index.html" || path === "/dash") {
    res.writeHead(200, { "content-type": "text/html; charset=utf-8", "cache-control": "no-store" }).end(page(new URL(req.url, "http://x").searchParams.get("mock")));
    return;
  }
  const st = asset(path);
  if (st) { res.writeHead(200, { "content-type": st[1], "cache-control": "no-store" }).end(st[0]); return; }
  if (FILES[path]) {
    try { res.writeHead(200, { "content-type": FILES[path][1], "cache-control": "no-store" }).end(readFileSync(join(dir, FILES[path][0]))); }
    catch { res.writeHead(404).end("not found"); }
    return;
  }
  if (!PROXY.some((p) => path === p)) { res.writeHead(404).end("not found"); return; }
  if (path === "/events" || path === "/log-stream") return fan(path, req, res);
  const up = http.request({ host: ip, port: 80, path: req.url, method: "GET", headers: { accept: req.headers.accept || "*/*" } }, (r) => {
    const sse = String(r.headers["content-type"] || "").includes("event-stream");
    res.writeHead(r.statusCode, { ...r.headers, ...(sse ? { "cache-control": "no-cache", "x-accel-buffering": "no" } : {}) });
    if (sse) res.flushHeaders();
    r.on("data", (c) => { res.write(c); });
    r.on("end", () => res.end());
  });
  up.on("error", (e) => { if (!res.headersSent) res.writeHead(502); res.end("device unreachable: " + e.message); });
  req.on("close", () => up.destroy());
  up.end();
}).listen(+port, () => console.log(`dashboard on http://localhost:${port}/ -> ${ip}`));
