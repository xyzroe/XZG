#!/bin/bash
# Collects what the bridge embeds: bootloader and partition table for 4, 8 and 16 MB, and the single-core bootloader for 4 MB -> payload/.
#   tools/bridge/gen_payload.sh [<dir with build-esp32-4mb, build-esp32-8mb, build-esp32-16mb, build-esp32-4mb-solo>]   (default: repo root)
# Each comes from the app build of that size (tools/build_variant.sh). The bridge checks them again before it uses them.
set -e
cd "$(dirname "$0")"
R=${1:-../..}
for v in 4 8 16 4-solo; do
    mb=${v%-solo} s=${v#$mb}; s=${s/-/_}   # s: "" or "_solo"
    B=$R/build-esp32-${mb}mb${s/_/-}
    grep -q "^CONFIG_FREERTOS_UNICORE=y" "$B/sdkconfig" && c=_solo || c=
    [ "$c" = "$s" ] || { echo "$B: single-core setting does not match the name" >&2; exit 1; }
    cp "$B/bootloader/bootloader.bin" payload/bootloader_${mb}mb$s.bin
    if [ -n "$s" ]; then cmp "$B/partition_table/partition-table.bin" payload/partitions_${mb}mb.bin
    else cp "$B/partition_table/partition-table.bin" payload/partitions_${mb}mb.bin; fi
    [ "$(wc -c < payload/partitions_${mb}mb.bin)" -eq 3072 ] || { echo "$mb MB: partition table must be 3072 bytes" >&2; exit 1; }
    [ "$(wc -c < payload/bootloader_${mb}mb$s.bin)" -le 28672 ] || { echo "$mb MB: bootloader > 0x7000" >&2; exit 1; }
    # flash size in the image header (byte 3, high nibble: 2 = 4 MB, 3 = 8 MB, 4 = 16 MB)
    want=$([ $mb = 4 ] && echo 2 || { [ $mb = 8 ] && echo 3 || echo 4; })
    got=$(od -An -tx1 -j3 -N1 payload/bootloader_${mb}mb$s.bin | tr -d ' ' | cut -c1)
    [ "$got" = "$want" ] || { echo "$mb MB: bootloader header has flash size code $got" >&2; exit 1; }
done
shasum -a 256 payload/*.bin
