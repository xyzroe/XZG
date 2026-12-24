# Logs & debugging

The firmware's log output (ESP-IDF `ESP_LOGx`) can be mirrored from the UART0 console to five network sinks — UDP, TCP, HTTP POST, MQTT and SSE — and followed live in the browser. Everything is configured on the **Logs** page (`/logs`), stored in NVS, and applied immediately after **Save** — no reboot needed.

The network logging is a lightweight custom rewrite (sink ideas adapted from the MIT-licensed *esp-idf-net-logging* project): the log hook never blocks, never allocates and never asserts. Each enabled sink runs in its own FreeRTOS task with a small ring buffer; if the buffer fills up, lines are dropped and counted instead of stalling the firmware, and disabled sinks cost no heap. Sinks wait for the network (Ethernet or Wi-Fi) themselves and reconnect automatically with backoff. A sink's own output is never fed back to it, and nothing is logged from interrupt context.

## Log levels

One global level applies to all log tags at once:

| Value | Level |
| ----- | ----- |
| 0 | None |
| 1 | Error |
| 2 | Warning |
| 3 | Info |
| 4 | Debug |
| 5 | Verbose |

- Default: **3 (Info)**; invalid values fall back to Info.
- A new level is applied immediately after **Save** — no reboot.
- For bug reports, raise the level to 4 (Debug) or 5 (Verbose) while reproducing the problem (see [Capturing a log](#capturing-a-log-for-a-bug-report)).

## The Logs page (/logs)

Open **Tools** and select the **Logs** tab (terminal icon), next to the System and Debug tabs.

![Logs page /logs: Status card, Live log viewer (Live badge), settings cards](assets/images/wiki/logs-page.png){ data-title="Logs page /logs: Status card, Live log viewer (Live badge), settings cards" }

### Status card

The **Status** card is refreshed every 2 seconds and shows, per sink:

- **UDP** — lines sent / dropped plus the last error text
- **TCP** — "Connected" or "Disconnected"
- **HTTP** and **MQTT** — "OK" or "Disconnected"
- **SSE** — number of connected viewers
- **Heap free** — free heap in KiB

The same data is available as JSON via `GET /api?action=1&param=logStat` (per sink: `on`, `sent`, `drop`, `err`, `conn`; `clients` for SSE; plus `heapFree` in bytes). The root page status also exposes `logOn` (network sinks running, SSE excluded) and `logBad` (a sink reported an error).

### Live log viewer

The **Live log viewer** streams the log directly in the browser over an SSE connection to `/log-stream`:

- Buttons **Start**, **Stop**, **Clear**; the state badge shows **Stopped** (red), **Connecting...** (yellow) or **Live** (green).
- Only *new* lines appear — there is no history playback.
- The last 300 lines are kept on screen; autoscroll follows the bottom unless you scroll up.
- Every line is tagged with its level letter (E/W/I/D/V).

If the SSE sink is disabled, **Start** fails with: "Cannot connect: enable the SSE sink below and press Save (max 2 viewers at a time)."

!!! note "Login required"
    The `/log-stream` endpoint follows the same login and IP access rules as the rest of the web UI, and allows a maximum of 2 concurrent clients.

### Saving

All settings cards share one form: press **Save** once and every log setting is validated, stored in NVS and applied immediately (the server responds with "ok"). Out-of-range ports and levels are clamped to their defaults.

## Log sinks

Any combination of sinks can run at the same time. Each enabled sink has its own 2048-byte ring buffer; overflow drops lines and counts them per sink (visible in the Status card).

### UART0 console

| Setting | Description | Default |
| ----- | ----------- | ------- |
| "UART0 console" | Keep `ESP_LOG` output on the UART0 console | on |

!!! info "USB bridge mode"
    In USB bridge mode console output is blocked automatically (UART0 carries the bridge traffic); the network sinks keep working.

### UDP

| Setting | Description | Default |
| ----- | ----------- | ------- |
| "UDP" | Enable the UDP sink | off |
| "Host" | IPv4 address, broadcast address or mDNS name (`.local`), max 60 chars | 255.255.255.255 |
| "Port" | 1–65535 | 6789 |

One datagram is sent per log line (broadcast is allowed). The host is resolved via DNS first, then mDNS with a 2 s timeout; failed lookups are retried every 10 s, and the burst queued while the network was down is retried up to 5 times.

### TCP (client)

| Setting | Description | Default |
| ----- | ----------- | ------- |
| "TCP" | Enable the TCP sink | off |
| "Host" | Server the device dials out to | (empty) |
| "Port" | 1–65535 | 8080 |

The device is the TCP *client*: it dials out to `host:port` and holds a single connection with keepalive (connect timeout 3 s, send timeout 2 s). On a lost connection it reconnects with backoff starting at 1 s, doubling up to 30 s; a peer that closes the link while idle is detected. The sink starts only when a host is set.

### HTTP POST

| Setting | Description | Default |
| ----- | ----------- | ------- |
| "HTTP POST" | Enable the HTTP sink | off |
| "URL" | Target URL, `http://` only, max 63 chars | http://host:8000 |

Lines are batched (up to 1024 bytes or 1 second) and posted as `text/plain`. On a timeout (3 s) or a non-2xx response the batch is dropped and counted, and the sink backs off up to 30 s before opening a fresh connection.

### MQTT

| Setting | Description | Default |
| ----- | ----------- | ------- |
| "MQTT" | Enable the MQTT sink (uses the device MQTT connection — [MQTT](mqtt.md) must be enabled) | off |
| "Topic" | Publish topic, max 60 chars; empty = `<base topic>/log` | (empty) |

The sink reuses the device's existing MQTT client. While the broker is offline the backlog waits in the ring buffer.

### SSE (browser stream)

| Setting | Description | Default |
| ----- | ----------- | ------- |
| "SSE" | Enable the SSE sink | off |

After enabling and saving, the stream is served at `http://<device-ip>/log-stream` for the web viewer, `curl -N` or any SSE client:

- Requires login (same access rules as the web UI); a disabled sink returns 404 "SSE log sink disabled".
- Max 2 concurrent clients; further clients get HTTP 500 "too many log clients".
- `text/event-stream` with `Cache-Control: no-cache` and `Access-Control-Allow-Origin: *`.
- On connect: `retry: 3000` and `: connected`; each line arrives as a `data:` event; an idle `: ping` comment is sent every 15 s.
- While no client is connected, lines are discarded (not counted as drops).

## Limits

| Item | Limit |
| ---- | ----- |
| Maximum line length | 255 characters (longer lines are cut) |
| Ring buffer per enabled sink | 2048 bytes; overflow = drop + count |
| HTTP / SSE batch buffer | 1024 bytes |
| Live viewer history | 300 lines |
| Concurrent SSE clients | 2 |
| Storage | host and topic 64 bytes each, URL 128 bytes |

## Capturing a log for a bug report

1. On the Logs page raise **Level** to **4 (Debug)** or **5 (Verbose)** and press **Save** (applies immediately, no reboot).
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

!!! warning "Crash reports"
    On the Debug page press **Report issue** — it opens a prefilled GitHub issue (firmware, ESP-IDF, GCC, chip, board, reset reason, panic, task, PC, backtrace, ELF SHA). Attach the downloaded `coredump.bin` and, if you can, decode it locally with `idf.py coredump-info -c coredump.bin`.

## Debug page (/debug)

The **Debug** tab (bug icon) in the **Tools** menu group has no settings form — it is a diagnostics toolbox with three cards: File manager, Crash dump, Partitions.

![Debug page /debug: File manager, Crash dump, Partitions cards](assets/images/wiki/debug-page.png){ data-title="Debug page /debug: File manager, Crash dump, Partitions cards" }

### File manager

![Debug page, File manager card](assets/images/wiki/debug-file-manager.png){ data-title="Debug page, File manager card" }

A browser for the `/fs_data` LittleFS web partition; the `/persist` partition (Zigbee data) is listed read-only (`/fs/list`, `/fs/put`, `/fs/mkdir`, `/fs/del`, `/fs/get` endpoints):

- Breadcrumb navigation, a usage bar ("X used of Y (Z free)", red above 90%), and **Upload** (with progress bar), **New folder**, **Refresh** buttons.
- Files can be downloaded, and small text files (up to 64 KiB, extensions `.txt .json .html .css .js .csv .log .conf .md`) can be previewed in a modal.
- Deleting web files (`.gz .html .css .js .ico .svg`) asks for an extra confirmation.

### Crash dump

![Debug page, Crash dump card](assets/images/wiki/debug-crash-dump.png){ data-title="Debug page, Crash dump card" }

Shows whether a crash dump is stored — "No crash dump saved" or "Crash dump present, X KB" — with a summary: panic reason, task, PC, cause, backtrace, ELF SHA and the last reset reason.

- **Download** — saves `coredump.bin` (attach it to bug reports).
- **Report issue** — opens a prefilled GitHub issue with the system details.
- **Clear** — erases the dump (asks for confirmation).

### Partitions

![Debug page, Partitions card](assets/images/wiki/debug-partitions.png){ data-title="Debug page, Partitions card" }

Lists the installed partition table: name, type/subtype, offset, size, and used space or version (`app0` = running firmware, `loader` = loader version and protocol, `littlefs` = web files, `persist` = Zigbee data). A `persist` partition that cannot be mounted shows *corrupt* or *missing*; its data is kept and never formatted automatically. The table and the update flow are explained in [Tools & updates](tools.md#loader-and-recovery).

There is no second app slot any more, so the former *Firmware slots* card and its *Boot from this* button are gone.

## Not available in this firmware

- There is no dedicated UART log sink; a UART traffic sniffer sink is an open idea, off by default.
- The legacy log-fetch API (`action=9`, `API_GET_LOG`) is reserved and unused.
