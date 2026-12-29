# WireGuard VPN

XZG has a **client-only** [WireGuard](https://www.wireguard.com/) tunnel to exactly **one** server, IPv4 only (see [Limits](#limits)). It starts automatically at boot.

!!! warning "Saving restarts the device"
    Settings apply only after a reboot; saving the **VPN** page restarts the device.

![VPN page, WireGuard Interface Settings card with the live stats card](assets/images/wiki/vpn-page.png)

## Prerequisites

- A reachable WireGuard **server** (see [Server setup](#server-setup)).
- **Valid time** (NTP, see [Time](time.md)) *and* an IP on the default interface; the tunnel checks every 2 s, so it may come up a while after boot.
- **Endpoint**: IPv4 address or hostname. A hostname is resolved once at tunnel start (IPv4, retried every 10 s). If its IP changes later (dynamic DNS), reboot.

## Server setup

Install a server following the official [install](https://www.wireguard.com/install/) and [quickstart](https://www.wireguard.com/quickstart/) guides. Below, **peer** = the gateway, **server** = the WireGuard server.

### Keys

#### Private/Public key-pair

The device does not generate keys. Generate a pair off-device and paste it into the form:

```
$ mkdir wg-keys
$ cd wg-keys
$ umask 077
$ wg genkey | tee privatekey | wg pubkey > publickey
```

Each peer and server needs its own pair. Keep the private key secret; share only the public key. Keys are 44 base64 characters.

#### Pre-shared key

Optional extra symmetric key: `wg genpsk > psk`.

It must be valid base64 of 32 bytes (44 characters). A malformed value is **silently ignored** and the tunnel runs without a PSK — the server must then have none either.

#### Config generator

[wireguardconfig.com](https://www.wireguardconfig.com/) generates configs and keys; note the _Random seed_ to reproduce them.

## Device settings

**VPN** page → **WireGuard Interface Settings**. Fields are editable only with **Enable** on.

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
| Allowed IPs | Base address of the allowed range (see below) | 0.0.0.0 |
| Allowed Subnet | Mask applied to *Allowed IPs* | 255.255.255.0 |
| Keepalive, s | Persistent keepalive interval in seconds, 0–3600; 0 disables it | 25 |

### Allowed IPs and Allowed Subnet

One IPv4 base address plus mask = one range (e.g. `10.99.99.96` + `255.255.255.252`). Lists are not supported; for several ranges use `0.0.0.0` / `0.0.0.0` and filter on the server.

### Make default

- **On:** the tunnel is the default route. With Allowed IPs `0.0.0.0` / `0.0.0.0` this is a full tunnel.
- **Off:** only destinations inside the Allowed IPs range go through the tunnel.

### Import .conf

**Import .conf** fills the form from a WireGuard client `.conf` file. Press **Save** afterwards (reboots).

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

![VPN page, WireGuard live stats card with Initialized, Status, Local IP address, Endpoint address](assets/images/wiki/vpn-status.png)

With the VPN enabled, the **WireGuard** card (refreshed every 2 s) shows:

- **Initialized** — *OK* = tunnel interface up
- **Status** — *Connected* = valid handshake with the server
- **Local IP address**, **Endpoint address**

The dashboard VPN card and the top-bar VPN icon show the same state.

## Example

!!! warning "Demo data"

    Generate your own keys and use your own IP ranges.

| | Server | Peer |
|-:|:-:|:-:|
| Public IP | 1.2.3.4 | \*.\*.\*.\* |
| WireGuard IP | 10.100.0.1 | 10.100.0.2 |
| Private key | Server+PrivateKey= | Peer+PrivateKey= |
| Public key | Server+PublicKey= | Peer+PublicKey= |
| Port | 51820 | 51820 |

### Server config

_/etc/wireguard/wg0.conf_:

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

- **One peer, one Allowed IP + mask**.
- **IPv4 only** — local IP, allowed range and endpoint resolution.
- **No on-device key generation**.
- **Every change needs a reboot**; the endpoint hostname is resolved only at tunnel start.
- **MTU 1420**, fixed.

The VPN settings, including the private key and PSK, are in the settings backup and readable through the API (behind the web login, see [Security & access](security.md)).

## Troubleshooting

| Symptom | Cause / fix |
|---|---|
| *Initialized: Error*, *Disconnected* | Private key, server public key or endpoint is empty — the tunnel never starts. |
| Tunnel does not start after boot | No valid time or no IP yet. Check NTP ([Time](time.md)). |
| Log `cannot resolve` repeats | Endpoint hostname has no IPv4 address. After a dynamic-DNS change, reboot. |
| Tunnel drops behind NAT | Keepalive, s ≈ 25 (0 disables it). |
| Not all traffic goes through the tunnel | Turn on Make default and set Allowed IPs `0.0.0.0` + Allowed Subnet `0.0.0.0`. |
| PSK set but not in use | Must be exactly 44 base64 characters; otherwise ignored. |
