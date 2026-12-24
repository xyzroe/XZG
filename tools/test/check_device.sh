#!/bin/bash
# Quick health check of an XZG device over HTTP.
# Usage: tools/test/check_device.sh <ip|olimex|uzg|zigstar>
# Exit code 0 when the web UI and /api root answer.

case "$1" in
    olimex) IP=192.168.200.21 ;;
    uzg) IP=192.168.200.23 ;;
    zigstar) IP=192.168.200.26 ;;
    "") echo "usage: $0 <ip|olimex|uzg|zigstar>" >&2; exit 1 ;;
    *) IP=$1 ;;
esac

code=$(curl -s -m 5 -o /dev/null -w "%{http_code}" "http://$IP/")
echo "GET / -> $code"
json=$(curl -s -m 5 "http://$IP/api?action=1&param=root") || { echo "API not reachable"; exit 1; }
echo "$json" | /usr/bin/python3 -c '
import json, sys
d = json.load(sys.stdin)
keys = ["VERSION", "platform", "hwRev", "ethConn", "ethSpd", "ethIp", "wifiConn",
        "zigbeeHwRev", "zigbeeFwRev", "zbRole", "operationalMode", "espFsUsed", "espUpdAvail"]
for k in keys:
    if k in d:
        print(f"  {k}: {d[k]}")
' || { echo "API returned non-JSON"; exit 1; }
[ "$code" = 200 ]
