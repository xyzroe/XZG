#!/usr/bin/env python3
"""Hardware scenario runner for the migration bridge (test device Olizig .87 on /dev/cu.usbserial-14610).
usage: hw.py NAME [--legacy-first] [--cut-regex RE --cut-delay S] [--no-restore] [--bridge PATH] [--max-min 14]
Sequence: restore full backup (esptool) -> [legacy OTA of 20240914 to move legacy into app1] -> UART logger
-> upload bridge -> manifest override -> watch; optional EN reset ('power cut') S seconds after RE appears."""
import argparse, os, re, subprocess, sys, threading, time, urllib.request, serial
PORT=os.environ.get('HW_PORT','/dev/cu.usbserial-14610'); IP=os.environ.get('HW_IP','192.168.168.87'); LAN=os.environ.get('HW_LAN','192.168.168.91')
LEGACY_VER=os.environ.get('HW_LEGACY_VER','20240914')
BK=os.path.expanduser('~/xzg_development/backups/olizig87_full_20261205.bin')
BR=os.path.expanduser('~/xzg_development/wt-bridge/tools/bridge/build_real/xzg_bridge.bin')
LEG='/tmp/bridge/hw/XZG_20240914.ota.bin'
ap=argparse.ArgumentParser(); ap.add_argument('name'); ap.add_argument('--legacy-first',action='store_true')
ap.add_argument('--cut-regex'); ap.add_argument('--cut-delay',type=float,default=0); ap.add_argument('--no-restore',action='store_true'); ap.add_argument('--cut-count',type=int,default=1)
ap.add_argument('--bridge',default=BR); ap.add_argument('--max-min',type=float,default=14); ap.add_argument('--manifest',default=f'http://{LAN}:8099/manifest.json'); a=ap.parse_args()
LOG=f'/tmp/bridge/hw/{a.name}.log'; T0=time.time()
def say(m): print(f'[{time.time()-T0:6.0f}s] {m}',flush=True)
def sh(c,t=900): return subprocess.run(c,shell=True,capture_output=True,text=True,timeout=t)
def http(p,t=4):
    try: return urllib.request.urlopen(f'http://{IP}{p}',timeout=t).read().decode('latin1')
    except Exception as e: return None
def wait_http(pred,tmo,what):
    e=time.time()+tmo
    while time.time()<e:
        r=http('/api?action=1&param=root')
        if r and pred(r): return r
        time.sleep(3)
    say(f'TIMEOUT waiting for {what}'); return None
ENV='. ~/esp/idf_env_x64.sh;'
if not a.no_restore:
    say('restore backup'); r=sh(f'{ENV} esptool --port {PORT} --baud 115200 write-flash --flash-mode dio --flash-size 4MB 0x0 {BK} 2>&1 | tail -2',1200); say(r.stdout.strip().replace('\n',' | ')[:200])
    if not wait_http(lambda r:f'"VERSION":"{LEGACY_VER}"' in r,120,'legacy web'): sys.exit(2)
say('legacy up')
s=serial.Serial(PORT,115200,timeout=0.005); s.dtr=False; s.rts=False
buf=[]; lock=threading.Lock(); stop=False; evt={'cut_at':None,'cut_done':False,'n':0}
def reader():
    f=open(LOG,'wb'); tail=b''
    while not stop:
        d=s.read(max(1,s.in_waiting))
        if d:
            f.write(d); f.flush(); tail=(tail+d)[-600:]
            if a.cut_regex and not evt['cut_at'] and re.search(a.cut_regex.encode(),tail): evt['cut_at']=time.time()+a.cut_delay; say(f'cut armed: {a.cut_regex} +{a.cut_delay}s')
        if evt['cut_at'] and not evt['cut_done'] and time.time()>=evt['cut_at']:
            s.rts=True; time.sleep(0.25); s.rts=False; evt['n']+=1; say(f'*** CUT {evt["n"]} (EN reset) ***')
            if evt['n']<a.cut_count: evt['cut_at']=None; tail=b''
            else: evt['cut_done']=True
threading.Thread(target=reader,daemon=True).start()
time.sleep(25)  # opening the port reset the board; let it boot
def upload(path,tag):
    t=time.time(); r=sh(f'curl -s -m 240 -F "file=@{path}" http://{IP}/update -o /dev/null -w "%{{http_code}}"',260); say(f'{tag} upload done code={r.stdout} {time.time()-t:.0f}s')
if a.legacy_first:
    upload(LEG,'legacy-ota'); wait_http(lambda r:f'"VERSION":"{LEGACY_VER}"' in r,150,'legacy after ota'); time.sleep(20)
upload(a.bridge,'bridge')
for i in range(90):
    r=http('/?manifest='+a.manifest,2)
    if r and 'bridge' in r.lower(): say('manifest override sent'); break
    time.sleep(1.5)
end=time.time()+a.max_min*60; res='timeout'
while time.time()<end:
    time.sleep(5)
    r=http('/api?action=1&param=root')
    pi0=http('/partinfo',4)
    if pi0 and '"fw":"' in pi0 and '"project":"XZG_esp-idf"' in pi0 and '"running":true' in pi0: res='NEW_FW_UP'; break
    if r and f'"VERSION":"{LEGACY_VER}"' in r and evt['cut_done'] and time.time()-evt['cut_at']>60: res='LEGACY_UP_AFTER_CUT'; break
    if evt['cut_done'] and a.cut_count>1 and time.time()-evt['cut_at']>150:
        pg=http('/',4) or ''; res='RECOVERY_PAGE' if 'ecovery' in pg else 'NO_RECOVERY_PAGE'; break
    if (not r) and evt['cut_done'] and time.time()-evt['cut_at']>170: res='NO_RESPONSE_AFTER_CUT'; break
    if r and f'"VERSION":"{LEGACY_VER}"' in r and time.time()-T0>200 and b'bridge: failed' in open(LOG,'rb').read(): res='LEGACY_UP_AFTER_FAIL'; break
if res=='NEW_FW_UP': time.sleep(40)
pi=http('/partinfo',6); say(f'RESULT {res}')
if pi: say('partinfo: '+pi[:400])
stop=True; time.sleep(1); s.close()
try:
    subprocess.run(f'{ENV} esptool --port {PORT} --baud 115200 read-flash 0x9000 0x5000 /tmp/bridge/hw/{a.name}_nvs.bin >/dev/null 2>&1',shell=True,timeout=120)
    ns=subprocess.run(f'{ENV} python3 $IDF_PATH/components/nvs_flash/nvs_partition_tool/nvs_tool.py /tmp/bridge/hw/{a.name}_nvs.bin -d namespaces --color never 2>&1',shell=True,capture_output=True,text=True,timeout=60).stdout
    say('NVS namespaces: '+' '.join(re.findall(r'[A-Za-z0-9_-]+-config|storage|phy|bridge',ns)))
except Exception as e: say(f'nvs probe failed {e}')
txt=open(LOG,'rb').read().decode('latin1')
say('bridge lines: '+' | '.join(l.strip()[:90] for l in txt.splitlines() if l.startswith('bridge:') and 'POINT OF NO RETURN in' not in l)[-700:])
say('boot markers: '+str(re.findall(r'rst:0x\w+ \(\w+\)|ESP-IDF v[\d.]+ 2nd stage bootloader|Project name:\s+\S+',txt))[-400:])
