# Plan: one firmware for any radio chip, stack and protocol

_Drafted 2026-11-24. Covers the radio part of the former port scope (CCTools port, radio flashing from URL)._

**Status 2026-11-30.** Done: P1 control plane, P2 identification for Z-Stack (ZNP + TI BSL chip model) and EZSP (code only, untested on HW), roles per UART (`raw|zstack|ezsp`, P4 first part), MT bridge in the browser through `/mt` + `/connect` (P3.1 transport, XZG-MT is proxied via `mtproxy.c`). Open: Spinel/CPC/Z-Wave/Gecko probes, radio info in mDNS/HA, P3 hosting XZG-MT from LittleFS, P5 update checks, RFC 2217.

## Goal

The gateway firmware must work with **any** serial-attached radio module, not only TI CC2652:

- Chips: TI CC13xx/CC26xx/CC2538, Silicon Labs EFR32MG1x/2x, Telink, Espressif (C6/H2 as RCP/NCP), Nordic, others later.
- Stacks/firmware on them: Z-Stack (ZNP), Ember (EZSP/ASH), OpenThread RCP (Spinel/HDLC), Silabs multi-PAN (CPC),
  Z-Wave Serial API, BLE HCI, Matter/Thread border-router radios, vendor bootloaders (BSL, Gecko, …).
- Flashing and maintenance of those chips must not mean re-implementing every chip family inside the ESP.

## Principle

Split the problem into three planes. Only the first two live in the ESP firmware; the third stays in
[XZG-MT](https://github.com/xyzroe/XZG-MT), which already supports TI, Silabs, Espressif, Arduino and Telink.

| Plane | Where | What |
|---|---|---|
| Data | ESP | Transparent UART ⇄ TCP bridge (done: `uarts.c`). Protocol-agnostic, so ZHA/Z2M/OTBR/zwave-js/Matter all work unchanged. |
| Control | ESP | Reset / boot-mode lines, baud and flow control, exclusive "flash mode", lightweight identification. |
| Flash logic | XZG-MT | Chip-specific protocols (BSL, Gecko, ROM loaders). Talks to the gateway through the data and control planes. |

## What XZG-MT already expects from a gateway

- Data: raw TCP (default 6638) through its WebSocket⇄TCP bridge (`/connect?host=&port=`).
- Control ("zig-http" mode): URL templates for BSL / reset / baud, sent as plain HTTP GET to the gateway.
  Our `GET /api?action=8&cmd=1` (reset), `cmd=2` (BSL), `cmd=0` (router rejoin) are compatible with the original XZG API.
- Discovery: mDNS `_xzg._tcp`, `_zigstar_gw._tcp` (ESP side already advertises `_xzg._tcp`).

So the first step needs **no new flashing code in the ESP**: with the bridge fixed and reset/BSL implemented, XZG-MT can
detect and flash a TI chip through the gateway (this is what `tools/test/bridge_test.py --bsl` checks at protocol level).

## Radio items from the port scope

Moved here from the former port scope document and checked against the code on 2026-12-26.

| Item | State |
|------|-------|
| EZSP on real hardware (was "not tested") | done: ZB-GW03 (EZSP v13), Sonoff Dongle-M (EZSP v19) |
| Client IP whitelist for the socket bridge | done: `main/access.c` |
| Flashing radio firmware from a URL or file on the gateway (P3) | open; works from the browser through XZG-MT |
| XZG-MT stored on the gateway instead of proxied from the upstream host (P3.1) | open |
| Zigbee check to narrow board candidates at autodetect | done for a live radio (`main/zb_autodetect.c`) |
| mDNS serial service `_zigstar_gw` | open: only `_http._tcp` and `_xzg._tcp` are advertised |
| Spinel / CPC / Z-Wave probes | open |
| Progress events (`zb.*`) for radio firmware flashing | open, depends on flashing from the gateway |

## Phases

### P1 - Control plane complete (done 2026-11-26, verified on OLIZIG)
- Reset/BSL/rejoin commands (done), LED/button (done).
- Runtime baud change (done): GET /api?action=8&cmd=18&uart=1|2&baud=N, range 1200-2000000, applied via
  uart_set_baudrate on the running bridge; persisted in the hw config only when baud % 9600 == 0
  (the config field is a 9600-multiplier, so TI 500000 stays runtime-only, logged).
- Exclusive flash mode (done): cmd=2 (BSL) enables it - while one client owns the radio, additional TCP
  clients are refused and MQTT publish is paused (mqtt_suspend gate). Auto-leave after 5 min without
  network-to-UART traffic and on zb_reset/zb_router_rejoin. State exposed in root JSON as flashMode.
- Per-board boot sequences (done): boards.json board entry "boot": {reset, bsl, run, rejoin}, each a list
  of [pin, level, ms] steps; parsed in zb_ctl_init (pins validated), fallback to the legacy active-low
  RST/BSL pulses when a board has no sequences. Olizig ships sequences (rst=16, bsl=32); other boards
  fall back until verified.

### P2 – Identification without flashing (local, minimal)
New module `zbprobe.c`: after boot (and on demand from the UI) run short, non-destructive probes on the UART with
a bridge-client lock; each probe has a 300–500 ms timeout and a baud list:

| Probe | Bytes | Result |
|---|---|---|
| Z-Stack ZNP | `SYS_PING`, `SYS_VERSION` | role (coordinator/router), firmware rev, IEEE |
| Ember EZSP/ASH | ASH `RST` frame, `version` | EZSP version, stack, IEEE |
| Spinel/HDLC (OpenThread RCP) | `PROP_VALUE_GET PROTOCOL_VERSION` | RCP + version |
| Silabs CPC | CPC version/system endpoint | multi-PAN RCP |
| Z-Wave Serial API | `GetInitData` / `GetProtocolVersion` | Z-Wave controller + SDK |
| TI ROM BSL | `0x55 0x55` → `0xCC`, `GET_CHIP_ID` | chip family (only when BSL pin is forced) |
| Silabs Gecko bootloader | `\r` → `BL >` menu | bootloader version |

Output: `uartRole` (existing enum, extended), `zbChip`, `zbFwRev`, `zbIeee` in root JSON / SSE, mDNS TXT, HA discovery.
This replaces the "detect" half of CCTools; the "write" half is XZG-MT.

**Done (2026-11-29):**
- UART role per port (`uartRole`, hw key `role`): `0` Raw (old GENERIC, plain bridge, no firmware traffic), `1` Z-Stack
  (old CC_ZB_COORDINATOR), `2` EZSP. Unknown stored values read back as Raw. Set in each UART card of the UARTs page (role +
  TCP port, one Save at the bottom; the role applies without restart) or `GET /api?action=8&cmd=19&uart=1|2&role=N`.
- Control-line sequences belong to the ROLE, not to the board or UART number: one table in `zb_ctl.c`
  (`s_seq[role][reset|bsl|run|rejoin]`), pins from the UART's own `rstPin`/`bslPin`, same code for UART1 and UART2, lines
  active low. Z-Stack: TI ROM BSL timings (unchanged from the old Olizig board entry). EZSP: Gecko bootloader entry as in
  XZG-MT `utils/control.ts` (RST asserted, BTL asserted, RST released, BTL held 600 ms), reset = RST pulse, no rejoin.
  Raw: no sequences (cmd 0/1/2 answer 409), only manual pins. The board `boot` entry in boards.json is gone. Each run logs a
  pad-level trace (`zb_ctl: uartN bsl trace ...`).
- Manual control lines (any role): `GET /api?action=8&cmd=20&uart=1|2&pin=rst|bsl&level=0|1` (runtime only, only the
  configured pins, 409 while a sequence / BSL identify / flash mode owns the lines), `GET /api?param=pinState[&uart=N]`
  (real pad levels, pins are INPUT_OUTPUT); live levels in the SSE root update (`u1rstLvl`, `u1bslLvl`, `u1pinBusy`, ...).
- `radio_info.c`: RAM-only identity cache per UART; boot task (after `uarts_start`, background, retries, gated by
  `uarts_probe_begin`: no bridge client / flash mode / WS pipe; new TCP clients wait in the backlog during a probe).
  `GET /api?action=1&param=radioInfo[&uart=1|2][&refresh=1][&identify=1]`; `zbPing` / `zbVersion` kept (UART1) and update the
  cache. Raw role -> `{ok:false, reason:"raw"}` without UART traffic.
- Z-Stack: `SYS_PING` + `SYS_VERSION`; firmware version = CodeRevision (u32 LE, payload bytes 5..8, e.g. `20260101`),
  `major.minor.maint` / product / transport as secondary info.
- TI chip model via ROM BSL (`zb_bsl_ti.c`, port of XZG-MT ti.ts): zb_ctl BSL sequence of that UART, sync, `GET_CHIP_ID`,
  ICEPICK/TESXT (CC26xx), FCFG (CC26x4) or DIECFG (CC2538) reads, model + primary IEEE, then always the "run"/reset
  sequence and wait for ZNP. Runs once at boot and on the "Identify chip" button (confirm dialog); Ping/Version never use BSL.
  Verified on OLIZIG (CC2652P7) and UZG-01.
- EZSP (`zbprobe_ezsp.c`, port of sl.ts): ASH RST/RSTACK, DATA frames with randomization + CRC-CCITT + byte stuffing,
  `version` (legacy, extended fallback), `getValue(VERSION_INFO)` build, `getEui64`, MFG board name. **Not tested on hardware**
  (no Silabs device); failure paths verified ("not detected" on an empty UART2).
- Pure helpers in `main/utils/radio_parse.h`, host test `tools/test/radio_test.c` (SYS_VERSION, chip-id -> model, ASH vectors
  from UG101).
- Open: Spinel / CPC / Z-Wave / Gecko-bootloader probes, baud list, exposure in root JSON / SSE / mDNS TXT / HA discovery.

### P3 – Flashing without a separate bridge
Browsers cannot open raw TCP and block `ws://` from an `https://` page (mixed content), hence XZG-MT's Go bridge.
Options, in order of preference:
1. **Serve XZG-MT from the gateway** (partly done: `/mt/*` is proxied, `/connect` WS bridge exists; local gzip copy not done) (`/mt/`, gzip in LittleFS; current `dist` is ~1.1 MB raw, needs measuring after gzip
   and with a larger `littlefs` partition) + a **WebSocket endpoint `/ws`** on the ESP (`esp_http_server` WS support) that
   pipes binary frames to the UART bridge. Page and socket are both plain `http://`/`ws://` on the same origin – no mixed
   content. XZG-MT change: a "direct gateway" transport that uses `ws://<gw>/ws` instead of `ws://bridge/connect?host=…`.
2. Keep the Go bridge / HA add-on (works today, zero ESP code), document it as the supported path for `https` hosting.
3. Local-only: minimal native BSL (detect/erase/write for TI) in C, only if (1) proves too heavy for 4 MB flash.
   Not planned unless needed for headless "flash from URL".
Decision after P2, with measured sizes.

### P4 – Beyond Zigbee
- Roles per UART in config: `zigbee_ncp`, `thread_rcp`, `zwave`, `ble_hci`, `generic`, with presets
  (baud, flow control, framing hints) and a proper mDNS service per role.
- **Two radios on one board** (uart2 / port 6639) – already structurally supported, needs board entries and UI.
- OpenThread RCP: document `socat`/ot-br-posix over the TCP port; add Spinel probe (P2). Optionally RFC 2217 (telnet COM-port
  control) on the TCP port so standard tools can set baud/DTR/RTS in-band – this also lets esptool/zigpy-flasher work through the gateway.
- Matter/BLE radios: same bridge, role + probe only.

### P5 – Firmware maintenance
- Update check for the radio firmware (manifest like the XZG/XZG-MT cloud list) based on P2 identification;
  the UI shows "update available" and opens XZG-MT with the device pre-selected (deep link with host/port/chip).
- Optional unattended update: ESP downloads image and runs the **same** flash protocol only for TI (P3.3). Decide later.

## Hardware used for acceptance

| Device | Radio | Used for |
|---|---|---|
| OLIZIG (<olizig-ip>, `/dev/cu.usbserial-146410`) | CC2652P7 (Z-Stack) | ZNP probe, BSL via bridge, XZG-MT detect over TCP |
| Sonoff ZBDongle-E (`/dev/tty.usbserial-146430`) | EFR32MG21 (Ember) | serial-side reference for Silabs probes / baud |
| uzg, zigstar (other test gateways) | CC2652P7 / P2 | board variants, no-auto-reset case |

Per phase: probe result matches the known firmware; reset/BSL round-trip returns to application; XZG-MT detects the chip
through the gateway; a small image is written and verified on a spare device only.

## Risks

- Boards whose USB bridge does not wire DTR/RTS to the radio (UZG-01) – LAN-only flashing needs the control plane (P1).
- Probes can disturb a running stack: only when no client is connected, never in the middle of a session.
- 4 MB flash (re-planned 2026-11-29): app slots 1.5625 MB each (0x190000; ~12% free since the 2026-12 ble/log growth, `-Os`, see SIZE_ANALYSIS.md), `littlefs` 704 KB (web UI ~330 KB), coredump 128 KB (in use: core dump to flash, `partmgr.c`). Changing the table needs one USB flash (OTA cannot move partitions); NVS settings survive a flash without erase. Hosting XZG-MT locally would still need a re-plan (app is ~1.33 MB of 1.5625 MB now).
- Browser mixed-content rules decide whether option P3.1 is viable; verify with Chrome/Safari early.
