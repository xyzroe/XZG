// zb_network_start: adopt guard (no zbNet + radio has a network -> resume + save, never form).
#include <stdio.h>
#include <string.h>
#include "zb_core_int.h"
static uint8_t kvbuf[64]; static int kvset = 0;
bool zb_kv_get(const char *k, void *b, size_t l) { if (!kvset) return false; memcpy(b, kvbuf, l); return true; }
bool zb_kv_set(const char *k, const void *b, size_t l) { memcpy(kvbuf, b, l); kvset = 1; return true; }
uint32_t zb_rand(void) { return 0x1234; }
void zb_log(char lvl, const char *tag, const char *fmt, ...) {}
static int radio_has = 1, formed = 0, starts = 0; static zb_network_cfg_t last;
static esp_err_t st(const zb_network_cfg_t *n) {
    starts++; last = *n;
    if (!n->pan_id && !n->ext_pan_id && !n->reset_nwk) return radio_has ? ESP_OK : ESP_ERR_NOT_FOUND;
    if (n->reset_nwk) formed++;
    return ESP_OK;
}
static esp_err_t gi(zb_adapter_info_t *o) {
    memset(o, 0, sizeof(*o)); o->channel = 11; o->pan_id = 0x3a49; o->ext_pan_id = 0x559c9befbdfe5249ULL; o->net_key[0] = 0xAB; return ESP_OK;
}
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
int main(void) {
    zb_adapter_ops_t a = {0}; a.start = st; a.get_info = gi;
    // 1) no zbNet, radio holds a network -> adopt, no formation, params saved
    CHECK(zb_network_start(&a, 11, false) == ESP_OK);
    CHECK(formed == 0 && kvset);
    zb_net_params_t p; memcpy(&p, kvbuf, sizeof(p));
    CHECK(p.pan == 0x3a49 && p.ext == 0x559c9befbdfe5249ULL && p.channel == 11 && p.key[0] == 0xAB);
    // 2) zbNet present -> resume with saved params (no reset)
    CHECK(zb_network_start(&a, 11, false) == ESP_OK);
    CHECK(formed == 0 && last.pan_id == 0x3a49 && !last.reset_nwk && last.net_key[0] == 0xAB);
    // 3) no zbNet, empty radio -> forms
    kvset = 0; radio_has = 0;
    CHECK(zb_network_start(&a, 11, false) == ESP_OK);
    CHECK(formed == 1);
    // 4) explicit force_new -> forms even with a radio network
    radio_has = 1; formed = 0;
    CHECK(zb_network_start(&a, 11, true) == ESP_OK && formed == 1);
    printf("test_network: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
