# Logs & debugging

The firmware log can be sent from the UART0 console to UDP, TCP, HTTP POST, MQTT and SSE, and followed live in the browser. Configure it on the **Logs** page (**Tools** → **Logs**, `/logs`); **Save** applies all settings immediately, without a reboot.

Logging never stalls the firmware: if a sink cannot keep up, lines are dropped and counted. Sinks wait for the network and reconnect automatically. Disabled sinks use no memory.

## Log levels

One level for all messages:

| Value | Level |
| ----- | ----- |
| 0 | None |
| 1 | Error |
| 2 | Warning |
| 3 | Info |
| 4 | Debug |
| 5 | Verbose |

- Default: **3 (Info)**.
- For bug reports, raise the level to 4 (Debug) or 5 (Verbose) while reproducing the problem (see [Capturing a log](#capturing-a-log-for-a-bug-report)).

## The Logs page (/logs)

![Logs page /logs: Status card, Live log viewer (Live badge), settings cards](assets/images/wiki/logs-page.png)

### Status card

Refreshed every 2 s:

- **UDP** — lines sent / dropped plus the last error text
- **TCP** — "Connected" or "Disconnected"
- **HTTP** and **MQTT** — "OK" or "Disconnected"
- **SSE** — number of connected viewers
- **Heap free** — free heap in KiB

As JSON: `GET /api?action=1&param=logStat` (per sink `on`, `sent`, `drop`, `err`, `conn`; `clients` for SSE; `heapFree` in bytes).

### Live log viewer

Shows the log live via the [SSE sink](#sse-browser-stream), which must be enabled and saved first.

- Only *new* lines appear, no history; the last 300 lines stay on screen.
- Autoscroll follows the bottom unless you scroll up.

Out-of-range ports and levels are reset to their defaults on **Save**.

## Log sinks

Any combination can run at once.

### UART0 console

| Setting | Description | Default |
| ----- | ----------- | ------- |
| "UART0 console" | Keep log output on the UART0 console | on |

!!! info "USB bridge mode"
    In USB bridge mode console output is blocked automatically (UART0 carries the bridge traffic); the network sinks keep working.

### UDP

| Setting | Description | Default |
| ----- | ----------- | ------- |
| "UDP" | Enable the UDP sink | off |
| "Host" | IPv4 address, broadcast address or mDNS name (`.local`), max 60 chars | 255.255.255.255 |
| "Port" | 1–65535 | 6789 |

One datagram per line; broadcast allowed.

### TCP (client)

| Setting | Description | Default |
| ----- | ----------- | ------- |
| "TCP" | Enable the TCP sink | off |
| "Host" | Server the device dials out to | (empty) |
| "Port" | 1–65535 | 8080 |

The device is the TCP *client*: it connects out to `host:port` and reconnects with backoff (1–30 s). Needs a host to start.

### HTTP POST

| Setting | Description | Default |
| ----- | ----------- | ------- |
| "HTTP POST" | Enable the HTTP sink | off |
| "URL" | Target URL, `http://` only, max 63 chars | http://host:8000 |

Lines are batched (up to 1024 bytes or 1 s) and posted as `text/plain`. On a timeout (3 s) or non-2xx response the batch is dropped.

### MQTT

| Setting | Description | Default |
| ----- | ----------- | ------- |
| "MQTT" | Enable the MQTT sink (uses the device MQTT connection — [MQTT](mqtt.md) must be enabled) | off |
| "Topic" | Publish topic, max 60 chars; empty = `<base topic>/log` | (empty) |



### SSE (browser stream)

| Setting | Description | Default |
| ----- | ----------- | ------- |
| "SSE" | Enable the SSE sink | off |

Stream at `http://<device-ip>/log-stream` (web viewer, `curl -N`, any SSE client):

- Same login and IP access rules as the web UI; disabled sink = 404.
- Max 2 clients; more get HTTP 500 "too many log clients".
- One `data:` event per line; `: ping` every 15 s when idle.
- Without clients, lines are discarded.

## Limits

| Item | Limit |
| ---- | ----- |
| Maximum line length | 255 characters (longer lines are cut) |
| Buffer per sink | 2048 bytes; overflow = lines dropped |
| Field lengths | host and topic 64 bytes each, URL 128 bytes |
| Live viewer history | 300 lines |
| Concurrent SSE clients | 2 |

## Capturing a log for a bug report

1. Set **Level** to **4 (Debug)** or **5 (Verbose)** and press **Save**.
2. Reproduce the problem and capture the log with one of the methods below.
3. If the device crashed, also grab the crash dump on the [Debug page](#debug-page-debug) and attach `coredump.bin` to the report.

### In the browser

Logs page → enable **SSE (browser stream)** → **Save** → **Start**, then copy the relevant lines from the viewer.

### From a computer

``` bash
# SSE (login session required)
curl -N http://<device-ip>/log-stream

# UDP (default: broadcast to 255.255.255.255:6789)
nc -ul 6789

# TCP (the device dials OUT to you; default port 8080)
nc -l 8080

# MQTT: subscribe to <base topic>/log (or the configured topic)
mosquitto_sub -h <broker> -t '<base topic>/log'
```

### After a crash

On the Debug page press **Report issue** (opens a prefilled GitHub issue) and attach the downloaded `coredump.bin`. Optional local decode: `idf.py coredump-info -c coredump.bin`.

## Debug page (/debug)

**Tools** → **Debug**: File manager, Crash dump, Partitions.

![Debug page /debug: File manager, Crash dump, Partitions cards](assets/images/wiki/debug-page.png)

### File manager

![Debug page, File manager card](assets/images/wiki/debug-file-manager.png)

Browse, upload, download and delete files on the web-files partition; the `/persist` partition (Zigbee data) is read-only.

- Text files up to 64 KiB can be previewed.
- Deleting web files (`.gz .html .css .js .ico .svg`) asks for extra confirmation.

### Crash dump

![Debug page, Crash dump card](assets/images/wiki/debug-crash-dump.png)

Shows whether a crash dump is stored, with a summary (panic reason, task, backtrace, last reset reason).

- **Download** — `coredump.bin` for bug reports.
- **Report issue** — prefilled GitHub issue.
- **Clear** — erases the dump.

### Partitions

![Debug page, Partitions card](assets/images/wiki/debug-partitions.png)

Partition table with size and usage or version (`app0` = firmware, `loader`, `littlefs` = web files, `persist` = Zigbee data). An unmountable `persist` shows *corrupt* or *missing*; its data is kept, never formatted automatically. See [Update & recovery](update.md#loader-and-recovery).
