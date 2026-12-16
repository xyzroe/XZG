#include "payload.h"
#include <stdlib.h>
#include <string.h>
#include "miniz.h"   /* esp_rom: tinfl_decompress lives in the ESP32 ROM (no flash cost) */

extern const uint8_t z_bl_start[] asm("_binary_bootloader_bin_z_start");
extern const uint8_t z_bl_end[] asm("_binary_bootloader_bin_z_end");
extern const uint8_t z_tbl_start[] asm("_binary_partition_table_bin_z_start");
extern const uint8_t z_tbl_end[] asm("_binary_partition_table_bin_z_end");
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

uint8_t *payload_bootloader(size_t *len) { return inflate_z(z_bl_start, z_bl_end, len, 0); }
uint8_t *payload_table(size_t *len) { return inflate_z(z_tbl_start, z_tbl_end, len, 0); }
char *payload_boards_json(size_t *len) { return (char *)inflate_z(z_boards_start, z_boards_end, len, 1); }
