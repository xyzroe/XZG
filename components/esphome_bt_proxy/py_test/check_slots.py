#!/usr/bin/env python3
"""Watch connection slots (free/limit/allocated) and scanner state for N seconds."""
import asyncio

from common import connect, parser, run


async def main(a):
    cli = await connect(a)
    cli.subscribe_bluetooth_connections_free(lambda free, limit, alloc: print(f"slots: free={free} limit={limit} allocated={[hex(x) for x in alloc]}"))
    cli.subscribe_bluetooth_scanner_state(lambda s: print(f"scanner: state={s.state} mode={s.mode} configured={s.configured_mode}"))
    await asyncio.sleep(a.seconds)
    await cli.disconnect()
    return 0


if __name__ == "__main__":
    p = parser(__doc__)
    p.add_argument("--seconds", type=float, default=15)
    run(main, p.parse_args())
