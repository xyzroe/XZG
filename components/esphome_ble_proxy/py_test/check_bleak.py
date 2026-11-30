#!/usr/bin/env python3
"""bleak_esphome path: register the proxy as a connectable habluetooth scanner, then use BleakClient
(the same stack Home Assistant uses) to connect to MAC, list services, read a characteristic, subscribe."""
import asyncio

import habluetooth
from aioesphomeapi import APIClient
import bleak  # BleakClient is patched by habluetooth at manager setup: use bleak.BleakClient at call time
from bleak_esphome import connect_scanner
from habluetooth import BluetoothManager
from common import parser, run


class Manager(BluetoothManager):
    def _discover_service_info(self, service_info):  # HA stores it; we only need the manager's own history
        pass


async def main(a):
    manager = Manager()
    habluetooth.set_manager(manager)
    await manager.async_setup()
    cli = APIClient(a.host, a.port, None, noise_psk=a.key)
    await cli.connect(login=True)
    info = await cli.device_info()
    data = connect_scanner(cli, info, True)
    scanner = data.scanner
    unsetup = scanner.async_setup()
    unreg = manager.async_register_scanner(scanner, connection_slots=3)
    print(f"scanner source={scanner.source} connectable={scanner.connectable}")
    # wait until the proxy's raw adverts show the fake MAC
    mac = a.mac.upper()
    dev = None
    for _ in range(int(a.timeout * 4)):
        dev = habluetooth.get_manager().async_ble_device_from_address(mac, True)
        if dev:
            break
        await asyncio.sleep(0.25)
    if not dev:
        raise SystemExit(f"{mac} never seen in adverts")
    print(f"device seen: {dev.address} {dev.name}")
    got = []
    async with bleak.BleakClient(dev, timeout=a.timeout) as c:
        print(f"connected mtu={c.mtu_size}")
        for s in c.services:
            print(f"service {s.uuid}")
            for ch in s.characteristics:
                print(f"   char {ch.uuid} {ch.properties}")
        val = await c.read_gatt_char(a.uuid)
        print("read:", bytes(val))
        if a.notify:
            await c.start_notify(a.notify_uuid, lambda _h, d: (got.append(bytes(d)), print("notify", bytes(d))))
            await asyncio.sleep(a.notify)
            await c.stop_notify(a.notify_uuid)
            print(f"notifications: {len(got)}")
    unreg()
    unsetup()
    await cli.disconnect()
    if a.min_notify and len(got) < a.min_notify:
        raise SystemExit("too few notifications")
    print("PASS")
    return 0


if __name__ == "__main__":
    p = parser(__doc__)
    p.add_argument("mac", nargs="?", default="AA:BB:CC:00:00:01")
    p.add_argument("--uuid", default="12345678-1234-5678-1234-56789abcdef2")
    p.add_argument("--notify-uuid", default="12345678-1234-5678-1234-56789abcdef1")
    p.add_argument("--notify", type=float, default=0)
    p.add_argument("--min-notify", type=int, default=0)
    p.add_argument("--timeout", type=float, default=20)
    run(main, p.parse_args())
