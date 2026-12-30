#!/usr/bin/env python3
"""Compare the xyzroe component pins in main/idf_component.yml with the latest releases (weekly deps-check.yml).

  deps_behind.py                 print the report (dry run, needs `gh` logged in or GH_TOKEN)
  deps_behind.py --issue         open / update ONE issue "Dependencies behind"; close it when everything is current
Exit 0 either way; the report says what is behind. docs/DEPENDENCIES.md has the bump procedure.
"""
import json, os, re, subprocess, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'test'))
from deps_consistency_test import parse_yml, vt  # noqa: E402

TITLE = 'Dependencies behind'


def gh(*args, inp=None):
    return subprocess.run(['gh', *args], capture_output=True, text=True, check=True, input=inp).stdout


def latest(repo):
    try:
        return json.loads(gh('api', f'repos/{repo}/releases/latest'))['tag_name']
    except subprocess.CalledProcessError:   # no GitHub release: highest vX.Y.Z tag
        tags = [t['name'] for t in json.loads(gh('api', f'repos/{repo}/tags?per_page=100'))]
        tags = sorted((t for t in tags if vt(t)), key=vt)
        return tags[-1] if tags else None


def report(yml):
    rows, behind = [], []
    for name, p in sorted(parse_yml(open(yml).read()).items()):
        m = re.search(r'github\.com/([^/]+/[^/.]+)', p.get('git', ''))
        if not m:
            continue
        repo, pin = m.group(1), p.get('version', '')
        last = latest(repo)
        old = bool(last and (vt(pin) is None or vt(pin) < vt(last)))
        rows.append(f'| {name} | {pin} | {last or "-"} | {"**behind**" if old else "ok"} |')
        if old:
            behind.append(name)
    body = ('| component | pinned | latest release | |\n|---|---|---|---|\n' + '\n'.join(rows) +
            '\n\nBump the pins in `main/idf_component.yml`, refresh `dependencies.lock` and follow the release order in '
            '[docs/DEPENDENCIES.md](../blob/main/docs/DEPENDENCIES.md) (radio -> coordinator -> XZG; a component that requires '
            'a sibling must be released first). `tools/test/deps_consistency_test.py --online` must pass.\n')
    return behind, body


def main(argv):
    yml = argv[argv.index('--yml') + 1] if '--yml' in argv else 'main/idf_component.yml'
    behind, body = report(yml)
    print(body)
    print(f'behind: {", ".join(behind) or "none"}')
    if '--issue' not in argv:
        return 0
    repo = os.environ.get('GITHUB_REPOSITORY', 'xyzroe/XZG')
    found = [i for i in json.loads(gh('issue', 'list', '-R', repo, '--state', 'open', '--search', f'"{TITLE}" in:title',
                                      '--json', 'number,title')) if i['title'] == TITLE]
    num = found[0]['number'] if found else None
    if behind:
        text = f'Outdated xyzroe components: {", ".join(behind)}\n\n{body}'
        if num:
            gh('issue', 'edit', str(num), '-R', repo, '--body-file', '-', inp=text); print(f'updated issue #{num}')
        else:
            print(gh('issue', 'create', '-R', repo, '--title', TITLE, '--body-file', '-', inp=text).strip())
    elif num:
        gh('issue', 'close', str(num), '-R', repo, '--comment', 'All xyzroe component pins are at their latest release.')
        print(f'closed issue #{num}')
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
