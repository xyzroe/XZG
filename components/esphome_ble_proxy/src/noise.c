#include "noise.h"
#include <string.h>

static const char PROTO_NAME[] = "Noise_NNpsk0_25519_ChaChaPoly_SHA256";
static const uint8_t PROLOGUE[14] = {'N','o','i','s','e','A','P','I','I','n','i','t',0,0};

static void mk_nonce(uint8_t nonce[12], uint64_t n) {
    memset(nonce, 0, 4);
    for (int i = 0; i < 8; i++) nonce[4 + i] = (uint8_t)(n >> (8 * i));
}

static int hash2(const noise_t *s, const uint8_t *a, size_t al, const uint8_t *b, size_t bl, uint8_t out[32]) {
    uint8_t buf[32 + 128];
    if (al + bl > sizeof buf) return NOISE_ERR_SPACE;
    memcpy(buf, a, al);
    if (bl) memcpy(buf + al, b, bl);
    return s->c->sha256(buf, al + bl, out);
}
static int mix_hash(noise_t *s, const uint8_t *d, size_t l) { return hash2(s, s->h, 32, d, l, s->h); }

/* HKDF per Noise spec: outputs 2 or 3 x 32 bytes */
static int hkdf(const noise_t *s, const uint8_t ck[32], const uint8_t *ikm, size_t il, uint8_t *o1, uint8_t *o2, uint8_t *o3) {
    uint8_t tmp[32], buf[33];
    if (s->c->hmac_sha256(ck, 32, ikm, il, tmp)) return NOISE_ERR_CRYPTO;
    buf[0] = 1;
    if (s->c->hmac_sha256(tmp, 32, buf, 1, o1)) return NOISE_ERR_CRYPTO;
    memcpy(buf, o1, 32); buf[32] = 2;
    if (s->c->hmac_sha256(tmp, 32, buf, 33, o2)) return NOISE_ERR_CRYPTO;
    if (o3) {
        memcpy(buf, o2, 32); buf[32] = 3;
        if (s->c->hmac_sha256(tmp, 32, buf, 33, o3)) return NOISE_ERR_CRYPTO;
    }
    return 0;
}
static int mix_key(noise_t *s, const uint8_t *ikm, size_t il) {
    uint8_t ck[32], k[32];
    if (hkdf(s, s->ck, ikm, il, ck, k, NULL)) return NOISE_ERR_CRYPTO;
    memcpy(s->ck, ck, 32); memcpy(s->k, k, 32); s->has_key = 1;
    return 0;
}
static int mix_key_and_hash(noise_t *s, const uint8_t *ikm, size_t il) {
    uint8_t ck[32], th[32], k[32];
    if (hkdf(s, s->ck, ikm, il, ck, th, k)) return NOISE_ERR_CRYPTO;
    memcpy(s->ck, ck, 32);
    if (mix_hash(s, th, 32)) return NOISE_ERR_CRYPTO;
    memcpy(s->k, k, 32); s->has_key = 1;
    return 0;
}

void noise_session_init(noise_t *n, const noise_crypto_t *c, const uint8_t psk[32]) {
    memset(n, 0, sizeof *n);
    n->c = c;
    memcpy(n->psk, psk, 32);
    /* name is 36 bytes > 32 -> h = HASH(name) */
    c->sha256((const uint8_t *)PROTO_NAME, sizeof PROTO_NAME - 1, n->h);
    memcpy(n->ck, n->h, 32);
    mix_hash(n, PROLOGUE, sizeof PROLOGUE);
}

static int put_frame(uint8_t *out, size_t cap, size_t plen, const uint8_t **dst) {
    if (cap < 3 + plen || plen > 0xFFFF) return NOISE_ERR_SPACE;
    out[0] = 1; out[1] = (uint8_t)(plen >> 8); out[2] = (uint8_t)plen;
    *dst = out + 3;
    return 0;
}

int noise_server_hello(const noise_t *n, const char *name, const char *mac, uint8_t *out, size_t cap) {
    (void)n;
    size_t nl = strlen(name), ml = strlen(mac), plen = 1 + nl + 1 + ml + 1;
    const uint8_t *d;
    if (put_frame(out, cap, plen, &d)) return NOISE_ERR_SPACE;
    uint8_t *p = (uint8_t *)d;
    *p++ = 1;
    memcpy(p, name, nl); p += nl; *p++ = 0;
    memcpy(p, mac, ml); p += ml; *p = 0;
    return (int)(3 + plen);
}

static int err_frame(uint8_t *out, size_t cap, const char *txt) {
    size_t tl = strlen(txt);
    const uint8_t *d;
    if (put_frame(out, cap, 1 + tl, &d)) return NOISE_ERR_SPACE;
    uint8_t *p = (uint8_t *)d;
    p[0] = 1; memcpy(p + 1, txt, tl);
    return (int)(3 + 1 + tl);
}

int noise_handshake(noise_t *n, const uint8_t *pl, size_t len, uint8_t *out, size_t cap, int *err) {
    uint8_t re[32], dh[32], tag_plain[1], ct[NOISE_TAG_LEN], nonce[12];
    int e = NOISE_ERR_HANDSHAKE, r;
    const char *msg = "Handshake error";
    *err = 0;
    if (n->ready) { *err = e; return err_frame(out, cap, msg); }
    if (len < 1 || pl[0] != 0) { msg = "Bad handshake error byte"; goto fail; }
    if (len != 1 + 32 + NOISE_TAG_LEN) { msg = "Bad handshake packet len"; goto fail; }
    pl++;
    memcpy(re, pl, 32);
    /* -> psk, e */
    if (mix_key_and_hash(n, n->psk, 32)) { e = NOISE_ERR_CRYPTO; goto fail; }
    if (mix_hash(n, re, 32) || mix_key(n, re, 32)) { e = NOISE_ERR_CRYPTO; goto fail; }
    mk_nonce(nonce, 0);
    if (n->c->aead_decrypt(n->k, nonce, n->h, 32, pl + 32, 0, tag_plain)) { msg = "Handshake MAC failure"; goto fail; }
    if (mix_hash(n, pl + 32, NOISE_TAG_LEN)) { e = NOISE_ERR_CRYPTO; goto fail; }
    /* <- e, ee */
    if (n->c->x25519_keygen(n->e_priv, n->e_pub)) { e = NOISE_ERR_CRYPTO; goto fail; }
    if (mix_hash(n, n->e_pub, 32) || mix_key(n, n->e_pub, 32)) { e = NOISE_ERR_CRYPTO; goto fail; }
    if (n->c->x25519_dh(n->e_priv, re, dh) || mix_key(n, dh, 32)) { e = NOISE_ERR_CRYPTO; goto fail; }
    mk_nonce(nonce, 0);
    if (n->c->aead_encrypt(n->k, nonce, n->h, 32, tag_plain, 0, ct)) { e = NOISE_ERR_CRYPTO; goto fail; }
    if (mix_hash(n, ct, NOISE_TAG_LEN)) { e = NOISE_ERR_CRYPTO; goto fail; }
    {
        const uint8_t *d;
        if (put_frame(out, cap, 1 + 32 + NOISE_TAG_LEN, &d)) { *err = NOISE_ERR_SPACE; return NOISE_ERR_SPACE; }
        uint8_t *p = (uint8_t *)d;
        p[0] = 0; memcpy(p + 1, n->e_pub, 32); memcpy(p + 33, ct, NOISE_TAG_LEN);
    }
    /* split: c1 initiator->responder (rx for us), c2 responder->initiator (tx) */
    if (hkdf(n, n->ck, NULL, 0, n->rx.k, n->tx.k, NULL)) { e = NOISE_ERR_CRYPTO; goto fail; }
    n->rx.n = n->tx.n = 0;
    n->ready = 1;
    memset(n->e_priv, 0, 32); memset(n->k, 0, 32); memset(n->psk, 0, 32);
    return 3 + 1 + 32 + NOISE_TAG_LEN;
fail:
    *err = e;
    r = err_frame(out, cap, msg);
    return r;
}

int noise_ready(const noise_t *n) { return n->ready; }

int noise_encrypt_frame(noise_t *n, uint16_t type, const uint8_t *body, size_t blen, uint8_t *out, size_t cap) {
    uint8_t nonce[12];
    uint8_t plain[4 + NOISE_MAX_BODY];
    if (!n->ready || blen > NOISE_MAX_BODY) return NOISE_ERR_ARG;
    size_t sz = 4 + blen + NOISE_TAG_LEN;
    if (cap < 3 + sz) return NOISE_ERR_SPACE;
    plain[0] = type >> 8; plain[1] = (uint8_t)type; plain[2] = blen >> 8; plain[3] = (uint8_t)blen;
    if (blen) memcpy(plain + 4, body, blen);
    mk_nonce(nonce, n->tx.n);
    if (n->c->aead_encrypt(n->tx.k, nonce, NULL, 0, plain, 4 + blen, out + 3)) return NOISE_ERR_CRYPTO;
    n->tx.n++;
    out[0] = 1; out[1] = sz >> 8; out[2] = (uint8_t)sz;
    return (int)(3 + sz);
}

int noise_decrypt_frame(noise_t *n, const uint8_t *pl, size_t len, uint16_t *type, uint8_t *body_out, size_t cap, size_t *blen) {
    uint8_t nonce[12], plain[4 + NOISE_MAX_BODY];
    if (!n->ready) return NOISE_ERR_ARG;
    if (len < 4 + NOISE_TAG_LEN || len - NOISE_TAG_LEN > sizeof plain) return NOISE_ERR_DECRYPT;
    size_t pn = len - NOISE_TAG_LEN;
    mk_nonce(nonce, n->rx.n);
    if (n->c->aead_decrypt(n->rx.k, nonce, NULL, 0, pl, pn, plain)) return NOISE_ERR_DECRYPT;
    n->rx.n++;
    size_t dl = ((size_t)plain[2] << 8) | plain[3];
    if (dl > pn - 4) return NOISE_ERR_DECRYPT;
    if (dl > cap) return NOISE_ERR_SPACE;
    *type = (uint16_t)((plain[0] << 8) | plain[1]);
    memcpy(body_out, plain + 4, dl);
    *blen = dl;
    return NOISE_OK;
}

/* ---------------- backends ---------------- */
#ifdef NOISE_BACKEND_OPENSSL
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/sha.h>

static int o_keygen(uint8_t priv[32], uint8_t pub[32]) {
    if (RAND_bytes(priv, 32) != 1) return -1;
    EVP_PKEY *k = EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, NULL, priv, 32);
    size_t l = 32;
    int r = !k || EVP_PKEY_get_raw_public_key(k, pub, &l) != 1;
    EVP_PKEY_free(k);
    return r;
}
static int o_dh(const uint8_t priv[32], const uint8_t peer[32], uint8_t out[32]) {
    EVP_PKEY *a = EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, NULL, priv, 32);
    EVP_PKEY *b = EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, NULL, peer, 32);
    EVP_PKEY_CTX *c = a ? EVP_PKEY_CTX_new(a, NULL) : NULL;
    size_t l = 32;
    int r = 1;
    if (a && b && c && EVP_PKEY_derive_init(c) == 1 && EVP_PKEY_derive_set_peer(c, b) == 1 &&
        EVP_PKEY_derive(c, out, &l) == 1 && l == 32) r = 0;
    EVP_PKEY_CTX_free(c); EVP_PKEY_free(a); EVP_PKEY_free(b);
    return r;
}
static int o_aead(int enc, const uint8_t key[32], const uint8_t nonce[12], const uint8_t *ad, size_t adl,
                  const uint8_t *in, size_t len, uint8_t *out) {
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    int l, ok = 0;
    if (!c) return -1;
    if (EVP_CipherInit_ex(c, EVP_chacha20_poly1305(), NULL, NULL, NULL, enc) != 1) goto done;
    if (EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_AEAD_SET_IVLEN, 12, NULL) != 1) goto done;
    if (EVP_CipherInit_ex(c, NULL, NULL, key, nonce, enc) != 1) goto done;
    if (!enc && EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_AEAD_SET_TAG, 16, (void *)(in + len)) != 1) goto done;
    if (adl && EVP_CipherUpdate(c, NULL, &l, ad, (int)adl) != 1) goto done;
    if (len && EVP_CipherUpdate(c, out, &l, in, (int)len) != 1) goto done;
    if (EVP_CipherFinal_ex(c, out + len, &l) != 1) goto done;
    if (enc && EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_AEAD_GET_TAG, 16, out + len) != 1) goto done;
    ok = 1;
done:
    EVP_CIPHER_CTX_free(c);
    return ok ? 0 : -1;
}
static int o_enc(const uint8_t k[32], const uint8_t n[12], const uint8_t *ad, size_t al, const uint8_t *in, size_t l, uint8_t *out) { return o_aead(1, k, n, ad, al, in, l, out); }
static int o_dec(const uint8_t k[32], const uint8_t n[12], const uint8_t *ad, size_t al, const uint8_t *in, size_t l, uint8_t *out) { return o_aead(0, k, n, ad, al, in, l, out); }
static int o_sha(const uint8_t *in, size_t l, uint8_t out[32]) { return SHA256(in, l, out) ? 0 : -1; }
static int o_hmac(const uint8_t *k, size_t kl, const uint8_t *d, size_t l, uint8_t out[32]) {
    unsigned int ol = 32;
    return HMAC(EVP_sha256(), k, (int)kl, d, l, out, &ol) ? 0 : -1;
}
const noise_crypto_t noise_crypto_openssl = {o_keygen, o_dh, o_enc, o_dec, o_sha, o_hmac};
#endif

#ifdef NOISE_BACKEND_PSA
#include "psa/crypto.h"

static int p_keygen(uint8_t priv[32], uint8_t pub[32]) {
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
    psa_key_id_t id;
    size_t l;
    int r = -1;
    psa_set_key_type(&a, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_MONTGOMERY));
    psa_set_key_bits(&a, 255);
    psa_set_key_usage_flags(&a, PSA_KEY_USAGE_EXPORT);
    psa_set_key_algorithm(&a, PSA_ALG_ECDH);
    if (psa_generate_key(&a, &id) != PSA_SUCCESS) return -1;
    if (psa_export_key(id, priv, 32, &l) == PSA_SUCCESS && l == 32 &&
        psa_export_public_key(id, pub, 32, &l) == PSA_SUCCESS && l == 32) r = 0;
    psa_destroy_key(id);
    return r;
}
static int p_dh(const uint8_t priv[32], const uint8_t peer[32], uint8_t out[32]) {
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
    psa_key_id_t id;
    size_t l;
    psa_set_key_type(&a, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_MONTGOMERY));
    psa_set_key_bits(&a, 255);
    psa_set_key_usage_flags(&a, PSA_KEY_USAGE_DERIVE);
    psa_set_key_algorithm(&a, PSA_ALG_ECDH);
    if (psa_import_key(&a, priv, 32, &id) != PSA_SUCCESS) return -1;
    psa_status_t s = psa_raw_key_agreement(PSA_ALG_ECDH, id, peer, 32, out, 32, &l);
    psa_destroy_key(id);
    return (s == PSA_SUCCESS && l == 32) ? 0 : -1;
}
static int p_aead(int enc, const uint8_t key[32], const uint8_t nonce[12], const uint8_t *ad, size_t adl,
                  const uint8_t *in, size_t len, uint8_t *out) {
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
    psa_key_id_t id;
    size_t l;
    psa_set_key_type(&a, PSA_KEY_TYPE_CHACHA20);
    psa_set_key_bits(&a, 256);
    psa_set_key_usage_flags(&a, enc ? PSA_KEY_USAGE_ENCRYPT : PSA_KEY_USAGE_DECRYPT);
    psa_set_key_algorithm(&a, PSA_ALG_CHACHA20_POLY1305);
    if (psa_import_key(&a, key, 32, &id) != PSA_SUCCESS) return -1;
    psa_status_t s = enc ? psa_aead_encrypt(id, PSA_ALG_CHACHA20_POLY1305, nonce, 12, ad, adl, in, len, out, len + 16, &l)
                         : psa_aead_decrypt(id, PSA_ALG_CHACHA20_POLY1305, nonce, 12, ad, adl, in, len + 16, out, len, &l);
    psa_destroy_key(id);
    return s == PSA_SUCCESS ? 0 : -1;
}
static int p_enc(const uint8_t k[32], const uint8_t n[12], const uint8_t *ad, size_t al, const uint8_t *in, size_t l, uint8_t *out) { return p_aead(1, k, n, ad, al, in, l, out); }
static int p_dec(const uint8_t k[32], const uint8_t n[12], const uint8_t *ad, size_t al, const uint8_t *in, size_t l, uint8_t *out) { return p_aead(0, k, n, ad, al, in, l, out); }
static int p_sha(const uint8_t *in, size_t l, uint8_t out[32]) {
    size_t ol;
    return psa_hash_compute(PSA_ALG_SHA_256, in, l, out, 32, &ol) == PSA_SUCCESS ? 0 : -1;
}
static int p_hmac(const uint8_t *k, size_t kl, const uint8_t *d, size_t l, uint8_t out[32]) {
    psa_key_attributes_t a = PSA_KEY_ATTRIBUTES_INIT;
    psa_key_id_t id;
    size_t ol;
    psa_set_key_type(&a, PSA_KEY_TYPE_HMAC);
    psa_set_key_bits(&a, kl * 8);
    psa_set_key_usage_flags(&a, PSA_KEY_USAGE_SIGN_MESSAGE);
    psa_set_key_algorithm(&a, PSA_ALG_HMAC(PSA_ALG_SHA_256));
    if (psa_import_key(&a, k, kl, &id) != PSA_SUCCESS) return -1;
    psa_status_t s = psa_mac_compute(id, PSA_ALG_HMAC(PSA_ALG_SHA_256), d, l, out, 32, &ol);
    psa_destroy_key(id);
    return s == PSA_SUCCESS ? 0 : -1;
}
const noise_crypto_t noise_crypto_psa = {p_keygen, p_dh, p_enc, p_dec, p_sha, p_hmac};
#endif
