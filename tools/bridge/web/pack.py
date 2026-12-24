#!/usr/bin/env python3
"""pack.py PAGE.html OUT.gz: puts page.css (shared look of the loader and the bridge page) into the page and gzips it."""
import gzip, os, sys

page = open(sys.argv[1], encoding="utf-8").read()
css = open(os.path.join(os.path.dirname(os.path.abspath(sys.argv[1])), "page.css"), encoding="utf-8").read()
assert page.count("/*page.css*/") == 1
data = gzip.compress(page.replace("/*page.css*/", css).encode(), 9, mtime=0)
with open(sys.argv[2], "wb") as f:
    f.write(data)
