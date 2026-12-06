"""Shared helpers for the BLE proxy check scripts."""
import argparse
import asyncio
import sys

import aioesphomeapi


def parser(desc):
    p = argparse.ArgumentParser(description=desc)
    p.add_argument("host")
    p.add_argument("--port", type=int, default=6053)
    p.add_argument("--key", default=None, help="Noise PSK (base64); omit for plaintext")
    return p


async def connect(args):
    cli = aioesphomeapi.APIClient(args.host, args.port, None, noise_psk=args.key)
    await cli.connect(login=True)
    return cli


def run(main, args):
    try:
        rc = asyncio.run(main(args))
    except Exception as e:  # noqa: BLE001
        print(f"FAIL: {type(e).__name__}: {e}")
        rc = 1
    sys.exit(rc or 0)


def mac_str(a):
    return ":".join(f"{(a >> s) & 0xFF:02X}" for s in range(40, -8, -8))


def mac_int(s):
    return int(s.replace(":", ""), 16)
