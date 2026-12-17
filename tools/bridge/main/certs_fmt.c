#include "certs_fmt.h"
#include <string.h>

int certs_copy_valid(const uint8_t *c, certs_sha_fn sha)
{
    struct certs_hdr h;
    uint8_t d[32];
    memcpy(&h, c, sizeof h);
    if (h.magic != CERTS_MAGIC || h.ver != CERTS_VER || h.hdr_len != CERTS_HDR || h.seq == 0xFFFFFFFFu) return 0;
    if (h.len < 2 || h.len > CERTS_MAX_DATA || c[CERTS_HDR + h.len - 1] != 0) return 0;
    sha(c + CERTS_HDR, h.len, d);
    return !memcmp(d, h.sha256, 32);
}

int certs_pick(const uint8_t *a, const uint8_t *b, certs_sha_fn sha)
{
    int va = certs_copy_valid(a, sha), vb = certs_copy_valid(b, sha);
    if (va && vb) {
        uint32_t sa, sb;
        memcpy(&sa, a + 8, 4);
        memcpy(&sb, b + 8, 4);
        return sb > sa ? 1 : 0;
    }
    return va ? 0 : vb ? 1 : -1;
}
