"""MkDocs hook: screenshot placeholders.

Pages keep a screenshot placeholder in this exact form on a line of its own:

    ![<alt text>](assets/images/wiki/<name>.png)

While the file does not exist, a strict build would fail on the missing link. This hook
replaces such a line with a visible "not taken yet" box and leaves the source file
untouched. As soon as docs/assets/images/wiki/<name>.png exists, the image is rendered.
The list of planned shots is docs/screenshots.yml.
"""
import json
import os
import re

PLACEHOLDER = re.compile(
    r"^(?P<indent>[ \t]*)!\[(?P<alt>[^\]\n]+)\]\(assets/images/wiki/(?P<name>[a-z0-9]+(?:-[a-z0-9]+)*)\.png\)[ \t]*$",
    re.MULTILINE,
)


def _spec(name, path):
    try:
        with open(path, encoding="utf-8") as f:
            for line in f:
                line = line.strip()
                if line.startswith("{"):
                    e = json.loads(line)
                    if e.get("name") == name:
                        return e
    except (OSError, ValueError):
        pass
    return {}


def on_page_markdown(markdown, *, page, config, **kwargs):
    docs_dir = config["docs_dir"]
    spec_path = os.path.join(docs_dir, "screenshots.yml")

    def repl(m):
        name = m.group("name")
        if os.path.isfile(os.path.join(docs_dir, "assets", "images", "wiki", name + ".png")):
            return m.group(0)
        where = _spec(name, spec_path).get("device_page", "")
        hint = (" It is taken from **%s**." % where) if where and not where.startswith("(") else ""
        ind = m.group("indent")
        return (
            ind + '!!! info "Screenshot not taken yet"\n'
            + ind + "    A picture of *" + m.group("alt") + "* will appear here." + hint + "\n"
        )

    return PLACEHOLDER.sub(repl, markdown)
