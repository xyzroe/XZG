// Host test for main/utils/ip6util.h (IPv4/IPv6 parsing, CIDR rules, "[v6]:port").
//   cc -I main -o /tmp/net6_test tools/test/net6_test.c && /tmp/net6_test
#include "utils/ip6util.h"

static int fails;
#define CHECK(c)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(c))                                                                                                      \
        {                                                                                                              \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c);                                                         \
            fails++;                                                                                                   \
        }                                                                                                              \
    } while (0)

static bool hit(const char *rule, const char *ip)
{
    ipu_rule_t r;
    ipu_addr_t a;
    if (!ipu_parse_rule(rule, &r) || !ipu_parse(ip, &a))
        return false;
    return ipu_rule_hit(&r, &a);
}

int main(void)
{
    ipu_rule_t r;
    ipu_addr_t a;
    char b[64];
    unsigned port;

    // parsing
    CHECK(ipu_parse("192.168.1.5", &a) && ipu_is_v4(&a));
    CHECK(ipu_parse("fe80::1%en0", &a) && ipu_is_linklocal(&a));
    CHECK(ipu_parse("[2001:db8::1]", &a) && ipu_is_global6(&a));
    CHECK(ipu_parse("fd12:3456::1", &a) && ipu_is_ula(&a) && !ipu_is_global6(&a));
    CHECK(!ipu_parse("300.1.1.1", &a));
    CHECK(!ipu_parse("2001:db8::zz", &a));
    CHECK(!ipu_parse("", &a));
    CHECK(ipu_parse("::ffff:10.0.0.1", &a) && ipu_is_v4(&a) && ipu_v4_be(&a) == inet_addr("10.0.0.1"));

    // rules: IPv4 keeps its old meaning
    CHECK(hit("192.168.1.0/24", "192.168.1.77"));
    CHECK(!hit("192.168.1.0/24", "192.168.2.1"));
    CHECK(hit("10.0.0.1", "10.0.0.1"));
    CHECK(!hit("10.0.0.1", "10.0.0.2"));
    CHECK(hit("0.0.0.0/0", "8.8.8.8"));
    CHECK(!hit("0.0.0.0/0", "2001:db8::1")); // an IPv4 "everything" does not match native IPv6
    CHECK(!ipu_parse_rule("1.2.3.4/33", &r));
    CHECK(!ipu_parse_rule("1.2.3.4/", &r));
    CHECK(!ipu_parse_rule("1.2.3.4/x", &r));
    // IPv6 rules
    CHECK(hit("2001:db8::/32", "2001:db8:1:2::5"));
    CHECK(!hit("2001:db8::/32", "2001:db9::5"));
    CHECK(hit("fe80::/10", "fe80::1234"));
    CHECK(hit("::/0", "2a00::1"));
    CHECK(hit("::/0", "1.2.3.4")); // "::/0" really is everything (mapped v4 included)
    CHECK(hit("2001:db8::1", "2001:db8::1"));
    CHECK(!hit("2001:db8::1", "2001:db8::2"));
    CHECK(hit("fd00::/8", "fd12::1"));
    CHECK(hit("2001:db8:0:1::/63", "2001:db8:0:0::9"));
    CHECK(!ipu_parse_rule("2001:db8::/129", &r));
    CHECK(hit("::ffff:192.168.0.0/120", "192.168.0.9"));

    // formatting
    ipu_parse("2001:db8::1", &a);
    CHECK(strcmp(ipu_ntop(&a, b, sizeof b), "2001:db8::1") == 0);
    ipu_parse("10.1.2.3", &a);
    CHECK(strcmp(ipu_ntop(&a, b, sizeof b), "10.1.2.3") == 0);
    ipu_hostport(b, sizeof b, "2001:db8::1", 1883);
    CHECK(strcmp(b, "[2001:db8::1]:1883") == 0);
    ipu_hostport(b, sizeof b, "host.lan", 80);
    CHECK(strcmp(b, "host.lan:80") == 0);
    ipu_hostport(b, sizeof b, "[::1]", 80);
    CHECK(strcmp(b, "[::1]:80") == 0);
    ipu_hostport(b, sizeof b, "fe80::1", 0);
    CHECK(strcmp(b, "[fe80::1]") == 0);

    // split
    port = 0;
    CHECK(ipu_split_hostport("[2001:db8::1]:514", b, sizeof b, &port) && !strcmp(b, "2001:db8::1") && port == 514);
    port = 7;
    CHECK(ipu_split_hostport("2001:db8::1", b, sizeof b, &port) && !strcmp(b, "2001:db8::1") && port == 7);
    CHECK(ipu_split_hostport("log.lan:601", b, sizeof b, &port) && !strcmp(b, "log.lan") && port == 601);
    CHECK(ipu_split_hostport("10.0.0.2", b, sizeof b, &port) && !strcmp(b, "10.0.0.2"));
    CHECK(!ipu_split_hostport("[::1", b, sizeof b, &port));
    CHECK(!ipu_split_hostport("h:0", b, sizeof b, &port));
    CHECK(!ipu_split_hostport("[::1]x", b, sizeof b, &port));

    // static interface address
    int bits;
    CHECK(ipu_parse_ifaddr6("fd00:1::10/64", &a, &bits) && bits == 64);
    CHECK(ipu_parse_ifaddr6("2001:db8::10", &a, &bits) && bits == 64);
    CHECK(ipu_parse_ifaddr6("2001:db8::10/56", &a, &bits) && bits == 56);
    CHECK(!ipu_parse_ifaddr6("fe80::1/64", &a, &bits));
    CHECK(!ipu_parse_ifaddr6("ff02::1", &a, &bits));
    CHECK(!ipu_parse_ifaddr6("10.0.0.1/24", &a, &bits));
    CHECK(!ipu_parse_ifaddr6("::/64", &a, &bits));
    CHECK(!ipu_parse_ifaddr6("2001:db8::1/0", &a, &bits));

    // prefix compare
    ipu_addr_t x, y;
    ipu_parse("2001:db8:1:2::1", &x);
    ipu_parse("2001:db8:1:2:aaaa::9", &y);
    CHECK(ipu_same_prefix(&x, &y, 64));
    ipu_parse("2001:db8:1:3::1", &y);
    CHECK(!ipu_same_prefix(&x, &y, 64));

    printf(fails ? "net6_test: %d FAILED\n" : "net6_test: all passed\n", fails);
    return fails != 0;
}
