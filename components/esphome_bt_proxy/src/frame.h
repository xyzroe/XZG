/* Plaintext API framing codec (MIT). Transport-agnostic, no malloc.
 * Wire: [0x00][varint body_len][varint type][body]. */
#ifndef FRAME_H
#define FRAME_H
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Byte-stream I/O below the codec (socket, or a Noise layer later).
 * Return bytes sent/received, <0 on error. */
typedef struct {
    int (*send)(void *ctx, const uint8_t *buf, size_t len);
    int (*recv)(void *ctx, uint8_t *buf, size_t len);
} frame_io_t;

typedef enum {
    FRAME_RX_PREFIX = 0,
    FRAME_RX_LEN,
    FRAME_RX_TYPE,
    FRAME_RX_BODY,
    FRAME_RX_READY, /* a frame is available; call frame_rx_next() */
    FRAME_RX_ERROR
} frame_rx_state_t;

typedef enum {
    FRAME_OK = 0,
    FRAME_ERR_PREFIX = -1,
    FRAME_ERR_OVERSIZE = -2,
    FRAME_ERR_VARINT = -3,
    FRAME_ERR_CAP = -4
} frame_err_t;

typedef struct {
    uint8_t *buf; /* caller-provided body buffer */
    size_t cap;   /* buffer capacity */
    size_t max_body; /* <= cap */
    frame_rx_state_t state;
    int err;
    uint32_t acc;  /* varint accumulator */
    uint8_t shift;
    uint32_t body_len;
    uint32_t type;
    size_t got;
} frame_rx_t;

typedef struct {
    uint16_t type;
    const uint8_t *body;
    size_t len;
} frame_t;

/* max_body is clamped to cap */
void frame_rx_init(frame_rx_t *rx, uint8_t *buf, size_t cap, size_t max_body);

/* Consume bytes; stops right after a complete frame (state READY) or on error.
 * Returns bytes consumed (may be < len when READY), or <0 frame_err_t on error. */
int frame_rx_feed(frame_rx_t *rx, const uint8_t *p, size_t len);

/* If READY, fill *f (body valid until next feed/next) and return 1; else 0. */
int frame_rx_get(const frame_rx_t *rx, frame_t *f);

/* Release the READY frame and start the next one. */
void frame_rx_next(frame_rx_t *rx);

/* Feed everything, calling cb for each frame. Returns 0 or <0 error. */
typedef void (*frame_cb_t)(void *ctx, const frame_t *f);
int frame_rx_feed_all(frame_rx_t *rx, const uint8_t *p, size_t len, frame_cb_t cb, void *ctx);

/* Plaintext writer: returns total bytes, or 0 if out is too small / type > 65535. */
size_t frame_write_plain(uint16_t type, const uint8_t *body, size_t len, uint8_t *out, size_t cap);

#ifdef __cplusplus
}
#endif
#endif
