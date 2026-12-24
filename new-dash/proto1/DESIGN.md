# XZG holographic dashboard - design notes

Single file `index.html` (inline CSS/JS/SVG, ~27 KB, no external requests). Dev: `node server.mjs <device-ip> 3100`
(GET-only proxy of `/api`, `/events`, `/log-stream`, streams SSE unbuffered). Offline: `index.html?mock=full|minimal|degraded`
(fixtures are inlined in `<script id=fx>`; `fixtures.json` is an extracted copy, device-shaped: `root`, `radioInfo`, `chip`, `logs`).

## Design tokens (CSS variables on `:root`)
- `--bg #070c1c`, `--bg2 #0d1a33`, `--panel #0a1429`, `--ink #d6e6ff`, `--mut #7d8fb0` (secondary text)
- status: `--ok #3cff8a`, `--warn #ffc02e`, `--err #ff4d5e`, `--off #6b7585`, `--info/--accent #5cf0ff`
- `--font` system monospace stack, `--px: 4px 4px 0 #000a` (hard pixel shadow), `--step: 80ms steps(2)` (hover transition)
- `[data-s=ok|warn|err|off|info]` sets `--st`; icons, status text, bars, antennas, LEDs use `--st`/`currentColor`.

## Card system
`.card`: translucent panel + `backdrop-filter: blur(6px)`, 1px accent border, faint glow, hard offset shadow, two pixel corner
brackets (`::before/::after`). Hover (card and `.row`): `translate(-1px,-1px)` + stronger glow. `prefers-reduced-motion` kills animation.
Layout (`#room` grid, named areas): >=1024px `net hub radio / net sys log`; >=640px 2 columns (hub on top); phone 1 column
hub, net, radio, sys, log. A `[hidden]` card leaves the grid and the rest re-flows (`#room:has(#c-net[hidden])` alt template).

## Status semantics
ok green = healthy/online/active; warn amber = degraded (weak WLAN, connecting, busy radio, high load);
err red = offline/failed; off grey = inactive/disabled; info cyan = neutral (uptime, INFO log).
Thresholds (`THR`, warn/err): temp 70/85 C, cpu 70/90 %, ram 75/90 %, fs 80/90 %. WLAN bars: >-55:4, >-65:3, >-75:2, >-85:1, else 0;
WLAN state warn when not connected or <=1 bar. Hub health = worst of net rows + radios (no radio = warn).

## Components
hub emblem (SVG, antennas/LEDs follow `hub.health`), connection badge (live / reconnecting / mock), Network row (icon, name,
status, detail line), System metric (icon + label + value, optional bar; thermometer/battery SVG fill via `--f`), key/value row,
Radio module (info + CSS antenna: bar, `::before` tip, `::after` rings, pulsing when active), Log line (time, level tag, message).
Sprite symbols: lan, wifi (4 rects, `--o1..--o4` opacity), mqtt, vpn, therm, batt, cpu, clock, chip, fs, ant, log.
Rendering: `list()` keyed reconcile + `T/S/V` setters only write on change (hover/animations survive 1 Hz ticks); device strings only
via `textContent`, no `innerHTML`.

## Data contract (renderer knows only this)
```
model = { hub:{name,version,health:'ok'|'warn'|'err'},
  net:[{id:'lan'|'wlan'|'mqtt'|'vpn', state:'ok'|'warn'|'err'|'off', text, detail:[...], signal?:0..4}],
  sys:{uptimeS,tempC?,cpuPct?,ramPct?,fsPct?,fw,idf?,chip?,time?},
  radios:[{n,chip,protos:[...],status:'ok'|'warn'|'off',statusText,fw?,ieee?,metrics:[{k,v,unit?}],devices?,rssi?,txPower?}],
  logs:[{t:'HH:MM:SS',lvl:'info'|'warn'|'err',msg}] }
```
Optional radio slots (`devices`, `rssi`, `txPower`, extra `metrics` e.g. frequency/channel) render only when present - the API has none yet.

## API -> model mapping (`adapt(root, radioInfo, chip)`)
| model | source |
|---|---|
| net lan | `ethEnbl` row; `ethConn` online/offline; `ethSpd`, `ethIp` |
| net wlan | `wifiEnbl` (NOT wifiEnable) row; `wifiConn`, `wifiSsid`, `wifiIp`, `wifiRssi` (string "-" when offline) |
| net mqtt | row only if `mqBroker` != "-" (root has no mqttEnable; `mqBroker` is "-" when disabled) or `mqttEnable`; `mqConnect`, `mqPublished`, `mqReceived` |
| net vpn | row if `wgInit` key exists (only sent when WG enabled); `wgConnect`, `wgDeviceAddr`, `wgRemoteAddr` |
| sys | `uptime` is **ms** (verified: +4.1e3 per 4 s), `deviceTemp` (string), `espCpu`, `espHeapUsed/espHeapSize` (KB), `espFsUsed/espFsSize`, `VERSION`, `idfVersion`, `espModel`/`chip.model`, `espCores`, `espFreq`, `localTime` |
| hub | `hostname` (fallback `deviceId`), `VERSION`, health derived |
| radios | `radioInfo[]` where `role` != "raw"; `uart`->n, `model`->chip, `type` znp->Zigbee/Z-Stack, ezsp->Zigbee/EmberZNet, else raw type; `ok`/`busy` -> Active/Inactive/Busy; `fw`, `proto`, `ieee`, `rtt` (ms), `reason` when inactive |
| logs | SSE `/log-stream` default `message` events: ANSI stripped, `I|W|E (ms) tag: msg` -> level, D/V dropped, unparsable line -> INFO; timestamp = browser receive time; keeps 5, newest first; stream is silent when idle |
Live: `GET /api?action=1&param=root|chip` once, `radioInfo` every 10 s, SSE `/events` `root_update` partial JSON merged into root
(`finish` ignored), uptime interpolated locally each second. Reconnect backoff 1 s -> 15 s. Read-only (GET only).
