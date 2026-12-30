#!/usr/bin/env python3
"""Dependency consistency check for the xyzroe components (docs/DEPENDENCIES.md).

Fails when
  1. a git pin in main/idf_component.yml does not match the commit recorded in dependencies.lock
     (exact commit pins are compared offline; tag pins need --online: `git ls-remote`),
  2. a component in the lock requires a sibling xyzroe component at a version different from XZG's direct pin
     (requirer older than provider = it must be bumped; requirer newer = XZG ships an older component than needed),
  3. a TEMP marker is left in main/idf_component.yml.
Usage: deps_consistency_test.py [--online] [--yml main/idf_component.yml] [--lock dependencies.lock]
       deps_consistency_test.py --self-test   (negative cases on built-in samples, offline)
Standard library only (no PyYAML): both files have a fixed, simple layout.
"""
import re, subprocess, sys

VER = re.compile(r'^v?(\d+)\.(\d+)\.(\d+)$')
SHA = re.compile(r'^[0-9a-f]{40}$')


def unq(s):
    s = s.split(' #')[0].strip()
    return s[1:-1] if len(s) > 1 and s[0] == s[-1] and s[0] in '"\'' else s


def parse_yml(text):
    """xyzroe/* git dependencies of an idf_component.yml: {name: {'git', 'version'}}."""
    deps, cur, in_deps = {}, None, False
    for line in text.splitlines():
        if not line.strip() or line.lstrip().startswith('#'):
            continue
        ind = len(line) - len(line.lstrip())
        if ind == 0:
            in_deps = line.startswith('dependencies:')
            cur = None
            continue
        if not in_deps:
            continue
        m = re.match(r'^  ([^\s:#][^:]*):\s*(.*)$', line)
        if ind == 2 and m:
            name = unq(m.group(1))
            cur = name if name.startswith('xyzroe/') else None
            if cur:
                deps[cur] = {}
            continue
        m = re.match(r'^\s+(git|version):\s*(.+)$', line)
        if cur and ind == 4 and m:
            deps[cur][m.group(1)] = unq(m.group(2))
    return deps


def parse_lock(text):
    """dependencies.lock components: {name: {'version', 'git', 'requires': [{'name','version','git'}]}}."""
    comps, cur, sect, item = {}, None, None, None
    in_deps = False
    for line in text.splitlines():
        if not line.strip():
            continue
        ind = len(line) - len(line.lstrip())
        if ind == 0:
            in_deps = line.startswith('dependencies:')
            continue
        if not in_deps:
            continue
        s = line.strip()
        if ind == 2 and s.endswith(':'):
            cur = unq(s[:-1]); comps[cur] = {'requires': []}; sect = None
            continue
        if cur is None:
            continue
        if ind == 4 and not s.startswith("-"):
            k, _, v = s.partition(':')
            sect = k
            if v.strip():
                comps[cur][k] = unq(v)
            continue
        if sect == 'dependencies':
            if s.startswith('- '):
                item = {}; comps[cur]['requires'].append(item); s = s[2:]
            k, _, v = s.partition(':')
            if item is not None:
                item[k.strip()] = unq(v)
        elif sect == 'source':
            k, _, v = s.partition(':')
            if k.strip() == 'git':
                comps[cur]['git'] = unq(v)
    return comps


def vt(v):
    m = VER.match(v or '')
    return tuple(map(int, m.groups())) if m else None


def ls_remote(url, ref):
    out = subprocess.run(['git', 'ls-remote', url, ref, ref + '^{}', 'refs/tags/' + ref, 'refs/tags/' + ref + '^{}'],
                         capture_output=True, text=True, timeout=60, check=True).stdout
    # an annotated tag has two hashes (tag object, peeled commit); the component manager records either
    return {l.split('\t')[0] for l in out.splitlines() if '\t' in l}


def check(yml_text, lock_text, online=False, resolve=ls_remote):
    errs = []
    pins, lock = parse_yml(yml_text), parse_lock(lock_text)
    # 3. TEMP markers
    for i, line in enumerate(yml_text.splitlines(), 1):
        if re.search(r'\bTEMP\b', line):
            errs.append(f'idf_component.yml:{i}: TEMP marker left ("{line.strip()}"): replace the temporary pin by a release tag')
    # 1. pin vs lock
    for name, p in pins.items():
        ver = p.get('version', '')
        if not p.get('git'):
            continue
        if name not in lock:
            errs.append(f'{name}: pinned {ver} but missing in dependencies.lock (rebuild and copy the lock entry back)')
            continue
        got = lock[name].get('version', '')
        if SHA.match(ver):
            if got != ver:
                errs.append(f'{name}: pinned commit {ver} but the lock has {got}')
        elif online:
            want = resolve(p['git'], ver)
            if isinstance(want, str):
                want = {want}
            if not want:
                errs.append(f'{name}: ref {ver} not found in {p["git"]}')
            elif got not in want:
                errs.append(f'{name}: pinned {ver} = {"/".join(sorted(h[:12] for h in want))} but the lock has {got[:12]} '
                            f'(stale lock: see docs/DEPENDENCIES.md)')
    # 2. siblings required by components in the lock
    for req_name, c in lock.items():
        for r in c['requires']:
            dep = r.get('name', '')
            if not dep.startswith('xyzroe/') or dep not in pins:
                continue
            need, have = r.get('version', ''), pins[dep].get('version', '')
            if need == have:
                continue
            a, b = vt(need), vt(have)
            if a and b and a < b:
                errs.append(f'{req_name} requires {dep} {need} but XZG ships {have}: requirer older than provider, '
                            f'release {req_name} with {dep} {have} and bump the pin')
            elif a and b and a > b:
                errs.append(f'{req_name} requires {dep} {need} but XZG pins only {have}: bump {dep} in main/idf_component.yml')
            else:
                errs.append(f'{req_name} requires {dep} {need} but XZG pins {have}: pins disagree')
    return errs


SAMPLE_YML = '''dependencies:
  idf:
    version: ">=6.1.0"
  xyzroe/xzg_radio_component:
    git: https://github.com/xyzroe/xzg_radio_component.git
    version: v0.11.0
  xyzroe/xzg_zigbee_coordinator:
    git: https://github.com/xyzroe/xzg_zigbee_coordinator.git
    version: v0.11.2
    rules:
      - if: "$XZG_NO_COORDINATOR != 1"
'''
SAMPLE_LOCK = '''dependencies:
  xyzroe/xzg_radio_component:
    component_hash: 1
    dependencies:
    - name: idf
      version: '>=6.1.0'
    source:
      git: https://github.com/xyzroe/xzg_radio_component.git
      path: .
      type: git
    version: %s
  xyzroe/xzg_zigbee_coordinator:
    dependencies:
    - name: idf
      version: '>=6.1.0'
    - git: https://github.com/xyzroe/xzg_radio_component.git
      name: xyzroe/xzg_radio_component
      version: %s
    source:
      git: https://github.com/xyzroe/xzg_zigbee_coordinator.git
      path: .
      type: git
    version: %s
direct_dependencies:
- xyzroe/xzg_radio_component
'''


def self_test():
    R, C = 'a' * 40, 'b' * 40
    res = {'v0.11.0': R, 'v0.11.2': C}
    fake = lambda url, ref: res.get(ref)
    ok = check(SAMPLE_YML, SAMPLE_LOCK % (R, 'v0.11.0', C), True, fake)
    assert ok == [], ok
    e = check(SAMPLE_YML, SAMPLE_LOCK % (R, 'v0.10.0', C), True, fake)
    assert len(e) == 1 and 'requirer older' in e[0], e
    e = check(SAMPLE_YML.replace('v0.11.0', 'v0.9.0'), SAMPLE_LOCK % (R, 'v0.11.0', C), False)
    assert len(e) == 1 and 'pins only' in e[0], e
    e = check(SAMPLE_YML, SAMPLE_LOCK % ('c' * 40, 'v0.11.0', C), True, fake)
    assert len(e) == 1 and 'stale lock' in e[0], e
    e = check(SAMPLE_YML.replace('version: v0.11.2', 'version: ' + 'd' * 40 + '  # TEMP until 0.11.2'),
              SAMPLE_LOCK % (R, 'v0.11.0', C), False)
    assert len(e) == 2 and any('TEMP' in x for x in e) and any('pinned commit' in x for x in e), e
    assert parse_yml(SAMPLE_YML)['xyzroe/xzg_zigbee_coordinator']['version'] == 'v0.11.2'
    print('deps_consistency self-test: ok')


def main(argv):
    if '--self-test' in argv:
        self_test(); return 0
    yml = argv[argv.index('--yml') + 1] if '--yml' in argv else 'main/idf_component.yml'
    lk = argv[argv.index('--lock') + 1] if '--lock' in argv else 'dependencies.lock'
    errs = check(open(yml).read(), open(lk).read(), '--online' in argv)
    for e in errs:
        print('::error::' + e if '--gh' in argv else 'FAIL ' + e)
    print(f'deps consistency: {len(parse_yml(open(yml).read()))} xyzroe pins checked, {len(errs)} problem(s)')
    return 1 if errs else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
