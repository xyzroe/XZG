// App side of the app <-> loader handoff (docs/PARTITIONS.md): write the NVS "ldr" command, boot the factory loader, and
// after the next boot publish the loader's result (log + GET /api/loader/status), then clear it (keeping last_*).
#include "ldr_handoff.h"
#include "ghmirror.h"
#include "access.h"
#include "../tools/bridge/main/certs_fmt.h"
#include "esp_app_desc.h"
#include "esp_image_format.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "psa/crypto.h"
#include "xzg_parts.h"
#include <stdlib.h>
#include <string.h>

static const char *TAG = "ldr";
static ldr_result_t s_res = {.state = LDR_ST_NONE};

static const esp_partition_t *factory(void)
{
    return esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
}

bool ldr_supported(void) { return factory() != NULL; }

bool ldr_present(void)
{
    esp_app_desc_t d;
    const esp_partition_t *f = factory();
    return f && esp_ota_get_partition_description(f, &d) == ESP_OK;
}

// ---------- Crash loop ----------

// In NVS, not in RTC memory: it has to survive a power cycle. Written only when it changes, i.e. after a crash
static uint32_t crash_load(void)
{
    nvs_handle_t h;
    uint32_t v = 0;
    if (nvs_open(LDR_NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u32(h, LDR_K_CRASH, &v);
        nvs_close(h);
    }
    return v;
}

static void crash_store(uint32_t v)
{
    nvs_handle_t h;
    esp_err_t e = nvs_open(LDR_NS, NVS_READWRITE, &h);
    if (e == ESP_OK) {
        e = v ? nvs_set_u32(h, LDR_K_CRASH, v) : nvs_erase_key(h, LDR_K_CRASH);
        if (e == ESP_OK) e = nvs_commit(h);
        nvs_close(h);
    }
    if (e != ESP_OK)
        ESP_LOGE(TAG, "crash counter: %s", esp_err_to_name(e));
}

static void crash_clear(void *arg)
{
    if (crash_load()) {
        crash_store(0);
        ESP_LOGI(TAG, "up for %d s: crash counter cleared", LDR_CRASH_UP_S);
    }
}

void ldr_crash_guard(void)
{
    esp_reset_reason_t r = esp_reset_reason();
    bool crash = r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT, give_up;
    const uint8_t *id = esp_app_get_description()->app_elf_sha256;
    uint32_t old = crash_load();
    uint32_t v = ldr_crash_step(old, (uint32_t)id[0] << 24 | id[1] << 16 | id[2] << 8, crash, &give_up);
    if (v != old)
        crash_store(v);
    if (crash)
        ESP_LOGW(TAG, "crash reset %lu of %d", (unsigned long)(give_up ? LDR_CRASH_MAX : v & 0xff), LDR_CRASH_MAX);
    if (give_up) {
        const ldr_cmd_t c = {.op = LDR_OP_RECOVER};
        const char *why = NULL;
        esp_err_t e = ldr_handoff_arm(&c, &why);
        if (e == ESP_OK)
            esp_restart();
        ESP_LOGE(TAG, "no recovery: %s", why ? why : esp_err_to_name(e));   // no loader: go on trying
    }
    const esp_timer_create_args_t a = {.callback = crash_clear, .name = "ldr_crash"};
    esp_timer_handle_t t;
    if (esp_timer_create(&a, &t) == ESP_OK)
        esp_timer_start_once(t, LDR_CRASH_UP_S * 1000000ULL);
}

void ldr_handoff_init(void)
{
    s_res.supported = ldr_supported();
    if (!s_res.supported)
        return;
    nvs_handle_t h;
    if (nvs_open(LDR_NS, NVS_READWRITE, &h) != ESP_OK)
        return;
    size_t l = sizeof s_res.lver;
    nvs_get_u8(h, LDR_K_LPROTO, &s_res.lproto);
    if (nvs_get_str(h, LDR_K_LVER, s_res.lver, &l) != ESP_OK)
        s_res.lver[0] = 0;
    s_res.present = nvs_get_u8(h, LDR_K_STATE, &s_res.state) == ESP_OK;
    if (s_res.present) {
        l = sizeof s_res.msg;
        nvs_get_u8(h, LDR_K_OP, &s_res.op);
        nvs_get_u8(h, LDR_K_TRIES, &s_res.tries);
        nvs_get_i32(h, LDR_K_ERR, &s_res.err);
        nvs_get_u32(h, LDR_K_SEQ, &s_res.seq);
        if (nvs_get_str(h, LDR_K_MSG, s_res.msg, &l) != ESP_OK)
            s_res.msg[0] = 0;
        ESP_LOGW(TAG, "loader %s result: %s err=%ld tries=%u seq=%lu %s", s_res.lver, ldr_phase(&s_res), (long)s_res.err, s_res.tries,
                 (unsigned long)s_res.seq, s_res.msg);
        // after publishing erase everything except last_*, cand_*, good_* and the loader's own lproto/lver
        static const char *keys[] = {LDR_K_VER, LDR_K_OP, LDR_K_URL, LDR_K_SIZE, LDR_K_SHA, LDR_K_FS_URL, LDR_K_FS_SIZE, LDR_K_FS_SHA,
                                     LDR_K_TOKEN, LDR_K_FROM, LDR_K_SEQ, LDR_K_TRIES, LDR_K_STATE, LDR_K_DONE, LDR_K_ERR, LDR_K_MSG};
        for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++)
            nvs_erase_key(h, keys[i]);
        nvs_commit(h);
    }
    nvs_close(h);
}

void ldr_token_new(char tok[LDR_TOKEN_LEN + 1])
{
    uint8_t r[LDR_TOKEN_LEN / 2];
    esp_fill_random(r, sizeof r);
    for (size_t i = 0; i < sizeof r; i++)
        snprintf(tok + 2 * i, 3, "%02x", r[i]);
}

esp_err_t ldr_handoff_arm(const ldr_cmd_t *c, const char **why)
{
    const char *bad = ldr_cmd_check(c);
    bool have = ldr_present();
    if (!bad && !have)
        bad = "no loader on this board: update over USB";
    if (why)
        *why = bad;
    if (bad)
        return have ? ESP_ERR_INVALID_ARG : ESP_ERR_NOT_SUPPORTED;
    nvs_handle_t h;
    esp_err_t e = nvs_open(LDR_NS, NVS_READWRITE, &h);
    if (e != ESP_OK)
        return e;
    static const char *keys[] = {LDR_K_OP, LDR_K_URL, LDR_K_SIZE, LDR_K_SHA, LDR_K_FS_URL, LDR_K_FS_SIZE, LDR_K_FS_SHA,
                                 LDR_K_TOKEN, LDR_K_DONE, LDR_K_TRIES, LDR_K_ERR, LDR_K_MSG};
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++)
        nvs_erase_key(h, keys[i]);
    e = nvs_set_u8(h, LDR_K_VER, LDR_PROTO);
    if (!e && c->url[0]) e = nvs_set_str(h, LDR_K_URL, c->url);
    if (!e && c->size) e = nvs_set_u32(h, LDR_K_SIZE, c->size);
    if (!e && c->has_sha) e = nvs_set_blob(h, LDR_K_SHA, c->sha, 32);
    if (!e && c->fsurl[0]) e = nvs_set_str(h, LDR_K_FS_URL, c->fsurl);
    if (!e && c->fssize) e = nvs_set_u32(h, LDR_K_FS_SIZE, c->fssize);
    if (!e && c->has_fssha) e = nvs_set_blob(h, LDR_K_FS_SHA, c->fssha, 32);
    if (!e && c->tok[0]) e = nvs_set_str(h, LDR_K_TOKEN, c->tok);
    if (!e) e = nvs_set_blob(h, LDR_K_FROM, esp_app_get_description()->app_elf_sha256, LDR_FROM_LEN);
    if (!e) e = nvs_set_u32(h, LDR_K_SEQ, c->seq);
    if (!e) e = nvs_set_u8(h, LDR_K_STATE, LDR_ST_PENDING);
    if (!e) e = nvs_set_u8(h, LDR_K_OP, c->op);   // last: op makes the command live
    if (!e) e = nvs_commit(h);
    if (!e) e = esp_ota_set_boot_partition(factory());   // verifies the loader image, then erases otadata -> factory
    if (e != ESP_OK) {
        nvs_erase_key(h, LDR_K_OP);
        nvs_erase_key(h, LDR_K_STATE);
        nvs_commit(h);
        ESP_LOGE(TAG, "handoff failed: %s", esp_err_to_name(e));
        if (why)
            *why = e == ESP_ERR_OTA_VALIDATE_FAILED ? "the loader image is damaged" : "handoff to the loader failed";
    } else {
        ESP_LOGW(TAG, "handoff op=%u seq=%lu", c->op, (unsigned long)c->seq);
    }
    nvs_close(h);
    return e;
}

// The GitHub mirror for the loader's own downloads (key "ghm", ldr_proto.h): written only when it changed
void ldr_set_mirror(const char *d)
{
    nvs_handle_t h;
    if (!ldr_supported() || !d || nvs_open(LDR_NS, NVS_READWRITE, &h) != ESP_OK)
        return;
    char cur[GHM_MAX] = "";
    size_t l = sizeof cur;
    if (nvs_get_str(h, LDR_K_GHM, cur, &l) != ESP_OK)
        cur[0] = 0;
    if (strcmp(cur, d))
    {
        *d ? nvs_set_str(h, LDR_K_GHM, d) : nvs_erase_key(h, LDR_K_GHM);
        nvs_commit(h);
    }
    nvs_close(h);
}

// ---------- Last good release ----------

static void last_write(nvs_handle_t h, const char *url, uint32_t size, const uint8_t *sha)
{
    // the URL goes first and comes back last: a power loss in between leaves no release instead of a wrong mix
    nvs_erase_key(h, LDR_K_LAST_URL);
    size ? nvs_set_u32(h, LDR_K_LAST_SIZE, size) : nvs_erase_key(h, LDR_K_LAST_SIZE);
    sha ? nvs_set_blob(h, LDR_K_LAST_SHA, sha, 32) : nvs_erase_key(h, LDR_K_LAST_SHA);
    nvs_set_str(h, LDR_K_LAST_URL, url);
    nvs_commit(h);
}

void ldr_confirm_release(void)
{
    nvs_handle_t h;
    char url[LDR_URL_MAX + 1];
    size_t l = sizeof url, sl = 32;
    uint8_t sha[32];
    uint32_t size = 0;
    if (nvs_open(LDR_NS, NVS_READWRITE, &h) != ESP_OK)
        return;
    if (nvs_get_str(h, LDR_K_CAND_URL, url, &l) == ESP_OK) {
        nvs_get_u32(h, LDR_K_CAND_SIZE, &size);
        bool has = nvs_get_blob(h, LDR_K_CAND_SHA, sha, &sl) == ESP_OK && sl == 32;
        last_write(h, url, size, has ? sha : NULL);
        nvs_erase_key(h, LDR_K_CAND_URL);
        nvs_erase_key(h, LDR_K_CAND_SIZE);
        nvs_erase_key(h, LDR_K_CAND_SHA);
        nvs_commit(h);
        ESP_LOGI(TAG, "last good release: %s", url);
    }
    nvs_close(h);
}

void ldr_learn_release(const char *url, uint32_t size, const uint8_t sha[32])
{
    nvs_handle_t h;
    uint8_t old[32];
    size_t sl = sizeof old;
    if (nvs_open(LDR_NS, NVS_READWRITE, &h) != ESP_OK)
        return;
    if (nvs_get_blob(h, LDR_K_LAST_SHA, old, &sl) != ESP_OK || sl != 32 || memcmp(old, sha, 32))
        last_write(h, url, size, sha);
    nvs_close(h);
}

esp_err_t ldr_good_build(const char *ver)
{
    const esp_partition_t *p = esp_ota_get_running_partition();
    const esp_partition_pos_t pos = {.offset = p->address, .size = p->size};
    esp_image_metadata_t m;
    esp_err_t e = esp_image_get_metadata(&pos, &m);
    if (e != ESP_OK)
        return e;
    uint8_t sha[32], old[32], *buf = malloc(4096);
    size_t l;
    psa_hash_operation_t hs = PSA_HASH_OPERATION_INIT;
    if (!buf)
        return ESP_ERR_NO_MEM;
    bool ok = psa_hash_setup(&hs, PSA_ALG_SHA_256) == PSA_SUCCESS;
    for (uint32_t off = 0, n; ok && off < m.image_len; off += n) {
        n = m.image_len - off < 4096 ? m.image_len - off : 4096;
        ok = esp_partition_read(p, off, buf, n) == ESP_OK && psa_hash_update(&hs, buf, n) == PSA_SUCCESS;
        if (off % 65536 == 0)
            vTaskDelay(1);
    }
    ok = ok && psa_hash_finish(&hs, sha, sizeof sha, &l) == PSA_SUCCESS;
    psa_hash_abort(&hs);
    free(buf);
    if (!ok)
        return ESP_FAIL;
    nvs_handle_t h;
    if ((e = nvs_open(LDR_NS, NVS_READWRITE, &h)) != ESP_OK)
        return e;
    nvs_erase_key(h, LDR_K_AUTO);   // the next crash loop may fetch the last good release again
    l = sizeof old;
    if (nvs_get_blob(h, LDR_K_GOOD_SHA, old, &l) != ESP_OK || l != 32 || memcmp(old, sha, 32)) {
        nvs_erase_key(h, LDR_K_GOOD_SHA);   // back last: a power loss in between leaves no record instead of a wrong mix
        e = nvs_set_str(h, LDR_K_GOOD_VER, ver);
        if (!e) e = nvs_set_u32(h, LDR_K_GOOD_SIZE, m.image_len);
        if (!e) e = nvs_set_blob(h, LDR_K_GOOD_SHA, sha, 32);
        ESP_LOGI(TAG, "last good build: %s, %lu B, SHA-256 %02x%02x%02x%02x...: %s", ver, (unsigned long)m.image_len, sha[0], sha[1], sha[2], sha[3], esp_err_to_name(e));
    }
    if (!e) e = nvs_commit(h);
    nvs_close(h);
    return e;
}

// ---------- Loader image and certs, written by the app (fwupdate.c) ----------

static bool s_ver_read;

uint8_t ldr_proto(void) { return s_res.lproto; }

void ldr_updated(uint8_t proto)
{
    nvs_handle_t h;
    s_res.lproto = proto;
    s_ver_read = false;
    if (nvs_open(LDR_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, LDR_K_LPROTO, proto);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void sha256(const uint8_t *d, size_t n, uint8_t out[32])
{
    size_t l;
    if (psa_hash_compute(PSA_ALG_SHA_256, d, n, out, 32, &l) != PSA_SUCCESS)
        memset(out, 0, 32);
}

static const esp_partition_t *certs_part(void)
{
    return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, XZG_SUB_CERTS, XZG_PART_CERTS);
}

// Active copy of the partition (-1 = none) with its header; one 8 KB copy in RAM at a time
static int certs_active(const esp_partition_t *p, uint8_t *buf, struct certs_hdr *hdr)
{
    int act = -1;
    for (int i = 0; i < 2; i++) {
        struct certs_hdr h;
        if (esp_partition_read(p, i * CERTS_COPY, buf, CERTS_COPY) != ESP_OK || !certs_copy_valid(buf, sha256))
            continue;
        memcpy(&h, buf, sizeof h);
        if (act < 0 || h.seq > hdr->seq) {
            *hdr = h;
            act = i;
        }
    }
    return act;
}

bool ldr_has_roots(void)
{
    const esp_partition_t *p = certs_part();
    uint8_t *buf = p ? malloc(CERTS_COPY) : NULL;
    struct certs_hdr h;
    bool ok = buf && certs_active(p, buf, &h) >= 0;
    free(buf);
    return ok;
}

// Only the copy that is not in use is written, with a higher seq: a power loss leaves the old roots active
esp_err_t ldr_certs_install(uint8_t *img, size_t len)
{
    const esp_partition_t *p = certs_part();
    if (!p)
        return ESP_ERR_NOT_FOUND;
    if (len != 2 * CERTS_COPY || p->size < len)
        return ESP_ERR_INVALID_SIZE;
    int src = certs_pick(img, img + CERTS_COPY, sha256);
    if (src < 0)
        return ESP_ERR_INVALID_CRC;
    uint8_t *c = img + src * CERTS_COPY, *buf = img + !src * CERTS_COPY;   // the other half is free: work buffer
    struct certs_hdr nw, cur;
    memcpy(&nw, c, sizeof nw);
    int act = certs_active(p, buf, &cur);
    if (act >= 0 && cur.len == nw.len && !memcmp(cur.sha256, nw.sha256, 32))
        return ESP_OK;
    if (act >= 0 && nw.seq <= cur.seq)
        nw.seq = cur.seq + 1;
    memcpy(c, &nw, sizeof nw);
    int dst = act == 0 ? 1 : 0;
    esp_err_t e = esp_partition_erase_range(p, dst * CERTS_COPY, CERTS_COPY);
    if (e == ESP_OK) e = esp_partition_write(p, dst * CERTS_COPY, c, CERTS_COPY);
    if (e == ESP_OK && certs_active(p, buf, &cur) != dst) e = ESP_ERR_INVALID_CRC;
    ESP_LOGW(TAG, "certs copy %d seq %lu: %s", dst, (unsigned long)nw.seq, esp_err_to_name(e));
    return e;
}

void ldr_get_result(ldr_result_t *out) { *out = s_res; }

// anything but erased flash in the first 64 KB: a header-less, partly written image
static bool ldr_part_written(const esp_partition_t *f)
{
    uint32_t w[64];
    for (size_t off = 0; off < 64 * 1024 && off < f->size; off += sizeof(w))
    {
        if (esp_partition_read(f, off, w, sizeof(w)) != ESP_OK)
            return true;
        for (size_t i = 0; i < sizeof(w) / sizeof(w[0]); i++)
            if (w[i] != 0xFFFFFFFFu)
                return true;
    }
    return false;
}

const char *ldr_version(void)
{
    static char v[33];
    if (!s_ver_read)
    {
        s_ver_read = true;
        esp_app_desc_t d;
        const esp_partition_t *f = factory();
        const esp_partition_pos_t pos = {.offset = f ? f->address : 0, .size = f ? f->size : 0};
        esp_image_metadata_t md;
        if (f && esp_ota_get_partition_description(f, &d) == ESP_OK)
        {
            // a readable header is not a good image (an interrupted write, #373): verify it once (cached)
            if (esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &pos, &md) == ESP_OK)
                strlcpy(v, d.version, sizeof(v));
            else
                snprintf(v, sizeof(v), "damaged (%.20s)", d.version);
        }
        else if (f && esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &pos, &md) != ESP_OK && ldr_part_written(f))
            strlcpy(v, "damaged", sizeof(v));
        else
            strlcpy(v, f ? "none" : "unsupported", sizeof(v));
    }
    return v;
}

static esp_err_t status_get(httpd_req_t *req)
{
    char b[320];
    ldr_status_json(&s_res, b, sizeof b);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, b);
}

esp_err_t ldr_handoff_register(httpd_handle_t server)
{
    static const httpd_uri_t u = {.uri = "/api/loader/status", .method = HTTP_GET, .handler = status_get};
    return access_register(server, &u);
}
