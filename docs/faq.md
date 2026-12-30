# FAQ

Setup steps: [Quick start](./quick-start.md). Zigbee tricks: [Lifehacks](./lifehacks.md).

??? question "Is the XZG compatible with Home Assistant without additional setup?"
    Yes. Connect the device to your LAN (or USB) and point your Zigbee software at the serial bridge:

    - **Zigbee2MQTT**: serial port `tcp://<device-ip>:6638`, adapter `zstack` (TI Z-Stack radios) or `ember` (Silabs EZSP radios);
    - **ZHA**: serial port `socket://<device-ip>:6638`, radio type `ZNP` (TI) or `EZSP` (Silabs).

    A second UART uses 6639. Over MQTT the device publishes Home Assistant (and HOMEd) discovery entities automatically. Details: [UARTs & serial bridge](./serial-zigbee.md) and [MQTT & Home Assistant](./mqtt.md).

??? question "Do I need Zigbee2MQTT or ZHA at all?"
    No. XZG can run the Zigbee network itself: pair and control devices on the **Zigbee** page; they are published over MQTT with Home Assistant / HOMEd discovery. Without PSRAM about 24 devices fit, more with PSRAM ([Zigbee coordinator](./zigbee.md), [Builds](./builds.md#how-many-devices-fit)). For large networks or devices the built-in library does not know, use Zigbee2MQTT or ZHA.

??? question "Is it possible to run more than one coordinator with a single Home Assistant instance?"
    Yes: one Zigbee2MQTT instance per coordinator. Users report 6-8 coordinators on one Home Assistant. Remote coordinators can be reached through the built-in [WireGuard VPN](./VPN.md).

??? question "Zigbee2MQTT or ZHA cannot connect to the coordinator. What should I check?"
    - **Bridge port**: UART1 listens on TCP `6638` by default, UART2 on `6639` (see the *UARTs* page).
    - **USB mode or local coordinator**: while a UART is bridged to USB, or runs the local Zigbee coordinator, its TCP port is closed. Set the UART's *Port* back to `Network` on the *UARTs* page, or turn the local coordinator off on the *Zigbee* page.
    - **IP access lists**: if the *TCP serial bridge ports* service is covered by your rules, the client IP must be allowed ([Security & access](./security.md#ip-access-lists)).
    - **Radio role**: `Z-Stack (TI)` for CC2652/CC2538-class radios, `EZSP (Silabs)` for EFR32. With `Raw (bridge only)` the bridge passes bytes, but the restart/flash buttons do not work.
    - **Busy radio**: while a flasher is connected in flash mode, or while a radio probe is running, additional clients are refused - wait and retry.

    Zigbee-level errors such as *Network Commissioning Timeout* are handled in [Lifehacks](./lifehacks.md).

??? question "How do I find my device on the network?"
    Open `http://<device-id>.local` (default `XZG-XXXX`, from the MAC; change it on *General*) or find the DHCP lease in your router. Without any network it opens a fallback AP after about 60 s (see below). Details: [Network](./network.md).

??? question "Does the device work on an IPv6-only network, and how do I reach it over IPv6?"
    Yes, IPv6-only works (nothing waits for an IPv4 lease). Web UI, API and serial bridge ports are dual-stack: open `http://[address]/`, or link-local `http://[fe80::...%en0]/` (some browsers reject the zone - use curl or the ULA/global address). WireGuard and the AP captive-portal DNS are IPv4 only. Details: [Network](./network.md#ipv6).

??? question "The device does not reconnect after a power loss, or an access point named after the device appeared. Why?"
    Ethernet and Wi-Fi reconnect by themselves. If **neither** is up for about **60 s** (at boot or later), the fallback AP starts (SSID = Device ID, open unless you set an 8+ character password, `192.168.4.1`, captive portal); it switches off again once the network is back and no client uses it.

    So this AP means the uplink is down: check cable, PoE or Wi-Fi credentials, then reboot. The AP can also be configured *always on* or *bridged to Ethernet*: [Network](./network.md).

??? question "What is USB mode and how do I switch to it?"
    One radio UART is routed to the USB port, so the device acts as a USB stick (ZHA/Zigbee2MQTT over USB, desktop flash tools). To switch:

    - *UARTs* page: set the UART's `Port` select to `USB` and save - the device restarts;
    - hardware button (boards that have one): hold for **3-5 s** - the Mode LED starts flashing at 3 s (1 Hz) - then release; the device restarts.

    Its TCP port is then closed and serial console output is suppressed; collect logs over the network ([Logs & debugging](./logs.md)). Only one UART can be USB at a time, and not every board has the required USB-bridge hardware ([Supported hardware](./hardware.md#button)).

??? question "The web interface is in English after the update. Where did my language go?"
    Since 20261230 the language is a device setting, not a browser one, and the old browser choice is not carried over. Choose it again in *Settings -> General*. The gateway downloads the language file itself, so it needs internet (also to switch back to English). Details: [Web interface](web-interface.md), [General](general.md).

??? question "GitHub is blocked or slow in my country. Can updates still work?"
    Yes. Use a **GitHub mirror** (*General -> Updates -> GitHub mirror*): firmware updates, device library, radio firmware and languages then download through it. Setup: [General](general.md), [Update & recovery](update.md).

??? question "Can the gateway run rules without Home Assistant?"
    Yes, with [Automations](automations.md): when / if / do rules run on the gateway itself. Zigbee blocks work only while the gateway is the Zigbee coordinator, not in serial bridge mode.

??? question "Why is my MQTT password rejected?"
    Up to **128 characters** each since 20261225 (older versions cut the password at 49 and username at 29 characters - update). TLS is not supported; the device uses plain `mqtt://`. All settings: [MQTT & Home Assistant](./mqtt.md).

??? question "Why does WireGuard accept only one Allowed IP?"
    The client supports **one peer** and **one Allowed IP + mask**, IPv4 only; a `.conf` import takes only the first IPv4 entry. For a full tunnel use Allowed IPs `0.0.0.0` with subnet `0.0.0.0` and `Make default` enabled; to cover several ranges, use one supernet that includes them all. Setup guide: [VPN](./VPN.md).

??? question "Can I update the firmware remotely, without physical access to the device?"
    Yes. **ESP32 firmware**: *Tools -> Firmware update -> Check / Install*, the Home Assistant update entity or the MQTT `update` command; optional scheduled check ([Update & recovery](./update.md)). **Radio firmware**: *UARTs* page, **Radio firmware** card (Repository, URL or file) - remote only on boards with wired BSL lines ([UARTs & serial bridge](./serial-zigbee.md#radio-firmware)).

    ![Tools page, Firmware update card with Installed version, Latest version, Check, Install and Releases and versions buttons](assets/images/wiki/tools-firmware-update-card.png)

??? question "The update check says 'Up to date' or the install is refused. What is wrong?"
    - The device must reach `github.com` over HTTPS.
    - Only a release built **after** the running firmware is newer; pick another tag in *Releases and versions...*.
    - Refusal reasons (another update, flash mode, no loader, low memory): see [Update & recovery](./update.md#how-an-update-works).
    - *no firmware for this device*: the release has no files for your variant.

    Fallback: *Upload via loader* with a local file ([Update & recovery](./update.md#update-from-a-local-file)).

??? question "How do I factory reset the device - or recover a lost web password?"
    Two ways to erase all settings:

    - Web UI: *Tools -> System -> Factory reset* and confirm `I'm sure`.
    - Hardware button (boards that have one): hold the button **while powering the device on** and keep it held for 2 seconds.

    Both erase **all settings** (Wi-Fi, MQTT, VPN, web login, hardware config - the board is re-detected) and restart; web files stay. The web login is not in a backup, so a lost password needs the button reset, or a USB erase and re-flash on boards without a button. See [Tools](./tools.md) and [Security & access](./security.md#web-login).

    ![Tools page, System card with Restart, Factory reset and Select device config buttons](assets/images/wiki/tools-system-card.png)

??? question "How do I capture logs for a bug report?"
    **Logs** page: set *Level* to *Debug*/*Verbose* (applies at once), enable the `SSE (browser stream)` sink, save, press `Start` in the *Live log viewer* (login required, max 2 viewers, new lines only).

    Longer captures: UDP (default broadcast, port 6789 - `nc -ul 6789`), TCP (`nc -l 8080`), HTTP POST or MQTT `<base topic>/log`. After a crash download `coredump.bin` from *Debug* and attach it via `Report issue`. Details: [Logs & debugging](./logs.md).

??? question "Why does Bluetooth run out of memory or switch itself off?"
    Bluetooth needs about 35-45 KB of heap and starts only with **40 KB** free. It stops itself (until the next restart, without rebooting the device) when less than 10 KB, or no 6 KB block, stays free for 10 s. Prefer Ethernet, keep other services off, watch the dashboard `Heap` bar. Mode *Off* frees ~100 KB after a restart. See [Bluetooth](./bluetooth-proxy.md#memory-and-size).

??? question "I am migrating from the old (Arduino-based) XZG firmware. Do my settings carry over?"
    Mostly. The migration bridge (offered to old devices as a normal update) moves supported ESP32 devices over the air and imports network, MQTT, VPN, hardware and web login settings. Not carried over: hostname / Device ID; old backup files are rejected by *Restore*. Details: [Migration](./migration.md).
