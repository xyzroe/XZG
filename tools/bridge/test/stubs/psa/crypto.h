#pragma once
#include <openssl/evp.h>
typedef int psa_status_t;
typedef struct { EVP_MD_CTX *c; } psa_hash_operation_t;
#define PSA_HASH_OPERATION_INIT {0}
#define PSA_ALG_SHA_256 1
#define PSA_SUCCESS 0
static inline psa_status_t psa_hash_setup(psa_hash_operation_t *o, int a) { (void)a; o->c = EVP_MD_CTX_new(); return !EVP_DigestInit_ex(o->c, EVP_sha256(), 0); }
static inline psa_status_t psa_hash_update(psa_hash_operation_t *o, const void *d, size_t n) { return !EVP_DigestUpdate(o->c, d, n); }
static inline psa_status_t psa_hash_abort(psa_hash_operation_t *o) { EVP_MD_CTX_free(o->c); o->c = 0; return 0; }
static inline psa_status_t psa_hash_finish(psa_hash_operation_t *o, uint8_t *d, size_t max, size_t *l)
{ unsigned n = 0; (void)max; int r = !EVP_DigestFinal_ex(o->c, d, &n); *l = n; psa_hash_abort(o); return r; }
