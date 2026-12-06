#!/usr/bin/env python3
"""Short migration check of ONE gateway: legacy firmware -> bridge -> new firmware, settings compared (hw.py does the migration).
usage: legacy_roundtrip.py --name 87 --port /dev/cu.usbserial-14610 --ip 192.168.168.87 --http-port 8099 --legacy 20261115 [--lan 192.168.168.91]
Needs: esptool (IDF env), the legacy full image /tmp/bridge/hw/XZG_<ver>.full.bin (gh release download <ver> -R xyzroe/XZG -p '*.full.bin'),
the bridge build_real/xzg_bridge.bin and the target main image (default /tmp/bridge/hw/target.bin = build/XZG_esp-idf.bin).
Steps: erase + flash legacy -> wait legacy web -> post settings (page 1 general, page 7 MQTT) -> serve.py + hw.py (bridge) -> read /backup of the
new firmware and look every expected value up -> PASS/FAIL per field. Not carried over by design: hostname, refreshLogs. Exit 0 = all PASS."""
import argparse, json, os, subprocess, sys, time, urllib.request
ap = argparse.ArgumentParser()
for k in ('name', 'port', 'ip', 'legacy'): ap.add_argument('--' + k, required=True)
ap.add_argument('--http-port', default='8099'); ap.add_argument('--lan', default='192.168.168.91')
ap.add_argument('--target', default='/tmp/bridge/hw/target.bin'); ap.add_argument('--bridge', default=os.path.expanduser('~/xzg_development/wt-bridge/tools/bridge/build_real/xzg_bridge.bin'))
a = ap.parse_args(); HERE = os.path.dirname(os.path.abspath(__file__)); W = '/tmp/bridge/hw'
ENV = '. ~/esp/idf_env_x64.sh >/dev/null 2>&1;'
sh = lambda c, t=1500: subprocess.run(c, shell=True, capture_output=True, text=True, timeout=t)
def say(m): print(time.strftime('%H:%M:%S'), m, flush=True)
def get(p, t=6):
    try: return urllib.request.urlopen(f'http://{a.ip}{p}', timeout=t).read().decode('latin1')
    except Exception: return None
full = f'{W}/XZG_{a.legacy}.full.bin'; assert os.path.exists(full), f'missing {full}'
say('flash legacy ' + a.legacy)
sh(f'{ENV} esptool --port {a.port} --baud 115200 erase-flash >/dev/null 2>&1; {ENV} esptool --port {a.port} --baud 115200 write-flash --flash-mode dio --flash-size 4MB 0x0 {full} | tail -1')
for _ in range(60):
    r = get('/api?action=1&param=root')
    if r and f'"VERSION":"{a.legacy}"' in r: break
    time.sleep(3)
else: sys.exit('legacy web did not come up')
exp = {'hostname': f'rt{a.name}', 'timeZone': 'Europe/Berlin', 'ntpServ1': 'ntp1.test.local', 'ntpServ2': 'ntp2.test.local', 'socketPort': '6639'}
mq = {'enable': '1', 'server': a.lan, 'port': '1884', 'user': 'miguser', 'pass': 'migpass', 'topic': f'xzgrt{a.name}', 'interval': '45', 'reconnectInt': '20', 'discovery': '1'}
def post(page, kv):
    body = '&'.join(f'{k}={v}' for k, v in {'pageId': page, **kv}.items())
    say(f'page {page}: ' + sh(f'curl -s -m 20 -d "{body}" http://{a.ip}/saveParams -o /dev/null -w "%{{http_code}}"').stdout)
post(1, exp); post(7, mq); time.sleep(5)
say('legacy hwRev=' + str((json.loads(get('/api?action=1&param=root') or '{}')).get('hwRev')))
srv = subprocess.Popen(['python3', os.path.join(HERE, '..', 'serve.py'), '--bin', a.target, '--port', a.http_port], stdout=open(f'{W}/serve_{a.name}.log', 'w'), stderr=subprocess.STDOUT)
try:
    env = dict(os.environ, HW_PORT=a.port, HW_IP=a.ip, HW_LAN=a.lan, HW_LEGACY_VER=a.legacy)
    r = subprocess.run(['python3', os.path.join(HERE, 'hw.py'), f'rt_{a.name}_{a.legacy}', '--no-restore', '--bridge', a.bridge, '--manifest', f'http://{a.lan}:{a.http_port}/manifest.json', '--max-min', '14'], env=env, capture_output=True, text=True)
    open(f'{W}/rt_{a.name}_{a.legacy}.run.txt', 'w').write(r.stdout)
finally: srv.terminate()
if 'RESULT NEW_FW_UP' not in r.stdout: sys.exit('migration did not reach NEW_FW_UP:\n' + r.stdout[-600:])
time.sleep(10); bk = get('/backup', 10) or ''; cfg = json.loads(bk).get('cfg', {}) if bk else {}
flat = json.dumps(cfg)
fails = 0
for k, v in {**exp, **{'mqtt.' + k: v for k, v in mq.items()}}.items():
    if k in ('hostname',): continue   # not carried over by design
    ok = (f'"{v}"' in flat) or (v.isdigit() and f': {v}' in flat); fails += not ok
    say(f'{"PASS" if ok else "FAIL"} {k}={v}')
hw = get('/api?action=1&param=hw'); h = json.loads(hw) if hw else {}
role = cfg.get('hw-config', {}).get('uart1', {}).get('role'); st = h.get('hwStatus'); name = h.get('boardName')
for lbl, ok in (('uart1 role Z-Stack', role == 1), ('board not Multi_*', bool(name) and not str(name).startswith('Multi')), ('board status 2 or 4 (or 1)', st in (1, 2, 4))):
    fails += not ok; say(f'{"PASS" if ok else "FAIL"} {lbl} (board={name} status={st} role={role} cand={h.get("hwCand")})')
sys.exit(1 if fails else 0)
