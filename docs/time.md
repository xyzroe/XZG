# Time

The gateway has no battery-backed clock: after every boot the time is invalid until it is synchronised over the network (SNTP). Until then, everything that needs a correct clock waits.

## Where the time settings live

| Setting | Where | Default |
|---|---|---|
| NTP server 1 | **Network** page, **NTP** card | pool.ntp.org |
| NTP server 2 | **Network** page, **NTP** card | time.google.com |
| Get NTP server from DHCP (auto) | **Network** page, **NTP** card | on |
| Timezone | **General** page, Device card | Europe/Berlin |

- **Get NTP server from DHCP (auto)** (default **on**): an NTP server offered in the DHCP lease is used first; servers 1 and 2 stay as fallbacks. Switch it off to use only your own servers.
- Empty server fields fall back to the defaults. Max 49 characters per server.
- Time is re-synchronised whenever Ethernet or Wi-Fi gets an IP.
- A POSIX TZ string is accepted in the timezone field; an unknown zone name falls back to UTC.
- Changing the time zone applies immediately without a restart.

## What needs a correct time

| Feature | Why |
|---|---|
| Night mode for the LEDs | the off-window is checked against local time ([General](general.md#led-configuration)) |
| WireGuard VPN | the tunnel starts only after a valid time (TLS-style handshakes fail on a wrong clock — see [VPN](VPN.md)) |
| TLS connections (updates, bridge) | certificate validation needs a valid clock ([Update & recovery](update.md)) |
| Logs and MQTT timestamps | events make sense only with a clock |
| Scheduled update check | runs "at HH:MM local time" and waits for the clock to be synchronised ([Update & recovery](update.md#scheduled-check)) |

## Troubleshooting

| Symptom | What to check |
|---|---|
| Wrong time after a reboot | Expected until SNTP succeeds; wait a minute after the network is up |
| Time never becomes valid | NTP servers reachable? DNS works? Check the servers on the Network page and the DNS settings |
| Night mode does not switch | Needs a valid time; also check that start/end hours are right |
| WireGuard does not start | It waits for time sync first; check NTP, then see [VPN troubleshooting](VPN.md#troubleshooting) |
| The clock in the top bar is off | It shows device local time — check the timezone on the General page (the clock itself is per-browser 12/24 h — see [Web interface](web-interface.md#status-bar)) |
