#include "payload.h"
#include <stdlib.h>
#include <string.h>
#include "miniz.h"   /* esp_rom: tinfl_decompress lives in the ESP32 ROM (no flash cost) */

extern const uint8_t z_bl4[] asm("_binary_bootloader_4mb_bin_z_start"), z_bl4_end[] asm("_binary_bootloader_4mb_bin_z_end");
extern const uint8_t z_bl4s[] asm("_binary_bootloader_4mb_solo_bin_z_start"), z_bl4s_end[] asm("_binary_bootloader_4mb_solo_bin_z_end");
extern const uint8_t z_tbl4[] asm("_binary_partitions_4mb_bin_z_start"), z_tbl4_end[] asm("_binary_partitions_4mb_bin_z_end");
extern const uint8_t z_bl8[] asm("_binary_bootloader_8mb_bin_z_start"), z_bl8_end[] asm("_binary_bootloader_8mb_bin_z_end");
extern const uint8_t z_tbl8[] asm("_binary_partitions_8mb_bin_z_start"), z_tbl8_end[] asm("_binary_partitions_8mb_bin_z_end");
extern const uint8_t z_bl16[] asm("_binary_bootloader_16mb_bin_z_start"), z_bl16_end[] asm("_binary_bootloader_16mb_bin_z_end");
extern const uint8_t z_tbl16[] asm("_binary_partitions_16mb_bin_z_start"), z_tbl16_end[] asm("_binary_partitions_16mb_bin_z_end");
extern const uint8_t z_boards_start[] asm("_binary_boards_json_z_start");
extern const uint8_t z_boards_end[] asm("_binary_boards_json_z_end");

static uint8_t *inflate_z(const uint8_t *z, const uint8_t *z_end, size_t *len, size_t extra)
{
    if (z_end - z < 4) return NULL;
    size_t n = (size_t)z[0] | (size_t)z[1] << 8 | (size_t)z[2] << 16 | (size_t)z[3] << 24;
    uint8_t *out = malloc(n + extra);
    tinfl_decompressor *d = malloc(sizeof *d);   /* ~11 KB: keep it off the task stack */
    if (out && d) {
        size_t in_n = (size_t)(z_end - z) - 4, out_n = n;
        tinfl_init(d);
        tinfl_status st = tinfl_decompress(d, z + 4, &in_n, out, out, &out_n,
                                           TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_COMPUTE_ADLER32 |
                                           TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
        free(d);
        if (st == TINFL_STATUS_DONE && out_n == n) {
            if (extra) out[n] = 0;
            if (len) *len = n;
            return out;
        }
    } else {
        free(d);
    }
    free(out);
    return NULL;
}

uint8_t *payload_bootloader(int mb, bool solo, size_t *len)
{
    if (solo) return mb == 4 ? inflate_z(z_bl4s, z_bl4s_end, len, 0) : NULL;
    return mb == 16 ? inflate_z(z_bl16, z_bl16_end, len, 0) : mb == 8 ? inflate_z(z_bl8, z_bl8_end, len, 0) : inflate_z(z_bl4, z_bl4_end, len, 0);
}
uint8_t *payload_table(int mb, size_t *len)
{
    return mb == 16 ? inflate_z(z_tbl16, z_tbl16_end, len, 0) : mb == 8 ? inflate_z(z_tbl8, z_tbl8_end, len, 0) : inflate_z(z_tbl4, z_tbl4_end, len, 0);
}
char *payload_boards_json(size_t *len) { return (char *)inflate_z(z_boards_start, z_boards_end, len, 1); }
