// Small Markdown for GitHub release notes (docs/GITHUB_MIRROR.md): headings, lists, quotes and [!NOTE] alerts, code,
// images, links, bare URLs, **bold**, *italic*, @user, #123. All text is escaped first; only https links/images are made.
function mdHtml(md, repo = "xyzroe/XZG") {
  const esc = (s) => s.replace(/[&<>"']/g, (c) => "&#" + c.charCodeAt(0) + ";");
  const a = (u, t) => '<a href="' + u + '" target="_blank" rel="noopener noreferrer">' + t + "</a>";
  const inl = (s) => {
    const keep = [], put = (h) => "\x00" + (keep.push(h) - 1) + "\x00"; // finished pieces: no further rules inside
    // HTML <img src="https://..."> (sizes are dropped, CSS fits the image) becomes a plain Markdown image
    s = s.replace(/\x00/g, "").replace(/<img\b[^>]*?\ssrc=(["'])(https:\/\/[^\s"'()<>]+)\1[^>]*>/gi, (t, q, u) => {
      const al = /\salt=(["'])([^"'<>\[\]]*)\1/i.exec(t);
      return "![" + (al ? al[2] : "") + "](" + u + ")";
    });
    s = esc(s).replace(/`([^`]+)`/g, (_, c) => put("<code>" + c + "</code>"));
    s = s.replace(/!\[([^\]]*)\]\((https:\/\/[^\s)]+)\)/g, (_, t, u) => put('<img src="' + u + '" alt="' + t.replace(/\x00\d+\x00/g, "") + '">'));
    s = s.replace(/\[([^\]]+)\]\((https:\/\/[^\s)]+)\)/g, (_, t, u) => put(a(u, t)));
    s = s.replace(/(^|[\s(])(https:\/\/[^\s<)]*[^\s<).,;:!?])/g, (_, p, u) => p + put(a(u, u)));
    s = s.replace(/(^|[\s(])@([A-Za-z0-9-]{1,39})\b/g, (_, p, u) => p + put(a("https://github.com/" + u, "@" + u)));
    s = s.replace(/(^|[\s(])#(\d+)\b/g, (_, p, n) => p + put(a("https://github.com/" + repo + "/issues/" + n, "#" + n)));
    s = s.replace(/\*\*(.+?)\*\*/g, "<strong>$1</strong>").replace(/(^|[^*\w])\*([^*\s](?:[^*]*[^*\s])?)\*(?!\*)/g, "$1<em>$2</em>");
    return s.replace(/\x00(\d+)\x00/g, (_, i) => keep[i]);
  };
  const alerts = { NOTE: "info", TIP: "success", IMPORTANT: "primary", WARNING: "warning", CAUTION: "danger" };
  const lines = String(md || "").replace(/\r/g, "").split("\n"), out = [];
  let para = [], list = null;
  const flush = () => {
    if (para.length) out.push("<p>" + inl(para.join(" ")) + "</p>"), (para = []);
    if (list) out.push("</" + list + ">"), (list = null);
  };
  for (let i = 0; i < lines.length; i++) {
    const l = lines[i];
    let m;
    if (/^\s*```/.test(l)) {
      flush();
      const code = [];
      while (++i < lines.length && !/^\s*```/.test(lines[i])) code.push(lines[i]);
      out.push("<pre><code>" + esc(code.join("\n")) + "</code></pre>");
    } else if (/^>/.test(l)) {
      flush();
      const q = [];
      for (; i < lines.length && /^>/.test(lines[i]); i++) q.push(lines[i].replace(/^> ?/, ""));
      i--;
      const t = /^\[!(\w+)\]\s*$/.exec(q[0]), cls = t && alerts[t[1].toUpperCase()];
      if (cls) q.shift();
      out.push(cls ? '<div class="alert alert-' + cls + ' py-2"><strong>' + t[1][0] + t[1].slice(1).toLowerCase() + "</strong>" + mdHtml(q.join("\n"), repo) + "</div>"
        : '<blockquote class="border-start ps-2 text-muted">' + mdHtml(q.join("\n"), repo) + "</blockquote>");
    } else if ((m = /^(#{1,6})\s+(.*?)\s*#*$/.exec(l))) {
      flush();
      out.push('<h6 class="fw-bold mt-3' + (m[1].length < 3 ? " fs-6" : "") + '">' + inl(m[2]) + "</h6>");
    } else if (/^\s*([-*_])(\s*\1){2,}\s*$/.test(l)) {
      flush();
      out.push("<hr>");
    } else if ((m = /^\s*(?:([-*+])|\d+[.)])\s+(.*)/.exec(l))) {
      const tag = m[1] ? "ul" : "ol";
      if (para.length || list !== tag) flush(), out.push("<" + tag + ">"), (list = tag);
      out.push("<li>" + inl(m[2]) + "</li>");
    } else if (l.includes("|") && /^\s*\|?\s*:?-+:?\s*(\|\s*:?-+:?\s*)*\|?\s*$/.test(lines[i + 1] || "")) {
      flush(); // GFM table: scrolls sideways inside its own box
      const cells = (r) => r.trim().replace(/^\||\|$/g, "").split("|").map((c) => inl(c.trim()));
      const row = (r, t) => "<tr>" + cells(r).map((c) => "<" + t + ">" + c + "</" + t + ">").join("") + "</tr>";
      let t = '<div class="table-responsive"><table class="table table-sm"><thead>' + row(l, "th") + "</thead><tbody>";
      for (i += 2; i < lines.length && lines[i].includes("|") && lines[i].trim(); i++) t += row(lines[i], "td");
      i--;
      out.push(t + "</tbody></table></div>");
    } else if (!l.trim()) flush();
    else if (list && /^\s+\S/.test(l)) out[out.length - 1] = out[out.length - 1].replace(/<\/li>$/, " " + inl(l.trim()) + "</li>");
    else (list && flush(), para.push(l.trim()));
  }
  flush();
  return out.join("");
}
if (typeof module === "object") module.exports = { mdHtml };
