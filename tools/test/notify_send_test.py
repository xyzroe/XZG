#!/usr/bin/env python3
"""tools/release/notify_send.py offline: the network (post) is mocked; no real sends."""
import json, os, pathlib, sys, tempfile

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tools" / "release"))
import notify_send as ns  # noqa: E402

NOTES = """![GitHub Downloads](https://img.shields.io/github/downloads/xyzroe/XZG/1/total)
<!-- hidden -->
> [!NOTE] remove me

## Highlights

### 🤖 Automations
Rules run by the **gateway** itself (#291), see [docs](https://github.com/xyzroe/XZG/blob/main/docs/a.md).

- Trigger `zb.value` & <b> stays text
- Second item

## Fixes and security
- Fixed a crash in MQTT
""" + "".join(f"- fix number {i} with some padding text to make the notes long enough\n" for i in range(80)) + """
## Good to know
Last line before the list.

## What's Changed
* PR one by @x
"""
calls = []


def mock(responses):
    """responses: list of (status, body) for successive calls."""
    def post(url, payload, headers=None, timeout=30):
        calls.append((url, payload, headers or {}))
        st, body = responses.pop(0)
        return st, body if isinstance(body, str) else json.dumps(body), {}
    ns.post = post
    calls.clear()


ns.DELAYS = [0, 0]
ns.time.sleep = lambda s: None
d = tempfile.mkdtemp()
notes = os.path.join(d, "notes.md"); open(notes, "w").write(NOTES)
os.chdir(d)  # no .github/announcements here
ENV = {"GITHUB_REPOSITORY": "xyzroe/XZG", "TELEGRAM_BOT_TOKEN": "T0K", "TELEGRAM_CHAT_ID": "-100", "TELEGRAM_THREAD_ID": "14",
       "DISCORD_WEBHOOK": "https://discord.test/hook"}
LINK = "https://github.com/xyzroe/XZG/releases/tag/20261230"

md = ns.notes_text("20261230", notes)
assert "shields" not in md and "hidden" not in md and "[!NOTE" not in md and "What's Changed" not in md, md
assert "Fixes and security" in md and "fix number 79" in md and md.endswith("Last line before the list."), md[-80:]

h = ns.md_to_html(md)
assert "<h3>Highlights</h3>" in h and "<h4>🤖 Automations</h4>" in h and "<b>gateway</b>" in h, h[:300]
assert '<a href="https://github.com/xyzroe/XZG/blob/main/docs/a.md">docs</a>' in h
assert "<code>zb.value</code>" in h and "&amp; &lt;b&gt; stays text" in h and "<li>Second item</li>" in h
plain = ns.rich_to_plain_html(h)
assert "<b>Highlights</b>" in plain and "• Second item" in plain and "<h" not in plain and "<li>" not in plain

# Telegram, DeepL OK -> one sendRichMessage in topic 14, Russian, note, link
mock([(200, {"translations": [{"text": "<h3>Главное</h3><p>Правила <span translate=\"no\">XZG</span></p>"}]}), (200, {"ok": True})])
assert ns.main(["telegram", "20261230", notes], {**ENV, "DEEPL_API_KEY": "k"}) == 0
assert len(calls) == 2, calls
url, p, hd = calls[0]
assert url == ns.DEEPL_URL and hd["Authorization"] == "DeepL-Auth-Key k" and p["target_lang"] == "RU" and p["tag_handling"] == "html"
assert "code" in p["ignore_tags"] and '<span translate="no">MQTT</span>' in p["text"][0]
url, p, _ = calls[1]
assert url.endswith("/botT0K/sendRichMessage") and p["message_thread_id"] == 14 and p["chat_id"] == "-100"
r = p["rich_message"]["html"]
assert "Машинный перевод" in r and "Главное" in r and "translate=" not in r and "Правила XZG" in r and LINK in r and "Highlights" not in r

# no key -> English once, warning
mock([(200, {"ok": True})])
assert ns.main(["telegram", "20261230", notes], ENV) == 0
assert len(calls) == 1 and "XZG 20261230 is out!" in calls[0][1]["rich_message"]["html"]
# DeepL quota error -> English once
mock([(456, "Quota exceeded"), (200, {"ok": True})])
assert ns.main(["telegram", "20261230", notes], {**ENV, "DEEPL_API_KEY": "k"}) == 0
assert len(calls) == 2 and "is out!" in calls[1][1]["rich_message"]["html"]

# rich refused (unknown method) -> sendMessage HTML fallback, topic kept, no preview
mock([(404, {"ok": False, "description": "Not Found"})] + [(200, {"ok": True})] * 5)
assert ns.main(["telegram", "20261230", notes], ENV) == 0
sm = [c for c in calls if c[0].endswith("/sendMessage")]
assert sm and all(c[1]["message_thread_id"] == 14 and c[1]["parse_mode"] == "HTML" for c in sm)
assert all(len(c[1]["text"]) <= 4096 for c in sm) and "fix number 79" in "".join(c[1]["text"] for c in sm)

# topic rejected -> fail, never retried elsewhere, never without thread id
mock([(400, {"ok": False, "description": "Bad Request: message thread not found"})])
assert ns.main(["telegram", "20261230", notes], ENV) == 1 and len(calls) == 1
# thread variable missing -> fail without any send
mock([])
assert ns.main(["telegram", "20261230", notes], {**ENV, "TELEGRAM_THREAD_ID": ""}) == 1 and not calls
# 5xx retried, then success: one message
mock([(502, "bad gw"), (200, {"ok": True})])
assert ns.main(["telegram", "20261230", notes], ENV) == 0 and len(calls) == 2 and calls[0][1] == calls[1][1]

# Discord: one message, embeds only (no content -> no link card), link in the title, nothing cut
mock([(204, "")])
assert ns.main(["discord", "20261230", notes], ENV) == 0 and len(calls) == 1
p = calls[0][1]
assert "content" not in p and p["allowed_mentions"] == {"parse": []}
e = p["embeds"]
assert e[0]["url"] == LINK and e[0]["title"] == "XZG 20261230 is out!"
desc = "\n".join(x["description"] for x in e)
assert "fix number 79" in desc and "Last line before the list." in desc and "](<https://" in desc
assert all(len(x["description"]) <= 4096 for x in e) and sum(len(x["description"]) + len(x.get("title", "")) for x in e) <= 6000
# very long notes -> several messages, each within the limits, all text kept
big = "\n".join(f"- line {i} " + "x" * 90 for i in range(200))
msgs = ns.discord_messages("1", big, LINK)
assert len(msgs) > 1 and all(len(m["embeds"]) <= 10 and sum(len(x["description"]) for x in m["embeds"]) <= 6000 for m in msgs)
assert "line 199" in msgs[-1]["embeds"][-1]["description"]
# 4xx -> fail, no retry
mock([(400, "bad")])
assert ns.main(["discord", "20261230", notes], ENV) == 1 and len(calls) == 1

# split: <pre> cut in two is closed and reopened
parts = ns.split_plain_html("<pre>" + "\n".join("a" * 50 for _ in range(10)) + "</pre>", 200)
assert len(parts) > 1 and all(p.count("<pre>") == p.count("</pre>") for p in parts), parts
# announcement file wins
os.makedirs(".github/announcements"); open(".github/announcements/9.md", "w").write("Custom **text**")
assert ns.notes_text("9", notes) == "Custom **text**"
# picture: its own message before the text; a failed picture stops the text
open(".github/announcements/9.png", "wb").write(b"\x89PNGdata")
for target in ("telegram", "discord"):
    mock([(200, {}), (200, {})])
    assert ns.main([target, "9", notes], ENV) == 0 and len(calls) == 2, calls
    assert isinstance(calls[0][1], ns.Multipart) and b"\x89PNGdata" in calls[0][1].data
    assert not isinstance(calls[1][1], ns.Multipart)
    mock([(400, "bad")])
    assert ns.main([target, "9", notes], ENV) == 1 and len(calls) == 1
mock([(500, "x"), (200, {}), (200, {})])
assert ns.main(["discord", "9", notes], ENV) == 0 and len(calls) == 3
print("notify_send_test: all passed")
