# Security & access

## Web login

By default the web interface is **open** (no login). With login enabled, every page redirects to the sign-in form:

![Sign-in page](assets/images/wiki/login-page.png)

### Enable login

1. Open **General** → card **Web login**.
2. Enable **Require login for the web interface**.
3. Enter **Username** (max 32 characters) and **New password** (4–32 characters; empty = keep the current one).
4. Save.

| Setting | Description | Default |
|---------|-------------|---------|
| Require login for the web interface | Turns authentication on | Off |
| Username | Login name, max 32 characters | `admin` |
| New password | 4–32 characters, empty keeps the stored one | none |

- Login cannot be enabled without a password.
- The password is stored salted and hashed and never sent back to the browser.
- **Saving signs all sessions out.**

### How it works

- Browser: a session cookie, valid until the browser is closed.
- Scripts: HTTP Basic auth, e.g. `curl -u user:pass http://<ip>/api?...`.
- Up to **4 sessions**, in RAM only (lost on reboot); a fifth login replaces the oldest.
- A wrong password is answered after 1 s ("Wrong credentials").
- Without login the API returns `401 Unauthorized`. Static page files stay public.
- `/logout` ends the session.

## IP access lists

**General** → card **IP access lists**.

![General page, Web login and IP access lists cards](assets/images/wiki/general-security.png)

| Setting | Description | Default |
|---------|-------------|---------|
| Enable access lists | Master switch | Off |
| Whitelist | Only these addresses may connect; empty = everybody | empty |
| Blacklist | Always blocked | empty |
| Applies to services | Which services the lists affect | Web only |

Rules: IPv4 or IPv6 addresses or CIDR ranges (`192.168.1.0/24`, `fe80::/10`), separated by space, comma, semicolon or new line; max 16 entries per list (about 255 characters).

**Evaluation**

- **Deny wins:** an address in the blacklist is blocked even if it is also in the whitelist.
- A non-empty whitelist blocks every other address.
- Rules apply only to the ticked services:

| Service | Covers |
|---------|--------|
| Web interface, API, OTA | web UI, API, OTA, file manager, logs |
| TCP serial bridge ports | UART socket bridge connections |
| Bluetooth proxy API (ESPHome) | BT proxy API socket |

- Blocked web requests get `403 Forbidden`; blocked TCP connections are dropped and logged.
- A whitelist with only IPv4 entries blocks every IPv6 client — add `fe80::/10` and your prefix if needed.
- **Only local IPv6 clients** ([Network](network.md#ipv6), on by default) applies to every service even with the lists off: a global IPv6 client is accepted only if it shares an on-link prefix with the device. Link-local, ULA and IPv4 clients are not affected. This keeps a device with a public IPv6 address off the Internet; turn it off only if you reach it from other networks (VPN, routed site), and set a login.

**Lockout protection:** saving is refused if the rules would block your own browser. Saving signs out all sessions. If you lock yourself out anyway, you need physical access or an allowed address.

## Other things to know

- **Plain HTTP.** The web interface runs without TLS. Use the IP access lists and login on untrusted networks, or keep the device on a trusted LAN.
- **MQTT without TLS.** The MQTT connection is always plain `mqtt://` ([MQTT](mqtt.md)).
- **Backups contain secrets.** A settings backup is not encrypted and holds Wi-Fi, MQTT and VPN credentials ([Tools](tools.md#settings-backup-and-restore)).
- **The Zigbee serial bridge is open by default.** Up to 5 TCP clients per port can talk to the radio; restrict them with the *TCP serial bridge ports* service of the access lists.
- **Lost password?** The web login is not part of a settings backup. On boards with a button, hold it for 2 s at power-up (factory reset); otherwise erase and re-flash over USB ([Update & recovery](update.md#usb-recovery)).
