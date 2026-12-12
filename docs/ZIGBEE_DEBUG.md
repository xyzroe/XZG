# Zigbee debugging: network log + trace

## Logs to a host (netlog UDP sink)
Logs page (or `POST /saveParams` with `pageId=10&logStdout=on&logLevel=3&logUdpEn=on&logUdpHost=<host>&logUdpPort=6789`)
starts the UDP sink at runtime, no reboot. Boot lines are buffered and sent once the network is up.

Receiver: `tools/zigbee/logrecv.py` (python3, no deps) writes `~/xzg_development/logs/xzg-80-YYYYMMDD.log`,
one local timestamp per line, files older than 7 days removed. Options: `--port --dir --prefix --src --days`.
Permanent on macOS: copy `tools/zigbee/ua.xzg.logrecv.plist` to `~/Library/LaunchAgents/` (replace HOME_DIR),
`launchctl load ~/Library/LaunchAgents/ua.xzg.logrecv.plist`; stop with `launchctl unload ...`.
Without launchd: `nohup tools/zigbee/logrecv.py >/dev/null 2>&1 &`.

## Zigbee trace (tag `zbtr`)
Level without reflashing: `GET /api/zigbee/log` -> `{"level":1,"dropped":0}`;
`POST /api/zigbee/log {"level":N,"persist":true}` (persist false = until reboot; stored in NVS `zbLogLvl`).
- 0 off
- 1 events (default): `annce`, `tc join ... parent`, `leave ... rejoin`, `zcl rx` / `zdo rx` summaries with LQI,
  `route <nwk> via <relays>`, `tx error tsn .. <status name>`, `timeout SREQ`, `permit join`, `<name> offline` / `online again`.
- 2 frames: plus every MT frame `MT< cmd [len] hex` (in) / `MT> ...` (out), payload cut at 32 bytes (`..+N`).
Rate limit: events 20/s (burst 40), frames 40/s (burst 80); drops counted in `dropped` and shown as `(+N dropped)`.
The other zigbee tags (`zstack`, `zb_core`, `zb_glue`, `zb_diag`, `interview`, `libclient`) log as before.

## Looking at it
```
L=~/xzg_development/logs/xzg-80-$(date +%Y%m%d).log
tail -f $L | grep --line-buffered -E 'zbtr|zb_core|zstack'
grep -E 'zbtr: (annce|tc join|leave)' $L          # joins / rejoins / leaves
grep -E 'offline|online again' $L                 # availability
grep -E 'tx error|timeout|route' $L               # delivery / routing problems
grep 'zcl rx 5058' $L                             # one device by nwk
```
