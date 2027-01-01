// GitHub mirror (docs/GITHUB_MIRROR.md) without hardware: the General page (page 1, saveParams pageId=1 with the firmware's
// ghMirror check and normalisation, main/ghmirror.h, switch ghMirrorPx = prefix style) and ghMirror in the root data.
// lang = the language select of the page (saved like the firmware, the download is simulated by devserver.mjs).
// XZG_GH_MIRROR=kkgithub.com (replace) or XZG_GH_MIRROR=https://gh-proxy.com/ (prefix) starts with one set.
const host = "[a-z0-9](?:[a-z0-9-]*[a-z0-9])?(?:\\.[a-z0-9](?:[a-z0-9-]*[a-z0-9])?)+";
const norm = (s, px) => {
  s = s.trim();
  if (/^http:\/\//i.test(s)) return "http://"; // refused: https only
  s = s.replace(/^https:\/\//i, "").replace(/\/+$/, "");
  if (!s) return "";
  const i = s.indexOf("/"), h = (i < 0 ? s : s.slice(0, i)).toLowerCase(), path = i < 0 ? "" : s.slice(i);
  return px ? "https://" + h + path + "/" : h + path;
};
const valid = (d) => !d || (d.length < 80 && new RegExp(`^(?:${host}|https://${host}/(?:[A-Za-z0-9._~-]+/)*)$`).test(d));

export function createGhMirrorMock(lang = { get: () => "en", set() {} }) { // lang: the device language setting (devserver langFile)
  let mirror = process.env.XZG_GH_MIRROR || "";
  const json = (res, code, b) => (res.writeHead(code, { "Content-Type": typeof b === "string" ? "text/plain" : "application/json", "Cache-Control": "no-store" }), res.end(typeof b === "string" ? b : JSON.stringify(b)));
  return {
    root: () => ({ ghMirror: mirror }),
    handle(req, res, u, mock) {
      if (!mock) return false;
      const q = u.searchParams;
      if (req.method === "GET" && u.pathname === "/api" && q.get("action") === "0" && q.get("page") === "1")
        return json(res, 200, { deviceId: "XZG-MOCK", timeZoneName: "Europe/Berlin", updAutoCheck: 1, updHour: "03:00", updDays: "*", ghMirror: mirror, lang: lang.get() }), true;
      if (req.method !== "POST" || u.pathname !== "/saveParams") return false;
      if (req.rawBody !== undefined && new URLSearchParams(req.rawBody).get("pageId") !== "1") return false; // another page: the other mocks (Settings > Modules)
      let body = "";
      req.on("data", (c) => (body += c)).on("end", () => {
        const f = new URLSearchParams(body);
        if (f.get("pageId") !== "1") return json(res, 200, "ok");
        const p = norm(f.get("ghMirror") ?? mirror, ["on", "true", "1"].includes(f.get("ghMirrorPx")));
        if (!valid(p)) return json(res, 400, "GitHub mirror: a domain such as kkgithub.com, or with 'prefix' an https address such as gh-proxy.com (max 79)");
        if (f.has("lang") && !/^(en|uk|zh|es|pt|ru|fr|de|ja|tr|it|pl|cz|hu)$/.test(f.get("lang"))) return json(res, 400, "unknown language");
        mirror = p;
        if (f.has("lang")) lang.set(f.get("lang"));
        json(res, 200, "ok");
      });
      return true;
    },
  };
}
