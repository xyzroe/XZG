# WireGuard VPN

The XZG firmware includes a **client-only** [WireGuard](https://www.wireguard.com/) tunnel. It connects to exactly **one** WireGuard server and carries IPv4 traffic only — multiple peers are not supported (see [Limits](#limits)).

The tunnel starts automatically at boot and runs alongside the Zigbee gateway.

!!! warning "Saving restarts the device"
    VPN settings are applied only after a reboot. Saving the **VPN** page restarts the device automatically, so expect a short downtime after every change.

![VPN page, WireGuard Interface Settings card with the live stats card](assets/images/wiki/vpn-page.png){ data-title="VPN page, WireGuard Interface Settings card with the live stats card" }

## Prerequisites

- A running WireGuard **server** that the device can reach (see [Server setup](#server-setup)).
- **Time sync**: the tunnel starts only after the device has a valid time from SNTP (NTP servers from the **Network** page) *and* an IP address on its default network interface. The start task polls every 2 s, so the tunnel may come up a while after boot.
- **Endpoint address**: an IPv4 address or a hostname. Hostnames are resolved once at tunnel start (IPv4 only, retried every 10 s until it resolves). If the server address changes later (dynamic DNS), a reboot is needed to resolve it again.

## Server setup

To use the VPN feature you need a running [WireGuard](https://www.wireguard.com/) server to connect to.

The installation instructions are best covered on the official WireGuard website: [https://www.wireguard.com/install/](https://www.wireguard.com/install/).

Next steps are covered in their quickstart guide: [https://www.wireguard.com/quickstart/](https://www.wireguard.com/quickstart/).

!!! note "Terminology"

    While WireGuard uses _peers_ in their terminology, we will refer to the XZG device as ___peer___ and to the WireGuard server as ___server___.

### Keys

#### Private/Public key-pair

Peer authentication is achieved using a private/public key-pair.
To generate the keys you can use the built-in wg command:

```
$ mkdir wg-keys
$ cd wg-keys
$ umask 077
$ wg genkey | tee privatekey | wg pubkey > publickey
```

This will create two files with private and public key respectively. You can use those later in the configuration process.

Each peer (and server) should have a unique key-pair. Private keys should only ever be known to the owner of the key-pair, whereas the public key can be shared with other peers or servers.

The device does not generate keys itself, so generate them off-device and paste them into the form. Real WireGuard keys are 44 base64 characters; the fields accept up to 48.

#### Pre-shared key

Optionally, you can add another layer of cryptographic protection to your VPN with the PreSharedKey. It adds a layer of symmetric-key cryptography to the traffic between specific peers.

You can generate the key using the wg command:

`$ wg genpsk > psk`

The device only uses a Pre-shared key that is valid base64 decoding to 32 bytes (44 characters). A malformed value is silently ignored — the tunnel then runs without a PSK, so leave it empty on the server side too.

#### Config generator

There is also a handy config generator website: [https://www.wireguardconfig.com/](https://www.wireguardconfig.com/).
Make sure to note the _Random seed_ so you can replicate the configuration and keys if needed.

## Device settings

All settings live on the **VPN** page of the Web UI, in the **WireGuard Interface Settings** card. The form is split into an **Interface** section and a **Peer (server)** section; every field except **Enable** is disabled until **Enable** is on.

| Setting | Description | Default |
|---|---|---|
| Enable | Turn the VPN client on | off |
| IP address of the local interface | Local peer IP of the WireGuard interface; it should match the `AllowedIPs` entry for this peer in the server config | 0.0.0.0 |
| Local Subnet | Subnet for the local peer IP | 255.255.255.0 |
| Local port | UDP port of the local interface, 0–65535; empty or 0 = 51820 | empty (51820 used) |
| Private key of the local interface | Private key of the local peer (see [Private/Public key-pair](#privatepublic-key-pair)) | empty |
| Make default | Use the tunnel as the default route (see [Make default](#make-default)) | off |
| Address of the endpoint peer | Server address, IPv4 or hostname | empty |
| Port of the endpoint peer | UDP port of the server, 1–65535; required in the form (placeholder 51820) | empty (stored 0, runtime falls back to 51820) |
| Public key of the endpoint peer | Public key of the server (see [Private/Public key-pair](#privatepublic-key-pair)) | empty |
| Pre-shared key | Optional PSK (see [Pre-shared key](#pre-shared-key)) | empty |
| Allowed IPs | Base address of the allowed range — a single IPv4 address, not a list | 0.0.0.0 |
| Allowed Subnet | Mask applied to *Allowed IPs* | 255.255.255.0 |
| Keepalive, s | Persistent keepalive interval in seconds, 0–3600; 0 disables it | 25 |

### Allowed IPs and Allowed Subnet

A single IPv4 address (the base of the allowed range) plus a mask. Only one address is accepted, not a list.

Together they define one address range (for example `10.99.99.96` + `255.255.255.252`). Several unrelated addresses or subnets cannot be set; use `0.0.0.0` / `0.0.0.0` to allow everything and filter on the WireGuard server instead.

### Make default

With **Make default** on, the tunnel becomes the default route: all traffic without a more specific route goes through the tunnel. Combine it with Allowed IPs `0.0.0.0` and Allowed Subnet `0.0.0.0` for a full tunnel.

With it off, only destinations inside the Allowed IP + mask range are encrypted and sent to the server (cryptokey routing).

### Import .conf

The **Import .conf** button reads a standard WireGuard client `.conf` file in the browser and fills the form with it. **Save** is still required afterwards — the device reboots then.

- `Address` → the first entry becomes the local IP and subnet (the prefix becomes the mask; a missing prefix is treated as /24)
- `AllowedIPs` → only the first IPv4 entry containing a `/` is used (default `0.0.0.0/0`); further entries are ignored — the firmware supports a single range
- `ListenPort` → Local port
- `PrivateKey` → Private key of the local interface
- `PublicKey` → Public key of the endpoint peer
- `PresharedKey` → Pre-shared key
- `Endpoint` → address and port of the endpoint peer (IPv6 brackets are stripped, but only IPv4 addresses can be used)
- `PersistentKeepalive` → Keepalive, s (absent = 0)

**Enable** is checked automatically, and **Make default** is checked when AllowedIPs is `0.0.0.0/0`.

## Status display

![VPN page, WireGuard live stats card with Initialized, Status, Local IP address, Endpoint address](assets/images/wiki/vpn-status.png){ data-title="VPN page, WireGuard live stats card with Initialized, Status, Local IP address, Endpoint address" }

When the VPN is enabled, the **VPN** page shows a **WireGuard** live-stats card (refreshed every 2 s):

- **Initialized** — *OK* when the tunnel interface is up, *Error* otherwise
- **Status** — *Connected* when a session (handshake) with the server is valid, *Disconnected* otherwise
- **Local IP address** — the tunnel IP
- **Endpoint address** — the server address as configured

The dashboard shows a VPN tile when the VPN is enabled (ok when connected, warning otherwise, with the local and endpoint address), and the header/sidebar shows a VPN icon (ok when the tunnel is up and connected, warning otherwise).

If the VPN is enabled but the private key, server public key or endpoint address is empty, the tunnel never starts and the card shows *Error* / *Disconnected*.

## Example

!!! warning "Demo data"

    Please generate new keys and use appropriate IP ranges for use in real life scenarios! (see [Private/Public key-pair](#privatepublic-key-pair))

| | Server | Peer |
|-:|:-:|:-:|
| Public IP | 1.2.3.4 | \*.\*.\*.\* |
| WireGuard IP | 10.100.0.1 | 10.100.0.2 |
| Private key | Server+PrivateKey= | Peer+PrivateKey= |
| Public key | Server+PublicKey= | Peer+PublicKey= |
| Port | 51820 | 51820 |

### Server config

An example entry of the _/etc/wireguard/wg0.conf_:

```
[Interface]
Address    = 10.100.0.1/24
ListenPort = 51820
PrivateKey = Server+PrivateKey=

[Peer]
PublicKey           = Peer+PublicKey=
# PresharedKey      = Peer+PresharedKey=   # only if set on the device
AllowedIPs          = 10.100.0.2/32
```

### Peer config

| | |
|-:|:-|
| _Enable_: | __on__ |
| _IP address of the local interface_: | __10.100.0.2__ |
| _Local Subnet_: | __255.255.255.0__ |
| _Local port_: | __(empty — 51820)__ |
| _Private key of the local interface_: | __Peer+PrivateKey=__ |
| _Make default_: | __on__ |
| _Address of the endpoint peer_: | __1.2.3.4__ |
| _Port of the endpoint peer_: | __51820__ |
| _Public key of the endpoint peer_: | __Server+PublicKey=__ |
| _Pre-shared key_: | __(empty)__ |
| _Allowed IPs_: | __0.0.0.0__ |
| _Allowed Subnet_: | __0.0.0.0__ |
| _Keepalive, s_: | __25__ |

This routes all device traffic through the server. To reach only the tunnel network instead, use _Allowed IPs_ __10.100.0.0__, _Allowed Subnet_ __255.255.255.0__ and _Make default_ __off__.

## Limits

- **One peer, one Allowed IP + mask** — no lists, no multiple peers, although the underlying library supports 16 peers.
- **IPv4 only** — local IP, allowed range and endpoint resolution.
- **No on-device key generation** — generate keys off-device (see [Keys](#keys)).
- **No runtime apply** — every change needs a reboot (saving the page triggers it).
- **No runtime DNS re-resolve** — the endpoint hostname is resolved once at tunnel start.
- **MTU 1420** — fixed, not configurable.
- **Malformed PSK silently ignored** — the tunnel runs without it.
- **Local Gateway** — not available in this firmware: the field is not in the Web UI and the stored value stays `0.0.0.0`.

The VPN configuration is stored in NVS, is included in backup/restore, and the private key and PSK are returned by the config HTTP API behind the Web UI login.

## Troubleshooting

| Symptom | Cause / fix |
|---|---|
| Card shows *Initialized: Error*, *Disconnected* | Private key, server public key or endpoint address is empty — the tunnel never starts. Fill them in and save. |
| Tunnel does not start after boot | The device needs a valid SNTP time and an IP on its default interface first; it retries every 2 s. Check the NTP servers on the Network page. |
| Log `cannot resolve` repeats | The endpoint hostname does not resolve to IPv4; the device retries every 10 s. If the server uses dynamic DNS and its IP changed, reboot the device. |
| New settings seem ignored | Every VPN change is applied only after a reboot; saving the VPN page does it automatically. |
| Tunnel drops behind NAT | Set Keepalive, s to about 25 so the NAT mapping stays open (0 disables keepalive). |
| Not all traffic goes through the tunnel | Turn on Make default and set Allowed IPs `0.0.0.0` + Allowed Subnet `0.0.0.0`. |
| PSK set but not in use | The PSK must be exactly 44 base64 characters; anything else is silently ignored and the tunnel runs without it. |
