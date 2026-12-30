# Decoding a core dump

After a crash the gateway keeps a core dump. *Partitions* page (`/partinfo`): task, PC, backtrace and **ELF SHA**, and a download of the raw dump.

A dump can only be decoded with the ELF of exactly that build. CI keeps them as workflow artifacts (not release assets), 90 days:

| Build | Artifact |
|---|---|
| app, per variant (with `bootloader/bootloader.elf`) | `elf-<variant>-<tag or branch>-<commit7>`, e.g. `elf-esp32-4mb-20261230-abc1234`, nightly: `elf-esp32-4mb-main-abc1234` |
| loader | `elf-loader-<chip>-<tag or branch>-<commit7>` |
| bridge | `elf-bridge-esp32-<tag or branch>-<commit7>` |

Find the run of the tag (release) or of the merge commit on `main` (nightly) under Actions -> `release`, or:

```sh
gh run list -R xyzroe/XZG -w release --commit <full sha> ; gh run download <run id> -R xyzroe/XZG -n elf-esp32-4mb-<tag>-<commit7>
```

Check that it is the right ELF: `sha256sum XZG_esp-idf.elf` must start with the ELF SHA shown by the gateway (the same value is stored in the image, `esp_app_desc.app_elf_sha256`).

Decode (ESP-IDF environment loaded):

```sh
esp_coredump info_corefile --core-format raw <core file> build-esp32-4mb/XZG_esp-idf.elf
```

Only the backtrace: `xtensa-esp32-elf-addr2line -pfiaC -e XZG_esp-idf.elf <addresses>` (`xtensa-esp32s3-elf-addr2line` for esp32s3).
