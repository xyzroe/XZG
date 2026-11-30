#!/usr/bin/env python3
"""Connect to BLE MAC via proxy, print services, optional read/write/notify."""
import asyncio

from aioesphomeapi import BluetoothProxyFeature
from common import connect, mac_int, parser, run


def find_char(services, uuid):
    uuid = uuid.lower()
    for s in services.services:
        for c in s.characteristics:
            if c.uuid.lower() == uuid or (len(uuid) == 4 and f"0000{uuid}-0000-1000-8000-00805f9b34fb" == c.uuid.lower()):
                return c
    raise SystemExit(f"characteristic {uuid} not found")


async def owner_test(a, addr, cli):
    """Second API client must not touch our link; when we drop, our link is released."""
    other = await connect(a)
    free = []
    other.subscribe_bluetooth_connections_free(lambda f, l, al: free.append((f, l, list(al))))
    await asyncio.sleep(0.3)
    print("other sees slots (free, limit, allocated):", free[-1])
    assert free[-1][0] == free[-1][1] - 1, "slot not allocated"
    try:
        await other.bluetooth_gatt_read(addr, 3, timeout=3)
        raise SystemExit("other client could read our link!")
    except SystemExit:
        raise
    except Exception as e:  # noqa: BLE001
        print(f"other client read rejected: {type(e).__name__}: {e}")
    await cli.disconnect()  # drop owner without BLE disconnect
    await asyncio.sleep(0.5)
    print("after owner drop:", free[-1])
    assert free[-1][0] == free[-1][1] and not free[-1][2], "link not released"
    await other.disconnect()
    print("PASS (owner)")


async def main(a):
    cli = await connect(a)
    addr = mac_int(a.mac)
    di = await cli.device_info()
    flags = di.bluetooth_proxy_feature_flags
    print(f"feature flags 0x{flags:x} active_conn={bool(flags & BluetoothProxyFeature.ACTIVE_CONNECTIONS)}")
    loop = asyncio.get_running_loop()
    state = loop.create_future()

    def on_state(connected, mtu, error):
        print(f"conn state: connected={connected} mtu={mtu} error={error}")
        if not state.done():
            state.set_result((connected, error))

    try:
        disc = await cli.bluetooth_device_connect(
            addr, on_state, timeout=a.timeout, feature_flags=flags, has_cache=False, address_type=a.addr_type)
    except Exception as e:  # noqa: BLE001
        await cli.disconnect()
        if a.expect_fail:
            print(f"connect failed as expected: {type(e).__name__}: {e}\nPASS")
            return 0
        raise
    if a.owner_test:
        await owner_test(a, addr, cli)
        return 0
    failed = state.done() and not state.result()[0]
    if a.expect_fail:
        if failed:
            await cli.disconnect()
            print(f"connect failed as expected (error={state.result()[1]})\nPASS")
            return 0
        raise SystemExit("connect unexpectedly succeeded")
    if failed:
        raise SystemExit(f"connect failed: error={state.result()[1]}")
    try:
        svcs = await cli.bluetooth_gatt_get_services(addr)
        for s in svcs.services:
            print(f"service {s.uuid} h={s.handle}")
            for c in s.characteristics:
                print(f"   char {c.uuid} h={c.handle} props=0x{c.properties:x}")
        if a.uuid:
            ch = find_char(svcs, a.uuid)
            if a.write:
                await cli.bluetooth_gatt_write(addr, ch.handle, bytes.fromhex(a.write), a.response)
                print("write ok")
            if a.read:
                print("read:", bytes(await cli.bluetooth_gatt_read(addr, ch.handle)).hex())
            if a.notify:
                got = []
                stop, _ = await cli.bluetooth_gatt_start_notify(addr, ch.handle, lambda h, d: (got.append(bytes(d)), print("notify", bytes(d).hex())))
                await asyncio.sleep(a.notify)
                await stop()
                print(f"notifications: {len(got)}")
                if a.min_notify and len(got) < a.min_notify:
                    raise SystemExit(f"expected >= {a.min_notify} notifications")
    finally:
        r = disc()
        if asyncio.iscoroutine(r) or isinstance(r, asyncio.Future):
            await r
        await cli.disconnect()
    print("PASS")
    return 0


if __name__ == "__main__":
    p = parser(__doc__)
    p.add_argument("mac")
    p.add_argument("--addr-type", type=int, default=0, help="0 public, 1 random")
    p.add_argument("--uuid")
    p.add_argument("--read", action="store_true")
    p.add_argument("--write", help="hex bytes")
    p.add_argument("--response", action="store_true")
    p.add_argument("--notify", type=float, help="seconds to listen")
    p.add_argument("--min-notify", type=int, default=0, help="fail if fewer notifications arrive")
    p.add_argument("--owner-test", action="store_true", help="ownership/cleanup test with a second client")
    p.add_argument("--expect-fail", action="store_true", help="PASS only if the connect fails")
    p.add_argument("--timeout", type=float, default=20)
    run(main, p.parse_args())
