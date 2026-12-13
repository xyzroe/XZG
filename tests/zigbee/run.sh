#!/bin/sh
# All zigbee host tests: line A codec (make), line D handlers/mqtt, line B library.
set -e
DIR=$(cd "$(dirname "$0")" && pwd)
make -s -C "$DIR" test
sh "$DIR/run_handlers.sh"
sh "$DIR/run_library.sh"
sh "$DIR/run_disc.sh"
sh "$DIR/run_homed.sh"
sh "$DIR/run_dbci.sh"
sh "$DIR/run_libclient.sh"
