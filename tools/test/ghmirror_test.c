// Host unit test: cc -std=c11 -Wall -Wextra -I main -o /tmp/ghmirror_test tools/test/ghmirror_test.c && /tmp/ghmirror_test
#undef NDEBUG
#include <assert.h>
#include "ghmirror.h"

static const char *n(const char *in)
{
    static char b[100];
    strcpy(b, in);
    ghm_normalize(b);
    return b;
}

int main(void)
{
    assert(ghm_valid("") && !ghm_valid(NULL));
    assert(ghm_valid("kkgithub.com") && ghm_valid("bgithub.xyz") && ghm_valid("gh.my-mirror.example"));
    assert(!ghm_valid("kkgithub") && !ghm_valid(".kkgithub.com") && !ghm_valid("kkgithub.com.") && !ghm_valid("a..b"));
    assert(!ghm_valid("https://kkgithub.com/") && !ghm_valid("kkgithub.com/x") && !ghm_valid("KKgithub.com"));
    assert(!ghm_valid("a b.com") && !ghm_valid("a.com:443") && !ghm_valid("-a.com") && !ghm_valid("a-.com") && !ghm_valid("a.-b.com"));
    char big[80];
    memset(big, 'a', sizeof(big));
    big[1] = '.', big[GHM_MAX] = 0;
    assert(!ghm_valid(big));
    big[GHM_MAX - 1] = 0;
    assert(ghm_valid(big));
    assert(!strcmp(n("https://KKGitHub.com/"), "kkgithub.com") && !strcmp(n(" http://bgithub.xyz "), "bgithub.xyz") && !strcmp(n(""), "") && !strcmp(n("HTTP://A.B"), "a.b"));
    char b[200];
    const char *m = "kkgithub.com";
    assert(!strcmp(ghm_url(m, "https://github.com/xyzroe/XZG/releases/latest/download/manifest.json", b, sizeof(b)),
                   "https://kkgithub.com/xyzroe/XZG/releases/latest/download/manifest.json"));
    assert(!strcmp(ghm_url(m, "https://raw.githubusercontent.com/xyzroe/xzg_zigbee_coordinator/ddb", b, sizeof(b)),
                   "https://raw.kkgithub.com/xyzroe/xzg_zigbee_coordinator/ddb"));
    assert(!strcmp(ghm_url(m, "https://api.github.com/repos/xyzroe/XZG/releases?per_page=30", b, sizeof(b)),
                   "https://api.kkgithub.com/repos/xyzroe/XZG/releases?per_page=30"));
    assert(!strcmp(ghm_url(m, "https://release-assets.githubusercontent.com/x?a=1", b, sizeof(b)), "https://release-assets.kkgithub.com/x?a=1"));
    assert(!strcmp(ghm_url(m, "https://objects.githubusercontent.com/x", b, sizeof(b)), "https://objects.kkgithub.com/x"));
    assert(!strcmp(ghm_url(m, "https://codeload.github.com/x", b, sizeof(b)), "https://codeload.kkgithub.com/x"));
    const char *o = "https://example.com/fw.bin";
    assert(ghm_url(m, o, b, sizeof(b)) == o);                                 // not GitHub
    o = "https://github.company.example/x";
    assert(ghm_url(m, o, b, sizeof(b)) == o);                                 // look-alike host
    o = "https://github.com.evil.example/x";
    assert(ghm_url(m, o, b, sizeof(b)) == o);
    o = "https://gist.github.com/x";
    assert(ghm_url(m, o, b, sizeof(b)) == o);                                 // not mapped
    o = "https://kkgithub.com/x";
    assert(ghm_url(m, o, b, sizeof(b)) == o);                                 // already on the mirror
    o = "http://github.com/x";
    assert(ghm_url(m, o, b, sizeof(b)) == o);                                 // https only
    o = "https://github.com/x";
    assert(ghm_url("", o, b, sizeof(b)) == o && ghm_url(NULL, o, b, sizeof(b)) == o);
    assert(ghm_url(m, o, b, 10) == o);                                        // no room: unchanged
    puts("ghmirror_test: all passed");
    return 0;
}
