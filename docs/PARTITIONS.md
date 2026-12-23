# Flash layout, loader handoff and the API fields around them

Contract for the app, the loader, the bridge, the release tools and the web UI. Constants live in two headers without
IDF includes: `main/xzg_parts.h` (names, subtypes, layouts) and `main/ldr_proto.h` (NVS keys, operations, release location).
Items marked *planned* are agreed names whose code is not written yet.

## Tables
`partitions_4mb.csv`, `partitions_8mb.csv`, `partitions_16mb.csv`; the same for ESP32 and ESP32-S3. The table is at 0x8000,
the bootloader at 0x1000 (ESP32) or 0x0 (ESP32-S3).

| Partition | type / subtype | 4 MB: offset / size | 8 MB | 16 MB |
|---|---|---|---|---|
| nvs | data / nvs | 0x9000 / 0x5000 | same | same |
| otadata | data / ota | 0xE000 / 0x2000 | same | same |
| app0 | app / ota_0 | 0x10000 / 0x220000 | 0x10000 / 0x5A0000 | 0x10000 / 0xCA0000 |
| loader | app / factory | 0x230000 / 0xC0000 | 0x5B0000 / 0xC0000 | 0xCB0000 / 0xC0000 |
| persist | data / 0x41 | 0x2F0000 / 0x40000 | 0x670000 / 0x80000 | 0xD70000 / 0x100000 |
| littlefs | data / littlefs (0x83) | 0x330000 / 0xB0000 | 0x6F0000 / 0xF0000 | 0xE70000 / 0x170000 |
| coredump | data / coredump | 0x3E0000 / 0x1C000 | 0x7E0000 / 0x1C000 | 0xFE0000 / 0x1C000 |
| certs | data / 0x40 | 0x3FC000 / 0x4000 | 0x7FC000 / 0x4000 | 0xFFC000 / 0x4000 |

Rules:
- Find data partitions by label **and** subtype. Never use the first partition of subtype 0x83.
- `persist` is a LittleFS mounted at `/persist` (Zigbee data in `/persist/zb`). No update writes or erases it.
- `littlefs` holds only the web pages (`/fs_data`) and is replaced by every FS update.
- Check: `IDF_PATH=... python3 tools/test/ptable_test.py [build dirs]`.

## Loader handoff (NVS namespace `ldr`, protocol 2)
Keys and values: `main/ldr_proto.h`. The app or the bridge writes the command (`op` last) and starts the factory partition;
the loader writes `state`, `done`, `err`, `msg`; the app publishes and erases them at its next start.
- New in protocol 2 (*planned*): op 6 (app + web FS in one command), op 7 (recovery after a crash loop), `tok`, `done`, `cand_*`.
- `cand_*` = what the loader installed last. The app copies it to `last_*` when it confirms itself, so `last_*` always works.
- With `tok` set, every POST to the loader needs the header `X-Ldr-Token: <tok>`. The token stays valid until the app starts again.
- Release location: `XZG_RELEASE_BASE`, one constant. Local server: `-D XZG_RELEASE_BASE=http://<host>:<port>`.

## API fields for the web UI
Units are those of the existing neighbours: `esp*Size/Used/Min/Block` and `persist*` in KB, `espFlashSize` and `espPsram` in MB,
`/partinfo` in bytes.

### `GET /api?action=1&param=root`
| Field | Status | Meaning |
|---|---|---|
| `espFsSize`, `espFsUsed` | exists | web FS (`littlefs`) |
| `persistSize`, `persistUsed` | *planned* | `persist` partition; both 0 when it is not mounted |
| `persistState` | *planned* | `ok`, `missing` (no such partition), `corrupt` (not mounted, data kept, not formatted) |
| `espPsram` | exists | PSRAM chip found at start, 0 = none |
| `espPsramHeapSize`, `espPsramHeapUsed` | exists | mapped and usable; ESP32 maps at most 4096 KB of an 8 MB chip |
| `espPsramPkg` | *planned* | ESP32-S3: MB of in-package PSRAM according to eFuse, else 0 |

PSRAM text (*planned*): `espPsram` = 0 and `espPsramPkg` = 0: "none". `espPsram` = 0 and `espPsramPkg` > 0: "N MB present, not usable
with this image" (octal PSRAM, the images use quad mode). `espPsramHeapSize` clearly below `espPsram` x 1024: "8 MB, 4 MB usable".
Otherwise "N MB". The heap is always a little smaller than the chip: compare whole MB, rounded up.

### `GET /partinfo`
| Field | Status | Meaning |
|---|---|---|
| `app` | changes (*planned*) | array with one entry, `app0`; entry fields as today |
| `loader` | *planned* | same fields as an `app` entry, plus `proto` (loader protocol, 0 = unknown) |
| `parts` | *planned* | array of `{"label","type","sub","addr","size"}`: `type`/`sub` numbers, `addr` hex string as in `app`, `size` bytes |

### Restart into the loader (*planned*)
`POST /app/boot?label=loader` answers `{"ok":true,"tok":"<32 hex>"}` and restarts into the loader with op 2. The page then polls the
loader's `GET /status` on the same address and posts the file to `/upload` with the token header. `label=app1` is gone.

Loader `GET /status`: fields as today (`ver, ip, mac, app, busy, ph, done, total, err, rec, fs, certs, msg`) plus *planned*
`proto` (number, tells the page that this is the loader), `auth` (1 = token needed), `last` (1 = a last good release is known).
