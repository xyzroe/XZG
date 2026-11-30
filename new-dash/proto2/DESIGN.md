# XZG dashboard v2 - "pixel room" design notes

Single file `index.html` (inline CSS/JS/SVG, ~47 KB, no external requests, no raster, no fonts). Dev: `node server.mjs <device-ip> 3100`
(GET-only proxy of `/api`, `/events`, `/log-stream`). Offline: `index.html?mock=full|minimal|degraded` (fixtures inlined in `<script id=fx>`,
`fixtures.json` = extracted copy). Data logic (adapt/render/SSE/mocks) is v1's; v2 changed only the look + optional `deviceTypes`.

## Palette (CSS vars on `:root`)
- scene: `--s0 #0d1220` void, `--s1 #1b2740` shadow, `--s2 #263a5e` left wall, `--s3 #31507e` back wall, `--s4 #3f6699` lit right wall,
  `--s5 #6a8fc4` caps/highlights, `--s6 #5a3420` dark wood, `--s7 #95582e` wood, `--s8 #c27a40` light wood, `--s9 #e8a964` warm light,
  `--sa #8a93a6` grey plastic, `--sb #d4d7df` light plastic, `--sc #2b3346` dark device, `--sh #2f7a46` dark green, `--si #ffd84a` yellow
- ui: `--panel #0e1830`, `--line #6a8fc4`, `--ink #eef3ff`, `--mut #93a3c4`; status `--ok #4dff88` `--warn #ffa23a` `--err #ff5a5a`
  `--off #7d8696` `--info #5ab0ff` `--pur #b77bff`. Scene classes `.s0..`, `.sd/.sg/.sf/.so` = ok/err/info/warn fills.
- `[data-s=ok|warn|err|off|info]` sets `--st` plus 3 icon tones `--a` (main), `--b` (dark), `--c` (light).

## Scene (`#scene`, decorative, fixed behind everything)
Inline SVG, viewBox 480x270, `preserveAspectRatio="xMidYMid slice"`, `shape-rendering:crispEdges`. Cut-away room: back wall with
panel lines, two perspective side walls with light caps + thick front edges, wood-plank floor (`pattern#pl`) with front slab and an
isometric diamond rug; window with night landscape (clipPath), framed picture, shelf (console, cartridges), desk with 2 CRTs
(`symbol#crt` reused via `<use>`), keyboard, desk lamp (warm radial glow), wall LED board, left rack tower with blinking LEDs,
right cabinet; foreground retro computer, console + pad, gameboy, joystick; orange/blue/red stepped cable polylines into the router.
Router `#rt` (centre, on a pedestal): 4 antennas, tips + 8 LEDs + halo gradient use `--a` from `data-s=hub.health` (render sets it);
LEDs/tips blink with `steps()`. Vignette gradient on top. <1024px: `filter:brightness(.42)` (dimmed background).

## Panel system (`.card`)
Navy 84% + `backdrop-filter:blur(5px)`; pixel border = 4 hard box-shadows (2px, notched corners) + double hard offset shadow
(stepped) + faint blue glow. Desktop tilt: `.l` `perspective(900px) rotateY(7deg) rotateX(2deg)` (origin left), `.r` -7deg
(origin right), System Status flat. Bob: `translate` 0..-3px, `steps(4)`, 5-6 s, staggered. Hover: `transform:translate(-1px,-1px)`
(tilt eases to 0) + brighter border/glow. Rows: inset 2px frame, hover lifts + state-coloured frame. `prefers-reduced-motion` kills
all animation/transition; <1024px no bob/tilt.
Layout `#room` grid: >=1024px cols `1fr minmax(300px,350px) 1fr`, rows `minmax(53vh-28px,auto) auto`, areas `net hub radio` /
`net sys log` (hub = name plate under the scene router, sys below it). 640-1023px 2 columns, <640px single column
(hub, net, radio, sys, log). Hidden card drops out (`#room:has(#c-net[hidden])` template).
Typography: system monospace, weight 700, `letter-spacing:.02em`, `-webkit-font-smoothing:none`, `text-shadow:1px 1px 0 #000`;
titles 19px, rows 14-15px, details 11-12px. Labels end with ":"; log labels Info (blue) / Warning (orange) / Error (red).

## Icons (16x16 `<symbol>`s, crispEdges, multi-tone via `--a/--b/--c`)
i-lan (green monitor + ethernet plug), i-wifi (arcs; blue when ok), i-bars (signal, `--o1..--o4` opacity), i-mqtt (purple node
graph when ok), i-vpn (shield, teal when ok), i-therm (red mercury, `.tf` fill by `--f`), i-batt (fill `.bf` by `--f`, state colour),
i-cpu (chip), i-clock, i-fs (floppy), i-log, i-ant, i-sys; device gadgets 12x12: d-lamp, d-sensor, d-switch, d-contact, d-lock.
Radio illustration: `template#mast` (antenna on stand, tip = state colour, 3 arc pairs blue, `steps(1)` staggered when active),
gadget icons below it only for `deviceTypes`.

## Data contract (renderer knows only this)
```
model = { hub:{name,version,health:'ok'|'warn'|'err'},
  net:[{id:'lan'|'wlan'|'mqtt'|'vpn', state:'ok'|'warn'|'err'|'off', text, detail:[...], signal?:0..4}],
  sys:{uptimeS,tempC?,cpuPct?,ramPct?,fsPct?,fw,idf?,chip?,time?},
  radios:[{n,chip,protos:[...],status:'ok'|'warn'|'off',statusText,fw?,ieee?,metrics:[{k,v,unit?}],devices?,rssi?,txPower?,
           deviceTypes?:('lamp'|'sensor'|'switch'|'contact'|'lock')[]}],
  logs:[{t:'HH:MM:SS',lvl:'info'|'warn'|'err',msg}] }
```
Optional radio slots render only when present. `deviceTypes` (new, optional): passed through from `radioInfo[i].deviceTypes`,
whitelisted against `DT`; API has none yet, the `full` mock sets `["lamp","sensor","switch","contact"]` on module 1.
Status thresholds as v1 (`THR` temp 70/85, cpu 70/90, ram 75/90, fs 80/90; WLAN bars by RSSI). Device strings only via
`textContent`, no `innerHTML`.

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
