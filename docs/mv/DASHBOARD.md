# Main page dashboard (v3)

The main page (`/`) is a minimal dashboard rendered inside the usual header + side menu: the gateway in the centre, one thin routed line
(90° corners, small radii, leaves the screen) per **enabled** connection and a clickable card per line.

- Lines: LAN, VPN, MQTT, BLE, UART1, UART2. Shown only when enabled in the config (LAN `ethEnbl`, VPN `wgEn`, MQTT broker set, BLE `bleOn`,
  UART when the root JSON reports `u{n}cln`). Solid = fine, moving dots = active, dashed = enabled but broken (no link, disconnected, no answer).
- Antennas: one per UART (colour of its line) plus one shared radio antenna that is always drawn. Its arcs are Wi-Fi client, access point and BLE.
  The Wi-Fi client and access-point cards sit above the antenna (no cable, they are radio interfaces).
- Cards open in place (any number at once) and never cover each other; a narrow screen uses a compact vertical layout; light/dark theme follows the UI.
- Texts reuse existing i18n keys (no new strings). Code: `websrc/js/dash.js` (hooks: `dashInit`/`dashStop`/`dashFeed` called from `functions.js`),
  styles at the end of `websrc/css/custom.css` (`.dz*`), markup `websrc/html/root.html`.
- Local Zigbee coordinator (firmware with CONFIG_XZG_ZIGBEE, root JSON page 0, same pattern as `wgEn`/`bleOn`): `zbOn` 0|1 (always
  present in such firmware; the rest only when 1): `zbState` up|starting|down|error, `zbLine` uart1|uart2|tcp (which line the radio sits on;
  for uart1/2 the UART's own line carries no bridge, `u{n}cln` is absent), `zbHost` host:port (tcp only), `zbAdapter` zstack|ezsp,
  `zbCh`, `zbPan` (hex), `zbDev` (devices), `zbJoin` (permit-join seconds left), `zbRx`/`zbTx` (link bytes). Full data: /api/zigbee/status.
  UI: header status icon `sb-zb` (SB_ITEMS in functions.js; up=ok, starting=busy, down=warn, error=err, click -> /zigbee); menu entry second
  (loader.html, `navZigbee`); dashboard card (`zbCard` in dash.js, colour `--c-zb`): on `uart1/2` it takes that UART's line and antenna
  ("Zigbee · UART n", like the USB mode replaces the bridge), on `tcp` it gets its own left line "Zigbee · TCP" with the remote address.
  Texts reuse `p.zb.*`/`l.zb` (no new i18n keys). Mocks: `/?dev=mock-zigbee-uart1|uart2|tcp|err` (`extends` fixtures in mock-fixtures.json;
  mock SSE root_update now carries the whole fixture root like the device, so the header icons are fed).

## Dev server
`node tools/web/devserver.mjs <default-device-ip> 3000`, then pick the data source in the page (bottom-left) or via the URL (sticky cookie):
`/?dev=89` (alias for <olizig-ip>, also 86/87/88), `/?dev=<ip>`, `/?dev=mock-full|mock-minimal|mock-degraded|mock-s3` (virtual data from
`tools/web/mock-fixtures.json`, including a simulated SSE tick).
