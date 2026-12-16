#!/bin/sh
# Copies the target bootloader + partition table from the main firmware build into payload/ (embedded by main/CMakeLists.txt)
# and prints their SHA-256 (paste into README "Payload"). Usage: tools/bridge/gen_payload.sh [<main repo build dir>]
set -e
cd "$(dirname "$0")"
B="${1:-../../build}"
cp "$B/bootloader/bootloader.bin" payload/bootloader.bin
cp "$B/partition_table/partition-table.bin" payload/partition_table.bin
[ "$(wc -c < payload/partition_table.bin)" -eq 3072 ] || { echo "partition table must be 3072 bytes"; exit 1; }
[ "$(wc -c < payload/bootloader.bin)" -le 28672 ] || { echo "bootloader > 0x7000"; exit 1; }
shasum -a 256 payload/bootloader.bin payload/partition_table.bin
