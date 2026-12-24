// certs partition format (shared by both profiles; pure C, host-testable). Plan v3 section 7.
// 16 KB data partition (subtype 0x40) = two 8 KB copies A@0 / B@0x2000. Valid copy with the highest seq wins.
#pragma once
#include <stdint.h>
#include <stddef.h>

#define CERTS_MAGIC    0x43475A58u   /* "XZGC" little-endian */
#define CERTS_VER      1
#define CERTS_COPY     0x2000u
#define CERTS_HDR      48u
#define CERTS_MAX_DATA (CERTS_COPY - CERTS_HDR)

struct certs_hdr {          /* little-endian, 48 bytes */
    uint32_t magic;
    uint16_t ver, hdr_len;
    uint32_t seq;           /* bumped on every update; 0xFFFFFFFF = erased */
    uint32_t len;           /* payload bytes: NUL-terminated PEM roots */
    uint8_t sha256[32];     /* of the payload */
};
_Static_assert(sizeof(struct certs_hdr) == CERTS_HDR, "certs header size");

typedef void (*certs_sha_fn)(const uint8_t *d, size_t n, uint8_t out[32]);

/* 1 if the copy (CERTS_COPY bytes) is valid: magic, ver, sizes, PEM NUL-terminated, SHA-256 matches */
int certs_copy_valid(const uint8_t *copy, certs_sha_fn sha);
/* picks the copy to use: 0 = A, 1 = B, -1 = none valid */
int certs_pick(const uint8_t *a, const uint8_t *b, certs_sha_fn sha);
