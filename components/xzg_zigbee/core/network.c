// Network parameters (NVS "zbNet", written once after formation) + adapter start.
#include <string.h>
#include "zb_core_int.h"

static const char *TAG = "zb_net";
#define NET_MAGIC 0x5B

esp_err_t zb_network_start(const zb_adapter_ops_t *a, uint8_t channel, bool force_new)
{
    zb_net_params_t p;
    uint8_t ch = (channel >= 11 && channel <= 26) ? channel : 11;
    bool have = zb_kv_get("zbNet", &p, sizeof(p)) && p.magic == NET_MAGIC;
    bool fresh = !have || force_new || p.channel != ch;
    if (fresh) {
        if (have)
            ZB_LOGW(TAG, "channel %u -> %u or forced: new network", p.channel, ch);
        memset(&p, 0, sizeof(p));
        p.magic = NET_MAGIC;
        p.channel = ch;
        p.pan = (uint16_t)(1 + zb_rand() % 0xFFF0);
        p.ext = ((uint64_t)zb_rand() << 32) | zb_rand();
        for (int i = 0; i < 16; i += 4) {
            uint32_t r = zb_rand();
            memcpy(p.key + i, &r, 4);
        }
    }
    zb_network_cfg_t n = {.channel = p.channel, .pan_id = p.pan, .ext_pan_id = p.ext, .reset_nwk = fresh};
    memcpy(n.net_key, p.key, 16);
    // fresh params never match the adapter NIB -> the driver forms a new network; otherwise it resumes
    // save before start: a retry after a partial formation must reuse the same params (NIB match -> resume)
    if (fresh && !zb_kv_set("zbNet", &p, sizeof(p)))
        ZB_LOGE(TAG, "saving zbNet failed");
    esp_err_t e = a->start(&n);
    ZB_LOGI(TAG, "start (%s): %s", fresh ? "form" : "resume", e == ESP_OK ? "ok" : "failed");
    return e;
}
