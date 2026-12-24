#include "chip.h"
#include "access.h"
#include "partmgr.h"
#include "api.h"
#include "cJSON.h"
#include "esp_core_dump.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "ldr_handoff.h"
#include "ota.h"
#include "uarts.h"
#include "xzg_parts.h"

#define TAG "partmgr"
#define DUMP_CHUNK 1024

extern ThisConfigStruct hwConfig;

static const char *reset_reason_str(void)
{
    switch (esp_reset_reason())
    {
    case ESP_RST_POWERON: return "power-on";
    case ESP_RST_EXT: return "external";
    case ESP_RST_SW: return "software";
    case ESP_RST_PANIC: return "panic";
    case ESP_RST_INT_WDT: return "interrupt watchdog";
    case ESP_RST_TASK_WDT: return "task watchdog";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_SDIO: return "sdio";
    default: return "unknown";
    }
}

static const char *state_str(esp_ota_img_states_t st)
{
    switch (st)
    {
    case ESP_OTA_IMG_NEW: return "new";
    case ESP_OTA_IMG_PENDING_VERIFY: return "pending";
    case ESP_OTA_IMG_VALID: return "valid";
    case ESP_OTA_IMG_INVALID: return "invalid";
    case ESP_OTA_IMG_ABORTED: return "aborted";
    default: return "undefined";
    }
}

static const esp_partition_t *coredump_part(void)
{
    return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, NULL);
}

// {present, size, summary{...}} - the summary struct (~300 B) lives on the heap
static cJSON *coredump_json(void)
{
    cJSON *o = cJSON_CreateObject();
    size_t addr = 0, size = 0;
    bool present = esp_core_dump_image_check() == ESP_OK && esp_core_dump_image_get(&addr, &size) == ESP_OK;
    cJSON_AddBoolToObject(o, "present", present);
    if (!present)
    {
        return o;
    }
    cJSON_AddNumberToObject(o, "size", (double)size);
    esp_core_dump_summary_t *s = malloc(sizeof(*s));
    if (s && esp_core_dump_get_summary(s) == ESP_OK)
    {
        cJSON *sm = cJSON_AddObjectToObject(o, "summary");
        cJSON_AddStringToObject(sm, "task", s->exc_task);
        char buf[16];
        snprintf(buf, sizeof(buf), "0x%08" PRIx32, s->exc_pc);
        cJSON_AddStringToObject(sm, "pc", buf);
        cJSON_AddNumberToObject(sm, "cause", s->ex_info.exc_cause);
        snprintf(buf, sizeof(buf), "0x%08" PRIx32, s->ex_info.exc_vaddr);
        cJSON_AddStringToObject(sm, "vaddr", buf);
        cJSON *bt = cJSON_AddArrayToObject(sm, "backtrace");
        for (uint32_t i = 0; i < s->exc_bt_info.depth && i < 16; i++)
        {
            snprintf(buf, sizeof(buf), "0x%08" PRIx32, s->exc_bt_info.bt[i]);
            cJSON_AddItemToArray(bt, cJSON_CreateString(buf));
        }
        cJSON_AddStringToObject(sm, "elfSha", (const char *)s->app_elf_sha256);
    }
    free(s);
    char *reason = malloc(200);
    if (reason && esp_core_dump_get_panic_reason(reason, 200) == ESP_OK && reason[0])
    {
        cJSON_AddStringToObject(o, "reason", reason);
    }
    free(reason);
    return o;
}

static cJSON *app_json(const char *label)
{
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "label", label);
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, label);
    if (!p)
    {
        cJSON_AddBoolToObject(o, "empty", true);
        return o;
    }
    char buf[16];
    snprintf(buf, sizeof(buf), "0x%" PRIx32, p->address);
    cJSON_AddStringToObject(o, "addr", buf);
    cJSON_AddNumberToObject(o, "size", p->size);
    cJSON_AddBoolToObject(o, "running", p == esp_ota_get_running_partition());
    cJSON_AddBoolToObject(o, "boot", p == esp_ota_get_boot_partition());
    esp_app_desc_t d;
    bool ok = esp_ota_get_partition_description(p, &d) == ESP_OK; // fails for an erased (0xFF) slot
    cJSON_AddBoolToObject(o, "empty", !ok);
    if (ok)
    {
        cJSON_AddStringToObject(o, "version", d.version);
        cJSON_AddStringToObject(o, "project", d.project_name);
        cJSON_AddStringToObject(o, "date", d.date);
        cJSON_AddStringToObject(o, "time", d.time);
        cJSON_AddStringToObject(o, "idf", p == esp_ota_get_running_partition() ? chip_idf_info() : d.idf_ver); // other slots: only the IDF tag is in the image header
    }
    esp_ota_img_states_t st;
    cJSON_AddStringToObject(o, "state", esp_ota_get_state_partition(p, &st) == ESP_OK ? state_str(st) : "undefined");
    return o;
}

static cJSON *parts_json(void)
{
    cJSON *a = cJSON_CreateArray();
    for (esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, NULL); it; it = esp_partition_next(it))
    {
        const esp_partition_t *p = esp_partition_get(it);
        char buf[16];
        snprintf(buf, sizeof(buf), "0x%" PRIx32, p->address);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "label", p->label);
        cJSON_AddNumberToObject(o, "type", p->type);
        cJSON_AddNumberToObject(o, "sub", p->subtype);
        cJSON_AddStringToObject(o, "addr", buf);
        cJSON_AddNumberToObject(o, "size", p->size);
        cJSON_AddItemToArray(a, o);
    }
    return a;
}

static esp_err_t send_json(httpd_req_t *req, cJSON *root)
{
    char *str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!str)
    {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory");
    }
    httpd_resp_set_type(req, "application/json");
    esp_err_t err = httpd_resp_sendstr(req, str);
    free(str);
    return err;
}

static esp_err_t send_ok(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t partinfo_get(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "fw", VERSION);
    cJSON_AddStringToObject(root, "idf", chip_idf_info());
    cJSON_AddStringToObject(root, "gcc", chip_gcc_version());
    cJSON_AddStringToObject(root, "chip", get_chip_model());
    cJSON_AddStringToObject(root, "board", hwConfig.board);
    cJSON_AddStringToObject(root, "reset", reset_reason_str());
    cJSON_AddItemToObject(root, "coredump", coredump_json());
    cJSON *apps = cJSON_AddArrayToObject(root, "app");
    cJSON_AddItemToArray(apps, app_json(XZG_PART_APP));
    cJSON *ldr = app_json(XZG_PART_LOADER);
    cJSON_AddNumberToObject(ldr, "proto", ldr_proto());
    cJSON_AddItemToObject(root, "loader", ldr);
    cJSON_AddItemToObject(root, "parts", parts_json());
    return send_json(req, root);
}

static esp_err_t coredump_download(httpd_req_t *req)
{
    size_t addr = 0, size = 0;
    const esp_partition_t *p = coredump_part();
    if (!p || esp_core_dump_image_check() != ESP_OK || esp_core_dump_image_get(&addr, &size) != ESP_OK ||
        addr < p->address || addr - p->address + size > p->size)
    {
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no core dump");
    }
    uint8_t *buf = malloc(DUMP_CHUNK);
    if (!buf)
    {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no memory");
    }
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"coredump.bin\"");
    size_t off = addr - p->address;
    esp_err_t err = ESP_OK;
    for (size_t done = 0; done < size && err == ESP_OK;)
    {
        size_t n = size - done < DUMP_CHUNK ? size - done : DUMP_CHUNK;
        err = esp_partition_read(p, off + done, buf, n);
        if (err == ESP_OK)
        {
            err = httpd_resp_send_chunk(req, (const char *)buf, n);
        }
        done += n;
    }
    free(buf);
    if (err == ESP_OK)
    {
        return httpd_resp_send_chunk(req, NULL, 0);
    }
    ESP_LOGW(TAG, "coredump dl aborted: %s", esp_err_to_name(err));
    httpd_resp_send_chunk(req, NULL, 0);
    return err;
}

static esp_err_t coredump_erase(httpd_req_t *req)
{
    esp_err_t err = esp_core_dump_image_erase();
    if (err != ESP_OK)
    {
        ESP_LOGW(TAG, "coredump erase: %s", esp_err_to_name(err));
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(err));
    }
    return send_ok(req);
}

static esp_err_t conflict(httpd_req_t *req, const char *why)
{
    httpd_resp_set_status(req, "409 Conflict");
    return httpd_resp_sendstr(req, why);
}

// Value of a request header; NULL = missing. One that does not fit reads as "", which matches nothing
static const char *hdr(httpd_req_t *req, const char *name, char *b, size_t n)
{
    esp_err_t e = httpd_req_get_hdr_value_str(req, name, b, n);
    if (e == ESP_OK)
    {
        return b;
    }
    b[0] = '\0';
    return e == ESP_ERR_NOT_FOUND ? NULL : b;
}

// Restart into the loader, which waits for an app upload. The answer carries the token its page needs.
// Only with the header X-Confirm: loader, and not from a page of another site.
static esp_err_t app_boot(httpd_req_t *req)
{
    char q[48], label[16];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK || httpd_query_key_value(q, "label", label, sizeof(label)) != ESP_OK ||
        strcmp(label, XZG_PART_LOADER))
    {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "label=loader");
    }
    char host[80], origin[96], conf[16];
    const char *no = ldr_boot_req_check(hdr(req, "Host", host, sizeof(host)), hdr(req, "Origin", origin, sizeof(origin)),
                                        hdr(req, LDR_CONFIRM_HDR, conf, sizeof(conf)));
    if (no)
    {
        ESP_LOGW(TAG, "restart into the loader refused: %s", no);
        return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, no);
    }
    if (uarts_flash_mode())
    {
        return conflict(req, "radio flashing is active");
    }
    if (!ota_trylock()) // stays held until the restart
    {
        return conflict(req, "update running");
    }
    ldr_cmd_t c = {.op = LDR_OP_APP_UPLOAD};
    ldr_token_new(c.tok);
    const char *why = NULL;
    esp_err_t err = ldr_handoff_arm(&c, &why);
    if (err != ESP_OK)
    {
        ota_unlock();
        return conflict(req, why ? why : esp_err_to_name(err));
    }
    char b[LDR_TOKEN_LEN + 32];
    snprintf(b, sizeof(b), "{\"ok\":true,\"tok\":\"%s\"}", c.tok);
    httpd_resp_set_type(req, "application/json");
    esp_err_t r = httpd_resp_sendstr(req, b);
    schedule_restart();
    return r;
}

esp_err_t partmgr_register(httpd_handle_t server)
{
    static const httpd_uri_t uris[] = {
        {.uri = "/partinfo", .method = HTTP_GET, .handler = partinfo_get},
        {.uri = "/coredump.bin", .method = HTTP_GET, .handler = coredump_download},
        {.uri = "/coredump/erase", .method = HTTP_POST, .handler = coredump_erase},
        {.uri = "/app/boot", .method = HTTP_POST, .handler = app_boot},
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++)
    {
        esp_err_t err = access_register(server, &uris[i]);
        if (err != ESP_OK)
        {
            return err;
        }
    }
    return ESP_OK;
}
