/* Noise_NNpsk0_25519_ChaChaPoly_SHA256 responder for the ESPHome native API.
 * No malloc. Crypto backend is pluggable (noise_crypto_t).
 *   -DNOISE_BACKEND_PSA      production backend (mbedTLS 4 / PSA API, IDF v6.1.1)
 *   -DNOISE_BACKEND_OPENSSL  host test backend (libcrypto)
 */
#ifndef NOISE_H
#define NOISE_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    int (*x25519_keygen)(uint8_t priv[32], uint8_t pub[32]);
    int (*x25519_dh)(const uint8_t priv[32], const uint8_t peer_pub[32], uint8_t out[32]);
    /* out = ciphertext(len) || tag(16); nonce is 12 bytes */
    int (*aead_encrypt)(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *ad, size_t ad_len,
                        const uint8_t *in, size_t len, uint8_t *out);
    /* in = ciphertext(len) || tag(16); returns 0 on success */
    int (*aead_decrypt)(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *ad, size_t ad_len,
                        const uint8_t *in, size_t len, uint8_t *out);
    int (*sha256)(const uint8_t *in, size_t len, uint8_t out[32]);
    int (*hmac_sha256)(const uint8_t *key, size_t key_len, const uint8_t *data, size_t len, uint8_t out[32]);
} noise_crypto_t;

#ifdef NOISE_BACKEND_PSA
extern const noise_crypto_t noise_crypto_psa;
#endif
#ifdef NOISE_BACKEND_OPENSSL
extern const noise_crypto_t noise_crypto_openssl;
#endif

#define NOISE_TAG_LEN 16
#define NOISE_MAX_BODY 1024 /* max protobuf body per data frame accepted/produced by this layer */

typedef struct {
    uint8_t k[32];
    uint64_t n;
} noise_cipher_t;

typedef struct {
    const noise_crypto_t *c;
    uint8_t psk[32];
    uint8_t h[32], ck[32], k[32];
    int has_key;
    uint8_t e_priv[32], e_pub[32];
    int ready;            /* handshake complete */
    noise_cipher_t rx, tx; /* rx: client->server, tx: server->client */
} noise_t;

enum { NOISE_OK = 0, NOISE_ERR_ARG = -1, NOISE_ERR_CRYPTO = -2, NOISE_ERR_HANDSHAKE = -3, NOISE_ERR_DECRYPT = -4, NOISE_ERR_SPACE = -5 };

void noise_session_init(noise_t *n, const noise_crypto_t *c, const uint8_t psk[32]);

/* Server hello frame: 01 len16 | 01 name\0 mac\0. Returns frame length or <0. */
int noise_server_hello(const noise_t *n, const char *name, const char *mac, uint8_t *out, size_t cap);

/* payload = bytes after the 3-byte frame header of the client's handshake frame (00 + 48 bytes).
 * Writes a complete reply frame (01 len16 00 msg2, or an error frame 01 len16 01 "text") to out.
 * Returns reply frame length (>0), or <0 only if out is too small. *err = 0 on success, else a NOISE_ERR_*
 * (an error frame was written; caller sends it and closes). */
int noise_handshake(noise_t *n, const uint8_t *payload, size_t len, uint8_t *out, size_t cap, int *err);
int noise_ready(const noise_t *n);

/* Data frame: 01 size16 | AEAD({type16,len16,body}). Returns frame length or <0. */
int noise_encrypt_frame(noise_t *n, uint16_t type, const uint8_t *body, size_t blen, uint8_t *out, size_t cap);
/* payload = bytes after the 3-byte header (size bytes). body_out gets the protobuf body. */
int noise_decrypt_frame(noise_t *n, const uint8_t *payload, size_t len, uint16_t *type, uint8_t *body_out,
                        size_t cap, size_t *blen);

#endif
