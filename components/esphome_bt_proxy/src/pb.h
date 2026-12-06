/* Bounded protobuf wire codec (MIT). No malloc. */
#ifndef PB_H
#define PB_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { PB_VARINT = 0, PB_FIXED64 = 1, PB_LEN = 2, PB_FIXED32 = 5 };

/* helpers */
size_t pb_varint_size(uint64_t v);
/* returns bytes written, 0 if cap too small */
size_t pb_put_varint(uint8_t *buf, size_t cap, uint64_t v);
/* returns bytes consumed, 0 if truncated/overlong (>10 bytes) */
size_t pb_get_varint(const uint8_t *buf, size_t len, uint64_t *out);

typedef struct {
    uint8_t *buf;
    size_t cap, len;
    bool overflow;
} pb_writer_t;

void pb_w_init(pb_writer_t *w, uint8_t *buf, size_t cap);
void pb_w_varint(pb_writer_t *w, uint32_t field, uint64_t v);
void pb_w_sint32(pb_writer_t *w, uint32_t field, int32_t v);
void pb_w_sint64(pb_writer_t *w, uint32_t field, int64_t v);
void pb_w_bool(pb_writer_t *w, uint32_t field, bool v);
void pb_w_fixed32(pb_writer_t *w, uint32_t field, uint32_t v);
void pb_w_fixed64(pb_writer_t *w, uint32_t field, uint64_t v);
void pb_w_float(pb_writer_t *w, uint32_t field, float v);
void pb_w_bytes(pb_writer_t *w, uint32_t field, const void *p, size_t n);
void pb_w_string(pb_writer_t *w, uint32_t field, const char *s);
/* nested message: size must be < 16384 */
size_t pb_w_begin(pb_writer_t *w, uint32_t field);
void pb_w_end(pb_writer_t *w, size_t mark);

typedef struct {
    const uint8_t *buf;
    size_t len, pos;
    bool error;
} pb_reader_t;

void pb_r_init(pb_reader_t *r, const uint8_t *buf, size_t len);
/* false at end of input or on error (check r->error) */
bool pb_r_next(pb_reader_t *r, uint32_t *field, uint32_t *wiretype);
uint64_t pb_r_varint(pb_reader_t *r);
uint32_t pb_r_fixed32(pb_reader_t *r);
uint64_t pb_r_fixed64(pb_reader_t *r);
bool pb_r_bytes(pb_reader_t *r, const uint8_t **p, size_t *n);
void pb_r_skip(pb_reader_t *r, uint32_t wiretype);

#ifdef __cplusplus
}
#endif
#endif
