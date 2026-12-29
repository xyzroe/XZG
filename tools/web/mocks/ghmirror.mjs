// GitHub mirror (docs/GITHUB_MIRROR.md) without hardware: the General page (page 1, saveParams pageId=1 with the firmware's
// ghMirror check and normalisation, main/ghmirror.h) and ghMirror in the root data. XZG_GH_MIRROR=kkgithub.com starts with one set,
// so the web UI sends its GitHub requests to the mirror hosts (github.com -> kkgithub.com, raw.githubusercontent.com -> raw.kkgithub.com ...).
const norm = (s) => s.trim().replace(/^https?:\/\//i, "").replace(/\/+$/, "").toLowerCase();
const valid = (d) => !d || (d.length < 64 && /^[a-z0-9](?:[a-z0-9-]*[a-z0-9])?(?:\.[a-z0-9](?:[a-z0-9-]*[a-z0-9])?)+$/.test(d));

export function createGhMirrorMock() {
  let mirror = process.env.XZG_GH_MIRROR || "";
  const json = (res, code, b) => (res.writeHead(code, { "Content-Type": typeof b === "string" ? "text/plain" : "application/json", "Cache-Control": "no-store" }), res.end(typeof b === "string" ? b : JSON.stringify(b)));
  return {
    root: () => ({ ghMirror: mirror }),
    handle(req, res, u, mock) {
      if (!mock) return false;
      const q = u.searchParams;
      if (req.method === "GET" && u.pathname === "/api" && q.get("action") === "0" && q.get("page") === "1")
        return json(res, 200, { deviceId: "XZG-MOCK", timeZoneName: "Europe/Berlin", updAutoCheck: 1, updHour: "03:00", updDays: "*", ghMirror: mirror }), true;
      if (req.method !== "POST" || u.pathname !== "/saveParams") return false;
      let body = "";
      req.on("data", (c) => (body += c)).on("end", () => {
        const f = new URLSearchParams(body);
        if (f.get("pageId") !== "1") return json(res, 200, "ok");
        const p = norm(f.get("ghMirror") ?? mirror);
        if (!valid(p)) return json(res, 400, "GitHub mirror: a domain such as kkgithub.com (max 63)");
        mirror = p;
        json(res, 200, "ok");
      });
      return true;
    },
  };
}
