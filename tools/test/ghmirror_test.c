// Host unit test: cc -std=c11 -Wall -Wextra -I main -o /tmp/ghmirror_test tools/test/ghmirror_test.c && /tmp/ghmirror_test
#undef NDEBUG
#include <assert.h>
#include "ghmirror.h"

int main(void)
{
    assert(ghm_valid("") && !ghm_valid(NULL));
    assert(ghm_valid("https://ghproxy.example/") && ghm_valid("https://example.com/gh/"));
    assert(!ghm_valid("http://ghproxy.example/") && !ghm_valid("https://ghproxy.example") && !ghm_valid("https:///x/"));
    assert(!ghm_valid("https://a b.example/") && !ghm_valid("https://x.example/?u=") && !ghm_valid("https://x.example/\"/"));
    assert(!ghm_valid("ftp://x.example/") && !ghm_valid("https://x/") && ghm_valid("https://a.b/"));
    char big[80];
    memset(big, 'a', sizeof(big));
    memcpy(big, "https://", 8);
    big[GHM_MAX - 1] = '/', big[GHM_MAX] = 0;
    assert(!ghm_valid(big));
    big[GHM_MAX - 2] = '/', big[GHM_MAX - 1] = 0;
    assert(ghm_valid(big));
    char b[200];
    const char *m = "https://p.example/";
    assert(!strcmp(ghm_url(m, "https://github.com/xyzroe/XZG/releases/latest/download/manifest.json", b, sizeof(b)),
                   "https://p.example/https://github.com/xyzroe/XZG/releases/latest/download/manifest.json"));
    assert(!strcmp(ghm_url(m, "https://raw.githubusercontent.com/xyzroe/xzg_zigbee_coordinator/ddb", b, sizeof(b)),
                   "https://p.example/https://raw.githubusercontent.com/xyzroe/xzg_zigbee_coordinator/ddb"));
    assert(ghm_url(m, "https://objects.githubusercontent.com/x", b, sizeof(b)) == b);
    assert(ghm_url(m, "https://release-assets.githubusercontent.com/x", b, sizeof(b)) == b);
    const char *o = "https://example.com/fw.bin";
    assert(ghm_url(m, o, b, sizeof(b)) == o);                                 // not GitHub
    o = "https://github.company.example/x";
    assert(ghm_url(m, o, b, sizeof(b)) == o);                                 // look-alike host
    o = "https://p.example/https://github.com/x";
    assert(ghm_url(m, o, b, sizeof(b)) == o);                                 // already through the mirror
    o = "https://github.com/x";
    assert(ghm_url("", o, b, sizeof(b)) == o && ghm_url(NULL, o, b, sizeof(b)) == o);
    assert(ghm_url(m, o, b, 10) == o);                                        // no room: unchanged
    puts("ghmirror_test: all passed");
    return 0;
}
