// host test: certs partition format (mkcerts.py output) + PEM roots parse (OpenSSL as the host X.509 parser)
#include "certs_fmt.h"
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <openssl/sha.h>
#include <openssl/pem.h>
#include <openssl/x509.h>

static void sha(const uint8_t *d, size_t n, uint8_t o[32]) { SHA256(d, n, o); }
static uint8_t img[2 * CERTS_COPY];

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    FILE *f = fopen(argv[1], "rb");
    assert(f && fread(img, 1, sizeof img, f) == sizeof img);
    fclose(f);
    uint8_t *a = img, *b = img + CERTS_COPY;
    assert(certs_pick(a, b, sha) == 0);                    /* both valid, equal seq -> A */
    b[8]++;  /* B seq+1 without re-hash: header not covered by SHA -> B wins */
    assert(certs_pick(a, b, sha) == 1);
    b[CERTS_HDR + 40] ^= 1;                                /* corrupt B payload -> A */
    assert(certs_pick(a, b, sha) == 0);
    a[0] = 0xFF;                                           /* A erased too -> none */
    assert(certs_pick(a, b, sha) == -1);
    b[CERTS_HDR + 40] ^= 1; a[0] = 0x58;
    /* parse every root of the active copy */
    BIO *bio = BIO_new_mem_buf(a + CERTS_HDR, -1);
    int n = 0; X509 *x;
    while ((x = PEM_read_bio_X509(bio, NULL, NULL, NULL))) {
        char cn[128];
        X509_NAME_get_text_by_NID(X509_get_subject_name(x), NID_commonName, cn, sizeof cn);
        printf("root %d: %s\n", ++n, cn);
        X509_free(x);
    }
    BIO_free(bio);
    assert(n >= 1);
    printf("test_certs: OK (%d roots)\n", n);
    return 0;
}
