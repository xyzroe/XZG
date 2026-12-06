#!/usr/bin/env python3
"""connect, device_info, entities, ping, disconnect. Exit 0 ok / 1 fail."""
from aioesphomeapi.api_pb2 import PingRequest, PingResponse
from common import connect, parser, run


async def main(a):
    cli = await connect(a)
    try:
        di = await cli.device_info()
        print(f"name={di.name} mac={di.mac_address} bt_mac={di.bluetooth_mac_address}")
        print(f"esphome={di.esphome_version} model={di.model} manufacturer={di.manufacturer}")
        print(f"bluetooth_proxy_feature_flags={di.bluetooth_proxy_feature_flags} (0x{di.bluetooth_proxy_feature_flags:x})")
        ents, svcs = await cli.list_entities_services()
        print(f"entities={len(ents)} services={len(svcs)}")
        for e in ents:
            print("  ", type(e).__name__, getattr(e, "object_id", ""), getattr(e, "name", ""))
        await cli._get_connection().send_message_await_response(PingRequest(), PingResponse)
        print("ping ok")
    finally:
        await cli.disconnect()
    print("PASS")
    return 0


if __name__ == "__main__":
    run(main, parser(__doc__).parse_args())
