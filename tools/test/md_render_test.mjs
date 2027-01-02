// Host test of the release-notes Markdown (websrc/js/md.js) and of ghUrl (websrc/js/functions.js).
// Usage: node tools/test/md_render_test.mjs
import assert from "node:assert/strict";
import fs from "node:fs";
import { createRequire } from "node:module";
const root = new URL("../../", import.meta.url);
const { mdHtml } = createRequire(import.meta.url)(new URL("websrc/js/md.js", root).pathname);

// constructs of the real XZG release notes (gh release view)
const note = `![GitHub Downloads](https://img.shields.io/github/downloads/xyzroe/XZG/20261228/total)\r
\r
> [!IMPORTANT]
> **Breaking: the XZG-MT bridge is gone.** See
> [docs/RADIO_FIRMWARE.md](https://github.com/xyzroe/XZG/blob/main/docs/RADIO_FIRMWARE.md).

## Changes

- Radio firmware (\`xzg_radio_component\` 0.8.0) (#282)
* feat: IPv6 by @xyzroe in https://github.com/xyzroe/XZG/pull/278
  continued line
- *(Still no ability to select)*

Fixes #102 (IPv6).
Flash usage: https://github.com/xyzroe/XZG/actions/runs/52310115463.

> plain quote

1. first
2. second

---
\`\`\`
<b>code</b>
\`\`\`
**Full Changelog**: https://github.com/xyzroe/XZG/compare/20261225...20261228`;
const h = mdHtml(note);
assert.match(h, /^<p><img src="https:\/\/img\.shields\.io\/github\/downloads\/xyzroe\/XZG\/20261228\/total" alt="GitHub Downloads"><\/p>/);
assert.match(h, /<div class="alert alert-primary py-2"><strong>Important<\/strong><p><strong>Breaking: the XZG-MT bridge is gone\.<\/strong> See <a href="https:\/\/github\.com\/xyzroe\/XZG\/blob\/main\/docs\/RADIO_FIRMWARE\.md"[^>]*>docs\/RADIO_FIRMWARE\.md<\/a>\.<\/p><\/div>/);
assert.match(h, /<h6 class="fw-bold mt-3 fs-6">Changes<\/h6><ul><li>Radio firmware \(<code>xzg_radio_component<\/code> 0\.8\.0\) \(<a href="https:\/\/github\.com\/xyzroe\/XZG\/issues\/282"/);
assert.match(h, /by <a href="https:\/\/github\.com\/xyzroe"[^>]*>@xyzroe<\/a> in <a href="https:\/\/github\.com\/xyzroe\/XZG\/pull\/278"[^>]*>https:\/\/github\.com\/xyzroe\/XZG\/pull\/278<\/a> continued line<\/li>/);
assert.match(h, /<li><em>\(Still no ability to select\)<\/em><\/li><\/ul>/);
assert.match(h, /52310115463<\/a>\.<\/p>/); // the final dot is not part of the URL
assert.match(h, /<blockquote class="border-start ps-2 text-muted"><p>plain quote<\/p><\/blockquote>/);
assert.match(h, /<ol><li>first<\/li><li>second<\/li><\/ol><hr><pre><code>&#60;b&#62;code&#60;\/b&#62;<\/code><\/pre>/);
assert.match(h, /<p><strong>Full Changelog<\/strong>: <a href="https:\/\/github\.com\/xyzroe\/XZG\/compare\/20261225\.\.\.20261228"/);
for (const k of ["NOTE", "TIP", "WARNING", "CAUTION"]) assert.match(mdHtml(`> [!${k}]\n> x`), /class="alert alert-(info|success|warning|danger) py-2"/);

// no HTML injection, no non-https URL schemes
const bad = mdHtml(`<script>alert(1)</script> <img src=x onerror=alert(1)>
[x](javascript:alert(1)) ![y](http://evil/x.png) [z](https://ok.example/"onmouseover="alert(1))
\`<i>\` **<u>b</u>** \x00 javascript:alert(1) @x"y #1"2`);
assert.doesNotMatch(bad, /<(script|img src=x|u>|i>)|href="(javascript|http:)|src="http:|onmouseover="/);
assert.match(bad, /&#60;script&#62;/);
const tags = [...bad.matchAll(/<\/?([a-z0-9]+)/g)].map((m) => m[1]);
assert.ok(tags.every((t) => ["p", "a", "code", "strong", "em"].includes(t)), tags.join());
assert.equal(mdHtml(""), "");
assert.equal(mdHtml(null), "");

// HTML <img> (https only, sizes dropped) and pipe tables
assert.equal(mdHtml('<img width="2400" src="https://x.example/a.png" alt="A">'), '<p><img src="https://x.example/a.png" alt="A"></p>');
assert.doesNotMatch(mdHtml('<img src="http://x.example/a.png">'), /<img/);
const tb = mdHtml("| a | b |\n|---|:-:|\n| 1 | <i>2</i> |\n\nafter");
assert.match(tb, /^<div class="table-responsive"><table class="table table-sm"><thead><tr><th>a<\/th><th>b<\/th><\/tr><\/thead><tbody><tr><td>1<\/td><td>&#60;i&#62;2&#60;\/i&#62;<\/td><\/tr><\/tbody><\/table><\/div><p>after<\/p>$/);

// ghUrl: the same hosts as main/ghmirror.h
const src = fs.readFileSync(new URL("websrc/js/functions.js", root), "utf8");
const line = src.split("\n").find((l) => l.startsWith("const ghUrl ="));
const ghUrl = (m, u) => new Function("ghMirror", line + "; return ghUrl;")(m)(u);
const M = "kkgithub.com";
for (const [u, v] of [["https://api.github.com/repos/xyzroe/XZG/releases?per_page=30", "https://api.kkgithub.com/repos/xyzroe/XZG/releases?per_page=30"],
  ["https://raw.githubusercontent.com/xyzroe/XZG-MT/fw_files/ti/manifest.json", "https://raw.kkgithub.com/xyzroe/XZG-MT/fw_files/ti/manifest.json"],
  ["https://github.com/xyzroe/XZG/releases/latest/download/manifest.json", "https://kkgithub.com/xyzroe/XZG/releases/latest/download/manifest.json"],
  ["https://objects.githubusercontent.com/x", "https://objects.kkgithub.com/x"], ["https://release-assets.githubusercontent.com/x", "https://release-assets.kkgithub.com/x"],
  ["https://codeload.github.com/x", "https://codeload.kkgithub.com/x"]])
  assert.equal(ghUrl(M, u), v);
for (const u of ["https://github.company.example/x", "https://github.com.evil.example/x", "https://gist.github.com/x", "https://mindy.cc/dev_list.json", "/api?action=1", "http://github.com/x", "https://kkgithub.com/x"])
  assert.equal(ghUrl(M, u), u);
assert.equal(ghUrl("", "https://github.com/x"), "https://github.com/x");
// prefix style: the mirror address goes in front of the whole GitHub URL
const P = "https://gh-proxy.com/";
for (const u of ["https://github.com/xyzroe/XZG/releases/latest/download/manifest.json", "https://api.github.com/repos/xyzroe/XZG/releases?per_page=30",
  "https://raw.githubusercontent.com/xyzroe/XZG-MT/fw_files/ti/manifest.json"])
  assert.equal(ghUrl(P, u), P + u);
for (const u of ["https://gh-proxy.com/https://github.com/x", "https://github.com.evil.example/x", "https://example.com/x"]) assert.equal(ghUrl(P, u), u);
// all-releases window: releases.json of the data branch (tools/release/releases_list.py) through ghUrl, mapped to the shape the window renders
{
  const fn = src.slice(src.indexOf("const RELEASES_URL ="), src.indexOf("function handleClicks"));
  assert.ok(fn.includes("raw.githubusercontent.com/xyzroe/XZG/releases-list/releases.json") && !src.includes("api.github.com/repos/xyzroe/XZG/releases"));
  const run = (mirror, resp) => {
    let asked;
    const f = new Function("ghMirror", "fetch", line + ";" + fn + "; return fetchReleaseData;")(mirror, async (u) => ((asked = u), resp));
    return f().then((r) => ({ asked, r }), (e) => ({ asked, e }));
  };
  const ok = (j) => ({ ok: true, status: 200, json: async () => j });
  let { asked, r } = await run("", ok({ v: 1, releases: [{ tag: "20261228", date: "2026-12-28T14:16:58Z", pre: true, body: "x", assets: ["manifest.json"] }] }));
  assert.equal(asked, "https://raw.githubusercontent.com/xyzroe/XZG/releases-list/releases.json");
  assert.deepEqual(r, [{ tag_name: "20261228", published_at: "2026-12-28T14:16:58Z", prerelease: true, body: "x", assets: [{ name: "manifest.json" }] }]);
  assert.equal((await run("kkgithub.com", ok({ releases: [] }))).asked, "https://raw.kkgithub.com/xyzroe/XZG/releases-list/releases.json");
  assert.equal((await run("https://gh-proxy.com/", ok({ releases: [] }))).asked, "https://gh-proxy.com/https://raw.githubusercontent.com/xyzroe/XZG/releases-list/releases.json");
  assert.match(String((await run("", { ok: false, status: 404, statusText: "Not Found" })).e), /HTTP 404/);
  assert.match(String((await run("", ok({ message: "x" }))).e), /bad releases.json/);
}
// XSS: release notes are remote content; HTML <img> and tables must never yield script, event attributes or foreign schemes
{
  const bad = /<script|\son\w+=|javascript:/i;
  for (const x of ['<img src="https://a/x.png" onerror="alert(1)">', `<img src="https://a/x.png" alt='a" onerror="alert(1)'>`, '<img src="javascript:alert(1)">',
    '<img src="https://a/x" onerror=alert(1) src2="https://b">', '<img src="https://a/x"><script>alert(1)</script>', '<img src=https://a/x.png>',
    '<img alt="<img src=https://e/x onerror=1>" src="https://a/x.png">', '<img<img src="https://a/x.png" src="https://a/y&quot;onerror=1">',
    '![a"onerror="x](https://a/b"onerror="x)', '| a | b |\n|---|---|\n| <script>x</script> | " onerror="1 |',
    '| <img src="https://a/x" alt="q&quot;"> | b |\n|---|---|\n| [x](javascript:alert(1)) | <img src="javascript:1"> |']) {
    const h = mdHtml(x);
    assert.ok(!bad.test(h.replace(/&#\d+;/g, "")) || !/<[^>]*\son\w+=/i.test(h), x);
    assert.ok(!/<script|<[^>]*\son\w+=|href="javascript|src="javascript/i.test(h), x + " -> " + h);
    assert.ok(!/<(?!\/?(p|img|table|thead|tbody|tr|th|td|div|a|code)\b)/i.test(h), x + " -> " + h);
  }
  assert.equal(mdHtml('<img src="https://a/x.png" width="10" alt="A b">'), '<p><img src="https://a/x.png" alt="A b"></p>');
  assert.ok(!mdHtml('<img alt="`x`" src="https://a/x.png">').includes("\x00"));
  assert.ok(mdHtml("| a | b |\n|---|---|\n| 1 | 2 |").includes("<table"));
}
console.log("md_render_test: all passed");
