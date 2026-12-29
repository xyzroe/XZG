// GitHub mirror (docs/GITHUB_MIRROR.md) without hardware: the General page (page 1, saveParams pageId=1 with the firmware's
// ghMirror check), ghMirror in the root data, and /ghproxy/<GitHub URL>: a tiny prefix proxy, so XZG_GH_MIRROR=http://localhost:3000/ghproxy/
// sends the web UI's GitHub requests through the dev server (every mode).
const HOSTS = /^https:\/\/((raw|objects|release-assets)\.githubusercontent|(codeload\.|api\.)?github)\.com\//;

export function createGhMirrorMock() {
  let mirror = process.env.XZG_GH_MIRROR || "";
  const json = (res, code, b) => (res.writeHead(code, { "Content-Type": typeof b === "string" ? "text/plain" : "application/json", "Cache-Control": "no-store" }), res.end(typeof b === "string" ? b : JSON.stringify(b)));
  async function proxy(req, res, target) {
    if (!HOSTS.test(target)) return json(res, 403, "GitHub hosts only");
    try {
      const r = await fetch(target, { redirect: "follow", headers: { "User-Agent": "xzg-devserver" } }); // follows the CDN redirect itself
      res.writeHead(r.status, { "Content-Type": r.headers.get("content-type") || "application/octet-stream", "Access-Control-Allow-Origin": "*" });
      res.end(Buffer.from(await r.arrayBuffer()));
    } catch (e) { json(res, 502, String(e)); }
  }
  return {
    root: () => ({ ghMirror: mirror }),
    handle(req, res, u, mock) {
      if (u.pathname.startsWith("/ghproxy/")) return proxy(req, res, req.url.slice(9)), true;
      if (!mock) return false;
      const q = u.searchParams;
      if (req.method === "GET" && u.pathname === "/api" && q.get("action") === "0" && q.get("page") === "1")
        return json(res, 200, { deviceId: "XZG-MOCK", timeZoneName: "Europe/Berlin", updAutoCheck: 1, updHour: "03:00", updDays: "*", ghMirror: mirror }), true;
      if (req.method !== "POST" || u.pathname !== "/saveParams") return false;
      let body = "";
      req.on("data", (c) => (body += c)).on("end", () => {
        const f = new URLSearchParams(body);
        if (f.get("pageId") !== "1") return json(res, 200, "ok");
        let p = f.get("ghMirror") ?? mirror;
        if (p && p.length < 64 && !p.endsWith("/")) p += "/"; // as api.c
        const ok = !p || (p.length < 64 && /^https:\/\/[^/\s"'<>\\`?#{}|^][^\s"'<>\\`?#{}|^]{2,}\/$/.test(p) && /^[\x21-\x7e]+$/.test(p));
        if (!ok) return json(res, 400, "GitHub mirror: https://host/ or https://host/path/ (max 63)");
        mirror = p;
        json(res, 200, "ok");
      });
      return true;
    },
  };
}
