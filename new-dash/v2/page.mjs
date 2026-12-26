// Shared by server.mjs and the screenshot run. The page lives in web/ (snapshot of the v2 sources);
// shared assets (i18next, logo, base translations) come from the firmware websrc/.
// ?mock=<full|minimal|degraded> injects fixtures.json + mock.js.
import { readFileSync, existsSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { dirname, join, extname } from "node:path";
const dir = dirname(fileURLToPath(import.meta.url)), own = join(dir, "web"), fw = join(dir, "../../websrc");
const TYPES = { ".html": "text/html; charset=utf-8", ".css": "text/css", ".js": "application/javascript", ".json": "application/json", ".svg": "image/svg+xml" };
export function page(mock) {
  let h = readFileSync(join(own, "html/dash.html"), "utf8");
  if (mock) h = h.replace("<head>", () => `<head><script>window.__FX=${readFileSync(join(dir, "fixtures.json"))}</script><script>${readFileSync(join(dir, "mock.js"))}</script>`);
  return h;
}
const merge = (a, b) => { for (const k in b) a[k] = b[k] && typeof b[k] === "object" ? merge(a[k] || {}, b[k]) : b[k]; return a; };
// static files of the page: /css/*, /js/*, /json/*, /img/*  -> [body, content-type] or null
export function asset(p) {
  const m = /^\/(css|js|json|img)\/([\w.\-]+)$/.exec(p);
  if (!m) return null;
  const f = [join(own, m[1], m[2]), join(fw, m[1], m[2])].find((x) => existsSync(x));
  if (!f) return null;
  if (m[1] === "json") {
    const extra = JSON.parse(readFileSync(join(dir, "i18n.json"), "utf8"))[m[2]] || {};
    return [JSON.stringify(merge(JSON.parse(readFileSync(f, "utf8")), extra)), TYPES[".json"]];
  }
  return [readFileSync(f), TYPES[extname(f)] || "application/octet-stream"];
}
