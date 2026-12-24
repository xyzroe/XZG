#!/usr/bin/env python3
"""Send a release announcement to Telegram or Discord, retrying timeouts, 429 and 5xx.

usage: notify_send.py telegram|discord <tag> <notes-file>
Text: .github/announcements/<tag>.md if present, else the release notes; always ends with the release link.
"""
import json, os, pathlib, re, sys, time, urllib.error, urllib.request

LIMIT = {"telegram": 4096, "discord": 2000}
DELAYS = [30, 60, 120, 300, 600]  # seconds between attempts


def message(target, tag, notes_file, repo):
    custom = pathlib.Path(".github/announcements") / f"{tag}.md"
    link = f"https://github.com/{repo}/releases/tag/{tag}"
    if custom.is_file():
        text = custom.read_text(encoding="utf-8").strip()
    else:
        notes = pathlib.Path(notes_file).read_text(encoding="utf-8")
        notes = "\n".join(l for l in notes.splitlines() if "img.shields.io" not in l and not l.startswith("> [!"))
        notes = re.sub(r"<!--.*?-->", "", notes, flags=re.S).split("## What's Changed")[0].strip()
        text = f"XZG {tag} is out!\n\n{notes}"
    if link not in text:
        text += f"\n\n{link}"
    limit = LIMIT[target]
    if len(text) > limit:
        tail = f"\n...\n\n{link}"
        text = text[: limit - len(tail)].rsplit("\n", 1)[0] + tail
    return text


def send(url, payload, delays=DELAYS, timeout=30):
    data = json.dumps(payload).encode()
    for attempt in range(len(delays) + 1):
        wait = delays[attempt] if attempt < len(delays) else None
        try:
            req = urllib.request.Request(url, data, {"Content-Type": "application/json", "User-Agent": "xzg-release-notify"})
            with urllib.request.urlopen(req, timeout=timeout):
                return True
        except urllib.error.HTTPError as e:  # never print the URL: it holds the secret
            reason = f"HTTP {e.code}: {e.read()[:300].decode(errors='replace')}"
            if e.code != 429 and e.code < 500:
                print(f"::error::{reason}")
                return False
            after = e.headers.get("Retry-After", "")
            if wait is not None and after.isdigit():
                wait = max(wait, int(after))
        except (urllib.error.URLError, OSError) as e:
            reason = f"network: {getattr(e, 'reason', e)}"
        if wait is None:
            break
        print(f"attempt {attempt + 1} failed ({reason}), retry in {wait} s", flush=True)
        time.sleep(wait)
    print(f"::error::giving up: {reason}")
    return False


def main():
    target, tag, notes_file = sys.argv[1:4]
    text = message(target, tag, notes_file, os.environ["GITHUB_REPOSITORY"])
    if target == "telegram":
        url = f"https://api.telegram.org/bot{os.environ['TELEGRAM_BOT_TOKEN']}/sendMessage"
        payload = {"chat_id": os.environ["TELEGRAM_CHAT_ID"], "text": text}
    else:
        url = os.environ["DISCORD_WEBHOOK"]
        payload = {"content": text}
    sys.exit(0 if send(url, payload) else 1)


if __name__ == "__main__":
    main()
