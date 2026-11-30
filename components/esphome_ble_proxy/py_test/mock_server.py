#!/usr/bin/env python3
"""Minimal plaintext fake ESPHome device (no Noise) with synthetic raw adverts.
usage: mock_server.py [--port 6053] [--rate 50] [--macs 8]"""
import argparse
import asyncio
import random
import struct

from aioesphomeapi import api_pb2 as pb
from aioesphomeapi.core import MESSAGE_TYPE_TO_PROTO

TYPE = {v: k for k, v in MESSAGE_TYPE_TO_PROTO.items()}
FEATURES = 1 | 2 | 4 | 8 | 16 | 32  # passive, conn, cache, pair, clear, raw
MAC = "AA:BB:CC:00:11:22"


def varint(n):
    out = bytearray()
    while True:
        b = n & 0x7F
        n >>= 7
        out.append(b | (0x80 if n else 0))
        if not n:
            return bytes(out)


def frame(msg):
    body = msg.SerializeToString()
    return b"\x00" + varint(len(body)) + varint(TYPE[type(msg)]) + body


async def read_varint(r):
    n = shift = 0
    while True:
        b = (await r.readexactly(1))[0]
        n |= (b & 0x7F) << shift
        if not b & 0x80:
            return n
        shift += 7


async def handle(r, w, a):
    task = None

    async def emit():
        macs = [0xC0FFEE000000 + i for i in range(a.macs)]
        per = max(1, int(a.rate * 0.1))
        while True:
            m = pb.BluetoothLERawAdvertisementsResponse()
            for _ in range(min(per, 16)):
                x = m.advertisements.add()
                x.address = random.choice(macs)
                x.rssi = -random.randint(40, 95)
                x.address_type = 1
                x.data = bytes([2, 1, 6, 5, 9]) + b"mock"
            w.write(frame(m))
            await w.drain()
            await asyncio.sleep(0.1 * min(per, 16) / per)

    try:
        while True:
            if (await r.readexactly(1))[0] != 0:
                print("bad preamble (noise client?)")
                return
            ln = await read_varint(r)
            t = await read_varint(r)
            body = await r.readexactly(ln)
            cls = MESSAGE_TYPE_TO_PROTO.get(t)
            req = cls(); req.ParseFromString(body)
            n = cls.__name__
            if n == "HelloRequest":
                w.write(frame(pb.HelloResponse(api_version_major=1, api_version_minor=10, server_info="mock-ble-proxy", name="mock-proxy")))
            elif n in ("ConnectRequest", "AuthenticationRequest"):
                w.write(frame(pb.AuthenticationResponse()))
            elif n == "DeviceInfoRequest":
                w.write(frame(pb.DeviceInfoResponse(name="mock-proxy", mac_address=MAC, esphome_version="2025.1.0",
                    model="mock", manufacturer="xzg-test", bluetooth_proxy_feature_flags=FEATURES, bluetooth_mac_address=MAC)))
            elif n == "ListEntitiesRequest":
                w.write(frame(pb.ListEntitiesDoneResponse()))
            elif n == "PingRequest":
                w.write(frame(pb.PingResponse()))
            elif n == "DisconnectRequest":
                w.write(frame(pb.DisconnectResponse()))
                await w.drain()
                return
            elif n == "SubscribeBluetoothLEAdvertisementsRequest":
                if task is None:
                    task = asyncio.create_task(emit())
            elif n == "SubscribeBluetoothConnectionsFreeRequest":
                w.write(frame(pb.BluetoothConnectionsFreeResponse(free=3, limit=3)))
            elif n == "SubscribeBluetoothConnectionsFreeRequest":
                pass
            else:
                print("ignored", n)
            await w.drain()
    except (asyncio.IncompleteReadError, ConnectionError):
        pass
    finally:
        if task:
            task.cancel()
        w.close()


async def main():
    p = argparse.ArgumentParser()
    p.add_argument("--port", type=int, default=6053)
    p.add_argument("--rate", type=int, default=50, help="adverts/s")
    p.add_argument("--macs", type=int, default=8)
    a = p.parse_args()
    s = await asyncio.start_server(lambda r, w: handle(r, w, a), "127.0.0.1", a.port)
    print(f"mock listening on 127.0.0.1:{a.port}", flush=True)
    async with s:
        await s.serve_forever()


asyncio.run(main())
