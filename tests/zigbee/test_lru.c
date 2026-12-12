// Host test: LRU table and negative cache (library/zb_lru.c). Run with tests/zigbee/run.sh
#include <stdio.h>
#include <string.h>
#include "zb_lib.h"

static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void)
{
    zb_lru_ent_t store[4];
    zb_lru_t l;
    zb_lru_init(&l, store, 4);
    CHECK(l.n == 0 && zb_lru_find(&l, 1) < 0 && zb_lru_victim(&l, NULL, 0) < 0 && zb_lru_bytes(&l) == 0);

    CHECK(zb_lru_upsert(&l, 11, 100, 10) == 0);
    CHECK(zb_lru_upsert(&l, 22, 200, 11) == 1);
    CHECK(zb_lru_upsert(&l, 33, 300, 12) == 2);
    CHECK(l.n == 3 && zb_lru_bytes(&l) == 600);
    CHECK(zb_lru_upsert(&l, 11, 150, 20) == 0);              // update: new size, new time
    CHECK(l.n == 3 && zb_lru_bytes(&l) == 650 && zb_lru_find(&l, 11) == 0);
    CHECK(zb_lru_victim(&l, NULL, 0) == 1);                  // 22 is the least recently used

    const uint32_t pin[] = {22};
    CHECK(zb_lru_victim(&l, pin, 1) == 2);                   // 22 pinned -> 33
    const uint32_t pin2[] = {22, 33, 11};
    CHECK(zb_lru_victim(&l, pin2, 3) < 0);                   // everything pinned
    zb_lru_touch(&l, 2, 30);
    CHECK(zb_lru_victim(&l, pin, 1) == 0);                   // 33 touched -> 11

    zb_lru_remove(&l, 1);                                    // swap with the last entry
    CHECK(l.n == 2 && zb_lru_find(&l, 22) < 0 && zb_lru_find(&l, 33) == 1 && zb_lru_bytes(&l) == 450);
    zb_lru_remove(&l, 9);                                    // out of range: ignored
    zb_lru_remove(&l, -1);
    CHECK(l.n == 2);

    CHECK(zb_lru_upsert(&l, 44, 1, 1) >= 0 && zb_lru_upsert(&l, 55, 1, 1) >= 0);
    CHECK(zb_lru_upsert(&l, 66, 1, 1) < 0 && l.n == 4);      // full
    zb_lru_init(&l, NULL, 4);
    CHECK(l.cap == 0 && zb_lru_upsert(&l, 1, 1, 1) < 0);

    zb_neg_ent_t ns[3];
    zb_neg_t n;
    zb_neg_init(&n, ns, 3);
    CHECK(!zb_neg_has(&n, 5, 100));
    zb_neg_add(&n, 5, 100);
    zb_neg_add(&n, 6, 100);
    zb_neg_add(&n, 7, 200);
    CHECK(zb_neg_has(&n, 5, 100 + ZB_LIB_NEG_TTL_S - 1));
    CHECK(!zb_neg_has(&n, 5, 100 + ZB_LIB_NEG_TTL_S));        // expired
    CHECK(zb_neg_has(&n, 7, 100 + ZB_LIB_NEG_TTL_S));         // added later, still valid
    zb_neg_add(&n, 5, 1000);                                   // same hash: refresh, no new slot
    CHECK(n.n == 3 && zb_neg_has(&n, 5, 1010) && zb_neg_has(&n, 6, 150));
    zb_neg_add(&n, 8, 1000);                                   // full: the entry that expires first (6) is replaced
    CHECK(n.n == 3 && !zb_neg_has(&n, 6, 150) && zb_neg_has(&n, 8, 1001));
    zb_neg_add(&n, 9, 2000);                                   // full: 7 (expires first) is replaced
    CHECK(n.n == 3 && !zb_neg_has(&n, 7, 2001) && zb_neg_has(&n, 9, 2001) && zb_neg_has(&n, 5, 1500));
    zb_neg_clear(&n);
    CHECK(n.n == 0 && !zb_neg_has(&n, 9, 2001));
    char buf[512];
    CHECK(strcmp(zb_neg_dump(&n, buf, sizeof(buf)), "{\"schema\":1,\"n\":[]}") == 0);
    zb_neg_add(&n, 0x2730ea08u, 1765540000u);
    zb_neg_dump(&n, buf, sizeof(buf));
    CHECK(strcmp(buf, "{\"schema\":1,\"n\":[[\"2730ea08\",1765626400]]}") == 0);
    zb_neg_add(&n, 0xffffffffu, 1000);
    zb_neg_dump(&n, buf, 20);
    CHECK(strcmp(buf, "{\"schema\":1,\"n\":[]}") == 0);   // short buffer stays valid JSON
    CHECK(strlen(zb_neg_dump(&n, buf, sizeof(buf))) < sizeof(buf));
    CHECK(strcmp(buf, "{\"schema\":1,\"n\":[[\"2730ea08\",1765626400],[\"ffffffff\",87400]]}") == 0);

    zb_neg_ent_t ns2[3];
    zb_neg_t n2;
    zb_neg_init(&n2, ns2, 3);
    const char *file = "{\"schema\":1,\"n\":[[\"2730ea08\",2000],[\"bad\",2000],[\"00000001\",1500],5]}";
    CHECK(zb_neg_load(&n2, file, strlen(file), 1600) == 1);
    CHECK(n2.n == 1 && zb_neg_has(&n2, 0x2730ea08u, 1999) && !zb_neg_has(&n2, 1, 1501));   // expired entries are not loaded
    CHECK(zb_neg_load(&n2, "x", 1, 1000) < 0);
    CHECK(zb_neg_load(&n2, NULL, 0, 1000) == 0);

    printf("test_lru: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
