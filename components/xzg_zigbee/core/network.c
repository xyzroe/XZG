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
    if (!have && !force_new) {
        // adopt guard: never overwrite a network the radio already holds (e.g. a radio moved from a bridge
        // or another host). Resume it and take its params into zbNet; form only if the radio is empty.
        zb_network_cfg_t n = {0};
        esp_err_t e = a->start(&n);
        if (e == ESP_OK) {
            zb_adapter_info_t i = {0};
            if (a->get_info(&i) == ESP_OK && i.pan_id && i.ext_pan_id) {
                memset(&p, 0, sizeof(p));
                p.magic = NET_MAGIC;
                p.channel = i.channel;
                p.pan = i.pan_id;
                p.ext = i.ext_pan_id;
                memcpy(p.key, i.net_key, 16);
                if (!zb_kv_set("zbNet", &p, sizeof(p)))
                    ZB_LOGE(TAG, "saving zbNet failed");
            }
            ZB_LOGW(TAG, "adopted existing radio network: channel %u pan %04x", i.channel, i.pan_id);
            return ESP_OK;
        }
        if (e != ESP_ERR_NOT_FOUND)
            return e; // radio problem: retry later, do not form
        ZB_LOGW(TAG, "radio has no network: forming a new one");
    }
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
