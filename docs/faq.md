# FAQ

The questions we hear most often. For step-by-step setup see the [Quick start](./quick-start.md) guide; for Zigbee-specific tricks see [Lifehacks](./lifehacks.md).

??? question "Is the XZG compatible with Home Assistant without additional setup?"
    Indeed, it is. Connect an XZG-flashed [device](./features.md) to your LAN (Ethernet or Wi-Fi) or use it over USB, and point your Zigbee software at the serial bridge:

    - **Zigbee2MQTT**: serial port `tcp://<device-ip>:6638`, adapter `zstack` (TI Z-Stack radios) or `ember` (Silabs EZSP radios);
    - **ZHA**: serial port `socket://<device-ip>:6638`, radio type `ZNP` (TI) or `EZSP` (Silabs).

    The default bridge port is **6638** (a second UART uses 6639). If you prefer MQTT, the device publishes its Home Assistant discovery entities automatically - sensors, control buttons and a firmware update entity - and HOMEd is supported as well. Details: [UARTs & serial bridge](./serial-zigbee.md) and [MQTT & Home Assistant](./mqtt.md).

??? question "Do I need Zigbee2MQTT or ZHA at all?"
    No. XZG can run the Zigbee network itself: devices are paired and controlled on the **Zigbee** page and published over MQTT with Home Assistant / HOMEd discovery. Without PSRAM a board takes about 24 devices; boards with PSRAM take more. See [Zigbee coordinator](./zigbee.md). For large networks or devices the built-in library does not know yet, Zigbee2MQTT or ZHA through the serial bridge remain the better choice.

??? question "Is it possible to run more than one coordinator with a single Home Assistant instance?"
    Certainly. Run a separate Zigbee2MQTT instance for each coordinator. According to user reports, about 6-8 LAN devices have been used alongside a single Home Assistant setup. Coordinators beyond your LAN (another building, another country) can be reached over the internet or through the built-in [WireGuard VPN](./VPN.md).

??? question "Zigbee2MQTT or ZHA cannot connect to the coordinator. What should I check?"
    - **Bridge port**: UART1 listens on TCP `6638` by default, UART2 on `6639` (see the *UARTs* page).
    - **USB mode or local coordinator**: while a UART is bridged to USB, or runs the local Zigbee coordinator, its TCP port is closed. Set the UART's *Port* back to `Network` on the *UARTs* page, or turn the local coordinator off on the *Zigbee* page.
    - **IP access lists**: if the *TCP serial bridge ports* service is covered by your rules, the client IP must be allowed ([Security & access](./security.md#ip-access-lists)).
    - **Radio role**: `Z-Stack (TI)` for CC2652/CC2538-class radios, `EZSP (Silabs)` for EFR32. With `Raw (bridge only)` the bridge passes bytes, but the restart/flash buttons do not work.
    - **Busy radio**: while a flasher is connected in flash mode, or while a radio probe is running, additional clients are refused - wait and retry.

    Zigbee-level errors such as *Network Commissioning Timeout* are handled in [Lifehacks](./lifehacks.md).

??? question "How do I find my device on the network?"
    The device is reachable under its Device ID as an mDNS hostname: open `http://<device-id>.local`, for example `http://XZG-XXXX.local`. The default ID is derived from the device's MAC address; set your own on the *General* page. Alternatively, look up the DHCP lease in your router. If the device has no network at all, it opens a fallback access point after about 60 seconds - see the next question. Details: [Network](./network.md).

??? question "Does the device work on an IPv6-only network, and how do I reach it over IPv6?"
    Yes. XZG speaks IPv6 on Ethernet, the Wi-Fi client, the Ethernet+AP bridge and - link-local only - on its own access point. IPv4 and IPv6 run side by side, and IPv6-only networks work too: nothing waits for an IPv4 lease. The web UI, API, SSE, WebSocket, file manager, OTA upload and the serial bridge ports are all dual-stack - open `http://[address]/`, or over link-local from a computer on the same LAN `http://[fe80::...%en0]/` (some browsers do not accept the zone - use curl, or the ULA/global address). WireGuard and the captive-portal DNS on the own AP are not over IPv6. Details and limits: [Network](./network.md#ipv6).

??? question "The device does not reconnect after a power loss, or an access point named after the device appeared. Why?"
    On every boot Ethernet starts first (when enabled), then Wi-Fi; both reconnect on their own after a link loss. If **neither** interface comes up within about **60 seconds** (after boot, or after losing the network at runtime), the firmware starts its fallback access point: SSID = Device ID (e.g. `XZG-XXXX`), open by default (set a password of 8+ characters to protect it), address `192.168.4.1`, with a captive portal that opens the web UI. Once started, the fallback AP stays up until the next reboot.

    So an access point named after your device is a hint that the uplink is down - check the cable, PoE or Wi-Fi credentials, then reboot the device. The AP can also be configured *always on* or *bridged to Ethernet*: [Network](./network.md).

??? question "What is USB mode and how do I switch to it?"
    In USB mode one radio UART is routed to the device's USB port, so the coordinator behaves like an ordinary USB stick - handy for ZHA/Zigbee2MQTT over USB or for flashing with desktop tools. Two ways to switch:

    - *UARTs* page: set the UART's `Port` select to `USB` and save - the device restarts;
    - hardware button (boards that have one): hold for **3-5 s** - the Mode LED starts flashing at 3 s (1 Hz) - then release; the device restarts.

    While a UART is in USB mode its TCP port is closed and serial console output is suppressed; collect logs over the network instead ([Logs & debugging](./logs.md)). Only one UART can be USB at a time, and not every board has the required USB-bridge hardware ([Supported hardware](./hardware.md#button)).

??? question "Why is my MQTT password rejected?"
    MQTT username and password can be up to **128 characters** each (from 20261225; older versions cut a password after 49 characters and a username after 29, so update first). Note also that the device always connects with plain `mqtt://`; TLS is not available in this firmware. All settings: [MQTT & Home Assistant](./mqtt.md).

??? question "Why does WireGuard accept only one Allowed IP?"
    The built-in WireGuard client is intentionally minimal: exactly **one server peer** and **one Allowed IP + subnet mask**, IPv4 only. Lists such as `10.0.0.0/8, 192.168.2.0/24` are not supported - importing a `.conf` file takes only the first IPv4 entry, the rest is ignored. For a full tunnel use Allowed IPs `0.0.0.0` with subnet `0.0.0.0` and `Make default` enabled; to cover several ranges, use one supernet that includes them all. Setup guide: [VPN](./VPN.md).

??? question "Can I update the firmware remotely, without physical access to the device?"
    Yes. The **ESP32 firmware** updates over the network: *Tools -> System tab -> Firmware update -> Check / Install* downloads the release from GitHub - or use the Home Assistant update entity or the MQTT `update` command. Enable *Automatic update check* on the *General* page and the device checks GitHub by itself every 24 hours. The **Zigbee radio firmware** is flashed by the gateway itself from the *UARTs* page (**Radio firmware** card): pick a Repository, URL or file and the gateway writes the radio. Both work without physical access on boards whose BSL lines are wired. Details: [UARTs & serial bridge](./serial-zigbee.md#radio-firmware).

    ![Tools page, Firmware update card with Installed version, Latest version, Check, Install and Releases and versions buttons](assets/images/wiki/tools-firmware-update-card.png)

??? question "The update check says 'Up to date' or the install is refused. What is wrong?"
    - The device must be able to reach `github.com` over HTTPS (the repository is fixed to `xyzroe/XZG`).
    - A release only counts as newer when it was built **after** the firmware you are running; the same or an older tag shows *Up to date*. The *Releases and versions...* list lets you pick another tag.
    - Installs are refused while another update is running, while the radio is in flash mode, or when memory is low: the updater needs at least 32 KB of free heap (largest block >= 18 KB). Disable the BT proxy or other services and retry.
    - A release without assets for your device is listed as *no firmware for this device*.

    - Installs are also refused when the device has no loader (for example a board flashed by USB with the app only); the app installs a loader from the release by itself after about 45 s of network uptime.

    As a fallback, *Tools -> ESP32 update: local file -> Upload via loader* restarts into the loader, whose page takes an app `.bin` or a web files `-fs.bin`. There is only one app slot: if a new build keeps crashing, the loader reinstalls the last good release by itself. See [Update & recovery](./update.md#loader-and-recovery).

??? question "How do I factory reset the device - or recover a lost web password?"
    Two ways to erase all settings:

    - Web UI: *Tools -> System -> Factory reset* and confirm `I'm sure`.
    - Hardware button (boards that have one): hold the button **while powering the device on** and keep it held for 2 seconds.

    Both erase the whole NVS storage - **all settings**: Wi-Fi, MQTT, VPN, web login, hardware config (the board is re-detected on the next boot) - and restart the device. Web interface files are not touched. The web login is not part of a settings backup, so on boards with a button the boot-time reset is the way out of a lost password; boards without one need an erase and re-flash over USB. See [Tools](./tools.md) and [Security & access](./security.md#web-login).

    ![Tools page, System card with Restart, Factory reset and Select device config buttons](assets/images/wiki/tools-system-card.png)

??? question "How do I capture logs for a bug report?"
    Open the **Logs** page, enable the `SSE (browser stream)` sink, save, then press `Start` in the *Live log viewer* (login required, max 2 viewers, only new lines are shown). Raise the log *Level* to *Debug* or *Verbose* first - the change applies immediately, without a reboot.

    Longer captures can go to UDP (default: broadcast, port 6789 - listen with `nc -ul 6789`), to a TCP listener the device dials itself (`nc -l 8080`), to an HTTP POST URL, or to MQTT on `<base topic>/log`. After a crash, the *Debug* page holds a crash dump: download `coredump.bin` and attach it via the prefilled `Report issue` form. Details: [Logs & debugging](./logs.md).

??? question "Why does the Bluetooth proxy run out of memory or reboot the device?"
    The BT proxy is **experimental** and needs roughly 35-45 KB of heap for BLE. It starts only with at least **40 KB** of free internal memory, and from one minute after the start it stops itself when less than 10 KB — or no single block of 6 KB — stays free for 10 seconds, because the rest of the gateway needs the memory more: the page says so, and Bluetooth stays off until the next restart (the device no longer reboots, and the devices can still be edited). Prefer Ethernet boards, keep other services off while proxying, and watch the `Heap` bar on the dashboard. When the proxy is disabled, its ~100 KB of controller memory is released after the reboot that follows the change. See [Bluetooth proxy](./bluetooth-proxy.md).

??? question "I am migrating from the old (Arduino-based) XZG firmware. Do my settings carry over?"
    Mostly yes, on supported devices. A migration bridge updates a device running the old XZG firmware over the air and imports Wi-Fi/Ethernet, static IP, time zone, MQTT, VPN, hardware config and web login (tested on Olizig and UZG-01; 4 MB boards only). The hostname / Device ID is not carried over, and old backup files are still rejected by *Restore*. Check the settings after the migration. Details and limits: [Migration from the old XZG firmware](./migration.md). The bridge is available now: devices on the old firmware are offered it as a normal update.
