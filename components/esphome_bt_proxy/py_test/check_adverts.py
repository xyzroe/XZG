#!/usr/bin/env python3
"""subscribe raw advertisements for N seconds; print stats. Exit 1 if none received."""
import asyncio
import time

from common import connect, mac_str, parser, run


async def main(a):
    cli = await connect(a)
    macs, n, nbytes, batches = set(), 0, 0, 0

    def cb(resp):
        nonlocal n, nbytes, batches
        batches += 1
        for adv in resp.advertisements:
            n += 1
            nbytes += len(adv.data)
            macs.add(adv.address)

    unsub = cli.subscribe_bluetooth_le_raw_advertisements(cb)
    t0 = time.monotonic()
    await asyncio.sleep(a.seconds)
    dt = time.monotonic() - t0
    unsub()
    dropped = None
    try:
        # optional: sensor named *dropped* on the device, if present
        ents, _ = await cli.list_entities_services()
        dropped = [e.name for e in ents if "drop" in e.name.lower()]
    except Exception:  # noqa: BLE001
        pass
    await cli.disconnect()
    print(f"adverts={n} in {dt:.1f}s = {n/dt:.1f}/s, batches={batches}, bytes={nbytes}, unique_macs={len(macs)}")
    print(f"dropped: see device sensors {dropped or 'n/a (no entity)'}")
    for m in sorted(macs)[:10]:
        print("  ", mac_str(m))
    ok = n > 0
    print("PASS" if ok else "FAIL: no advertisements")
    return 0 if ok else 1


if __name__ == "__main__":
    p = parser(__doc__)
    p.add_argument("--seconds", type=float, default=10)
    run(main, p.parse_args())
