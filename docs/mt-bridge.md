# XZG-MT bridge

The [XZG-MT](https://mt.xyzroe.cc) tool can treat the gateway as a bridge with local serial ports (preset **Local Serial via Bridge**) to flash and reset the Zigbee chip. The bridge API is switched on and off on the **General** page (*XZG-MT bridge API (port 8765)*, default **on**); saving a change restarts the device. Everything is plain HTTP, no TLS.

## Who connects

- The **XZG-MT tool** in your browser, to the bridge on **HTTP port 8765**.
- Your browser to the normal web port, for the **MT** page and the `/mt/*` proxy.

## Bridge API (port 8765)

CORS is enabled and the IP allow/deny lists apply ("WebSocket / XZG-MT endpoints"). Max 4 sockets.

| Endpoint | Purpose |
|---|---|
| `GET /mdns` | Device list: `/dev/uart1` (port 6638) and `/dev/uart2` (port 6639) |
| `/connect` | WebSocket to UART byte pipe |
| `GET /sc?port=6638\|6639[&dtr=0\|1][&rts=0\|1][&baud=N]` | DTR = BSL line, RTS = RESET line (1 = asserted); `baud` sets UART speed; 400 if no parameter |
| `GET /gl[?port=6639]` | Control pins for MT templates (`zb:boot`, `zb:reset`) |
| `GET /gpio?path=rst\|bsl&set=0\|1[&port=6639]` | Set a control pin |

## MT page and proxy (main web port)

The **MT** tab (next to *UARTs*) is an iframe of `/mt/index.html`. `GET /mt/*` streams the files from `http://mt.xyzroe.cc/` (15 s timeout, nothing stored on the device; `502` if the upstream fails). The gateway therefore needs internet access to open the MT UI, while your browser only needs to reach the gateway.

![MT page showing the XZG-MT tool inside the iframe](assets/images/wiki/mt-page.png){ data-title="MT page showing the XZG-MT tool inside the iframe" }
