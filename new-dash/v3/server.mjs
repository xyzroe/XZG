// Dashboard v3 dev server. node server.mjs [port=3200]
// /?dev=89|88|87|86|<ip>  real gateway (API/SSE proxied, read-only)   /?dev=mock-full|minimal|degraded|s3   virtual data
// /devices.json = list (the page shows a dev switcher when it exists; absent in firmware)
import http from "node:http";
import { readFileSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { dirname, join } from "node:path";
const port = +(process.argv[2] || 3200), dir = dirname(fileURLToPath(import.meta.url));
const DEV = { 86: "192.168.1.86", 87: "192.168.1.87", 88: "192.168.1.88", 89: "192.168.1.89" };
const NAMES = { 86: "ZB-GW03 (EZSP)", 87: "Olizig (migrated)", 88: "UZG-01 (TI)", 89: "OLIZIG (TI)" };
const ipOf = (d) => DEV[d] || (/^\d{1,3}(\.\d{1,3}){3}$/.test(d || "") ? d : null);
const fx = () => JSON.parse(readFileSync(join(dir, "fixtures.json")));
const FAN = {};
function fan(ip, path, req, res) {
  const key = ip + path; let f = FAN[key];
  if (!f) { f = FAN[key] = { subs: new Set() };
    const go = () => { const u = http.request({ host: ip, port: 80, path, method: "GET", headers: { accept: "text/event-stream" } }, (r) => {
      if (r.statusCode !== 200) { r.resume(); setTimeout(go, 3000); return; }
      r.on("data", (c) => { for (const s of f.subs) s.write(c); }); r.on("end", () => setTimeout(go, 2000)); });
      u.on("error", () => setTimeout(go, 3000)); u.end(); }; go(); }
  res.writeHead(200, { "content-type": "text/event-stream", "cache-control": "no-cache" });
  res.write("retry: 3000\n: connected\n\n"); f.subs.add(res); req.on("close", () => f.subs.delete(res));
}
http.createServer((req, res) => {
  const url = new URL(req.url, "http://x"), p = url.pathname;
  if (req.method !== "GET") return void res.writeHead(405).end("read-only");
  if (p === "/devices.json") return void res.writeHead(200, { "content-type": "application/json" }).end(JSON.stringify([
    ...Object.keys(DEV).map((k) => ({ id: k, name: NAMES[k] })), ...Object.keys(fx()).map((m) => ({ id: "mock-" + m, name: "virtual: " + m }))]));
  if (p === "/" || p === "/index.html") {
    const dev = url.searchParams.get("dev");
    if (!dev) return void res.writeHead(302, { location: "/?dev=89" }).end();
    return void res.writeHead(200, { "content-type": "text/html; charset=utf-8", "cache-control": "no-store", "set-cookie": `dev=${encodeURIComponent(dev)}; Path=/; SameSite=Lax` }).end(readFileSync(join(dir, "index.html")));
  }
  if (p === "/fixtures.json") return void res.writeHead(200, { "content-type": "application/json", "cache-control": "no-store" }).end(readFileSync(join(dir, "fixtures.json")));
  if (!["/api", "/events", "/log-stream"].includes(p)) return void res.writeHead(404).end("not found");
  let dev = null; try { dev = new URL(req.headers.referer || "").searchParams.get("dev"); } catch {}
  const ck = /(?:^|; )dev=([^;]+)/.exec(req.headers.cookie || ""); dev ||= ck && decodeURIComponent(ck[1]);
  const ip = ipOf(dev); if (!ip) return void res.writeHead(404).end("no device");
  if (p !== "/api") return fan(ip, p, req, res);
  const up = http.request({ host: ip, port: 80, path: req.url, method: "GET" }, (r) => { res.writeHead(r.statusCode, r.headers); r.pipe(res); });
  up.on("error", (e) => { if (!res.headersSent) res.writeHead(502); res.end("unreachable: " + e.message); }); req.on("close", () => up.destroy()); up.end();
}).listen(port, "0.0.0.0", () => console.log(`dashboard v3 on http://localhost:${port}/`));
