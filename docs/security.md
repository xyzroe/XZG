# Security & access

How to protect the web interface and the network services of the gateway: the web login, IP access lists, and what to keep in mind about backups and plain HTTP.

## Web login

By default the web interface is **open** (login disabled, user `admin`, no password). With login enabled, opening any page redirects to the sign-in form:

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

Limits and rules:

- A password must be set before login can be enabled ("Set a password before enabling the login"); length outside 4–32 is rejected.
- The password is stored salted and hashed (SHA-256) and is never sent back to the browser.
- **Saving signs all sessions out.**

### How it works

- Browser: sign-in page with username and password ("Sign in"). On success a session cookie is set (`HttpOnly`, `SameSite=Strict`, valid until the browser session ends).
- Scripts: HTTP Basic authentication works as well, e.g. `curl -u user:pass http://<ip>/api?...`.
- Up to **4 sessions** at a time, kept in RAM only – they are lost on reboot. A fifth login replaces the oldest session.
- A wrong password is answered after a 1 s delay and shows "Wrong credentials".
- Without a valid login, API requests return `401 Unauthorized`; the page shell itself loads and redirects to `/login`.
- `/logout` ends the session.

!!! note
    The page files are public; only the API and device functions require login.

## IP access lists

A simple firewall in **General** → card **IP access lists**. Rules are IPv4 or IPv6 addresses or CIDR ranges.

![General page, Web login and IP access lists cards](assets/images/wiki/general-security.png)

| Setting | Description | Default |
|---------|-------------|---------|
| Enable access lists | Master switch | Off |
| Whitelist | Only these addresses may connect; empty = everybody | empty |
| Blacklist | Always blocked | empty |
| Applies to services | Which services the lists affect | Web only |

Rule syntax: IPv4 `a.b.c.d` or `a.b.c.d/0-32`, or IPv6 (`2001:db8::/32`, `fe80::/10`, `fd00::/8`, single addresses), separated by space, comma, semicolon or new line; max 16 entries per list (about 255 characters). Example: `192.168.1.0/24, 10.0.0.5`.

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
- IPv6: native IPv6 clients go through the same allow and deny lists as IPv4 ones. A whitelist that has only IPv4 entries therefore blocks every IPv6 client — add `fe80::/10` and your prefix if you want them in.
- **Only local IPv6 clients** (the `ip6Lan` setting on the [Network](network.md#ipv6) page, on by default) applies to every service even when the lists are off: a client with a global IPv6 address is accepted only when it shares an on-link prefix with one of the device's own addresses (/64, or the static prefix). Link-local, ULA (`fc00::/7`) and IPv4 clients are not affected — so a device that gets a public IPv6 address from its router does not silently become reachable from the Internet. Turn it off only when you really reach the gateway from other networks (VPN, routed site), and set a login.

**Lockout protection:** saving is refused ("These lists would block your own address for the web interface") if the new rules would block the browser you are saving from. Saving also signs out all sessions. If you still lock yourself out from another address, you need physical or other-network access to the device.

## Other things to know

- **Plain HTTP.** The web interface runs without TLS. Use the IP access lists and login on untrusted networks, or keep the device on a trusted LAN.
- **MQTT without TLS.** The MQTT connection is always plain `mqtt://` ([MQTT](mqtt.md)).
- **Backups contain secrets.** A settings backup is not encrypted and holds Wi-Fi, MQTT and VPN credentials ([Tools](tools.md#settings-backup-and-restore)).
- **The Zigbee serial bridge is open by default.** Up to 5 TCP clients per port can talk to the radio; restrict them with the *TCP serial bridge ports* service of the access lists.
- **Lost password?** The web login is not part of a settings backup. On boards with a button, hold it for 2 s at power-up (factory reset); otherwise erase and re-flash over USB ([Update & recovery](update.md#usb-recovery)).
