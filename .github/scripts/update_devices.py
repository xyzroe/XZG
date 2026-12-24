"""Rebuild the "Supported devices" table of mkdocs_branch/docs/features.md from websrc/boards/boards.json (the board table of the firmware).

Run from the directory that holds both checkouts: main_branch/ (this repo) and mkdocs_branch/ (the wiki branch).
Existing links in the table (device name -> URL) are kept.
"""
import json
import re

BOARDS = "main_branch/websrc/boards/boards.json"
FEATURES = "mkdocs_branch/docs/features.md"
YES, NO = ":white_check_mark:", ":x:"


def mark(flag):
    return YES if flag else NO


def devices(path):
    with open(path, encoding="utf-8") as f:
        boards = json.load(f)["boards"]
    rows = []
    for b in boards:
        misc, eth = b.get("misc", {}), b.get("eth")
        rows.append({
            "name": b["name"],
            "button": mark(misc.get("btn", -1) > -1),
            "led": mark(misc.get("ledMode", -1) > -1 or misc.get("ledPwr", -1) > -1),
            "network_usb": YES,  # mode switch is done in software on every board
            "eth": mark(bool(eth and eth.get("phy"))),
        })
    return rows


def existing_links(content):
    return {m.group(1): m.group(2) for m in re.finditer(r"\| \[(.*?)\]\((.*?)\)", content)}


def update(content, rows, links):
    m = re.search(r"(.*## 🎮 Supported devices)(\s+\| .+\|.+?)(\* Some devices do not support all features.*)", content, re.DOTALL)
    if not m:
        raise SystemExit("Supported devices section not found")
    table = ("| Device Name                                                 |       Button       |     ESP32 LEDs     | Remote Network / USB mode selection |      Ethernet      |\n"
             "| :---------------------------------------------------------- | :----------------: | :----------------: | :---------------------------------: | :----------------: |\n")
    for r in rows:
        name = f"[{r['name']}]({links[r['name']]})" if links.get(r["name"]) else r["name"]
        table += f"| {name} | {r['button']} | {r['led']} | {r['network_usb']} | {r['eth']} |\n"
    return m.group(1) + "\n\n" + table + "\n" + m.group(3)


def main():
    rows = devices(BOARDS)
    with open(FEATURES, encoding="utf-8") as f:
        content = f.read()
    new = update(content, rows, existing_links(content))
    with open(FEATURES, "w", encoding="utf-8") as f:
        f.write(new)
    print(f"{len(rows)} devices written to {FEATURES}")


if __name__ == "__main__":
    main()
