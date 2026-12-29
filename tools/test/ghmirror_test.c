// Host unit test: cc -std=c11 -Wall -Wextra -I main -o /tmp/ghmirror_test tools/test/ghmirror_test.c && /tmp/ghmirror_test
#undef NDEBUG
#include <assert.h>
#include "ghmirror.h"

static const char *n(const char *in, bool px)
{
    static char b[100];
    ghm_normalize(in, px, b, sizeof(b));
    return b;
}

int main(void)
{
    assert(ghm_valid("") && !ghm_valid(NULL));
    assert(ghm_valid("kkgithub.com") && ghm_valid("bgithub.xyz") && ghm_valid("gh.my-mirror.example"));
    assert(!ghm_valid("kkgithub") && !ghm_valid(".kkgithub.com") && !ghm_valid("kkgithub.com.") && !ghm_valid("a..b"));
    assert(!ghm_valid("kkgithub.com/x") && !ghm_valid("KKgithub.com"));
    assert(!ghm_valid("a b.com") && !ghm_valid("a.com:443") && !ghm_valid("-a.com") && !ghm_valid("a-.com") && !ghm_valid("a.-b.com"));
    char big[GHM_MAX + 20];
    memset(big, 'a', sizeof(big));
    big[1] = '.', big[GHM_MAX] = 0;
    assert(!ghm_valid(big));
    big[GHM_MAX - 1] = 0;
    assert(ghm_valid(big));
    assert(!strcmp(n("https://KKGitHub.com/", 0), "kkgithub.com") && !strcmp(n(" HTTPS://bgithub.xyz ", 0), "bgithub.xyz") && !strcmp(n("", 0), ""));
    assert(!ghm_valid(n("http://bgithub.xyz", 0)) && !ghm_valid(n("kkgithub.com/x", 0)));
    // prefix style
    assert(!strcmp(n("gh-proxy.com", 1), "https://gh-proxy.com/") && !strcmp(n(" HTTPS://GhProxy.NET ", 1), "https://ghproxy.net/"));
    assert(!strcmp(n("https://Ex.org/Gh/", 1), "https://ex.org/Gh/") && !strcmp(n("ex.org/gh//", 1), "https://ex.org/gh/") && !strcmp(n(" ", 1), ""));
    assert(!ghm_valid(n("http://gh-proxy.com", 1)) && !ghm_valid(n("gh-proxy", 1)) && !ghm_valid(n("ex.org/a b", 1)));
    assert(ghm_valid("https://gh-proxy.com/") && ghm_valid("https://ex.org/gh/") && !ghm_valid("https://gh-proxy.com"));
    assert(!ghm_valid("https://ex.org:8443/") && !ghm_valid("https://ex.org/a?b/") && !ghm_valid("https://ex.org//") && !ghm_valid("https:///"));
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
    const char *p = "https://gh-proxy.com/";
    assert(!strcmp(ghm_url(p, "https://github.com/xyzroe/XZG/releases/latest/download/manifest.json", b, sizeof(b)),
                   "https://gh-proxy.com/https://github.com/xyzroe/XZG/releases/latest/download/manifest.json"));
    assert(!strcmp(ghm_url(p, "https://api.github.com/repos/xyzroe/XZG/releases?per_page=30", b, sizeof(b)),
                   "https://gh-proxy.com/https://api.github.com/repos/xyzroe/XZG/releases?per_page=30"));
    assert(!strcmp(ghm_url(p, "https://release-assets.githubusercontent.com/x?a=1", b, sizeof(b)),
                   "https://gh-proxy.com/https://release-assets.githubusercontent.com/x?a=1"));
    o = "https://gh-proxy.com/https://release-assets.githubusercontent.com/x"; // a redirect the proxy already rewrote
    assert(ghm_url(p, o, b, sizeof(b)) == o);
    o = "https://example.com/fw.bin";
    assert(ghm_url(p, o, b, sizeof(b)) == o);
    o = "https://github.com.evil.example/x";
    assert(ghm_url(p, o, b, sizeof(b)) == o);
    o = "https://github.com/x";
    assert(ghm_url(p, o, b, 30) == o);                                        // no room: unchanged
    // the URL esp_http_client_get_url gives after a redirect carries ":443"
    char u1[] = "https://github.com:443/x/releases/download/1/a.bin", u2[] = "https://raw.githubusercontent.com:443?x",
         u3[] = "https://h.com:8443/x", u4[] = "https://h.com/p:443/x", u5[] = "http://github.com:443/x";
    ghm_drop_443(u1), ghm_drop_443(u2), ghm_drop_443(u3), ghm_drop_443(u4), ghm_drop_443(u5);
    assert(!strcmp(u1, "https://github.com/x/releases/download/1/a.bin") && !strcmp(u2, "https://raw.githubusercontent.com?x"));
    assert(!strcmp(u3, "https://h.com:8443/x") && !strcmp(u4, "https://h.com/p:443/x") && !strcmp(u5, "http://github.com:443/x"));
    assert(!strcmp(ghm_url("kkgithub.com", u1, b, sizeof(b)), "https://kkgithub.com/x/releases/download/1/a.bin"));
    puts("ghmirror_test: all passed");
    return 0;
}
