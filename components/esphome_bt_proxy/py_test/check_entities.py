#!/usr/bin/env python3
"""Entities: list names/keys/units/classes, subscribe_states, switch_command, periodic + on-change updates.
Needs server with entity hooks (host_test server_main). Exit 0 ok / 1 fail."""
import asyncio

from common import connect, parser, run

EXPECT = {  # object_id: (name, unit, state_class_name or None, category)
    "ble_scanning": ("BLE scanning", None, None, 0),
    "adverts_per_second": ("Adverts per second", "/s", "MEASUREMENT", 2),
    "adverts_dropped": ("Adverts dropped", "", "TOTAL_INCREASING", 2),
    "active_connections": ("Active connections", "", "MEASUREMENT", 2),
    "uptime": ("Uptime", "s", "TOTAL_INCREASING", 2),
    "free_heap": ("Free heap", "kB", "MEASUREMENT", 2),
    "clients": ("Clients", "", "MEASUREMENT", 2),
    "scanner_running": ("Scanner running", None, None, 2),
}


def fnv1(s):
    h = 2166136261
    for b in s.encode():
        h = ((h * 16777619) & 0xFFFFFFFF) ^ b
    return h


async def main(a):
    cli = await connect(a)
    ok = True
    try:
        ents, _ = await cli.list_entities_services()
        by = {e.object_id: e for e in ents}
        for oid, (name, unit, sc, cat) in EXPECT.items():
            e = by.get(oid)
            if not e:
                print("FAIL missing", oid); ok = False; continue
            good = e.name == name and e.key == fnv1(oid) and int(e.entity_category) == cat
            if unit is not None:
                good &= e.unit_of_measurement == unit and getattr(e.state_class, "name", None) == sc
            if not good:
                print("FAIL entity", oid, e); ok = False
        states = {}
        ev = asyncio.Event()

        def cb(s):
            states[s.key] = s
            ev.set()
        cli.subscribe_states(cb)
        await asyncio.sleep(1.0)
        if len(states) != len(EXPECT):
            print("FAIL initial states", len(states)); ok = False
        sw = by["ble_scanning"]
        print("initial scanning:", states[sw.key].state, "rate:", states[by["adverts_per_second"].key].state)
        if states[sw.key].state is not True:
            print("FAIL switch not initially on"); ok = False
        for want in (False, True):
            cli.switch_command(sw.key, want)
            for _ in range(30):
                await asyncio.sleep(0.1)
                if states[sw.key].state is want and states[by["scanner_running"].key].state is want:
                    break
            else:
                print("FAIL switch did not reach", want); ok = False
            print("switch ->", want, "rate", states[by["adverts_per_second"].key].state)
        up0 = states[by["uptime"].key].state
        await asyncio.sleep(6.0)
        up1 = states[by["uptime"].key].state
        print("uptime", up0, "->", up1)
        if not up1 > up0:
            print("FAIL uptime not updating"); ok = False
        if states[by["free_heap"].key].state <= 0:  # host mock reports 123, a real board anything > 0
            print("FAIL heap", states[by["free_heap"].key].state); ok = False
        if states[by["clients"].key].state < 1:
            print("FAIL clients"); ok = False
    finally:
        await cli.disconnect()
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    run(main, parser(__doc__).parse_args())
