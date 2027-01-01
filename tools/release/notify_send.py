#!/usr/bin/env python3
"""Send a release announcement to Telegram or Discord: one message per messenger.

usage: notify_send.py telegram|discord <tag> <notes-file>
Text: .github/announcements/<tag>.md if present, else the release notes up to "## What's Changed".
Picture (optional): .github/announcements/<tag>.png or .jpg, sent as its own message before the text; if it cannot be
sent, the text is not sent either (re-run the job).

Telegram (topic $TELEGRAM_THREAD_ID, required): Russian machine translation (DeepL API Free, $DEEPL_API_KEY),
sent as sendRichMessage (HTML); if Telegram refuses the rich message, sendMessage with parse_mode=HTML.
No key or a failed translation: English is sent once and a workflow warning is printed.
A rejected topic fails the job (never falls back to General).
Discord: one webhook message with embeds; the release link is the embed title, so no link preview card.
Timeouts, 429 and 5xx of the send are retried (about 19 minutes in total).
"""
import html, json, os, pathlib, re, sys, time, urllib.error, urllib.request, uuid

DELAYS = [30, 60, 120, 300, 600]  # seconds between attempts
TG_RICH_LIMIT, TG_TEXT_LIMIT = 32768, 4096
DC_DESC, DC_TOTAL, DC_EMBEDS = 4096, 6000, 10
NO_TRANSLATE = ["XZG", "Zigbee", "Home Assistant", "HOMEd", "Zigbee2MQTT", "Z2M", "ZHA", "MQTT", "GitHub",
                "Bluetooth", "Thread", "Matter", "ESP32", "Ethernet", "Wi-Fi", "OTA", "IEEE"]
DEEPL_URL = "https://api-free.deepl.com/v2/translate"
TG_API = "https://api.telegram.org/bot{token}/{method}"


def notes_text(tag, notes_file):
    """Markdown body of the announcement (without the release link)."""
    custom = pathlib.Path(".github/announcements") / f"{tag}.md"
    if custom.is_file():
        return custom.read_text(encoding="utf-8").strip()
    notes = pathlib.Path(notes_file).read_text(encoding="utf-8").replace("\r\n", "\n")
    notes = re.sub(r"<!--.*?-->", "", notes, flags=re.S).split("## What's Changed")[0]
    keep = [l for l in notes.splitlines() if "img.shields.io" not in l and not l.startswith("> [!")]
    return re.sub(r"\n{3,}", "\n\n", "\n".join(keep)).strip()


# ---------- Markdown -> HTML (the subset used in release notes) ----------

def _inline(s):
    out, pos = [], 0
    for m in re.finditer(r"`([^`]+)`", s):  # code spans first: nothing inside them is formatted
        out.append(_fmt(s[pos:m.start()]))
        out.append(f"<code>{html.escape(m.group(1), quote=False)}</code>")
        pos = m.end()
    out.append(_fmt(s[pos:]))
    return "".join(out)


def _fmt(s):
    s = html.escape(s, quote=False)
    s = re.sub(r"!\[[^\]]*\]\([^)]*\)", "", s)  # images
    s = re.sub(r"\[([^\]]+)\]\((https?://[^)\s]+)\)", lambda m: f'<a href="{html.escape(m.group(2))}">{m.group(1)}</a>', s)
    s = re.sub(r"\*\*(.+?)\*\*", r"<b>\1</b>", s)
    s = re.sub(r"(?<![\w*])\*(?!\s)(.+?)(?<!\s)\*(?![\w*])", r"<i>\1</i>", s)
    return s


def md_to_html(md):
    """Rich HTML: headings, paragraphs, lists, code blocks, bold/italic/code/links."""
    out, para, items, code = [], [], [], None

    def flush():
        if para:
            out.append("<p>" + "<br>".join(_inline(p) for p in para) + "</p>")
            para.clear()
        if items:
            out.append("<ul>" + "".join(f"<li>{_inline(i)}</li>" for i in items) + "</ul>")
            items.clear()

    for line in md.splitlines():
        if code is not None:
            if line.strip().startswith("```"):
                out.append("<pre><code>" + html.escape("\n".join(code), quote=False) + "</code></pre>")
                code = None
            else:
                code.append(line)
            continue
        st = line.strip()
        if st.startswith("```"):
            flush(); code = []
        elif not st:
            flush()
        elif m := re.match(r"(#{1,6})\s+(.*)", st):
            flush(); n = min(len(m.group(1)) + 1, 4)  # "## Highlights" -> h3, "### x" -> h4
            out.append(f"<h{n}>{_inline(m.group(2))}</h{n}>")
        elif m := re.match(r"[-*•]\s+(.*)", st):
            if para: flush()
            items.append(m.group(1))
        elif items and line.startswith("  "):
            items[-1] += " " + st
        else:
            if items: flush()
            para.append(st)
    if code is not None:
        out.append("<pre><code>" + html.escape("\n".join(code), quote=False) + "</code></pre>")
    flush()
    return "\n".join(out)


def rich_to_plain_html(h):
    """Telegram sendMessage HTML subset (b, i, code, pre, a): headings bold, list items with a bullet."""
    h = re.sub(r"<h\d>(.*?)</h\d>", r"<b>\1</b>\n", h, flags=re.S)
    h = re.sub(r"<li>(.*?)</li>", r"• \1\n", h, flags=re.S)
    h = re.sub(r"</?ul>", "", h)
    h = re.sub(r"<p>(.*?)</p>", r"\1\n", h, flags=re.S)
    h = h.replace("<br>", "\n")
    h = re.sub(r"<pre><code>(.*?)</code></pre>", r"<pre>\1</pre>\n", h, flags=re.S)
    return re.sub(r"\n{2,}", "\n\n", re.sub(r"\n(?=<b>)", "\n\n", h)).strip()


def split_text(text, limit):
    """Split at line breaks (never inside a line unless one line is longer than the limit)."""
    parts, cur = [], ""
    for line in text.split("\n"):
        while len(line) > limit:
            if cur: parts.append(cur); cur = ""
            parts.append(line[:limit]); line = line[limit:]
        cand = f"{cur}\n{line}" if cur else line
        if len(cand) > limit:
            parts.append(cur); cur = line
        else:
            cur = cand
    if cur.strip(): parts.append(cur)
    return [p.strip("\n") for p in parts if p.strip()]


def split_plain_html(h, limit):
    """split_text for sendMessage HTML: a <pre> block cut in two is closed and reopened."""
    parts, out, open_pre = split_text(h, limit - 12), [], False
    for p in parts:
        if open_pre: p = "<pre>" + p
        open_pre = p.count("<pre>") > p.count("</pre>")
        out.append(p + "</pre>" if open_pre else p)
    return out


# ---------- HTTP ----------

class Multipart:
    """multipart/form-data body with text fields and one file."""

    def __init__(self, fields, name, path):
        b = uuid.uuid4().hex
        body = b"".join(f'--{b}\r\nContent-Disposition: form-data; name="{k}"\r\n\r\n{v}\r\n'.encode() for k, v in fields.items())
        mime = "image/png" if path.suffix == ".png" else "image/jpeg"
        body += (f'--{b}\r\nContent-Disposition: form-data; name="{name}"; filename="{path.name}"\r\n'
                 f"Content-Type: {mime}\r\n\r\n").encode()
        self.data = body + path.read_bytes() + f"\r\n--{b}--\r\n".encode()
        self.content_type = f"multipart/form-data; boundary={b}"


def image_file(tag):
    for ext in ("png", "jpg"):
        p = pathlib.Path(".github/announcements") / f"{tag}.{ext}"
        if p.is_file():
            return p
    return None

def post(url, payload, headers=None, timeout=30):
    """One POST. Returns (status, parsed json or text). Never prints the URL (it holds the secret)."""
    multi = isinstance(payload, Multipart)
    data = payload.data if multi else json.dumps(payload).encode()
    hdr = {"Content-Type": payload.content_type if multi else "application/json", "User-Agent": "xzg-release-notify", **(headers or {})}
    req = urllib.request.Request(url, data, hdr)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            body = r.read().decode(errors="replace")
            return r.status, body, {}
    except urllib.error.HTTPError as e:
        return e.code, e.read()[:2000].decode(errors="replace"), dict(e.headers or {})


def send(url, payload, delays=None, timeout=30):
    """POST with retries on timeout, 429 and 5xx. Returns (ok, status, body)."""
    delays = DELAYS if delays is None else delays
    reason, status, body = "", 0, ""
    for attempt in range(len(delays) + 1):
        wait = delays[attempt] if attempt < len(delays) else None
        try:
            status, body, headers = post(url, payload, timeout=timeout)
            if status < 300:
                return True, status, body
            reason = f"HTTP {status}: {body[:300]}"
            if status != 429 and status < 500:
                return False, status, body
            after = str(headers.get("Retry-After", ""))
            if wait is not None and after.isdigit():
                wait = max(wait, int(after))
        except (urllib.error.URLError, OSError) as e:
            reason, status, body = f"network: {getattr(e, 'reason', e)}", 0, ""
        if wait is None:
            break
        print(f"attempt {attempt + 1} failed ({reason}), retry in {wait} s", flush=True)
        time.sleep(wait)
    print(f"::error::giving up: {reason}")
    return False, status, body


# ---------- translation ----------

def protect_names(h):
    for name in sorted(NO_TRANSLATE, key=len, reverse=True):
        h = re.sub(rf"(?<![\w-]){re.escape(name)}(?![\w-])(?![^<]*>)", f'<span translate="no">{name}</span>', h)
    return h


def translate_ru(h, key, timeout=60):
    """English HTML -> Russian HTML via DeepL (tags, attributes, <code>/<pre> kept). None on any failure."""
    if not key:
        print("::warning::DEEPL_API_KEY is not set: the Telegram post is sent in English")
        return None
    payload = {"text": [protect_names(h)], "source_lang": "EN", "target_lang": "RU", "tag_handling": "html",
               "ignore_tags": ["code", "pre"], "preserve_formatting": True}
    try:
        status, body, _ = post(DEEPL_URL, payload, {"Authorization": f"DeepL-Auth-Key {key}"}, timeout)
        if status == 200:
            out = json.loads(body)["translations"][0]["text"]
            return re.sub(r'<span translate="no">(.*?)</span>', r"\1", out, flags=re.S)
        reason = f"HTTP {status}: {body[:200]}"
    except Exception as e:  # noqa: BLE001 - any failure means "send English"
        reason = f"{type(e).__name__}: {e}"
    print(f"::warning::DeepL translation failed ({reason}): the Telegram post is sent in English")
    return None


# ---------- messengers ----------

def telegram_html(tag, md, link, key):
    body = md_to_html(md)
    ru = translate_ru(body, key)
    if ru is not None:
        head = f"<h3>Вышел XZG {tag}!</h3>\n<p><i>Машинный перевод с английского.</i></p>"
        return f"{head}\n{ru}\n<p><a href=\"{link}\">Релиз {tag} на GitHub</a> (оригинал на английском)</p>"
    return f"<h3>XZG {tag} is out!</h3>\n{body}\n<p><a href=\"{link}\">Release {tag} on GitHub</a></p>"


def is_topic_error(body):
    b = body.lower()
    return "thread" in b or "topic" in b


def send_telegram(tag, md, link, env):
    token, chat, thread = env["TELEGRAM_BOT_TOKEN"], env["TELEGRAM_CHAT_ID"], env.get("TELEGRAM_THREAD_ID", "")
    if not thread.strip().isdigit():
        print("::error::TELEGRAM_THREAD_ID (repo variable) is missing or not a number")
        return False
    base = {"chat_id": chat, "message_thread_id": int(thread)}
    rich = telegram_html(tag, md, link, env.get("DEEPL_API_KEY", ""))
    image = image_file(tag)
    if image:
        ok, status, body = send(TG_API.format(token=token, method="sendPhoto"), Multipart(base, "photo", image), timeout=60)
        if not ok:
            print(f"::error::Telegram sendPhoto failed (topic {thread}): HTTP {status}: {body[:300]}")
            return False
    if len(rich) <= TG_RICH_LIMIT:
        ok, status, body = send(TG_API.format(token=token, method="sendRichMessage"), {**base, "rich_message": {"html": rich}})
        if ok:
            print("telegram: sent as one rich message")
            return True
        if status == 0 or status == 429 or status >= 500 or is_topic_error(body):
            print(f"::error::Telegram refused the post (topic {thread}): HTTP {status}: {body[:300]}")
            return False
        print(f"::warning::sendRichMessage refused (HTTP {status}: {body[:300]}), falling back to sendMessage HTML")
    parts = split_plain_html(rich_to_plain_html(rich), TG_TEXT_LIMIT)
    for i, part in enumerate(parts):
        ok, status, body = send(TG_API.format(token=token, method="sendMessage"),
                                {**base, "text": part, "parse_mode": "HTML", "link_preview_options": {"is_disabled": True}})
        if not ok:
            print(f"::error::Telegram sendMessage failed (part {i + 1}/{len(parts)}): HTTP {status}: {body[:300]}")
            return False
    print(f"telegram: sent with sendMessage in {len(parts)} message(s)")
    return True


def discord_md(md):
    md = re.sub(r"!\[[^\]]*\]\([^)]*\)", "", md)
    md = re.sub(r"^## ", "### ", md, flags=re.M)  # embeds: keep heading sizes modest
    md = re.sub(r"^#### +", "**", md, flags=re.M)
    md = re.sub(r"\]\((https?://[^)\s]+)\)", r"](<\1>)", md)  # no previews for links in text
    return md.strip()


def discord_messages(tag, md, link):
    """List of webhook payloads (normally one): the text split into embeds at line breaks."""
    chunks = split_text(discord_md(md), DC_DESC)
    title = f"XZG {tag} is out!"
    msgs, embeds, total = [], [], 0
    for i, c in enumerate(chunks):
        e = {"description": c, "color": 0x2F81F7}
        size = len(c)
        if i == 0:
            e.update(title=title, url=link); size += len(title)
        if embeds and (len(embeds) == DC_EMBEDS or total + size > DC_TOTAL):
            msgs.append({"embeds": embeds}); embeds, total = [], 0
        embeds.append(e); total += size
    if embeds:
        msgs.append({"embeds": embeds})
    for m in msgs:
        m["allowed_mentions"] = {"parse": []}
    return msgs


def send_discord(tag, md, link, env):
    msgs = discord_messages(tag, md, link)
    image = image_file(tag)
    if image:
        ok, status, body = send(env["DISCORD_WEBHOOK"], Multipart({}, "files[0]", image), timeout=60)
        if not ok:
            print(f"::error::Discord picture failed: HTTP {status}: {body[:300]}")
            return False
    for i, m in enumerate(msgs):
        ok, status, body = send(env["DISCORD_WEBHOOK"], m)
        if not ok:
            print(f"::error::Discord webhook failed (message {i + 1}/{len(msgs)}): HTTP {status}: {body[:300]}")
            return False
    print(f"discord: sent in {len(msgs)} message(s)")
    return True


def main(argv=None, env=None):
    target, tag, notes_file = (argv or sys.argv[1:])[:3]
    env = os.environ if env is None else env
    link = f"https://github.com/{env['GITHUB_REPOSITORY']}/releases/tag/{tag}"
    md = notes_text(tag, notes_file)
    ok = (send_telegram if target == "telegram" else send_discord)(tag, md, link, env)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
